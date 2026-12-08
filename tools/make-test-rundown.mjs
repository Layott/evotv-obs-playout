// Writes a test rundown.json starting at T0 (epoch ms, default now + 90 s) into the portable OBS
// plugin config. Usage: node tools/make-test-rundown.mjs [t0EpochMs]
// Timeline (seconds from T0): A 0-30, B 30-60, gap, C 70-110 (clip is 30 s, so filler after it),
// live "Test Live" 110-125, E 125-145 (clip 40 s, cut at slot end), F 135-155 (overlaps E).
import { mkdirSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { randomUUID } from "node:crypto";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
mkdirSync(cfg, { recursive: true });
const t0 = Number(process.argv[2] || Date.now() + 90000);
const clip = (n) => join(root, "_test", "clips", n + ".mp4").replaceAll("\\", "/");
const it = (offS, durS, title, kind, src) => ({
	id: randomUUID(),
	start: new Date(t0 + offS * 1000).toISOString(),
	durationMs: durS * 1000,
	kind,
	path: kind === "file" ? src : "",
	scene: kind === "live" ? src : "",
	title,
	subtitle: "",
});
const items = [
	it(0, 30, "Clip A red", "file", clip("clip-a-red")),
	it(30, 30, "Clip B green", "file", clip("clip-b-green")),
	it(70, 40, "Clip C blue", "file", clip("clip-c-blue")),
	it(110, 15, "Live block", "live", "Test Live"),
	it(125, 20, "Clip E purple", "file", clip("clip-e-purple")),
	it(135, 20, "Clip F orange", "file", clip("clip-f-orange")),
];
writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 1, items }, null, 2));
console.log("rundown written, T0 = " + new Date(t0).toISOString());
