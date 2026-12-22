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
  EVIDENCE: OK unit 606 passed, 0 failed after the Phase 2 groundwork review (54 new in testSync); before it 552 (was 218; 300 new for week, month, repeat until, summaries in three zones and DST; 34 more in the 8 December review: copy previews, 6000 item scale)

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
  EVIDENCE: - [x] G35: The contract copy in docs/PLAYOUT-API.md is the shared contract, unchanged
  CHECK: node tools/check.mjs contract
  EXPECT: /OK contract identical to the shared copy/
  EVIDENCE: OK contract identical to the shared copy (the plugin follows it; nothing in it was edited)

- [x] G36: Payload builder, window, UTC, no paths, splitting, XMLTV writer, settings migration from v0.1.0, retry and reply decisions are unit tested
  CHECK: node tools/check.mjs publish
  EXPECT: /OK publish \d+ passed, 0 failed/
  EVIDENCE: OK publish 147 passed, 0 failed after the 8 December review (11 new: updatedAt and generatedAt in the payload); before it 136 (Lagos, New York DST window, 12001 items give 3 requests of at most 5000, 70 days give 62 + 8, escaping of & < > quotes, zone offsets +0100 -0500 -0400 +0530, v0.1.0 file migrated with the same secret, key never in the saved file, 401 403 422 never retried, 503 retried at 2 5 15 60 120 s, Retry-After honoured and capped). Proven both ways: with decideRetry made to retry everything the check printed FAIL lines, restored it printed OK.

- [x] G37: Live in the portable OBS 33.0.3 against tools/mock-site.mjs: the window is stored, a deleted item reaches the site, a revoked key shows the refusal in the dock, 503 503 then success shows the backoff, now airing and off air arrive, no path, scene or key leaves the PC
  CHECK: node tools/check.mjs publish-live
  EXPECT: /OK publish-live window 14 d/
  EVIDENCE: OK publish-live window 14 d, 3 stored, edit reached the site, 401 after revoke, retry 503 503 200 at 2.0 s and 5.0 s, off air sent, no path or key leaked. Dock screenshots docs/screenshots/60 (Last sent 02:34, OK, XMLTV saved), 62 (Test connection: Connected to Mock Channel as Studio PC), 63 and 65 ("Not sent at 02:35: Refused (HTTP 401): That playout key is missing, unknown or revoked."). Proven both ways with doctored copies of the mock log (a ".mp4" in a title, the 401 removed, the off air message removed: each printed FAIL). Found while proving: no "streaming stopped" event reaches the plugin at OBS exit, so the exit hook sends off air itself. RE-RUN after the 8 December review fixes on the rebuilt DLL: OK publish-live (3 stored, edit reached the site, 401 after revoke, 503 503 200 at 2.0 s and 5.0 s, off air sent, no path or key leaked; Test connection pressed in the UI: "Connected to Mock Channel as Studio PC", docs/screenshots/70).

- [x] G38: A v0.1.0 settings file keeps working: migrated to one legacy destination, the old endpoint and the old body, no schedule sent, old file kept
  CHECK: node tools/check.mjs publish-legacy
  EXPECT: /OK publish-legacy/
  EVIDENCE: OK publish-legacy 2 reports to the old endpoint with the v0.1.0 body, settings migrated, old file kept (OBS log: "settings from v0.1.0 migrated"; body fields durationMin, live, startedAt, streamId, subtitle, title; Authorization with the old secret accepted). The earlier gates still pass on the new build: takes, black, live, nowairing, secret (the secret check now reads destinations[].keyDpapi), inout. Re-run on the rebuilt DLL after the review: OK publish-legacy, takes (11, worst 14 ms late), black, live, inout, nowairing, secret, resume.

- [x] G39: XMLTV file: well formed, times with the zone offset, the same programmes and times the site stored
  CHECK: node tools/check.mjs xmltv
  EXPECT: /OK xmltv \d+ programmes, well formed/
  EVIDENCE: OK xmltv (re-run 8 December on the rebuilt DLL: 4 programmes; the check now compares whole seconds, XMLTV has no milliseconds) 2 programmes, well formed, times with zone offset, same programmes and times as the site stored (the file read by System.Xml with no DTD resolution; a mid run copy with 5 programmes, title Tom &amp; Jerry &lt;S1&gt; &quot;quoted&quot;, is _test/xmltv-midrun-escaping.xml.txt)

- [x] G40: Version 0.2.0 packaged as a NEW revision, Revision 1 untouched
  CHECK: node tools/check.mjs package guide installer
  EXPECT: /OK package \d+ bytes/
  EVIDENCE: OK package 39220648 bytes 1A1200A674E18701F29390B67AAD46ABFF1C71F4ED71B07531FFCC67C286789A (rebuilt after the review with node tools/package.mjs --rebuild --revision 2; Revision 2 was never sent; release/EVO TV Playout 7 December 2026/Revision 2, 8 December 2026/EVO TV Playout.zip; Revision 1 untouched, 39,125,378 bytes, SHA-256 0A1EB140650472B5843298E6F29E155A6DC53DB7D13192F5137B091505D1D560 before and after). The guide, the wizard's last page and the README now say where the key is made (EVO TV admin, Streams > Playout keys). OK guide standalone, OK installer (install, upgrade, uninstall in a fake OBS folder).

