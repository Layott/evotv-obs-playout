// Live proof that quitting OBS while the library scan is still measuring files is safe (G48): the scan stops between
// files, OBS waits for it, nothing of the plugin is left running after it is unloaded, no crash report is written.
// Runs in the PORTABLE OBS 33.0.3 only. Makes a shared folder of 12000 hard links to 15 copies of one clip (about 15 MB), so
// the first scan takes several seconds, then asks OBS to close politely about 1 s after the scan has started.
//   node tools/exit-scan-test.mjs        then: node tools/check.mjs exit-scan
import { spawn, spawnSync } from "node:child_process";
import { existsSync, linkSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const logs = join(obs, "config", "obs-studio", "logs");
const crashes = join(obs, "config", "obs-studio", "crashes");
const big = join(test, "sync-lib-big");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);

mkdirSync(big, { recursive: true });
// NTFS allows about 1023 hard links per file: 15 source copies, 800 links each, 12000 files in 15 sub folders.
const N = 12000, PER = 800;
const srcDir = join(test, "sync-lib-big-src");
mkdirSync(srcDir, { recursive: true });
for (let k = 0; k < N / PER; k++) {
	const s = join(srcDir, `src${k}.mp4`);
	if (!existsSync(s)) writeFileSync(s, readFileSync(join(test, "clips", "clip-c-blue.mp4")));
	mkdirSync(join(big, `part${k}`), { recursive: true });
	for (let i = 0; i < PER; i++) {
		const f = join(big, `part${k}`, `ep${String(i).padStart(4, "0")}.mp4`);
		if (!existsSync(f)) linkSync(s, f);
	}
}
mkdirSync(cfg, { recursive: true });
rmSync(join(cfg, "library-cache.json"), { force: true }); // every file must be measured, so the scan is slow
const settingsFile = join(cfg, "settings.json");
const settings = existsSync(settingsFile) ? JSON.parse(readFileSync(settingsFile, "utf8")) : {};
const keep = JSON.stringify(settings);
settings.sharedFolders = [{ id: "f0e417000001", path: big.replaceAll("\\", "/"), label: "sync-lib-big" }];
settings.destinations = []; // nothing is sent anywhere
writeFileSync(settingsFile, JSON.stringify(settings, null, 2));
const crashesBefore = existsSync(crashes) ? readdirSync(crashes).length : 0;
const logsBefore = new Set(existsSync(logs) ? readdirSync(logs) : []);

const t0 = Date.now();
const child = spawn(exe, ["--portable", "--multi", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore" });
let exitCode = null;
child.on("exit", (c) => (exitCode = c));
// wait for the log line that the plugin loaded, then for the scan to have begun (1.5 s after loading), then close
let log = null;
for (let i = 0; i < 60 && !log; i++) {
	await sleep(500);
	const fresh = existsSync(logs) ? readdirSync(logs).filter((f) => !logsBefore.has(f)) : [];
	if (fresh.length) log = join(logs, fresh.sort().pop());
}
for (let i = 0; i < 60; i++) {
	await sleep(500);
	if (log && /\[evotv-playout\] loaded|OBS_FRONTEND_EVENT_FINISHED_LOADING|==== Startup complete/.test(readFileSync(log, "utf8"))) break;
}
await sleep(2600); // the first scan starts 1.5 s after OBS finished loading
const closeAt = Date.now();
spawnSync("taskkill", ["/PID", String(child.pid)]);
for (let i = 0; i < 60 && exitCode === null; i++) await sleep(500);
const exitMs = Date.now() - closeAt;
if (exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
await sleep(500);
writeFileSync(settingsFile, JSON.stringify(JSON.parse(keep), null, 2)); // the settings as they were
const text = log ? readFileSync(log, "utf8") : "";
const result = {
	at: new Date(t0).toISOString(),
	log,
	exitCode,
	exitMs,
	scanFinished: /\[evotv-playout\] library scan folders=1 files=/.test(text),
	scanStuck: /library scan did not stop/.test(text),
	unloaded: /\[evotv-playout\] unloaded/.test(text),
	crashReports: (existsSync(crashes) ? readdirSync(crashes).length : 0) - crashesBefore,
	files: N,
};
writeFileSync(join(test, "exit-scan.json"), JSON.stringify(result, null, 2));
console.log(JSON.stringify(result));
