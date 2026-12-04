---
title: Project page abort (0xc0000409) on .3mf files containing Auxiliaries/
status: open
type: implementation
assignee: ""
blocked-by: []
---

# Project page abort (`0xc0000409`) on `.3mf` files containing `Auxiliaries/`

## Question

Diagnose and fix the pre-existing fork-local abort (`0xc0000409`, `STATUS_STACK_BUFFER_OVERRUN` /
CRT fail-fast in `ucrtbase.dll`) when opening the **Project** page on any `.3mf` archive that
carries an `Auxiliaries/` directory.

This defect was discovered during [ticket 02](02-security-hand-ports.md#gaps) and reproduced on
the pre-change portable package (`build/package/OrcaSlicer_2.5.0-pnp_windows_x64/`), confirming it
is pre-existing and not an upstream pick regression. It also blocked the click-through
verification of ticket 02's accessory-open restriction (`desktop_open_project_attachment` /
`is_safe_to_open_file_name`).

## Scope

1. **Reproduce & isolate root cause:**
   - Build a minimal `.3mf` fixture containing an `Auxiliaries/` entry (e.g. a benign `.txt`
     attachment and an unsafe/traversal attachment).
   - Open it in `orca-slicer.exe` and navigate to the **Project** tab to reproduce the
     `0xc0000409` abort in `ucrtbase.dll` (inspect crash dump / stack trace, `Project.cpp`,
     `Auxiliary.cpp`, `AuxiliaryModel`, and `resources/web/model/`).
2. **Fix the abort:**
   - Eliminate the CRT fail-fast / invalid parameter / uncaught exception / buffer issue while
     preserving backward compatibility with `.3mf` archives containing `Auxiliaries/` (and
     preserving ticket 02's path-containment and safe-extension guards).
3. **Regression test:**
   - Add a targeted Catch2 test covering the failing code path (auxiliary extraction / model
     loading / path handling) so the crash cannot regress silently.

## Verification

1. `xmake build -j2 OrcaSlicer_app_gui` green.
2. `xmake test` — all 7 Catch2 suites green, including the new regression test.
3. Live GUI walkthrough with screenshots in `docs/UpstreamSyncMap/assets/30/`:
   - Open a `.3mf` containing `Auxiliaries/` and switch to the **Project** tab → page loads
     cleanly without aborting and lists the auxiliary files.
   - Click-through verify ticket 02's accessory-open guard: a benign attachment inside the
     auxiliary root opens cleanly, while an executable/unsafe attachment prompts for confirmation
     and a path-traversal entry is refused.
   - Clean app exit with no new crash dump.

## Done when

Root cause is fixed on `pnp/main`, regression test passes in `xmake test` (7/7), Project page
loads `.3mf` files with `Auxiliaries/` cleanly in a GUI walkthrough with screenshots, and ticket
02's accessory-open click-through gap is closed.
