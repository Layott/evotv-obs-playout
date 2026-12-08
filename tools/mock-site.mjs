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
// Phase 2 (media library and two way sync, scopes library and sync): POST /library, GET and POST /schedule/changes, with the
// rules of the contract and of the evotv.co validators (library 20000 files and 8 MB, paths relative with forward slashes and
// never a drive letter, plain names; changes 5000 items and 2.5 MB, 72 hours at most, scene must be one the library reported,
// latest updatedAt wins, an exact tie keeps the server copy, a later edit beats an earlier delete and the other way round,
// updatedAt in the future clamped to now, tombstones, opaque cursor, pages of 5000, oldest change first, POST cursor is the
// position just before the push).
// Test aids that are NOT part of the contract (loopback only): POST /_admin/revoke, /_admin/unrevoke,
// /_admin/fail?status=503&n=2 (v1 schedule), /_admin/fail-sync?status=503&n=2 (POST /schedule/changes), /_admin/rate?n=1&retryAfter=3, GET /_admin/state, POST /_admin/reset,
// the website side: POST /_admin/web-create (JSON body: id?, start, end, title, subtitle?, kind?, fileId?, scene?, inPointMs?, outPointMs?, updatedAt?),
// POST /_admin/web-edit (JSON body: id and the fields to change, updatedAt? defaults to now), POST /_admin/web-delete?id=..&at=ISO,
// POST /_admin/scopes?list=schedule,now-airing (take scopes away from the key), POST /_admin/skew?ms=N (the site's clock is N ms off).
// Flags: --state FILE keeps the library and the synced schedule in a file across restarts, --keep-log appends to the log.
// Log: _test/mock-site-<port>.jsonl, one line per request, the key reduced to its last 4 characters.
import { appendFileSync, existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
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
const keys = new Map([[kKey, { channelId: kChannel, channelName: kName, label: kLabel, revoked: false, scopes: ["schedule", "now-airing", "library", "sync"] }]]);
const stateFile = flag("--state");
const keepLog = args.includes("--keep-log");

const test = join(resolve(dirname(fileURLToPath(import.meta.url)), ".."), "_test");
mkdirSync(test, { recursive: true });
const logFile = join(test, `mock-site-${port}.jsonl`);
if (!keepLog) writeFileSync(logFile, "");

let store = []; // items stored for the channel (v1 window publishing)
let library = { folders: [], scenes: [], files: [], receivedAt: null, missing: 0 }; // phase 2
let rows = new Map(); // phase 2 synced schedule: id -> { id, start, end, title, subtitle, kind, fileId, inPointMs, outPointMs, scene, updatedAt, deletedAt, origin, seq }
let seq = 0;
let skewMs = 0;
const nowMs = () => Date.now() + skewMs;
if (stateFile && existsSync(stateFile)) {
	try {
		const s = JSON.parse(readFileSync(stateFile, "utf8"));
		library = s.library; rows = new Map(s.rows); seq = s.seq;
	} catch {}
}
const persist = () => { if (stateFile) writeFileSync(stateFile, JSON.stringify({ library, rows: [...rows], seq })); };
const cursorOf = (n) => Buffer.from("c1." + Math.max(0, Math.floor(n))).toString("base64url");
const seqOf = (c) => { try { const m = /^c1\.(\d{1,15})$/.exec(Buffer.from(c, "base64url").toString("utf8")); return m ? Number(m[1]) : null; } catch { return null; } };
let nowAiring = null;
let failNext = { n: 0, status: 503 };
let rateNext = { n: 0, retryAfter: 3 };
let failSync = { n: 0, status: 503 };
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

// ---------------------------------------------------------------------------------- phase 2 rules (as the evotv.co validators)
const MAX_DURATION_MS = 7 * 24 * 3600000;
const safeRel = (p) => typeof p === "string" && p.length > 0 && p.length <= 1000 && !p.includes("\\") && !p.includes("\0") && !p.startsWith("/") && !/^[A-Za-z]:/.test(p) && !p.split("/").some((s) => s === ".." || s === "" || s === ".");
const plainName = (n, max) => typeof n === "string" && n.trim().length > 0 && n.length <= max && !/[\/\u0000]/.test(n) && !/^[A-Za-z]:/.test(n) && n !== "." && n !== "..";
const int = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;

function validateLibrary(b) {
	const bad = (m) => ({ error: m });
	if (b === null || typeof b !== "object" || Array.isArray(b)) return bad("body: The body must be a JSON object.");
	if (b.format !== "evotv-playout-library") return bad("format: must be evotv-playout-library");
	if (b.version !== 1) return bad("version: must be 1");
	if (b.generatedAt !== undefined && !iso(b.generatedAt)) return bad("generatedAt: must be an ISO 8601 date and time");
	if (!Array.isArray(b.folders) || b.folders.length > 500) return bad("folders: must be a list of at most 500");
	const fids = new Set();
	for (const [i, f] of b.folders.entries()) {
		if (!f || typeof f.id !== "string" || !f.id || f.id.length > 100) return bad(`folders.${i}.id: required`);
		if (!plainName(f.label, 200)) return bad(`folders.${i}.label: must be a plain name, not a path (no slashes, no drive letter)`);
		if (fids.has(f.id)) return bad(`folders: duplicate id "${f.id}"`);
		fids.add(f.id);
	}
	const scenes = b.scenes ?? [];
	if (!Array.isArray(scenes) || scenes.length > 500 || scenes.some((s) => typeof s !== "string" || !s || s.length > 200)) return bad("scenes: must be a list of names");
	if (!Array.isArray(b.files)) return bad("files: must be a list");
	if (b.files.length > 20000) return bad("files: more than 20000 files in one request");
	const seen = new Set();
	for (const [i, f] of b.files.entries()) {
		if (!f || typeof f !== "object") return bad(`files.${i}: must be an object`);
		if (typeof f.id !== "string" || !f.id || f.id.length > 100) return bad(`files.${i}.id: required`);
		if (typeof f.folderId !== "string" || !fids.has(f.folderId)) return bad(`files.${i}: folderId "${f.folderId}" is not in folders`);
		if (!safeRel(f.relativePath)) return bad(`files.${i}.relativePath: must be a relative path with forward slashes, no drive letter and nothing above the shared folder`);
		if (!plainName(f.name, 300)) return bad(`files.${i}.name: must be a plain name, not a path (no slashes, no drive letter)`);
		if (!int(f.durationMs, 0, MAX_DURATION_MS)) return bad(`files.${i}.durationMs: invalid`);
		if (f.sizeBytes !== undefined && !int(f.sizeBytes, 0, Number.MAX_SAFE_INTEGER)) return bad(`files.${i}.sizeBytes: invalid`);
		if (f.modifiedAt !== undefined && !iso(f.modifiedAt)) return bad(`files.${i}.modifiedAt: must be an ISO 8601 date and time`);
		if (seen.has(f.id)) return bad(`files.${i}: duplicate id "${f.id}"`);
		seen.add(f.id);
	}
	return { ok: true };
}

function validateChanges(b, now) {
	const bad = (m) => ({ error: m });
	if (b === null || typeof b !== "object" || Array.isArray(b)) return bad("body: The body must be a JSON object.");
	const items = b.items ?? [], dels = b.deletions ?? [];
	if (!Array.isArray(items) || items.length > 5000) return bad("items: at most 5000");
	if (!Array.isArray(dels) || dels.length > 5000) return bad("deletions: at most 5000");
	if (b.generatedAt !== undefined && !iso(b.generatedAt)) return bad("generatedAt: must be an ISO 8601 date and time");
	const seen = new Set();
	const out = [];
	for (const [i, it] of items.entries()) {
		const at = `items.${i}`;
		if (!it || typeof it !== "object") return bad(`${at}: must be an object`);
		if (typeof it.id !== "string" || !it.id || it.id.length > 100) return bad(`${at}.id: required`);
		if (seen.has(it.id)) return bad(`${at}: duplicate id (an item id is one programme)`);
		seen.add(it.id);
		if (!iso(it.start) || !iso(it.end)) return bad(`${at}: start and end must be ISO 8601 dates and times`);
		if (typeof it.title !== "string" || it.title.length < 1 || it.title.length > 200) return bad(`${at}.title: 1 to 200 characters`);
		if (it.subtitle != null && (typeof it.subtitle !== "string" || it.subtitle.length > 300)) return bad(`${at}.subtitle: 0 to 300 characters`);
		if (it.kind !== "file" && it.kind !== "live") return bad(`${at}.kind: file or live`);
		if (it.fileId != null && (typeof it.fileId !== "string" || !it.fileId || it.fileId.length > 100)) return bad(`${at}.fileId: invalid`);
		const inMs = it.inPointMs ?? 0, outMs = it.outPointMs ?? 0;
		if (!int(inMs, 0, MAX_DURATION_MS) || !int(outMs, 0, MAX_DURATION_MS)) return bad(`${at}: in and out points invalid`);
		if (it.scene != null && (typeof it.scene !== "string" || !it.scene || it.scene.length > 200)) return bad(`${at}.scene: invalid`);
		if (!iso(it.updatedAt)) return bad(`${at}.updatedAt: must be an ISO 8601 date and time`);
		const s = Date.parse(it.start), e = Date.parse(it.end);
		if (!(e > s)) return bad(`${at}: end must be after start`);
		if (e - s > 72 * 3600000) return bad(`${at}: a programme may not be longer than 72 hours`);
		if (it.kind === "live" && it.fileId) return bad(`${at}: a live block has no file`);
		if (it.kind === "file" && it.scene) return bad(`${at}: a file programme has no scene`);
		if (outMs !== 0 && outMs <= inMs) return bad(`${at}: outPointMs must be after inPointMs (0 means play to the end)`);
		out.push({ id: it.id, start: new Date(s).toISOString(), end: new Date(e).toISOString(), title: it.title, subtitle: it.subtitle ?? "", kind: it.kind, fileId: it.fileId ?? null, inPointMs: inMs, outPointMs: outMs, scene: it.scene ?? null, updatedAtMs: Math.min(Date.parse(it.updatedAt), now) });
	}
	const gone = new Set();
	const deletions = [];
	for (const [i, d] of dels.entries()) {
		if (!d || typeof d.id !== "string" || !d.id || d.id.length > 100) return bad(`deletions.${i}.id: required`);
		if (!iso(d.deletedAt)) return bad(`deletions.${i}.deletedAt: must be an ISO 8601 date and time`);
		if (seen.has(d.id)) return bad(`deletions.${i}: id is also in items (send one or the other)`);
		if (gone.has(d.id)) return bad(`deletions.${i}: duplicate id`);
		gone.add(d.id);
		deletions.push({ id: d.id, deletedAtMs: Math.min(Date.parse(d.deletedAt), now) });
	}
	return { items: out, deletions };
}

const publicRow = (r) => ({ id: r.id, start: r.start, end: r.end, title: r.title, subtitle: r.subtitle, kind: r.kind, fileId: r.fileId, inPointMs: r.inPointMs, outPointMs: r.outPointMs, scene: r.scene, updatedAt: r.updatedAt, deletedAt: r.deletedAt, origin: r.origin });
const timeOf = (r) => Date.parse(r.updatedAt);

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
			else if (op === "fail-sync") failSync = { n: Number(url.searchParams.get("n") || 1), status: Number(url.searchParams.get("status") || 503) };
			else if (op === "rate") rateNext = { n: Number(url.searchParams.get("n") || 1), retryAfter: Number(url.searchParams.get("retryAfter") || 3) };
			else if (op === "reset") { store = []; nowAiring = null; library = { folders: [], scenes: [], files: [], receivedAt: null, missing: 0 }; rows = new Map(); seq = 0; persist(); }
			else if (op === "scopes") { for (const k of keys.values()) k.scopes = (url.searchParams.get("list") || "").split(",").filter(Boolean); }
			else if (op === "skew") skewMs = Number(url.searchParams.get("ms") || 0);
			else if (op === "web-create" || op === "web-edit") {
				let b = {};
				try { b = JSON.parse(raw); } catch {}
				const at = b.updatedAt || new Date(nowMs()).toISOString();
				const cur = b.id ? rows.get(b.id) : null;
				if (op === "web-edit" && !cur) { res.writeHead(404, { "content-type": "application/json" }); res.end("{}"); return done({ httpStatus: 404, admin: op }); }
				const id = b.id || "web-" + Math.random().toString(36).slice(2, 10);
				rows.set(id, {
					id, start: b.start ?? cur?.start, end: b.end ?? cur?.end, title: b.title ?? cur?.title ?? "Untitled", subtitle: b.subtitle ?? cur?.subtitle ?? "",
					kind: b.kind ?? cur?.kind ?? "file", fileId: "fileId" in b ? b.fileId : (cur?.fileId ?? null), inPointMs: b.inPointMs ?? cur?.inPointMs ?? 0,
					outPointMs: b.outPointMs ?? cur?.outPointMs ?? 0, scene: "scene" in b ? b.scene : (cur?.scene ?? null),
					updatedAt: at, deletedAt: null, origin: "website", seq: ++seq,
				});
				persist();
			} else if (op === "web-delete") {
				const cur = rows.get(url.searchParams.get("id"));
				if (cur) { const at = url.searchParams.get("at") || new Date(nowMs()).toISOString(); cur.deletedAt = at; cur.updatedAt = at; cur.origin = "website"; cur.seq = ++seq; persist(); }
			}
			res.writeHead(200, { "content-type": "application/json" });
			res.end(JSON.stringify({ revoked: [...keys.values()].map((k) => k.revoked), stored: store.length, store, nowAiring, failNext, rateNext, library, rows: [...rows.values()].map(publicRow), seq }));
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
			return done(envelope(res, 200, { channel: { id: key.channelId, name: key.channelName }, keyLabel: key.label, scopes: key.scopes }, "ok"));

		// ---- phase 2
		const needScope = (s) => (key.scopes.includes(s) ? null : envelope(res, 403, null, `This key is not allowed to use "${s}". Ask an admin for a key with that scope.`, "FORBIDDEN_CHANNEL"));
		if (route === "library" && req.method === "POST") {
			const denied = needScope("library");
			if (denied) return done(denied);
			if (Buffer.byteLength(raw) > 8 * 1024 * 1024) return done(envelope(res, 422, null, "The request body is too large.", "INVALID_BODY"));
			let b;
			try { b = JSON.parse(raw); } catch { return done(envelope(res, 422, null, "The body is not valid JSON.", "INVALID_BODY")); }
			const v = validateLibrary(b);
			if (v.error) return done(envelope(res, 422, null, v.error, "INVALID_BODY"), { bytes: Buffer.byteLength(raw) });
			const listed = new Set(b.files.map((f) => f.id));
			const missing = (library.files ?? []).filter((f) => !listed.has(f.id)).length;
			library = { folders: b.folders, scenes: [...new Set(b.scenes ?? [])], files: b.files, receivedAt: new Date(nowMs()).toISOString(), missing };
			persist();
			return done(envelope(res, 200, { files: b.files.length, missing }, "Stored."), { libraryFiles: b.files.length, folders: b.folders.length, scenes: library.scenes, bytes: Buffer.byteLength(raw), body: { ...b, files: b.files.length > 20 ? `${b.files.length} files` : b.files } });
		}
		if (route === "schedule/changes" && req.method === "GET") {
			const denied = needScope("sync");
			if (denied) return done(denied);
			const from = Date.parse(url.searchParams.get("from") || ""), to = Date.parse(url.searchParams.get("to") || "");
			if (!(from >= 0) || !(to > from)) return done(envelope(res, 422, null, "from and to must be ISO times, to after from", "INVALID_BODY"));
			if (to - from > 62 * 86400000) return done(envelope(res, 422, null, "the window may not be longer than 62 days", "INVALID_BODY"));
			const sinceRaw = url.searchParams.get("since");
			const since = sinceRaw ? seqOf(sinceRaw) : null;
			if (sinceRaw && since == null) return done(envelope(res, 422, null, "since: not a cursor this server issued", "INVALID_BODY"));
			const head = seq;
			const hit = [...rows.values()].filter((r) => Date.parse(r.start) >= from && Date.parse(r.start) < to && (since == null || r.seq > since)).sort((a, b) => a.seq - b.seq).slice(0, 5000);
			const cursor = hit.length ? hit[hit.length - 1].seq : (since ?? head);
			return done(envelope(res, 200, { cursor: cursorOf(cursor), items: hit.map(publicRow) }, "ok"), { since: since, items: hit.length, cursor: cursorOf(cursor) });
		}
		if (route === "schedule/changes" && req.method === "POST") {
			const denied = needScope("sync");
			if (denied) return done(denied);
			if (failSync.n > 0) { failSync.n--; return done(envelope(res, failSync.status, null, "The site had a problem.", "SERVER_ERROR")); }
			if (Buffer.byteLength(raw) > 2500000) return done(envelope(res, 422, null, "The request body is too large.", "INVALID_BODY"));
			let b;
			try { b = JSON.parse(raw); } catch { return done(envelope(res, 422, null, "The body is not valid JSON.", "INVALID_BODY")); }
			const now = nowMs();
			const v = validateChanges(b, now);
			if (v.error) return done(envelope(res, 422, null, v.error, "INVALID_BODY"), { body: b });
			const named = v.items.filter((i) => i.scene);
			const sceneSet = new Set(library.scenes ?? []);
			const badScene = named.find((i) => !sceneSet.has(i.scene));
			if (badScene) return done(envelope(res, 422, null, `item ${badScene.id}: scene "${badScene.scene}" is not one of the scenes reported with the library`, "INVALID_BODY"), { body: b });
			const cursor = seq; // the position just before this push
			const applied = [], lost = [];
			for (const it of v.items) {
				const cur = rows.get(it.id);
				const t = it.updatedAtMs;
				if (cur && !(t > timeOf(cur))) { lost.push(it.id); continue; } // strictly newer wins, an exact tie keeps the server copy
				rows.set(it.id, { id: it.id, start: it.start, end: it.end, title: it.title, subtitle: it.subtitle, kind: it.kind, fileId: it.fileId, inPointMs: it.inPointMs, outPointMs: it.outPointMs, scene: it.scene, updatedAt: new Date(t).toISOString(), deletedAt: null, origin: "plugin", seq: ++seq });
				applied.push(it.id);
			}
			for (const d of v.deletions) {
				const cur = rows.get(d.id);
				if (cur && !cur.deletedAt && d.deletedAtMs > timeOf(cur)) { const at = new Date(d.deletedAtMs).toISOString(); cur.deletedAt = at; cur.updatedAt = at; cur.origin = "plugin"; cur.seq = ++seq; applied.push(d.id); continue; }
				if (!cur || cur.deletedAt) { applied.push(d.id); continue; } // nothing stored, or already deleted: converged
				lost.push(d.id);
			}
			persist();
			const rejected = lost.map((id) => ({ id, reason: "older", current: publicRow(rows.get(id)) }));
			return done(envelope(res, 200, { cursor: cursorOf(cursor), applied, rejected }, `Applied ${applied.length}, kept the server copy of ${rejected.length}.`),
				{ items: v.items.length, deletions: v.deletions.length, applied: applied.length, rejected: rejected.length, itemIds: v.items.map((i) => i.id), titles: v.items.map((i) => i.title), body: b });
		}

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
