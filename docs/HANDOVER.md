# EVO TV Playout plugin: handover (7 December 2026)

## What it does

A native OBS Studio plugin (C++, Qt dock) that runs the EVO TV channel from a dated schedule set by
hand inside OBS. It plays video files stored on the streaming PC, switches the program to a live OBS
scene when a live block starts, plays a filler in gaps, resumes at the right point after Automation
off/on or an OBS restart, and posts what is on air to `POST /api/internal/now-airing` (only while
OBS is streaming). Operator guide: `README.md`.

Model ownership: `Rundown` (src/rundown.*) owns the schedule. Dock, dialogs and engine go through it.
`Settings` owns the config, `SecretStore` the DPAPI secret, `NowAiring` the report.

## Branch and state

Branch `feature/obs-playout-plugin`, local only, no remote. Nothing is on `main` or `dev`. The
backend copy of the rundown for the TV guide (G16) is not built (ABANDON in GATES.md).

## Build

```
"C:/Program Files (x86)/Microsoft Visual Studio/18/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" --build build_x64 --config RelWithDebInfo
```

Output: `build_x64/RelWithDebInfo/evotv-playout.dll`. Built against libobs 31.1.1 and Qt 6.8.3
(obs-deps), so one DLL targets OBS 32 and 33. No FFmpeg link (file lengths come from Windows Media
Foundation, `src/media-probe.cpp`).

## Install on the office PC

1. Close OBS.
2. `powershell -File tools\install.ps1` (copies to
   `C:\ProgramData\obs-studio\plugins\evotv-playout\bin\64bit` and `...\data`).
3. Start OBS, `Docks > EVO TV Playout`, open Settings: filler video, stream id, playout secret, EVO TV
   address. Reporting only runs while streaming.
4. Put overlays ABOVE the three "EVO TV ..." sources in the "EVO TV Playout" scene.

The default ProgramData path was never exercised in testing (the brief forbade touching it);
`install.ps1 -Target <portable OBS folder>` was.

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

## Notes for the queued asks (inbox 5 to 7)

- Copy week, copy month, repeat until: build on `Rundown::copyRange` (it copies whole `Item`s, so in and
  out points, titles and scenes carry; day shifts use wall clock so DST is safe). A week is seven
  `copyDay` calls with a day shift; add a `repeatUntil` loop above it. `emitDays` batches the change signal.
- Calendar view: `PlayoutDock::rebuild` only needs `Rundown::itemsOnDay`; add a second widget (tab or
  stacked) that calls `itemsOnDay` per day cell and listens to `Rundown::changed(days)`. A
  `itemsInRange(from, to)` helper would be the one addition. `onAirAt` and `overlappingIds` scan all
  items (fine for thousands; index by day if a year is planned).
- Things that could block: `Rundown::prune` drops items that ended more than 60 days ago on start (fine
  for planning ahead, check before offering history); the dock is one `QWidget` created in
  `plugin-main.cpp::makeDock`, so a tabbed layout means changing that class; "start streaming after a
  crash" needs `obs_frontend_streaming_start()` after `FINISHED_LOADING` plus a stored "was streaming"
  flag in `settings.json`, and OBS at Windows sign-in is an installer or Task Scheduler job outside the
  plugin.

## Known limits

- OBS 32 load is untested (built against 31.1.1 so it should load; only 33.0.3 was run).
- Studio Mode: live switch and cut back work (screenshots 19 to 21). With the playout scene selected in
  the Scenes list in Studio Mode, OBS holds a preview copy; Transition then shows a stale picture and
  an off/on of Automation showed a black program once. See README "Known limits". Leave Studio Mode off
  on the streaming PC unless the playout scene is kept out of the preview.
- Drag and drop from Explorer was not driven (needs a real Explorer window); the drop handler is plain
  Qt and the same add-files path is walked via the dialog.
- At OBS exit the collection may already be saved before the plugin hides its layers; start() and
  `quiesce()` hide them again at the next start.
- The backend copy of the rundown for the TV guide (G16) is not built.
- No `main`/`dev` exist for this repo; the branch is local.

## Files to know

`src/rundown.*` model and persistence, `src/playout-engine.*` clock and takes, `src/playout-dock.*`
and `src/dialogs.*` UI, `src/now-airing.*` report, `src/secret-store.*` DPAPI, `tools/check.mjs` the
gate checker, `GATES.md`, `tasks/work-log.md`.
