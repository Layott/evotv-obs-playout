# Work log

What has been built, when it was asked, and where the ask came from (owner rule, 21 August 2026).

| Piece | Asked | Where the ask came from | Delivered | Lives in |
|---|---|---|---|---|
| Survey of existing OBS scheduling plugins | 7 December 2026 | owner, in session (inbox #3) | 7 December 2026, in session | `tasks/todo.md` status log |
| EVO TV Playout OBS plugin (rundown, engine, dock, dialogs, now-airing, DPAPI secret) | 7 December 2026 | owner, in session (inbox #1 and #2), via the team lead's brief | 7 December 2026, branch feature/obs-playout-plugin | `src/`, `tests/`, `tools/`, `README.md`, `docs/screenshots/` |
| Review, fixes and hand walk of the plugin (rundown load safety, automation-off start, collection change, stopped player kick, on-air re-report, dock hand walk, HANDOVER.md) | 7 December 2026 | team lead's brief in session, relaying the owner | 7 December 2026, branch feature/obs-playout-plugin | `src/`, `tests/`, `docs/HANDOVER.md`, `docs/screenshots/05` to `21`, `GATES.md` |
| In and out points per file item, live air-time preview in Add files and Edit | 7 December 2026 | owner, in session (inbox #4), via the team lead's message | 7 December 2026, branch feature/obs-playout-plugin | `src/rundown.*`, `src/playout-engine.*`, `src/dialogs.*`, `src/playout-dock.*`, `tests/rundown-tests.cpp`, `docs/screenshots/22` to `26` |
| Recovery (restart streaming after a crash, Startup shortcut), plan ahead (Copy week, Copy month, Repeat until), calendar views, PC clock check, Studio Mode fix | 7 December 2026 | owner, in session (inbox #5 to #8) and the Studio Mode limit in docs/HANDOVER.md, via the team lead's brief | 8 December 2026, branch feature/obs-playout-plugin | `src/rundown.*`, `src/calendar-view.*`, `src/clock-check.*`, `src/startup.*`, `src/dialogs.*`, `src/playout-dock.*`, `src/playout-engine.*`, `src/plugin-main.cpp`, `tests/rundown-tests.cpp`, `tools/recovery-test.mjs`, `tools/studio-test.mjs`, `tools/small-tests.mjs`, `docs/screenshots/27` to `47` |
| Review and fixes of inbox rows 4 to 8 (websocket off and scripted, crash loop guard, shortcut follows automation, copy confirmation, In/Out validation, file length check, epoch guard, scale fix, studio-extra proofs) | 8 December 2026 | team lead brief "Review plugin rows 4 to 8", session `plugin review` | 8 December 2026, branch feature/obs-playout-plugin | `tools/portable-ws.mjs`, `tools/studio-extra.mjs`, `src/plugin-main.cpp`, `src/rundown.*`, `src/dialogs.cpp`, GATES G26 to G31, docs/screenshots 48 to 57 |
| Installer package: one zip with EVO TV Playout Setup (Inno Setup), Install guide.html, Read me first.txt, Manual install folder, rebuild script and gates | 8 December 2026 | owner, in session, 8 December 2026: "you are supposed to package a singgle zip, and an installer that has steps and every single thing any PC might need for it to run and indtall." via the team lead's brief | 8 December 2026, branch feature/obs-playout-plugin | `installer/`, `tools/package.mjs`, `tools/installer-test.mjs`, `tools/ui-press.ps1`, `tools/shot-window.ps1`, `tools/standalone.mjs`, GATES G32 to G34, `docs/screenshots/installer-01` to `16`; zip in `release/EVO TV Playout 7 December 2026/Revision 1, 8 December 2026/`. Reviewed and rebuilt in place 8 December 2026 (never sent): 39,125,378 bytes, SHA-256 0A1EB140650472B5843298E6F29E155A6DC53DB7D13192F5137B091505D1D560 (replaces 39,136,321 / 59854C97...; changes: two guide screenshots held a developer user path, the dll carried the build folder in its debug path, Read me first step 1 said copy a folder). Guide screenshots `docs/screenshots/installer-review/guide-desktop-top.png`, `guide-mobile-top.png` |
| Publish the schedule to any website (destinations with playout keys, contract docs/PLAYOUT-API.md), XMLTV export, v0.1.0 settings migration, now airing to the new endpoint with off air, v0.2.0 package (Revision 2) | 8 December 2026 | owner, in session (inbox #12), relayed in the team lead's brief | 8 December 2026, branch feature/publish-schedule | `src/publish-core.*`, `src/publisher.*`, `src/playout-http.*`, `src/now-airing.*`, `src/settings.*`, `src/dialogs.*`, `tools/mock-site.mjs`, `tools/publish-test.mjs`, `docs/PLAYOUT-API.md`, `release/EVO TV Playout 7 December 2026/Revision 2, 8 December 2026/` |
| Review fixes for PR 3: Phase 2 groundwork (updatedAt, tombstones, version 3 rundown), retry timer bug, destination removal cancels retries, https for the legacy destination, multi destination proof, key location in guide and wizard, Revision 2 rebuilt | 8 December 2026 | team lead's brief to the reviewer ("Review plugin publish PR 3") | 8 December 2026, branch feature/publish-schedule | `src/rundown.*`, `src/publisher.cpp`, `src/now-airing.cpp`, `tools/publish-multi-test.mjs`, `tools/check.mjs`, `GATES.md` G41 and G42, `release/EVO TV Playout 7 December 2026/Revision 2, 8 December 2026/` |


## Tools installed for this work

| Tool | Why | Where | Remove |
|---|---|---|---|
| OBS Studio 33.0.3, portable zip (official GitHub release) | test the plugin on the office PC's exact OBS version without touching this PC's own OBS 32.1.2 | `EVOTV-PLATFORM/_tools/obs-33.0.3-portable` (zip beside it) | delete the `_tools` folder |
| Inno Setup 6.7.3 (JRSoftware, winget, already present per-user when this work started) | builds the Setup exe | `%LOCALAPPDATA%\Programs\Inno Setup 6` | `winget uninstall JRSoftware.InnoSetup` |
| Microsoft Visual C++ Redistributable 2015 to 2026 x64, 14.52.37029 (downloaded from https://aka.ms/vc14/vc_redist.x64.exe, resolves to download.visualstudio.microsoft.com; SHA-256 9C02C9ED120F671B900E6B9471D890E3B2414117A7E53F4AE2E855466FA2B7C9; signature Valid, Microsoft Corporation) | bundled in the Setup and in Manual install\Prerequisites; never run on this PC | `installer/prereq/` (not in git) | delete the folder |
| OBS plugin template (obsproject/obs-plugintemplate, commit 3e7d7ac) | official build scaffolding for OBS plugins | this repo, history reset | n/a |

## Asked and not built yet

| Piece | Asked | Where | Why not yet |
|---|---|---|---|
| Backend copy of the rundown for the TV guide (G16) | 7 December 2026 | plan in tasks/todo.md | outside the plugin brief |
| Hand walk of drag and drop from Explorer (G13) | 7 December 2026 | team lead brief ("drag and drop if feasible") | needs a real Explorer window on the owner's screen, not driven |

## Exists but must not ship

| Piece | Why |
|---|---|
| `_test/` (clips, 148 MB long-testsrc.mp4, 56 MB clip-h-timecode-long.mp4, recordings, logs-before-fix) | test artefacts, ignored by git |
| obs-websocket in the PORTABLE OBS config (`_tools/obs-33.0.3-portable/config/obs-studio/plugin_config/obs-websocket`) | now OFF; the tests switch it on with a random password through tools/portable-ws.mjs and off again (8 December review); never in a real OBS profile |
| `release/` (the zip) and `installer/prereq/` (Microsoft runtime) | built output, ignored by git; the Setup is unsigned, so Windows SmartScreen warns (the guide says how to continue) |
| Phase 2 finished and tested: media list from shared folders, two-way schedule sync with evotv.co (latest change wins), shutdown-safe library scan, refusal handling, state prune, real-server end to end test, v0.3.0 package Revision 3 | 8 December 2026 | owner, in session: backend inbox 41 ("let admins be able to set EPG from the website and the plugin picks those videos from the PC") and "yes commit and make sure to thoroughly finish up and test" (plugin inbox 13 and 14) | 8 December 2026, released v0.3.0 (PR #4, #5; https://github.com/Layott/evotv-obs-playout/releases/tag/v0.3.0) | `src/sync-core.*`, `src/sync-service.*`, `src/library-service.*`, `tests/sync-tests.cpp`, `tools/sync-test.mjs`, `tools/sync-real-test.mjs`, `tools/shot-obs.py`, `GATES.md` G43 to G52, `release/EVO TV Playout 7 December 2026/Revision 3, 8 December 2026/` |
