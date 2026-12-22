# EVO TV Playout (OBS plugin)

Runs the EVO TV channel from a schedule you set by hand inside OBS. It plays video files stored on
the streaming PC, switches to a live OBS scene when a live block starts, plays a filler video in
the gaps, and tells EVO TV what is on air. It replaces ffplayout on Windows.

Tested on OBS Studio 33.0.3 (portable). Built against libobs 31.1.1 and Qt 6.8.3, so the same DLL
loads on OBS 32 and 33.

## Install

Download the one zip from the latest release: https://github.com/Layott/evotv-obs-playout/releases/latest/download/EVO.TV.Playout.zip
(no sign in needed; the same zip is in `release/EVO TV Playout 7 December 2026/`, newest revision). Unzip, close OBS,
double-click `EVO TV Playout Setup <version>.exe`, follow the steps; `Install guide.html` explains every
screen, the first-run settings and troubleshooting. Setup checks OBS (and its version), that OBS is closed, the Microsoft
Visual C++ runtime (installs it quietly when older than 14.50.35719) and Windows Media Foundation, installs the plugin
for OBS 32 and 33 (or into a portable or custom OBS folder), keeps the schedule on upgrade and uninstall, and registers
an uninstaller in Apps and Features. The `Manual install` folder in the zip is the fallback.

Rebuild the zip with one command: `node tools/package.mjs` (rebuilds the DLL, compiles installer/EVOTVPlayout.iss with
Inno Setup 6, builds the guide, writes the zip; `--rebuild` overwrites a revision that was never sent, `--revision N
--note "date"` makes the next one). Checks: `node tools/check.mjs package guide installer`.

Developer install without Setup: `powershell -File tools\install.ps1` (add `-Target <obs folder>` for a portable OBS).
Start OBS and open `Docks > EVO TV Playout` once, the dock stays after that (from 0.4.1; earlier versions came up hidden
after every start).

## The dock

- Top strip: what is on air (title, times, time left), what is next, and the Automation button.
- Day bar: previous day, date picker, next day, Today. The line under it names the time zone used,
  the PC's own zone. All times are in that zone.
- Three tabs: **Day list** (the table below), **Week** and **Month** (the calendar, see "Calendar").
- Table: Start, End, Length, Title, Source, State. States are Aired, On air, Next, File missing,
  Cannot open the file, Overlaps, Set length. Double-click a row to edit it.
- Orange warning line under the strip when the PC clock is wrong, see "PC clock check".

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
  `[0:02:00 to 0:04:00]` for such items. An Out past the end of the file, or an In at or after the Out,
  is refused (Add files and Edit say which row) instead of being fixed silently. The length of a file is
  read again when you open Edit, and the plugin measures the file on air once per take: if the file on
  disk is no longer the length that was stored (it was replaced), the log says `file length differs` and
  the stored length is corrected.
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
- **Repeat until** (in Copy day and Copy time range): choose "Repeat: every N days after this one,
  until a date" instead of picking days. 7 means the same weekday every week. The dialog says how many
  days it will write, first and last. The most one copy writes is 400 days.
- **Copy week**: pick the day a 7 day block starts on (any weekday), then "onto the following N
  weeks" or "every week until a date". Replace empties the 7 days of every target week first, Add keeps
  what is there. The dialog counts the items in the block, the items it will write and the items Replace
  will remove. Times of day are kept, also across a clock change.
- **Copy month**: pick a month and how many following months to fill. Two ways to line the days up,
  explained in the dialog: **Same dates** (the 5th goes onto the 5th; a 29th, 30th or 31st that the
  target month does not have is skipped) and **Same weekdays** (the 2nd Tuesday goes onto the 2nd Tuesday;
  a 5th Monday, Tuesday and so on that the target month does not have is skipped). Skipped days that
  held items are listed in the dialog before you press OK and again after. Replace empties each whole
  target month first, Add keeps what is there.
- **Clear day**: removes every item on the shown day, after asking.

All the copies write in one step, so the dock and the calendar redraw once. A copy that would remove
anything (Replace over days that have items) or write 100 items or more is counted first and asks you
to confirm the numbers ("writes N items on D days ... Replace removes R items ... There is no undo").

