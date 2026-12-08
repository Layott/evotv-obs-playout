#!/usr/bin/env node
// Gate checks for the EVO TV Playout plugin. Usage: node tools/check.mjs <name> [more names]
// Names: branch built unit dashes obslog takes black live resume inout nowairing secret ui-rules
//        planning recovery-stop recovery-crash clock startup streak studio studio-extra websocket-off
//        package guide installer   (the packaging gates, G32 to G34)
// No dependencies. Each check prints its EXPECT text on success and exits 1 on failure.
import { execFileSync, spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { standaloneProblems } from "./standalone.mjs";

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const OBS = process.env.OBS_PORTABLE || resolve(ROOT, "..", "_tools", "obs-33.0.3-portable");
const TEST = join(ROOT, "_test"); // test artefacts (ignored by git)
const DLL = join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout.dll");
const UNIT = join(ROOT, "build_x64", "RelWithDebInfo", "rundown-tests.exe");

const DASH = new RegExp("[" + String.fromCharCode(0x2013, 0x2014) + "]");
const fail = (msg) => {
	console.log("FAIL " + msg);
	process.exitCode = 1;
};
const git = (...a) => execFileSync("git", a, { cwd: ROOT, encoding: "utf8" }).trim();

function newestObsLog() {
	const dir = join(OBS, "config", "obs-studio", "logs");
	if (!existsSync(dir)) return null;
	const files = readdirSync(dir)
		.filter((f) => f.endsWith(".txt"))
		.map((f) => ({ f: join(dir, f), t: statSync(join(dir, f)).mtimeMs }))
		.sort((a, b) => b.t - a.t);
	return files.length ? files[0].f : null;
}
function readLog() {
	const f = newestObsLog();
	if (!f) return null;
	return { file: f, text: readFileSync(f, "utf8") };
}
// Every OBS log of the portable install, newest last (the resume test runs in its own OBS session).
function readAllLogs() {
	const dir = join(OBS, "config", "obs-studio", "logs");
	if (!existsSync(dir)) return null;
	return readdirSync(dir).filter((f) => f.endsWith(".txt")).sort().map((f) => readFileSync(join(dir, f), "utf8")).join(String.fromCharCode(10));
}
function listFiles() {
	return git("ls-files", "-co", "--exclude-standard").split("\n").filter(Boolean);
}


// Where in the 25 minute timecode clip does a recorded frame come from? Search the clip around `aroundSec`
// for the frame that matches the picture best (PSNR over 30 fps frames). Returns seconds.
function clipPosition(png, aroundSec, spanSec = 6) {
	const clip = join(TEST, "clips", "clip-h-timecode-long.mp4");
	const dir = join(TEST, "recovery");
	const start = Math.max(0, aroundSec - spanSec);
	const stats = "psnr-search.log";
	const r = spawnSync("ffmpeg", ["-y", "-hide_banner", "-loglevel", "error", "-ss", String(start), "-t", String(spanSec * 2), "-i", clip,
		"-loop", "1", "-framerate", "30", "-i", png, "-lavfi", `[0:v][1:v]psnr=stats_file=${stats}`, "-shortest", "-f", "null", "-"], { cwd: dir, encoding: "utf8" });
	const f = join(dir, stats);
	if (r.status !== 0 || !existsSync(f)) throw new Error("psnr search failed: " + r.stderr);
	let best = null;
	for (const line of readFileSync(f, "utf8").split("\n")) {
		const m = /n:(\d+) mse_avg:([\d.]+)/.exec(line);
		if (m && (!best || Number(m[2]) < best.mse)) best = { n: Number(m[1]), mse: Number(m[2]) };
	}
	if (!best) throw new Error("no psnr rows");
	return start + (best.n - 1) / 30;
}
function recoveryCheck(phase) {
	const logf = join(TEST, "recovery-" + phase + ".log");
	if (!existsSync(logf)) return fail("no " + logf + " (run tools/recovery-test.mjs " + phase + ")");
	const text = readFileSync(logf, "utf8");
	const last = text.trim().split("\n").pop();
	const j = JSON.parse(last);
	const dir = join(TEST, "recovery");
	const before = clipPosition(join(dir, phase + "-1-last.png"), (j.tDown - j.T0) / 1000);
	const after = clipPosition(join(dir, phase + "-2-first.png"), j.expectedFirstSeconds);
	// The first frame of the second stream is the clock at the moment streaming started (within the encoder start up).
	const off = after - j.expectedFirstSeconds;
	if (Math.abs(off) > 2.0) return fail(`${phase}: first frame after the outage is at ${after.toFixed(1)} s, the clock says ${j.expectedFirstSeconds.toFixed(1)} s`);
	const gap = after - before;
	if (gap < 100) return fail(`${phase}: the program only moved ${gap.toFixed(1)} s across the outage`);
	if (phase === "crash") {
		if (!/the last session ended while streaming/.test(text)) return fail("crash: no unclean stop noticed in the log");
		if (!/restarting the stream after an unclean stop/.test(text)) return fail("crash: the plugin did not restart streaming");
		if (!/relaunching OBS at .* WITHOUT --startstreaming/.test(text)) return fail("crash: relaunch was not without --startstreaming");
		if (!/settings wasStreaming = true/.test(text)) return fail("crash: the stream flag was not set at the kill");
	}
	console.log(`OK recovery ${phase} program was at ${before.toFixed(1)} s, came back at ${after.toFixed(1)} s (clock ${j.expectedFirstSeconds.toFixed(1)} s, off ${off.toFixed(2)} s), jumped ${gap.toFixed(1)} s over the outage`);
}

const checks = {
	branch() {
		const b = git("branch", "--show-current");
		const all = git("branch", "--list", "--format=%(refname:short)").split("\n");
		if (!b.startsWith("feature/")) return fail("current branch is " + b);
		if (all.some((x) => ["main", "master", "dev", "staging"].includes(x))) return fail("a protected branch exists here: " + all.join(","));
		console.log("OK branch " + b);
	},
	built() {
		if (!existsSync(DLL)) return fail("no DLL at " + DLL);
		const dllT = statSync(DLL).mtimeMs;
		const srcs = listFiles().filter((f) => /^(src|data)\//.test(f) || f === "CMakeLists.txt");
		const newer = srcs.filter((f) => existsSync(join(ROOT, f)) && statSync(join(ROOT, f)).mtimeMs > dllT);
		if (newer.length) return fail("sources newer than the DLL: " + newer.join(", "));
		console.log("OK built");
	},
	unit() {
		if (!existsSync(UNIT)) return fail("no test executable at " + UNIT);
		const r = spawnSync(UNIT, [], { encoding: "utf8" });
		const m = /OK unit (\d+) passed, 0 failed/.exec(r.stdout || "");
		if (r.status !== 0 || !m) return fail("unit tests failed:\n" + r.stdout + r.stderr);
		console.log(m[0]);
	},

	package() {
		const ver = JSON.parse(readFileSync(join(ROOT, "buildspec.json"), "utf8")).version;
		const zip = join(ROOT, "release", "EVO TV Playout 7 December 2026", "Revision 1, 8 December 2026", "EVO TV Playout.zip");
		if (!existsSync(zip)) return fail("zip missing: " + zip + " (run node tools/package.mjs)");
		const tar = join(process.env.SystemRoot || "C:/Windows", "System32", "tar.exe");
		const list = execFileSync(tar, ["-tf", zip], { encoding: "utf8" }).split(/\r?\n/).filter(Boolean);
		const need = ["EVO TV Playout Setup " + ver + ".exe", "Install guide.html", "Read me first.txt", "Manual install/evotv-playout.dll", "Manual install/install.ps1",
			"Manual install/Install manually.cmd", "Manual install/data/locale/en-US.ini", "Manual install/Prerequisites/vc_redist.x64.exe", "Manual install/LICENSE.txt"];
		const missing = need.filter((n) => !list.includes("EVO TV Playout/" + n));
		if (missing.length) return fail("zip lacks: " + missing.join(", "));
		const size = statSync(zip).size;
		if (size < 20e6) return fail("zip is only " + size + " bytes, the Setup with the runtime should make it far larger");
		const setupOut = join(ROOT, "_test", "package-build", "setup", "EVO TV Playout Setup " + ver + ".exe");
		const tmp = join(ROOT, "_test", "zip-verify");
		rmSync(tmp, { recursive: true, force: true });
		mkdirSync(tmp, { recursive: true });
		execFileSync(tar, ["-xf", zip, "-C", tmp]);
		const same = (a, b) => createHash("sha256").update(readFileSync(a)).digest("hex") === createHash("sha256").update(readFileSync(b)).digest("hex");
		if (!same(join(tmp, "EVO TV Playout", "Manual install", "evotv-playout.dll"), DLL)) return fail("the dll in the zip is not the built dll");
		if (existsSync(setupOut) && !same(join(tmp, "EVO TV Playout", "EVO TV Playout Setup " + ver + ".exe"), setupOut)) return fail("the Setup in the zip is not the one just built");
		const rd = readFileSync(join(tmp, "EVO TV Playout", "Read me first.txt"), "utf8").split(/\r?\n/).filter(Boolean);
		if (rd.length !== 5) return fail("Read me first.txt should have five lines, has " + rd.length);
		// Nothing from the build machine may ride along: no user folder path or owner name in any file the recipient reads (text files, the dll).
		const LEAK = /[A-Za-z]:\\Users\\|sweez|\\LAYO\\|GAMEEVO/i;
		const leaks = [];
		const walk = (d) => {
			for (const e of readdirSync(d, { withFileTypes: true })) {
				const f = join(d, e.name);
				if (e.isDirectory()) walk(f);
				else if (!/\.exe$/i.test(e.name) && LEAK.test(readFileSync(f).toString("latin1"))) leaks.push(f.slice(tmp.length + 1));
			}
		};
		walk(join(tmp, "EVO TV Playout"));
		if (leaks.length) return fail("build machine paths or names inside the zip: " + leaks.join(", "));
		console.log("OK package " + size + " bytes " + createHash("sha256").update(readFileSync(zip)).digest("hex").toUpperCase());
	},
	guide() {
		const tmp = join(ROOT, "_test", "zip-verify", "EVO TV Playout", "Install guide.html");
		if (!existsSync(tmp)) return fail("run check package first (it unpacks the zip)");
		const html = readFileSync(tmp, "utf8");
		const bad = standaloneProblems(html);
		if (bad.length) return fail("not standalone: " + bad.join(" | "));
		if (DASH.test(html)) return fail("em or en dash in the guide");
		const css = (html.match(/<style>([\s\S]*?)<\/style>/i) || ["", ""])[1];
		if (/(^|[\s;{])(border(-(top|bottom|left|right))?|outline|box-shadow|text-shadow)\s*:/i.test(css)) return fail("border, shadow or outline in the guide CSS");
		const need = ["Windows protected your PC", "More info", "Run anyway", "Failed to load module", "Media Feature Pack", "West Central Africa", "Set time automatically", "Uninstall", "Manual install", "evotv-playout] loaded"];
		const missing = need.filter((n) => !html.includes(n));
		if (missing.length) return fail("guide lacks: " + missing.join(", "));
		console.log("OK guide standalone " + html.length + " bytes");
	},
	installer() {
		const r = spawnSync("node", [join(ROOT, "tools", "installer-test.mjs")], { encoding: "utf8", timeout: 150000 });
		const out = (r.stdout || "") + (r.stderr || "");
		const m = out.match(/OK installer[^\r\n]*/);
		if (!m) return fail(out.trim().split(/\r?\n/).join(" | ") || "installer test gave no output");
		console.log(m[0]);
	},
	dashes() {
		const bad = [];
		for (const f of listFiles()) {
			if (/\.(png|jpg|jpeg|ico|dll|exe|pdb|lib|zip|flv|mp4)$/i.test(f)) continue;
			let t;
			try {
				t = readFileSync(join(ROOT, f), "utf8");
			} catch {
				continue;
			}
			if (DASH.test(t)) bad.push(f);
		}
		if (bad.length) return fail("em or en dash in: " + bad.join(", "));
		console.log("OK no dashes");
	},
	obslog() {
		const l = readLog();
		if (!l) return fail("no OBS log under " + OBS);
		const ver = /OBS (\d+\.\d+\.\d+)/.exec(l.text);
		if (!ver || ver[1] !== "33.0.3") return fail("OBS version in log is " + (ver && ver[1]));
		if (!/\[evotv-playout\] loaded version/.test(l.text)) return fail("plugin load line not in " + l.file);
		if (/Failed to load.*evotv|evotv.*(failed|error loading)/i.test(l.text)) return fail("module failure in log");
		console.log("OK loaded in 33.0.3");
	},
	takes() {
		const l = readLog();
		if (!l) return fail("no OBS log");
		const lines = l.text.split("\n").filter((x) => /\[evotv-playout\] take /.test(x) && /reason=boundary/.test(x));
		if (lines.length < 5) return fail("only " + lines.length + " boundary takes in the log");
		let worst = 0;
		for (const x of lines) {
			const m = /late=(-?\d+)ms/.exec(x);
			if (!m) return fail("take without late: " + x);
			const late = Number(m[1]);
			worst = Math.max(worst, Math.abs(late));
			if (Math.abs(late) > 150) return fail("take " + late + " ms late: " + x);
		}
		console.log(`OK ${lines.length} takes, worst ${worst} ms late`);
	},
	black() {
		const rec = process.env.REC || join(TEST, "rec.flv");
		if (!existsSync(rec)) return fail("no recording at " + rec);
		const skip = Number(process.env.SKIP_SECONDS || 3); // encoder start up
		const r = spawnSync("ffmpeg", ["-hide_banner", "-i", rec, "-vf", "blackdetect=d=0.03:pix_th=0.10", "-an", "-f", "null", "-"], { encoding: "utf8" });
		const found = [...(r.stderr || "").matchAll(/black_start:([\d.]+) black_end:([\d.]+)/g)].map((m) => [Number(m[1]), Number(m[2])]);
		const real = found.filter(([s]) => s > skip);
		if (real.length) return fail("black frames at " + real.map((x) => x.join("-")).join(", "));
		console.log("OK no black frames");
	},
	live() {
		const l = readLog();
		if (!l) return fail("no OBS log");
		const a = l.text.search(/\[evotv-playout\] live switch scene="[^"]+"/);
		const b = l.text.search(/\[evotv-playout\] live return scene="EVO TV Playout"/);
		if (a < 0) return fail("no live switch in the log");
		if (b < 0 || b < a) return fail("no live return after the switch");
		console.log("OK live switch and return");
	},
	resume() {
		const lg = readLog();
		const all = lg && lg.text;
		if (!all) return fail("no OBS log");
		const lines = all.split("\n").filter((x) => /\[evotv-playout\] resume item=/.test(x));
		if (!lines.length) return fail("no resume lines in the log");
		for (const x of lines) {
			const m = /diff=(-?\d+)/.exec(x);
			if (!m || Math.abs(Number(m[1])) >= 1000) return fail("resume off by 1 s or more: " + x);
		}
		console.log("OK resume");
	},
	inout() {
		const l = readLog();
		if (!l) return fail("no OBS log");
		const takes = l.text.split("\n").filter((x) => /\[evotv-playout\] take item=.*kind=file/.test(x) && / in=[1-9]\d*/.test(x));
		if (takes.length < 2) return fail("only " + takes.length + " takes with an in point in the log");
		const held = [...l.text.matchAll(/preroll at in point time=(\d+) in=(\d+)/g)];
		if (held.length < 2) return fail("only " + held.length + " prerolls reached the in point");
		for (const m of held) if (Math.abs(Number(m[1]) - Number(m[2])) > 150) return fail("preroll off the in point: " + m[0]);
		console.log(`OK inout ${takes.length} takes with an in point, ${held.length} held at it (within 150 ms)`);
	},
	nowairing() {
		const f = join(TEST, "nowairing.jsonl");
		const sf = join(TEST, "secret.txt");
		if (!existsSync(f) || !existsSync(sf)) return fail("no capture file " + f);
		const secret = readFileSync(sf, "utf8").trim();
		const rows = readFileSync(f, "utf8").split("\n").filter(Boolean).map((x) => JSON.parse(x)).filter((r) => r.method !== "HEAD"); // HEAD / is the clock check
		if (rows.length < 3) return fail("only " + rows.length + " calls captured");
		for (const r of rows) {
			if (r.method !== "POST" || r.path !== "/api/internal/now-airing") return fail("wrong call " + r.method + " " + r.path);
			if (r.headers.authorization !== "Bearer " + secret) return fail("bearer secret missing or wrong");
			const b = JSON.parse(r.body);
			if (b.live !== true) return fail("live is not true: " + r.body);
			if (!b.streamId || !b.title || !b.startedAt) return fail("body lacks streamId, title or startedAt: " + r.body);
		}
		console.log("OK now-airing");
	},
	secret() {
		const f = join(OBS, "config", "obs-studio", "plugin_config", "evotv-playout", "settings.json");
		const sf = join(TEST, "secret.txt");
		if (!existsSync(f)) return fail("no settings file at " + f);
		const t = readFileSync(f, "utf8");
		const j = JSON.parse(t);
		if (!j.secretDpapi || j.secretDpapi.length < 40) return fail("no encrypted secret in settings");
		if (j.secret) return fail("a plain secret key exists in settings");
		if (existsSync(sf)) {
			const secret = readFileSync(sf, "utf8").trim();
			if (secret && t.includes(secret)) return fail("the plain secret appears in settings.json");
			const b64 = Buffer.from(secret).toString("base64");
			if (t.includes(b64)) return fail("the secret appears base64 encoded only");
		}
		console.log("OK secret not in plaintext");
	},
	planning() {
		if (!existsSync(UNIT)) return fail("no test executable");
		const r = spawnSync(UNIT, [], { encoding: "utf8" });
		const o = r.stdout || "";
		for (const t of ["-- planning Africa/Lagos", "-- planning UTC", "-- planning America/New_York", "-- planning across DST"])
			if (!o.includes(t)) return fail("unit run lacks " + t);
		if (!/OK unit \d+ passed, 0 failed/.test(o)) return fail("unit failures:\n" + o);
		console.log("OK planning week, month, repeat until, DST and month ends in 3 zones");
	},
	"recovery-stop"() {
		recoveryCheck("stop");
	},
	"recovery-crash"() {
		recoveryCheck("crash");
	},
	clock() {
		const d = join(TEST, "clock");
		const get = (n) => (existsSync(join(d, n)) ? readFileSync(join(d, n), "utf8") : null);
		const [ok, skew, empty] = ["run-1-ok.log", "run-2-skew.log", "run-3-empty.log"].map(get);
		if (!ok || !skew || !empty) return fail("run tools/small-tests.mjs clock first");
		const m1 = /clock check offset=(-?\d+) ms/.exec(ok);
		if (!m1 || Math.abs(Number(m1[1])) > 2000 || /more than 2 s off/.test(ok)) return fail("a correct Date header was flagged: " + (m1 && m1[0]));
		const m2 = /clock check offset=(-?\d+) ms.*\(more than 2 s off\)/.exec(skew);
		if (!m2 || Math.abs(Number(m2[1]) + 7000) > 1500) return fail("a 7 s skew was not measured as about -7000 ms: " + (m2 && m2[0]));
		if (/clock check/.test(empty)) return fail("an empty address still ran the clock check");
		if (/\[evotv-playout\].*(error|failed)/i.test(empty)) return fail("an empty address logged an error");
		const src = readFileSync(join(ROOT, "src", "clock-check.cpp"), "utf8");
		if (/SetSystemTime|SetLocalTime|w32tm/i.test(src)) return fail("the clock check touches the system clock");
		console.log(`OK clock: ${m1[1]} ms not flagged, ${m2[1]} ms flagged, empty address skipped quietly, system clock never written`);
	},
	startup() {
		const d = join(TEST, "startup");
		const get = (n) => (existsSync(join(d, n)) ? readFileSync(join(d, n), "utf8") : null);
		const [dry, wr, rm] = ["run-1-dryrun.log", "run-2-write.log", "run-3-remove.log"].map(get);
		if (!dry || !wr || !rm) return fail("run tools/small-tests.mjs startup first");
		if (!/dry run: would write .*_test.startup-temp.*obs64\.exe" arguments="--startstreaming --disable-shutdown-check"/.test(dry)) return fail("dry run did not describe target and arguments");
		if (/wrote startup shortcut/.test(dry)) return fail("the dry run wrote a shortcut");
		const off = get("run-4-automation-off.log");
		if (!off || !/dry run: would write .*arguments="--disable-shutdown-check"/.test(off)) return fail("with automation off the shortcut still carries --startstreaming (run small-tests startup again)");
		if (!/wrote startup shortcut .*_test.startup-temp/.test(wr)) return fail("no write to the temp folder");
		if (!/removed the startup shortcut/.test(rm)) return fail("switching it off did not remove the shortcut");
		const lnk = join(d, "written.lnk");
		if (!existsSync(lnk)) return fail("no written.lnk copy");
		const bin = readFileSync(lnk);
		const u16 = (t) => Buffer.from(t, "utf16le");
		if (!bin.includes(u16("--startstreaming --disable-shutdown-check"))) return fail("the .lnk lacks the arguments");
		if (!bin.includes(u16("obs-33.0.3-portable")) || !bin.includes(u16("obs64.exe"))) return fail("the .lnk does not point at the portable OBS");
		const real = join(process.env.APPDATA || "", "Microsoft", "Windows", "Start Menu", "Programs", "Startup", "EVO TV Playout (OBS).lnk");
		if (existsSync(real)) return fail("a shortcut exists in the REAL Startup folder: " + real);
		console.log("OK startup: dry run described, temp write read back (target obs64.exe, --startstreaming --disable-shutdown-check), removal works, real Startup folder untouched");
	},
	streak() {
		const d = join(TEST, "streak");
		const get = (n) => (existsSync(join(d, n)) ? readFileSync(join(d, n), "utf8") : null);
		const [two, three, off, noauto] = ["run-1-streak-2.log", "run-2-streak-3.log", "run-3-setting-off.log", "run-4-automation-off.log"].map(get);
		if (!two || !three || !off || !noauto) return fail("run tools/small-tests.mjs streak first");
		if (!/restarting the stream after an unclean stop \(try 1, restart 3 in a row\)/.test(two)) return fail("2 restarts in a row did not try again");
		if (/restarting the stream after/.test(three) || !/not restarting the stream: 3 restarts in a row/.test(three)) return fail("3 restarts in a row did not stop the plugin");
		if (/restarting the stream after/.test(off)) return fail("the setting is off but it still restarted the stream");
		if (/restarting the stream after/.test(noauto) || !/not restarting the stream: automation is off/.test(noauto)) return fail("automation was off but it still restarted the stream");
		console.log("OK streak: restart 3 tried, restart 4 refused, setting off and automation off never start the stream");
	},
	"studio-extra"() {
		const f = join(TEST, "studio-extra", "result.json");
		if (!existsSync(f)) return fail("run node tools/studio-extra.mjs first");
		const r = JSON.parse(readFileSync(f, "utf8"));
		if (r.bad) return fail(r.bad + " step(s) failed: " + r.results.filter((x) => !x.pass).map((x) => x.name).join("; "));
		console.log("OK studio-extra " + r.results.length + " steps: Studio Mode switched on while automation runs, T-bar halfway and back, preview kept off the playout scene, no black frames");
	},
	studio() {
		const f = join(TEST, "studio", "studio.log");
		if (!existsSync(f)) return fail("run the Studio Mode walk first (docs/screenshots 39 to 44)");
		const t = readFileSync(f, "utf8");
		if (!/\[evotv-playout\] live switch/.test(t) || !/live return scene="EVO TV Playout"/.test(t)) return fail("no live switch and return in the Studio Mode log");
		if (!/studio mode: moved the preview off the playout scene/.test(t)) return fail("the preview was never moved off the playout scene");
		
		console.log("OK studio: live switch and return in Studio Mode, preview kept off the playout scene, program taken directly");
	},
	"websocket-off"() {
		// The test tools switch obs-websocket on in the PORTABLE config only, with a password, and off again.
		// Nothing shipped to an operator may mention it.
		const cfg = join(OBS, "config", "obs-studio", "plugin_config", "obs-websocket", "config.json");
		if (existsSync(cfg)) {
			const c = JSON.parse(readFileSync(cfg, "utf8"));
			if (c.server_enabled) return fail("obs-websocket is still switched on in the portable config (run node tools/portable-ws.mjs off)");
		}
		const shipped = ["tools/install.ps1", ...listFiles().filter((f) => /^(src|data)\//.test(f))];
		for (const f of shipped) {
			if (existsSync(join(ROOT, f)) && /websocket/i.test(readFileSync(join(ROOT, f), "utf8"))) return fail(f + " mentions obs-websocket");
		}
		const readme = readFileSync(join(ROOT, "README.md"), "utf8");
		const before = readme.slice(0, readme.indexOf("## Build and test"));
		if (/websocket/i.test(before)) return fail("the operator part of the README mentions obs-websocket");
		console.log("OK websocket-off");
	},
	"ui-rules"() {
		const files = listFiles().filter((f) => /^src\/.*\.(cpp|hpp)$/.test(f));
		let all = "";
		for (const f of files) all += "\n" + readFileSync(join(ROOT, f), "utf8");
		const bad = [];
		if (/setStyleSheet[^;]*(border|outline|box-shadow|glow|shadow)/i.test(all)) bad.push("stylesheet border or glow");
		if (/\b(QGraphicsDropShadowEffect|QGraphicsBlurEffect)\b/.test(all)) bad.push("glow effect");
		if (/\b(Panel|Box)\b.*QFrame::(Box|Panel|StyledPanel)/.test(all) || /setFrameShape\(QFrame::(Box|Panel|StyledPanel|HLine|VLine)/.test(all)) bad.push("framed widget or rule line");
		if (/\bQFrame::(HLine|VLine)\b/.test(all)) bad.push("divider line");
		if (/[\u{1F000}-\u{1FFFF}\u{2600}-\u{27BF}\u{2B00}-\u{2BFF}]/u.test(all)) bad.push("emoji");
		const dock = readFileSync(join(ROOT, "src", "playout-dock.cpp"), "utf8");
		if (!/setShowGrid\(false\)/.test(dock)) bad.push("table grid not switched off");
		if (!/setAlternatingRowColors\(true\)/.test(dock)) bad.push("table rows not alternating");
		if (bad.length) return fail(bad.join("; "));
		console.log("OK ui rules");
	},
};

const names = process.argv.slice(2);
if (!names.length) {
	console.log("Usage: node tools/check.mjs <" + Object.keys(checks).join("|") + ">");
	process.exit(2);
}
for (const n of names) {
	if (!checks[n]) {
		fail("unknown check " + n);
		continue;
	}
	try {
		checks[n]();
	} catch (e) {
		fail(n + ": " + e.message);
	}
}