ABANDON: G16 backend copy of the rundown is outside this build brief (plugin only), not started

- [x] G17: In and out points per file item: JSON v1 loads, v2 round trips, offset math, resume with an in point, out earlier than the slot end, copy carries them; on air the picture starts at the in point and the item stops at its out point
  CHECK: node tools/check.mjs unit inout
  EXPECT: /OK inout \d+ takes with an in point, \d+ held at it/
  EVIDENCE: OK unit 218 passed, 0 failed (26 new checks in testInOut). live-test main with two in-point items: "preroll at in point time=100033 in=100000" and "time=200033 in=200000" (33 ms past the in point, one frame), takes 0 ms and 2 ms late, OK inout 2 takes with an in point, 2 held at it. Recording rec.flv read frame by frame (docs/screenshots/22-recording-in-out-points.png): the cut from Clip F shows the burnt-in timecode 01:40.933 and plays 01:40 to 01:58.9 (in 100 s, out 120 s); the second item shows 03:20.9 to 03:26.9 then the grey filler (in 200 s, out 208 s, slot 15 s, picture stops at its out point). live-test resume with in 60 s: "take offset=3980 in=60000", "resume target=66733 actual=66433 diff=-300" (restart lands at in plus time into the slot). No black frames across any of it

- [x] G18: Add files shows a live air-time preview (file length, editable In and Out, plays, "Airs HH:MM:SS to HH:MM:SS" chained from the chosen start) and Edit shows In and Out, a live Airs line and an overlap warning
  EVIDENCE: Walked in portable OBS 33.0.3 with windows-mcp: two files picked through the native picker, rows show 0:05:00 and 0:00:40 chained from 10:00:30 after the selected row (docs/screenshots/23-add-files-preview.png); In 00:02:00 and Out 00:04:00 on row 1 instantly changed it to Plays 0:02:00, Airs 10:00:30 to 10:02:30 and moved row 2 to 10:02:30 to 10:03:10 (24); dock after OK shows the Source column "[0:02:00 to 0:04:00]" and Overlaps on the later rows (25); Edit shows File length, In, Out, "Airs 10:00:30 to 10:02:30 (GMT+1)", and moving Out to 00:05:00 set the length to 00:03:00, Airs to 10:03:30 and showed the orange warning "Overlaps clip-e-purple (10:02:30 to 10:03:10)" (26). rundown.json afterwards is version 2 with inPointMs 120000, outPointMs 240000, fileLengthMs 300000

- [x] G19: Plan ahead: Copy week, Copy month (same dates, same weekdays, skipped days listed), Repeat until on Copy day and Copy time range, one change signal per batch, DST and month ends
  CHECK: node tools/check.mjs planning
  EXPECT: /OK planning/
  EVIDENCE: OK planning week, month, repeat until, DST and month ends in 3 zones (unit 518 passed, 0 failed: Africa/Lagos, UTC, America/New_York plus a DST group for the 14 March and 7 November 2027 changes, 2027 February without a 29th to 31st, leap year 2028, 5th weekday skipped, Replace window limits, one `changed` signal per batch). Dialogs walked in portable OBS 33.0.3: docs/screenshots 30 (Copy week), 31 and 32 (Copy month, same dates and same weekdays, skipped days listed), 33 (Copy day, Repeat until)

- [x] G20: Calendar: Month and Week tabs, item count, first start and last end, gaps over a threshold, overlap and missing-file warnings, click a day opens it in the day list, previous and next, today by fill, no grid lines
  CHECK: node tools/check.mjs unit ui-rules
  EXPECT: /OK unit \d+ passed, 0 failed/
  EVIDENCE: unit tests cover itemsInRange and summarize (gaps, threshold "at least", overlap, no length, half open range). Walked by hand in portable OBS 33.0.3 on 8 December: docs/screenshots 44 (month: item count, first start to last end, orange dots for gaps and overlap, red dot for the missing file on the 11th, today as a solid filled cell, no lines), 47 (week: one row per day with count, times, "2 gap(s), longest 5h30", "overlap", "1 file(s) missing", "Nothing scheduled"), 46 (clicking the 11th in the week opens it in the day list, which shows "File missing"). Screenshots 28 and 29 are the first, narrower layout. Review of 8 December: Previous and Next month and week, Today, the gap threshold box (600 min removed the dots) and a click on a day were all PRESSED in the final layout, docs/screenshots 48 to 53; a 6000 item rundown builds in 72 ms and ten month grids refresh in 13 ms (unit scale test)

- [x] G21: Recovery, a stream stopped for 2 minutes mid item and started again: the program kept following the clock
  CHECK: node tools/check.mjs recovery-stop
  EXPECT: /OK recovery stop/
  EVIDENCE: OK recovery stop program was at 60.8 s, came back at 184.2 s (clock 184.8 s, off -0.63 s), jumped 123.4 s over the outage. Stop and Start streaming pressed through obs-websocket of the portable OBS, program recorded by a local ffmpeg RTMP listener, file position found by matching the recorded frame against the 25 minute timecode clip (PSNR). Frames: docs/screenshots 35 and 36

