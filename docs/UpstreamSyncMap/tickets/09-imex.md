---
title: IMEX / iXex multi-gantry support
status: closed
type: implementation
assignee: "antigravity-agent"
blocked-by: []
---

# IMEX / iXex multi-gantry support

## Question

Port the half of upstream's IMEX/iXex support that survives this fork's removals: the
preset-referenced config keys (eight of upstream's fourteen `imex_*`/`is_imex` keys appear in
shipped presets), the zones and ghosting model, the arrangement helpers, and the mode picker UI —
45 commits, 12 paths, +3,528 lines.

The other half — toolchange planning and mode execution — lives in the deleted `GCode.cpp` and
`Print.cpp`, so it becomes a `pnp_cli` prerequisite (ticket 12, P1.1–P1.3) rather than a
cherry-pick. Shipping the UI without that prerequisite reproduces the exact failure the profile
sync ticket warns about: nine Vivedino Xplorer presets load as ordinary single-tool printers.

## What ports

| Piece | Files | Notes |
|---|---|---|
| Config keys | `PrintConfig.cpp/.hpp` | Eight keys are preset-referenced; upstream defines fourteen. Upstream defs at `PrintConfig.cpp:7262-7384`. Overlaps ticket 03 — **sequence after 03** and re-check what is already present |
| Zones / ghosts | `IMEXZones.cpp` (414), `IMEXHelpers.cpp` (689) | Include only `Arrange.hpp`, `ClipperUtils`, `Config`, `PrintConfig` — no `Print`, no `GCode` |
| Arrangement | `IMEXArrange.cpp` (220) | Same include surface |
| Mode picker | `IMEXModesCtrl.cpp` (903), popover (147) | GUI only |
| Plate integration | `PartPlate.cpp`, `Plater.cpp`, `Tab.cpp` | The permanent fork-side surface; `Plater.cpp` is the highest-churn file in this repo |

## What does not port

`GCode.cpp:493,1835,3377-3404,3857-3874` and `Print.cpp:2198-2204` — mode G-code selection,
toolchange sequencing, parking. Deleted, and replaced by ticket 12's P1.1–P1.3.

Also excluded: `Tab.cpp` IMEX code from commits `185b7084d2`, `2cfdddf8b0`, `f540cf87a8`,
`d9be71b1ca`, which depend on `m_ixex_mode_combo` and friends that do not exist at this base. The
series in *this* ticket is what introduces them, so do not cherry-pick those four first.

## Sequencing

1. Ticket 03 (keys) lands.
2. Ticket 12 (prerequisites) closes with P1.1–P1.3 specified; this ticket implements them under the
   waiver and does not merge until P1.3's slice comparison passes.
3. Port config keys (skipping any already added by 03), then the non-GUI helpers, then the GUI.
4. `PartPlate`/`Plater`/`Tab` hunks are hand-ported per the standing rule; document each.

## Verification

1. Build and `xmake test` green.
2. Walkthrough, screenshots:
   - A Vivedino Xplorer preset loads and the machine is presented as IMEX, with gantry/tool
     counts from its JSON (proves the keys are bound end-to-end).
   - The mode picker lists the machine's modes with their names.
   - Zones render on the plate; ghosts appear for the mirrored tool.
   - Arrange produces a layout that does not overlap gantries.
   - Slice through `pnp_cli` and confirm the tool sequence matches the reference file from
     prerequisite P1.3 — this is the case that proves the feature is real rather than drawn.
3. If P1.3 is not met, the ticket **does not merge**: the GUI half stays on the branch, and the
   ledger records `blocked-on-pnp`. It does not land behind a dead control, because rule 10 and
   BootstrapMap 012 forbid exactly that.

## Risks

- Three of the highest-churn files in the fork (`Plater.cpp`, `PartPlate.cpp`, `Tab.cpp`) are in
  scope. This is the largest permanent-divergence ticket among the fixes and must be reviewed as
  such.
- The GUI is convincing even when the backend does nothing. The P1.3 slice comparison is the only
  evidence that distinguishes the two.

## Done when

Keys, helpers, arrange and picker ported; plate integration hand-ported and documented; build and
tests green; walkthrough with screenshots including the reference-slice comparison; ledger row
updated.

## Answer

Ported both the `pnp_cli` backend prerequisites (P1.0–P1.3) and the fork's C++/GUI half of upstream PR #13086 (`aa14598e32`):

