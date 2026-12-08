// A local stand-in for a website that follows docs/PLAYOUT-API.md. Tests only: it never talks to anything but
// the loopback address, and it is how the plugin is proven without sending a byte to evotv.co.
//
//   node tools/mock-site.mjs [port] [--key KEY:channelId:Channel name:Key label] [--legacy-secret SECRET]
//
// Defaults: port 8090, key "evo_pk_test_0123456789abcdef" for channel "mock-channel" ("Mock Channel", label "Studio PC").
// Implements: Bearer auth (401 UNAUTHORIZED for missing, unknown or revoked), the envelope on every reply, 403
// FORBIDDEN_CHANNEL, 422 INVALID_BODY (every rule of the contract), 429 RATE_LIMITED with Retry-After, window replace
// for the schedule, now-airing, whoami. Also the v0.1.0 endpoint POST /api/internal/now-airing (legacy secret) and HEAD
// (with a Date header) for the clock check.
// Test aids that are NOT part of the contract (loopback only): POST /_admin/revoke, /_admin/unrevoke,
// /_admin/fail?status=503&n=2, /_admin/rate?n=1&retryAfter=3, GET /_admin/state, POST /_admin/reset.
// Log: _test/mock-site-<port>.jsonl, one line per request, the key reduced to its last 4 characters.
import { appendFileSync, mkdirSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const args = process.argv.slice(2);
const flag = (name) => {
	const i = args.indexOf(name);
	return i >= 0 ? args[i + 1] : null;
};
const port = Number(args.find((a) => /^\d+$/.test(a)) || 8090);
const [kKey, kChannel, kName, kLabel] = (flag("--key") || "evo_pk_test_0123456789abcdef:mock-channel:Mock Channel:Studio PC").split(":");
const legacySecret = flag("--legacy-secret") || "";
const keys = new Map([[kKey, { channelId: kChannel, channelName: kName, label: kLabel, revoked: false }]]);

const test = join(resolve(dirname(fileURLToPath(import.meta.url)), ".."), "_test");
mkdirSync(test, { recursive: true });
const logFile = join(test, `mock-site-${port}.jsonl`);
writeFileSync(logFile, "");

let store = []; // items stored for the channel
let nowAiring = null;
let failNext = { n: 0, status: 503 };
let rateNext = { n: 0, retryAfter: 3 };
const log = (o) => appendFileSync(logFile, JSON.stringify({ at: new Date().toISOString(), ...o }) + "\n");
const last4 = (k) => (k ? "****" + k.slice(-4) : null);

const envelope = (res, httpStatus, data, message, code, extra = {}) => {
	res.writeHead(httpStatus, { "content-type": "application/json", date: new Date().toUTCString(), ...extra });
	res.end(JSON.stringify({ status: httpStatus < 300 ? "ok" : "error", data: data ?? null, message, code: code ?? null }));
	return { httpStatus, code: code ?? null };
};
const isoRe = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(\.\d+)?Z$/;
const iso = (s) => typeof s === "string" && isoRe.test(s) && !Number.isNaN(Date.parse(s));

function validateSchedule(b, key) {
	const bad = (m) => ({ error: m });
	if (b === null || typeof b !== "object" || Array.isArray(b)) return bad("The body must be a JSON object.");
	if (b.format !== "evotv-playout-schedule") return bad("format must be evotv-playout-schedule.");
	if (b.version !== 1) return bad("version must be 1.");
	if (typeof b.timezone !== "string" || !b.timezone) return bad("timezone is required.");
	if (!iso(b.generatedAt)) return bad("generatedAt must be an ISO time in UTC.");
	if (!iso(b.from) || !iso(b.to)) return bad("from and to must be ISO times in UTC.");
	const from = Date.parse(b.from), to = Date.parse(b.to);
	if (!(to > from)) return bad("to must be after from.");
	if (to - from > 62 * 86400000) return bad("The window is longer than 62 days.");
	if (!Array.isArray(b.items)) return bad("items must be a list.");
	if (b.items.length > 5000) return bad("More than 5000 items in one request.");
	const allowed = new Set(["id", "start", "end", "title", "subtitle", "kind", "updatedAt"]);
	const seen = new Set();
	let prev = -Infinity;
	for (const [i, it] of b.items.entries()) {
		const at = `items[${i}]`;
		if (it === null || typeof it !== "object") return bad(`${at} must be an object.`);
		for (const k of Object.keys(it)) if (!allowed.has(k)) return bad(`${at} has a field that is not allowed: ${k}.`);
		if (typeof it.id !== "string" || !it.id) return bad(`${at}.id is required.`);
		if (seen.has(it.id)) return bad(`${at}.id is repeated.`);
		seen.add(it.id);
		if (!iso(it.start) || !iso(it.end)) return bad(`${at} start and end must be ISO times in UTC.`);
		const s = Date.parse(it.start), e = Date.parse(it.end);
		if (!(e > s)) return bad(`${at} must end after it starts.`);
		if (s < from || s >= to) return bad(`${at} starts outside the window.`);
		if (s < prev) return bad(`${at} is not in start order.`);
		prev = s;
		if (it.kind !== "file" && it.kind !== "live") return bad(`${at}.kind must be file or live.`);
		if (it.updatedAt !== undefined && !iso(it.updatedAt)) return bad(`${at}.updatedAt must be an ISO time in UTC.`);
		if (typeof it.title !== "string" || it.title.length < 1 || it.title.length > 200) return bad(`${at}.title must be 1 to 200 characters.`);
		if (it.subtitle !== undefined && (typeof it.subtitle !== "string" || it.subtitle.length > 300)) return bad(`${at}.subtitle must be 0 to 300 characters.`);
	}
	if (b.channel !== undefined && b.channel !== key.channelId) return { forbidden: true };
	return { from, to };
}

createServer((req, res) => {
	const chunks = [];
	req.on("data", (c) => chunks.push(c));
	req.on("end", () => {
		const url = new URL(req.url, "http://localhost");
		const raw = Buffer.concat(chunks).toString("utf8");
		const auth = (req.headers.authorization || "").replace(/^Bearer\s+/i, "");
		const entry = { method: req.method, path: url.pathname + url.search, auth: last4(auth) };
		const done = (r, extra = {}) => log({ ...entry, ...r, ...extra });

		if (req.method === "HEAD") {
			res.writeHead(200, { date: new Date().toUTCString() });
			res.end();
			return done({ httpStatus: 200 });
		}
		// test aids
		if (url.pathname.startsWith("/_admin/")) {
			const op = url.pathname.slice(8);
			if (op === "revoke" || op === "unrevoke") for (const k of keys.values()) k.revoked = op === "revoke";
			else if (op === "fail") failNext = { n: Number(url.searchParams.get("n") || 1), status: Number(url.searchParams.get("status") || 503) };
			else if (op === "rate") rateNext = { n: Number(url.searchParams.get("n") || 1), retryAfter: Number(url.searchParams.get("retryAfter") || 3) };
			else if (op === "reset") { store = []; nowAiring = null; }
			res.writeHead(200, { "content-type": "application/json" });
			res.end(JSON.stringify({ revoked: [...keys.values()].map((k) => k.revoked), stored: store.length, store, nowAiring, failNext, rateNext }));
			return done({ httpStatus: 200, admin: op });
		}
		// the v0.1.0 endpoint, as before: bearer secret, body with streamId
		if (url.pathname === "/api/internal/now-airing" && req.method === "POST") {
			if (!legacySecret || auth !== legacySecret) return done(envelope(res, 401, null, "Not allowed.", "UNAUTHORIZED"), { legacy: true });
			let b = null;
			try { b = JSON.parse(raw); } catch {}
			nowAiring = { legacy: true, ...b };
			return done(envelope(res, 200, { ok: true }, "ok"), { legacy: true, body: b });
		}
		if (!url.pathname.startsWith("/api/playout/v1/")) return done(envelope(res, 404, null, "Not found.", "NOT_FOUND"));
		const key = keys.get(auth);
		if (!auth || !key || key.revoked) return done(envelope(res, 401, null, "That playout key is missing, unknown or revoked.", "UNAUTHORIZED"));
		const route = url.pathname.slice("/api/playout/v1/".length);

		if (route === "whoami" && req.method === "GET")
			return done(envelope(res, 200, { channel: { id: key.channelId, name: key.channelName }, keyLabel: key.label, scopes: ["schedule", "now-airing"] }, "ok"));

		if ((route === "schedule" || route === "now-airing") && req.method === "POST") {
			if (rateNext.n > 0) {
				rateNext.n--;
				return done(envelope(res, 429, null, "Slow down.", "RATE_LIMITED", { "retry-after": String(rateNext.retryAfter) }));
			}
			if (route === "schedule" && failNext.n > 0) {
				failNext.n--;
				return done(envelope(res, failNext.status, null, "The site had a problem.", "SERVER_ERROR"));
			}
			let b;
			try { b = JSON.parse(raw); } catch { return done(envelope(res, 422, null, "The body is not JSON.", "INVALID_BODY")); }
			if (route === "schedule") {
				const v = validateSchedule(b, key);
				if (v.forbidden) return done(envelope(res, 403, null, "That key cannot write another channel.", "FORBIDDEN_CHANNEL"));
				if (v.error) return done(envelope(res, 422, null, v.error, "INVALID_BODY"), { body: b });
				// replace everything the channel has stored in [from, to)
				store = store.filter((it) => { const s = Date.parse(it.start); return s < v.from || s >= v.to; });
				store.push(...b.items);
				store.sort((x, y) => Date.parse(x.start) - Date.parse(y.start));
				return done(envelope(res, 200, { stored: b.items.length, from: b.from, to: b.to }, "Stored."), {
					window: { from: b.from, to: b.to }, items: b.items.length, generator: b.generator, timezone: b.timezone, titles: b.items.map((i) => i.title), body: b,
				});
			}
			if (typeof b?.live !== "boolean") return done(envelope(res, 422, null, "live must be true or false.", "INVALID_BODY"));
			nowAiring = b;
			return done(envelope(res, 200, { ok: true }, "ok"), { body: b });
		}
		return done(envelope(res, 404, null, "Not found.", "NOT_FOUND"));
	});
}).listen(port, "127.0.0.1", () => console.log(`mock site on http://127.0.0.1:${port} key ****${kKey.slice(-4)} channel ${kChannel}`));
