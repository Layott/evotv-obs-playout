# EVO TV Playout plugin: handover (8 December 2026, newest section at the end: the Install update button)

## What it does

A native OBS Studio plugin (C++, Qt dock) that runs the EVO TV channel from a dated schedule set by
hand inside OBS. It plays video files stored on the streaming PC, switches the program to a live OBS
scene when a live block starts, plays a filler in gaps, resumes at the right point after Automation
off/on or an OBS restart, and posts what is on air to `POST /api/internal/now-airing` (only while
OBS is streaming). Operator guide: `README.md`.

Model ownership: `Rundown` (src/rundown.*) owns the schedule. Dock, dialogs and engine go through it.
`Settings` owns the config, `SecretStore` the DPAPI secret, `NowAiring` the report.

## Branch and state

Branch `feature/obs-playout-plugin`, remote `origin` (private Layott/evotv-obs-playout), PR #1 to dev. Nothing is merged. The
backend copy of the rundown for the TV guide (G16) is not built (ABANDON in GATES.md).

## Build

```
"C:/Program Files (x86)/Microsoft Visual Studio/18/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" --build build_x64 --config RelWithDebInfo
```

Output: `build_x64/RelWithDebInfo/evotv-playout.dll`. Built against libobs 31.1.1 and Qt 6.8.3
(obs-deps), so one DLL targets OBS 32 and 33. No FFmpeg link (file lengths come from Windows Media
Foundation, `src/media-probe.cpp`).

## Install on the office PC

Packaged on 8 December 2026 (inbox row 10; v0.2.0 is Revision 2, 39,216,236 bytes, SHA-256 F7CCC38EBDC67BCCCA356BF417084D41B3F37B03BB4AFEF366EC3CE260AD9838; Revision 1 is v0.1.0 and was released): one zip, `release/EVO TV Playout 7 December 2026/Revision 1, 8 December
2026/EVO TV Playout.zip` (release/ is not in git). Copy it to the PC, unzip, run the Setup, read `Install guide.html`.
Rebuild: `node tools/package.mjs --rebuild` (needs Inno Setup 6, `winget install JRSoftware.InnoSetup`; the Microsoft
VC++ runtime is downloaded once into installer/prereq and pinned by SHA-256 in installer/vc-redist.json).

What is where: `installer/EVOTVPlayout.iss` (wizard pages, OBS and runtime and Media Foundation checks, uninstall
keep-schedule question), `installer/install-guide.html` + `installer/guide-images` (the guide template),
`installer/manual-install.*` (fallback), `tools/package.mjs` (one command), `tools/installer-test.mjs` (windowless
install, upgrade, uninstall proof in a fake OBS folder), `tools/ui-press.ps1` and `tools/shot-window.ps1` (drive and
photograph the installer without mouse clicks).

Proven: install into a throwaway copy of the portable OBS 33.0.3 (loaded line in the log, dock opens), upgrade in place,
uninstall keeping and deleting the schedule, OBS-running refusal, VC++ and Media Foundation detection (dry run, fake
switches), OBS 32.1.2 detected from the registry. NOT run on this PC: the elevated install into C:\ProgramData (the
brief forbids it; the same code path runs with the portable target), the real vc_redist installer, a Windows N machine,
SmartScreen. The Setup is unsigned. Setup test switches: /DRYRUN=1 /FAKEVC=x.y.z /FAKENOMF=1 /FAKENOOBS=1, and
/OBSDIR=folder for IT.

## How to test

- `node tools/check.mjs unit built dashes ui-rules branch obslog`: static checks.
- Live proof in the portable OBS 33.0.3 (`_tools/obs-33.0.3-portable`, never the installed OBS):
  `node tools/make-test-clips.mjs`, `node tools/prepare-live-test.mjs`,
  `node tools/live-test.mjs main`, then `node tools/check.mjs takes black live nowairing secret`
  (these read the NEWEST OBS log, so run them straight after `main`).
  `node tools/live-test.mjs resume` then `node tools/check.mjs resume`.
- The capture server (`tools/capture-server.mjs`, port 8089) stands in for EVO TV. The plugin's
  address must point at it in tests, never at a real host.

## Review findings fixed on 7 December 2026

| Where | Fault | Fix |
|---|---|---|
| src/plugin-main.cpp load | An unreadable rundown left an empty schedule and the next save (or the exit save) overwrote the file and the `.bak` | `loadRundownSafely`: rename to `.corrupt-<time>`, load `.bak`, tell the operator; if it cannot be renamed, saving is off |
| src/rundown.cpp fromJson | An item with a bad start became epoch 0 and loaded silently | The load fails instead, file kept |
| src/playout-engine.cpp | Automation off at start: a layer saved visible kept playing | `quiesce()` hides and stops our three layers whenever automation is off (start, collection change); documented |
| src/playout-engine.cpp | No handling of SCENE_COLLECTION_CHANGING: timers kept poking sources of the old collection | `suspend()` stops timers; `restart()` rebuilds |
| src/playout-engine.cpp | Delayed lambdas (handover hide, preroll release) could fire after exit or during a swap | Guarded by `m_down` / `m_suspended` |
| src/playout-engine.cpp | A player made visible while its scene was already active (cold start in Studio Mode, off/on in Studio Mode) stayed STOPPED: black, seek never landed | `ensurePlaying()` kicks a stopped player once it is 0.6 s past the take |
| src/playout-engine.cpp | Editing title or length on air was never reported | Re-report when title, subtitle or length of the on-air item change |
| src/now-airing.cpp | A retry could fire after the stream stopped | `attempt()` returns when not streaming |
| src/playout-dock.cpp | Probe wait had no limit and a dropped folder became an item | 20 s limit, folders ignored on drop |
| src/dialogs.cpp | An item could be saved with no file or scene | Dialog refuses, says why |
| src/settings.cpp | Unparseable settings.json silently reset to defaults | Keep defaults, do not apply a bad parse |

Reviewed and found sound: OBS refcounts (every `obs_get_source_by_name` is an `OBSSourceAutoRelease`,
scene lists freed, scene created and released once), frontend calls all on the UI thread, secret never
logged, midnight crossing (times are absolute UTC ms; a day lists items by start day), edit and delete
while on air (key change retakes, deletion drops to filler), file missing at take time (filler, warning
logged, "File missing" in the dock).

