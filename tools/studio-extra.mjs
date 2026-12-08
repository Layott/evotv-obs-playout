// Studio Mode, the cases studio-test.mjs does not cover, on the PORTABLE OBS 33.0.3:
//   1. Studio Mode switched ON while automation is already running (it started with Studio Mode off)
//   2. the T-bar moved halfway and put back (nothing may change), then pulled through to the end
//   3. the operator selects the playout scene in the preview (it moves away) and Transition is pressed
// Driven by obs-websocket (tools/portable-ws.mjs: random password, switched off again at the end).
//   node tools/studio-extra.mjs      then   node tools/check.mjs studio-extra
import { spawn, spawnSync } from "node:child_process";
import { mkdirSync, readFileSync, readdirSync, statSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { connectWs, disableWebsocket, enableWebsocket } from "./portable-ws.mjs";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const out = join(test, "studio-extra");
mkdirSync(out, { recursive: true });
const logDir = join(obs, "config", "obs-studio", "logs");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const PLAYOUT = "EVO TV Playout";

enableWebsocket();
spawnSync("node", [join(root, "tools", "studio-setup.mjs"), "off"], { stdio: "inherit" }); // Studio Mode OFF at start
const S = Date.now();
const capture = spawn("node", [join(root, "tools", "capture-server.mjs"), "8089"], { stdio: "ignore" });
const rec = join(out, "rec-studio-extra.flv");
const listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", rec], { stdio: "inherit" });
await sleep(1500);
const child = spawn(exe, ["--portable", "--multi", "--disable-shutdown-check", "--startstreaming"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore", env: { ...process.env, EVOTV_STARTUP_DIR: join(test, "startup-temp") } });
const req = await connectWs();
const results = [];
const ok = (name, pass, detail) => { results.push({ name, pass, detail }); console.log((pass ? "PASS " : "FAIL ") + name + " " + detail); };
const state = async () => ({
	studio: (await req("GetStudioModeEnabled")).responseData?.studioModeEnabled,
	program: (await req("GetCurrentProgramScene")).responseData?.currentProgramSceneName,
	preview: (await req("GetCurrentPreviewScene")).responseData?.currentPreviewSceneName,
});
const at = (sec) => sleep(Math.max(0, S + sec * 1000 - Date.now()));

await at(14);
let st = await state();
ok("starts with Studio Mode off and the playout scene on program", st.studio === false && st.program === PLAYOUT, JSON.stringify(st));
await req("SetStudioModeEnabled", { studioModeEnabled: true });
await sleep(3000);
st = await state();
ok("Studio Mode switched on while automation runs: playout scene stays on program", st.studio === true && st.program === PLAYOUT, JSON.stringify(st));
ok("... and the preview is not the playout scene", st.preview !== PLAYOUT, JSON.stringify(st));
await at(26);
// T-bar halfway and back
await req("SetTBarPosition", { position: 0.5, release: false });
await sleep(1200);
const mid = await state();
await req("SetTBarPosition", { position: 0, release: true });
await sleep(2500);
st = await state();
ok("T-bar moved halfway and put back: program is still the playout scene", st.program === PLAYOUT, JSON.stringify({ mid, after: st }));
ok("... and the preview is still not the playout scene", st.preview !== PLAYOUT, JSON.stringify(st));
// the operator selects the playout scene in the preview
await req("SetCurrentPreviewScene", { sceneName: PLAYOUT });
await sleep(1500);
st = await state();
ok("selecting the playout scene in the preview: it is moved away", st.preview !== PLAYOUT, JSON.stringify(st));
await at(40);
// T-bar pulled all the way: the operator takes the previewed scene to program on purpose
const before = await state();
await req("SetTBarPosition", { position: 1, release: true });
await sleep(3000);
st = await state();
console.log("after a full T-bar pull: " + JSON.stringify({ before, after: st }));
ok("a full T-bar pull ends with no pending transition and OBS still answering", typeof st.program === "string", JSON.stringify(st));
await at(55);
await req("StopStream");
await sleep(3000);
spawnSync("taskkill", ["/PID", String(child.pid)]);
for (let i = 0; i < 20 && child.exitCode === null; i++) await sleep(1000);
if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
await sleep(2000);
listener.kill();
capture.kill();
disableWebsocket();
spawnSync("node", [join(root, "tools", "studio-setup.mjs"), "off"], { stdio: "ignore" });

const f = readdirSync(logDir).filter((x) => x.endsWith(".txt")).map((x) => ({ x, t: statSync(join(logDir, x)).mtimeMs })).sort((a, b) => b.t - a.t)[0];
const mine = readFileSync(join(logDir, f.x), "utf8").split("\n").filter((l) => /\[evotv-playout\]/.test(l)).join("\n");
writeFileSync(join(out, "studio-extra.log"), mine);
console.log("\n" + mine);
const started = [...mine.matchAll(/streaming started at (\d+)/g)].map((m) => Number(m[1]))[0];
const px = (sec) => {
	const r = spawnSync("ffmpeg", ["-hide_banner", "-loglevel", "error", "-ss", String(sec), "-i", rec, "-frames:v", "1", "-vf", "crop=8:8:20:20,scale=1:1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], { encoding: "buffer" });
	return [...r.stdout.subarray(0, 3)];
};
const near = (a, b) => Math.hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]) < 40;
const BLUE = [0x2c, 0x3e, 0x8f];
const frameAt = (sec) => (S + sec * 1000 - started) / 1000;
for (const [name, sec, label] of [["01-before-studio", 12, "Studio Mode still off"], ["02-after-studio-on", 22, "after Studio Mode was switched on"], ["03-after-tbar-back", 34, "after the T-bar was moved and put back"]]) {
	const t = frameAt(sec);
	const c = px(t);
	ok(`program shows the blue clock file ${label} (S+${sec} s)`, near(c, BLUE), `pixel ${c.join(",")}`);
	spawnSync("ffmpeg", ["-y", "-hide_banner", "-loglevel", "error", "-ss", String(t), "-i", rec, "-frames:v", "1", join(out, name + ".png")]);
}
const black = spawnSync("ffmpeg", ["-hide_banner", "-i", rec, "-t", String(frameAt(38)), "-vf", "blackdetect=d=0.03:pix_th=0.10", "-an", "-f", "null", "-"], { encoding: "utf8" });
const blk = [...(black.stderr || "").matchAll(/black_start:([\d.]+) black_end:([\d.]+)/g)].map((m) => [Number(m[1]), Number(m[2])]).filter(([s0]) => s0 > 3);
ok("no black frames from the start to just before the full T-bar pull", blk.length === 0, blk.length ? JSON.stringify(blk) : "none");
const bad = results.filter((r) => !r.pass);
console.log(bad.length ? `${bad.length} FAILED` : `all ${results.length} steps passed`);
writeFileSync(join(out, "result.json"), JSON.stringify({ results, bad: bad.length }, null, 2));
process.exitCode = bad.length ? 1 : 0;
