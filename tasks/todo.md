# EVO TV Playout, OBS plugin: plan

Asked 7 December 2026 by the owner, in session (see `tasks/inbox.md` rows 1 to 3).

## What it is

A native OBS Studio plugin (C++, Qt dock) that runs the EVO TV linear channel from a dated
schedule set by hand inside OBS, playing video files stored on the streaming PC itself.

Targets: OBS 33.0.3 (office PC) and OBS 32.1.2 (this PC). Built against libobs 31.1.1 and
Qt 6.8.3 from the official plugin template, so one DLL loads on both (Qt 6 and libobs keep
backward binary compatibility; OBS 33 ships Qt 6.11.1).

## The model (owner hard rule, "build through models")

**Rundown** owns the dated schedule: one item = fixed start (UTC ms), planned length, a file
or a live scene, title, subtitle. Only `Rundown` writes items; the dock, the dialogs and the
engine all go through it.

Why the rundown lives on the streaming PC and not in the EVO TV database: the files are
there, and the channel has to keep airing and stay editable when the website is down (it was
dark from 7 September to 30 November 2026). EVO TV keeps a copy for the TV guide; every
change is pushed to it (rule 5, "reaches every copy"). The weekly `epg_slots` pattern stays
owned by the backend.

## Behaviour

- Times are fixed and set by hand. Items never move unless the operator moves them.
- Gap between items: the filler plays. A file shorter than its slot: filler after it ends.
  A file longer than its slot: cut at the slot end. Two items overlapping: the later start
  wins at its start time, and both rows are flagged.
- Live item: switch the program scene to the chosen scene at its start, back at its end.
- Copy day: one day onto one or more target days (date range plus weekdays), replacing the
  target day or adding to it.
- Copy time range: the items starting inside [from, to) on one day onto target days, at the
  same clock time or a new start time, replacing whatever overlaps the target window or not.
- Chain times: from a chosen row, each item starts when the previous one ends.
- Automation off and on again (or OBS restarted): the item that should be on air resumes at
  the right point in the file.
- Every change of what is on air calls `POST /api/internal/now-airing` (exists in the
  backend), so the website and app show what is really on.

## Pieces

1. `src/rundown.*`: the model, pure Qt Core, unit tested without OBS.
2. `src/media-probe.*`: file length through Windows Media Foundation (no FFmpeg link: OBS
   32 ships avformat-61 and OBS 33 avformat-62, so linking either breaks the other).
3. `src/playout-engine.*`: the scene, two players A/B, the filler, the clock.
4. `src/playout-dock.*`, `src/item-dialog.*`, `src/copy-dialog.*`, `src/settings-dialog.*`.
5. `src/now-airing.*`: the HTTP call, `src/secret-store.*`: DPAPI for the playout secret.
6. `tests/rundown-tests.cpp`: copy day, copy range, chain, overlaps, itemAt, JSON round trip.
7. `tools/install.ps1`: copies the build into `C:\ProgramData\obs-studio\plugins\evotv-playout`.
8. Backend (separate repo, separate PR): rundown copy endpoint + TV guide reads it.

## Verification

- Unit tests (ctest).
- Load in portable OBS 33.0.3 (`_tools/obs-33.0.3-portable`, isolated config) and record the
  program output; cut times read off the recording with ffprobe against the rundown.
- Screenshots of the dock in OBS.

## Status log

- 7 Dec 2026: existing plugins checked first (owner asked); none does fixed dated times with
  copy day / copy range. Template cloned, portable OBS 33.0.3 downloaded.