A file longer than its slot is cut at the slot end. A file shorter than its slot is followed by the
filler. If two items overlap, the later start wins at its start and both rows say "Overlaps".

## Publishing the schedule to a website

The plugin can send the schedule to any website that follows the open contract in `docs/PLAYOUT-API.md`
(evotv.co is one of them), so the site's TV guide always matches what the plugin will air. It does not matter
which platform you stream to: the stream itself is set in OBS; this only sends the guide.

**Connect to evotv.co**

1. In the EVO TV admin, under **Streams > Playout keys**, an authorised person creates a **playout key** for the channel (the key decides which
   channel it may write; it is shown once).
2. In the dock press **Settings**, under **Send to websites** press **Add**.
3. Name: EVO TV. Website address: `https://evotv.co` (the address the EVO TV admin shows next to the key).
   Paste the key into **Playout key**. The field is write only: after saving it shows only the last 4 characters.
4. Press **Test connection**. It must say "Connected to <channel> as <key label>". If it shows a refusal, the
   words are the website's own (for example the key was revoked).
5. Leave **Send the schedule** and **Send what is on air now** ticked, choose **Days ahead to send** (14 by default,
   62 at most) and press OK.

**What is sent.** For every enabled destination: the schedule from today 00:00 (PC time) for the chosen number of days,
as UTC times, replacing what the site holds for that window; and, while OBS is streaming, what is on air now
(and "off air" when streaming stops). Each programme carries a title, a subtitle, `file` or `live`, a start, an end and
an id and the time that programme was last changed (`updatedAt`); the request carries `generatedAt`, the moment the snapshot was
taken (for a later two way sync: the latest change wins per programme). File paths, folders, OBS scene names and your Windows
user name are never sent. Where two items overlap, what airs is what is sent (the later
start wins, as on air), and an item with no length yet is left out.

**When.** Five seconds after the last change to the schedule (a burst of edits is one send), when OBS has loaded, every
10 minutes, and when you press OK in Settings. A failed send is tried again after 2, 5, 15, 60 and 120 seconds
(a "slow down" answer waits as long as the site says); a refusal such as a revoked key is not repeated, because asking
again changes nothing; the next change or the 10 minute timer tries afresh. A newer send replaces an older one that is
still waiting. Removing or switching off a destination in Settings cancels any retry waiting for it at once. Each
destination is independent: one that fails or hangs never holds up the others.

**What you see.** The dock shows one line per destination, for example
`EVO TV: Schedule: Last sent 10:42, OK   Now airing: Last sent 10:42, OK`, or in orange the plain reason it could not
send. The key never appears in the dock, the OBS log or any file except encrypted (Windows DPAPI, this Windows user).

**Addresses.** https only (the legacy destination too); `http://localhost` and `http://127.0.0.1` are allowed for testing. Redirects are not followed,
so a key is never carried to another address.

**Other websites.** Give the site's developer `docs/PLAYOUT-API.md`; once it implements `POST /api/playout/v1/schedule`,
`POST /api/playout/v1/now-airing` and `GET /api/playout/v1/whoami`, add it as another destination. You can have several.

**Settings from the first version.** A v0.1.0 settings file (EVO TV address, stream id, secret) is converted on the first start
into one destination named "legacy EVO TV (now airing only)". It keeps calling the old endpoint
`/api/internal/now-airing` with the old body, exactly as before, and does not send the schedule. The old file is kept as
`settings.json.v0.1.0.bak`. To send the schedule too, add a new destination with a playout key and remove the legacy one.

**Change times.** Every schedule item remembers when it was created or last edited (`updatedAt`; a copy is a new item
with a new id and time; a file length measured on air is not an edit). Deleted items are kept as tombstones (id and
time) for 30 days in `rundown.json` (version 3; version 1 and 2 files still load and give their items the time of the
file). Two-way sync below is built on these.

## Media list and two-way sync (version 0.3.0)

With these on, the website can plan the channel too: it sees which videos this PC can play, its editors put them on
the schedule, and whatever either side changes reaches the other. Per programme, the latest change wins.

