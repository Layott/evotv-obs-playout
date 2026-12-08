// Live proof of the media library and the two way sync in the PORTABLE OBS 33.0.3 (never the installed OBS), against
// tools/mock-site.mjs on the loopback address. Nothing is ever sent to evotv.co.
//
//   node tools/sync-test.mjs main    headless run of about 5 minutes: the library arrives, a plugin programme reaches the site,
//                                    website programmes appear and air (right file, filler for a missing file, a live scene)
//   node tools/sync-test.mjs ui      OBS and the mock stay up until _test/sync-test.stop exists, so the dock can be edited
//                                    by hand or by tools/dock-press.ps1 (edit in the dock, offline spell, conflicts)
//   node tools/sync-test.mjs stop    ends a "ui" run
//   node tools/sync-test.mjs prepare prepares the portable OBS and the mock state only (no launch)
// Then: node tools/check.mjs sync-live
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { createHash } from "node:crypto";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const phase = process.argv[2];
const PORT = 8090;
const KEY = "evo_pk_test_0123456789abcdef";
const STOP = join(test, "sync-test.stop");
const STATE = join(test, "sync-mock-state.json");
const LIB = join(test, "sync-lib");
const FOLDER_ID = "f0c0ffee0001";
const DEST_ID = "11111111-2222-3333-4444-555555555555";
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const fid = (rel) => createHash("sha1").update((FOLDER_ID + "/" + rel).toLowerCase()).digest("hex");
export const IDS = { a: fid("season 1/clip-a-red.mp4"), b: fid("season 1/clip-b-green.mp4"), c: fid("season 1/clip-c-blue.mp4"), none: "f".repeat(40) };

if (phase === "stop") {
	mkdirSync(test, { recursive: true });
	writeFileSync(STOP, "stop");
	console.log("stop requested");
	process.exit(0);
}
if (!["main", "ui", "prepare"].includes(phase)) {
	console.log("usage: node tools/sync-test.mjs main|ui|prepare|stop");
	process.exit(2);
}
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);

const dpapi = (plain) =>
	execFileSync("powershell", ["-NoProfile", "-Command",
		"Add-Type -AssemblyName System.Security; [Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($env:EVO_TEST_SECRET),$null,'CurrentUser'))"],
		{ encoding: "utf8", env: { ...process.env, EVO_TEST_SECRET: plain } }).trim();
const admin = (op, body) => fetch(`http://127.0.0.1:${PORT}/_admin/${op}`, { method: "POST", body: body ? JSON.stringify(body) : undefined }).then((r) => r.text());
const state = () => fetch(`http://127.0.0.1:${PORT}/_admin/state`).then((r) => r.json());

// ---- the shared test folder: three real clips under a sub folder, plus files that must not be listed
mkdirSync(join(LIB, "Season 1"), { recursive: true });
for (const [n, src] of [["clip-a-red", "clip-a-red"], ["clip-b-green", "clip-b-green"], ["clip-c-blue", "clip-c-blue"]])
	if (!existsSync(join(LIB, "Season 1", n + ".mp4"))) copyFileSync(join(test, "clips", src + ".mp4"), join(LIB, "Season 1", n + ".mp4"));
writeFileSync(join(LIB, "notes.txt"), "not a video");

mkdirSync(cfg, { recursive: true });
rmSync(STOP, { force: true });
rmSync(STATE, { force: true });
for (const f of [`sync-${DEST_ID}.json`, "library-cache.json"]) rmSync(join(cfg, f), { force: true });

