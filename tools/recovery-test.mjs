// Recovery proofs on the PORTABLE OBS 33.0.3 (never the installed OBS). Streams to a local ffmpeg RTMP
// listener, so what the program showed is in the recordings. The burnt-in clock of the test clip is the
// file position, which must equal (wall clock minus the item start).
//   node tools/recovery-test.mjs stop    stop streaming, wait 2 minutes, start again: the program kept following the clock
//   node tools/recovery-test.mjs crash   kill OBS mid item, relaunch 2 minutes later: it resumes at the clock and streams by itself
// Needs: make-test-clips.mjs (clip-h-timecode-long) and prepare-live-test.mjs first. Uses obs-websocket on
// port 4455 of the portable OBS only (enabled in its own config) to press Stop and Start streaming.
import { spawn, spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, readdirSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const out = join(test, "recovery");
const phase = process.argv[2];
const WAIT_S = Number(process.env.WAIT_S || 120); // the length of the outage
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
if (!["stop", "crash"].includes(phase)) {
	console.log("usage: node tools/recovery-test.mjs stop|crash");
	process.exit(2);
}
mkdirSync(out, { recursive: true });
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const logDir = join(obs, "config", "obs-studio", "logs");
const clip = join(test, "clips", "clip-h-timecode-long.mp4").replaceAll("\\", "/");
const startup = join(test, "startup-temp");
mkdirSync(startup, { recursive: true });

function newestLog() {
	const f = readdirSync(logDir).filter((x) => x.endsWith(".txt")).map((x) => ({ x, t: statSync(join(logDir, x)).mtimeMs })).sort((a, b) => b.t - a.t)[0];
	return readFileSync(join(logDir, f.x), "utf8");
}
const settingsPath = join(cfg, "settings.json");
const readSettings = () => JSON.parse(readFileSync(settingsPath, "utf8"));
const writeSettings = (s) => writeFileSync(settingsPath, JSON.stringify(s, null, 2));

function listener(name) {
	const f = join(out, `${phase}-${name}.flv`);
	const p = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", f], { stdio: "inherit" });
	return { p, f };
}
function launch(extra) {
	const c = spawn(exe, ["--portable", "--multi", "--disable-shutdown-check", ...extra], {
		cwd: join(obs, "bin", "64bit"), stdio: "ignore", env: { ...process.env, EVOTV_STARTUP_DIR: startup },
	});
	c.on("exit", (code) => console.log("OBS pid " + c.pid + " exited with " + code));
	return c;
}

// Minimal obs-websocket 5 client (no authentication, portable OBS only).
async function ws() {
	const sock = new WebSocket("ws://127.0.0.1:4455");
	const pending = new Map();
	let identified;
	const ready = new Promise((r) => (identified = r));
	sock.onmessage = (ev) => {
		const m = JSON.parse(ev.data);
		if (m.op === 0) sock.send(JSON.stringify({ op: 1, d: { rpcVersion: 1 } }));
		else if (m.op === 2) identified();
		else if (m.op === 7 && pending.has(m.d.requestId)) pending.get(m.d.requestId)(m.d);
	};
	await new Promise((res, rej) => { sock.onopen = res; sock.onerror = rej; });
	await ready;
	return (requestType, requestData) => new Promise((res) => {
		const id = Math.random().toString(36).slice(2);
		pending.set(id, res);
		sock.send(JSON.stringify({ op: 6, d: { requestType, requestId: id, requestData } }));
	});
}
async function connectWs() {
	for (let i = 0; i < 40; i++) {
		try { return await ws(); } catch { await sleep(1000); }
	}
	throw new Error("obs-websocket did not answer");
}
function frame(rec, which, png) {
	const args = which === "first" ? ["-y", "-hide_banner", "-loglevel", "error", "-i", rec, "-frames:v", "1", png]
		: ["-y", "-hide_banner", "-loglevel", "error", "-sseof", "-0.6", "-i", rec, "-update", "1", "-frames:v", "1", png];
	spawnSync("ffmpeg", args);
}
const streamTimes = (text, tag) => [...text.matchAll(new RegExp(`\\[evotv-playout\\] streaming ${tag} at (\\d+)`, "g"))].map((m) => Number(m[1]));
const fmt = (ms) => new Date(ms).toISOString().slice(11, 23);

const capture = spawn("node", [join(root, "tools", "capture-server.mjs"), "8089"], { stdio: "ignore" });
await sleep(500);

// The item started 20 s ago and lasts 25 minutes, with its file position equal to the clock.
const T0 = Date.now() - 20000;
writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items: [{
	id: crypto.randomUUID(), start: new Date(T0).toISOString(), durationMs: 1500000, kind: "file", path: clip, scene: "",
	inPointMs: 0, outPointMs: 0, fileLengthMs: 1500000, title: "Recovery test, file clock", subtitle: "",
}] }, null, 2));
let s = readSettings();
Object.assign(s, { automation: true, wasStreaming: false, restartAfterCrash: true, startWithWindows: false, apiBase: "http://127.0.0.1:8089" });
writeSettings(s);
console.log(`phase ${phase}: item start T0 ${fmt(T0)} UTC, outage ${WAIT_S} s`);

