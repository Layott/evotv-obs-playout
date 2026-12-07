# Work log

What has been built, when it was asked, and where the ask came from (owner rule, 21 August 2026).

| Piece | Asked | Where the ask came from | Delivered | Lives in |
|---|---|---|---|---|
| Survey of existing OBS scheduling plugins | 7 December 2026 | owner, in session (inbox #3) | 7 December 2026, in session | `tasks/todo.md` status log |
| EVO TV Playout OBS plugin (rundown, engine, dock, dialogs, now-airing, DPAPI secret) | 7 December 2026 | owner, in session (inbox #1 and #2), via the team lead's brief | 7 December 2026, branch feature/obs-playout-plugin | `src/`, `tests/`, `tools/`, `README.md`, `docs/screenshots/` |

## Tools installed for this work

| Tool | Why | Where | Remove |
|---|---|---|---|
| OBS Studio 33.0.3, portable zip (official GitHub release) | test the plugin on the office PC's exact OBS version without touching this PC's own OBS 32.1.2 | `EVOTV-PLATFORM/_tools/obs-33.0.3-portable` (zip beside it) | delete the `_tools` folder |
| OBS plugin template (obsproject/obs-plugintemplate, commit 3e7d7ac) | official build scaffolding for OBS plugins | this repo, history reset | n/a |

## Asked and not built yet

| Piece | Asked | Where | Why not yet |
|---|---|---|---|
| Backend copy of the rundown for the TV guide (G16) | 7 December 2026 | plan in tasks/todo.md | outside the plugin brief |

## Exists but must not ship

| Piece | Why |
|---|---|