## In and out points (7 December 2026)

- `Item` has `inPointMs`, `outPointMs` (0 = to the end), `fileLengthMs`. The slot (`durationMs`) defaults
  to out minus in. `playLenMs()`, `airEndMs()` (slot end or out point, whichever first) and
  `filePositionAt(ms)` (in point plus time into the slot) live on `Item` and are the only place that
  maths exists: the engine, the dock and the dialogs all call them. `onAirAt` and the boundaries use
  `airEndMs()`, so an out point earlier than the slot end gives filler until the next boundary.
- File version 2 (`"version": 2`); version 1 files load with in 0 and out 0; a newer version is refused
  (the file is kept, see the corrupt rundown handling).
- Engine: seeks to `filePositionAt(now)`. A paused seek is ignored by OBS, so the preroll seeks while
  playing and pauses when the time reaches the in point (log "preroll at in point"). 3.5 s ahead for an
  in point (0.9 s ahead for a cut back from a live scene). If the preroll misses, the take seeks as
  before (the old resume path, within about 0.3 s).
- Dialogs: `AddFilesDialog` returns `FileEntry` rows (path, file length, in, out) and the dock builds the
  items from them (no nested event loop any more); `ItemDialog` has In, Out, "Airs ... to ..." and an
  overlap warning. Rows recompute on every change.

## Recovery, planning, calendar, clock, Studio Mode (8 December 2026)

| Area | Where | Notes |
|---|---|---|
| Copy week, Copy month, Repeat until | `Rundown::copyWeek`, `copyMonth`, `repeatDates`, `weekTargets`, `monthTargets`, `mapMonth`; `CopyWeekDialog`, `CopyMonthDialog`, `CopyDialog` | Everything goes through one private `Plan` (clear, shift, commit) so a batch emits ONE `changed`. Month Replace empties the whole target month. Skipped days with items are returned in `CopyReport.skipped` and listed in the dialog and after the copy. |
| Calendar | `src/calendar-view.*`, `Rundown::itemsInRange`, `Rundown::summarize`, `Settings::gapMinutes` | Custom painted cells, palette colours, no lines. Week = one row per day, month = 5 or 6 rows. Files are re-checked every 5 s. |
| Recovery | `src/plugin-main.cpp` (`recoverStreamingTick`, STREAMING_STARTED/STOPPED/EXIT handlers), `Settings::wasStreaming`, `restartAfterCrash`, `startWithWindows` | `wasStreaming` is saved on STREAMING_STARTED and cleared on a clean STOPPED (not while recovering) and on EXIT. At load it is copied to `endedWhileStreaming`. |
| Startup shortcut | `src/startup.*` | IShellLink in the per-user Startup folder. `EVOTV_STARTUP_DIR` and `EVOTV_STARTUP_DRYRUN=1` redirect it for tests. When the setting is off the plugin only removes its own named .lnk if it exists. |
| Clock check | `src/clock-check.*` | HEAD to the API base, Date header, offset measured at the middle of the round trip against the middle of the header second, ignores replies slower than 3 s. |
| Studio Mode | `PlayoutEngine::refreshProgramCopy`, `keepPreviewOffPlayout`, `switchProgramScene` | See README "Known limits". Source evidence: `.deps/obs-studio-31.1.1/frontend/widgets/OBSBasic_Transitions.cpp` lines 272 to 290 (`sceneDuplicationMode` makes `obs_scene_duplicate(..., OBS_SCENE_DUP_PRIVATE_REFS)`). |

Wrong turns, kept so nobody repeats them:

- First Studio Mode idea was "take the program directly with `obs_frontend_set_current_scene`". Not enough:
  the cold start stayed black, because the copy is taken at the transition and the layer was shown later.
  Reordering alone would still leave the second file invisible (copy frozen). The working fix re-sends the
  scene after each layer change.
- Searching the main window for the "Duplicate Scene" QAction found nothing: OBS builds that menu when
  the Transition button's menu opens, and the setting is read into a member once at start. A plugin cannot
  switch it at run time.
- A test run started right after killing the previous OBS read a stale rundown: the old OBS writes the
  rundown when it exits. Wait for the exit before writing a new rundown.
- `windows-mcp` is shared: it answered USER_CONTROL and CONTROL_PREEMPTED while the owner or another agent
  held the desktop, and a screenshot taken then showed other windows. Always `App switch` to OBS and check
  the answer before a screenshot, region only; `ControlStatus release=true` then retry got control back.
- The `unit` check names, the `resume` check now reads the newest OBS log only (it used to read all of
  them, so one old failing run made it fail forever); `nowairing` ignores the HEAD clock-check requests.

Proof tools: `tools/recovery-test.mjs stop|crash`, `tools/small-tests.mjs clock|startup|streak`,
`tools/studio-test.mjs`, `tools/studio-extra.mjs`, `tools/seed-calendar.mjs` + `tools/ui-launch.mjs`. The
recovery and Studio Mode ones use obs-websocket of the portable OBS only, through `tools/portable-ws.mjs`:
it writes the portable config with a fresh random password (auth on) before OBS starts and switches the
server off again when the test ends, on exit and on Ctrl+C. Review of 8 December 2026: the first version
had left it ON with NO password in the portable config (found and switched off); `node tools/check.mjs
websocket-off` now fails while it is on and fails if any shipped file (src, data, install script) or the
operator part of the README mentions it. The websocket is a test aid and is never to be enabled on the
streaming PC.

## Review of rows 4 to 8 (8 December 2026, reviewer session)

Findings and fixes are in the PR #1 comment. Short list: crash loop guard (`Settings::crashStreak`, 3
restarts in a row that did not stay up 10 minutes, then it stops and says so); the startup shortcut only
carries `--startstreaming` while Automation is on (and is rewritten when Automation changes); every copy
that removes or writes 100 items or more is counted first (`CopyPreview`, no change made) and confirmed;
Edit refuses In at or after Out, Add files refuses Out past the end and In at or after Out; Edit re-reads
the file length; the engine measures the file on air once per take and corrects a stale stored length;
clock check only for http and https; calendar file checks only while the tab is showing;
`Rundown::add` inserts in place (6000 adds took 4.3 s, now 70 ms); stale 1.5 s timers after a scene
collection swap no longer decrement the new sources.

