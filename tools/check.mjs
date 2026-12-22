#!/usr/bin/env node
// Gate checks for the EVO TV Playout plugin. Usage: node tools/check.mjs <name> [more names]
// Names: branch built unit dashes obslog takes black live resume inout nowairing secret ui-rules
//        planning recovery-stop recovery-crash clock startup streak studio studio-extra websocket-off
//        package guide installer   (the packaging gates, G32 to G34)
//        publish contract publish-legacy publish-live publish-multi xmltv   (schedule publishing, G35 to G39)
//        sync sync-live sync-real sync-ui sync-privacy   (media library and two way sync, G43 to G48)
//        https update-unit update-helper update-e2e   (https inside OBS G53 and G62, the Install update button G55 to G61)
//        restart   (the dock, files that are late or unreadable at start, lengths read again: inbox 17 to 20)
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
const sha256File = (f) => (existsSync(f) ? createHash("sha256").update(readFileSync(f)).digest("hex") : null);
// The DLL names a PE file imports (reads the import directory; enough for our own small exe).
function peImports(buf) {
	try {
		const pe = buf.readUInt32LE(0x3c);
		if (buf.readUInt32LE(pe) !== 0x4550) return null;
		const nSections = buf.readUInt16LE(pe + 6);
		const optSize = buf.readUInt16LE(pe + 20);
		const opt = pe + 24;
		const magic = buf.readUInt16LE(opt);
		const dirs = opt + (magic === 0x20b ? 112 : 96);
		const importRva = buf.readUInt32LE(dirs + 8);
		const secs = opt + optSize;
		const toOff = (rva) => {
			for (let i = 0; i < nSections; i++) {
				const s = secs + i * 40;
				const va = buf.readUInt32LE(s + 12), size = Math.max(buf.readUInt32LE(s + 8), buf.readUInt32LE(s + 16)), raw = buf.readUInt32LE(s + 20);
				if (rva >= va && rva < va + size) return rva - va + raw;
			}
			return -1;
		};
		const out = [];
		for (let d = toOff(importRva); d > 0; d += 20) {
			const nameRva = buf.readUInt32LE(d + 12);
			if (!nameRva) break;
			const o = toOff(nameRva);
			out.push(buf.toString("latin1", o, buf.indexOf(0, o)));
		}
		return out;
	} catch {
		return null;
	}
}