- [x] G22: Recovery, OBS killed mid item (taskkill /F), started again 2 minutes later WITHOUT --startstreaming: it resumes at the clock and streams by itself
  CHECK: node tools/check.mjs recovery-crash
  EXPECT: /OK recovery crash/
  EVIDENCE: OK recovery crash program was at 60.2 s, came back at 185.8 s (clock 186.2 s, off -0.47 s), jumped 125.6 s over the outage. Log: "the last session ended while streaming (no clean stop)", "restarting the stream after an unclean stop (try 1)", "streaming started", "resume ... diff=124". The negative case was proven by swapping the first frame for the last frame of stream 1: the check fails with "first frame after the outage is at 180.8 s, the clock says 184.8 s". Frames: docs/screenshots 37 and 38

- [x] G23: "Open OBS when Windows starts": per-user Startup shortcut, no admin rights, proven without touching the real Startup folder
  CHECK: node tools/check.mjs startup
  EXPECT: /OK startup/
  EVIDENCE: OK startup: dry run described (target obs64.exe of the portable OBS, arguments "--startstreaming --disable-shutdown-check", working folder its bin4bit), temp write read back from the .lnk bytes, removal works, real Startup folder untouched. Settings dialog walked: docs/screenshots 34. The real Startup folder was never written on this PC

- [x] G24: PC clock check: warns when the PC is more than 2 s off the Date header of the EVO TV address, skips quietly with no address, never sets the clock
  CHECK: node tools/check.mjs clock
  EXPECT: /OK clock/
  EVIDENCE: OK clock: -13 ms not flagged, -7058 ms flagged, empty address skipped quietly, system clock never written. The warning line "PC clock is 7 s off. Turn on Set time automatically in Windows." is in the dock, docs/screenshots 27. Source check proven both ways (a planted SetSystemTime makes it fail)

- [x] G25: Studio Mode: a cold start, a second file on the other player, a live block, the return, a swap of the scene collection and "select the playout scene in the preview" all give the right picture, with no black frames
  CHECK: node tools/check.mjs studio
  EXPECT: /OK studio/
  EVIDENCE: tools/studio-test.mjs 16 of 16 steps passed (preview moved off the playout scene three times, program follows the schedule, pixel colours blue / purple / yellow / blue / blue at the scheduled moments, blackdetect clean after the first 3 s apart from the 0.6 s OBS blanks while swapping a collection). Before the fix, measured on the same schedule with the code of commit 9e2e7f5: black for 46 to 47 s at a cold start and black for 61 s after a Transition with the playout scene in the preview. Frames: docs/screenshots 39 to 43. Root cause and consequences: README "Known limits"


- [x] G26: obs-websocket is used only by test tools, only in the portable OBS config, with a random password, and is off again afterwards; nothing shipped mentions it
  CHECK: node tools/check.mjs websocket-off
  EXPECT: OK websocket-off
  EVIDENCE: OK websocket-off. Review of 8 December found it ON with NO password in the portable config (port 4455), switched it off, and put the switching in tools/portable-ws.mjs (password on, off at the end, on exit and on Ctrl+C). The check fails while it is on and fails if src, data, install script or the operator part of the README mention it

- [x] G27: Crash restart cannot loop: after 3 restarts in a row that did not stay up 10 minutes the plugin stops restarting and says so; a stopped stream, a setting off and automation off never restart
  CHECK: node tools/check.mjs streak
  EXPECT: /OK streak/
  EVIDENCE: OK streak (tools/small-tests.mjs streak, 4 OBS runs): streak 2 tried (restart 3 in a row), streak 3 refused ("not restarting the stream: 3 restarts in a row did not stay up for 10 minutes", non-modal message box, OBS closed cleanly with it open), setting off silent, automation off "not restarting the stream: automation is off". recovery-crash re-run after the change: OK, back at the clock within 0.6 s

- [x] G28: Startup shortcut: only while the setting is ticked, removed when unticked, per user, no admin, --disable-shutdown-check documented, --startstreaming only while automation is on
  CHECK: node tools/check.mjs startup
  EXPECT: /OK startup/
  EVIDENCE: OK startup incl. run 4 (automation off, arguments "--disable-shutdown-check" only). Settings dialog pressed in portable OBS 33.0.3 with EVOTV_STARTUP_DIR redirected: ticking wrote the .lnk in _test/startup-temp (read back: has --disable-shutdown-check, no --startstreaming with automation off), unticking removed it, the real Startup folder has no EVO TV file. Dialog help text and README now explain the flag

- [x] G29: Copy day, range, week and month count what they will do before writing (nothing changed by the count) and ask for confirmation when they remove items or write 100 or more
  CHECK: node tools/check.mjs unit
  EXPECT: /OK unit \d+ passed, 0 failed/
  EVIDENCE: unit tests for CopyPreview (counts equal the real copy, no signal, nothing written). Pressed in portable OBS: Copy week Replace over 4 weeks showed "This writes 108 item(s) on 24 day(s), over 4 week(s). Replace removes 112 item(s) ... There is no undo. Continue?" (docs/screenshots/54); No changed nothing