1. **PNP backend (`pinch_n_print_cli` `a72bf524`, submodule bump `a5ee18a8b4`, staged via `xmake pnp`):**
   - **P1.1 / P0.2:** Declared all 8 IMEX printer keys (`is_imex`, `imex_gantry_count`, `imex_tools_per_gantry`, `imex_tool_layout`, `imex_nozzle_clearance_x`, `imex_mode_names`, `imex_mode_active_tools`, `imex_mode_gcodes`) in `HOST_RUNTIME_KEYS` alongside shared `printer_extruder_id` (`printer` scope, `WHOLE_PRINT_ONLY_SCOPES`), with schema regression and registry/scope tests.
   - **P1.0:** Added `slicer_model_io::read_3mf_plate_metadata` to stamp `<plate>` metadata (`imex_parallel_mode`, `imex_head_filament_map`) from `Metadata/model_settings.config` before config resolution in both `pnp_cli` and `slicer-runtime`. Enforces v1 identity-only `imex_head_filament_map` (refusing `"2,1"` or `"0:2,1:1"` with an error naming the key).
   - **P1.2:** Added `crates/slicer-ir/src/imex.rs` (`find_mode`, `parse_active_tools`, `resolve_imex_plan`, `expand_imex_placeholders`, `apply_imex_to_gcode`). Expands `{imex_mode}`, `{imex_mode_index}`, `{imex_mode_gcode}` in custom G-code templates; emits `imex_mode_gcodes[index]` once before `machine_start_gcode` and before the first `T<n>` via `DefaultGCodeSerializer`; duplicates each layer onto active Copy (zone-offset) and Mirror (zone-boundary reflection) secondary heads using `printer_extruder_id`; strips inactive-tool heater commands; refuses `Span` (`S`) roles naming the mode.
   - **P1.3:** Added `crates/slicer-runtime/tests/fixtures/imex/imex_copy_2tool.3mf` + `imex_copy_2tool.expected_tools` and `crates/slicer-runtime/tests/e2e/imex_acceptance_tdd.rs` (5/5 passing).

2. **Fork C++ & GUI (`c15df4f1e7`):**
   - **New files from `aa14598e32`:** `IMEXHelpers.{hpp,cpp}`, `IMEXZones.{hpp,cpp}`, `IMEXArrange.{hpp,cpp}`, `IMEXModesCtrl.{hpp,cpp}`, `IMEXFilamentPickerPopover.{hpp,cpp}`, 16 `resources/images/plate_imex_*.svg` icons, and Catch2 suites `tests/libslic3r/test_imex_{helpers,zones,arrange}.cpp`.
   - **Clean applies:** `Preset.cpp` (deduplicated against ticket 03's entries), `PresetBundle.cpp`, `Format/bbs_3mf.cpp` (writes/reads `imex_parallel_mode` & `imex_head_filament_map` in `<plate>` metadata; `PnpModelExport.cpp` already copies `plate->config()` into `PlateData`), `Print.hpp`, `OG_CustomCtrl.cpp`, `Plater.hpp`, `MainFrame.cpp` (adapted `m_tabpanel->GetSelection() != TabPosition::tpPreview`).
   - **Hand-ported conflicts (documented divergences):**
     - `PrintConfig.{hpp,cpp}`: merged with ticket 03's 8 pre-existing IMEX keys (dropped duplicate `ImexToolLayout` enum map and duplicate key defs), kept `ignored_legacy_keys()` while adding `is_ixex`/`ixex_*` migration, added `"is_imex"` to `plater_view_default_config_keys`.
     - `Print.cpp`: ported IMEX `Print::validate` rules (omitting the unpicked `filament_is_mixed` sub-block); kept the fork's empty `Print::process` stub (map rule 3).
     - `PrintApply.cpp`, `Tab.{hpp,cpp}`, `Jobs/ArrangeJob.{hpp,cpp}`: merged includes and belt-sync context, omitted unpicked `LifecycleEvents.hpp` and `prepare_belt_regions`.
     - `PartPlate.{hpp,cpp}`: kept fork's `get_extruders` signature (accepting ignored `expand_mixed_slots` default), replaced unpicked `prime_tower_is_printed`/`has_any_mixed_filament` with direct `enable_prime_tower`/`print_sequence`/extruder-count check, replaced `set_hover_tooltip` with `show_tooltip`.
     - `Plater.cpp`: kept `Slic3r::plater_view_default_config_keys`, omitted unpicked `PublishSettings.hpp` / `BeltPurgeTower.hpp` / `show_center_of_mass`.
     - `GLCanvas3D.{hpp,cpp}` & `GCodeViewer.{hpp,cpp}`: ported `_render_imex_ghosts`, `_render_imex_ghost_tooltip`, and IMEX sequential carriage markers + toolhead boxes into the fork's single `GCodeViewer::render(...)` (omitting upstream's unpicked X-Ray / Section View / `render_scene`+`render_overlay` split).

## Verification

