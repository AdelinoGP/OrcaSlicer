---
title: Runner-up crash and UI fixes (deferred ledger triage and port)
status: open
type: implementation
assignee: "antigravity"
blocked-by: []
---

# Runner-up crash and UI fixes (deferred ledger triage and port)

## Question

Triage, applicability-check, and port (or formally reject/defer with evidence) the remaining
runner-up crash and UI fixes recorded under *Deferred — named, not applicability-checked* in
[ledger.md](../ledger.md#deferred--named-not-applicability-checked-ticket-29).

Twelve lower-priority fixes were originally deferred during the 2026-11-25 survey; two
(`176bb6062f` and `8d528b2a8f`) already graduated into [ticket 15](15-devicecore-follow-ups.md)
and landed on `pnp/main`. Ten remain un-measured.

## Candidates

| SHA | Date | Upstream subject | Initial notes |
|---|---|---|---|
| `42009cf385` | 2026-09-24 | `fix: Linux Flatpak crash rendering plate thumbnails while slicing or saving (#15873)` | `GLCanvas3D`; Linux/Flatpak path — unverifiable on Windows |
| `87a5d20d4c` | 2026-09-24 | `fix(gtk): crash at startup when opening a project with Home as the start page (#15876)` | `Tab.cpp`; GTK path — unverifiable on Windows |
| `91db25f2cf` | 2026-11-10 | `Fix crashes when clicking in the Measure tool (#17383)` | Large rewrite (133+/140−); check against current Measure gizmo |
| `24cf1c6bcc` | 2026-10-19 | `Fix Crash Selecting a User Printer Whose Parent Preset Is Not Loaded (#16579)` | Preset selection crash; check interaction with tickets 03 / 15 / 25 / 26 |
| `16efd3458b` | 2026-10-14 | `3mf: claim the backup lock when the backup's state cannot be established (#16431)` | 3MF backup lock reliability |
| `808dd7dff8` | 2026-11-25 | `Fix OBJ import on macOS 13.3 to 14.0 when the UI language uses a decimal comma (#17851)` | macOS-specific locale fix — unverifiable on Windows |
| `3f90d6ccf6` | 2026-11-24 | `Fix printer list hidden by its scrollbar in Export Preset Bundle (#17830)` | UI layout fix in Export Preset Bundle dialog |
| `97e2d0a6e6` | 2026-11-21 | `Notebook: don't hide a page that is also the page being selected #17189 (#17739)` | `Notebook.hpp`; check interaction with [ticket 21](21-lazy-main-window-pages.md) string-notebook port |
| `755af907c6` | 2026-11-24 | `Prevent object selection on mouse up events from pan / rotate (#17432)` | `GLCanvas3D` pan/rotate mouse-up selection guard |
| `91d9cf01d0` | 2026-11-23 | `Fix crash slicing after a printer switch leaves fewer filaments (#17774)` | Check whether defect touches removed `Print::process` / `GCode/` or survives in GUI/Plater; upstream test file absent here |

## Method

1. Measure each commit against current `pnp/main` using the standing ledger rule:
   ```bash
   git show <sha> --format= | git apply --3way --check -v --exclude='tests/*'
   ```
   Inspect actual conflict markers — never trust the exit code alone (standing rule 5).
2. Classify each commit before porting:
   - **Adopted (`CLEAN` or `CONFLICT` hand-port):** cherry-pick or hand-port with `cherry-pick(partial):` / divergence notes, porting or adapting Catch2 tests where feasible.
   - **Rejected (defect absent / substrate removed):** record concrete file/symbol evidence in [ledger.md](../ledger.md) (especially for `91d9cf01d0` if it targets removed native slicing, or `97e2d0a6e6` if already subsumed by ticket 21).
   - **Platform-guarded picks (`42009cf385`, `87a5d20d4c`, `808dd7dff8`):** adopt if clean/low-risk and clearly safe under `#ifdef`, explicitly noting Windows-only build/runtime verification in the ticket gaps.
3. Update [ledger.md](../ledger.md) with one row per SHA (verdict, landed commit or rejection reason, test disposition, divergences).

## Verification

1. `xmake build -j2 OrcaSlicer_app_gui` green (Windows x64, release).
2. `xmake test` — all 7 Catch2 suites green, plus targeted runs for any newly ported tests.
3. GUI walkthrough with screenshots in `docs/UpstreamSyncMap/assets/29/` covering the Windows-reachable adopted fixes (e.g., Measure tool clicks, Export Preset Bundle printer list, pan/rotate mouse-up without unintended object selection, user-printer selection, 3MF backup).
4. Record platform-unverifiable picks (Flatpak, GTK, macOS) and any non-GUI-walked paths explicitly under Gaps.

## Done when

All 10 SHAs are applicability-checked and dispositioned in [ledger.md](../ledger.md), adopted fixes are committed on `pnp/main`, build and 7/7 test suites are green, and walkthrough screenshots + gaps are recorded here.
