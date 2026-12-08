#!/usr/bin/env node
// Proves the Setup without a window: installs into a throwaway fake OBS folder under _test (never ProgramData,
// never the real OBS), upgrades, refuses while an "obs64.exe" runs, dry-runs the VC++ step, uninstalls, and
// checks the schedule survives. Needs the Setup built by tools/package.mjs.  Usage: node tools/installer-test.mjs
// Prints one "OK installer ..." line, exits 1 with FAIL lines otherwise.
import { spawn, spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const version = JSON.parse(readFileSync(join(ROOT, "buildspec.json"), "utf8")).version;
const SETUP = join(ROOT, "_test", "package-build", "setup", `EVO TV Playout Setup ${version}.exe`);
const DLL = process.env.EVOTV_DLL_EXPECT || join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout.dll"); // override only to prove this test can fail
const REAL_OBS_EXE = join(ROOT, "..", "_tools", "obs-33.0.3-portable", "bin", "64bit", "obs64.exe");
const WORK = join(ROOT, "_test", "installer-fake");
const OBS = join(WORK, "obs");
const KEY = "HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{6D3F9B52-8C1E-4A7B-B0D4-EC7A51F2A9C3}_is1";

const problems = [];
const must = (cond, msg) => { if (!cond) problems.push(msg); };
const sha = (f) => createHash("sha256").update(readFileSync(f)).digest("hex");
const keyExists = () => spawnSync("reg", ["query", KEY], { encoding: "utf8" }).status === 0;
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
function setup(args, label) {
	const log = join(WORK, `${label}.log`);
	const r = spawnSync(SETUP, ["/CURRENTUSER", "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", `/OBSDIR=${OBS}`, `/LOG=${log}`, ...args], { encoding: "utf8", timeout: 90000 });
	return { code: r.status, log: existsSync(log) ? readFileSync(log, "utf8") : "" };
}

if (!existsSync(SETUP)) { console.log("FAIL Setup not built: " + SETUP + " (run node tools/package.mjs)"); process.exit(1); }
if (!existsSync(REAL_OBS_EXE)) { console.log("FAIL need obs64.exe of the portable OBS to read a version from: " + REAL_OBS_EXE); process.exit(1); }

rmSync(WORK, { recursive: true, force: true });
mkdirSync(join(OBS, "bin", "64bit"), { recursive: true });
copyFileSync(REAL_OBS_EXE, join(OBS, "bin", "64bit", "obs64.exe"));
const cfg = join(OBS, "config", "obs-studio", "plugin_config", "evotv-playout");
mkdirSync(cfg, { recursive: true });
writeFileSync(join(cfg, "rundown.json"), '{"items":[{"id":"test-schedule"}]}');
writeFileSync(join(cfg, "settings.json"), '{"stream":"keep-me"}');
const schedBefore = sha(join(cfg, "rundown.json")) + sha(join(cfg, "settings.json"));
const dllOut = join(OBS, "obs-plugins", "64bit", "evotv-playout.dll");
const dataOut = join(OBS, "data", "obs-plugins", "evotv-playout", "locale", "en-US.ini");
const appDir = join(OBS, "obs-plugins", "evotv-playout");

// 1. A running obs64.exe stops Setup before anything is copied.
const dummyDir = join(WORK, "dummy");
mkdirSync(dummyDir, { recursive: true });
copyFileSync(join(process.env.SystemRoot, "System32", "PING.EXE"), join(dummyDir, "obs64.exe"));
const dummy = spawn(join(dummyDir, "obs64.exe"), ["-n", "40", "127.0.0.1"], { stdio: "ignore" });
await sleep(1500);
const refused = setup([], "1-obs-running");
must(refused.code !== 0, "Setup did not stop while obs64.exe was running (exit " + refused.code + ")");
must(!existsSync(dllOut), "plugin copied although OBS was running");
must(/OBS Studio is running/.test(refused.log) || refused.code !== 0, "no refusal in the log");
spawnSync("taskkill", ["/PID", String(dummy.pid), "/F"]);
await sleep(800);

// 2. Dry run of the VC++ step: an old runtime is detected and the silent command is only logged.
const dry = setup(["/DRYRUN=1", "/FAKEVC=14.40.33810"], "2-dry-vc");
must(dry.code === 0, "dry run install failed, exit " + dry.code);
must(/DRY RUN: would run ".*vc_redist\.x64\.exe" \/install \/quiet \/norestart/.test(dry.log), "VC++ dry run line missing");
must(/Will be installed\. This PC has: 14\.40\.33810/.test(dry.log), "old VC++ not detected");
spawnSync(join(appDir, "unins000.exe"), ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART"]);
await sleep(2500);

// 3. Real install. This PC's runtime is new enough, so no redistributable runs.
const inst = setup([], "3-install");
must(inst.code === 0, "install failed, exit " + inst.code);
must(existsSync(dllOut) && sha(dllOut) === sha(DLL), "installed dll differs from the built dll");
must(existsSync(dataOut), "locale file not installed");
must(existsSync(join(appDir, "Install guide.html")), "guide not installed");
must(existsSync(join(appDir, "unins000.exe")), "uninstaller not written");
must(keyExists(), "uninstall entry not registered");
must(/Installed 14\.\d+\.\d+/.test(inst.log) && !/DRY RUN/.test(inst.log), "VC++ detection line missing");
must(!/vc_redist exit code/.test(inst.log), "the VC++ installer ran although the runtime was new enough");

// 4. Upgrade in place, schedule untouched.
const upg = setup([], "4-upgrade");
must(upg.code === 0, "upgrade failed, exit " + upg.code);
must(sha(join(cfg, "rundown.json")) + sha(join(cfg, "settings.json")) === schedBefore, "schedule or settings changed by install or upgrade");
must(keyExists(), "uninstall entry lost on upgrade");

// 5. Uninstall (silent answer to "keep the schedule" is yes).
const un = spawnSync(join(appDir, "unins000.exe"), ["/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", `/LOG=${join(WORK, "5-uninstall.log")}`]);
await sleep(3500);
must(!existsSync(dllOut), "dll still there after uninstall");
must(!existsSync(join(OBS, "data", "obs-plugins", "evotv-playout")), "data folder still there after uninstall");
must(!existsSync(appDir), "uninstaller folder still there after uninstall");
must(!keyExists(), "uninstall entry still registered");
must(existsSync(join(cfg, "rundown.json")) && sha(join(cfg, "rundown.json")) + sha(join(cfg, "settings.json")) === schedBefore, "schedule not kept by uninstall");
must(!existsSync(join(OBS, "obs-plugins")) || readdirSync(join(OBS, "obs-plugins")).length === 0, "uninstall left folders in obs-plugins");

if (problems.length) { for (const p of problems) console.log("FAIL " + p); process.exit(1); }
console.log("OK installer: OBS-running refusal, VC++ dry run, install, upgrade, uninstall, schedule kept");