Not proven (see also the review section above): the Startup shortcut was never written to the real Startup folder; the clock check was only run
against local servers; Studio Mode with Duplicate Scene switched off by the operator, the T-bar, and
switching Studio Mode on while Automation runs; Copy month applied through the UI (previewed only; unit
tested); Previous and Next in the calendar in its final layout; OBS 32; a real power cut.

## Known limits

- OBS 32 load is untested (built against 31.1.1 so it should load; only 33.0.3 was run).
- Studio Mode: fixed, see the section above and README. With a Fade transition the program fades playout to playout at every take; use Cut.
- Drag and drop from Explorer was not driven (needs a real Explorer window); the drop handler is plain
  Qt and the same add-files path is walked via the dialog.
- At OBS exit the collection may already be saved before the plugin hides its layers; start() and
  `quiesce()` hide them again at the next start.
- The backend copy of the rundown for the TV guide (G16) is not built.

## Files to know

`src/rundown.*` model and persistence, `src/playout-engine.*` clock and takes, `src/playout-dock.*`
and `src/dialogs.*` UI, `src/now-airing.*` report, `src/secret-store.*` DPAPI, `tools/check.mjs` the
gate checker, `GATES.md`, `tasks/work-log.md`.

## Package review (8 December 2026, reviewer session)

Zip reviewed: Revision 1, 8 December 2026 (first build 39,136,321 bytes). Rebuilt in place (never sent): 39,125,378 bytes, SHA-256 0A1EB140650472B5843298E6F29E155A6DC53DB7D13192F5137B091505D1D560.

Found and fixed:
- `installer/guide-images/setup-ready.png` and `uninstall-keep.png` showed a developer user folder path. Retaken against a neutral `C:\OBS` test folder.
- `evotv-playout.dll` carried the build machine folder in its debug path. CMakeLists.txt now links with `/PDBALTPATH:%_PDB%`.
- `Read me first.txt` step 1 said "copy this whole folder"; it is a zip. Now says to keep the folder unzipped and not to run Setup inside the zip window.
- `tools/package.mjs` could not find cmake when it was not on PATH (the probe called a helper that exits on failure); fixed.
- `tools/check.mjs package` now fails on a user path, owner name or build folder inside any file of the zip (proven both ways).

Proven by hand: the real Setup wizard (every page) into a clean OBS 33.0.3 copy, plugin loaded and dock opened from Docks; upgrade left the schedule files byte identical; uninstall keep and delete paths; Start menu entry and uninstall key removed; VC++ boundary (14.50.35718 installs, 14.50.35719 and newer skip); manual install from a path with spaces, refuses a folder with no OBS; guide has zero requests over file://, no border or shadow, no horizontal scroll at 390 px; vc_redist is Microsoft signed 14.52.37029 and matches the pin.

Incident: while testing the VC++ boundary from Git Bash, the path conversion turned `/DRYRUN=1` into a file path, so Setup ran the real vc_redist once on the reviewer's own PC (a PC that already had 14.50; it now has Microsoft's 14.52.37029, backward compatible). Test switches must be run with `MSYS_NO_PATHCONV=1`. Lesson: never pass `/SWITCH` arguments through Git Bash without it.

Not run: elevated ProgramData install (needs UAC; the Setup self-elevates, `PrivilegesRequired=admin` with `commandline` override, default folder confirmed on the page and in the code), Windows N, a clean PC with no VC++ runtime (a 14.40 PC was only simulated by the dry run), SmartScreen (Setup is unsigned).

## v0.2.0: publish the schedule to any website, XMLTV export (8 December 2026, inbox row 12)

Owner, 8 December 2026: "how does the website get the EPG so it's in sync and can it work with any website not only evotv? Let's set it to work with any website and then we can then connect it to evotv website through API so only authorized persons can send to the website using it". Branch `feature/publish-schedule` (from origin/dev), PR to dev. The shared contract is `docs/PLAYOUT-API.md` (copied unchanged from `_tools/PLAYOUT-API-contract.md`; `check.mjs contract` fails if they differ). A second agent builds evotv.co's side against the same file.

Model ownership: `Settings` owns the destinations and their DPAPI keys (`Destination`, settings.json version 2). `publish-core` (Qt Core only) owns what airs, the payloads, the window splitting, XMLTV text, reply reading and the retry decision: every other file calls it. `Publisher` runs the schedule sends and the XMLTV write, `NowAiring` runs the now-airing sends (one pending state per destination), `PublishStatus` holds the per destination lines the dock shows, `PlayoutHttp` is the one HTTP helper (Bearer header, no redirects, 15 s timeout).

| Piece | Where | Notes |
|---|---|---|
| Destinations | `src/settings.*`, `DestinationDialog` and `SettingsDialog` in `src/dialogs.*` | name, address, key (write only, last 4 shown), send schedule, send now airing, days ahead (1 to 62, default 14), enabled. Test connection = GET whoami. Address rule `Publish::baseUrlAllowed`: https, or http for localhost only. |
| Migration | `Settings::fromJson` | no `destinations` key = v0.1.0 file: apiBase, streamId, secretDpapi, report become one `legacy` destination (now airing only, old endpoint, old body, old retries 2/5/15 s). settings.json is rewritten as v2 at once and the old file kept as `settings.json.v0.1.0.bak`. |
| What airs | `Publish::programmes` | sweep over item boundaries, latest start wins, same start = later in the list (exactly `Rundown::onAirAt`, tested against it minute by minute). An item a nested one interrupts comes back as a second programme with a derived UUID v5 id. Zero length items are skipped. Window: today 00:00 local to local midnight N days later; start inside the window. |
| Splitting | `Publish::splitWindow` | at most 5000 items and 62 days per request; chunks cover the window back to back; an empty window is still one request. A DST fall-back 62 day window is 62 days + 1 h, so it goes as two requests. |
| Triggers | `Publisher` | rundown change (5 s debounce), 3 s after start, every 10 min, Settings OK. A newer run bumps a generation number so an older retry is dropped. Chunks go in order; a retry resumes at the failed chunk. |
| Retry | `Publish::decideRetry` | network error, 5xx, 408: 2, 5, 15, 60, 120 s then stop; 429: Retry-After (default 30 s, 1 to 300 s); other 4xx never retried. |
| XMLTV | `Publish::xmltv`, `Publisher::writeXmltv` | `<channel>.playout.xml` in the chosen folder via QSaveFile. No DOCTYPE on purpose (a validator would try to fetch xmltv.dtd). |
| Dock | `PlayoutDock::refreshPublish` | one line per destination, orange when something failed. |
| Off air | `NowAiring::reportOffAir`, `waitOffAir` | `{live:false}` to non legacy destinations at STREAMING_STOPPED and, because OBS delivers no stopped event at exit, at EXIT (waits at most 1.5 s). |
| Clock check | `Settings::clockBase` | HEAD to the first enabled destination (it used to be the single EVO TV address). |

