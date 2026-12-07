# Gates: EVO TV Playout OBS plugin

Scope (7 Dec 2026 addition: in/out points and live air-time preview, G17 and G18): a native OBS plugin that runs the EVO TV channel from a dated, hand-set schedule edited
inside OBS (copy day, copy time range), playing files on the streaming PC, proven on OBS 33.0.3.

- [x] G1: Work sits on a feature branch; no main or dev commits exist in this repo
  CHECK: node tools/check.mjs branch
  EXPECT: OK branch feature/
  EVIDENCE: OK branch feature/obs-playout-plugin

- [x] G2: The plugin DLL builds (RelWithDebInfo) and is newer than every source file
  CHECK: node tools/check.mjs built
  EXPECT: OK built
  EVIDENCE: OK built

- [x] G3: Rundown unit tests pass (copy day, copy range, chain, overlaps, itemAt, JSON round trip, time zone)
  CHECK: node tools/check.mjs unit
  EXPECT: /OK unit \d+ passed, 0 failed/
  EVIDENCE: OK unit 218 passed, 0 failed (7 new for corrupt or invalid rundown files, 26 new for in and out points)

- [x] G4: No em or en dash anywhere in the repo's own files
  CHECK: node tools/check.mjs dashes
  EXPECT: OK no dashes
  EVIDENCE: OK no dashes

- [x] G5: OBS 33.0.3 loads the plugin with no module failure
  CHECK: node tools/check.mjs obslog
  EXPECT: OK loaded in 33.0.3
  EVIDENCE: OK loaded in 33.0.3

- [x] G6: Scheduled items go on air at their fixed times: every take in the log is within 150 ms of schedule
  CHECK: node tools/check.mjs takes
  EXPECT: /OK \d+ takes, worst \d+ ms late/
  EVIDENCE: OK 8 takes, worst 9 ms late (portable OBS 33.0.3, tools/live-test.mjs main, re-run 7 Dec after the review fixes)

- [x] G7: The recorded program output has no black frames across cuts, gaps (filler) and live switches
  CHECK: node tools/check.mjs black
  EXPECT: OK no black frames
  EVIDENCE: OK no black frames (rec.flv 268 s, blackdetect d=0.03 pix_th=0.10, first 3 s skipped). Needed the pre-roll for the live return

- [x] G8: A live item switches the program scene to its scene and back to the playout scene at its end
  CHECK: node tools/check.mjs live
  EXPECT: OK live switch and return
  EVIDENCE: OK live switch and return

- [x] G9: Turning automation off and on mid-item resumes the right file at the right point (within 1 s)
  CHECK: node tools/check.mjs resume
  EXPECT: OK resume
  EVIDENCE: OK resume (live-test resume, after the fixes). Automation off then on mid-item WALKED in the UI of portable OBS 33.0.3: on at 100 s into a 200 s file, picture showed 1:40.133 with 1:40 left; off (black program, layers hidden, docs/screenshots/17); on again, picture 1:45.133 with 1:35 left (docs/screenshots/16 and 18); log "resume ... diff=-137". Cold start with automation on: diff -299 ms

- [x] G10: Every on-air change posts to now-airing with the bearer secret, streamId and title
  CHECK: node tools/check.mjs nowairing
  EXPECT: OK now-airing
  EVIDENCE: OK now-airing (capture server: bearer, streamId test-stream, live true, title, startedAt)

- [x] G11: The playout secret is stored encrypted (DPAPI), never in plain text in the config
  CHECK: node tools/check.mjs secret
  EXPECT: OK secret not in plaintext
  EVIDENCE: OK secret not in plaintext (DPAPI blob in settings.json)

- [x] G12: UI follows the design law: no table grid lines, no stylesheet borders or glow, no emoji
  CHECK: node tools/check.mjs ui-rules
  EXPECT: OK ui rules
  EVIDENCE: OK ui rules

