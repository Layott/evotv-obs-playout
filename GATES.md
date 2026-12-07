# Gates: EVO TV Playout OBS plugin

Scope: a native OBS plugin that runs the EVO TV channel from a dated, hand-set schedule edited
inside OBS (copy day, copy time range), playing files on the streaming PC, proven on OBS 33.0.3.

- [ ] G1: Work sits on a feature branch; no main or dev commits exist in this repo
  CHECK: node tools/check.mjs branch
  EXPECT: OK branch feature/
  EVIDENCE: pending

- [ ] G2: The plugin DLL builds (RelWithDebInfo) and is newer than every source file
  CHECK: node tools/check.mjs built
  EXPECT: OK built
  EVIDENCE: pending

- [ ] G3: Rundown unit tests pass (copy day, copy range, chain, overlaps, itemAt, JSON round trip, time zone)
  CHECK: node tools/check.mjs unit
  EXPECT: /OK unit \d+ passed, 0 failed/
  EVIDENCE: pending

- [ ] G4: No em or en dash anywhere in the repo's own files
  CHECK: node tools/check.mjs dashes
  EXPECT: OK no dashes
  EVIDENCE: pending

- [ ] G5: OBS 33.0.3 loads the plugin with no module failure
  CHECK: node tools/check.mjs obslog
  EXPECT: OK loaded in 33.0.3
  EVIDENCE: pending

- [ ] G6: Scheduled items go on air at their fixed times: every take in the log is within 150 ms of schedule
  CHECK: node tools/check.mjs takes
  EXPECT: /OK \d+ takes, worst \d+ ms late/
  EVIDENCE: pending

- [ ] G7: The recorded program output has no black frames across cuts, gaps (filler) and live switches
  CHECK: node tools/check.mjs black
  EXPECT: OK no black frames
  EVIDENCE: pending

- [ ] G8: A live item switches the program scene to its scene and back to the playout scene at its end
  CHECK: node tools/check.mjs live
  EXPECT: OK live switch and return
  EVIDENCE: pending

- [ ] G9: Turning automation off and on mid-item resumes the right file at the right point (within 1 s)
  CHECK: node tools/check.mjs resume
  EXPECT: OK resume
  EVIDENCE: pending

- [ ] G10: Every on-air change posts to now-airing with the bearer secret, streamId and title
  CHECK: node tools/check.mjs nowairing
  EXPECT: OK now-airing
  EVIDENCE: pending

- [ ] G11: The playout secret is stored encrypted (DPAPI), never in plain text in the config
  CHECK: node tools/check.mjs secret
  EXPECT: OK secret not in plaintext
  EVIDENCE: pending

- [ ] G12: UI follows the design law: no table grid lines, no stylesheet borders or glow, no emoji
  CHECK: node tools/check.mjs ui-rules
  EXPECT: OK ui rules
  EVIDENCE: pending

- [ ] G13: Dock walked by hand in OBS 33.0.3: add files (lengths read), add live block, edit, delete, chain, copy day, copy range, clear day, settings; screenshots saved
  EVIDENCE: pending

- [ ] G14: Install script puts the plugin where OBS 32 and 33 load it, and a fresh OBS start shows the dock
  EVIDENCE: pending

- [ ] G15: Operator guide (README), handover, work log, inbox and project memory written
  EVIDENCE: pending

- [ ] G16: Backend keeps the copy of the rundown for the TV guide (endpoint + guide), on a branch with a PR
  EVIDENCE: pending
