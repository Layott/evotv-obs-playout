#!/usr/bin/env node
// End to end proof of the Install update button (inbox 16, gates G57 to G61), in a COPY of the portable OBS 33.0.3
// ("_test/update obs", with a space, as is "_test/update temp", OBS's temp folder: the Setup's /OBSDIR and /LOG and
// every path the helper is given must survive spaces), never the real OBS and never the real release feed: a fake GitHub on 127.0.0.1 answers
// releases/latest and serves the zip through a redirect, as GitHub does.
//   node tools/update-test.mjs        then: node tools/check.mjs update-e2e
// It builds this code as the current version (buildspec.json) and as a throwaway next patch version
// (_test/update-build), packages both as test releases (_test/update-feed, never release/), installs the old one into
// the copy with its own Setup (per user, /OBSDIR), then in OBS:
//   1. the check at start and again on the timer (shortened to 20 s, allowed only for a loopback feed), the dock
//      offers the update, nothing is downloaded before the button is pressed;
//   2. pressed while streaming to a local RTMP listener: refused, nothing downloaded, the stream stays up;
//   3. the feed publishes a wrong SHA-256: the download is thrown away, OBS stays open, the dll is unchanged;
//   4. the right digest: OK in the dialog, OBS closes, the helper runs Setup, OBS reopens on the new version with the
//      schedule and the key kept.
// Then it closes OBS and uninstalls. Needs ffmpeg on PATH, Inno Setup 6, and the test venv for the UI presses
// (python -m venv _test/uia-venv; _test/uia-venv/Scripts/python.exe -m pip install uiautomation==2.0.29).
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const PORTABLE = process.env.OBS_PORTABLE || resolve(ROOT, "..", "_tools", "obs-33.0.3-portable");
const T = join(ROOT, "_test");
const OBS = join(T, "update obs");
const TEMP = join(T, "update temp"); // the temp folder of the test OBS, so the download and helper paths hold a space too
const BIN = join(OBS, "bin", "64bit");
const EXE = join(BIN, "obs64.exe");
const CFG = join(OBS, "config", "obs-studio");
const PCFG = join(CFG, "plugin_config", "evotv-playout");
const LOGS = join(CFG, "logs");
const DLL_OUT = join(OBS, "obs-plugins", "64bit", "evotv-playout.dll");
const HELPER_OUT = join(OBS, "data", "obs-plugins", "evotv-playout", "evotv-playout-updater.exe");
const APP = join(OBS, "obs-plugins", "evotv-playout");
const PY = join(T, "uia-venv", "Scripts", "python.exe");
const SHOTS = join(ROOT, "docs", "screenshots");
const KEY = "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{6D3F9B52-8C1E-4A7B-B0D4-EC7A51F2A9C3}_is1";
const WS_PORT = 4466;
const CMAKE = [
	"C:/Program Files (x86)/Microsoft Visual Studio/18/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe",
	"C:/Program Files/CMake/bin/cmake.exe",
].find(existsSync);

// --from "<a released zip>" --old 0.4.0: the old side is that release's own Setup (what PCs have now) and the new side is
// this code, so the proof is the real step. Without it both sides are built from this code.
const arg = (n) => (process.argv.includes("--" + n) ? process.argv[process.argv.indexOf("--" + n) + 1] : "");
const FROM = arg("from") ? resolve(arg("from")) : "";
const CURRENT = JSON.parse(readFileSync(join(ROOT, "buildspec.json"), "utf8")).version;
const OLD = FROM ? arg("old") : CURRENT;
const NEW = FROM ? CURRENT : CURRENT.replace(/(\d+)$/, (n) => String(Number(n) + 1));
if (!OLD) throw new Error("--from needs --old <its version>");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const sha = (f) => (existsSync(f) ? createHash("sha256").update(readFileSync(f)).digest("hex") : null);
const observations = {};
const details = {};
const shots = [];
const note = (k, ok, detail = "") => {
	observations[k] = ok === true ? true : false;
	if (detail) details[k] = detail;
	console.log((ok === true ? "ok   " : "FAIL ") + k + (detail ? ": " + detail : ""));
};
function sh(cmd, args, opts = {}) {
	const r = spawnSync(cmd, args, { encoding: "utf8", maxBuffer: 64 << 20, ...opts });
	if (r.error || r.status !== 0) throw new Error(`${cmd} ${args.join(" ")} failed (${r.status}): ${(r.stdout || "").slice(-2000)}${(r.stderr || "").slice(-2000)}`);
	return r.stdout || "";
}
const py = (args) => spawnSync(PY, ["-I", ...args], { encoding: "utf8", env: { ...process.env, SHOT_OBS_PATH: "update obs" }, timeout: 60000 });

