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

## Tools installed for this work

| Tool | Why | Where | Remove |
|---|---|---|---|
| OBS Studio 33.0.3, portable zip (official GitHub release) | test the plugin on the office PC's exact OBS version without touching this PC's own OBS 32.1.2 | `EVOTV-PLATFORM/_tools/obs-33.0.3-portable` (zip beside it) | delete the `_tools` folder |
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