- [x] G30: In and Out: In at or past the end of the file and Out before In are refused in Edit and Add files; the file length is read again in Edit and measured once per take on air
  EVIDENCE: Edit with In 00:00:31 on a 30 s file: orange hint and OK refused (docs/screenshots/55). Edit no longer rewrites a slot the operator set longer than the file (found while pressing it: opening Edit on an item with no stored length shortened its 1 h slot to the file length). Engine log "file length learned" / "file length differs" seen live (studio-extra log). live-test main (11 takes, worst 26 ms late, 2 held at the in point), resume and no black frames re-run after the changes: OK

- [x] G31: Studio Mode: switched on while automation runs, T-bar, and an operator who turns automation off
  CHECK: node tools/check.mjs studio-extra
  EXPECT: /OK studio-extra/
  EVIDENCE: OK studio-extra 11 steps (websocket): Studio Mode on while automation runs keeps the playout scene on program and parks the preview, T-bar halfway and back changes nothing, selecting the playout scene in the preview is moved away, no black frames. Pressed in the UI: automation on + Studio Mode: preview stays on Test Live (docs/screenshots/56); automation off: selecting the playout scene in the preview is left alone (57). NOT proven: a real mouse drag of the T-bar (a full pull through obs-websocket left program unchanged)

- [x] G32: One zip holds Setup, Install guide, Read me first (five lines) and the Manual install folder; the dll and Setup in it are the ones just built
  CHECK: node tools/check.mjs package
  EXPECT: /OK package \d+ bytes/
  EVIDENCE: OK package 39125378 bytes 0A1EB140650472B5843298E6F29E155A6DC53DB7D13192F5137B091505D1D560 (rebuilt after the 8 December package review; the check now also fails on any user path, owner name or build folder inside the zip, proven: it failed on the first zip because the dll carried the build folder)

- [x] G33: Install guide.html stands alone (no src, href, url() or import leaving the file except plain anchors to obsproject.com and Microsoft), no dash, no border or glow, covers SmartScreen, log, N edition, time zone, uninstall
  CHECK: node tools/check.mjs guide
  EXPECT: OK guide standalone
  EVIDENCE: OK guide standalone; opened over file:// in headless Chrome with a net log: no request to the guide's links or any host it names (only the browser's own update traffic); desktop and 390 px screenshots read

- [x] G34: Setup works against a fake OBS folder: refuses while obs64.exe runs, dry-runs the VC++ step, installs, upgrades, uninstalls, keeps the schedule, leaves no registry entry
  CHECK: node tools/check.mjs installer
  EXPECT: OK installer
  EVIDENCE: OK installer; proven both ways (with a wrong expected dll hash it prints FAIL). Also hand-driven in the portable OBS 33.0.3 copy: loaded line, dock, uninstall keep and delete (docs/screenshots/installer-01 to 16). NOT run: elevated ProgramData install, real VC++ install, Windows N, SmartScreen

ABANDON: G16 backend copy of the rundown is outside this plugin brief, not started

- [x] G41: Phase 2 groundwork: every item carries updatedAt (set on create and every edit, new on a copy, not changed by a measured file length), deletions kept 30 days as tombstones, rundown.json version 3 (1 and 2 load and default to the file time), the payload sends each item's updatedAt and generatedAt is the snapshot time
  CHECK: node tools/check.mjs unit publish
  EXPECT: /OK unit \d+ passed, 0 failed/
  EVIDENCE: OK unit 606 and OK publish 147 (testSync and testUpdatedAt). Proven both ways: with the stamp on update and the bury on remove removed, the unit run printed 5 FAIL lines; restored it printed 0. Found in review: the engine's "file length learned" went through Rundown::update and would have stamped every aired item as edited, so it now uses Rundown::learnFileLength (no stamp). Live: the mock log shows each item with updatedAt, a v2 rundown.json loaded with the file time as updatedAt, generatedAt within 300 ms before the request (check publish-multi)

- [x] G42: Several destinations at once, and the retries: one failing and one hung destination never hold up another, 429 Retry-After is honoured, removing a destination cancels its waiting retry, exit off air costs at most the stated 1.5 s
  CHECK: node tools/check.mjs publish-multi
  EXPECT: /OK publish-multi/
  EVIDENCE: OK publish-multi (tools/publish-multi-test.mjs, portable OBS 33.0.3, three mocks on loopback). A answered 429 twice with Retry-After 4 and was retried 4.0 s later; B failed every schedule with 503 and was retried at 2, 5, 15, 60 s while A stored the schedule at once; "Site B" was removed in the Settings dialog 119 s in, its 120 s retry was due at 208 s and nothing reached B up to 240 s. Exit with a hung third site: first measured 2252 and 2621 ms against 854 ms (1.4 to 1.8 s more), so the wait was lowered from 1.5 s to 1 s and re-measured: 2048 and 1767 ms (0.9 to 1.2 s more); the check fails above 1.5 s more. BUG FOUND AND FIXED by this run: a retry timer remembered the generation it was created in, so after a newer publish or report no retry ever fired again (the old build: the second 429 on A was never retried). Proven both ways: the check fails on the old build's log ("no 429 followed by a successful now-airing on A") and passes on the fixed one. Also fixed: a retry for a switched off destination checked only that it existed; the legacy destination now obeys the https rule too

## Phase 2: media library and two way sync (8 December 2026, owner: "commit and make sure to thoroughly finish up and test")