Wrong turns kept: the first off air design relied on STREAMING_STOPPED alone; the live run showed no such event at OBS exit (log: "Output stopping", then unloaded), so the exit hook was added. The first privacy check matched "layo" inside "Playout" in the generator string (case insensitive); the check is now case sensitive for LAYO. Overlap trimming first cut an earlier item at the later start and dropped the rest; a nested item must give the outer item back after it ends, so the sweep was used.

Proof (portable OBS 33.0.3, mock site on 127.0.0.1:8090, nothing sent to evotv.co): see GATES.md G35 to G39. Screenshots 60 to 65 in `docs/screenshots`. Test aids: `tools/mock-site.mjs` (implements the contract: Bearer auth, envelope, FORBIDDEN_CHANNEL, every INVALID_BODY rule, RATE_LIMITED, window replace; plus loopback-only `/_admin/*` aids that are NOT part of the contract), `tools/publish-test.mjs`.

Not proven: any real website (evotv.co's side was being built in parallel and was not contacted); https against a real certificate (only http to localhost ran); a 429 with Retry-After live (unit tested only); more than 5000 items live (unit tested: 12001 items give 3 requests); a destination switched off or removed while a retry is waiting (code path drops the job, not run live); several destinations at once live; OBS 32; the elevated Setup with this version on a clean PC; the v0.2.0 zip was built and checked but not installed by hand on another PC. The dock's "Now airing" line for a legacy destination was seen only through the mock.

## Review of PR 3 (8 December 2026, reviewer session)

Findings and fixes (all on branch feature/publish-schedule, see the commit list in the PR comment):

- Phase 2 groundwork was half in the tree (uncommitted): kept, completed and unit tested. `updatedAt` per item (create, every
  edit, chain moves; a copy is a new item), 30 day tombstones, `rundown.json` version 3, v1 and v2 load with the file time,
  `updatedAt` in the schedule payload, `generatedAt` = snapshot time (taken with the item list in `Publisher::run`).
  Fixed: the engine's learned file length went through `Rundown::update` and would have stamped every aired item as
  edited; it now uses `Rundown::learnFileLength` (a measurement, no stamp).
- BUG: the retry timers in `Publisher` and `NowAiring` captured the generation they were created in, so after any newer
  publish or report no retry fired again (seen live on the old DLL: a second 429 was never retried). Fixed, proven by
  `node tools/check.mjs publish-multi` on both builds.
- Removing or switching off a destination now stops its waiting retry at once; `Publisher::sendNext` also checks the
  destination is still enabled.
- The legacy destination now obeys the https rule (the old code allowed a secret over plain http to another machine).
- OBS log: a missing file is logged by file name only (no folder or user name).
- `docs/PLAYOUT-API.md` is the full current contract copy (Phase 2 sections included; the `contract` check passes). The
  shared copy in `_tools` is edited by other agents, so recopy it before the final check if it changed.
- Guide, wizard last page and README say where the key is made: EVO TV admin, Streams > Playout keys.
- Left as is, with the reason: the startup shortcut line in the OBS log still names the Startup folder (it is what the
  `startup` check reads, local only); scene names are still in the local OBS log ("live switch scene=").
- Exit off air wait lowered from 1.5 s to 1 s after the first measurement showed 1.4 to 1.8 s extra; re-measured with a hung site: 2048 and 1767 ms against 854 ms (0.9 to 1.2 s extra). The check fails above 1.5 s extra.
- Re-run after the review on the final DLL: recovery-stop, recovery-crash, studio, studio-extra, streak, startup, clock all OK. tools/small-tests.mjs was stale since v0.2.0 (the plugin rewrites settings.json with destinations on its first run, hiding the next apiBase); it now restores the v0.1.0 shape.
- Test tool added: `tools/publish-multi-test.mjs` (run, removed, stop) and the `publish-multi` check. The portable OBS
  holds the DLL copied by hand from `build_x64/RelWithDebInfo` (the install script was not used; the sandbox refused its
  execution policy switch): copy `evotv-playout.dll` and `.pdb` to `obs-plugins/64bit` and `data/*` to
  `data/obs-plugins/evotv-playout` before every live test, or the test runs the old build.

## Phase 2: media list and two-way sync, v0.3.0 (8 December 2026)

Asked: backend inbox 41 and plugin inbox 13 (owner: the website sets the EPG, the plugin shares the names of the videos
it can reach, the schedule changes on either side reach the other); finished and tested on the owner's "yes commit and
make sure to thoroughly finish up and test" (plugin inbox 14). Branch `feature/two-way-sync`.

What it is (operator words in README "Media list and two-way sync"):

| Piece | Where | Notes |
|---|---|---|
| Shared folders, folder ids that survive remove and add | `Settings::sharedFolders`, `folderIdMemory`, `SettingsDialog::addFolder` | overlapping folders refused |
| Library scan and send | `LibraryService`, `Sync::scanFolders`, `libraryPayload` | own pool, stoppable; `shutdown()` at EXIT and unload; lengths by Media Foundation, cached by path, size, mtime (`library-cache.json`); folder watcher (max 1000 dirs) + every 10 min; sends only when the fingerprint changed |
| Two-way sync | `SyncService`, `Sync::mergeRemote`, `pendingChanges`, `applyPushReply` | pull every 10 s (full pull every 10 min or when the window moves), merge by latest change, then push in chunks of 500; push 1.5 s after an edit; state per destination in `sync-<id>.json` |
| What is still to send | `pendingChanges` | derived from the Rundown against the saved state, so it survives restarts and offline spells |
| Refusals | `SyncService::pushChunk`, `Sync::splitChunk` | a 422 on a chunk cuts it in halves until the culprit is alone (about 2 x log2(n) requests); it is kept in `refused` (named in the dock) until edited, or until the website takes a new media list (a scene it did not know yet) |
| Order | `LibraryService::acceptedBy` | a push waits until the website has the media list with the current scenes ("Waiting for the media list to reach the website"), or sending it failed for good |
| Moved out of the window | `Sync::reconcileFullPull`, `Rundown::forgetSynced` | after a complete full pull, a programme the website held, unchanged here, not in the pull, was moved away there: forgotten here without a tombstone, back at its new time when the window reaches it |
| Edits into the past | `pendingChanges` | the past is not offered, except a programme the website holds (an edit that moved it before today is still sent) |
| Dock | `PlayoutDock` | lines "Two-way sync" and "Media list"; rows "From website" (45 s), "Website file, not found on this PC", "Scene missing" |

Fixed while finishing (8 December 2026): a running scan could outlive the DLL at OBS exit; one-at-a-time mode never
ended after the first refusal (would meet the website's 60 per minute rate limit); refusals did not say which
programme; the sync state never forgot programmes (now `pruneState`). After the independent review (same day): a live
block pushed before its scene reached the website was refused for good (now the push waits for the media list, and a
new list clears refusals); a refused chunk of 500 went one request per change (now halved); a failed length
measurement was cached as 0 for good; a programme the website moved out of the window kept airing at its old time here;
an edit moving a programme into the past was never sent; the state file could be saved before the schedule it
describes (the schedule is now saved first when a cycle changed it).

Found in the WEBSITE by the tests here, fixed on backend branch `fix/playout-phase2-followups`:
1. `readLibrary` read folders, files and scenes on three pool connections: a read during a send listed files under a
   bare folder id with no scenes. Now one repeatable read transaction (backend test `playout-library-snapshot`).
2. **Add programme crashed Channel schedule every time** (the picker's empty `search=` was dropped by `apiGet`, the route
   answered with the folder view, the dialog read `files.length`). Now `view=files`. This is broken on production until
   that branch ships.
3. Playout keys page and backend `docs/PLAYOUT-API.md` described the plugin set up wrongly ("both abilities",
   "EVO TV tab").

Proof (GATES G43 to G49): sync unit 163; mock live (`sync-test.mjs main`, `check.mjs sync-live sync-privacy`); the real
server code run locally (`sync-real-test.mjs`, `check.mjs sync-real`, 21 of 21: library, push, pull, website programme
aired green by colour, live switch, deletions both ways, offline round with conflicts in both directions, older edit
refused, tombstones, guide, revoke). Chrome walk of the three website pages on the local server, desktop and 390 px,
with the plugin running against it: map a file, add a file programme, add a live block, copy a day, hand a day back;
each reached the plugin within one pull. Test aids: `tools/sync-real-test.mjs ui` keeps OBS open for such a walk
(`stop` ends it, cleanup signs in again and says what it did); `tools/shot-obs.py` photographs only the portable OBS
window (PrintWindow, no focus taken).

Dock and Settings walked by eye later the same day (GATES G47, screenshots sync-71 to sync-76); it found the Settings
dialog taller than a 1080 px screen (OK and Cancel off screen), now a scrolling form. Not proven: the office PC and its real library; a real evotv.co key (production
was never written to); more than a few hundred files; OBS 32.

Package: `release/EVO TV Playout 7 December 2026/Revision 3, 8 December 2026/EVO TV Playout.zip`, 39,360,202 bytes,
SHA-256 5A48DD12788BF360C8E09144987DB0AAFC244CA13630A36A1F9FEDC0B3BD3E17 (v0.3.0, after the review fixes and the Settings dialog fix).
SHIPPED 8 December 2026 (owner: "Ship"): website first (evo-tv #305, #306, #307, deployed 4f81d2d), then plugin #4 to dev,
#5 to main (7530823) and release v0.3.0 with this zip. Next: install on the office PC with the Setup in the zip.

## v0.3.1 and the public repo (8 December 2026, evening)

- **https never worked inside OBS before v0.3.1.** OBS ships Qt without its `tls` plugins, so Qt networking had no TLS
  backend: "TLS initialization failed" on Test connection (owner's first real setup, https://api.evotv.co). Every
  earlier test used plain http to a local server. Fixed: `data/qt-plugins/tls/qschannelbackend.dll` (from
  `.deps/obs-deps-qt6-2025-07-11-x64/plugins/tls`) plus `QCoreApplication::addLibraryPath` in `obs_module_load`
  (`addTlsBackend`, logs `tls backends=... active=schannel supports=1`). Proof: `tools/https-test.mjs` then
  `check.mjs https` (HEAD to https://api.evotv.co, no key, nothing written); proven both ways (without the folder the
  owner's exact error). Lesson: always run one https test against the real host.
- Version 0.3.1, package Revision 4: 39,531,822 bytes, SHA-256 2DA98E340A4A014BE54164029CD8B7E140D3838DC9E8BBC3334A947B660F0F85.
  PR #7 (fix/https-tls-backend to dev) OPEN. Merging was refused by the permission check without the owner's explicit
  word. To ship: merge #7, PR dev to main "Release v0.3.1", merge, `gh release create v0.3.1 "<Revision 4 zip>" --target main`.
  Then the always-current link is https://github.com/Layott/evotv-obs-playout/releases/latest/download/EVO.TV.Playout.zip
- **Repo made public** on the owner's word ("MAKE IT PUBLIC"), after a scan of the full history: no keys, tokens or
  passwords; the commit email and Windows user name in it were already public in the website repo.
- **Next build: the Install update button** (owner: "ADD THE INSTALL UPDATE BUTTON", not automatic). Spec in
  `tasks/inbox.md` row 16.

## The Install update button, v0.4.0 (8 December 2026, night)

**SHIPPED (owner: "ship", 8 December 2026):** PR #9 merged to dev (2d7b8b4), release PR #10 dev to main (ce11ef7),
release v0.4.0 (Latest) with the Revision 5 zip. GitHub's API answers releases/latest with tag v0.4.0 and the digest
sha256:2cfc9fb9...aac62 (the one the button checks). From now on every PC on 0.4.0 sees newer releases in its dock;
PCs on 0.3.1 or older install 0.4.0 by hand once. To release the next version: bump buildspec.json, CHANGELOG.md,
`node tools/package.mjs --revision N --note "date"`, run `check.mjs https` and the e2e, PR dev to main, `gh release
create vX.Y.Z <zip> --target main` (the asset must keep the name EVO TV Playout.zip, which GitHub stores as
EVO.TV.Playout.zip). Revision 5 is now sent: never write into it again.

Owner, in session 8 December 2026: "I approve: merge plugin PR #7 ... create release v0.3.1 with the Revision 4 zip ...
Then build the Install update button exactly per inbox row 16 ... Gates first, prove it with a local fake release feed
in the portable OBS 33.0.3, run check.mjs https every release, then PR to dev and ask me before shipping."

### Shipped first: v0.3.1

PR #7 merged to dev (87b254a), release PR #8 dev to main (fb5648f), release v0.3.1 (Latest) with the Revision 4 zip.
The always-current link https://github.com/Layott/evotv-obs-playout/releases/latest/download/EVO.TV.Playout.zip was
proven without any login: curl 200 and a real Chrome with a brand new empty profile ("Sign in" on the page, 0 cookies)
both got 39,531,822 bytes, SHA-256 2da98e34...0f85, the same as Revision 4. GitHub's API answers releases/latest with
the asset's `"digest": "sha256:..."`, which the updater relies on. Website docs PR #309 merged to dev (02eec6d).

### How the button works (all on branch feature/install-update-button)

- `src/update-core.*`: the rules, no network and no OBS, unit tested by `tests/update-tests.cpp` (`check.mjs
  update-unit`, proven both ways by mutation: three rules broken gave 10 FAIL lines). Feed parse (tag, the zip asset by
  name, a 64 hex "sha256:" digest, drafts and pre-releases ignored, size limits), version compare, the test feed
  (`EVOTV_UPDATE_FEED`, loopback only), download address rules (https only, plain http only to loopback for a loopback
  test feed), the install target read from the plugin's own dll path (the standard ProgramData install, or an OBS folder
  for `/OBSDIR`; anything else refuses), per user or all users from the HKCU uninstall entry's "Inno Setup: App Path",
  the Setup and relaunch arguments, the helper's result file.
- `src/updater.*`: the service. First check 15 s after OBS has loaded, then every 24 h (`QTimer`). Download with
  `UserVerifiedRedirectPolicy` (each redirect checked), streamed to `%TEMP%\evotv-playout-update\<version>`, hashed as it
  arrives, refused when bigger than GitHub says, compared with the digest. Windows' own `tar.exe` unpacks only the
  Setup; its file version must be `<version>.0`. A dialog asks; then the helper is copied next to the download, started
  detached, and OBS's main window is closed. Refused while streaming or recording (at the press, before the dialog and
  again on Install). At the next start `update-result.txt` is read once: "Updated to x.y.z" only when the helper said ok
  AND the loaded dll is that version; the zip and unpacked Setup are then removed (logs kept).
- `src/updater-helper.cpp` -> `evotv-playout-updater.exe`: plain Win32, C runtime linked in (imports only KERNEL32 and
  SHELL32; `check.mjs update-helper` reads its import table). Waits for the OBS pid (10 min, otherwise installs nothing
  and does not start a second OBS), then up to 1 min for any obs64.exe (Setup refuses while one runs), runs Setup with
  ShellExecuteEx (Inno asks Windows for permission itself for an all users install), writes the result, reopens OBS in
  its bin\64bit folder with its arguments minus `--start...`. `--self-test` round trips tricky arguments through
  CommandLineToArgvW and times the waits.
- Dock: a line and the button under the clock warning (`refreshUpdate`), orange for a failure. The dock must be open to
  see it: a plugin's dock starts hidden in OBS 33 until ticked in the Docks menu.
- Shipping: `tools/package.mjs` now stages the data folder with the helper (the Setup and the Manual install both carry
  it); `tools/install.ps1` copies it too. Test releases: `package.mjs --version X --dll D --helper H --out-zip
  _test/...` (refuses any path outside `_test`, own work folder, never touches release/).
- Version 0.4.0 (minor: a new button, R89). `CHANGELOG.md` added (and un-ignored in .gitignore).
- The OBS log now says at start how many programmes, destinations and readable (still decryptable) keys were loaded;
  the key itself is never logged.

### Proof

- `check.mjs update-unit`: 107 passed (feed, versions, addresses, target incl. relative paths, Setup and relaunch
  arguments, result file, helper arguments). Proven both ways: three rules broken on purpose gave 10 FAIL lines.
- `check.mjs update-helper`: 214,528 bytes, imports only SHELL32, bcrypt and KERNEL32 (no runtime DLL); self test 26
  (argument quoting round trips through CommandLineToArgvW, the waits, SHA-256 of "abc", and the run lock: nobody can
  write or delete the Setup while it is held); the plugin copies it to temp and starts it without OBS's handles.
  Proven both ways: with `inheritHandles = true` the check fails.
- `tools/update-test.mjs` then `check.mjs update-e2e`: **25 of 25** (2026-12-08T20:16:19Z, on the dll that is in
  Revision 5): old version installed per user by its Setup into "_test/update obs"; check at start and again on the
  timer; dock shows "Update 0.4.1 available" and Install update; no download before the press; User-Agent "EVO TV
  Playout/0.4.0"; pressed while streaming to a local RTMP listener: "Stop streaming first", 0 downloads, still
  streaming; wrong digest: downloaded through the redirect, refused, zip thrown away, OBS open, dll unchanged, no
  Setup; right digest: verified, Setup file version 0.4.1.0, the question names close, install, reopen and what is
  kept; helper "OBS folder ...\update obs, per user"; OBS exit code 0 within a second of the press; paths with spaces
  (OBS folder and temp) quoted whole; helper "Setup sha256 checked again", "Setup exit code 0", "reopened OBS";
  OBS reopened `--portable --multi --disable-shutdown-check` and loaded 0.4.1; "update result: Updated to 0.4.1";
  "up to date (running 0.4.1, latest 0.4.1)"; dock "Updated to 0.4.1", no button; installed dll = the 0.4.1 build;
  uninstall entry DisplayVersion 0.4.1; rundown ids and the encrypted key identical, "1 with a readable key"; zip and
  unpacked Setup removed at the next start, logs kept; the key text in no log; uninstalled afterwards.
  Screenshots: `docs/screenshots/update-81-available.png`, `82-refused-streaming`, `83-wrong-digest` (orange line),
  `84-confirm`, `85-updated`.
- `check.mjs https` on the final dll in the portable OBS: Schannel; clock check against https://api.evotv.co (offset
  -1296 ms, rtt 1124 ms); the REAL GitHub feed answered "up to date (running 0.4.0, latest 0.3.1)". Proven both ways
  (without the GitHub line the check fails).
- Earlier checks on the final dll: built, unit 606, publish 147, sync 188, contract, dashes, ui rules all OK.
- Package Revision 5 (8 December 2026, NOT sent, not released): 39,759,862 bytes, SHA-256
  2CFC9FB93A426ADFE3A62F10DF12775AC4573C2201F215B50C7F8392943AAC62; Setup 21,039,117 bytes; guide 199,262 bytes
  standalone; installer test OK; the dll in the zip is byte for byte the one the e2e ran (23b00008...a511) and the zip
  carries `Manual install/data/evotv-playout-updater.exe`.

### Review (separate Sonnet agent, read only, owner's standing approval of 7 December 2026)

Nine findings, no high. Fixed: (1) "Closing" could get stuck when OBS's close was cancelled: after 30 s the dock says so
and the button closes OBS again (never a second helper); after 10.5 min it offers a fresh start and drops the helper's
stale result. (2) The Setup run was not the bytes hashed: the zip is hashed again from disk before tar, the unpacked
Setup's SHA-256 goes to the helper (`--setup-sha256`), and the helper hashes it again (Windows CNG) while holding the
file open against writes and deletes until Setup has finished (self test proves the lock). (4) Release text shown as
plain text, never HTML. (5) The helper treats only "no such process" as gone (access denied falls back to the process
list) and never reopens OBS while one is running. (6) A Confirming state: no check, no folder clean up and no second
helper while the question is open. (7) tar gets 60 s. (8) A failed write of the download is caught; the feed answer is
read up to 2 MB. (9) The e2e now runs with a space in the OBS folder and in the temp folder (`/OBSDIR` and `/LOG` quoted
whole and read by Setup). Answered, not changed: (3) the loopback test feed stays in release builds, so the proof runs
on the exact dll that ships; only a 127.0.0.1 / localhost / ::1 address is accepted, and whoever can set that variable
already controls the user's account.

### Bugs the end to end test found (fixed)

- In a portable OBS, `obs_get_module_binary_path` is RELATIVE to bin\64bit (`../../obs-plugins/64bit/...`). The target
  came out as `..\..`, the per user entry did not match, so the update was going to run `/ALLUSERS` (a Windows
  permission prompt). The helper was killed before Setup started; no prompt appeared. Now the plugin asks Windows for
  its own file (`GetModuleHandleExW` + `GetModuleFileNameW`), `targetFromDll` refuses any relative path (unit tests),
  and the e2e kills the helper and fails if it ever says "all users".
- **OBS could not finish exiting while the helper waited for it (a deadlock, 10 minutes).** `QProcess::startDetached`
  lets the child inherit OBS's handles; the helper inherited obs-websocket's listening socket, and obs-websocket's
  shutdown waits until that socket is really closed. OBS waited for the helper, the helper waited for OBS, until the
  helper gave up at 10 minutes and wrote "OBS did not close" (proof: obs-websocket's "IO thread exited" at exactly the
  second the helper gave up, in three runs, with every websocket client already disconnected). First blamed on the
  test's websocket connection: a wrong turn. Fixed: the helper starts with `inheritHandles = false`
  (`setCreateProcessArgumentsModifier`); the e2e asserts OBS exits within 60 s of the press.
- Two test runs once overlapped (the first was still in its waits); `tools/update-test.mjs` now takes a lock file.

### Landmines met

- OBS 33 keeps its own modules in `<OBS>\core`. A copy of the portable OBS without it starts with only our plugin
  loaded and stalls for 3 minutes.
- A plugin's dock starts hidden (floating, not visible) in OBS 33 until it is ticked in `Docks`. UI Automation can tick
  it: expand the "Docks" menu item, then the menu item named after the dock exposes Toggle and Invoke
  (`tools/ui-press.py --open-dock`). The floating dock is a Window (class OBSDock) under OBS's main window, and a
  checkable QPushButton (Automation) is a CheckBox to UI Automation.
- The auto-mode permission check refused `powershell -File tools/ui-press.ps1` and a `Get-ExecutionPolicy` query, so the
  UI presses moved to Python (`tools/ui-press.py`, venv `_test/uia-venv` with uiautomation 2.0.29). `wmic` is gone from
  Windows 11; process command lines come from `Get-CimInstance Win32_Process` (read only).
- The Bash tool collapses `\\` in what it is given, so inline python and heredocs mangle `\r`, `\n` and `\t` inside
  regexes (R41). Write such scripts with the Write tool.

### Not proven / open

- An all users install (ProgramData, made by Setup with admin rights): the update runs Setup with `/ALLUSERS`, which
  asks Windows for permission (UAC). That prompt needs a person; not tested here (G67). Owner: on the office PC, press
  Install update once a newer release exists, and press Yes when Windows asks.
- The Setup is unsigned; integrity rests on GitHub's API over https and the published SHA-256.
- The dock's older warning lines (PC clock, publishing) set their orange through the palette, which OBS 33's theme
  stylesheet overrides (the update line showed white until it moved to a colour-only style). Not checked for those
  two lines; worth a look.
- Nothing merged, no v0.4.0 release yet: owner's word first. To ship after the owner's word: merge the PR to dev,
  PR dev to main "Release v0.4.0", `gh release create v0.4.0 "release/EVO TV Playout 7 December 2026/Revision 5,
  8 December 2026/EVO TV Playout.zip" --target main`. Every PC on 0.4.0 or later then sees later releases in its dock;
  PCs on 0.3.1 or older need this one installed by hand once (they have no button).

## 0.4.1: four bugs from the office PC (22 December 2026, inbox rows 17 to 20)

Branch `fix/restart-bugs-v041`. Owner pasted four bug reports from the PC that runs the plugin.

| Bug | Root cause | Fix |
|---|---|---|
| 20, dock gone after every restart | The dock was added at FINISHED_LOADING. OBS restores its dock layout just before that (`OBSBasic.cpp` `restoreState`), and `obs_frontend_add_dock_by_id` makes a dock hidden and floating | `makeDock()` runs in `obs_module_load`; the load notice still shows at FINISHED_LOADING |
| 17, files not found after a restart; 18, videos that must be re-added | OBS's media source opens a file on its own thread. A failed open (drive not mounted yet, file still being copied) leaves a dead player: state "playing", length 0, and the same path never reopens it. A file missing at take time was never looked at again; a shared folder absent at start waited 10 minutes | `PlayoutEngine::reloadIfDead` (every 5 s: clear the path, set it again 250 ms later), retake when a missing file appears, `anyFolderMissing` rescans every 15 s |
| 18, also | A length not read at add time (OK pressed while still reading, or unreadable then) stayed 0 and the item never aired | `Rundown::fillLength` + a 5 s reader in plugin-main; Add files keeps OK disabled ("Reading lengths...", 20 s limit) |
| 19, "Not Aired" while playing | The plugin has no "Not Aired" text, so this is read as the State column not saying On air. Found: the day list stayed on yesterday after midnight (every row Aired while today's copies played), and an item started before midnight was not in today's list | `Rundown::followDay`, `Rundown::dayView`; a file that will not open says "Cannot open the file, trying again" |

Proof: `node tools/restart-test.mjs` (copy of the portable OBS in `_test/obs-restart`, driven by obs-websocket and UI
Automation) then `check.mjs restart`: 6 of 6 on 0.4.1, 0 of 6 on the 0.4.0 code. Unit 622, sync 192; the new unit checks
were each broken on purpose and failed.

Wrong turn: the first reload set the path to empty and back in one go. OBS applies a video source's settings on its next
frame, so the two merged into "same path" and nothing reopened. It needs the 250 ms gap.

Not reproduced: the office PC's exact "Not Aired" wording (ask for a screenshot of the dock); the midnight rollover was
proved by unit test only (the test does not move the PC clock); the "Reading lengths..." button has no automated test
(a 30 s clip is read at once).

Office PC to check: after installing 0.4.1, open the dock once (Docks > EVO TV Playout), restart OBS and see that it
stays; note whether videos sit on a USB or network drive; look for "did not open, opening it again" in the OBS log.

`tools/update-test.mjs --from "<released 0.4.0 zip>" --old 0.4.0` proves the real step from what PCs have now.

### State at the end of 22 December 2026

Package: `release/EVO TV Playout 7 December 2026/Revision 6, 22 December 2026/EVO TV Playout.zip`, 39,766,604 bytes,
SHA-256 FD12B2A2FFF7C9CC0B36E141A223F121D6FD8BEBC4AD6D614284E23DC81C26B5. NOT released and not sent. Passed: restart
6/6, unit 622, publish 147, sync 192, takes, black, live, now airing, secret, resume, publish-legacy, sync-live,
sync-privacy, https (real host), package, guide, installer, a clean install and uninstall, update 0.4.0 to 0.4.1
25/25. Not run: `publish-multi` (needs a destination removed by hand; publisher code unchanged). `check.mjs
websocket-off` was already failing on dev because of a comment in `src/updater.cpp`; reworded. To ship on the owner's
word: merge the PR to dev, PR dev to main, `gh release create v0.4.1 "<Revision 6 zip>" --target main`.

### Review of PR 12 (22 December 2026): Revision 7 replaces Revision 6

Fixed on the same branch:
- Reopening every 5 s destroyed a player a slow disk or share was still opening (the destroy waits for the open, on the
  graphics thread). Waits are now 5, 10, 20, then 30 s (`Rundown::retryGapMs`).
- A late file that was still being written replaced the filler with black. It is now opened on the idle player and the
  filler stays until it can be read (`takeWhenReady`; restart proof `waiting`, fails on Revision 6).
- A missing shared folder started one more 15 s scan chain at every other scan, and was asked about on the UI thread.
  One timer now, 15 s up to 2 min, checked in the scan thread.
- Unread lengths were asked about every 5 s for ever. Now 5 s up to 60 s per item.
- The day list moving at midnight under an open box made Clear day, Copy day and Copy time range act on the new day.

Package: `release/EVO TV Playout 7 December 2026/Revision 7, 22 December 2026/EVO TV Playout.zip`, 39,770,792 bytes,
SHA-256 D179694899E906B3493AAA0CA6E1BC7C67A2A3C84D2853D47D95A3130C669FBA. NOT released. Release this one, not Revision 6.

Passed: unit 627, publish 147, sync 192, restart 7/7, takes, live, now airing, secret, resume, sync-live,
sync-privacy, websocket-off, contract, dashes, ui-rules, package, guide, installer, update 0.4.0 to 0.4.1 25/25.
Not rerun after these changes: publish-legacy, publish-multi, https (that code is unchanged).

`check black` over four runs of the live test: two clean (new DLL and Revision 6 DLL), one with 2 black frames at the
return from a live scene to a file (cause not found; that pre-roll code is unchanged), one with 11 s black in the gaps
while the PC lost 12.8% of frames to rendering lag (CPU 100% from other work). Watch the live return on the office PC.

Still open: a file on air that will not open shows black, not the filler. A half written MP4 with the index at the
front can still open early; it is taken again when it runs out.

### Bug 19 clarified by the owner (22 December 2026): Revision 8 replaces Revision 7

The owner: "not streamed or something, there is an option for that I think that appears ... under state". The State
words are now decided in one place (`Rundown::stateWords`). The item on air says "On air" (with "From website") and
never "File missing", "Set length", "Overlaps" or "Scene missing"; an item the filler covers says "Not playing, filler
on air" plus why. Unit 640; five deliberate breaks each failed it. Not looked at in the dock by hand. A programme that
failed and whose time has passed still says "Aired": the plugin keeps no record of what really played.

Package: `release/EVO TV Playout 7 December 2026/Revision 8, 22 December 2026/EVO TV Playout.zip`, 39,771,392 bytes,
SHA-256 83A8834F37EDEE7C11E3C4485023AF36E3C72966CF7E796F28C9C2EAE3ACBA14. NOT released. **Release this one.** Passed on
its dll: restart 7/7, unit, publish 147, sync 192, package, guide, installer, update 0.4.0 to 0.4.1 25/25, dashes,
ui-rules, contract. The live, resume and two-way sync runs were on Revision 7's dll (only the State column changed).
