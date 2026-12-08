# Changelog

Every release is `vMAJOR.MINOR.PATCH`: MAJOR when something breaks for people or systems outside, MINOR when there is
something new to see or use, PATCH for fixes only. The section headings below say which kind each release was.

## 0.4.0 (not released yet)

### Added

- **Install update button.** The plugin asks GitHub for its latest release at OBS start and every 24 hours. When it is
  newer, the dock shows "Update x.y.z available" and an Install update button; nothing installs by itself. Pressing it
  downloads the release zip, checks its SHA-256 against the digest GitHub publishes, refuses while streaming or
  recording, then (after a yes) closes OBS; a small helper (`evotv-playout-updater.exe`) runs the Setup silently for the
  same OBS and opens OBS again. Schedule, settings and playout keys are kept. See README, "Updates".

### Internal

- The OBS log names how many programmes, destinations and readable keys were loaded at start.
- Tests: `tools/update-test.mjs` (end to end with a fake GitHub on 127.0.0.1 and a copy of the portable OBS),
  `tests/update-tests.cpp`, the helper's `--self-test`; `check.mjs https` also asks the real GitHub feed.

## 0.3.1 (8 December 2026)

### Fixed

- https works inside OBS. Before this every request to an https website failed with "TLS initialization failed", because
  OBS ships without Qt's TLS support. The plugin now carries it (Windows' own Schannel).

## 0.3.0 (8 December 2026)

### Added

- Media list and two-way sync: shared folders, the website sees the videos by name and length, programmes planned on
  either side reach the other, latest change wins, offline edits sent later.

### Fixed

- Settings scrolls on smaller screens, so OK and Cancel are always visible.

## 0.2.0 (8 December 2026, released together with 0.3.0)

### Added

- Publish the schedule to any website that follows the open playout contract (docs/PLAYOUT-API.md), a playout key per
  website, and an optional XMLTV file.

## 0.1.0 (7 December 2026)

### Added

- First release: plays a hand-set dated schedule inside OBS (files, live blocks, filler), reports what is on air, Setup
  with prerequisites and an uninstaller.
