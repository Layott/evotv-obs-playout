#!/usr/bin/env node
// One obs-websocket 5 request, in its own short-lived process, for tests only: connect without a password, send the
// request, print the response as JSON, exit. A connection that outlives its test holds OBS's shutdown for minutes
// (obs-websocket waits for every client before OBS can exit; seen 8 December 2026), and a process that exits always
// closes its connection.
//   node tools/obs-ws-call.mjs <port> <RequestType> [json request data]
const [port, requestType, dataJson] = process.argv.slice(2);
const done = (out, code) => {
	console.log(JSON.stringify(out));
	process.exit(code);
};
setTimeout(() => done({ error: "timeout" }, 1), 15000);
const sock = new WebSocket(`ws://127.0.0.1:${port}`);
sock.onerror = () => done({ error: "cannot connect" }, 1);
sock.onmessage = (ev) => {
	const m = JSON.parse(ev.data);
	if (m.op === 0) sock.send(JSON.stringify({ op: 1, d: { rpcVersion: 1 } }));
	else if (m.op === 2)
		sock.send(JSON.stringify({ op: 6, d: { requestType, requestId: "1", requestData: dataJson ? JSON.parse(dataJson) : undefined } }));
	else if (m.op === 7) {
		sock.close();
		done({ status: m.d.requestStatus, data: m.d.responseData || null }, m.d.requestStatus?.result ? 0 : 2);
	}
};
