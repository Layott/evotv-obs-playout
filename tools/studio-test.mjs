// Studio Mode proof on the PORTABLE OBS 33.0.3, driven by obs-websocket (no desktop clicks) and recorded
// through the local RTMP listener: the recording is the program output.
//   node tools/studio-test.mjs
// Timeline (S = when the rundown is written): file item until S+50 s, live block S+50 to S+90, file again.
// The "operator" selects the playout scene in the Studio Mode preview three times (while it is on program,
// during the live block, after the return). The plugin must move the preview away each time, the program
// must follow the schedule, and the recording must hold no black frames.
import { spawn, spawnSync } from "node:child_process";
import { mkdirSync, readFileSync, readdirSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const out = join(test, "studio");
mkdirSync(out, { recursive: true });
const logDir = join(obs, "config", "obs-studio", "logs");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const PLAYOUT = "EVO TV Playout";

spawnSync("node", [join(root, "tools", "studio-setup.mjs"), "on", "live"], { stdio: "inherit" });
const S = Date.now();
const capture = spawn("node", [join(root, "tools", "capture-server.mjs"), "8089"], { stdio: "ignore" });
const rec = join(out, "rec-studio.flv");
const listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", rec], { stdio: "inherit" });
await sleep(1500);
const child = spawn(exe, ["--portable", "--multi", "--disable-shutdown-check", "--startstreaming"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore", env: { ...process.env, EVOTV_STARTUP_DIR: join(test, "startup-temp") } });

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
let req;
for (let i = 0; i < 40 && !req; i++) { try { req = await ws(); } catch { await sleep(1000); } }
if (!req) throw new Error("obs-websocket did not answer");
const results = [];
const ok = (name, pass, detail) => { results.push({ name, pass, detail }); console.log((pass ? "PASS " : "FAIL ") + name + " " + detail); };
const state = async () => ({
	studio: (await req("GetStudioModeEnabled")).responseData?.studioModeEnabled,
	program: (await req("GetCurrentProgramScene")).responseData?.currentProgramSceneName,
	preview: (await req("GetCurrentPreviewScene")).responseData?.currentPreviewSceneName,
});
const at = (sec) => sleep(Math.max(0, S + sec * 1000 - Date.now()));
async function operatorSelectsPlayout(label) {
	await req("SetCurrentPreviewScene", { sceneName: PLAYOUT });
	await sleep(1500);
	const st = await state();
	ok(label, st.preview !== PLAYOUT, `preview is "${st.preview}", program is "${st.program}"`);
	return st;
}

await at(14);
let st = await state();
ok("studio mode is on", st.studio === true, JSON.stringify(st));
ok("program is the playout scene at the start", st.program === PLAYOUT, JSON.stringify(st));
await operatorSelectsPlayout("selecting the playout scene in the preview while it is on program: preview moves away");
await at(62);
st = await state();
ok("live block on program", st.program === "Test Live", JSON.stringify(st));
await operatorSelectsPlayout("selecting the playout scene in the preview during a live block: preview moves away");
await req("TriggerStudioModeTransition"); // the operator presses Transition: nothing stale may reach the program
await sleep(1500);
st = await state();
ok("Transition during the live block does not put a stale playout picture on program", st.program === "Test Live", JSON.stringify(st));
await at(100);
st = await state();
ok("program returned to the playout scene after the live block", st.program === PLAYOUT, JSON.stringify(st));
await operatorSelectsPlayout("selecting the playout scene in the preview after the return: preview moves away");
await at(108);
// Swapping the scene collection makes the plugin stop and start its engine again (like Automation off and on).
await req("SetCurrentSceneCollection", { sceneCollectionName: "Test2" });
await sleep(9000);
st = await state();
ok("after the collection swap the playout scene is on program again", st.program === PLAYOUT, JSON.stringify(st));
ok("after the collection swap the preview is not the playout scene", st.preview !== PLAYOUT, JSON.stringify(st));
await at(135);
await req("StopStream");
await sleep(3000);
spawnSync("taskkill", ["/PID", String(child.pid)]);
for (let i = 0; i < 20 && child.exitCode === null; i++) await sleep(1000);
if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
await sleep(2000);
listener.kill();
capture.kill();

const f = readdirSync(logDir).filter((x) => x.endsWith(".txt")).map((x) => ({ x, t: statSync(join(logDir, x)).mtimeMs })).sort((a, b) => b.t - a.t)[0];
const log = readFileSync(join(logDir, f.x), "utf8");
const mine = log.split("\n").filter((l) => /\[evotv-playout\]/.test(l)).join("\n");
writeFileSync(join(out, "studio.log"), mine);
console.log("\n" + mine);
// The recording is the program output. Colours at known moments: blue clock file, purple second file, yellow live scene.
const started = [...mine.matchAll(/streaming started at (\d+)/g)].map((m) => Number(m[1]))[0];
const px = (sec) => {
	const r = spawnSync("ffmpeg", ["-hide_banner", "-loglevel", "error", "-ss", String(sec), "-i", rec, "-frames:v", "1", "-vf", "crop=8:8:20:20,scale=1:1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], { encoding: "buffer" });
	return [...r.stdout.subarray(0, 3)];
};
const near = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) < 40;
const BLUE = [0x2c, 0x3e, 0x8f], PURPLE = [0x8e, 0x44, 0xad], YELLOW = [255, 255, 0];
const frameAt = (sec) => (S + sec * 1000 - started) / 1000; // seconds into the recording
for (const [name, sec, want, label] of [["39-studio-first-file", 20, BLUE, "blue clock file"], ["40-studio-second-file", 42, PURPLE, "purple second file (the other player)"], ["41-studio-live-block", 70, YELLOW, "yellow live scene"], ["42-studio-after-return", 105, BLUE, "blue clock file after the live block"], ["43-studio-after-collection-swap", 125, BLUE, "blue clock file after the engine restarted (collection swap)"]]) {
	const t = frameAt(sec);
	const c = px(t);
	ok(`program shows the ${label} at S+${sec} s`, near(c, want), `pixel ${c.join(",")} wanted about ${want.join(",")}`);
	spawnSync("ffmpeg", ["-y", "-hide_banner", "-loglevel", "error", "-ss", String(t), "-i", rec, "-frames:v", "1", join(out, name + ".png")]);
}
const black = spawnSync("ffmpeg", ["-hide_banner", "-i", rec, "-vf", "blackdetect=d=0.03:pix_th=0.10", "-an", "-f", "null", "-"], { encoding: "utf8" });
const blk = [...(black.stderr || "").matchAll(/black_start:([\d.]+) black_end:([\d.]+)/g)].map((m) => [Number(m[1]), Number(m[2])]).filter(([s0]) => s0 > 3)
	// OBS itself blanks the output for about half a second while it swaps a scene collection (S+108 s): not the plugin
	.filter(([s0]) => !(s0 >= frameAt(108) - 1 && s0 <= frameAt(108) + 4));
ok("no black frames in the recording", blk.length === 0, blk.length ? JSON.stringify(blk) : "none after the first 3 s, apart from OBS blanking the output while it swaps the scene collection");
console.log("recording " + rec);
const bad = results.filter((r) => !r.pass);
console.log(bad.length ? `${bad.length} FAILED` : `all ${results.length} steps passed`);
process.exitCode = bad.length ? 1 : 0;