- **Live `pnp_cli` schema:** `./pinch_n_print_cli/target/dist/developer/pnp_cli.exe module config-schema` lists all 9 P1.1 keys (`is_imex`, `imex_gantry_count`, `imex_tools_per_gantry`, `imex_tool_layout`, `imex_nozzle_clearance_x`, `imex_mode_names`, `imex_mode_active_tools`, `imex_mode_gcodes`, `printer_extruder_id`) with exact types, defaults, and `printer` scope.
- **PNP tests:** `cargo test -p slicer-ir --lib` (77/77), `cargo test -p slicer-config --test registry_census_tdd --test scope_eligibility_tdd` (pass), `cargo test -p slicer-runtime --test e2e imex` (5/5: copy P1.3, primary, non-identity map refusal, mirror, Span refusal).
- **Bundled `pnp_cli.exe` slice:** `build/windows/x64/release/pnp_cli.exe slice --model pinch_n_print_cli/crates/slicer-runtime/tests/fixtures/imex/imex_copy_2tool.3mf` exited 0 (`layer_count: 50`, `SET_PRINT_MODE MODE=COPY01` at line 16 before `T0` at line 26 and `T1` at line 283, `extruded_volume_mm3: {"0": 1794.96, "1": 1708.58}`).
- **Fork build & tests:** `xmake build -j2 OrcaSlicer_app_gui` succeeded (`OrcaSlicer.dll` + `orca-slicer.exe` + staged `pnp_cli.exe`); `xmake test` 7/7 suites passed (100%, 0 failed); `libslic3r_tests.exe "[IMEX]"` passed **725 assertions in 147 test cases**; `pnp_config_translator_tests.exe` passed **1,139 assertions in 32 test cases** (including `[imex]` array serialization tests).
- **Live GUI walkthrough (interactive desktop via `cua-driver`):**
  1. **Prepare — zones, collision strip, ghosts & IMEX Arrange:** Loaded `Xplorer IDEX 0.4 nozzle` (`is_imex=1`, 2 filaments, `0.20mm Standard @Xplorer 0.4`) with `xplorer_imex_mirror.3mf`. Cycled the plate IMEX mode icon (`PLATE_IMEX_MODE_ID = 9`, 7th plate icon) through Primary → Copy (blue secondary zone, overlap error toast, `Slice plate` disabled) → Mirror (red center nozzle-clearance strip, amber secondary zone). Ran IMEX Arrange (`a`), which placed the 30×30×20 cube cleanly in T0's primary zone clear of the clearance strip, rendered the mirrored ghost in T1's amber zone, cleared the validation error, and enabled `Slice plate`: [01-imex-prepare-zones-ghosts.png](../assets/09/01-imex-prepare-zones-ghosts.png).
  2. **Printer Settings → Multimaterial:** Opened Printer Settings for `Xplorer IDEX 0.4 nozzle` → `Multimaterial` tab, confirming `IDEX/IQEX Configuration` (`IDEX/IQEX Printer` enabled, `Nozzle Clearance X = 40 mm`, `Nozzle Clearance Y = 30 mm`, `Visualization Theme = Standard`, gantry/tool counts bound from JSON) and the `IDEX/IQEX Parallel Modes` grid (`Primary` / `copy` / `mirror` with tool badges and `SET_PRINT_MODE MODE=...` scripts): [02-imex-printer-modes.png](../assets/09/02-imex-printer-modes.png).
  3. **Live `pnp_cli` Mirror slice & Preview (plus two translator bugs caught and fixed):** Setting `Skirt minimum extrusion length = 0` (stock `0.20mm Standard @Xplorer 0.4` inherits `min_skirt_length = 10`, which `com.core.skirt-brim` refuses as a pre-existing port constraint) and slicing via `Ctrl+R` initially revealed two real translator bugs in `src/slic3r/GUI/PnpConfigTranslator.cpp`:
     - The identity pass's `vector_elem0_to_json` collapsed `imex_mode_names`, `imex_mode_active_tools`, `imex_mode_gcodes`, and `printer_extruder_id` to element 0, leaving `pnp_cli` with only `["primary"]`.
     - The identity pass similarly truncated `printable_area` to point 0 (`[10, 0]`) while Tier-B only wrote the full flattened polygon to `bed_shape`, causing `imex.rs::bed_extents_xy` to fall back to `0..256` (mirror plane `X = 128` instead of `X = 200`).
     - Both were fixed in `PnpConfigTranslator.cpp` with Catch2 coverage in `tests/pnp/test_pnp_config_translator.cpp`. Re-slicing Mirror mode inside the rebuilt GUI produced a 3.72 MB G-code file with `SET_PRINT_MODE MODE=MIRROR` at line 302 before `T0` (line 388) and `T1` (line 1264, alternating per layer across 100 layers), `24.78 m / 73.92 g` (`12440.11 mm` T0 + `12342.61 mm` T1), and rendered both T0 and the mirrored T1 cube (`X = 295..325`) cleanly across the red clearance strip in the Preview tab: [03-imex-sliced-preview.png](../assets/09/03-imex-sliced-preview.png).

## Gaps

None. All build, unit/e2e test, and interactive GUI walkthrough checks (Prepare zones/ghosts/Arrange, Printer Settings → Multimaterial mode editor, and live `pnp_cli` Mirror-mode slice + Preview G-code verification) are closed.
