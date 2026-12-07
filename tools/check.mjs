#!/usr/bin/env node
// Gate checks for the EVO TV Playout plugin. Usage: node tools/check.mjs <name> [more names]
// Names: branch built unit dashes obslog takes black live resume inout nowairing secret ui-rules
// No dependencies. Each check prints its EXPECT text on success and exits 1 on failure.
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync, statSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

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
		const all = readAllLogs();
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
		const rows = readFileSync(f, "utf8").split("\n").filter(Boolean).map((x) => JSON.parse(x));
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