- [x] G43: Sync unit tests pass (file ids, relative paths, library payload, merge by latest change, ties keep the website, tombstones both ways, outbox, cursor paging, refusals, state round trip)
  CHECK: node tools/check.mjs sync
  EXPECT: /OK sync \d+ passed, 0 failed/
  EVIDENCE: OK sync 188 passed, 0 failed (25 more for the review fixes, proven both ways: 6 FAIL lines on the old code). Before the review: 163 (155 as found; 8 new for the stoppable scan and the state prune, proven both ways: with the stop check and the prune removed the run printed 4 FAIL lines)

- [x] G44: Live against the mock site in the portable OBS 33.0.3: library of 3 files (names and ids only), a plugin programme pushed with its file id, a tombstone sent, website programmes pulled and aired (right file by colour, filler for a missing file, live scene switched)
  CHECK: node tools/check.mjs sync-live
  EXPECT: OK sync-live
  EVIDENCE: OK sync-live library 3 files (ids and names only), plugin programme pushed with its file id, tombstone sent, website programmes pulled within 10 s, Web B aired green (take 2 ms), Web Missing played th

- [x] G45: Nothing the site received holds a path, a drive letter, a user name or the key
  CHECK: node tools/check.mjs sync-privacy
  EXPECT: OK sync-privacy
  EVIDENCE: OK sync-privacy nothing the site received holds a path, a drive letter, a user name or the key; no key in any OBS log or plugin file

- [x] G46: End to end against the REAL evotv.co server code (backend dev c129c55 plus the fix on backend branch fix/playout-library-snapshot, on its local dev Postgres 17 in Docker, never production; the script refuses any non loopback address): key with four scopes, library stored, plugin programme visible in the website's channel schedule, a website programme made through the admin API pulled and aired, an edit on each side wins when later, a deletion each way, an older edit refused and the website copy adopted
  CHECK: node tools/check.mjs sync-real
  EXPECT: OK sync-real
  EVIDENCE: OK sync-real 21 observations against http://127.0.0.1:3060 (2026-12-08T12:22:07.525Z); the website programme aired green (take 2 ms), its live block switched the scene. First run (before the backend fix) held 19 of 21: the website's library read showed the files under a bare folder id with no scenes, a torn read in readLibrary (three reads on three pool connections). Fixed in the backend (one repeatable read transaction), proven by backend test playout-library-snapshot.test.ts failing on the old code and passing on the new; the rerun held 21 of 21. Offline round: a later PC edit beat an earlier website edit, a later website edit beat an earlier PC edit, both sides agree, a PC deletion made with OBS closed reached the website

- [x] G47: Hand walk in the dock and Settings (portable OBS, screenshots): shared folders add and remove, destination switches (Share the media list, Two-way sync) with the scope text from Test connection, dock lines Two-way sync and Media list, "From website" and "Website file, not found on this PC" rows, offline spell shows changes waiting and catches up
  EVIDENCE: walked in the portable OBS 33.0.3 against the mock site, owner's desktop idle, captures of the test OBS windows only (tools/shot-obs.py): docs/screenshots/sync-71-dock-floating.png (line "Two-way sync: Synced 15:29  Media list: 3 file(s) shared"; website file programme on the local clip-b; "Website file, not found on this PC" in orange; live block "Live: Test Live"; rows marked from website), sync-72-settings.png (Shared folders with Add folder and Remove), sync-73-destination.png (Two-way sync on, Share the media list forced on and greyed, Send the schedule greyed), sync-74-test-connection.png ("This key may: schedule, now-airing, library, sync"), sync-75-dock-offline.png ("Two-way sync: Offline, will try again" with the site stopped), sync-76-dock-back-online.png ("Synced 15:31" after it came back). FOUND AND FIXED: the Settings dialog had grown to 1085 px, so OK and Cancel were below a 1080 px screen; the form now scrolls and the buttons stay on screen (remeasured: 1039 px, buttons visible). Folder add and remove by hand not clicked (native folder picker); covered by unit tests of overlap and ids

- [x] G48: Exit is safe while a library scan runs (no thread left inside the plugin when OBS unloads it), and the sync state does not grow without end
  CHECK: node tools/check.mjs exit-scan sync
  EXPECT: OK exit-scan
  EVIDENCE: OK exit-scan OBS closed in the middle of a scan of 12000 files, exit 0 in 672 ms, scan stopped, plugin unloaded, no crash report (log: "library scan started" 1.4 s before "Shutting down", then "library scan stopped at exit", then "unloaded"). Honest note: with the shutdown wait removed (mutation run, log marked MUTATION) OBS also exited 0 with no crash report, because Windows ends the process and its threads right after unloading; the fix is kept as insurance (no work after unload, a part list is never sent), not claimed as a proven crash fix. State prune: unit tests in testStopAndPrune (OK sync 163, proven both ways)

- [x] G49: Every earlier check still passes on the final DLL (unit, publish, contract, dashes, ui-rules, built, obslog)
  CHECK: node tools/check.mjs built unit publish sync contract dashes ui-rules
  EXPECT: OK
  EVIDENCE: exit 0 on the final DLL (after the review fixes, in one run with sync-live, sync-privacy, sync-real, exit-scan, package, guide, installer): OK built | OK unit 606 passed, 0 failed | OK publish 147 passed, 0 failed | OK sync 188 passed, 0 failed | OK contract identical to the shared copy | OK no dashes | OK ui rules | OK loaded in 33.0.3

