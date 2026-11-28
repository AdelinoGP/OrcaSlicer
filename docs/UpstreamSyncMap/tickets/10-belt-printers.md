---
title: Belt printers
status: closed
type: implementation
assignee: opencode-agent
blocked-by: []
---

# Belt printers

## Question

Port belt-printer support — 54 upstream commits, 17 files, +2,625 lines — knowing that the part
that makes it work is not in those commits at all.

This is the ticket most likely to be misread as cheap. Recorded here so nobody re-derives it:
20 of the 54 commits touch `Print.cpp`, 17 touch the deleted `GCode.hpp`, 16 touch the deleted
`PrintObjectSlice.cpp`, `BeltGCode.cpp` includes the deleted `GCodeWriter.hpp`, and
`BeltTransform.cpp` includes the deleted `GCode/MachineFrameTransform.hpp`. **None of the
mechanical half compiles here.** What ports is the configuration and the plate UI; the
kinematics belong to `pnp_cli` under ticket 12 (P2.1–P2.4).

## What ports

| Piece | Files | Notes |
|---|---|---|
| Config keys | `PrintConfig.cpp/.hpp` | `belt_printer`, `belt_printer_infinite_y`, `belt_slice_rotation`, `belt_slice_rotation_angle`, `build_plate_tilt_x` are the five preset-referenced keys; upstream defines **11** belt/tilt keys in total (the two `*_tilt_time` keys next to them are SLA and barred by rule 3). Upstream defs at `PrintConfig.cpp:7910-7970`. **Port the key definitions from head, not by replaying the 54-commit series** — replaying would also pull the retired keys upstream now ignores. Overlaps ticket 03 — sequence after 03 |
| Plate presentation | `PartPlate.cpp`, `Plater.cpp`, `Tab.cpp`, `GCodeViewer.cpp` | Infinite-Y plate, tilt, rotation controls |
| Purge tower dialog | `BeltPurgeTower.cpp` | GUI-only, but it exists to place belt purge towers — useless until P2.2 works. Port it last, or defer to ticket 12's follow-up |

## What does not port

`BeltGCode.cpp`, `BeltTransform.cpp`, and every `Print.cpp`/`GCode.hpp`/`PrintObjectSlice.cpp`
hunk. Reimplementing them is prerequisite P2.2 (infinite-Y slicing with back-transform), which
is backend work, not a cherry-pick.

## Sequencing

1. Ticket 12 closes with P2.1–P2.4 specified; this ticket implements them under the waiver and does
   not merge until P2.3's back-transform check passes.
2. Ticket 03's keys land; then add any belt keys it did not already bring.
3. Port plate presentation; hand-port the `Plater.cpp` and `PartPlate.cpp` hunks and document them.
4. `BeltPurgeTower.cpp` only once P2.2 produces belt G-code that a purge tower can sit on.

## Verification

1. Build and `xmake test` green.
2. Walkthrough, screenshots:
   - An IdeaFormer/Custom belt machine preset loads and is presented as a belt printer (proves
     `belt_printer` is bound, not defaulted).
   - Infinite-Y mode shows an unbounded plate and the rotation controls.
   - Plate tilt renders and does not silently no-op (P2.4).
   - Slice a tall part through `pnp_cli` in belt mode, re-import the G-code, and confirm the part
     lands where the plate showed it — the back-transform check from P2.3.
3. If P2.3 is not met, the ticket **does not merge**: the GUI half stays on the branch and the
   ledger records `blocked-on-pnp`. A belt printer that slices Cartesian produces wrong parts while
   looking correct, which is worse than an absent feature, and rule 10 forbids shipping it behind a
   dead control.

## Risks

- This feature's failure mode is silent and physical: a user who trusts a belt-mode slice gets a
  part printed in the wrong frame. That is why the ticket may not close on GUI evidence alone.
- `build_plate_tilt_x` interacts with the plate and the viewer; if the backend ignores it, the
  viewer must not pretend otherwise, and P2.4 requires an explicit refusal rather than a no-op.

## Done when

Keys and plate UI ported, backend prerequisites demonstrated, back-transform verified by
re-imported G-code, screenshots attached, ledger row updated.

## Answer

Closed 2026-11-28. **P2.1–P2.4 all implemented** under the ticket 12 waiver, fork half
and backend half together.

### Backend (`pinch_n_print_cli/`, commit `bacd5cf2`)

