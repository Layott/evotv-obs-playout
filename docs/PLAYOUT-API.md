# Playout publishing API, version 1 (shared contract for the plugin and evotv.co)

Any website can implement this. evotv.co is one implementation.

Auth: `Authorization: Bearer <playout key>` on every request. The key alone decides which channel the
request may write; a body `channel` that does not match the key's channel is refused. HTTPS only (http
allowed only to localhost for testing).

Envelope (every response): `{ "status": "ok"|"error", "data": {...}|null, "message": "plain words", "code": "MACHINE_CODE"|null }`.
Codes: `UNAUTHORIZED` (401 missing/unknown/revoked key), `FORBIDDEN_CHANNEL` (403), `INVALID_BODY` (422),
`RATE_LIMITED` (429, with Retry-After), `SERVER_ERROR` (500).

## POST {base}/api/playout/v1/schedule
Replaces everything the key's channel has stored in the window [from, to) with `items`.
```json
{
  "format": "evotv-playout-schedule",
  "version": 1,
  "channel": "<optional, informational; must match the key's channel if present>",
  "generator": "EVO TV Playout 0.2.0",
  "timezone": "Africa/Lagos",
  "generatedAt": "2026-12-08T10:00:00.000Z",
  "from": "2026-12-08T00:00:00.000Z",
  "to": "2026-12-22T00:00:00.000Z",
  "items": [
    { "id": "uuid", "start": "2026-12-08T19:00:00.000Z", "end": "2026-12-08T19:24:00.000Z",
      "title": "One Piece", "subtitle": "S1E1", "kind": "file" }
  ]
}
```
Rules: items sorted by start; every item inside [from, to) by its start; `end > start`; `kind` is `file` or
`live`; title 1..200 chars, subtitle 0..300; at most 5000 items and 62 days per request; no file paths or
scene names are ever sent (private to the streaming PC). Response data: `{ "stored": n, "from": ..., "to": ... }`.

## POST {base}/api/playout/v1/now-airing
```json
{ "live": true, "title": "One Piece", "subtitle": "S1E1", "startedAt": "2026-12-08T19:00:00.000Z",
  "endsAt": "2026-12-08T19:24:00.000Z", "itemId": "uuid", "kind": "file" }
```
`live: false` means the channel is off air. Response data: `{ "ok": true }`.

## GET {base}/api/playout/v1/whoami
Returns `{ "channel": { "id", "name" }, "keyLabel", "scopes": ["schedule","now-airing"] }` so the plugin can
show "Connected to EVO TV Channel as <label>" and test a key before saving.

## XMLTV (plugin file export, no server needed)
Standard XMLTV `<tv>` with one `<channel id>` and `<programme start stop channel>` (times as
`YYYYMMDDHHMMSS +0100`), `<title>`, `<sub-title>`; same window rules.