- [x] G50: Version 0.3.0, README, Install guide, docs/HANDOVER.md, docs/PLAYOUT-API.md (contract copy current), tasks/work-log.md and tasks/inbox.md say what phase 2 does and what is not proven; installer package Revision 3 built and checked
  CHECK: node tools/check.mjs package guide contract
  EXPECT: OK package
  EVIDENCE: OK package 39360202 bytes 5A48DD12788BF360C8E09144987DB0AAFC244CA13630A36A1F9FEDC0B3BD3E17 (rebuilt after the Settings dialog fix; sync-live, sync-privacy, exit-scan rerun on it, sync-real ran on the build before, which differs only in that dialog's layout) | OK guide standalone 198111 bytes | OK installer (OBS-running refusal, VC++ dry run, install, upgrade, uninstall, schedule kept) | OK contract identical to the shared copy. The dll in the zip is byte for byte the one every live check ran on (sha256 977b630483be49cf...). README "Media list and two-way sync", Install guide step 2, HANDOVER "Phase 2", work log row, inbox 13 and 14 written

- [x] G51: A second reviewer (separate agent, fresh eyes) read the phase 2 diff; every real finding fixed or answered
  EVIDENCE: Sonnet reviewer (read-only, owner's standing approval of 7 December 2026) read the plugin diff 56198cd..HEAD and the backend diff c129c55..fix/playout-phase2-followups; 8 findings. Fixed in 4af8863: (1) live block pushed before its scene reached the website was refused for good (push now waits for the media list, a new list clears refusals); (2) refused chunk went one request per change (now halved, splitChunk); (3) failed probe cached as 0 (not cached now); (4) a programme moved out of the window by the website kept airing at its old time (reconcileFullPull), and an edit into the past was never sent (pendingChanges); (5) state could be saved before the schedule (schedule flushed first when changed); (7) a profile folder label sent the user name (now "Shared folder"); (8) unsendable programmes were skipped in silence (now counted in the dock line). (6) clock skew: answered by the dock's existing clock warning against the same destination, documented in README. Backend fixes judged correct, no other torn reader, no other empty-param caller. 25 new unit checks (sync 188), proven both ways (6 FAIL lines on the old code). Live checks rerun on the fixed DLL: sync-live, sync-privacy, sync-real 21 of 21, exit-scan all OK

- [x] G52: Pushed to feature/two-way-sync and a PR to dev opened; merge and release only on the owner's word
  EVIDENCE: owner, 8 December 2026: "Finish up all you need to do" (after being asked to push and open PRs). Plugin PR https://github.com/Layott/evotv-obs-playout/pull/4 (feature/two-way-sync to dev); website PR https://github.com/Layott/evo-tv/pull/305 (fix/playout-phase2-followups to dev), to ship first. Nothing merged

- [x] G53: https works inside OBS: the plugin carries Qt's Schannel TLS backend and a real https request to api.evotv.co comes back
  CHECK: node tools/check.mjs https
  EXPECT: OK https
  EVIDENCE: OK https backend schannel, clock check offset=-1278 ms rtt=956 ms against https://api.evotv.co. Proven both ways: with the qt-plugins folder removed from the portable OBS the same run logged "tls backends= active= supports=0" and "clock check: no Date header (TLS initialization failed)", the owner's exact error. Every earlier test ran over plain http to a local server, which is how this was missed. Package Revision 4 (v0.3.1) 39531822 bytes 2DA98E340A4A014BE54164029CD8B7E140D3838DC9E8BBC3334A947B660F0F85, requires data/qt-plugins/tls/qschannelbackend.dll

## Install update button, v0.4.0 (8 December 2026, owner: "build the Install update button exactly per inbox row 16")

Scope: the plugin checks GitHub's latest release at OBS start and every 24 h; the dock offers "Update x.y.z available" with an Install update button (never automatic); pressing it downloads the zip, checks SHA-256 against GitHub's asset digest, refuses while streaming, and a small helper waits for OBS to close, runs the Setup silently for the same OBS folder and reopens OBS with the schedule and key kept. Proven with a local fake release feed in the portable OBS 33.0.3.

- [x] G54: Work is on feature/install-update-button (cut from dev after v0.3.1 shipped), never on dev or main
  CHECK: git rev-parse --abbrev-ref HEAD
  EXPECT: feature/install-update-button
  EVIDENCE: feature/install-update-button

- [x] G55: The update rules are unit tested, proven both ways: feed parse (tag, the zip asset by name, "sha256:" digest of 64 hex, drafts and prereleases ignored, a missing or malformed digest refused), version compare, a test feed only on a loopback address, download address rules, the install target from the plugin's own path (standard ProgramData install or an OBS folder), the Setup arguments (/CURRENTUSER only for a per user install, /OBSDIR only for an OBS folder), relaunch arguments without --startstreaming, the helper's result file
  CHECK: node tools/check.mjs update-unit
  EXPECT: /OK update-unit \d+ passed, 0 failed/
  EVIDENCE: OK update-unit 107 passed, 0 failed

- [x] G56: The helper (evotv-playout-updater.exe) is a separate small exe that needs no VC++ runtime DLL, ships in the plugin's data folder (Setup and the manual install), and is copied to a temp folder before it runs (Setup replaces the original)
  CHECK: node tools/check.mjs update-helper
  EXPECT: OK update-helper
  EVIDENCE: OK update-helper 214528 bytes, imports SHELL32.dll bcrypt.dll KERNEL32.dll (no runtime DLL); OK helper-selftest 26 passed, 0 failed

- [x] G57: At OBS start the plugin asks the release feed and logs the answer, and asks again on its timer (24 h; the test shortens it only for a loopback feed)
  CHECK: node tools/check.mjs update-e2e
  EXPECT: OK update-e2e
  EVIDENCE: OK update-e2e 25 observations (2026-12-08T20:16:19.455Z): old-installed, old-loaded, old-schedule-and-key, check-at-start, check-repeats-on-timer, dock-offers-update, nothing-downloaded-before-press, 

- [x] G58: The dock shows "Update 0.4.1 available" with an Install update button; nothing is downloaded before the button is pressed (the feed's log has no asset request until then); screenshot of the dock
  EVIDENCE: update-e2e 2026-12-08T20:16:19Z: dock-offers-update (UI Automation read "Text Update 0.4.1 available / Button Install update" in the dock), nothing-downloaded-before-press (2 feed requests, 0 downloads before the press). Screenshot docs/screenshots/update-81-available.png (the dock, line and button under the status). The dock must be open (Docks > EVO TV Playout): a plugin's dock starts hidden in OBS 33

- [x] G59: Refused while streaming: with OBS streaming to a local RTMP listener, Install update says to stop streaming first, downloads nothing, OBS keeps streaming
  EVIDENCE: update-e2e: refused-while-streaming: OBS streaming to a local ffmpeg RTMP listener (started through obs-websocket of the test copy), Install update pressed: log "update refused while streaming (on press)", box "Stop streaming first.", 0 downloads, still streaming afterwards. Screenshot docs/screenshots/update-82-refused-streaming.png. Recording is refused the same way (code path shared, not driven by the test)

- [x] G60: A wrong digest is refused: the feed publishes a wrong SHA-256, the download is thrown away with a message that names the mismatch, OBS is not closed, the installed DLL is unchanged and Setup never ran
  EVIDENCE: update-e2e: wrong-digest-refused: feed published sha256 0000...; the zip came through the fake GitHub's 302 redirect, log "update checksum mismatch: got sha256 <real>, GitHub says 0000...", dock (orange) "Update 0.4.1 not installed: the download does not match the SHA-256 that GitHub publishes for it, so it was thrown away", OBS still open, installed dll unchanged, zip deleted, no setup.log. Screenshot docs/screenshots/update-83-wrong-digest.png

- [x] G61: The update installs: the dock says OBS will close, update and reopen; OBS closes, the helper waits for obs64.exe to exit, runs Setup silently for the same portable OBS folder, OBS reopens with the same arguments; the new log says loaded version 0.4.1 and the update result; installed DLL is byte for byte the 0.4.1 build; schedule (rundown items) and the destination key (encrypted blob and last 4) are the same as before; the uninstall entry says 0.4.1
  EVIDENCE: update-e2e 25/25: verified-and-asks (sha256 matches, Setup file version 0.4.1.0, question says OBS will close, the update installs and OBS opens again, schedule, settings and playout keys kept; docs/screenshots/update-84-confirm.png), per-user-target ("OBS folder ...\_test\update obs, per user"), obs-closed-by-plugin (exit code 0 within a second), paths-with-spaces (/OBSDIR and /LOG quoted whole, both folders hold a space), helper-ran-setup ("Setup sha256 checked again", "Setup exit code 0", "reopened OBS"), obs-reopened-on-new-version ("--portable --multi --disable-shutdown-check", loaded version 0.4.1), dock-says-updated ("update result: Updated to 0.4.1", then "up to date (running 0.4.1, latest 0.4.1)"), dock-shows-updated (docs/screenshots/update-85-updated.png), new-dll-installed (installed dll = the 0.4.1 build), uninstall-entry-new-version (DisplayVersion 0.4.1, per user), schedule-and-key-kept (rundown ids and encrypted key identical, "1 with a readable key"), download-cleaned-after-update, key-never-logged, uninstalled-after

- [x] G62: https on the final DLL (owner: every release): the clock check against https://api.evotv.co and the update check against the real https://api.github.com both answer inside the portable OBS
  CHECK: node tools/check.mjs https
  EXPECT: OK https
  EVIDENCE: OK https backend schannel, clock check offset=-1296 ms rtt=1124 ms against https://api.evotv.co; GitHub release feed: up to date (running 0.4.0, latest 0.3.1)

- [x] G63: Every earlier check still passes on the final DLL
  CHECK: node tools/check.mjs built unit publish sync contract dashes ui-rules
  EXPECT: OK
  EVIDENCE: OK no dashes | OK ui rules

- [x] G64: Version 0.4.0 (a new button is a minor release, R89) with CHANGELOG.md, README, Install guide, docs/HANDOVER.md, tasks/work-log.md and tasks/inbox.md row 16 saying what the button does and what is not proven; package Revision 5 built and checked (not released)
  CHECK: node tools/check.mjs package guide installer
  EXPECT: OK package
  EVIDENCE: OK guide standalone 199262 bytes | OK installer: OBS-running refusal, VC++ dry run, install, upgrade, uninstall, schedule kept

- [x] G65: A second reviewer (separate Sonnet agent, owner's standing approval of 7 December 2026) read the diff; every real finding fixed or answered
  EVIDENCE: Sonnet reviewer (read only) on the full diff: 9 findings, none high. Fixed: stuck Closing state (30 s notice, button closes OBS again, 10.5 min fresh start), Setup re-hashed from disk and by the helper under a write/delete lock right before it runs (--setup-sha256), plain text dialogs, helper waits correctly on access denied and never opens a second OBS, Confirming state (no check or second helper while the question is open), tar 60 s limit, write failures and a 2 MB feed cap, spaces in the e2e paths. Answered: the loopback test feed stays in release builds so the e2e proves the dll that ships. Beyond the review, the e2e found and fixed two real bugs: a relative dll path in portable OBS (wrong target, would have asked for admin) and a deadlock (the helper inherited OBS's handles incl. obs-websocket's socket, OBS could not exit while the helper waited); both have tests (unit + update-helper check + e2e timing)

- [x] G66: Pushed, PR to dev opened; nothing merged or released; the owner is asked before shipping
  EVIDENCE: commit a832e55 pushed to feature/install-update-button; PR https://github.com/Layott/evotv-obs-playout/pull/9 (feature/install-update-button to dev). Nothing merged, no v0.4.0 tag or release; the owner is asked before shipping

- [ ] G67: A standard install made by Setup with admin rights (ProgramData) updates too: Setup asks Windows for permission (UAC) and the helper waits for it
  EVIDENCE: pending

ABANDON: G67 the Windows permission prompt (UAC) of an all users install needs a person to press Yes; not driven by a test. The code path is the same Setup with /ALLUSERS (Inno elevates itself, the helper waits for it); owner to confirm on the office PC with the first update after v0.4.0

- [x] G68: The dock opened once is there again after OBS restarts (inbox 20)
  CHECK: node tools/check.mjs restart
  EXPECT: OK restart
  EVIDENCE: restart-test.mjs: dock PASS on 0.4.1, FAIL on the 0.4.0 dll; a clean Setup install kept it too (docs/screenshots/restart-91-dock-after-restart.png)

- [x] G69: A file missing or unreadable when OBS starts, the filler and a late shared folder recover without a restart or re-adding (inbox 17, 18)
  CHECK: node tools/check.mjs restart
  EXPECT: OK restart
  EVIDENCE: late, shared, broken, filler PASS on 0.4.1, all FAIL on 0.4.0

- [x] G70: A length not read at add time is read later and the item airs; the day list follows midnight and shows the programme carried over (inbox 18, 19)
  CHECK: node tools/check.mjs unit restart
  EXPECT: OK unit
  EVIDENCE: unit 622 (fillLength, dayView, followDay each broken on purpose and failed); restart 'length' PASS, FAIL on 0.4.0. Midnight by unit test only

- [x] G71: Every earlier automated check passes on the final dll
  CHECK: node tools/check.mjs built unit publish sync contract dashes ui-rules websocket-off
  EXPECT: OK
  EVIDENCE: also takes black live nowairing secret resume publish-legacy sync-live sync-privacy https; publish-multi NOT run (needs a destination removed by hand, publisher code unchanged)

- [x] G72: Package Revision 6 built; clean install, load and uninstall on a fresh portable OBS copy
  CHECK: node tools/check.mjs package guide installer
  EXPECT: OK package
  EVIDENCE: 39766604 bytes, SHA-256 FD12B2A2...26B5; fresh copy: Setup exit 0, loaded version 0.4.1, uninstall removed dll and entry

- [x] G73: Update from the released 0.4.0 to 0.4.1 through the Install update button (fake local feed)
  CHECK: node tools/check.mjs update-e2e
  EXPECT: OK update-e2e
  EVIDENCE: 25 of 25, old side installed by the Revision 5 Setup

- [x] G74: A late file that is still being written leaves the filler on air and plays once whole (review of PR 12)
  CHECK: node tools/check.mjs restart
  EXPECT: OK restart
  EVIDENCE: restart-test.mjs 'waiting' PASS on the final dll, FAIL on the Revision 6 dll (player on air, state ENDED, black)

- [x] G75: Package Revision 7 built from the final dll, installed, and updated to from the released 0.4.0
  CHECK: node tools/check.mjs package installer update-e2e
  EXPECT: OK update-e2e
  EVIDENCE: 39770792 bytes, SHA-256 D1796948...9FBA; dll 152A5B27 in the zip and in build_x64; update-e2e 25 of 25

- [x] G76: The item on air is never shown with a problem word; a fallback to the filler is said plainly (inbox 19)
  CHECK: node tools/check.mjs unit
  EXPECT: OK unit
  EVIDENCE: unit 640; five breaks of the rule each failed one check

- [x] G77: Package Revision 8 built from the final dll, installed, and updated to from the released 0.4.0
  CHECK: node tools/check.mjs package installer update-e2e
  EXPECT: OK update-e2e
  EVIDENCE: 39771392 bytes, SHA-256 83A8834F...BA14; dll 02BEA248 in the zip and in build_x64; update-e2e 25 of 25
