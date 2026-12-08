// Short, UI-free runs of the PORTABLE OBS 33.0.3 (started minimised) for the clock check and the
// startup shortcut. Never touches the installed OBS or the real Windows Startup folder: the shortcut
// goes to _test/startup-temp (EVOTV_STARTUP_DIR) or is only described (EVOTV_STARTUP_DRYRUN=1).
//   node tools/small-tests.mjs clock     PC clock check: no skew, 7 s skew, no address at all
//   node tools/small-tests.mjs startup   shortcut: dry run, written to the temp folder, removed again, arguments follow automation
//   node tools/small-tests.mjs streak    crash loop guard: 2 restarts in a row still restart the stream, 3 do not
import { spawn, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const logDir = join(obs, "config", "obs-studio", "logs");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const what = process.argv[2];
if (!["clock", "startup", "streak"].includes(what)) {
	console.log("usage: node tools/small-tests.mjs clock|startup|streak");
	process.exit(2);
}
const outDir = join(test, what);
mkdirSync(outDir, { recursive: true });
const startupTemp = join(test, "startup-temp");
mkdirSync(startupTemp, { recursive: true });

const pids = () => new Set(spawnSync("tasklist", ["/FI", "IMAGENAME eq obs64.exe", "/FO", "CSV", "/NH"], { encoding: "utf8" }).stdout.split("\n").map((l) => l.split(",")[1]?.replaceAll('"', "")).filter(Boolean));
const legacyFields = (() => { // the v0.1.0 connection fields of the prepared file; the plugin drops them once it has migrated
	try {
		const c = JSON.parse(readFileSync(join(cfg, "settings.json"), "utf8"));
		return Object.fromEntries(["streamId", "secretDpapi", "report"].filter((k) => k in c).map((k) => [k, c[k]]));
	} catch { return {}; }
})();
const setSettings = (o) => {
	const p = join(cfg, "settings.json");
	let cur = JSON.parse(readFileSync(p, "utf8"));
	if ("apiBase" in o) { cur = { ...cur, ...legacyFields }; delete cur.destinations; delete cur.version; delete cur.xmltv; } // back to the v0.1.0 shape: since v0.2.0 the plugin rewrites the file with destinations on its first run, which would hide the new apiBase
	writeFileSync(p, JSON.stringify({ ...cur, ...o }, null, 2));
};
function newestLogText() {
	const f = readdirSync(logDir).filter((x) => x.endsWith(".txt")).map((x) => ({ x, t: statSync(join(logDir, x)).mtimeMs })).sort((a, b) => b.t - a.t)[0];
	return readFileSync(join(logDir, f.x), "utf8");
}
async function run(name, env, settings, seconds = 14) {
	setSettings(settings);
	const before = pids();
	// start /min: the window opens minimised so it does not take focus from whoever is using the PC
	spawn("cmd", ["/c", "start", "/min", "", exe, "--portable", "--multi", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), env: { ...process.env, EVOTV_STARTUP_DIR: startupTemp, ...env }, stdio: "ignore" });
	await sleep(1500);
	const mine = [...pids()].filter((p) => !before.has(p));
	await sleep(seconds * 1000);
	for (const p of mine) spawnSync("taskkill", ["/PID", p]); // polite close of the portable OBS only
	for (let i = 0; i < 20 && [...pids()].some((p) => mine.includes(p)); i++) await sleep(1000);
	for (const p of mine) if (pids().has(p)) spawnSync("taskkill", ["/PID", p, "/T", "/F"]);
	await sleep(1000);
	const text = newestLogText();
	writeFileSync(join(outDir, name + ".log"), text);
	return text;
}
const ours = (t) => t.split("\n").filter((l) => /\[evotv-playout\]/.test(l)).join("\n");

if (what === "clock") {
	const a = spawn("node", [join(root, "tools", "capture-server.mjs"), "8089", "0"], { stdio: "ignore" });
	const b = spawn("node", [join(root, "tools", "capture-server.mjs"), "8091", "7"], { stdio: "ignore" });
	await sleep(800);
	const base = { automation: false, wasStreaming: false };
	console.log("run 1: address on a server whose Date header is correct");
	console.log(ours(await run("run-1-ok", {}, { ...base, apiBase: "http://127.0.0.1:8089" })));
	console.log("run 2: address on a server whose Date header is 7 s ahead");
	console.log(ours(await run("run-2-skew", {}, { ...base, apiBase: "http://127.0.0.1:8091" })));
	console.log("run 3: no address at all (must skip quietly)");
	console.log(ours(await run("run-3-empty", {}, { ...base, apiBase: "" }, 10)));
	a.kill();
	b.kill();
	setSettings({ apiBase: "http://127.0.0.1:8089" });
} else if (what === "streak") {
	// OBS "was streaming" at its last stop (an unclean stop). The test server has no RTMP listener, so streaming
	// never really starts: what matters is whether the plugin tries (streak 2) or refuses (streak 3).
	const base = { automation: true, wasStreaming: true, restartAfterCrash: true, startWithWindows: false };
	console.log("run 1: crashStreak 2, must try to start the stream");
	console.log(ours(await run("run-1-streak-2", {}, { ...base, crashStreak: 2 }, 16)));
	console.log("run 2: crashStreak 3, must refuse");
	console.log(ours(await run("run-2-streak-3", {}, { ...base, crashStreak: 3 }, 16)));
	console.log("run 3: restart setting off, crashStreak 0, must not try");
	console.log(ours(await run("run-3-setting-off", {}, { ...base, crashStreak: 0, restartAfterCrash: false }, 16)));
	console.log("run 4: automation off, must not try");
	console.log(ours(await run("run-4-automation-off", {}, { ...base, crashStreak: 0, automation: false }, 16)));
	setSettings({ wasStreaming: false, crashStreak: 0, automation: true, restartAfterCrash: true });
} else {
	const lnk = join(startupTemp, "EVO TV Playout (OBS).lnk");
	rmSync(lnk, { force: true });
	const base = { automation: true, wasStreaming: false, restartAfterCrash: true };
	console.log("run 1: dry run (EVOTV_STARTUP_DRYRUN=1)");
	console.log(ours(await run("run-1-dryrun", { EVOTV_STARTUP_DIR: startupTemp, EVOTV_STARTUP_DRYRUN: "1" }, { ...base, startWithWindows: true }, 10)));
	console.log("file written by the dry run: " + existsSync(lnk));
	console.log("run 2: written to the temp folder");
	console.log(ours(await run("run-2-write", { EVOTV_STARTUP_DIR: startupTemp }, { ...base, startWithWindows: true }, 10)));
	console.log("file exists: " + existsSync(lnk));
	copyFileSync(lnk, join(outDir, "written.lnk"));
	console.log("run 3: switched off again");
	console.log(ours(await run("run-3-remove", { EVOTV_STARTUP_DIR: startupTemp }, { ...base, startWithWindows: false }, 10)));
	console.log("file exists: " + existsSync(lnk));
	console.log("run 4: automation off, dry run: no --startstreaming");
	console.log(ours(await run("run-4-automation-off", { EVOTV_STARTUP_DIR: startupTemp, EVOTV_STARTUP_DRYRUN: "1" }, { ...base, automation: false, startWithWindows: true }, 10)));
	setSettings({ startWithWindows: false, automation: true });
}
