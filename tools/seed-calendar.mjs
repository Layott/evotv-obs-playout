// Seeds the portable OBS with a rundown that shows what the calendar reports: normal days, a gap, an
// overlap, a missing file, an item with no length, empty days, month ends. Touches only the portable OBS.
// Usage: node tools/seed-calendar.mjs   (then start OBS with tools/ui-launch.mjs)
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const clip = (n) => join(root, "_test", "clips", n + ".mp4").replaceAll("\\", "/");
mkdirSync(cfg, { recursive: true });

// Local wall clock to UTC ms in the machine's own zone, like the plugin does.
const at = (y, m, d, hh, mm) => new Date(y, m - 1, d, hh, mm, 0).getTime();
const mk = (start, min, title, kind, src) => ({
	id: crypto.randomUUID(),
	start: new Date(start).toISOString(),
	durationMs: min * 60000,
	kind,
	path: kind === "file" ? src : "",
	scene: kind === "live" ? src : "",
	inPointMs: 0,
	outPointMs: 0,
	fileLengthMs: 0,
	title,
	subtitle: "",
});
const items = [];
const days = [];
for (let d = new Date(2026, 10, 30); d <= new Date(2027, 1, 7); d.setDate(d.getDate() + 1)) days.push(new Date(d));
for (const day of days) {
	const [y, m, dd, dow] = [day.getFullYear(), day.getMonth() + 1, day.getDate(), day.getDay()]; // dow 0 = Sunday
	if (dow === 0) continue; // Sundays stay empty
	if (dow === 6) {
		items.push(mk(at(y, m, dd, 10, 0), 120, "Saturday cup", "file", clip("clip-e-purple")));
		items.push(mk(at(y, m, dd, 12, 0), 180, "Saturday finals", "file", clip("clip-f-orange")));
		continue;
	}
	items.push(mk(at(y, m, dd, 8, 0), 60, "Morning show", "file", clip("clip-a-red")));
	items.push(mk(at(y, m, dd, 9, 0), 60, "Anime hour", "file", clip("clip-b-green")));
	items.push(mk(at(y, m, dd, 12, 0), 30, "Lunch rerun", "file", clip("clip-c-blue"))); // gap 10:00 to 12:00
	items.push(mk(at(y, m, dd, 18, 0), 90, "Evening block", "file", clip("clip-e-purple")));
	items.push(mk(at(y, m, dd, 19, 30), 120, "Prime time", "file", clip("clip-f-orange")));
}
// Special days
items.push(mk(at(2026, 12, 10, 19, 0), 60, "Overlap: late match", "file", clip("clip-a-red"))); // overlaps Evening block / Prime time
items.push(mk(at(2026, 12, 11, 21, 30), 30, "Missing file", "file", join(root, "_test", "clips", "no-such-file.mp4").replaceAll("\\", "/")));
items.push(mk(at(2026, 12, 14, 22, 0), 0, "No length yet", "file", clip("clip-b-green")));
items.push(mk(at(2026, 12, 31, 23, 0), 120, "New Year countdown", "file", clip("clip-g-timecode"))); // runs past midnight
items.push(mk(at(2027, 1, 31, 20, 0), 60, "End of January", "file", clip("clip-c-blue")));
items.push(mk(at(2027, 1, 29, 20, 0), 60, "Live final", "live", "Test Live"));

writeFileSync(join(cfg, "rundown.json"), JSON.stringify({ format: "evotv-playout-rundown", version: 2, items }, null, 2));
const sp = join(cfg, "settings.json");
const s = JSON.parse(readFileSync(sp, "utf8"));
s.automation = false;
s.apiBase = process.env.API_BASE || "http://127.0.0.1:8089";
writeFileSync(sp, JSON.stringify(s, null, 2));
console.log(`seeded ${items.length} items, automation off, apiBase ${s.apiBase}`);
