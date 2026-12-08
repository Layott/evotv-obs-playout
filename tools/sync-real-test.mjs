// End to end proof of the media library and the two way sync against the REAL evotv.co server code, run locally
// (backend `pnpm dev` on 127.0.0.1:3060 with its dev Postgres on 55432). Never production: the address must be loopback.
// The website's side goes through the admin HTTP API exactly as the dashboard does, signed in as a local test admin.
// The plugin runs in the PORTABLE OBS 33.0.3 (never the installed OBS).
//
//   EVO_ADMIN_EMAIL=you@example.test EVO_ADMIN_PASSWORD_FILE=C:/path/pw.txt node tools/sync-real-test.mjs
//   (optional: EVO_BASE=http://127.0.0.1:3060  EVO_STREAM=channel_main)
// Then: node tools/check.mjs sync-real
//
//   ... node tools/sync-real-test.mjs ui     the same set up, then OBS (not streaming) stays open for a hand walk of the
//                                            dock and of the website's admin pages, until: node tools/sync-real-test.mjs stop
//
// Round 1 (OBS streaming, about 3 minutes): the library arrives; two programmes made in the plugin reach the website
// with their file id; the website adds a file programme and a live programme, edits one and deletes a plugin
// programme; the plugin pulls all of it and airs the website programme (picture checked by colour) and the live scene.
// Round 2 (offline edits): with OBS closed, the PC's schedule is edited (as an operator would, the file is the store)
// and the website edits too, in a set order, then OBS starts again: per programme the later change must win on both
// sides, the PC's deletion reaches the website, and the website's later edit reaches the PC.
// Then the raw API: an older edit is refused with the website's copy, the full pull lists tombstones, the public guide
// shows the synced programme. The key is revoked and the day handed back at the end.
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createHash, randomUUID } from "node:crypto";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const BASE = (process.env.EVO_BASE || "http://127.0.0.1:3060").replace(/\/+$/, "");
const STREAM = process.env.EVO_STREAM || "channel_main";
const LIB = join(test, "sync-lib");
const FOLDER_ID = "f0c0ffee0002";
const DEST_ID = "22222222-3333-4444-5555-666666666666";
const EVID = join(test, "sync-real-evidence.json");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const fid = (rel) => createHash("sha1").update((FOLDER_ID + "/" + rel).toLowerCase()).digest("hex");
const IDS = { a: fid("season 1/clip-a-red.mp4"), b: fid("season 1/clip-b-green.mp4"), c: fid("season 1/clip-c-blue.mp4") };
const iso = (ms) => new Date(ms).toISOString();
const lagosDay = (ms) => new Date(ms + 3600000).toISOString().slice(0, 10); // Africa/Lagos is UTC+1 all year
const MODE = process.argv[2] || "run";
const STOP = join(test, "sync-real.stop");
if (MODE === "stop") {
	mkdirSync(test, { recursive: true });
	writeFileSync(STOP, "stop");
	console.log("stop requested");
	process.exit(0);
}
if (!["run", "ui"].includes(MODE)) {
	console.log("usage: node tools/sync-real-test.mjs [run|ui|stop]");
	process.exit(2);
}
const ev = {};
const note = (k, v) => {
	ev[k] = v;
	console.log((v === true ? "ok   " : "FAIL ") + k + (v === true ? "" : " = " + JSON.stringify(v)));
};

const host = new URL(BASE).hostname;
if (!["127.0.0.1", "localhost", "::1"].includes(host)) throw new Error("refusing a non loopback website: " + BASE);
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);
const email = process.env.EVO_ADMIN_EMAIL;
const pwFile = process.env.EVO_ADMIN_PASSWORD_FILE;
if (!email || !pwFile) throw new Error("set EVO_ADMIN_EMAIL and EVO_ADMIN_PASSWORD_FILE (a local test admin)");
const password = readFileSync(pwFile, "utf8").trim();

