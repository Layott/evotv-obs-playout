// Restart and file-availability proofs (inbox 17 to 20) on a COPY of the portable OBS 33.0.3 in _test/obs-restart
// (never the installed OBS). Black box: it reads what OBS itself says through obs-websocket and UI Automation, so the
// same run passes or fails on any build of the plugin.
//   node tools/restart-test.mjs [dll]     dll defaults to build_x64/RelWithDebInfo/evotv-playout.dll
// Needs make-test-clips.mjs and the UI venv _test/uia-venv (see tools/ui-press.py). Writes _test/restart-e2e.json.
//   dock     the dock opened by hand is still there after OBS is closed and opened again
//   shared   a shared folder that is not there when OBS starts is listed once it appears
//   late     a file that is not there when OBS starts (drive not mounted yet) plays once it appears, without a restart
//   broken   a file that cannot be read when first opened (still being copied) plays once it is whole
//   length   an item whose length was never read gets it read and airs
//   filler   a filler file that is not there when OBS starts plays in the next gap once it appears
//   waiting  a late file that is still being written leaves the filler on air, and plays once it is whole
import { execFileSync, spawn, spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { cpSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync, copyFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const test = join(root, "_test");
const source = resolve(root, "..", "_tools", "obs-33.0.3-portable");
const obs = join(test, "obs-restart");
process.env.OBS_PORTABLE = obs;
const { connectWs, enableWebsocket, disableWebsocket } = await import("./portable-ws.mjs");

const dll = resolve(process.argv[2] || join(root, "build_x64", "RelWithDebInfo", "evotv-playout.dll"));
const exe = join(obs, "bin", "64bit", "obs64.exe");
const python = join(test, "uia-venv", "Scripts", "python.exe");
const clips = join(test, "clips");
const media = join(test, "restart-media");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const results = [];
const check = (name, ok, detail) => {
	results.push({ name, ok, detail });
	console.log((ok ? "PASS " : "FAIL ") + name + "  " + detail);
};
let running = null;

function prepare() {
	if (!existsSync(exe)) cpSync(source, obs, { recursive: true });
	rmSync(join(obs, "config"), { recursive: true, force: true });
	copyFileSync(dll, join(obs, "obs-plugins", "64bit", "evotv-playout.dll"));
	cpSync(join(root, "data"), join(obs, "data", "obs-plugins", "evotv-playout"), { recursive: true });
	execFileSync("node", [join(root, "tools", "prepare-live-test.mjs")], { stdio: "ignore", env: process.env });
	rmSync(media, { recursive: true, force: true });
	mkdirSync(media, { recursive: true });
}
async function launch() {
	enableWebsocket();
	const c = spawn(exe, ["--portable", "--multi", "--disable-shutdown-check"], {
		cwd: join(obs, "bin", "64bit"),
		stdio: "ignore",
		env: { ...process.env, EVOTV_STARTUP_DIR: join(test, "startup-temp"), EVOTV_STARTUP_DRYRUN: "1" },
	});
	running = c;
	return c;
}
const ui = (...a) => spawnSync(python, ["-I", join(root, "tools", "ui-press.py"), "--window-prefix", "OBS 33.0.3", ...a], { encoding: "utf8" });
async function quit() {
	const c = running;
	if (!c || c.exitCode !== null) return;
	ui("--close");
	for (let i = 0; i < 40 && c.exitCode === null; i++) await sleep(500);
	if (c.exitCode === null) {
		console.log("OBS did not close by itself, stopping pid " + c.pid);
		spawnSync("taskkill", ["/PID", String(c.pid), "/T", "/F"]);
		await sleep(2000);
	}
}
// What is on screen in the playout scene: the visible layer, its state and length, and whether its position moves.
async function onScreen(req) {
	const items = (await req("GetSceneItemList", { sceneName: "EVO TV Playout" })).responseData?.sceneItems || [];
	const top = items.filter((i) => i.sceneItemEnabled).sort((a, b) => b.sceneItemIndex - a.sceneItemIndex)[0];
	if (!top) return { layer: "none", playing: false, file: "" };
	const name = top.sourceName;
	const a = (await req("GetMediaInputStatus", { inputName: name })).responseData || {};
	await sleep(1500);
	const b = (await req("GetMediaInputStatus", { inputName: name })).responseData || {};
	const set = (await req("GetInputSettings", { inputName: name })).responseData?.inputSettings || {};
	const playing = b.mediaState === "OBS_MEDIA_STATE_PLAYING" && b.mediaDuration > 0 && b.mediaCursor !== a.mediaCursor; // the looping filler wraps round
	return { layer: name, playing, file: String(set.local_file || "").split(/[\\/]/).pop(), state: b.mediaState, duration: b.mediaDuration, cursor: b.mediaCursor };
}
const say = (s) => `layer=${s.layer} file=${s.file} state=${s.state} duration=${s.duration} cursor=${s.cursor}`;

async function dockProof() {
	prepare();
	writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items: [] }));
	await launch();
	await (await connectWs())("GetVersion");
	await sleep(3000);
	const opened = ui("--open-dock", "EVO TV Playout");
	console.log(opened.stdout.trim());
	await sleep(3000);
	const before = ui("--list").stdout.includes("Chain times from here");
	await quit();
	await launch();
	await (await connectWs())("GetVersion");
	await sleep(5000);
	const after = ui("--list").stdout.includes("Chain times from here");
	await quit();
	check("dock", before && after, `shown after opening it=${before}, shown after closing and opening OBS=${after}`);
}

