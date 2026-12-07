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

- **Add files**: choose one or more videos. A preview table lists one row per file: the file name,
  its full length (read from the file), **In** and **Out** (hh:mm:ss, Out 00:00:00 means to the end of
  the file), how long it plays, and **Airs 10:00:30 to 10:02:30**. The files are placed one after
  another, starting after the selected row, after the last item of the day, or at a time you type, and
  every row's air time is recomputed instantly when you change In, Out, the start choice or the time.
  Times are in the PC's zone. You can also drag files from Explorer onto the table (the same preview opens).
- **In and Out points**: play only part of a file, for example from 02:00 to 04:00. The item's length
  becomes out minus in (you can still shorten the slot in Edit). The picture starts exactly at the in
  point, also after an OBS restart (it lands where the clock says, in point plus time into the slot).
  The item stops at its slot end or its out point, whichever comes first, then the filler plays until the
  next item. Copy day and Copy time range carry the in and out points. The Source column shows
  `[0:02:00 to 0:04:00]` for such items.
- **Add live block**: pick an OBS scene, a start time and a length. At the start OBS switches its
  program to that scene, at the end it returns to the "EVO TV Playout" scene.
- **Edit / Delete**: Edit changes title, file or scene, day, start time, length, and for files the In
  and Out points. It shows the file length, a live line "Airs HH:MM:SS to HH:MM:SS" and an orange
  warning when the item now overlaps another one. Changing In or Out sets the length to out minus in.
  Start times never move by themselves.
- **Chain times from here**: select a row. Every later item that day starts when the one before ends.
- **Copy day**: copy the whole day onto a range of days, with weekday ticks. Replace empties the
  target days first, Add keeps what is there.
- **Copy time range**: copy the items that START between two times (for example 08:00 to 12:00) onto
  other days, at the same clock time or at a new start time. "Move the start of the range to a new
  time" moves the range start (the "from" time) to that time, so every copied item shifts by the same
  amount (range 08:00 to 14:00 moved to 20:00 shifts everything by 12 hours). Replace removes only the
  target items that start inside the target window. A range can run past midnight (20:00 to 02:00).
- **Clear day**: removes every item on the shown day, after asking.

A file longer than its slot is cut at the slot end. A file shorter than its slot is followed by the
filler. If two items overlap, the later start wins at its start and both rows say "Overlaps".

## Automation

Press Automation on. The plugin creates the scene "EVO TV Playout" (filler, Player A, Player B) and
puts it on program. Put overlays (logo, score bug) in that scene ABOVE the three EVO TV sources; they
stay on top. Pressing Automation off stops the players and leaves the scene to you.

With Automation off, the three EVO TV sources are always hidden and stopped, also right after OBS
starts and after a scene collection change, even if a collection was saved with one of them visible.
The plugin never shows or plays anything while Automation is off, and it never changes the program
scene on its own in that state. To play a file by hand, use your own source.

A player that is made visible must actually play: if it is still stopped 0.6 s after a take, the
plugin starts it (log line "starting it (kick n)", at most 3 per take) and seeks again. This covers
OBS not restarting a source whose scene was already active.

The next file with an in point is opened and held on the in point 3.5 s before it airs (and 0.9 s
before a cut back from a live scene for any file), so the take shows the in point from its first frame.
The log line `preroll at in point time=... in=...` shows where it was held (within 150 ms).

Crash recovery: Automation stays on in the settings. After an OBS restart, or after switching
Automation off and on, the item that should be on air starts again at the right point in its file
(measured within about 0.3 s in the test, always under 1 s).

## Settings

- Filler video: loops in gaps and after a short file.
- Filler title: what EVO TV shows while the filler plays (default "EVO TV").
- EVO TV address (default https://api.evotv.co), Stream id, Playout secret. The secret is stored
  encrypted with Windows DPAPI for this Windows user and never as plain text. Reporting happens only
  while OBS is streaming. A failed report retries after 2, 5 and 15 seconds, newest wins.

A rundown file that cannot be read is never overwritten: it is renamed `rundown.json.corrupt-<time>`,
the last good copy (`rundown.json.bak`) is loaded instead, and a message in the dock says what
happened. If the file cannot even be renamed, saving is switched off until OBS restarts.

If you edit the title or length of what is on air, EVO TV is told again at once (while streaming).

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
- Studio Mode: a live block switches the program with preview then transition, and the cut back
  works (walked in portable OBS 33.0.3, see docs/screenshots 19 to 21). OBS keeps a copy of the
  selected scene as the preview in Studio Mode. Do not select the "EVO TV Playout" scene in the
  Scenes list while Studio Mode is on, and never press Transition with it in the preview: that
  copy is not the scene the plugin drives and shows a stale picture. Switching Automation off and
  on while that scene was selected in Studio Mode showed a black program in the test; the stopped
  player kick above fixed the stopped player, the program view of the copy was not investigated
  further. Safest: leave Studio Mode off on the streaming PC, or keep the playout scene out of the
  preview.
- Drag and drop from Explorer was not driven by the test harness (needs a real Explorer window).