// ------------------------------------------------------------------------------------------------- the website side
let cookie = "";
async function signIn() {
	const r = await fetch(BASE + "/api/auth/sign-in/email", {
		method: "POST",
		headers: { "Content-Type": "application/json", Origin: BASE },
		body: JSON.stringify({ email, password }),
	});
	if (!r.ok) throw new Error("sign in failed: " + r.status + " " + (await r.text()).slice(0, 200));
	cookie = r.headers.getSetCookie().map((c) => c.split(";")[0]).join("; ");
}
async function admin(method, path, body) {
	const r = await fetch(BASE + path, {
		method,
		headers: { Cookie: cookie, Origin: BASE, ...(body ? { "Content-Type": "application/json" } : {}) },
		body: body ? JSON.stringify(body) : undefined,
	});
	const text = await r.text();
	let json = null;
	try {
		json = JSON.parse(text);
	} catch {}
	if (!r.ok) throw new Error(`${method} ${path} -> ${r.status} ${text.slice(0, 300)}`);
	return json;
}
async function playout(method, path, key, body) {
	const r = await fetch(BASE + path, {
		method,
		headers: { Authorization: "Bearer " + key, ...(body ? { "Content-Type": "application/json" } : {}) },
		body: body ? JSON.stringify(body) : undefined,
	});
	return { status: r.status, json: await r.json().catch(() => null) };
}
// Hands the given days back to the weekly rotation and revokes the key. Signs in again first: a session made at the
// start can be gone by the end of a long hand walk. Says what actually happened, never what was meant to.
async function cleanup(keyId, msList) {
	await signIn().catch((e) => console.log("cleanup sign in: " + e.message));
	const out = [];
	for (const d of [...new Set(msList.map(lagosDay))]) {
		const ok = await admin("DELETE", `/api/admin/playout-schedule?streamId=${STREAM}&date=${d}`).then(() => true, (e) => (console.log("hand back " + d + ": " + e.message), false));
		out.push((ok ? "handed back " : "NOT handed back ") + d);
	}
	const revoked = await admin("DELETE", `/api/admin/playout-keys/${keyId}`).then(() => true, (e) => (console.log("revoke: " + e.message), false));
	out.push(revoked ? "key revoked" : "key NOT revoked");
	console.log("cleanup: " + out.join(", "));
	return revoked;
}
const dayItems = async (ms) => (await admin("GET", `/api/admin/playout-schedule?streamId=${STREAM}&date=${lagosDay(ms)}`)).items;
async function websiteItems(msList) {
	const days = [...new Set(msList.map(lagosDay))];
	const out = [];
	for (const d of days) out.push(...(await admin("GET", `/api/admin/playout-schedule?streamId=${STREAM}&date=${d}`)).items);
	return out;
}
const dpapi = (plain) =>
	execFileSync("powershell", ["-NoProfile", "-Command",
		"Add-Type -AssemblyName System.Security; [Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($env:EVO_TEST_SECRET),$null,'CurrentUser'))"],
		{ encoding: "utf8", env: { ...process.env, EVO_TEST_SECRET: plain } }).trim();

// --------------------------------------------------------------------------------------------------- OBS handling
let child = null;
let listener = null;
async function startObs(streaming, rec) {
	if (streaming) {
		listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", rec], { stdio: "inherit" });
		await sleep(1500);
	}
	const args = ["--portable", "--multi", "--disable-shutdown-check", ...(streaming ? ["--startstreaming"] : [])];
	child = spawn(exe, args, { cwd: join(obs, "bin", "64bit"), stdio: "ignore" });
	child.on("exit", (c) => console.log("OBS exited with " + c));
	console.log("OBS pid " + child.pid + (streaming ? " (streaming)" : ""));
}
async function stopObs() {
	spawnSync("taskkill", ["/PID", String(child.pid)]); // the polite way: OBS stops the stream and exits cleanly
	for (let i = 0; i < 30 && child.exitCode === null; i++) await sleep(1000);
	if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
	await sleep(2500);
	if (listener) {
		listener.kill();
		listener = null;
	}
}
const readRundown = () => JSON.parse(readFileSync(join(cfg, "rundown.json"), "utf8"));
const obsLogDir = join(obs, "config", "obs-studio", "logs");

// --------------------------------------------------------------------------------------------------------- setup
mkdirSync(join(LIB, "Season 1"), { recursive: true });
for (const n of ["clip-a-red", "clip-b-green", "clip-c-blue"])
	if (!existsSync(join(LIB, "Season 1", n + ".mp4"))) copyFileSync(join(test, "clips", n + ".mp4"), join(LIB, "Season 1", n + ".mp4"));