async function fileProofs() {
	prepare();
	const settingsPath = join(cfg, "settings.json");
	const s = JSON.parse(readFileSync(settingsPath, "utf8"));
	const fwd = (p) => p.replaceAll("\\", "/");
	s.fillerPath = fwd(join(media, "rt-filler.mp4")); // not there yet
	const shared = join(media, "rt-share"); // a shared folder that is not there yet
	s.sharedFolders = [{ id: crypto.randomUUID(), path: fwd(shared), label: "rt-share" }];
	writeFileSync(settingsPath, JSON.stringify(s, null, 2));
	const broken = join(media, "rt-broken.mp4");
	writeFileSync(broken, Buffer.alloc(4096, 7)); // not a video yet
	const T = Date.now();
	const item = (title, at, durationMs, fileLengthMs, path) => ({
		id: crypto.randomUUID(), start: new Date(T + at * 1000).toISOString(), durationMs, kind: "file", path: fwd(path), scene: "",
		inPointMs: 0, outPointMs: 0, fileLengthMs, title, subtitle: "",
	});
	writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items: [
		item("Late file", -2, 40000, 40000, join(media, "rt-late.mp4")),
		item("Half copied file", 45, 30000, 30000, broken),
		item("Length never read", 82, 0, 0, join(clips, "clip-c-blue.mp4")),
	] }, null, 2));
	await launch();
	const req = await connectWs();
	const at = async (sec) => sleep(Math.max(0, T + sec * 1000 - Date.now()));
	await at(14);
	copyFileSync(join(clips, "clip-e-purple.mp4"), join(media, "rt-late.mp4"));
	mkdirSync(shared);
	copyFileSync(join(clips, "clip-b-green.mp4"), join(shared, "rt-shared.mp4"));
	await at(28);
	let v = await onScreen(req);
	check("late", v.playing && v.file === "rt-late.mp4", say(v));
	await at(44);
	const logDir = join(obs, "config", "obs-studio", "logs");
	const log = readFileSync(join(logDir, readdirSync(logDir).map((f) => ({ f, t: statSync(join(logDir, f)).mtimeMs })).sort((a, b) => b.t - a.t)[0].f), "utf8");
	const scans = [...log.matchAll(/library scan folders=1 files=(\d+)/g)].map((m) => Number(m[1]));
	check("shared", scans.includes(1), `files per scan so far: ${scans.join(",")}`);
	await at(58);
	copyFileSync(join(clips, "clip-a-red.mp4"), broken);
	await at(68);
	v = await onScreen(req);
	check("broken", v.playing && v.file === "rt-broken.mp4", say(v));
	copyFileSync(join(clips, "filler-grey.mp4"), join(media, "rt-filler.mp4"));
	await at(96);
	v = await onScreen(req);
	const read = JSON.parse(readFileSync(join(cfg, "rundown.json"), "utf8")).items.find((i) => i.title === "Length never read");
	check("length", v.playing && v.file === "clip-c-blue.mp4" && read.durationMs > 0, say(v) + ` saved durationMs=${read.durationMs}`);
	await at(122);
	v = await onScreen(req);
	check("filler", v.playing && v.file === "rt-filler.mp4", say(v));
	await quit();
}

async function waitingProof() {
	prepare();
	const late = join(media, "rt-wait.mp4"); // not there when its time comes
	const T = Date.now();
	writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items: [{
		id: crypto.randomUUID(), start: new Date(T - 2000).toISOString(), durationMs: 90000, kind: "file", path: late.replaceAll("\\", "/"),
		scene: "", inPointMs: 0, outPointMs: 0, fileLengthMs: 300000, title: "Still copying", subtitle: "",
	}] }, null, 2));
	await launch();
	const req = await connectWs();
	const at = async (sec) => sleep(Math.max(0, T + sec * 1000 - Date.now()));
	await at(8);
	writeFileSync(late, Buffer.alloc(4096, 7)); // there, but not a video yet
	await at(20);
	const during = await onScreen(req);
	copyFileSync(join(clips, "clip-g-timecode.mp4"), late);
	await at(60);
	const after = await onScreen(req);
	check("waiting", during.layer === "EVO TV Filler" && during.playing && after.playing && after.file === "rt-wait.mp4",
		`while copying: ${say(during)} | after: ${say(after)}`);
	await quit();
}

try {
	await dockProof();
	await fileProofs();
	await waitingProof();
} finally {
	await quit();
	disableWebsocket();
}
const logs = join(obs, "config", "obs-studio", "logs");
const newest = readdirSync(logs).map((f) => join(logs, f)).sort((a, b) => statSync(b).mtimeMs - statSync(a).mtimeMs)[0];
const lines = readFileSync(newest, "utf8").split("\n").filter((l) => l.includes("[evotv-playout]"));
writeFileSync(join(test, "restart-e2e.json"), JSON.stringify({ at: new Date().toISOString(), dll, dllSha: createHash("sha256").update(readFileSync(dll)).digest("hex"), results, log: lines }, null, 2));
const bad = results.filter((r) => !r.ok).length;
console.log(bad ? `FAIL restart ${results.length - bad} passed, ${bad} failed` : `OK restart ${results.length} passed, 0 failed`);
process.exit(bad ? 1 : 0);
