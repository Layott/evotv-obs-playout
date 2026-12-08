// Live proof of schedule publishing in the PORTABLE OBS 33.0.3 (never the installed OBS), against tools/mock-site.mjs
// on the loopback address. Nothing is ever sent to evotv.co.
//   node tools/publish-test.mjs legacy   v0.1.0 settings file: migrated, now airing still goes to the old endpoint
//   node tools/publish-test.mjs new      a destination with a key and the XMLTV file; stays up until _test/publish-test.stop
//                                        appears (create it with: node tools/publish-test.mjs stop), so the schedule can be
//                                        edited by hand in the dock and the mock revoked meanwhile
//   node tools/publish-test.mjs revoke | unrevoke | stop
// Then: node tools/check.mjs publish-legacy | publish-live | xmltv
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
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
const LEGACY_SECRET = "legacy-secret-" + "k3y9";
const STOP = join(test, "publish-test.stop");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const clip = (n) => join(test, "clips", n + ".mp4").replaceAll("\\", "/");

if (["revoke", "unrevoke"].includes(phase)) {
	const r = await fetch(`http://127.0.0.1:${PORT}/_admin/${phase}`, { method: "POST" });
	console.log(phase, r.status, await r.text());
	process.exit(0);
}
if (phase === "stop") {
	mkdirSync(test, { recursive: true });
	writeFileSync(STOP, "stop");
	console.log("stop requested");
	process.exit(0);
}
if (!["legacy", "new"].includes(phase)) {
	console.log("usage: node tools/publish-test.mjs legacy|new|revoke|unrevoke|stop");
	process.exit(2);
}
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);

const dpapi = (plain) =>
	execFileSync("powershell", ["-NoProfile", "-Command",
		"Add-Type -AssemblyName System.Security; [Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($env:EVO_TEST_SECRET),$null,'CurrentUser'))"],
		{ encoding: "utf8", env: { ...process.env, EVO_TEST_SECRET: plain } }).trim();
const item = (startMs, durMin, title, kind, src, subtitle = "") => ({
	id: crypto.randomUUID(), start: new Date(startMs).toISOString(), durationMs: durMin * 60000, kind,
	path: kind === "file" ? src : "", scene: kind === "live" ? src : "", inPointMs: 0, outPointMs: 0, fileLengthMs: 0, title, subtitle,
});
const base = { fillerPath: join(test, "clips", "filler-grey.mp4").replaceAll("\\", "/"), fillerTitle: "EVO TV", automation: true, gapMinutes: 5 };

mkdirSync(cfg, { recursive: true });
rmSync(STOP, { force: true });
for (const f of ["settings.json.v0.1.0.bak"]) rmSync(join(cfg, f), { force: true });

const now = Date.now();
const MIN = 60000;
const day = (n, h) => { const d = new Date(now); d.setDate(d.getDate() + n); d.setHours(h, 0, 0, 0); return d.getTime(); };
let items, settings;
if (phase === "legacy") {
	// exactly what v0.1.0 wrote: apiBase, streamId, secretDpapi, report
	settings = { ...base, apiBase: `http://127.0.0.1:${PORT}`, streamId: "test-stream", secretDpapi: dpapi(LEGACY_SECRET), report: true };
	items = [item(now - MIN, 30, "Legacy clip A", "file", clip("clip-a-red"), "from v0.1.0")];
} else {
	settings = {
		...base, version: 2,
		destinations: [{
			id: "11111111-2222-3333-4444-555555555555", name: "Mock site", baseUrl: `http://127.0.0.1:${PORT}`,
			keyDpapi: dpapi(KEY), keyLast4: KEY.slice(-4), enabled: true, sendSchedule: true, sendNowAiring: true, daysAhead: 14, legacy: false,
		}],
		xmltv: { on: true, folder: join(test, "xmltv").replaceAll("\\", "/"), channel: "EVO TV Test", days: 14 },
	};
	items = [
		item(now - 5 * MIN, 40, 'Tom & Jerry <S1> "quoted"', "file", clip("clip-a-red"), "S1E1 & friends"),
		item(now + 35 * MIN, 30, "Clip B green", "file", clip("clip-b-green")),
		item(now + 70 * MIN, 20, "Live block", "live", "Test Live"),
		item(day(1, 19), 30, "Tomorrow show", "file", clip("clip-c-blue"), "tomorrow"),
		item(day(9, 12), 30, "Next week show", "file", clip("clip-e-purple")),
		item(day(20, 12), 30, "Outside the 14 day window", "file", clip("clip-f-orange")),
	];
}
writeFileSync(join(cfg, "settings.json"), JSON.stringify(settings, null, 2));
writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items }, null, 2));
if (phase === "new") rmSync(join(test, "xmltv"), { recursive: true, force: true });

const mock = spawn("node", [join(root, "tools", "mock-site.mjs"), String(PORT), "--key", `${KEY}:mock-channel:Mock Channel:Studio PC`, "--legacy-secret", LEGACY_SECRET], { stdio: "inherit" });
await sleep(700);
const rec = join(test, "rec-publish.flv");
const listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", rec], { stdio: "inherit" });
await sleep(1500);
const child = spawn(exe, ["--portable", "--multi", "--startstreaming", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore" });
child.on("exit", (c) => console.log("OBS exited with " + c));
console.log(`phase ${phase}: OBS pid ${child.pid}, mock on ${PORT}`);

if (phase === "legacy") await sleep(30000);
else while (!existsSync(STOP)) await sleep(1000);

spawnSync("taskkill", ["/PID", String(child.pid)]); // the polite way: OBS stops the stream and exits cleanly
for (let i = 0; i < 30 && child.exitCode === null; i++) await sleep(1000);
if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
await sleep(2500); // the off-air message leaves while OBS closes; give the mock time to log it
listener.kill();
const st = await fetch(`http://127.0.0.1:${PORT}/_admin/state`, { method: "GET" }).then((r) => r.text()).catch(() => "");
writeFileSync(join(test, `publish-${phase}-state.json`), st);
mock.kill();
await sleep(300);
copyFileSync(join(test, `mock-site-${PORT}.jsonl`), join(test, `mock-publish-${phase}.jsonl`));
if (phase === "legacy") {
	copyFileSync(join(cfg, "settings.json"), join(test, "publish-legacy-settings.json"));
	copyFileSync(join(cfg, "settings.json.v0.1.0.bak"), join(test, "publish-legacy-settings.v0.1.0.bak"));
}
rmSync(STOP, { force: true });
console.log("done");
