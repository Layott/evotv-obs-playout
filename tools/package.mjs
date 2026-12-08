#!/usr/bin/env node
// One command: rebuild the DLL, build the Setup, assemble the zip in a dated set and revision folder.
//   node tools/package.mjs [--rebuild] [--skip-build] [--set "7 December 2026"] [--revision 1] [--note "8 December 2026"]
//     --rebuild     overwrite the revision folder when it was never sent (default: refuse to write into a folder that has files)
//     --skip-build  skip the cmake step (use the DLL that is already built)
//   Test releases for tools/update-test.mjs (never written to release/, only under _test):
//     --skip-build --version 0.4.1 --dll <dll> --helper <exe> --out-zip _test/.../EVO.TV.Playout.zip
// Output: release/EVO TV Playout <set date>/Revision <n>, <note date>/EVO TV Playout.zip (release/ is not in git).
// No dependencies. Needs Inno Setup 6 (winget install JRSoftware.InnoSetup) and tar.exe (Windows 10 and later).
import { spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import {
	copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync,
} from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { standaloneProblems } from "./standalone.mjs";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const args = process.argv.slice(2);
const flag = (n) => args.includes("--" + n);
const opt = (n, d) => {
	const i = args.indexOf("--" + n);
	return i >= 0 && args[i + 1] ? args[i + 1] : d;
};
const SET_DATE = opt("set", "7 December 2026");
const REVISION = opt("revision", "1");
const NOTE_DATE = opt("note", "8 December 2026");

const fail = (m) => {
	console.error("FAIL " + m);
	process.exit(1);
};
const sha256 = (f) => createHash("sha256").update(readFileSync(f)).digest("hex").toUpperCase();
const run = (cmd, a, o = {}) => {
	const r = spawnSync(cmd, a, { encoding: "utf8", ...o });
	if (r.error) fail(`${cmd}: ${r.error.message}`);
	return r;
};
const TAR = (process.env.SystemRoot || "C:/Windows") + "/System32/tar.exe"; // bsdtar writes real zips (Git's GNU tar reads "C:" as a host)
const DASH = new RegExp("[" + String.fromCharCode(0x2013, 0x2014) + "]");

const OUT_ZIP = opt("out-zip", "") ? resolve(opt("out-zip", "")) : "";
if (OUT_ZIP && !OUT_ZIP.toLowerCase().startsWith(join(ROOT, "_test").toLowerCase() + "\\")) fail("--out-zip must be under _test (test releases never go to release/)");
if (!OUT_ZIP && (opt("version", "") || opt("dll", "") || opt("helper", ""))) fail("--version, --dll and --helper are for test releases only (with --out-zip)");
const version = opt("version", JSON.parse(readFileSync(join(ROOT, "buildspec.json"), "utf8")).version);
console.log(`EVO TV Playout ${version}${OUT_ZIP ? " (test release)" : ""}`);

// 1. The DLL, rebuilt from source, and the update helper built with it.
const DLL = opt("dll", "") ? resolve(opt("dll", "")) : join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout.dll");
const HELPER = opt("helper", "") ? resolve(opt("helper", "")) : join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout-updater.exe");
if (!flag("skip-build") && !opt("dll", "")) {
	const cmake = [
		"cmake",
		"C:/Program Files (x86)/Microsoft Visual Studio/18/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe",
		"C:/Program Files/CMake/bin/cmake.exe",
	].find((c) => c === "cmake" ? spawnSync("cmake", ["--version"]).status === 0 : existsSync(c));
	if (!cmake) fail("cmake not found (Visual Studio Build Tools ship one, see docs/HANDOVER.md)");
	console.log("building the plugin ...");
	const b = run(cmake, ["--build", "build_x64", "--config", "RelWithDebInfo"], { cwd: ROOT, stdio: "inherit" });
	if (b.status !== 0) fail("cmake build failed");
}
if (!existsSync(DLL)) fail("evotv-playout.dll not built: " + DLL);
if (!existsSync(HELPER)) fail("evotv-playout-updater.exe not built: " + HELPER);
console.log("dll " + statSync(DLL).size + " bytes sha256 " + sha256(DLL));
console.log("helper " + statSync(HELPER).size + " bytes sha256 " + sha256(HELPER));

// 2. Microsoft's VC++ runtime, pinned by hash and checked for a Microsoft signature.
const vc = JSON.parse(readFileSync(join(ROOT, "installer", "vc-redist.json"), "utf8"));
const VC = join(ROOT, "installer", "prereq", "vc_redist.x64.exe");
if (!existsSync(VC)) {
	console.log("downloading " + vc.url + " ...");
	mkdirSync(dirname(VC), { recursive: true });
	const res = await fetch(vc.url, { redirect: "follow" });
	if (!res.ok) fail("download failed: " + res.status);
	writeFileSync(VC, Buffer.from(await res.arrayBuffer()));
}
if (sha256(VC) !== vc.sha256.toUpperCase())
	fail(`vc_redist.x64.exe hash ${sha256(VC)} differs from the pin in installer/vc-redist.json. Microsoft may have published a newer one: verify its signature, then update the pin.`);
const sig = run("powershell", [
	"-NoProfile", "-Command",
	`$s = Get-AuthenticodeSignature '${VC}'; "$($s.Status)|$($s.SignerCertificate.Subject)"`,
]).stdout.trim();
if (!sig.startsWith("Valid|") || !sig.includes("Microsoft Corporation")) fail("vc_redist.x64.exe signature: " + sig);
console.log("vc_redist " + vc.version + " sha256 " + sha256(VC) + " signature " + sig);

// 3. The install guide: version and screenshots filled in, then proven standalone.
let guide = readFileSync(join(ROOT, "installer", "install-guide.html"), "utf8").replaceAll("{{VERSION}}", version);
guide = guide.replace(/<!--SHOT:([a-z0-9-]+)-->/g, (_, name) => {
	const f = join(ROOT, "installer", "guide-images", name + ".png");
	if (!existsSync(f)) fail("guide image missing: " + f);
	return "data:image/png;base64," + readFileSync(f).toString("base64");
});
const problems = standaloneProblems(guide);
if (problems.length) fail("Install guide is not standalone: " + problems.join(" | "));
if (DASH.test(guide)) fail("Install guide holds an em or en dash");
const work = join(ROOT, "_test", OUT_ZIP ? "package-build-test-" + version : "package-build"); // a test release never touches the real build area
rmSync(work, { recursive: true, force: true });
mkdirSync(work, { recursive: true });
const GUIDE = join(work, "Install guide.html");
writeFileSync(GUIDE, guide);
console.log("guide " + statSync(GUIDE).size + " bytes, standalone");

// The plugin's data folder as it ships: the files in data/ plus the update helper (a built file, not kept in git).
const copyTree = (from, to) => {
	mkdirSync(to, { recursive: true });
	for (const e of readdirSync(from, { withFileTypes: true }))
		e.isDirectory() ? copyTree(join(from, e.name), join(to, e.name)) : copyFileSync(join(from, e.name), join(to, e.name));
};
const DATA = join(work, "data");
copyTree(join(ROOT, "data"), DATA);
copyFileSync(HELPER, join(DATA, "evotv-playout-updater.exe"));

// 4. The Setup.
const ISCC = [
	process.env.LOCALAPPDATA + "/Programs/Inno Setup 6/ISCC.exe",
	"C:/Program Files (x86)/Inno Setup 6/ISCC.exe",
	"C:/Program Files/Inno Setup 6/ISCC.exe",
].find(existsSync);
if (!ISCC) fail("Inno Setup 6 not found: winget install JRSoftware.InnoSetup");
const outDir = join(work, "setup");
mkdirSync(outDir, { recursive: true });
const iscc = run(ISCC, [
	"/Q",
	"/DAppVersion=" + version,
	"/DDllPath=" + DLL,
	"/DDataDir=" + DATA,
	"/DGuidePath=" + GUIDE,
	"/DVcRedist=" + VC,
	"/DVcRedistVersion=" + vc.version,
	"/DLicensePath=" + join(ROOT, "LICENSE"),
	"/DOutDir=" + outDir,
	join(ROOT, "installer", "EVOTVPlayout.iss"),
]);
if (iscc.status !== 0) fail("Inno Setup failed:\n" + iscc.stdout + iscc.stderr);
const SETUP_NAME = `EVO TV Playout Setup ${version}.exe`;
const SETUP = join(outDir, SETUP_NAME);
if (!existsSync(SETUP)) fail("Setup was not produced: " + SETUP);
console.log("setup " + statSync(SETUP).size + " bytes sha256 " + sha256(SETUP));

// 5. The package folder, then the zip.
const stage = join(work, "stage", "EVO TV Playout");
mkdirSync(join(stage, "Manual install", "data"), { recursive: true });
mkdirSync(join(stage, "Manual install", "Prerequisites"), { recursive: true });
copyFileSync(SETUP, join(stage, SETUP_NAME));
copyFileSync(GUIDE, join(stage, "Install guide.html"));
copyFileSync(DLL, join(stage, "Manual install", "evotv-playout.dll"));
copyFileSync(join(ROOT, "installer", "manual-install.ps1"), join(stage, "Manual install", "install.ps1"));
copyFileSync(join(ROOT, "installer", "manual-install.cmd"), join(stage, "Manual install", "Install manually.cmd"));
copyFileSync(join(ROOT, "LICENSE"), join(stage, "Manual install", "LICENSE.txt"));
copyFileSync(VC, join(stage, "Manual install", "Prerequisites", "vc_redist.x64.exe"));
copyTree(DATA, join(stage, "Manual install", "data"));
const readme = [
	`EVO TV Playout ${version}: plugin for OBS Studio 32 and 33 (Windows 10 or 11, 64-bit).`,
	`1. Close OBS Studio, also the small icon near the clock. Keep this folder unzipped (do not run Setup from inside the zip window).`,
	`2. Double-click "${SETUP_NAME}" and follow the steps. Windows may say "Windows protected your PC": click More info, then Run anyway.`,
	`3. Open "Install guide.html" for every screen explained, the first-run settings and what to do when something goes wrong.`,
	`4. Setup not working? The "Manual install" folder has the plain files and a one-click fallback.`,
].join("\r\n") + "\r\n";
if (DASH.test(readme)) fail("Read me first holds a dash");
writeFileSync(join(stage, "Read me first.txt"), readme);

const setDir = join(ROOT, "release", `EVO TV Playout ${SET_DATE}`);
const revDir = join(setDir, `Revision ${REVISION}, ${NOTE_DATE}`);
let ZIP = OUT_ZIP;
if (OUT_ZIP) {
	mkdirSync(dirname(OUT_ZIP), { recursive: true });
	rmSync(OUT_ZIP, { force: true });
} else {
	if (existsSync(revDir) && readdirSync(revDir).length) {
		if (!flag("rebuild")) fail(`${revDir} already has files. A revision that was sent is never written into: use the next revision (--revision N --note "date"), or --rebuild for one never sent.`);
		rmSync(revDir, { recursive: true, force: true });
	}
	mkdirSync(revDir, { recursive: true });
	ZIP = join(revDir, "EVO TV Playout.zip");
}
const tar = run(TAR, ["-a", "-c", "-f", ZIP, "-C", join(work, "stage"), "EVO TV Playout"]);
if (tar.status !== 0) fail("zip failed: " + tar.stderr);
if (!OUT_ZIP) writeFileSync(
	join(setDir, "Read me first.txt"),
	[
		`EVO TV Playout, set of ${SET_DATE}.`,
		`The latest revision is "Revision ${REVISION}, ${NOTE_DATE}". Its "EVO TV Playout.zip" is the only thing to copy to the streaming PC.`,
		`Unzip it, then double-click "${SETUP_NAME}" and read "Install guide.html".`,
		`A revision that has been sent is never written into. The next change is the next numbered folder.`,
	].join("\r\n") + "\r\n",
);

// 6. Prove the zip: list it and name what is in it.
const list = run(TAR, ["-tf", ZIP]).stdout.split(/\r?\n/).filter(Boolean);
const need = [SETUP_NAME, "Install guide.html", "Read me first.txt", "Manual install/evotv-playout.dll", "Manual install/install.ps1", "Manual install/data/locale/en-US.ini", "Manual install/data/qt-plugins/tls/qschannelbackend.dll", "Manual install/data/evotv-playout-updater.exe", "Manual install/Prerequisites/vc_redist.x64.exe"];
for (const n of need) if (!list.includes("EVO TV Playout/" + n)) fail("zip lacks " + n);
console.log(list.map((l) => "  " + l).join("\n"));
console.log(`ZIP ${ZIP}\n  ${statSync(ZIP).size} bytes\n  sha256 ${sha256(ZIP)}`);
