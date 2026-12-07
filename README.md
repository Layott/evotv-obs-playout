# EVO TV Playout (OBS plugin)

Runs the EVO TV channel from a schedule you set by hand inside OBS. It plays video files stored on
the streaming PC, switches to a live OBS scene when a live block starts, plays a filler video in
the gaps, and tells EVO TV what is on air. It replaces ffplayout on Windows.

Tested on OBS Studio 33.0.3 (portable). Built against libobs 31.1.1 and Qt 6.8.3, so the same DLL
loads on OBS 32 and 33.

## Install

1. Build: `cmake --build build_x64 --config RelWithDebInfo` (see the build notes below).
2. Close OBS, then run `powershell -File tools\install.ps1`. It copies the plugin to
   `C:\ProgramData\obs-studio\plugins\evotv-playout\` (bin\64bit and data), which OBS 32 and 33 both read.
   For a portable OBS add `-Target <obs folder>`.
3. Start OBS. Open `Docks > EVO TV Playout` once. The dock stays after that.

## The dock

- Top strip: what is on air (title, times, time left), what is next, and the Automation button.
- Day bar: previous day, date picker, next day, Today. The line under it names the time zone used,
  the PC's own zone. All times are in that zone.
- Table: Start, End, Length, Title, Source, State. States are Aired, On air, Next, File missing,
  Overlaps, Set length. Double-click a row to edit it.

## Building the schedule

- **Add files**: choose one or more videos. Their lengths are read from the files. They are placed
  one after another, starting after the selected row, after the last item of the day, or at a time
  you type. You can also drag files from Explorer onto the table.
- **Add live block**: pick an OBS scene, a start time and a length. At the start OBS switches its
  program to that scene, at the end it returns to the "EVO TV Playout" scene.
- **Edit / Delete**: Edit changes title, file or scene, day, start time and length. Start times
  never move by themselves.
- **Chain times from here**: select a row. Every later item that day starts when the one before ends.
- **Copy day**: copy the whole day onto a range of days, with weekday ticks. Replace empties the
  target days first, Add keeps what is there.
- **Copy time range**: copy the items that START between two times (for example 08:00 to 12:00) onto
  other days, at the same clock time or at a new start time. Replace removes only the target items
  that start inside the target window. A range can run past midnight (20:00 to 02:00).
- **Clear day**: removes every item on the shown day, after asking.

A file longer than its slot is cut at the slot end. A file shorter than its slot is followed by the
filler. If two items overlap, the later start wins at its start and both rows say "Overlaps".

## Automation

Press Automation on. The plugin creates the scene "EVO TV Playout" (filler, Player A, Player B) and
puts it on program. Put overlays (logo, score bug) in that scene ABOVE the three EVO TV sources; they
stay on top. Pressing Automation off stops the players and leaves the scene to you.

Crash recovery: Automation stays on in the settings. After an OBS restart, or after switching
Automation off and on, the item that should be on air starts again at the right point in its file
(measured within about 0.3 s in the test, always under 1 s).

## Settings

- Filler video: loops in gaps and after a short file.
- Filler title: what EVO TV shows while the filler plays (default "EVO TV").
- EVO TV address (default https://api.evotv.co), Stream id, Playout secret. The secret is stored
  encrypted with Windows DPAPI for this Windows user and never as plain text. Reporting happens only
  while OBS is streaming. A failed report retries after 2, 5 and 15 seconds, newest wins.

Files live in `%APPDATA%\obs-studio\plugin_config\evotv-playout\`: `rundown.json` (kept with a
`rundown.json.bak`) and `settings.json`. Items that ended more than 60 days ago are dropped on start.

## Log lines

`[evotv-playout] take item=... reason=boundary scheduled=... actual=... late=...ms`, `take filler ...`,
`live switch`, `live return`, `resume item=... diff=...`, `now-airing status=...`.

## Build and test

CMake is not on PATH here; use the one in Visual Studio Build Tools. Tests: `ctest` or
`node tools/check.mjs unit`. Live proof on a portable OBS: `node tools/make-test-clips.mjs`,
`node tools/prepare-live-test.mjs`, `node tools/live-test.mjs main`, then `node tools/check.mjs takes black live resume nowairing`.

## Known limits

- The cut back from a live scene is held on the first frame of the next file by a short pre-roll.
- A manual scene switch by the operator is respected: a file stopped early is taken again at the right point.
- Studio mode uses the preview then a transition; not walked in the test.
