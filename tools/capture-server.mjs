// Tiny local HTTP server that records the now-airing calls the plugin makes.
// Usage: node tools/capture-server.mjs [port]   (default 8089). Writes _test/nowairing.jsonl.
// Point the plugin's EVO TV address at http://127.0.0.1:<port>.
import { appendFileSync, mkdirSync, writeFileSync } from "node:fs";
import { createServer } from "node:http";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const test = join(resolve(dirname(fileURLToPath(import.meta.url)), ".."), "_test");
mkdirSync(test, { recursive: true });
const file = join(test, "nowairing.jsonl");
writeFileSync(file, "");
const port = Number(process.argv[2] || 8089);
createServer((req, res) => {
	let body = "";
	req.on("data", (c) => (body += c));
	req.on("end", () => {
		appendFileSync(file, JSON.stringify({ at: Date.now(), method: req.method, path: req.url, headers: req.headers, body }) + "\n");
		res.writeHead(200, { "content-type": "application/json" });
		res.end(JSON.stringify({ status: "success", data: { ok: true }, message: "ok", code: "ok" }));
	});
}).listen(port, "127.0.0.1", () => console.log("capturing on " + port));
