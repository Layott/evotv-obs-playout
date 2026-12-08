// Runs the real test on the PORTABLE OBS 33.0.3 only (never the installed OBS).
//   node tools/live-test.mjs resume   restart in the middle of a file: the resume line appears
//   node tools/live-test.mjs main     the full timeline: back to back files, gap, short file, live, cut, overlap
// Needs: node tools/make-test-clips.mjs and node tools/prepare-live-test.mjs first.
import { spawn, spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const test = join(root, "_test");
const phase = process.argv[2];
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
if (!["resume", "main"].includes(phase)) {
	console.log("usage: node tools/live-test.mjs resume|main");
	process.exit(2);
}
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);
mkdirSync(test, { recursive: true });

const clip = (n) => join(test, "clips", n + ".mp4").replaceAll("\\", "/");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const item = (startMs, durS, title, kind, src, inS = 0, outS = 0, fileS = 0) => ({
	id: crypto.randomUUID(),
	start: new Date(startMs).toISOString(),
	durationMs: durS * 1000,
	kind,
	path: kind === "file" ? src : "",
	scene: kind === "live" ? src : "",
	inPointMs: inS * 1000,
	outPointMs: outS * 1000,
	fileLengthMs: fileS * 1000,
	title,
	subtitle: "",
});

const capture = spawn("node", [join(root, "tools", "capture-server.mjs"), "8089"], { stdio: "inherit" });
await sleep(500);
const recName = phase === "main" ? "rec.flv" : "rec-resume.flv";
const rec = join(test, recName);
const listener = spawn("ffmpeg", ["-y", "-hide_banner", "-loglevel", "warning", "-listen", "1", "-i", "rtmp://127.0.0.1:1935/live/test", "-c", "copy", rec], { stdio: "inherit" });
await sleep(1500);

let t0, items, endMs;
const now = Date.now();
if (phase === "resume") {
	// The item started 3 s ago and lasts 40 s, so OBS boots into the middle of the file.
	t0 = now - 3000;
	// In point 60 s: a restart 3 s into the slot must land at 63 s in the file.
	items = [item(t0, 40, "Clip G timecode", "file", clip("clip-g-timecode"), 60, 100, 300)];
	endMs = now + 55000;
} else {
	t0 = now + 100000;
	const at = (s) => t0 + s * 1000;
	items = [
		item(at(0), 30, "Clip A red", "file", clip("clip-a-red")),
		item(at(30), 30, "Clip B green", "file", clip("clip-b-green")),
		item(at(70), 40, "Clip C blue", "file", clip("clip-c-blue")), // clip is 30 s: filler after it
		item(at(110), 15, "Live block", "live", "Test Live"),
		item(at(125), 20, "Clip E purple", "file", clip("clip-e-purple")), // clip is 40 s: cut at slot end
		item(at(135), 20, "Clip F orange", "file", clip("clip-f-orange")), // overlaps E, later start wins
		// In and out points: 20 s taken from 100 s to 120 s of a 300 s file (burnt-in timecode shows it).
		item(at(155), 20, "Clip G in 100 out 120", "file", clip("clip-g-timecode"), 100, 120, 300),
		// Out point earlier than the slot: 15 s slot, picture 200 s to 208 s, then filler for 7 s.
		item(at(175), 15, "Clip G in 200 out 208, slot 15", "file", clip("clip-g-timecode"), 200, 208, 300),
	];
	endMs = at(200);
}
mkdirSync(cfg, { recursive: true });
writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 1, items }, null, 2));
const settingsPath = join(cfg, "settings.json");
const s = JSON.parse(readFileSync(settingsPath, "utf8"));
s.automation = true;
writeFileSync(settingsPath, JSON.stringify(s, null, 2));

console.log(`phase ${phase}: T0 ${new Date(t0).toISOString()}, stopping at ${new Date(endMs).toISOString()}`);
const child = spawn(exe, ["--portable", "--multi", "--startstreaming", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), detached: false, stdio: "ignore" });
child.on("exit", (c) => console.log("OBS exited with " + c));
await sleep(Math.max(0, endMs - Date.now()));

// Close OBS the polite way so it does not flag an unclean shutdown; force only if it hangs.
spawnSync("taskkill", ["/PID", String(child.pid)]);
for (let i = 0; i < 30 && child.exitCode === null; i++) await sleep(1000);
if (child.exitCode === null) spawnSync("taskkill", ["/PID", String(child.pid), "/T", "/F"]);
await sleep(1500);
listener.kill();
capture.kill();
console.log("done, recording at " + rec);