const rec1 = listener("1");
await sleep(1500);
let o = launch(["--startstreaming"]);
await sleep(40000); // streaming, file playing, about 60 s into the file
const a = rec1;
let rec2, tDown, tUp;
if (phase === "stop") {
	const req = await connectWs();
	tDown = Date.now();
	console.log("StopStream:", JSON.stringify((await req("StopStream")).requestStatus));
	await sleep(3000);
	rec2 = listener("2");
	console.log(`streaming off for ${WAIT_S} s, program keeps running...`);
	await sleep(WAIT_S * 1000);
	tUp = Date.now();
	console.log("StartStream:", JSON.stringify((await req("StartStream")).requestStatus));
	await sleep(30000);
	await req("StopStream");
	await sleep(3000);
} else {
	tDown = Date.now();
	spawnSync("taskkill", ["/PID", String(o.pid), "/T", "/F"]); // a hard kill: no clean stop, no EXIT event
	console.log(`OBS killed at ${fmt(tDown)}; settings wasStreaming = ${readSettings().wasStreaming}`);
	rec2 = listener("2");
	await sleep(WAIT_S * 1000);
	tUp = Date.now();
	console.log(`relaunching OBS at ${fmt(tUp)} WITHOUT --startstreaming`);
	o = launch([]);
	await sleep(45000);
	const req = await connectWs();
	await req("StopStream");
	await sleep(3000);
}
spawnSync("taskkill", ["/PID", String(o.pid)]);
for (let i = 0; i < 20 && o.exitCode === null; i++) await sleep(1000);
if (o.exitCode === null) spawnSync("taskkill", ["/PID", String(o.pid), "/T", "/F"]);
await sleep(2000);
for (const l of [rec1, rec2]) try { l.p.kill(); } catch {}
capture.kill();

// The log of the last OBS run holds the stream start (and, after a crash, the recovery lines).
const log = newestLog();
const ups = streamTimes(log, "started");
const up = ups[ups.length - 1];
console.log("\n--- evidence ---");
for (const l of log.split("\n").filter((x) => /\[evotv-playout\] (take |resume item|automation on|the last session|restarting the stream|streaming started|streaming stopped|stream already)/.test(x))) console.log(l);
frame(rec1.f, "last", join(out, `${phase}-1-last.png`));
frame(rec2.f, "first", join(out, `${phase}-2-first.png`));
frame(rec2.f, "last", join(out, `${phase}-2-last.png`));
const expectedFirst = ((up ?? tUp) - T0) / 1000;
console.log(`\nStream 1 ended around ${fmt(tDown)}: file position then = ${((tDown - T0) / 1000).toFixed(1)} s`);
console.log(`Stream 2 started at ${up ? fmt(up) : "?"}: the file position should be about ${expectedFirst.toFixed(1)} s (plus the encoder start, under 2 s)`);
console.log(`Frames: ${join(out, phase + "-1-last.png")} and ${join(out, phase + "-2-first.png")}`);
console.log(JSON.stringify({ phase, T0, tDown, tUp, up, expectedFirstSeconds: expectedFirst }));
