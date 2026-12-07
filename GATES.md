# Gates: EVO TV Playout OBS plugin

Scope: a native OBS plugin that runs the EVO TV channel from a dated, hand-set schedule edited
inside OBS (copy day, copy time range), playing files on the streaming PC, proven on OBS 33.0.3.

- [x] G1: Work sits on a feature branch; no main or dev commits exist in this repo
  CHECK: node tools/check.mjs branch
  EXPECT: OK branch feature/
  EVIDENCE: OK branch feature/obs-playout-plugin (2 commits)

- [x] G2: The plugin DLL builds (RelWithDebInfo) and is newer than every source file
  CHECK: node tools/check.mjs built
  EXPECT: OK built
  EVIDENCE: OK built

- [x] G3: Rundown unit tests pass (copy day, copy range, chain, overlaps, itemAt, JSON round trip, time zone)
  CHECK: node tools/check.mjs unit
  EXPECT: /OK unit \d+ passed, 0 failed/
  EVIDENCE: OK unit 185 passed, 0 failed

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
  EVIDENCE: OK 8 takes, worst 17 ms late (portable OBS 33.0.3, tools/live-test.mjs main)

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
  EVIDENCE: OK resume: restart 3.9 s into a 40 s file resumed with diff -224 ms. Automation off then on was NOT walked in the UI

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
  EVIDENCE: PARTIAL. Walked by hand with windows-mcp in OBS 33.0.3, screenshots in docs/screenshots: dock opens, table shows states (Aired, File missing, Overlaps, Next, Set length), Copy day replaced onto the next day and shown, automation on resumed a live block, Settings dialog. NOT walked: Add files dialog (native picker), Add live block, Edit, Delete, Chain, Copy time range, Clear day, drag and drop. Copy range is covered by unit tests only

- [ ] G14: Install script puts the plugin where OBS 32 and 33 load it, and a fresh OBS start shows the dock
  EVIDENCE: PARTIAL. tools/install.ps1 -Target verified to place dll and data in a temp folder and a portable OBS loads it. The default C:\ProgramData path was NOT exercised (brief forbade it in testing)

- [ ] G15: Operator guide (README), handover, work log, inbox and project memory written
  EVIDENCE: PARTIAL. README, work log and inbox written. Project memory and a dated handover were NOT written by this agent

- [ ] G16: Backend keeps the copy of the rundown for the TV guide (endpoint + guide), on a branch with a PR
  EVIDENCE: ABANDON: G16 backend copy of the rundown is outside this build brief (plugin only), not started