- [ ] G13: Dock walked by hand in OBS 33.0.3: add files (lengths read), add live block, edit, delete, chain, copy day, copy range, clear day, settings; screenshots saved
  EVIDENCE: PARTIAL, one action short. Walked by hand with windows-mcp in portable OBS 33.0.3 (screenshots in docs/screenshots): dock opens and states (01), Copy day (02, 03), Settings (04), Add files through the native picker with the paths typed into its filename box, two lengths read from the files (05), Edit changing start and length (06), Chain times from here (07), Delete (08), Add live block (09), Copy time range with a new start time in Replace mode (10, 11) and in Add mode (12, 13), Clear day with its confirm (14, 15), Automation off and on mid item (16 to 18), Studio Mode live switch and cut back (19 to 21), Add files preview and Edit with In and Out (23 to 26). NOT walked: drag and drop from Explorer (needs a real Explorer window, not driven). G13 stays unchecked until that is walked

- [ ] G14: Install script puts the plugin where OBS 32 and 33 load it, and a fresh OBS start shows the dock
  EVIDENCE: PARTIAL. tools/install.ps1 -Target verified to place dll and data in a temp folder and a portable OBS loads it. The default C:\ProgramData path was NOT exercised (brief forbade it in testing)

- [ ] G15: Operator guide (README), handover, work log, inbox and project memory written
  EVIDENCE: PARTIAL. README (operator guide, updated 7 Dec), work log, inbox and docs/HANDOVER.md written. Project memory was NOT written by this agent (the lead owns the memory pointer)

- [ ] G16: Backend keeps the copy of the rundown for the TV guide (endpoint + guide), on a branch with a PR
  EVIDENCE: ABANDON: G16 backend copy of the rundown is outside this build brief (plugin only), not started

- [x] G17: In and out points per file item: JSON v1 loads, v2 round trips, offset math, resume with an in point, out earlier than the slot end, copy carries them; on air the picture starts at the in point and the item stops at its out point
  CHECK: node tools/check.mjs unit inout
  EXPECT: /OK inout \d+ takes with an in point, \d+ held at it/
  EVIDENCE: OK unit 218 passed, 0 failed (26 new checks in testInOut). live-test main with two in-point items: "preroll at in point time=100033 in=100000" and "time=200033 in=200000" (33 ms past the in point, one frame), takes 0 ms and 2 ms late, OK inout 2 takes with an in point, 2 held at it. Recording rec.flv read frame by frame (docs/screenshots/22-recording-in-out-points.png): the cut from Clip F shows the burnt-in timecode 01:40.933 and plays 01:40 to 01:58.9 (in 100 s, out 120 s); the second item shows 03:20.9 to 03:26.9 then the grey filler (in 200 s, out 208 s, slot 15 s, picture stops at its out point). live-test resume with in 60 s: "take offset=3980 in=60000", "resume target=66733 actual=66433 diff=-300" (restart lands at in plus time into the slot). No black frames across any of it

- [x] G18: Add files shows a live air-time preview (file length, editable In and Out, plays, "Airs HH:MM:SS to HH:MM:SS" chained from the chosen start) and Edit shows In and Out, a live Airs line and an overlap warning
  EVIDENCE: Walked in portable OBS 33.0.3 with windows-mcp: two files picked through the native picker, rows show 0:05:00 and 0:00:40 chained from 10:00:30 after the selected row (docs/screenshots/23-add-files-preview.png); In 00:02:00 and Out 00:04:00 on row 1 instantly changed it to Plays 0:02:00, Airs 10:00:30 to 10:02:30 and moved row 2 to 10:02:30 to 10:03:10 (24); dock after OK shows the Source column "[0:02:00 to 0:04:00]" and Overlaps on the later rows (25); Edit shows File length, In, Out, "Airs 10:00:30 to 10:02:30 (GMT+1)", and moving Out to 00:05:00 set the length to 00:03:00, Airs to 10:03:30 and showed the orange warning "Overlaps clip-e-purple (10:02:30 to 10:03:10)" (26). rundown.json afterwards is version 2 with inPointMs 120000, outPointMs 240000, fileLengthMs 300000

ABANDON: G16 backend copy of the rundown is outside this plugin brief, not started