writeFileSync(join(LIB, "notes.txt"), "not a video");
mkdirSync(cfg, { recursive: true });
for (const f of [`sync-${DEST_ID}.json`, "library-cache.json"]) rmSync(join(cfg, f), { force: true });

await signIn();
console.log("signed in to " + BASE + " as the local test admin");
const T = Date.now();
const made = await admin("POST", "/api/admin/playout-keys", { label: "sync-real test " + iso(T), streamId: STREAM, scopes: ["schedule", "now-airing", "library", "sync"] });
const KEY = made.key;
const KEY_ID = made.record.id;
console.log("key made: ..." + KEY.slice(-4));
const who = await playout("GET", "/api/playout/v1/whoami", KEY);
note("whoami lists four scopes", who.status === 200 && ["schedule", "now-airing", "library", "sync"].every((s) => who.json?.data?.scopes?.includes(s)) || who);

const fileA = join(LIB, "Season 1", "clip-a-red.mp4").replaceAll("\\", "/");
const localA = { id: randomUUID(), start: iso(T + 75000), durationMs: 25000, kind: "file", path: fileA, scene: "", inPointMs: 0, outPointMs: 0, fileLengthMs: 30000, title: "Plugin A (red)", subtitle: "made in the plugin", updatedAt: iso(T - 60000) };
const localX = { ...localA, id: randomUUID(), start: iso(T + 600000), title: "Plugin X (the website deletes it)", subtitle: "" };
const settings = {
	fillerPath: join(test, "clips", "filler-grey.mp4").replaceAll("\\", "/"), fillerTitle: "EVO TV", automation: true, gapMinutes: 5, version: 2,
	destinations: [{ id: DEST_ID, name: "evotv.co (local)", baseUrl: BASE, keyDpapi: dpapi(KEY), keyLast4: KEY.slice(-4), enabled: true, sendSchedule: false, sendNowAiring: true, daysAhead: 14, legacy: false, shareLibrary: true, twoWaySync: true }],
	sharedFolders: [{ id: FOLDER_ID, path: LIB.replaceAll("\\", "/"), label: "sync-lib" }],
	folderIds: { [LIB.replaceAll("\\", "/").toLowerCase()]: FOLDER_ID },
	xmltv: { on: false, folder: "", channel: "EVO TV", days: 14 },
};
const neverStored = randomUUID();
writeFileSync(join(cfg, "settings.json"), JSON.stringify(settings, null, 2));
writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 3, items: [localA, localX], tombstones: [{ id: neverStored, deletedAt: iso(T - 30000) }] }, null, 2));

// --------------------------------------------------------------------------------------------- hand walk mode
if (MODE === "ui") {
	rmSync(STOP, { force: true });
	await startObs(false);
	console.log("OBS is open for the hand walk; key ..." + KEY.slice(-4) + " on " + STREAM + ". End with: node tools/sync-real-test.mjs stop");
	while (!existsSync(STOP)) await sleep(1000);
	await stopObs();
	copyFileSync(join(cfg, "rundown.json"), join(test, "sync-real-ui-rundown.json"));
	await cleanup(KEY_ID, [T, Date.now(), Date.now() + 86400000]);
	rmSync(STOP, { force: true });
	console.log("hand walk ended");
	process.exit(0);
}

// ------------------------------------------------------------------------------------------------------ round 1
const rec = join(test, "rec-sync-real.flv");
await startObs(true, rec);
let lib = null;
for (let i = 0; i < 60; i++) {
	await sleep(1000);
	lib = await admin("GET", `/api/admin/playout-library?streamId=${STREAM}`).catch(() => null);
	if (lib?.folders?.some((f) => f.id === FOLDER_ID && f.files.length === 3)) break;
}
const folder = lib?.folders?.find((f) => f.id === FOLDER_ID);
note("library stored on the website: 3 files, ids are sha1(folderId/relativePath)", !!folder && folder.files.length === 3 && folder.files.every((f) => Object.values(IDS).includes(f.fileId)) || folder);
note("library names only (no path, drive or user name)", !!folder && !/[A-Za-z]:[\\/]|Sweez|LAYO|_test|\\/.test(JSON.stringify(folder)) && folder.label === "sync-lib");
note("OBS scenes reached the website", Array.isArray(lib?.scenes) && lib.scenes.includes("Test Live") || lib?.scenes);

