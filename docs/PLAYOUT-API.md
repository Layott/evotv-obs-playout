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

---

# Phase 2 additions (two-way sync and media library), binding for both sides

Owner decisions (8 December 2026): per programme the LATEST change wins; the plugin shares only folders the
operator picks; names and lengths are shared, never the video files. Same auth, envelope and codes as v1.
New key scopes: `library` (send the media list) and `sync` (two-way schedule). whoami lists them.

## POST {base}/api/playout/v1/library   (scope: library)
Full replace of the key channel's media list. Files not listed are marked missing (kept, so mappings survive).
```json
{
  "format": "evotv-playout-library", "version": 1, "generatedAt": "ISO",
  "folders": [ { "id": "f1", "label": "One Piece" } ],
  "scenes": [ "Live Studio", "Match Desk" ],
  "files": [ { "id": "sha1 of folderId + '/' + relativePath (lowercase)", "folderId": "f1",
               "relativePath": "Season 1/One Piece 001.mp4", "name": "One Piece 001.mp4",
               "durationMs": 1440000, "sizeBytes": 734003200, "modifiedAt": "ISO" } ]
}
```
Rules: relativePath uses forward slashes, never a drive letter or anything above the shared folder; at most
20000 files per request (body up to 8 MB on this route); folder `label` is the folder's own name only.
Response data: `{ "files": n, "missing": m }`.

## GET {base}/api/playout/v1/schedule/changes?since=<cursor>&from=ISO&to=ISO   (scope: sync)
Every item in [from, to) changed after `since` (omit `since` for the full window), tombstones included.
```json
{ "cursor": "opaque", "items": [ { "id": "uuid", "start": "ISO", "end": "ISO", "title": "", "subtitle": "",
  "kind": "file|live", "fileId": "id or null", "inPointMs": 0, "outPointMs": 0, "scene": "name or null",
  "updatedAt": "ISO", "deletedAt": "ISO or null", "origin": "website|plugin" } ] }
```

## POST {base}/api/playout/v1/schedule/changes   (scope: sync)
```json
{ "generatedAt": "ISO",
  "items": [ { "id", "start", "end", "title", "subtitle", "kind", "fileId", "inPointMs", "outPointMs", "scene", "updatedAt" } ],
  "deletions": [ { "id": "uuid", "deletedAt": "ISO" } ] }
```
Server applies each item and deletion by latest `updatedAt`/`deletedAt` (a later edit beats an earlier
delete and the other way round; on an exact tie the server copy stays). `updatedAt` in the future is clamped
to now. Response data: `{ "cursor": "opaque", "applied": ["id"], "rejected": [ { "id", "reason": "older", "current": { ...item } } ] }`.

`fileId` refers to the library; the plugin maps it to its own local path. `scene` must be one of the scenes
the plugin reported. A website item whose file is missing on the PC shows "File missing" on both sides and
the plugin plays the filler. The v1 window `POST /schedule` stays for one-way publishers.

## Phase 2 clarifications (8 December 2026, from the first server build)
- `GET /schedule/changes` returns at most 5000 items per call, oldest change first. Keep calling with the
  returned `cursor` until a call returns fewer than 5000 items.
- Keep the cursor from GET. The cursor in a POST response is the position just before that push, so using it
  never skips a change you have not pulled yet; it may repeat your own changes, which are harmless to apply.
- Applying an item you already hold with the same `updatedAt` changes nothing.