// ------------------------------------------------------------------------------------------- 0. preconditions
// One run at a time: two runs share the OBS copy and the output, and once overlapped (8 December 2026).
const LOCK = join(T, "update-test.lock");
if (existsSync(LOCK)) {
	const other = readFileSync(LOCK, "utf8").trim();
	const alive = /^\d+$/.test(other) && (spawnSync("tasklist", ["/fi", `PID eq ${other}`, "/fo", "csv", "/nh"], { encoding: "utf8" }).stdout || "").includes(`"${other}"`);
	if (alive) throw new Error("another update test is running (pid " + other + "); wait for it to end");
}
mkdirSync(T, { recursive: true });
writeFileSync(LOCK, String(process.pid));
process.on("exit", () => rmSync(LOCK, { force: true }));
if (!CMAKE) throw new Error("cmake not found");
if (!existsSync(PY)) throw new Error("test venv missing: " + PY + " (see the header)");
if (!existsSync(join(PORTABLE, "bin", "64bit", "obs64.exe"))) throw new Error("portable OBS not found: " + PORTABLE);
const regAppPath = () => {
	const r = spawnSync("reg", ["query", KEY, "/v", "Inno Setup: App Path"], { encoding: "utf8" });
	return r.status === 0 ? (/REG_SZ\s+(.+)/.exec(r.stdout) || [])[1]?.trim() || "" : null;
};
const existing = regAppPath();
if (existing !== null && resolve(existing).toLowerCase() !== resolve(APP).toLowerCase())
	throw new Error("a per user EVO TV Playout install already exists at " + existing + "; this test will not touch it");
function obsProcesses() {
	// every running obs64.exe with its path and command line (read only; wmic is gone from Windows 11)
	const r = spawnSync("powershell", ["-NoProfile", "-Command",
		"@(Get-CimInstance Win32_Process -Filter \"Name='obs64.exe'\" | Select-Object ProcessId,ExecutablePath,CommandLine) | ConvertTo-Json -Compress"], { encoding: "utf8" });
	const text = (r.stdout || "").trim();
	if (!text) return [];
	const list = JSON.parse(text);
	return (Array.isArray(list) ? list : [list]).map((p) => ({ pid: p.ProcessId, path: p.ExecutablePath || "", cmd: p.CommandLine || "" }));
}
const oursRunning = () => obsProcesses().filter((p) => p.path.toLowerCase() === EXE.toLowerCase());
if (obsProcesses().length) throw new Error("an obs64.exe is running; close every OBS first (Setup refuses while any OBS runs)");

// ------------------------------------------------------------------------------------------- 1. builds and test releases
console.log(FROM ? `building ${NEW} (build_x64); ${OLD} comes from ${FROM}` : `building ${OLD} (build_x64) and ${NEW} (_test/update-build) ...`);
sh(CMAKE, ["--build", join(ROOT, "build_x64"), "--config", "RelWithDebInfo", "--target", "evotv-playout", "evotv-playout-updater"]);
const NEWBUILD = join(T, "update-build");
if (!FROM && !existsSync(join(NEWBUILD, "CMakeCache.txt")))
	sh(CMAKE, ["-S", ROOT, "-B", NEWBUILD, "-G", "Visual Studio 18 2026", "-A", "x64", "-DENABLE_FRONTEND_API=ON", "-DENABLE_QT=ON", "-DEVOTV_TEST_VERSION=" + NEW]);