let onSite = [];
for (let i = 0; i < 40; i++) {
	onSite = await websiteItems([T, T + 600000]);
	if (onSite.some((x) => x.id === localA.id) && onSite.some((x) => x.id === localX.id)) break;
	await sleep(1000);
}
const aOnSite = onSite.find((x) => x.id === localA.id);
note("plugin programme reached the website with its file id", !!aOnSite && aOnSite.fileId === IDS.a && aOnSite.origin === "plugin" && aOnSite.kind === "file" || aOnSite);
note("plugin programme kept its own change time", !!aOnSite && aOnSite.updatedAt === localA.updatedAt || aOnSite?.updatedAt);

const webB = (await admin("POST", "/api/admin/playout-schedule", { streamId: STREAM, kind: "file", fileId: IDS.b, start: iso(T + 115000), end: iso(T + 140000), title: "Web B", subtitle: "from the website" })).item;
const webLive = (await admin("POST", "/api/admin/playout-schedule", { streamId: STREAM, kind: "live", scene: "Test Live", start: iso(T + 150000), end: iso(T + 165000), title: "Web Live", subtitle: "a live block" })).item;
const webGone = (await admin("POST", "/api/admin/playout-schedule", { streamId: STREAM, kind: "file", fileId: IDS.c, start: iso(T + 700000), end: iso(T + 720000), title: "Web Gone (the PC deletes it offline)", subtitle: "" })).item;
await sleep(1200);
await admin("PATCH", `/api/admin/playout-schedule/${webB.id}`, { streamId: STREAM, title: "Web B edited" });
await admin("DELETE", `/api/admin/playout-schedule/${localX.id}?streamId=${STREAM}`);
console.log("website programmes made at +" + Math.round((Date.now() - T) / 1000) + " s");

await sleep(Math.max(0, T + 172000 - Date.now()));
const rd1 = readRundown();
await stopObs();
const r1 = readRundown(); // saved again at exit
const find = (rd, id) => rd.items.find((x) => x.id === id);
const b1 = find(r1, webB.id);
note("website programme pulled with its edit and mapped to the shared file", !!b1 && b1.title === "Web B edited" && /Season 1\/clip-b-green\.mp4$/i.test(b1.path.replaceAll("\\", "/")) && b1.fileId === IDS.b || b1);
const live1 = find(r1, webLive.id);
note("website live programme pulled with its scene", !!live1 && live1.kind === "live" && live1.scene === "Test Live" || live1);
note("website deletion of a plugin programme reached the PC", !find(r1, localX.id) && !find(rd1, localX.id) && (r1.tombstones || []).some((t) => t.id === localX.id));
note("PC tombstone for a programme the website never had was accepted (no refusal kept)", (() => {
	const st = existsSync(join(cfg, `sync-${DEST_ID}.json`)) ? JSON.parse(readFileSync(join(cfg, `sync-${DEST_ID}.json`), "utf8")) : {};
	return st.knownGone?.[neverStored] !== undefined && Object.keys(st.refused || {}).length === 0 || st;
})());

// --------------------------------------------------------------------------------------------- round 2: offline edits
// Order of events (each a second or more apart, so the times are unambiguous):
//   t0  website edits Web Live's subtitle
//   t1  the PC (offline) edits Web Live and Web B, and deletes Web Gone
//   t2  website edits Web B again
// Expected: Web Live = the PC's version (t1 > t0), Web B = the website's (t2 > t1), Web Gone deleted everywhere.
await admin("PATCH", `/api/admin/playout-schedule/${webLive.id}`, { streamId: STREAM, subtitle: "website edit t0" });
await sleep(1500);
const t1 = Date.now();
const r = readRundown();
for (const it of r.items) {
	if (it.id === webLive.id) Object.assign(it, { title: "Web Live (PC offline edit t1)", subtitle: "PC subtitle t1", updatedAt: iso(t1) });
	if (it.id === webB.id) Object.assign(it, { title: "Web B (PC offline edit t1)", updatedAt: iso(t1) });
}
r.items = r.items.filter((it) => it.id !== webGone.id);
r.tombstones = [...(r.tombstones || []), { id: webGone.id, deletedAt: iso(t1) }];
writeFileSync(join(cfg, "rundown.json"), JSON.stringify(r, null, 2));
await sleep(1500);
await admin("PATCH", `/api/admin/playout-schedule/${webB.id}`, { streamId: STREAM, title: "Web B (website edit t2)" });
console.log("offline edits made; starting OBS again");