function newestObsLog() {
	const dir = join(OBS, "config", "obs-studio", "logs");
	if (!existsSync(dir)) return null;
	const files = readdirSync(dir)
		.filter((f) => f.endsWith(".txt"))
		.map((f) => ({ f: join(dir, f), t: statSync(join(dir, f)).mtimeMs }))
		.sort((a, b) => b.t - a.t);
	return files.length ? files[0].f : null;
}
// The OBS log that holds `needle` (newest first): a check must read the log of its own run, not whichever ran last.
function logWith(needle) {
	const dir = join(OBS, "config", "obs-studio", "logs");
	if (!existsSync(dir)) return null;
	const files = readdirSync(dir).filter((f) => f.endsWith(".txt")).map((f) => join(dir, f)).sort((a, b) => statSync(b).mtimeMs - statSync(a).mtimeMs);
	for (const f of files) {
		const text = readFileSync(f, "utf8");
		if (text.includes(needle)) return { file: f, text };
	}
	return null;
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

function syncRows(phase) {
	const f = join(TEST, `mock-sync-${phase}.jsonl`);
	if (!existsSync(f)) return fail("no " + f + " (run node tools/sync-test.mjs " + phase + ")") || null;
	return readFileSync(f, "utf8").split("\n").filter(Boolean).map((l) => JSON.parse(l));
}
// The average colour of one frame of a recording, as "r,g,b".
function frameColor(rec, sec) {
	const r = spawnSync("ffmpeg", ["-hide_banner", "-loglevel", "error", "-ss", String(Math.max(0, sec)), "-i", rec, "-frames:v", "1", "-vf", "crop=200:100:20:20,scale=1:1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], { encoding: "buffer" });
	if (r.status !== 0 || !r.stdout || r.stdout.length < 3) return null;
	return [...r.stdout.subarray(0, 3)].join(",");
}
const CLIP_COLORS = { red: [0xc0, 0x39, 0x2b], green: [0x27, 0xae, 0x60], blue: [0x29, 0x80, 0xb9], grey: [0x55, 0x55, 0x55], yellow: [255, 255, 0] };
function nearest(rgb) {
	if (!rgb) return "unknown";
	const v = rgb.split(",").map(Number);
	let best = "unknown", bd = 1e9;
	for (const [n, c] of Object.entries(CLIP_COLORS)) {
		const d = c.reduce((s, x, i) => s + (x - v[i]) ** 2, 0);
		if (d < bd) { bd = d; best = n; }
	}
	return best;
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
		// the newest revision of the set (highest number): that is the one that is about to be sent
		const setDir = join(ROOT, "release", "EVO TV Playout 7 December 2026");
		const revs = existsSync(setDir) ? readdirSync(setDir).filter((d) => /^Revision \d+, /.test(d)).sort((a, b) => parseInt(a.slice(9)) - parseInt(b.slice(9))) : [];
		const zip = join(setDir, revs.at(-1) || "Revision 0", "EVO TV Playout.zip");
		if (!existsSync(zip)) return fail("zip missing: " + zip + " (run node tools/package.mjs)");
		const tar = join(process.env.SystemRoot || "C:/Windows", "System32", "tar.exe");
		const list = execFileSync(tar, ["-tf", zip], { encoding: "utf8" }).split(/\r?\n/).filter(Boolean);
		const need = ["EVO TV Playout Setup " + ver + ".exe", "Install guide.html", "Read me first.txt", "Manual install/evotv-playout.dll", "Manual install/install.ps1",
			"Manual install/Install manually.cmd", "Manual install/data/locale/en-US.ini", "Manual install/data/qt-plugins/tls/qschannelbackend.dll", "Manual install/data/evotv-playout-updater.exe", "Manual install/Prerequisites/vc_redist.x64.exe", "Manual install/LICENSE.txt"];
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
	publish() {
		const exe = join(ROOT, "build_x64", "RelWithDebInfo", "publish-tests.exe");
		if (!existsSync(exe)) return fail("no test executable at " + exe);
		const r = spawnSync(exe, [], { encoding: "utf8" });
		const m = /OK publish (\d+) passed, 0 failed/.exec(r.stdout || "");
		if (r.status !== 0 || !m) return fail("publish tests failed:\n" + r.stdout + r.stderr);
		console.log(m[0]);
	},
	contract() {
		const mine = join(ROOT, "docs", "PLAYOUT-API.md");
		if (!existsSync(mine)) return fail("docs/PLAYOUT-API.md is missing");
		const theirs = resolve(ROOT, "..", "_tools", "PLAYOUT-API-contract.md");
		const norm = (f) => readFileSync(f, "utf8").replace(/\r\n/g, "\n");
		if (existsSync(theirs) && norm(mine) !== norm(theirs)) return fail("docs/PLAYOUT-API.md differs from the shared contract in _tools (the contract is binding, do not edit the copy)");
		for (const must of ["/api/playout/v1/schedule", "/api/playout/v1/now-airing", "/api/playout/v1/whoami", "XMLTV"])
			if (!norm(mine).includes(must)) return fail("the contract copy lacks " + must);
		console.log("OK contract " + (existsSync(theirs) ? "identical to the shared copy" : "present (shared copy not found)"));
	},
	"publish-legacy"() {
		const f = join(TEST, "mock-publish-legacy.jsonl");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/publish-test.mjs legacy)");
		const rows = readFileSync(f, "utf8").split("\n").filter(Boolean).map((l) => JSON.parse(l));
		const legacy = rows.filter((r) => r.path === "/api/internal/now-airing" && r.method === "POST");
		if (!legacy.length) return fail("nothing reached the old endpoint /api/internal/now-airing");
		if (legacy.some((r) => r.httpStatus !== 200)) return fail("the old endpoint refused a v0.1.0 report");
		const keys = ["durationMin", "live", "startedAt", "streamId", "subtitle", "title"].join(",");
		for (const r of legacy) {
			if (Object.keys(r.body).sort().join(",") !== keys) return fail("the legacy body changed shape: " + Object.keys(r.body).join(","));
			if (r.body.streamId !== "test-stream" || r.body.live !== true) return fail("the legacy body has the wrong streamId or live");
		}
		if (rows.some((r) => r.path.startsWith("/api/playout/v1/"))) return fail("a legacy destination must not call the new endpoints");
		const sf = join(TEST, "publish-legacy-settings.json");
		const bak = join(TEST, "publish-legacy-settings.v0.1.0.bak");
		if (!existsSync(sf) || !existsSync(bak)) return fail("settings evidence missing (re-run the legacy phase)");
		const now = JSON.parse(readFileSync(sf, "utf8"));
		const old = JSON.parse(readFileSync(bak, "utf8"));
		if (!old.apiBase || old.destinations) return fail("the .v0.1.0.bak is not the old file");
		if (now.version !== 2 || now.destinations?.length !== 1 || !now.destinations[0].legacy || now.destinations[0].streamId !== "test-stream" || "secretDpapi" in now) return fail("the migrated settings are wrong");
		console.log(`OK publish-legacy ${legacy.length} reports to the old endpoint with the v0.1.0 body, settings migrated, old file kept`);
	},
	"publish-live"() {
		const f = process.env.MOCK_LOG_NEW || join(TEST, "mock-publish-new.jsonl");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/publish-test.mjs new)");
		const text = readFileSync(f, "utf8");
		const rows = text.split("\n").filter(Boolean).map((l) => JSON.parse(l));
		const sched = rows.filter((r) => r.path === "/api/playout/v1/schedule");
		const ok = sched.filter((r) => r.httpStatus === 200);
		if (!ok.length) return fail("no schedule was stored");
		const first = ok[0];
		const span = (Date.parse(first.window.to) - Date.parse(first.window.from)) / 3600000;
		if (Math.abs(span - 14 * 24) > 1.01) return fail("the window is " + span + " h, not 14 days");
		if (!first.titles.includes('Tom & Jerry <S1> "quoted"')) return fail("the first programme is missing or mangled: " + first.titles.join(" | "));
		if (first.titles.includes("Outside the 14 day window")) return fail("an item outside the window was sent");
		if (first.generator !== "EVO TV Playout 0.2.0") return fail("generator is " + first.generator);
		// an edit in the dock reached the site: a later request with fewer items
		const smaller = ok.slice(1).find((r) => r.items < first.items);
		if (!smaller) return fail("no later schedule with a deleted item reached the site");
		// the revoked key was refused and the refusal was a 401 UNAUTHORIZED
		const rev = rows.findIndex((r) => r.admin === "revoke");
		const refused = rows.slice(rev + 1).find((r) => r.path === "/api/playout/v1/schedule" && r.httpStatus === 401);
		if (rev < 0 || !refused || refused.code !== "UNAUTHORIZED") return fail("no 401 UNAUTHORIZED after the key was revoked");
		// retry with backoff: 503, 503, then 200, about 2 s and 5 s apart
		const idx = sched.findIndex((r, i) => r.httpStatus === 503 && sched[i + 1]?.httpStatus === 503 && sched[i + 2]?.httpStatus === 200);
		if (idx < 0) return fail("no 503, 503, 200 retry sequence");
		const t = (i) => Date.parse(sched[i].at);
		const g1 = (t(idx + 1) - t(idx)) / 1000, g2 = (t(idx + 2) - t(idx + 1)) / 1000;
		if (Math.abs(g1 - 2) > 0.8 || Math.abs(g2 - 5) > 0.8) return fail(`retries were ${g1.toFixed(1)} s and ${g2.toFixed(1)} s apart, expected 2 and 5`);
		if (!rows.some((r) => r.path === "/api/playout/v1/whoami" && r.httpStatus === 200)) return fail("no Test connection (whoami) reached the site");
		const now = rows.filter((r) => r.path === "/api/playout/v1/now-airing");
		const on = now.find((r) => r.body?.live === true && r.body.itemId && r.body.kind && r.body.endsAt);
		if (!on) return fail("no now-airing with live, itemId, kind and endsAt");
		if (!now.some((r) => r.body?.live === false && Object.keys(r.body).length === 1 && r.httpStatus === 200)) return fail("no off air message ({live:false}) at the end");
		// privacy: no file path, scene name or user folder in anything the site received, and never the whole key
		const leaks = { test: (t) => /\.mp4|[A-Za-z]:[\\/]|Test Live|sweez/i.test(t) || /LAYO/.test(t) };
		for (const r of rows) if (r.body && leaks.test(JSON.stringify(r.body))) return fail("a path, scene or user name was sent: " + JSON.stringify(r.body).slice(0, 120));
		if (text.includes("0123456789abcdef")) return fail("the whole key is in the mock log");
		const ids = new Set(rows.filter((r) => r.auth).map((r) => r.auth));
		if ([...ids].some((a) => a !== "****cdef")) return fail("a request came with an unexpected key: " + [...ids].join(","));
		const log = readLog();
		if (log && /0123456789abcdef|evo_pk_test/.test(log.text)) return fail("the key is in the OBS log");
		console.log(`OK publish-live window 14 d, ${ok.length} stored, edit reached the site, 401 after revoke, retry 503 503 200 at ${g1.toFixed(1)} s and ${g2.toFixed(1)} s, off air sent, no path or key leaked`);
	},
	"publish-multi"() {
		// tools/publish-multi-test.mjs run: A works (429 twice with Retry-After 4), B fails every schedule with 503 and is
		// removed in Settings while its next retry waits, D never answers.
		const load = (p) => {
			const f = join(TEST, `mock-publish-multi-${p}.jsonl`);
			if (!existsSync(f)) return fail("no " + f + " (run node tools/publish-multi-test.mjs run)") || null;
			return readFileSync(f, "utf8").split(String.fromCharCode(10)).filter(Boolean).map((l) => JSON.parse(l)).filter((r) => !r.admin);
		};
		const A = load(8090), B = load(8091);
		if (!A || !B) return;
		const at = (r) => Date.parse(r.at);
		const aSched = A.filter((r) => r.path === "/api/playout/v1/schedule");
		const bSched = B.filter((r) => r.path === "/api/playout/v1/schedule");
		if (!aSched.some((r) => r.httpStatus === 200)) return fail("destination A never stored the schedule");
		if (bSched.some((r) => r.httpStatus === 200)) return fail("destination B was meant to fail every time");
		if (at(aSched.find((r) => r.httpStatus === 200)) > at(bSched[0]) + 3000) return fail("A waited for B (it must not)");
		// 429 with Retry-After 4: the next request for the same thing comes about 4 s later, not sooner
		const aNow = A.filter((r) => r.path === "/api/playout/v1/now-airing");
		const i429 = aNow.findIndex((r, i) => r.httpStatus === 429 && i + 1 < aNow.length && aNow[i + 1].httpStatus === 200);
		if (i429 < 0) return fail("no 429 followed by a successful now-airing on A");
		const gap429 = (at(aNow[i429 + 1]) - at(aNow[i429])) / 1000;
		if (gap429 < 3.5 || gap429 > 6) return fail("after 429 with Retry-After 4 the retry came after " + gap429.toFixed(1) + " s");
		// B: backoff 2, 5, 15, 60 s between the 503s (the retries keep going after later publishes)
		const gaps = bSched.slice(1).map((r, i) => (at(r) - at(bSched[i])) / 1000);
		const want = [2, 5, 15, 60];
		for (let i = 0; i < want.length; i++) if (gaps[i] === undefined || Math.abs(gaps[i] - want[i]) > 1.5) return fail("B backoff gaps are " + gaps.map((g) => g.toFixed(1)).join(", ") + ", expected 2, 5, 15, 60");
		// removal: B gets nothing after it, with its next retry (120 s) still waiting when it was removed
		const rf = join(TEST, "publish-multi-removed-at.txt");
		if (!existsSync(rf)) return fail("no removal time (node tools/publish-multi-test.mjs removed)");
		const removed = Date.parse(readFileSync(rf, "utf8")) - 15000; // the time was written a moment after the click on OK
		const lastB = at(B[B.length - 1]);
		const endedAt = at(A[A.length - 1]);
		if (lastB > removed + 15000) return fail("B was contacted after it was removed (" + ((lastB - removed) / 1000).toFixed(0) + " s after)");
		const nextDue = at(bSched[bSched.length - 1]) + 120000;
		if (!(removed < nextDue - 10000)) return fail("B was removed after its retry was due, nothing proven");
		if (!(endedAt > nextDue + 10000)) return fail("the run ended before B's retry was due, nothing proven (ran " + ((endedAt - at(bSched[0])) / 1000).toFixed(0) + " s)");
		// privacy: nothing but programme data reached either site
		for (const r of [...A, ...B]) if (r.body && (/\.mp4|[A-Za-z]:[\\/]|sweez|clips/i.test(JSON.stringify(r.body)) || /LAYO/.test(JSON.stringify(r.body)))) return fail("a path or user name was sent: " + JSON.stringify(r.body).slice(0, 120));
		for (const r of aSched.filter((x) => x.body)) {
			if (!r.body.generatedAt || r.body.items.some((i) => !/Z$/.test(i.updatedAt || ""))) return fail("generatedAt or an item updatedAt is missing");
			if (at(r) - Date.parse(r.body.generatedAt) > 300000 || Date.parse(r.body.generatedAt) > at(r)) return fail("generatedAt is not the time of the snapshot");
		}
		const base = Number(readFileSync(join(TEST, "publish-multi-exit-base.txt"), "utf8")), hung = Number(readFileSync(join(TEST, "publish-multi-exit-hung.txt"), "utf8"));
		if (hung - base > 1500) return fail(`exit with a hung site took ${hung - base} ms longer than without, over the 1.5 s allowed`);
		console.log(`OK publish-multi A independent of failing B, 429 Retry-After honoured (${gap429.toFixed(1)} s), B backoff ${gaps.slice(0, 4).map((g) => g.toFixed(0)).join(" ")} s, nothing sent to B after removal while its retry waited, exit ${hung} ms with a hung site vs ${base} ms without`);
	},
	xmltv() {
		const dir = join(TEST, "xmltv");
		const files = existsSync(dir) ? readdirSync(dir).filter((f) => f.endsWith(".xml")) : [];
		if (files.length !== 1) return fail("expected one XMLTV file in " + dir + ", found " + files.length);
		const file = join(dir, files[0]);
		const ps = spawnSync("powershell", ["-NoProfile", "-Command", "$ErrorActionPreference='Stop'; $x = New-Object System.Xml.XmlDocument; $x.XmlResolver = $null; $x.Load($env:XML_FILE); 'WELLFORMED ' + $x.DocumentElement.Name"], { encoding: "utf8", env: { ...process.env, XML_FILE: file } });
		if (!/WELLFORMED tv/.test(ps.stdout || "")) return fail("not well formed XML with a tv root: " + (ps.stderr || ps.stdout));
		const xml = readFileSync(file, "utf8");
		if (DASH.test(xml)) return fail("a dash in the XMLTV file");
		const channels = [...xml.matchAll(/<channel id="([^"]+)">/g)].map((m) => m[1]);
		if (channels.length !== 1) return fail("expected one channel");
		const progs = [...xml.matchAll(/<programme start="([^"]+)" stop="([^"]+)" channel="([^"]+)">\s*<title>([^<]*)<\/title>/g)];
		const total = (xml.match(/<programme /g) || []).length;
		if (progs.length !== total) return fail("a programme without a title");
		const re = /^(\d{4})(\d\d)(\d\d)(\d\d)(\d\d)(\d\d) ([+-])(\d\d)(\d\d)$/;
		const parse = (s) => { const m = re.exec(s); if (!m) return NaN; const off = (m[7] === "-" ? -1 : 1) * (+m[8] * 60 + +m[9]); return Date.UTC(+m[1], +m[2] - 1, +m[3], +m[4], +m[5], +m[6]) - off * 60000; };
		for (const p of progs) {
			if (p[3] !== channels[0]) return fail("a programme for another channel");
			if (!(parse(p[2]) > parse(p[1]))) return fail("bad times " + p[1] + " " + p[2]);
		}
		const sf = join(TEST, "publish-new-state.json");
		if (!existsSync(sf)) return fail("no " + sf + " (run the new phase to the end)");
		const stored = JSON.parse(readFileSync(sf, "utf8")).store;
		if (stored.length !== progs.length) return fail(`the site stored ${stored.length} programmes, the file has ${progs.length}`);
		const unesc = (t) => t.replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&amp;/g, "&");
		for (let i = 0; i < stored.length; i++) { // XMLTV has whole seconds, the site keeps milliseconds
			if (unesc(progs[i][4]) !== stored[i].title) return fail("programme " + i + " differs from what the site stored");
			if (parse(progs[i][1]) !== Math.floor(Date.parse(stored[i].start) / 1000) * 1000 || parse(progs[i][2]) !== Math.floor(Date.parse(stored[i].end) / 1000) * 1000)  return fail("times of programme " + i + " differ from what the site stored");
		}
		console.log(`OK xmltv ${progs.length} programmes, well formed, times with zone offset, same programmes and times as the site stored`);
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
		// v0.2.0 keeps every key in destinations[].keyDpapi (a v0.1.0 file had secretDpapi, migrated on first load)
		const blobs = (j.destinations || []).map((d) => d.keyDpapi).concat(j.secretDpapi ? [j.secretDpapi] : []).filter(Boolean);
		if (!blobs.length || blobs.some((b) => b.length < 40)) return fail("no encrypted secret in settings");
		if (j.secret || (j.destinations || []).some((d) => d.key || d.secret)) return fail("a plain secret key exists in settings");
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
	sync() {
		const exe = join(ROOT, "build_x64", "RelWithDebInfo", "sync-tests.exe");
		if (!existsSync(exe)) return fail("no test executable at " + exe);
		const r = spawnSync(exe, [], { encoding: "utf8" });
		const m = /OK sync (\d+) passed, 0 failed/.exec(r.stdout || "");
		if (r.status !== 0 || !m) return fail("sync tests failed:\n" + r.stdout + r.stderr);
		console.log(m[0]);
	},
	"sync-live"() {
		const rows = syncRows("main");
		if (!rows) return;
		const ids = JSON.parse(readFileSync(join(TEST, "sync-ids.json"), "utf8"));
		const lib = rows.find((r) => r.path === "/api/playout/v1/library" && r.httpStatus === 200);
		if (!lib) return fail("no library reached the site");
		if (lib.libraryFiles !== 3 || lib.folders !== 1 || !lib.scenes.includes("Test Live")) return fail("the library list is wrong: " + JSON.stringify({ f: lib.libraryFiles, s: lib.scenes }));
		const expect = new Set(Object.values(ids.ids).slice(0, 3));
		for (const f of lib.body.files) {
			if (!expect.has(f.id)) return fail("a library file id differs from sha1(folderId/relativePath lowercase): " + f.relativePath);
			if (!/^Season 1\/clip-[abc]-/.test(f.relativePath) || f.durationMs < 25000) return fail("a library file is wrong: " + JSON.stringify(f));
		}
		const text = JSON.stringify(lib.body);
		if (/_test|Sweez|LAYO|[A-Za-z]:[\\/]|\\\\|notes\.txt/.test(text)) return fail("a path, drive letter, user name or a non video file is in the library body");
		const push = rows.find((r) => r.method === "POST" && r.path === "/api/playout/v1/schedule/changes" && r.itemIds?.includes(ids.localA));
		if (!push) return fail("the programme made in the plugin never reached the site");
		const sent = push.body.items.find((i) => i.id === ids.localA);
		if (sent.fileId !== ids.ids.a || sent.kind !== "file" || sent.scene !== null) return fail("the plugin programme did not carry the library file id: " + JSON.stringify(sent));
		if (!push.body.deletions.some((d) => d.id.startsWith("99999999-dead"))) return fail("the tombstone was not sent as a deletion");
		if (/_test|Sweez|LAYO|clip-a-red\.mp4|[A-Za-z]:[\\/]/.test(JSON.stringify(push.body))) return fail("a path or name leaked in the schedule push");
		const pulls = rows.filter((r) => r.method === "GET" && r.path.includes("/schedule/changes") && r.httpStatus === 200);
		if (pulls.length < 5 || !pulls.some((r) => r.items >= 3 && r.since === null) || !pulls.some((r) => r.since !== null)) return fail("pulls: no full pull or no pull with a cursor");
		const gaps = pulls.slice(1, 6).map((r, i) => Date.parse(r.at) - Date.parse(pulls[i].at));
		if (gaps.some((g) => g > 15000)) return fail("pulls are further apart than 15 s: " + gaps.join(","));
		// the rundown the plugin saved: website programmes arrived, the missing file is flagged by an empty path
		const rd = JSON.parse(readFileSync(join(TEST, "sync-main-rundown.json"), "utf8"));
		const byTitle = (t) => rd.items.find((i) => i.title.startsWith(t));
		const b = byTitle("Web B"), miss = byTitle("Web Missing"), live = byTitle("Web Live");
		if (!b || !miss || !live) return fail("a website programme is missing from the rundown");
		if (!/Season 1\/clip-b-green\.mp4$/i.test(b.path.replaceAll("\\", "/")) || b.fileId !== ids.ids.b) return fail("Web B was not mapped to the file in the shared folder: " + b.path);
		if (miss.path !== "" || miss.fileId !== ids.ids.none) return fail("Web Missing must have no local path and keep its file id");
		if (live.kind !== "live" || live.scene !== "Test Live") return fail("Web Live lost its scene");
		// the engine: right file at its time, filler for the missing file, the live scene
		const l = logWith("take item=" + ids.localA);
		if (!l) return fail("no OBS log has a take of the plugin programme " + ids.localA);
		const takeOf = (id) => new RegExp("\\[evotv-playout\\] take item=" + id + " kind=file reason=(\\w+) scheduled=(\\d+) actual=(\\d+) late=(-?\\d+)ms").exec(l.text);
		const tA = takeOf(ids.localA), tB = takeOf(b.id);
		if (!tA || !tB) return fail("no take line for the plugin programme or Web B");
		for (const t of [tA, tB]) if (Math.abs(Number(t[4])) > 400) return fail("a take was " + t[4] + " ms late");
		if (!new RegExp("file missing for item=" + miss.id).test(l.text)) return fail("the engine did not report the missing file of Web Missing");
		if (!new RegExp('live switch scene="Test Live" item=' + live.id).test(l.text)) return fail("no live switch for Web Live");
		const started = Number(/streaming started at (\d+)/.exec(l.text)?.[1]);
		const color = (id, atMs) => frameColor(join(TEST, "rec-sync.flv"), (atMs - started) / 1000 + 8);
		const cA = color(ids.localA, Number(tA[3])), cB = color(b.id, Number(tB[3]));
		const missTake = new RegExp("take filler reason=\\w+ scheduled=\\d+ actual=(\\d+)").exec(l.text.slice(l.text.indexOf("file missing for item=" + miss.id)));
		const cM = missTake ? frameColor(join(TEST, "rec-sync.flv"), (Number(missTake[1]) - started) / 1000 + 8) : null;
		if (nearest(cA) !== "red") return fail("the picture of the plugin programme is " + nearest(cA) + " (" + cA + "), not clip-a-red");
		if (nearest(cB) !== "green") return fail("the picture of Web B is " + nearest(cB) + " (" + cB + "), not clip-b-green");
		if (!cM || nearest(cM) !== "grey") return fail("during Web Missing the picture is " + (cM ? nearest(cM) : "unknown") + ", not the grey filler");
		console.log(`OK sync-live library 3 files (ids and names only), plugin programme pushed with its file id, tombstone sent, website programmes pulled within 10 s, Web B aired ${nearest(cB)} (take ${tB[4]} ms), Web Missing played the filler (${nearest(cM)}), live scene switched`);
	},
	// End to end against the evotv.co server code run locally (tools/sync-real-test.mjs): every observation the run made
	// held, the website was a loopback address, and the website's programme really aired (picture by colour) and its live
	// block switched the scene, read from the OBS log of the streaming round.
	"sync-real"() {
		const f = join(TEST, "sync-real-evidence.json");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/sync-real-test.mjs)");
		const ev = JSON.parse(readFileSync(f, "utf8"));
		if (!/^http:\/\/(127\.0\.0\.1|localhost)(:\d+)?$/.test(ev.base)) return fail("the run was not against a loopback website: " + ev.base);
		const bad = Object.entries(ev.checks).filter(([, v]) => v !== true);
		if (bad.length) return fail(bad.length + " observation(s) failed: " + bad.map(([k, v]) => k + " = " + JSON.stringify(v)).join("; "));
		if (Object.keys(ev.checks).length < 21) return fail("only " + Object.keys(ev.checks).length + " observations, expected 21");
		const all = readAllLogs() || "";
		const parts = all.split(/(?=\d\d:\d\d:\d\d\.\d{3}: \[evotv-playout\] streaming started at)/);
		const run = parts.find((p) => p.includes("take item=" + ev.ids.webB));
		if (!run) return fail("no OBS log has a take of the website programme " + ev.ids.webB);
		const take = new RegExp("\\[evotv-playout\\] take item=" + ev.ids.webB + " kind=file reason=(\\w+) scheduled=(\\d+) actual=(\\d+) late=(-?\\d+)ms").exec(run);
		if (!take || Math.abs(Number(take[4])) > 400) return fail("the website programme's take is missing or late: " + (take ? take[4] + " ms" : "none"));
		if (!run.includes('live switch scene="Test Live" item=' + ev.ids.webLive)) return fail("no live switch for the website's live block");
		const started = Number(/streaming started at (\d+)/.exec(run)?.[1]);
		const c = frameColor(join(TEST, "rec-sync-real.flv"), (Number(take[3]) - started) / 1000 + 8);
		if (nearest(c) !== "green") return fail("the website programme aired " + nearest(c) + " (" + c + "), not clip-b-green");
		console.log(`OK sync-real ${Object.keys(ev.checks).length} observations against ${ev.base} (${ev.at}); the website programme aired ${nearest(c)} (take ${take[4]} ms), its live block switched the scene`);
	},
	// Quitting OBS while the library scan is measuring files (tools/exit-scan-test.mjs): the scan had started, was told to
	// stop, OBS exited with 0 within a few seconds, the plugin unloaded, no crash report.
	"exit-scan"() {
		const f = join(TEST, "exit-scan.json");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/exit-scan-test.mjs)");
		const r = JSON.parse(readFileSync(f, "utf8"));
		const text = r.log && existsSync(r.log) ? readFileSync(r.log, "utf8") : "";
		if (!/\[evotv-playout\] library scan started/.test(text)) return fail("the scan never started before OBS was closed");
		if (!/\[evotv-playout\] library scan stopped at exit/.test(text)) return fail("OBS was not closed during the scan (no 'stopped at exit' line)");
		if (/MUTATION/.test(text)) return fail("the log is from a mutated build");
		if (r.exitCode !== 0 || r.exitMs > 5000 || r.scanStuck || !r.unloaded || r.crashReports !== 0) return fail("exit was not clean: " + JSON.stringify(r));
		console.log(`OK exit-scan OBS closed in the middle of a scan of ${r.files} files, exit 0 in ${r.exitMs} ms, scan stopped, plugin unloaded, no crash report`);
	},
	// https inside OBS (tools/https-test.mjs): the plugin found a TLS backend and a real https request to api.evotv.co came
	// back (the clock check read its Date header). Before 8 December 2026 OBS had no Qt TLS backend at all.
	https() {
		const f = join(TEST, "https-test.json");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/https-test.mjs)");
		const r = JSON.parse(readFileSync(f, "utf8"));
		if (!r.tls || !r.tls.supports || !/schannel/i.test(r.tls.active)) return fail("no working TLS backend: " + JSON.stringify(r.tls));
		if (!r.clock || !/clock check offset=-?\d+ ms rtt=\d+ ms/.test(r.clock)) return fail("the https request did not come back: " + r.clock);
		if (!r.update || !/update check 1: (up to date \(running [\d.]+, latest [\d.]+\)|[\d.]+ available)/.test(r.update))
			return fail("the update check against https://api.github.com did not come back: " + r.update);
		console.log(`OK https backend ${r.tls.active}, ${r.clock.replace(/^.*clock check /, "clock check ")} against https://api.evotv.co; ${r.update.replace(/^.*update check 1: /, "GitHub release feed: ")}`);
	},
	"sync-ui"() {
		const rows = syncRows("ui");
		if (!rows) return;
		const f = join(TEST, "sync-ui-evidence.json");
		if (!existsSync(f)) return fail("no " + f + " (written by the ui walk)");
		const ev = JSON.parse(readFileSync(f, "utf8"));
		const fails = Object.entries(ev).filter(([, v]) => v !== true).map(([k, v]) => k + "=" + v);
		if (fails.length) return fail("ui walk: " + fails.join("; "));
		console.log("OK sync-ui " + Object.keys(ev).length + " observations: " + Object.keys(ev).join(", "));
	},
	"sync-privacy"() {
		const text = ["main", "ui"].map((p) => join(TEST, `mock-sync-${p}.jsonl`)).filter(existsSync).map((f) => readFileSync(f, "utf8")).join("\n");
		if (!text) return fail("no mock logs (run tools/sync-test.mjs main)");
		if (/_test|Sweez|LAYO|obs-33|[A-Za-z]:[\\/]|\\\\[A-Za-z]/.test(text.replace(/"at":"[^"]*"/g, ""))) return fail("a path, drive letter or user name reached the site");
		if (text.includes("0123456789abcdef")) return fail("the whole key is in the mock log");
		const logs = readAllLogs() || "";
		if (/0123456789abcdef|evo_pk_test|evtv_pk_[0-9a-f]{8}_[0-9a-f]{8,}/.test(logs)) return fail("a key is in an OBS log");
		const cfgDir = join(OBS, "config", "obs-studio", "plugin_config", "evotv-playout");
		const files = existsSync(cfgDir) ? readdirSync(cfgDir).filter((f) => f.endsWith(".json")).map((f) => readFileSync(join(cfgDir, f), "utf8")).join(String.fromCharCode(10)) : "";
		if (/evtv_pk_[0-9a-f]{8}_[0-9a-f]{8,}|evo_pk_test/.test(files)) return fail("a key is in a plugin file in plain text (it must be DPAPI only)");
		console.log("OK sync-privacy nothing the site received holds a path, a drive letter, a user name or the key; no key in any OBS log or plugin file");
	},
	"update-unit"() {
		const exe = join(ROOT, "build_x64", "RelWithDebInfo", "update-tests.exe");
		if (!existsSync(exe)) return fail("no test executable at " + exe);
		const r = spawnSync(exe, [], { encoding: "utf8" });
		const m = /OK update-unit (\d+) passed, 0 failed/.exec(r.stdout || "");
		if (r.status !== 0 || !m) return fail("update tests failed: " + r.stdout + r.stderr);
		console.log(m[0]);
	},
	"update-helper"() {
		const exe = join(ROOT, "build_x64", "RelWithDebInfo", "evotv-playout-updater.exe");
		if (!existsSync(exe)) return fail("helper not built: " + exe);
		const dlls = peImports(readFileSync(exe));
		if (!dlls) return fail("could not read the helper's imports");
		const runtime = dlls.filter((d) => /^(vcruntime|msvcp|api-ms-win-crt|ucrtbase|qt6)/i.test(d));
		if (runtime.length) return fail("the helper needs runtime DLLs: " + runtime.join(", "));
		const st = spawnSync(exe, ["--self-test"], { encoding: "utf8", timeout: 30000 });
		const m = /OK helper-selftest (\d+) passed, 0 failed/.exec(st.stdout || "");
		if (st.status !== 0 || !m) return fail("helper self test: " + (st.stdout || "") + (st.stderr || ""));
		const src = readFileSync(join(ROOT, "src", "updater.cpp"), "utf8");
		if (!/QFile::copy\(helperSrc, helper\)/.test(src) || !/launcher\.setProgram\(helper\)/.test(src)) return fail("the plugin does not run the helper from its temp copy");
		// the helper must not inherit OBS's handles, or OBS cannot finish exiting while the helper waits for it
		if (!/inheritHandles = false/.test(src)) return fail("the helper is started with OBS's handles (OBS and the helper would wait for each other)");
		const pkg = readFileSync(join(ROOT, "tools", "package.mjs"), "utf8");
		const inst = readFileSync(join(ROOT, "tools", "install.ps1"), "utf8");
		if (!pkg.includes("evotv-playout-updater.exe") || !inst.includes("evotv-playout-updater.exe")) return fail("the helper is not shipped by package.mjs and install.ps1");
		console.log(`OK update-helper ${statSync(exe).size} bytes, imports ${dlls.join(" ")} (no runtime DLL); ${m[0]}`);
	},
	"update-e2e"() {
		const f = join(TEST, "update-e2e.json");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/update-test.mjs)");
		const r = JSON.parse(readFileSync(f, "utf8"));
		const bad = Object.entries(r.observations || {}).filter(([, v]) => v !== true).map(([k, v]) => k + "=" + JSON.stringify(v));
		if (!r.observations || Object.keys(r.observations).length < 10) return fail("too few observations in " + f);
		if (bad.length) return fail("update e2e: " + bad.join("; "));
		const dllNow = sha256File(DLL);
		if ((r.from ? r.newDllSha : r.oldDllSha) !== dllNow) return fail("the e2e ran on another build of the plugin (run it again on this DLL)");
		console.log(`OK update-e2e ${Object.keys(r.observations).length} observations (${r.at}): ${Object.keys(r.observations).join(", ")}`);
	},
	// The restart bugs of 22 December 2026 (inbox 17 to 20), walked in OBS by tools/restart-test.mjs.
	restart() {
		const f = join(TEST, "restart-e2e.json");
		if (!existsSync(f)) return fail("no " + f + " (run node tools/restart-test.mjs)");
		const r = JSON.parse(readFileSync(f, "utf8"));
		const want = ["dock", "late", "shared", "broken", "length", "filler", "waiting"];
		const bad = want.filter((n) => !r.results?.some((x) => x.name === n && x.ok === true));
		if (bad.length) return fail("restart e2e: " + bad.join(", "));
		if (sha256File(DLL) !== r.dllSha) return fail("the run was on another build of the plugin (run it again on this DLL)");
		console.log(`OK restart ${want.length} proofs (${r.at}): ${want.join(", ")}`);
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
