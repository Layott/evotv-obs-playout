// Live proof that the plugin can make https requests inside OBS (the TLS backend it carries is found and used), in the
// PORTABLE OBS 33.0.3. It writes nothing anywhere: one destination https://api.evotv.co with every sending switch off,
// so the only request is the clock check, a HEAD to that address. No key is needed or sent. The same run waits for the
// Install update button's first check against the REAL feed, https://api.github.com (read only, no key).
//   node tools/https-test.mjs        then: node tools/check.mjs https
import { spawn, spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const exe = join(obs, "bin", "64bit", "obs64.exe");
const cfg = join(obs, "config", "obs-studio", "plugin_config", "evotv-playout");
const logs = join(obs, "config", "obs-studio", "logs");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
if (!existsSync(exe)) throw new Error("portable OBS not found: " + exe);

mkdirSync(cfg, { recursive: true });
const settingsFile = join(cfg, "settings.json");
const keep = existsSync(settingsFile) ? readFileSync(settingsFile, "utf8") : null;
const s = keep ? JSON.parse(keep) : {};
s.version = 2;
s.destinations = [{ id: "33333333-4444-5555-6666-777777777777", name: "evotv.co https check", baseUrl: "https://api.evotv.co", keyDpapi: "", keyLast4: "", enabled: true, sendSchedule: false, sendNowAiring: false, daysAhead: 14, legacy: false, shareLibrary: false, twoWaySync: false }];
s.sharedFolders = [];
writeFileSync(settingsFile, JSON.stringify(s, null, 2));
const before = new Set(existsSync(logs) ? readdirSync(logs) : []);
const child = spawn(exe, ["--portable", "--multi", "--disable-shutdown-check"], { cwd: join(obs, "bin", "64bit"), stdio: "ignore" });
let log = null, text = "";
for (let i = 0; i < 90; i++) {
	await sleep(1000);
	const fresh = existsSync(logs) ? readdirSync(logs).filter((f) => !before.has(f)) : [];
	if (fresh.length) log = join(logs, fresh.sort().pop());
	text = log ? readFileSync(log, "utf8") : "";
	if (/\[evotv-playout\] clock check/.test(text) && /\[evotv-playout\] update check 1/.test(text)) break;
}
spawnSync("taskkill", ["/PID", String(child.pid)]);
await sleep(4000);
if (keep !== null) writeFileSync(settingsFile, keep);
text = log ? readFileSync(log, "utf8") : "";
const tls = /\[evotv-playout\] tls backends=([^\s]*) active=([^\s]*) supports=(\d)/.exec(text);
const clock = /\[evotv-playout\] clock check[^\r\n]*/.exec(text);
const update = /\[evotv-playout\] update check 1[^\r\n]*/.exec(text);
const result = { at: new Date().toISOString(), log, tls: tls ? { backends: tls[1], active: tls[2], supports: tls[3] === "1" } : null, clock: clock ? clock[0] : null, update: update ? update[0] : null };
writeFileSync(join(root, "_test", "https-test.json"), JSON.stringify(result, null, 2));
console.log(JSON.stringify(result));