await startObs(false);
let site2 = [];
for (let i = 0; i < 45; i++) {
	await sleep(1000);
	site2 = await websiteItems([T, T + 700000]);
	const live = site2.find((x) => x.id === webLive.id);
	if (live?.title === "Web Live (PC offline edit t1)" && !site2.some((x) => x.id === webGone.id)) break;
}
await sleep(12000); // one more pull cycle so the PC has the website's later edit
await stopObs();
const r2 = readRundown();
const live2 = site2.find((x) => x.id === webLive.id);
note("later PC edit won on the website (whole programme, the earlier website subtitle replaced)", !!live2 && live2.title === "Web Live (PC offline edit t1)" && live2.subtitle === "PC subtitle t1" && live2.origin === "plugin" || live2);
const b2site = site2.find((x) => x.id === webB.id);
note("later website edit kept on the website", !!b2site && b2site.title === "Web B (website edit t2)" || b2site);
note("later website edit reached the PC", find(r2, webB.id)?.title === "Web B (website edit t2)" || find(r2, webB.id));
note("PC deletion made offline reached the website", !site2.some((x) => x.id === webGone.id));
note("PC kept its own later edit", find(r2, webLive.id)?.title === "Web Live (PC offline edit t1)" || find(r2, webLive.id));

// ------------------------------------------------------------------------------------------------- the raw contract
const from = iso(T - 3600000), to = iso(T + 2 * 86400000);
const older = { id: webB.id, start: iso(T + 115000), end: iso(T + 140000), title: "an older edit", subtitle: "", kind: "file", fileId: IDS.b, inPointMs: 0, outPointMs: 0, scene: null, updatedAt: iso(T - 3600000) };
const rej = await playout("POST", "/api/playout/v1/schedule/changes", KEY, { generatedAt: iso(Date.now()), items: [older], deletions: [] });
const cur = rej.json?.data?.rejected?.[0];
note("an older edit is refused with reason older and the website's copy", rej.status === 200 && cur?.id === webB.id && cur?.reason === "older" && cur?.current?.title === "Web B (website edit t2)" && !!cur?.current?.updatedAt && !!cur?.current?.start || rej);
const full = await playout("GET", `/api/playout/v1/schedule/changes?from=${encodeURIComponent(from)}&to=${encodeURIComponent(to)}`, KEY);
const items = full.json?.data?.items || [];
note("full pull lists the tombstones (deletedAt set)", full.status === 200 && items.some((x) => x.id === webGone.id && x.deletedAt) && items.some((x) => x.id === localX.id && x.deletedAt) || full.status);
note("full pull has a cursor", typeof full.json?.data?.cursor === "string" && full.json.data.cursor.length > 0);
const again = await playout("GET", `/api/playout/v1/schedule/changes?since=${encodeURIComponent(full.json?.data?.cursor || "")}&from=${encodeURIComponent(from)}&to=${encodeURIComponent(to)}`, KEY);
note("a pull from the newest cursor is empty", again.status === 200 && (again.json?.data?.items || []).length === 0 || again.json);
const guide = await fetch(`${BASE}/api/schedule?date=${lagosDay(T + 115000)}`).then((x) => x.json());
note("public guide shows the synced programme", JSON.stringify(guide).includes("Web B (website edit t2)"));

// ------------------------------------------------------------------------------------------------------- cleanup
await cleanup(KEY_ID, [T, T + 700000]);
const afterRevoke = await playout("GET", "/api/playout/v1/whoami", KEY);
note("revoked key is refused at once", afterRevoke.status === 401);

writeFileSync(EVID, JSON.stringify({ at: iso(T), base: BASE, stream: STREAM, ids: { localA: localA.id, webB: webB.id, webLive: webLive.id }, checks: ev }, null, 2));
const fails = Object.entries(ev).filter(([, v]) => v !== true).length;
console.log(`done: ${Object.keys(ev).length - fails} of ${Object.keys(ev).length} observations held`);
