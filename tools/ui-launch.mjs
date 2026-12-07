// Starts the PORTABLE OBS 33.0.3 for a hand walk. The startup shortcut is redirected to a temp folder so
// the real Windows Startup folder is never touched. Usage: node tools/ui-launch.mjs [extra obs args]
import { spawn } from "node:child_process";
import { mkdirSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const startup = join(root, "_test", "startup-temp");
mkdirSync(startup, { recursive: true });
const child = spawn(join(obs, "bin", "64bit", "obs64.exe"), ["--portable", "--multi", "--disable-shutdown-check", ...process.argv.slice(2)], {
	cwd: join(obs, "bin", "64bit"),
	detached: true,
	stdio: "ignore",
	env: { ...process.env, EVOTV_STARTUP_DIR: startup },
});
child.unref();
console.log("OBS started, pid " + child.pid + ", startup shortcut folder " + startup);
