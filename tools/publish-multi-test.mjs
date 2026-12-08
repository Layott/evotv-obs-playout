// Several destinations at once in the PORTABLE OBS 33.0.3 (never the installed OBS), all on the loopback address
// (nothing is sent to evotv.co):
//   A  http://127.0.0.1:8090  works, but answers its first two requests with 429 and Retry-After 4
//   B  http://127.0.0.1:8091  fails every schedule request with 503 (so its retries are waiting for a long time)
//   D  http://127.0.0.1:8093  accepts the connection and never answers (a hung site, for the exit time)
// Stays up until _test/publish-multi.stop exists. Meanwhile remove or switch off B in Settings by hand, then write
// the time with `node tools/publish-multi-test.mjs removed`. Then `node tools/publish-multi-test.mjs stop`.
//   node tools/publish-multi-test.mjs run | removed | stop      then: node tools/check.mjs publish-multi
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, rmSync, writeFileSync } from "node:fs";
import { createServer } from "node:net";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const phase = process.argv[2];
const STOP = join(test, "publish-multi.stop");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const clip = (n) => join(test, "clips", n + ".mp4").replaceAll("\\", "/");
const KEY_A = "evo_pk_test_aaaaaaaaaaaaaaaa", KEY_B = "evo_pk_test_bbbbbbbbbbbbbbbb", KEY_D = "evo_pk_test_dddddddddddddddd";

mkdirSync(test, { recursive: true });
if (phase === "stop") { writeFileSync(STOP, "stop"); console.log("stop requested"); process.exit(0); }
if (phase === "removed") { writeFileSync(join(test, "publish-multi-removed-at.txt"), new Date().toISOString()); console.log("noted"); process.exit(0); }
if (phase !== "run") { console.log("usage: node tools/publish-multi-test.mjs run|removed|stop"); process.exit(2); }
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);

const dpapi = (plain) =>
	execFileSync("powershell", ["-NoProfile", "-Command",
		"Add-Type -AssemblyName System.Security; [Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($env:EVO_TEST_SECRET),$null,'CurrentUser'))"],
		{ encoding: "utf8", env: { ...process.env, EVO_TEST_SECRET: plain } }).trim();
const dest = (id, name, port, key) => ({ id, name, baseUrl: `http://127.0.0.1:${port}`, keyDpapi: dpapi(key), keyLast4: key.slice(-4), enabled: true, sendSchedule: true, sendNowAiring: true, daysAhead: 14, legacy: false });
const MIN = 60000, now = Date.now();
const item = (startMs, durMin, title, src) => ({ id: crypto.randomUUID(), start: new Date(startMs).toISOString(), durationMs: durMin * MIN, kind: "file", path: src, scene: "", inPointMs: 0, outPointMs: 0, fileLengthMs: 0, title, subtitle: "" });

mkdirSync(cfg, { recursive: true });
rmSync(STOP, { force: true });
rmSync(join(test, "publish-multi-removed-at.txt"), { force: true });
writeFileSync(join(cfg, "settings.json"), JSON.stringify({
	version: 2, fillerPath: clip("filler-grey"), fillerTitle: "EVO TV", automation: true, gapMinutes: 5,
	destinations: [
		dest("aaaaaaaa-0000-0000-0000-000000000001", "Site A", 8090, KEY_A),
		dest("bbbbbbbb-0000-0000-0000-000000000002", "Site B", 8091, KEY_B),
		...(process.env.NOHANG ? [] : [dest("dddddddd-0000-0000-0000-000000000004", "Site D", 8093, KEY_D)]), // NOHANG=1: no hung site, for the baseline exit time
	],
	xmltv: { on: false, folder: "", channel: "EVO TV", days: 14 },
}, null, 2));
writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items: [
	item(now - 5 * MIN, 40, "Multi A", clip("clip-a-red")),
	item(now + 35 * MIN, 30, "Multi B", clip("clip-b-green")),
] }, null, 2));

const mockA = spawn("node", [join(root, "tools", "mock-site.mjs"), "8090", "--key", `${KEY_A}:chan-a:Channel A:Studio PC`], { stdio: "inherit" });
const mockB = spawn("node", [join(root, "tools", "mock-site.mjs"), "8091", "--key", `${KEY_B}:chan-b:Channel B:Studio PC`], { stdio: "inherit" });
const hung = createServer((s) => { s.on("error", () => {}); }); // never answers
hung.listen(8093, "127.0.0.1");
await sleep(900);
await fetch("http://127.0.0.1:8090/_admin/rate?n=2&retryAfter=4", { method: "POST" });
await fetch("http://127.0.0.1:8091/_admin/fail?status=503&n=500", { method: "POST" });
const listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", join(test, "rec-multi.flv")], { stdio: "inherit" });
await sleep(1500);
const child = spawn(exe, ["--portable", "--multi", "--startstreaming", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore" });
console.log(`OBS pid ${child.pid}; A 8090 (429 twice), B 8091 (503), D 8093 (hung)`);
while (!existsSync(STOP)) await sleep(1000);

const t0 = Date.now();
spawnSync("taskkill", ["/PID", String(child.pid)]);
for (let i = 0; i < 300 && child.exitCode === null; i++) await sleep(100);
const exitMs = Date.now() - t0;
if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
writeFileSync(join(test, "publish-multi-exit.txt"), String(exitMs));
console.log("OBS exited " + exitMs + " ms after the close request");
await sleep(1500);
listener.kill(); mockA.kill(); mockB.kill(); hung.close();
await sleep(300);
copyFileSync(join(test, "mock-site-8090.jsonl"), join(test, "mock-publish-multi-8090.jsonl"));
copyFileSync(join(test, "mock-site-8091.jsonl"), join(test, "mock-publish-multi-8091.jsonl"));
rmSync(STOP, { force: true });
console.log("done");