if (!FROM) sh(CMAKE, ["--build", NEWBUILD, "--config", "RelWithDebInfo", "--target", "evotv-playout", "evotv-playout-updater"]);
const BUILT = FROM ? join(ROOT, "build_x64", "RelWithDebInfo") : join(NEWBUILD, "RelWithDebInfo");
const dllOf = (v) => (v === NEW ? join(BUILT, "evotv-playout.dll") : join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout.dll"));
const helperOf = (v) => (v === NEW ? join(BUILT, "evotv-playout-updater.exe") : join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout-updater.exe"));
if (!readFileSync(dllOf(NEW)).includes(Buffer.from(NEW + "\0"))) throw new Error("the throwaway build does not carry version " + NEW);
const zipOf = (v) => join(T, "update-feed", "v" + v, "EVO.TV.Playout.zip");
for (const v of FROM ? [NEW] : [OLD, NEW]) {
	console.log("packaging test release " + v + " ...");
	sh("node", [join(ROOT, "tools", "package.mjs"), "--version", v, "--dll", dllOf(v), "--helper", helperOf(v), "--out-zip", zipOf(v)]);
}
let SETUP_OLD = join(T, "package-build-test-" + OLD, "setup", `EVO TV Playout Setup ${OLD}.exe`);
if (FROM) {
	const dir = join(T, "update-from");
	rmSync(dir, { recursive: true, force: true });
	mkdirSync(dir, { recursive: true });
	sh((process.env.SystemRoot || "C:/Windows") + "/System32/tar.exe", ["-xf", FROM, "-C", dir]);
	const found = readdirSync(dir, { recursive: true }).find((f) => String(f).endsWith(".exe") && String(f).includes("Setup " + OLD));
	if (!found) throw new Error("no Setup " + OLD + " in " + FROM);
	SETUP_OLD = join(dir, String(found));
}
const NEW_ZIP = readFileSync(zipOf(NEW));
const NEW_SHA = createHash("sha256").update(NEW_ZIP).digest("hex");

// ------------------------------------------------------------------------------------------- 2. the OBS copy, old version installed
console.log("preparing the OBS copy in " + OBS + " ...");
for (const d of ["bin", "core", "data", "obs-plugins"]) { // OBS 33 keeps its own modules in core
	if (!existsSync(join(OBS, d, ".copied"))) {
		const r = spawnSync("robocopy", [join(PORTABLE, d), join(OBS, d), "/E", "/NFL", "/NDL", "/NJH", "/NJS", "/NP", "/XF", "evotv-playout.dll", "evotv-playout.pdb", "/XD", "evotv-playout"], { encoding: "utf8" });
		if (r.status >= 8) throw new Error("robocopy " + d + " failed: " + r.stdout);
		writeFileSync(join(OBS, d, ".copied"), "");
	}
}
if (existing !== null) spawnSync(join(APP, "unins000.exe"), ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"]); // a run that stopped half way
for (const f of [DLL_OUT, DLL_OUT.replace(/\.dll$/, ".pdb")]) rmSync(f, { force: true });
rmSync(join(OBS, "data", "obs-plugins", "evotv-playout"), { recursive: true, force: true });
rmSync(APP, { recursive: true, force: true });
rmSync(join(OBS, "config"), { recursive: true, force: true });
mkdirSync(CFG, { recursive: true });
for (const f of ["global.ini", "user.ini"]) if (existsSync(join(PORTABLE, "config", "obs-studio", f))) copyFileSync(join(PORTABLE, "config", "obs-studio", f), join(CFG, f));
// The portable layout has the EVO TV Playout dock closed. Without a saved layout OBS opens a plugin's dock.
if (existsSync(join(CFG, "user.ini"))) writeFileSync(join(CFG, "user.ini"), readFileSync(join(CFG, "user.ini"), "utf8").replace(/^DockState=.*(\r?\n)?/m, ""));
for (const d of ["basic", "plugin_manager"]) {
	const src = join(PORTABLE, "config", "obs-studio", d);
	if (existsSync(src)) spawnSync("robocopy", [src, join(CFG, d), "/E", "/NFL", "/NDL", "/NJH", "/NJS", "/NP"]);
}
mkdirSync(join(CFG, "plugin_config", "obs-websocket"), { recursive: true });
writeFileSync(join(CFG, "plugin_config", "obs-websocket", "config.json"),
	JSON.stringify({ alerts_enabled: false, auth_required: false, first_load: false, server_enabled: true, server_password: "", server_port: WS_PORT }, null, 2));

const setupLog = join(T, "update-install-old.log");
const inst = spawnSync(SETUP_OLD, ["/CURRENTUSER", "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", `/OBSDIR=${OBS}`, `/LOG=${setupLog}`], { encoding: "utf8", timeout: 180000 });
const oldDllSha = FROM ? sha(DLL_OUT) : sha(dllOf(OLD));
note("old-installed", inst.status === 0 && sha(DLL_OUT) === oldDllSha && oldDllSha !== sha(dllOf(NEW)) && existsSync(HELPER_OUT) && regAppPath() !== null,
	`Setup ${OLD} /CURRENTUSER /OBSDIR exit ${inst.status}, dll ${sha(DLL_OUT)?.slice(0, 12)}, helper in data folder ${existsSync(HELPER_OUT)}`);
if (!observations["old-installed"]) throw new Error("could not install the old version");

// the schedule and a key to keep: the portable test schedule, and a DPAPI key made for this user
mkdirSync(PCFG, { recursive: true });
copyFileSync(join(PORTABLE, "config", "obs-studio", "plugin_config", "evotv-playout", "rundown.json"), join(PCFG, "rundown.json"));
const keyPlain = "update-test-key-7Q2Z";
const keyBlob = execFileSync("powershell", ["-NoProfile", "-Command", // the same DPAPI call as tools/sync-test.mjs; the key travels in the environment, never on a command line
	"Add-Type -AssemblyName System.Security; [Convert]::ToBase64String([Security.Cryptography.ProtectedData]::Protect([Text.Encoding]::UTF8.GetBytes($env:EVO_TEST_SECRET),$null,'CurrentUser'))"],
	{ encoding: "utf8", env: { ...process.env, EVO_TEST_SECRET: keyPlain } }).trim();
writeFileSync(join(PCFG, "settings.json"), JSON.stringify({
	version: 2, automation: false, restartAfterCrash: false, startWithWindows: false, wasStreaming: false, crashStreak: 0, gapMinutes: 5,
	fillerPath: "", fillerTitle: "EVO TV", sharedFolders: [], xmltv: { on: false, folder: "", channel: "EVO TV", days: 14 },
	destinations: [{ id: "44444444-5555-6666-7777-888888888888", name: "Update test site", baseUrl: "https://update-test.invalid", keyDpapi: keyBlob,
		keyLast4: "7Q2Z", enabled: false, sendSchedule: true, sendNowAiring: true, daysAhead: 14, legacy: false, shareLibrary: false, twoWaySync: false }],
}, null, 2));
const itemIds = (f) => JSON.parse(readFileSync(f, "utf8")).items.map((i) => i.id).sort().join(",");
const before = { items: itemIds(join(PCFG, "rundown.json")), key: keyBlob };
const keyOf = () => JSON.parse(readFileSync(join(PCFG, "settings.json"), "utf8")).destinations?.[0]?.keyDpapi;

// ------------------------------------------------------------------------------------------- 3. the fake GitHub
const feed = { digest: "0".repeat(64), requests: [] };
const server = createServer((req, res) => {
	feed.requests.push({ at: Date.now(), path: req.url, ua: req.headers["user-agent"] || "" });
	const base = `http://127.0.0.1:${server.address().port}`;
	if (req.url === "/repos/Layott/evotv-obs-playout/releases/latest") {
		res.writeHead(200, { "Content-Type": "application/json" });
		res.end(JSON.stringify({
			tag_name: "v" + NEW, name: "EVO TV Playout " + NEW, draft: false, prerelease: false,
			body: "Test release made by tools/update-test.mjs.",
			assets: [{ name: "EVO.TV.Playout.zip", size: NEW_ZIP.length, digest: "sha256:" + feed.digest, browser_download_url: `${base}/Layott/evotv-obs-playout/releases/download/v${NEW}/EVO.TV.Playout.zip` }],
		}));
	} else if (req.url === `/Layott/evotv-obs-playout/releases/download/v${NEW}/EVO.TV.Playout.zip`) {
		res.writeHead(302, { Location: `${base}/release-assets/EVO.TV.Playout.zip` }); // GitHub sends the file from another host
		res.end();
	} else if (req.url === "/release-assets/EVO.TV.Playout.zip") {
		res.writeHead(200, { "Content-Type": "application/octet-stream", "Content-Length": NEW_ZIP.length });
		res.end(NEW_ZIP);
	} else {
		res.writeHead(404);
		res.end();
	}
});
await new Promise((r) => server.listen(0, "127.0.0.1", r));
const FEED = `http://127.0.0.1:${server.address().port}/repos/Layott/evotv-obs-playout/releases/latest`;
const assetRequests = () => feed.requests.filter((r) => r.path.includes("EVO.TV.Playout.zip")).length;

// ------------------------------------------------------------------------------------------- helpers for OBS
let ffmpeg = null;
const logNames = () => (existsSync(LOGS) ? readdirSync(LOGS).filter((f) => f.endsWith(".txt")) : []);
async function waitFor(fn, ms, every = 500) {
	const end = Date.now() + ms;
	for (;;) {
		const v = await fn();
		if (v) return v;
		if (Date.now() > end) return null;
		await sleep(every);
	}
}
async function newLog(seen, ms = 60000) {
	return waitFor(() => {
		const fresh = logNames().filter((f) => !seen.has(f)).sort();
		return fresh.length ? join(LOGS, fresh.at(-1)) : null;
	}, ms);
}
const readLogText = (f) => (f && existsSync(f) ? readFileSync(f, "utf8") : "");
const waitLine = (f, re, ms) => waitFor(() => re.exec(readLogText(f)), ms);
async function mainTitle() {
	const t = await waitFor(() => {
		const r = py([join(ROOT, "tools", "shot-obs.py"), "--list"]);
		const line = (r.stdout || "").split(/\r?\n/).find((l) => / OBS \d/.test(l));
		return line ? line.replace(/^\d+ /, "").trim() : null;
	}, 60000, 1000);
	if (!t) throw new Error("no OBS main window");
	return t;
}
// The window that holds the dock: OBS's main window when docked, or the dock's own window when floating.
async function dockWindow(main) {
	const find = () => {
		for (const args of [["--window", main], ["--window", "EVO TV Playout"]]) if (/(Button|CheckBox)\tAutomation (on|off)/.test(texts(args))) return args; // a checkable button reads as CheckBox
		return null;
	};
	if (!find()) {
		// a plugin's dock starts hidden in OBS 33: tick it in the Docks menu, as an operator does once
		const r = py([join(ROOT, "tools", "ui-press.py"), "--window", main, "--open-dock", "EVO TV Playout"]);
		console.log("     " + ((r.stdout || "") + (r.stderr || "")).trim());
	}
	const w = await waitFor(find, 30000, 1500);
	if (!w) throw new Error("the EVO TV Playout dock is not open in the test OBS");
	return w;
}
function press(windowArgs, button) {
	const r = py([join(ROOT, "tools", "ui-press.py"), ...windowArgs, "--button", button]);
	return { ok: r.status === 0, out: ((r.stdout || "") + (r.stderr || "")).trim() };
}
function texts(windowArgs) {
	return (py([join(ROOT, "tools", "ui-press.py"), ...windowArgs, "--list"]).stdout || "").trim();
}
function shot(prefix, name) {
	const out = join(SHOTS, name);
	const r = py([join(ROOT, "tools", "shot-obs.py"), prefix, out]);
	if (r.status === 0) shots.push("docs/screenshots/" + name);
	return r.status === 0;
}
// One obs-websocket request in its own process (tools/obs-ws-call.mjs): a connection held by this test kept OBS from
// exiting for 10 minutes (obs-websocket waits for every client), so no connection outlives its request.
// The dock floats in its own window ("EVO TV Playout") once opened from the Docks menu; docked, it is in the main window.
function shotDock(name) {
	return shot("EVO TV Playout", name) || shot("OBS 33", name);
}
async function wsCall(requestType, requestData) {
	for (let i = 0; i < 40; i++) {
		const args = [join(ROOT, "tools", "obs-ws-call.mjs"), String(WS_PORT), requestType];
		if (requestData) args.push(JSON.stringify(requestData));
		const r = spawnSync(process.execPath, args, { encoding: "utf8", timeout: 20000 });
		let out = null;
		try { out = JSON.parse((r.stdout || "").trim().split(/\r?\n/).pop() || "null"); } catch { out = null; }
		if (out && !out.error) return out;
		await sleep(1000);
	}
	throw new Error("obs-websocket did not answer " + requestType + " on " + WS_PORT);
}
async function closeOurObs() {
	for (const p of oursRunning()) spawnSync("taskkill", ["/PID", String(p.pid)]);
	if (!(await waitFor(() => oursRunning().length === 0, 30000))) for (const p of oursRunning()) spawnSync("taskkill", ["/PID", String(p.pid), "/F"]);
	await sleep(1500);
}

// ------------------------------------------------------------------------------------------- 4. the rounds
mkdirSync(TEMP, { recursive: true });
const WORK = join(TEMP, "evotv-playout-update", NEW);
rmSync(WORK, { recursive: true, force: true });
let result = 1;
let finishing = false;
const watchdog = setTimeout(() => { note("finished-in-time", false, "the test took longer than 20 minutes"); finish(); }, 20 * 60 * 1000);
try {
	const seen = new Set(logNames());
	const child = spawn(EXE, ["--portable", "--multi", "--disable-shutdown-check"], {
		cwd: BIN, stdio: "ignore", env: { ...process.env, TEMP, TMP: TEMP, EVOTV_UPDATE_FEED: FEED, EVOTV_UPDATE_INTERVAL_SEC: "20" },
	});
	const log1 = await newLog(seen);
	const loaded = await waitLine(log1, /\[evotv-playout\] loaded version ([\d.]+)/, 60000);
	note("old-loaded", loaded?.[1] === OLD, `OBS log ${log1 && log1.slice(LOGS.length + 1)}: loaded version ${loaded?.[1]}`);
	const sched1 = await waitLine(log1, /schedule has (\d+) programmes; (\d+) destinations, (\d+) with a readable key/, 30000);
	note("old-schedule-and-key", sched1 && Number(sched1[1]) === before.items.split(",").length && sched1[3] === "1", sched1?.[0]);

	// 1. the check at start, the repeat on the timer, the dock, nothing downloaded
	const c1 = await waitLine(log1, new RegExp(`update check 1: ${NEW.replace(/\./g, "\\.")} available \\(running ${OLD.replace(/\./g, "\\.")}\\)`), 60000);
	note("check-at-start", !!c1, c1?.[0]);
	const c2 = await waitLine(log1, /update check 2: [^\r\n]*/, 60000);
	note("check-repeats-on-timer", !!c2, (c2?.[0] || "no second check") + "; production interval 24 h (" + (/update checks: at start and every (\d+) s/.exec(readLogText(log1))?.[1] || "?") + " s in this test)");
	const title = await mainTitle();
	const dockArgs = await dockWindow(title);
	const dockText = texts(dockArgs);
	note("dock-offers-update", dockText.includes(`Update ${NEW} available`) && /Button\tInstall update/.test(dockText),
		dockText.split(/\r?\n/).filter((l) => /Update|Install update/.test(l)).join(" / "));
	shotDock("update-81-available.png");
	note("nothing-downloaded-before-press", assetRequests() === 0, `${feed.requests.length} feed requests, ${assetRequests()} downloads`);
	note("feed-user-agent", feed.requests.every((r) => r.ua === "EVO TV Playout/" + OLD), feed.requests[0]?.ua);

	// 2. refused while streaming
	await wsCall("SetStreamServiceSettings", { streamServiceType: "rtmp_custom", streamServiceSettings: { server: "rtmp://127.0.0.1:1935/live", key: "test" } });
	ffmpeg = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "error", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", "-f", "flv", join(T, "update-stream.flv")], { stdio: "ignore" });
	await sleep(1500);
	await wsCall("StartStream");
	const live = await waitFor(async () => (await wsCall("GetStreamStatus")).data?.outputActive, 30000);
	const p1 = press(dockArgs, "Install update");
	const refused = await waitLine(log1, /update refused while streaming \(on press\)/, 15000);
	await sleep(1000);
	shot("EVO TV Playout update", "update-82-refused-streaming.png");
	const box = texts(["--window", "EVO TV Playout update"]);
	const stillLive = (await wsCall("GetStreamStatus")).data?.outputActive;
	note("refused-while-streaming", !!live && p1.ok && !!refused && /Stop streaming first/.test(box) && assetRequests() === 0 && stillLive === true,
		`streaming ${!!live}, ${p1.out}, log "${refused?.[0]}", box "${(box.match(/Stop streaming first[^|]*/) || [""])[0].trim()}", downloads ${assetRequests()}, still streaming ${stillLive}`);
	press(["--window", "EVO TV Playout update"], "OK");
	await wsCall("StopStream");
	await waitFor(async () => !(await wsCall("GetStreamStatus")).data?.outputActive, 30000);

	// 3. a wrong digest is refused
	const dllBefore = sha(DLL_OUT);
	const p2 = press(dockArgs, "Install update");
	const mismatch = await waitLine(log1, /update checksum mismatch: got sha256 ([0-9a-f]{64}), GitHub says ([0-9a-f]{64})/, 120000);
	const refusedLine = await waitLine(log1, /update not installed: the download does not match[^\r\n]*/, 10000);
	await sleep(1000);
	const dockAfter = texts(dockArgs);
	shotDock("update-83-wrong-digest.png");
	note("wrong-digest-refused", p2.ok && mismatch?.[1] === NEW_SHA && mismatch?.[2] === "0".repeat(64) && !!refusedLine && /does not match the SHA-256/.test(dockAfter) &&
		child.exitCode === null && sha(DLL_OUT) === dllBefore && !existsSync(join(WORK, "setup.log")) && !existsSync(join(WORK, "EVO.TV.Playout.zip")),
		`downloads ${assetRequests()} (through the redirect), got ${mismatch?.[1]?.slice(0, 12)} vs published ${mismatch?.[2]?.slice(0, 12)}, OBS still open ${child.exitCode === null}, dll unchanged ${sha(DLL_OUT) === dllBefore}, zip thrown away ${!existsSync(join(WORK, "EVO.TV.Playout.zip"))}, no Setup run ${!existsSync(join(WORK, "setup.log"))}`);

	// 4. the right digest: install
	feed.digest = NEW_SHA;
	const checksBefore = (readLogText(log1).match(/update check \d+:/g) || []).length;
	const fresh = await waitFor(() => (readLogText(log1).match(/update check \d+:/g) || []).length > checksBefore, 60000);
	note("feed-corrected", !!fresh, "the next timer check read the right digest");
	const p3 = press(dockArgs, "Install update");
	const verified = await waitLine(log1, /update zip verified, sha256 ([0-9a-f]{64}) matches GitHub/, 120000);
	const unpacked = await waitLine(log1, /update Setup [^\r\n]* unpacked and checked \(file version ([\d.]+), sha256 ([0-9a-f]{64})\)/, 60000);
	const dialogUp = await waitFor(() => texts(["--window", "EVO TV Playout update"]).includes("Install and restart OBS"), 20000);
	const dialog = texts(["--window", "EVO TV Playout update"]);
	shot("EVO TV Playout update", "update-84-confirm.png");
	note("verified-and-asks", p3.ok && verified?.[1] === NEW_SHA && unpacked?.[1] === NEW + ".0" && !!dialogUp && /OBS will close, the update installs, and OBS opens again/.test(dialog) && /schedule, settings and playout keys are kept/.test(dialog),
		`sha256 ${verified?.[1]?.slice(0, 12)} matches, Setup file version ${unpacked?.[1]}, dialog: "${(dialog.match(/OBS will close[^|]*/) || [""])[0].trim()}"`);
	const oldPid = child.pid;
	const p4 = press(["--window", "EVO TV Playout update"], "Install and restart OBS");
	const helperStarted = await waitLine(log1, /update helper started \(pid (\d+)\): [^\r\n]*/, 15000);
	if (helperStarted && !/, per user;/.test(helperStarted[0])) {
		// this test installs per user: an "all users" run would put a Windows permission prompt on the owner's screen
		spawnSync("taskkill", ["/PID", helperStarted[1], "/F"]);
		throw new Error("the helper was about to run an all users Setup (" + helperStarted[0] + "); stopped it");
	}
	note("per-user-target", !!helperStarted && helperStarted[0].includes("OBS folder " + OBS), helperStarted?.[0]);
	// Within a minute. It once took 10: the helper had inherited OBS's handles (obs-websocket's socket among them), so OBS
	// could not finish exiting until the helper gave up waiting for it. The helper is now started without them.
	const t0 = Date.now();
	const closed = await waitFor(() => child.exitCode !== null, 120000);
	const secs = ((Date.now() - t0) / 1000).toFixed(1);
	note("obs-closed-by-plugin", p4.ok && !!helperStarted && !!closed && child.exitCode === 0 && Date.now() - t0 < 60000,
		`${p4.out}; ${helperStarted?.[0]}; OBS (pid ${oldPid}) exit code ${child.exitCode} after ${secs} s`);

	// the helper: Setup, then OBS again
	const seen2 = new Set(logNames());
	const log2 = await newLog(seen2, 240000);
	const loaded2 = await waitLine(log2, /\[evotv-playout\] loaded version ([\d.]+)/, 60000);
	const resultLine = await waitLine(log2, /\[evotv-playout\] update result: ([^\r\n]*)/, 30000);
	const sched2 = await waitLine(log2, /schedule has (\d+) programmes; (\d+) destinations, (\d+) with a readable key/, 30000);
	const upToDate = await waitLine(log2, /update check 1: up to date \(running ([\d.]+), latest ([\d.]+)\)/, 60000);
	const reopened = oursRunning();
	const helperLog = readLogText(join(WORK, "helper.log"));
	note("paths-with-spaces", OBS.includes(" ") && WORK.includes(" ") && /running Setup: [^\r\n]*"\/OBSDIR=[^"\r\n]* [^"\r\n]*"/.test(helperLog) && /"\/LOG=[^"\r\n]* [^"\r\n]*"/.test(helperLog),
		"OBS folder and temp folder both hold a space; the helper quoted /OBSDIR and /LOG whole and Setup read them");
	note("helper-ran-setup", /Setup sha256 checked again: [0-9a-f]{64}/.test(helperLog) && /Setup exit code 0/.test(helperLog) && /reopened OBS/.test(helperLog) && existsSync(join(WORK, "evotv-playout-updater.exe")) && existsSync(join(WORK, "setup.log")),
		(helperLog.match(/(OBS closed|running Setup: [^\r\n]{0,160}|Setup exit code \d+|reopened OBS, pid \d+)/g) || []).join(" | "));
	note("obs-reopened-on-new-version", loaded2?.[1] === NEW && reopened.length === 1 && / --portable/.test(reopened[0].cmd) && !/--startstreaming/.test(reopened[0].cmd),
		`log ${log2 && log2.slice(LOGS.length + 1)}: loaded version ${loaded2?.[1]}; process ${reopened[0]?.cmd}`);
	note("dock-says-updated", resultLine?.[1]?.startsWith(`Updated to ${NEW}`) && !!upToDate && upToDate[1] === NEW, `${resultLine?.[0]}; ${upToDate?.[0]}`);
	await sleep(2000);
	const title2 = await mainTitle();
	const dock2 = texts(await dockWindow(title2));
	note("dock-shows-updated", dock2.includes(`Updated to ${NEW}`) && !/Button\tInstall update/.test(dock2), dock2.split(/\r?\n/).filter((l) => /Updated|Install update/.test(l)).join(" / "));
	shotDock("update-85-updated.png");
	note("new-dll-installed", sha(DLL_OUT) === sha(dllOf(NEW)) && sha(DLL_OUT) !== oldDllSha, `installed dll ${sha(DLL_OUT)?.slice(0, 12)} = ${NEW} build ${sha(dllOf(NEW))?.slice(0, 12)}`);
	const disp = (/DisplayVersion\s+REG_SZ\s+(\S+)/.exec(spawnSync("reg", ["query", KEY, "/v", "DisplayVersion"], { encoding: "utf8" }).stdout || "") || [])[1];
	note("uninstall-entry-new-version", disp === NEW && regAppPath()?.toLowerCase() === APP.toLowerCase(), `DisplayVersion ${disp}, per user, ${regAppPath()}`);
	note("schedule-and-key-kept", itemIds(join(PCFG, "rundown.json")) === before.items && keyOf() === before.key && sched2?.[3] === "1" && sched2?.[1] === sched1?.[1],
		`${sched2?.[0]}; rundown ids same ${itemIds(join(PCFG, "rundown.json")) === before.items}; encrypted key same ${keyOf() === before.key}`);
	note("download-cleaned-after-update", !existsSync(join(WORK, "EVO.TV.Playout.zip")) && !existsSync(join(WORK, "unzipped")) && existsSync(join(WORK, "setup.log")) && existsSync(join(WORK, "helper.log")),
		"zip and unpacked Setup removed at the next start, setup.log and helper.log kept in " + WORK);
	note("key-never-logged", ![readLogText(log1), readLogText(log2), helperLog].some((t) => t.includes(keyPlain)), "the key's text is in no OBS log and not in the helper log");
	result = 0;
} catch (e) {
	console.log("FAIL " + (e.stack || e));
	note("ran-to-the-end", false, String(e.message || e));
} finally {
	await finish();
}

async function finish() {
	if (finishing) return;
	finishing = true;
	clearTimeout(watchdog);
	spawnSync("taskkill", ["/IM", "evotv-playout-updater.exe", "/F"]); // a helper still waiting must not install after the test
	await closeOurObs();
	if (ffmpeg && ffmpeg.exitCode === null) ffmpeg.kill();
	server.close();
	if (existsSync(join(APP, "unins000.exe"))) {
		spawnSync(join(APP, "unins000.exe"), ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"], { timeout: 120000 });
		await waitFor(() => regAppPath() === null && !existsSync(DLL_OUT), 30000);
	}
	note("uninstalled-after", regAppPath() === null && !existsSync(DLL_OUT) && existsSync(join(PCFG, "rundown.json")), "per user uninstall entry gone, plugin removed, schedule kept by the uninstaller's default");
	const ok = Object.values(observations).every((v) => v === true);
	writeFileSync(join(T, "update-e2e.json"), JSON.stringify({ at: new Date().toISOString(), from: FROM ? FROM.slice(ROOT.length + 1) : "", oldVersion: OLD, newVersion: NEW, oldDllSha, newDllSha: sha(dllOf(NEW)), newZipSha: NEW_SHA, observations, details, shots }, null, 2));
	console.log(ok && result === 0 ? `OK update-test ${Object.keys(observations).length} observations` : "FAIL update-test");
	process.exit(ok && result === 0 ? 0 : 1);
}