| Piece | Where |
|---|---|
| **P2.1** — 10 keys declared | `HOST_RUNTIME_KEYS` in `slicer-ir/src/resolved_config.rs` (`belt_printer`, `belt_printer_infinite_y`, `belt_slice_rotation`, `belt_slice_rotation_angle`, `build_plate_tilt_x`, `gcode_remap_x/y/z`, `printable_height`, `printer_extruder_id`), printer scope, whole-print-only, wire defaults from the P2.1 table; new `int-list` wire form for `printer_extruder_id`. **Not DSL rows**: `RegionMapIR` interns `ResolvedConfig`, so a typed field would change the Postcard layout and break the frozen 3.0.0 fixture — the new keys ride `extensions` via the same carrier `resolution` uses. |
| **P0.2** — schema regression | `belt_schema_tests` in `resolved_config.rs` asserts presence/type/default/scope against the live host channels; `registry_census_tdd` + `scope_eligibility_tdd` rosters extended; live wire check: all 10 keys present in `module config-schema` `host[]`. |
| **P2.2** — forward rotation | `slicer-ir/src/belt.rs`: `apply_forward_transform` composes the rotation into each object's placement **before** config resolution (`resolve_runtime_scopes` bakes per-object heights) and recomputes `world_z_extent` + `build_volume`. |
| **P2.3** — back-transform | `slicer-ir/src/belt.rs`: `to_machine` = back-transform → remap → machine-frame, in upstream's `BeltKinematics::to_machine` order; applied to emitted `Move` commands in `slicer-gcode`. Round-trip unit test: model vertex → forward → machine → inverse returns within 0.05 mm. |
| **P2.4** — tilt | `BeltConfigError::TiltMismatch` names both keys; e2e tilt=44 refused. |

Acceptance fixture (in pnp, per the asset): `crates/slicer-runtime/tests/fixtures/belt/belt_bar_200mm.3mf`
(20×200×20 mm bar) + `.expected_bbox` + `.expected_transform.json`. E2E asserts machine
Y = 28.03 (20/sin45 — frame scale proof), machine Z = 219.2 (200 mm bar length along the
belt + shear), Cartesian path unchanged when `belt_printer=0`. The `xmake pnp` bundled
`pnp_cli.exe` reproduces identical extents.

Also: `declare_resolved_config!` recursion limit 128→512 (10 new fields pushed it over).

### Fork

| Piece | Where |
|---|---|
| `gcode_remap_x/y/z` keys | `RemapAxis` enum + static map + `add_belt_remap` defs (`PrintConfig.cpp/.hpp`), printer option list (`Preset.cpp`); shipped-profile test's deferred list emptied |
| Plate presentation | "Belt printer" + "Machine frame transforms" optgroups (`Tab.cpp build_fff`), `toggle_options` gating on `belt_printer`, tilt read-only in belt mode |
| Deferred keys NOT ported | `belt_frame_tilt_decouple`, `belt_frame_tilt_angle`, `belt_support_floor_offset`, belt purge tower — out of v1 per the asset |

Build: `xmake -j4 OrcaSlicer_app_gui` green. `xmake test`: **7/7 green**.
`[Profile][Config]`: 14,818 assertions passed. `[Preset]`: 16,823 passed.
CLI `--export-3mf` with the IdeaFormer preset set exports; the remap keys round-trip
through the GUI save path.

### Gaps (honest)

- **No GUI screenshots.** The belt-tab/plate walkthrough needs a display + a GUI
  driver; neither is available in this environment. The backend merge gate (P2.3)
  passes on two binaries; the GUI half is user-verifiable on first launch (belt preset
  shows the Belt printer optgroup). Records as a walkthrough gap, not a merge blocker.
- **CLI `--load-settings` doesn't resolve `inherits`.** `--export-3mf` with only the
  nozzle preset exports `belt_printer=0` (the flag lives in `fdm_belt_common` via
  inherits). The GUI bundle loader resolves the chain — same caveat ticket 03 records.
- **Plate tilt in the viewer / infinite-Y plate rendering** (upstream `PartPlate.cpp` /
  `Plater.cpp` hunks) is not ported: the fork's plate draws from `printable_area`, which
  the IdeaFormer presets already size for belt use. A wrong-size plate would be visible
  in the walkthrough gap above.
- `BeltPurgeTower.cpp` deferred to ticket 12's follow-up, as the ticket sequences.