**Shared folders.** In **Settings**, under **Shared folders**, press **Add folder** and pick a folder of videos (for
example `D:AnimeOne Piece`). Only these folders are ever listed, and only their videos (mp4, mov, mkv, ts, m4v,
webm, flv, avi), sub folders included. A folder inside or around one already shared is refused (a file would be
listed twice). Removing a folder asks first; the website then marks its files as missing and keeps its schedule.
Adding the same folder back later gives its files the same ids, so the website's links to shows and episodes survive.

**Per destination**, in its edit window:

- **Share the media list** sends the names, lengths and the path inside the shared folder of every video, plus the
  names of the OBS scenes (so a live block can be planned). Never the videos, never where the folder is on this PC,
  never your Windows user name. Sent when the plugin starts, when a file is added, removed or changed in a shared
  folder (a few seconds after the last change), when a scene is added or renamed, and every 10 minutes if anything
  changed. Lengths are measured once per file and remembered.
- **Two-way sync** keeps the schedule in step both ways (it turns the media list on, and replaces **Send the schedule**
  for that destination). Every 10 seconds the plugin asks the website what changed, takes the changes that are later
  than its own, then sends what changed here (1.5 seconds after an edit). **Days ahead** is how far ahead the two are
  compared. A website programme whose video is on this PC plays that file; one whose video is not here shows **Website
  file, not found on this PC** in the dock and the filler plays instead, until the file appears in a shared folder.
  A website live block switches to its OBS scene; if the scene is not in OBS the row says **Scene missing**.
- The key needs the **library** and **sync** permissions. **Test connection** lists what the key may do and says
  when one is missing. Keys made on evotv.co after 8 December 2026 have all four.

**Who wins.** Each programme is compared on its own, by the time of its last change: the later one is kept on both
sides, whether it is an edit or a deletion. On an exact tie the website's copy stays. A PC whose clock runs ahead
cannot win by it: a time in the future counts as now. A clock that is off still changes which of two edits made close
together counts as later, so keep **Set time automatically** on in Windows; the dock warns when the PC clock is more than
2 seconds off from the website. Rows changed by the website show **From website** in the dock
for a short while.

**Offline.** Edits made while the website cannot be reached (or OBS is closed) are kept and sent when it can be:
what is still to send is worked out from the schedule itself, so it survives a restart. The dock then says, for
example, `Two-way sync: Offline, 3 changes waiting`. A change the website refuses is named in the dock, left out, and
sent again after it is edited (or after the website gets a new media list, in case it only lacked a scene). A
programme that cannot be sent at all (a file whose length is not known yet, or longer than 72 hours) is counted in the
same line. A live block is sent only once the website has the media list with its scene. When the website moves a
programme further ahead than **Days ahead**, it leaves this schedule until the compared days reach its new date.

**What you see.** One line per destination, for example
`EVO TV: Two-way sync: Synced 10:42   Media list: 120 file(s) shared, sent 10:40   Now airing: Last sent 10:42, OK`.

**Proven** (8 December 2026): against the evotv.co server code itself running on this PC, and against the contract
mock: see `GATES.md` G43 to G48. Not proven yet: the office PC with the real library, a real evotv.co key (production
was never written to in tests), more than a few hundred files.

## Updates: the Install update button (version 0.4.0)

The plugin asks GitHub for its latest release (https://api.github.com/repos/Layott/evotv-obs-playout/releases/latest,
read only, no key or account) 15 seconds after OBS has loaded and then every 24 hours. When that release is newer than
the plugin, the dock shows **Update x.y.z available** and an **Install update** button. Nothing is downloaded or
installed until someone presses it; there is no automatic update.

Pressing Install update:

1. While OBS is streaming or recording it refuses ("Stop streaming first"): installing closes OBS, which would end the
   stream. Press it again when the channel can go off air for about a minute.
2. Downloads `EVO.TV.Playout.zip` from the release (GitHub sends it from its file host; every redirect must be https)
   into `%TEMP%\evotv-playout-update\<version>`, and checks its SHA-256 against the digest GitHub publishes for that
   file. A file that does not match, or is bigger than GitHub says, is thrown away and the dock says why, in orange.
