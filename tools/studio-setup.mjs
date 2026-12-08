// Sets up the PORTABLE OBS for the Studio Mode walk: Studio Mode on, a long file item on air now, automation on.
// Usage: node tools/studio-setup.mjs on|off [live]   (off puts Studio Mode back off)
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const cfg = join(obs, "config", "obs-studio");
const on = process.argv[2] !== "off";
const ini = join(cfg, "user.ini");
writeFileSync(ini, readFileSync(ini, "utf8").replace(/PreviewProgramMode=\w+/, "PreviewProgramMode=" + on));
const plug = join(cfg, "plugin_config", "evotv-playout");
const clip = (n) => join(root, "_test", "clips", n + ".mp4").replaceAll("\\", "/");
const now = Date.now();
const item = (startMs, durS, title, kind, src) => ({ id: crypto.randomUUID(), start: new Date(startMs).toISOString(), durationMs: durS * 1000, kind, path: kind === "file" ? src : "", scene: kind === "live" ? src : "", inPointMs: 0, outPointMs: 0, fileLengthMs: 0, title, subtitle: "" });
// A file item on air, then (with "live") a second file at +30 s, a 40 s live block at +50 s, then the file clock again.
const withLive = process.argv[3] === "live";
const items = withLive
	? [
			item(now - 20000, 50, "File clock", "file", clip("clip-h-timecode-long")),
			item(now + 30000, 20, "Purple clip (second file, other player)", "file", clip("clip-e-purple")),
			item(now + 50000, 40, "Live block", "live", "Test Live"),
			item(now + 90000, 1000, "File clock again", "file", clip("clip-h-timecode-long")),
		]
	: [item(now - 20000, 1500, "File clock", "file", clip("clip-h-timecode-long"))];
writeFileSync(join(plug, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items }, null, 2));
const sp = join(plug, "settings.json");
const s = JSON.parse(readFileSync(sp, "utf8"));
Object.assign(s, { automation: true, wasStreaming: false, apiBase: "http://127.0.0.1:8089" });
writeFileSync(sp, JSON.stringify(s, null, 2));
// A second scene collection for the swap step of the Studio Mode test (the plugin restarts its engine on a swap).
const scenes = join(cfg, "basic", "scenes");
const base = JSON.parse(readFileSync(join(scenes, "Test.json"), "utf8"));
writeFileSync(join(scenes, "Test2.json"), JSON.stringify({ ...base, name: "Test2" }, null, 2));
console.log("studio mode " + (on ? "on" : "off") + ", file clock item on air since 20 s ago, automation on");
