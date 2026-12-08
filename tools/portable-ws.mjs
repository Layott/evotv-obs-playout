// obs-websocket for the TESTS, in the PORTABLE OBS config only. Never used by the plugin and never needed
// by an operator. enableWebsocket() switches the server on with a fresh random password before OBS starts
// and registers a restore, disableWebsocket() switches it off again (also run on exit and on Ctrl+C).
//   node tools/portable-ws.mjs off     force it off now (what check.mjs websocket-off verifies)
import { createHash, randomBytes } from "node:crypto";
import { existsSync, mkdirSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const obs = process.env.OBS_PORTABLE || resolve(root, "..", "_tools", "obs-33.0.3-portable");
const dir = join(obs, "config", "obs-studio", "plugin_config", "obs-websocket");
const file = join(dir, "config.json");
const OFF = { alerts_enabled: false, auth_required: false, first_load: false, server_enabled: false, server_password: "", server_port: 4455 };
let password = "";
let hooked = false;

export function disableWebsocket() {
	mkdirSync(dir, { recursive: true });
	writeFileSync(file, JSON.stringify(OFF, null, 2));
	password = "";
}
export function enableWebsocket() {
	password = randomBytes(18).toString("base64url");
	mkdirSync(dir, { recursive: true });
	writeFileSync(file, JSON.stringify({ ...OFF, auth_required: true, server_enabled: true, server_password: password }, null, 2));
	if (!hooked) {
		hooked = true;
		process.on("exit", disableWebsocket);
		for (const sig of ["SIGINT", "SIGTERM"]) process.on(sig, () => { disableWebsocket(); process.exit(130); });
	}
}

// Minimal obs-websocket 5 client with the password handshake. Returns request(type, data).
export async function connectWs() {
	const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
	for (let i = 0; i < 40; i++) {
		try { return await openOnce(); } catch { await sleep(1000); }
	}
	throw new Error("obs-websocket did not answer");
}
async function openOnce() {
	const sock = new WebSocket("ws://127.0.0.1:4455");
	const pending = new Map();
	let identified, failed;
	const ready = new Promise((res, rej) => { identified = res; failed = rej; });
	sock.onmessage = (ev) => {
		const m = JSON.parse(ev.data);
		if (m.op === 0) {
			const d = { rpcVersion: 1 };
			if (m.d.authentication) {
				const secret = createHash("sha256").update(password + m.d.authentication.salt).digest("base64");
				d.authentication = createHash("sha256").update(secret + m.d.authentication.challenge).digest("base64");
			}
			sock.send(JSON.stringify({ op: 1, d }));
		} else if (m.op === 2) identified();
		else if (m.op === 7 && pending.has(m.d.requestId)) pending.get(m.d.requestId)(m.d);
	};
	ready.catch(() => {}); // a refused or closed connection is retried by connectWs, never an unhandled rejection
	sock.onclose = () => failed(new Error("closed"));
	await new Promise((res, rej) => { sock.onopen = res; sock.onerror = rej; });
	await ready;
	return (requestType, requestData) => new Promise((res) => {
		const id = Math.random().toString(36).slice(2);
		pending.set(id, res);
		sock.send(JSON.stringify({ op: 6, d: { requestType, requestId: id, requestData } }));
	});
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url) && process.argv[2] === "off") {
	disableWebsocket();
	console.log("obs-websocket switched off in " + file);
}