3. Unpacks only the Setup from the zip (Windows' own `tar.exe`) and checks that its file version is the release's.
4. Asks: OBS will close, the update installs and OBS opens again; schedule, settings and playout keys are kept. With the
   standard install (made by Setup for all users) Windows asks for permission once.
5. Copies `evotv-playout-updater.exe` (a small helper in the plugin's data folder, no runtime DLL needed) to the temp
   folder, starts it, and closes OBS. The helper waits for OBS to exit (at most 10 minutes, otherwise it installs
   nothing), runs the Setup silently for the same OBS (the standard install, or the OBS folder it lives in with
   `/OBSDIR`, per user or for all users as it was installed), writes `update-result.txt` in the plugin's settings folder,
   and opens OBS again with the arguments it had (never `--startstreaming`).
6. At the next start the dock says **Updated to x.y.z**, or why the update did not install (Setup's exit code, and the
   Setup log path in the OBS log).

The schedule (`rundown.json`), settings and DPAPI encrypted keys live in the plugin's settings folder, which Setup never
touches, so an update keeps them. The dock must be open to see the offer (`Docks > EVO TV Playout`). A copy put in place
by hand somewhere Setup does not install refuses to update itself and says so. Log lines: `update checks: ...`,
`update check N: ... available` or `up to date`, `update refused while streaming`, `update zip verified`, `update
checksum mismatch`, `update helper started`, `update result: ...`; the helper writes `helper.log` and Setup `setup.log`
next to the download.

Proof: `node tools/check.mjs update-unit update-helper` (rules and helper), and `node tools/update-test.mjs` then
`check.mjs update-e2e`: a copy of the portable OBS on this PC, a fake GitHub on 127.0.0.1 (the only feed the plugin
accepts besides GitHub, through `EVOTV_UPDATE_FEED`, which must be a loopback address), the current version installed
by its Setup and a throwaway next version offered. Not proven by a test: the UAC prompt of an all users install (needs a
person to press Yes).

## XMLTV file

Tick **Also save the schedule as an XMLTV file**, choose a folder and a channel name. The file
`<channel>.playout.xml` (for example `evo-tv.playout.xml`) is written on the same triggers as the publishing, through a
temporary file and a rename, so a program reading it never sees half a file. Standard XMLTV: one `<channel>`, one
`<programme start stop channel>` per programme with `<title>` and `<sub-title>`, times like `20261208190000 +0100`
(the PC's time zone offset at that moment). Any program that reads XMLTV (Kodi, Jellyfin, Plex, Emby, TV guide
websites) can use it. It needs no website and no key.

## Calendar

The **Week** and **Month** tabs show the schedule at a glance. Every day is a filled cell (no grid
lines): the day number, how many items start that day, the first start and the last end, and
warnings in orange or red: a gap of at least the threshold between one item ending and the next
starting ("gap 1h00"), items that overlap, an item with no length, and files that are missing. In the
month a cell that is too small for the words shows a flat dot instead (orange for gap, overlap or no
length, red for a missing file); hover a cell for the full sentence. Today is the solid blue cell, the
day open in the day list is tinted. **Click a day to open it in the day list.** Previous, Next and
Today move by a month or a week. "Warn about gaps of at least N min" (default 5) is saved in the
settings. The week view lists the items of each day. Weeks start on Monday.

## PC clock check

Timing follows the PC clock and time zone. Every 30 minutes and at start the plugin sends a HEAD
request to the EVO TV address and compares the HTTP `Date` header with the PC clock (allowing for the
round trip and the header's whole seconds). If the PC is more than 2 seconds off, the dock shows
"PC clock is N s off. Turn on Set time automatically in Windows." The plugin never changes the system
clock. With no EVO TV address set it skips the check without saying anything.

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

## Recovery after a stop or a crash

The program always follows the wall clock. Automation stays on in the settings. If the stream goes off
at 2:05 and you come back and start it at 2:07, the program is where the schedule says 2:07 is, not
where it stopped. After an OBS restart, or after switching Automation off and on, the item that should
be on air starts again at the right point in its file (measured within about 0.3 s, always under 1 s).

Two settings (Settings dialog, "Recovery"):

- **Start streaming again after a crash or power cut** (on by default). The plugin remembers that OBS
  was streaming (set when streaming starts, cleared by a clean Stop Streaming or a clean exit). If OBS
  is started and that mark is still set, the last session ended without a clean stop, so once
  Automation has put the right item on air the plugin starts streaming by itself (about 2 seconds
  later). If the network is not up yet it tries again every 15 seconds for about 5 minutes. It does
  nothing if Automation is off. A Stop Streaming you press yourself (or closing OBS) clears the mark, so
  a stream you stopped on purpose is never started again. It cannot loop: after 3 restarts in a row that
  did not stay up for 10 minutes, the plugin stops restarting the stream, logs why and tells you in a
  message box; the count resets once streaming has stayed up for 10 minutes or you stop it yourself.
  Log lines: `the last session ended while streaming`, `restarting the stream after an unclean stop`,
  `not restarting the stream`.
- **Open OBS when Windows starts** (off by default). Puts a shortcut in your own Startup folder
  (`%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\EVO TV Playout (OBS).lnk`), no admin
  rights, no registry, no scheduled task. It points at the OBS that loaded the plugin and starts it in
  OBS's own folder with `--disable-shutdown-check` (what it does: after a crash OBS normally asks "run in
  safe mode?" on the next start and waits for an answer, and with nobody at the streaming PC that would
  keep the channel off; with the flag OBS just starts normally and loads this plugin) and, when the box
  above is ticked and Automation is on, `--startstreaming` (so the channel also comes back after a clean
  Windows restart, even if you had pressed Stop Streaming before shutting down: leave the box off if you
  do not want that). The shortcut only exists while the setting is ticked; unticking it removes it. Environment variables
  for testing: `EVOTV_STARTUP_DIR` writes the shortcut to another folder, `EVOTV_STARTUP_DRYRUN=1` only
  writes the description to the log.


## Settings

- Filler video: loops in gaps and after a short file.
- Filler title: what EVO TV shows while the filler plays (default "EVO TV").
- Send to websites: a list of destinations (Add, Edit, Remove). See "Publishing the schedule to a website" below.
- Also save the schedule as an XMLTV file: a folder, a channel name and how many days ahead. See "XMLTV file".

A rundown file that cannot be read is never overwritten: it is renamed `rundown.json.corrupt-<time>`,
the last good copy (`rundown.json.bak`) is loaded instead, and a message in the dock says what
happened. If the file cannot even be renamed, saving is switched off until OBS restarts.

If you edit the title or length of what is on air, every destination is told again at once (while streaming).

Files live in `%APPDATA%\obs-studio\plugin_config\evotv-playout\`: `rundown.json` (kept with a
`rundown.json.bak`) and `settings.json`. Items that ended more than 60 days ago are dropped on start.

## Log lines

`[evotv-playout] take item=... reason=boundary scheduled=... actual=... late=...ms`, `take filler ...`,
`live switch`, `live return`, `resume item=... diff=...`, `now-airing destination=... status=...`, `publish schedule destination=... status=...`, `xmltv written programmes=...`, `settings from v0.1.0 migrated`, `streaming started at <ms>`,
`streaming stopped at <ms>`, `clock check offset=... ms`, `wrote startup shortcut ...`,
`studio mode: moved the preview off the playout scene ...`.

## Build and test

CMake is not on PATH here; use the one in Visual Studio Build Tools. Tests: `ctest` or
`node tools/check.mjs unit publish`. Several destinations at once, a failing one, a removal while a retry waits and the exit
time: `node tools/publish-multi-test.mjs run` (remove "Site B" in Settings by hand, then `removed` and `stop`), then `node tools/check.mjs publish-multi`. Live proof on a portable OBS: `node tools/make-test-clips.mjs`,
`node tools/prepare-live-test.mjs`, `node tools/live-test.mjs main`, then `node tools/check.mjs takes black live resume nowairing`.
Newer proofs: `node tools/recovery-test.mjs stop` and `crash` (then `check.mjs recovery-stop recovery-crash`),
`node tools/small-tests.mjs clock` and `startup` (then `check.mjs clock startup`), `node tools/studio-test.mjs`
(then `check.mjs studio`), `node tools/seed-calendar.mjs` and `node tools/ui-launch.mjs` for a hand walk.
The recovery and Studio Mode tests press Start and Stop streaming through obs-websocket of the portable
OBS only. `tools/portable-ws.mjs` switches it on in the portable config with a fresh random password for
the run and switches it off again when the test ends (also on Ctrl+C); `node tools/portable-ws.mjs off`
forces it off and `node tools/check.mjs websocket-off` fails while it is on. The plugin, the install
script and the operator part of this guide never use or ask for it, and an operator must not enable it.
`node tools/small-tests.mjs streak` (then `check.mjs streak`) proves the crash loop guard.
Media list and two-way sync: `node tools/check.mjs sync` (unit tests); `node tools/sync-test.mjs main` against the contract
mock (then `check.mjs sync-live sync-privacy`); and against the evotv.co server code itself, run locally (backend repo:
`docker compose -f deploy/docker-compose.dev.yml up -d`, `pnpm db:migrate`, `pnpm dev`, a local account made admin with
`scripts/promote-admin.ts`): `EVO_ADMIN_EMAIL=... EVO_ADMIN_PASSWORD_FILE=... node tools/sync-real-test.mjs` (then
`check.mjs sync-real`). It refuses any address that is not loopback, so production is never written to.

## Known limits

- The cut back from a live scene is held on the first frame of the next file by a short pre-roll.
- A manual scene switch by the operator is respected: a file stopped early is taken again at the right point.
- Studio Mode: fixed on 8 December 2026 (it used to show a stale or black program). The cause is OBS's
  own "Duplicate Scene" option (on by default): in Studio Mode every transition puts a private copy of
  the scene on program, and the copy keeps the layer visibility it had at that moment, so layers shown
  later by the plugin never reached the picture (a cold start was black for the whole first item, and a
  second file kept showing the first). Now, after every layer change the plugin sends the playout scene to
  program again so that OBS takes a fresh copy, and while Automation is on it moves the preview off the
  playout scene whenever someone selects it there (log line `studio mode: moved the preview off the
  playout scene`). Proven in portable OBS 33.0.3 (docs/screenshots 39 to 43, `tools/studio-test.mjs`).
  Consequences: with a Fade transition the program fades from the playout scene to itself at every
  take, so use Cut; you cannot keep the playout scene in the preview while Automation is on. Not tested:
  Studio Mode with "Duplicate Scene" switched off by the operator (the extra transition does nothing in
  that case, it is a no-op), the T-bar, and turning Studio Mode on while Automation is already running.
- Timing check of the PC clock needs the EVO TV address to answer a HEAD request with a Date header
  (any web server does). Behind a proxy that strips Date it stays silent.
- "Open OBS when Windows starts" was proven by writing the shortcut to a temp folder and reading it
  back (and by a dry run); the real Startup folder was never written on the test PC.
- Drag and drop from Explorer was not driven by the test harness (needs a real Explorer window).

Publishing proofs (G35 to G39): `node tools/mock-site.mjs` is a local stand-in for a website that follows the contract
(it never talks to anything but the loopback address). `node tools/publish-test.mjs legacy` (v0.1.0 settings file) and
`node tools/publish-test.mjs new` (a destination with a key plus the XMLTV file; edit the schedule in the dock, run
`revoke`, `unrevoke`, then `stop`) fill `_test`, then `node tools/check.mjs publish contract publish-legacy publish-live xmltv`.

Publishing limits: the window starts at today 00:00 PC time and the contract wants every programme to START inside it, so an
item that started yesterday evening and runs past midnight is not in today's list (its tail is not sent). The XMLTV file has
no DOCTYPE line (a program that validates against `xmltv.dtd` must be given the DTD itself); it is well formed and uses only
the DTD's elements. The "off air" message at the end of a stream is best effort: at OBS exit the plugin waits at most 1 s
for it. Only the schedule and now airing are sent; nothing is read back from a website (one way).