const T = Date.now();
const iso = (ms) => new Date(ms).toISOString();
const base = { fillerPath: join(test, "clips", "filler-grey.mp4").replaceAll("\\", "/"), fillerTitle: "EVO TV", automation: true, gapMinutes: 5 };
const settings = {
	...base, version: 2,
	destinations: [{
		id: DEST_ID, name: "Mock site", baseUrl: `http://127.0.0.1:${PORT}`, keyDpapi: dpapi(KEY), keyLast4: KEY.slice(-4),
		enabled: true, sendSchedule: false, sendNowAiring: true, daysAhead: 14, legacy: false, shareLibrary: true, twoWaySync: true,
	}],
	sharedFolders: [{ id: FOLDER_ID, path: LIB.replaceAll("\\", "/"), label: "sync-lib" }],
	folderIds: { [LIB.replaceAll("\\", "/").toLowerCase()]: FOLDER_ID },
	xmltv: { on: false, folder: "", channel: "EVO TV", days: 14 },
};
// One programme made in the plugin before the first start, for a file in the shared folder.
const localA = {
	id: "11111111-aaaa-4aaa-8aaa-000000000001", start: iso(T + 80000), durationMs: 25000, kind: "file",
	path: join(LIB, "Season 1", "clip-a-red.mp4").replaceAll("\\", "/"), scene: "", inPointMs: 0, outPointMs: 0, fileLengthMs: 30000,
	title: "Local A (made in the plugin)", subtitle: "", updatedAt: iso(T - 60000),
};
// The rundown of a PC that deleted something while the site was away.
const rundown = { format: "evotv-playout-rundown", version: 3, items: [localA], tombstones: [{ id: "99999999-dead-4ead-8ead-000000000009", deletedAt: iso(T - 30000) }] };
writeFileSync(join(cfg, "settings.json"), JSON.stringify(settings, null, 2));
writeFileSync(join(cfg, "rundown.json"), JSON.stringify(rundown, null, 2));
writeFileSync(join(test, "sync-ids.json"), JSON.stringify({ T, localA: localA.id, ids: IDS, folderId: FOLDER_ID }, null, 2));
if (phase === "prepare") {
	console.log("prepared");
	process.exit(0);
}

const mock = spawn("node", [join(root, "tools", "mock-site.mjs"), String(PORT), "--key", `${KEY}:mock-channel:Mock Channel:Studio PC`, "--state", STATE], { stdio: "inherit" });
await sleep(800);
const rec = join(test, "rec-sync.flv");
const listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", rec], { stdio: "inherit" });
await sleep(1500);
const child = spawn(exe, ["--portable", "--multi", "--startstreaming", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore" });
child.on("exit", (c) => console.log("OBS exited with " + c));
console.log(`phase ${phase}: OBS pid ${child.pid}, mock on ${PORT}`);

if (phase === "main") {
	// wait for the library to arrive, then make the programmes on the website's side (the ids come from the shared folder)
	let lib = null;
	for (let i = 0; i < 90 && !lib?.files?.length; i++) { await sleep(1000); lib = (await state().catch(() => ({}))).library; }
	console.log("library on the site:", lib?.files?.length, "files, scenes", JSON.stringify(lib?.scenes));
	const web = (id, start, len, title, extra) => admin("web-create", { id, start: iso(start), end: iso(start + len), title, subtitle: "from the website", ...extra });
	await web("22222222-bbbb-4bbb-8bbb-000000000002", T + 125000, 25000, "Web B (green, from the library)", { kind: "file", fileId: IDS.b });
	await web("33333333-cccc-4ccc-8ccc-000000000003", T + 165000, 20000, "Web Missing (file not on this PC)", { kind: "file", fileId: IDS.none });
	await web("44444444-dddd-4ddd-8ddd-000000000004", T + 200000, 20000, "Web Live (scene Test Live)", { kind: "live", scene: "Test Live" });
	console.log("website programmes created at +" + Math.round((Date.now() - T) / 1000) + " s");
	await sleep(Math.max(0, T + 235000 - Date.now()));
} else {
	while (!existsSync(STOP)) await sleep(1000);
}

spawnSync("taskkill", ["/PID", String(child.pid)]); // the polite way: OBS stops the stream and exits cleanly
for (let i = 0; i < 30 && child.exitCode === null; i++) await sleep(1000);
if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
await sleep(2500);
listener.kill();
const st = await fetch(`http://127.0.0.1:${PORT}/_admin/state`).then((r) => r.text()).catch(() => "");
writeFileSync(join(test, `sync-${phase}-state.json`), st);
mock.kill();
await sleep(300);
copyFileSync(join(test, `mock-site-${PORT}.jsonl`), join(test, `mock-sync-${phase}.jsonl`));
copyFileSync(join(cfg, "rundown.json"), join(test, `sync-${phase}-rundown.json`));
if (existsSync(join(cfg, `sync-${DEST_ID}.json`))) copyFileSync(join(cfg, `sync-${DEST_ID}.json`), join(test, `sync-${phase}-statefile.json`));
rmSync(STOP, { force: true });
console.log("done");
