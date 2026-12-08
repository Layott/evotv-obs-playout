// Generates distinct test clips with ffmpeg into _test/clips: solid colour, burnt-in name and
// timecode, a different tone each. Usage: node tools/make-test-clips.mjs
import { spawnSync } from "node:child_process";
import { copyFileSync, mkdirSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const out = join(resolve(dirname(fileURLToPath(import.meta.url)), ".."), "_test", "clips");
mkdirSync(out, { recursive: true });
copyFileSync("C:/Windows/Fonts/arial.ttf", join(out, "arial.ttf")); // drawtext reads it from the working directory
const font = "arial.ttf";
const only = process.argv[2];
const clips = [
	{ name: "clip-a-red", color: "0xc0392b", hz: 440, secs: 30 },
	{ name: "clip-b-green", color: "0x27ae60", hz: 550, secs: 30 },
	{ name: "clip-c-blue", color: "0x2980b9", hz: 660, secs: 30 },
	{ name: "clip-e-purple", color: "0x8e44ad", hz: 770, secs: 40 },
	{ name: "clip-f-orange", color: "0xe67e22", hz: 880, secs: 25 },
	{ name: "clip-g-timecode", color: "0x16a085", hz: 330, secs: 300 },
	{ name: "clip-h-timecode-long", color: "0x2c3e8f", hz: 280, secs: 1500 }, // 25 minutes, for the recovery proofs
	{ name: "filler-grey", color: "0x555555", hz: 220, secs: 10 },
];
for (const c of clips.filter((x) => !only || x.name === only)) {
	const vf =
		`drawtext=fontfile='${font}':text='${c.name}':fontcolor=white:fontsize=72:x=(w-text_w)/2:y=h/3,` +
		`drawtext=fontfile='${font}':text='%{pts\\:hms}':fontcolor=white:fontsize=64:x=(w-text_w)/2:y=h/2`;
	const r = spawnSync(
		"ffmpeg",
		["-y", "-hide_banner", "-loglevel", "error",
			"-f", "lavfi", "-i", `color=c=${c.color}:s=1280x720:r=30:d=${c.secs}`,
			"-f", "lavfi", "-i", `sine=frequency=${c.hz}:sample_rate=48000:duration=${c.secs}`,
			"-vf", vf, "-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-g", "30",
			"-c:a", "aac", "-b:a", "128k", "-movflags", "+faststart", c.name + ".mp4"],
		{ encoding: "utf8", cwd: out },
	);
	console.log(r.status === 0 ? "made " + c.name : "FAILED " + c.name + "\n" + r.stderr);
}
