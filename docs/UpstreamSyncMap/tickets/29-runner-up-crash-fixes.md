---
title: Runner-up crash and UI fixes (deferred ledger triage and port)
status: closed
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

## Answer

Resolved 2026-12-04. All 10 remaining deferred picks were applicability-checked against `pnp/main`
with `git show <sha> --format= | git apply --3way --check -v --exclude='tests/*'` and landed as 10
commits (2 CLEAN, 8 CONFLICT hand-ports). Per-SHA divergence notes are in
[ledger.md](../ledger.md#ticket-29--runner-up-crash-and-ui-fixes-closed-2026-12-04).

| Upstream | Fork commit | Verdict | Summary |
|---|---|---|---|
| `42009cf385` (#15873) | `18226e7846` | CLEAN | `_set_shown_canvas_current()` in `GLCanvas3D.{hpp,cpp}` |
| `24cf1c6bcc` (#16579) | `f735b050d9` | CLEAN | Null-base fallback in `Preset.hpp` / `CreatePresetsDialog.cpp` + `test_preset_bundle_loading.cpp` |
| `87a5d20d4c` (#15876) | `a568433461` | CONFLICT | `__WXGTK__` hide/`ScopeGuard` in `Tab::activate_selected_page` (context drift with `refresh_pnp_preserved_page()`) |
| `3f90d6ccf6` (#17830) | `3f04142875` | CONFLICT | `wxSYS_HSCROLL_Y` height reservation in `ExportConfigsDialog` (include-block drift only) |
| `97e2d0a6e6` (#17739) | `f5a07368eb` | CONFLICT | `Notebook::DoSetSelection`/`DoShowPage` shared-page guard (whitespace drift only) |
| `755af907c6` (#17432) | `431dfc8ed1` | CONFLICT | `ignore_right_up` camera-drag guard in `GLCanvas3D.{hpp,cpp}` (`down_on_toolbar` absent) |
| `16efd3458b` (#16431) | `8ddeeee2da` | CONFLICT | `has_restore_data` non-throwing `error_code` probes + lock-claiming fix + 3 test cases in `test_3mf.cpp` |
| `91d9cf01d0` (#17774) | `d347fe86f7` | CONFLICT | `Tab.cpp` plate filament-map resize + `PrintApply.cpp` map truncation + `test_print.cpp` case |
| `808dd7dff8` (#17851) | `51e9b3fefb` | CONFLICT | `strtod_decimal_point()` in `LocalesUtils` + 36 `objparser.cpp` call sites + `test_locales_utils.cpp` / `test_obj.cpp` |
| `91db25f2cf` (#17383) | `deff501504` | CONFLICT | Measure tool click/hover rewrite (`GLGizmoMeasure.{hpp,cpp}`, single conflict block in `.cpp`) |

### Verification

- **Build:** `xmake build -j4 OrcaSlicer_app_gui` — green (`build ok`, zero compile/link errors).
- **Tests:** `xmake test -j4` — **7/7 passed** (0 failures, 83.516 s). Targeted runs for all
  newly ported cases (**65 assertions in 7 test cases, 0 skipped**):
  - `libslic3r_tests "The selected preset is its own base when its parent is not loaded"` — 5 assertions, 1 case, passed.
  - `libslic3r_tests "has_restore_data*"` — 18 assertions, 2 cases, passed.
  - `libslic3r_tests "strtod_decimal_point*"` — 22 assertions, 2 cases, passed (comma-locale case ran on Windows under `German_Germany.1252`).
  - `libslic3r_tests "Numbers with a decimal point load when the process locale uses a decimal comma"` — 17 assertions, 1 case, passed.
  - `fff_print_tests "[Print][MultiFilament]"` — 3 assertions, 1 case, passed.
- **GUI walkthrough** (`cua-driver`, screenshots in [assets/29](../assets/29/)):
  1. **OBJ import (`808dd7dff8`):** launched `orca-slicer.exe` with `cube20.obj` → loads cleanly as a 20 × 20 × 20 mm, 12-triangle mesh ([01-obj-loaded-prepare.png](../assets/29/01-obj-loaded-prepare.png)).
  2. **Measure tool (`91db25f2cf`):** activated via `U`, selected top and front planes (`Angle 90.000°`), then clicked empty space off-model — no crash ([02-measure-tool.png](../assets/29/02-measure-tool.png)).
  3. **Right-drag pan (`755af907c6`) & Prepare/Preview tab switch (`97e2d0a6e6`):** right-dragged across the build plate onto the cube (plate panned right, no context menu opened on right-up; [03-right-drag-no-select.png](../assets/29/03-right-drag-no-select.png)), then switched Prepare → Preview → Prepare cleanly.

### Gaps

- **Non-Windows paths unverifiable here:** Linux Flatpak/WebKitGTK thumbnail rendering
  (`42009cf385`), GTK startup (`87a5d20d4c`), Wayland mutter subsurface (`97e2d0a6e6`), and
  macOS 13.3–14.0 `strtod` (`808dd7dff8`, though its `strtod_decimal_point` and OBJ comma-locale
  unit tests ran and passed on Windows).
- **Not GUI-walked:** `Export Preset Bundle` horizontal scrollbar with >1200 px list
  (`3f90d6ccf6`), selecting an orphaned user printer whose vendor is uninstalled (`24cf1c6bcc`,
  unit-tested), and multi-filament printer switch with `remember_printer_config` (`91d9cf01d0`,
  `Print::apply` half unit-tested). In the right-drag walkthrough screenshot, the cube remained
  selected from the prior Measure interaction, so the visual check confirms camera pan without a
  spurious context menu rather than an unselected-to-unselected transition.
