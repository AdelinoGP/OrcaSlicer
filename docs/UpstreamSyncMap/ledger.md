---
labels: [wayfinder:ledger]
title: Upstream sync ledger — 33909a51cd..808dd7dff8
---

# Upstream sync ledger

Range: `pnp-fork-base` (`33909a51cd`, 2026-07-16) → upstream `808dd7dff83f` (2026-11-25).
3,554 commits, 2,977 non-merge. A future pass starts here, not from `git log`.

## Method, and why it changed

Source applicability was measured on 2026-11-25 with:

```bash
git show <sha> --format= | git apply --3way --check -v --exclude='tests/*'
```

**CLEAN** = no conflict markers and no missing paths; **CONFLICT** = the 3-way merge leaves
markers, so the pick needs a hand-port; **ERROR** = a path in the patch does not exist.

Two corrections against the first draft, both material:

- `git apply --check --3way` **exits 0 even when the merge leaves conflict markers**. The first
  draft read exit codes and claimed 19 of 25 picks were clean. The true split across the 24 fix
  picks is **12 CLEAN / 12 CONFLICT**; with the added `d7534d7fb9` the table has 25 rows and 13
  conflicts. The tickets are partitioned around this.
- `tests/**` hunks are excluded from the source verdicts because their paths differ here. That is
  **not** the same as "tests cannot land": `xmake.lua:1247` globs `tests/libslic3r/*.cpp`, so a
  ported test registers automatically. Only `tests/pnp` lists files explicitly. Per-pick test
  reality is recorded below.

## Adopted — security hardening

| SHA | Date | What it fixes | Source | Conflict site / note | Ticket |
|---|---|---|---|---|---|
| `d112a0af29` | 09-09 | Two stack buffer overflows in ADMesh `stl_read` (unbounded `%[^\n]` solid name, MW metadata parse); `deps_src/admesh/stlinit.cpp` 2+/2− | CLEAN | — | 01 |
| `d35ea27ea5` | 09-29 | Zip entry sizes validated before parsing 3MF XML | CLEAN | Test half hand-ported by appending to `tests/libslic3r/test_3mf.cpp`; the CMake registration hunk is dropped (xmake globs the suite) | 01 |
| `8ffd3e514e` | 09-29 | OBJ and DRC import hardened against malformed files | CLEAN | Tests taken whole (new `test_drc.cpp`, `test_obj.cpp`); the `tests/libslic3r/CMakeLists.txt` hunk is dropped (xmake globs the suite) | 01 |
| `41eeaf3883` | 09-29 | Server-supplied download filenames sanitized (`libslic3r/utils.cpp`, `Utils.hpp`, `DownloaderFileGet.cpp`, `Plater.cpp`) | CLEAN | Test half hand-ported into `tests/libslic3r/test_utils.cpp`; `ScopedTemporaryDir` added to `tests/test_utils.hpp` | 01 |
| `a124b7d2df` | 10-09 | Cyclic 3MF component graphs rejected before OOM | CONFLICT | `Format/bbs_3mf.cpp` — the base predates the guard's precondition `92ab583ecc`, so **both are one port**: bool return + 2 call sites + the queue budget. Test half ported (self-reference ×1/×1000; budget at 100000/100001) | 02 |
| `490d134507` | 09-29 | 3MF plate-ID and paint-data hardening | CONFLICT | **Inside `TriangleSelector.cpp`**, ported against this base's pre-`42f708bbb6` leaf encoding (no `0b1111` escape): `read_nibble`, `split_code_valid`, corrupt-tree unwind, truncated `has_facets`, structural `update_used_states`; `bbs_3mf.cpp`/`Model.cpp` clean. Two `test_3mf.cpp` cases ported; `test_triangle_selector.cpp` absent → dropped | 02 |
| `203bc63f35` | 09-30 | Project metadata escaped before rendering; accessory opening restricted | CONFLICT | `Utils.hpp`, `utils.cpp` — `is_path_within_root`/`is_symlink_target_within_root` are not exported here, so `is_path_within_root` is file-static in `utils.cpp`; only `is_absolute_path_within_root` and `is_safe_to_open_file_name` are added. Other C++ and the web asset clean; `test_utils.cpp` cases ported | 02 |
| `e40030cf81` | 09-30 | Malformed network JSON no longer crashes (11 source files + 3 test/CMake) | CONFLICT | `PrintHost.cpp` — this base predates the plugin lifecycle events, so the try/catch sits in `perform_job` instead of a new `upload_job`; shared `get_err_code_from_body` added, Flashforge `parse_material_slots` ported, ESP3D's unused copy removed, `UltiMaker.*` absent → omitted (ticket 08 owns them). Upstream tests absent → new `tests/slic3rutils/test_network_json.cpp` | 02 |

## Adopted — crash and format fixes

| SHA | Date | What it fixes | Source | Conflict site / note | Ticket |
|---|---|---|---|---|---|
| `36228c4755` | 09-02 | Heap corruption repairing a model with auto-backup (`FixModelByCgal.cpp`, 4+/0−) | CLEAN | No tests; landed `f2537a1757` | 04 |
| `8390d55127` | 07-21 | Crash opening Object Settings with mixed nullable values (`Field.cpp`) | CLEAN | No tests; landed `b30138393b` | 04 |
| `67a976e002` | 10-04 | Mirrored instances silently dropped on 3MF load | CLEAN | Test half conflicts; hand-ported into `test_3mf.cpp`; landed `8eabfd90cd` | 04 |
| `9b2fcaa53a` | 10-16 | "bad allocation" opening a 2.4 project with a custom filament | CLEAN | Test half hand-ported with this base's per-variant keys; landed `fd7c341c68` | 04 |
| `4a20168742` | 10-09 | Multi-toolhead 3MF without `filament_self_index` fails to load | CLEAN | Test half hand-ported; landed `29e1a5c703` | 04 |
| `70bc685101` | 11-03 | Crash syncing filaments after a plate is deleted (`SyncAmsInfoDialog.cpp`) | CLEAN | No tests; landed `176f569503` | 04 |
| `e410cf3656` | 10-28 | Crash at exit from the preset-sync thread (`GUI_App.cpp`) | CLEAN | No tests; re-measured CLEAN; landed `3950da06c6` | 05 |
| `5bf1571bb8` | 11-21 | Move-gizmo crash with object coordinates and multiple instances (`Selection.cpp`) | CLEAN | No tests; re-measured CLEAN; landed `6d3d692e1f` | 05 |
| `4c2ae6d202` | 10-19 | Auto Drop silently re-enabled for 2.4.x projects (`bbs_3mf.cpp`, 4 hunks) | CONFLICT | **Not landed — defect absent at this base.** It repairs a regression from in-range `a338f6ca7d`, which moved `auto_drop` from `ModelInstance` to `ModelObject`; this base still reads the flag per instance straight from the build item (`_handle_start_item` → `instance->auto_drop`), so a 2.4.x project already loads as written. Porting the precondition would pull in an unrelated refactor (7 files). It *does* touch `tests/libslic3r/test_3mf.cpp` (the ticket said no tests); that hunk is dropped with the pick — its fixture sets `ModelObject::auto_drop`. Replaced by an instance-level pin test, `63cf70cee6` | 05 |
| `eda4062d68` | 10-30 | Crash opening a project with missing/empty settings (`Plater.cpp` 71+/109−) | CONFLICT | `Plater.cpp`; no tests. Hand-ported as `4eb5b9f012`: the conflict was context drift only; the added/removed line set equals upstream's except the fork keeps `int current_height` (upstream's `double` is an unpicked commit) and upstream's one removed comment is kept. Fork's absence of the published-3MF block (`ORCA_PUBLISHED_TAG`) preserved. New translatable string `msg_no_project_settings` (catalogs untouched — ticket 07 owns them) | 05 |
| `c9d897b4d0` | 10-20 | Send-dialog crash, one-nozzle plate with two-extruder printer (`SelectMachine.cpp`) | CONFLICT | **Not landed — defect absent at this base.** The conflict is not drift: `SelectMachineDialog::update_material_item_pos` does not exist here (it arrived with in-range `5cf7e27c23`, filament-switch nozzle mapping). This base picks the panel from the project's `nozzle_diameter` count (`reset_and_sync_ams_list`, `use_double_extruder`), the same predicate that fills `m_filaments_map`, so the empty-map read upstream hit is not reachable through that path. No tests. Separate observation, not fixed here: `auto_supply_with_ext` (`SelectMachine.cpp:1394`) indexes `m_filaments_map` unguarded | 05 |
| `3c72223aaf` | 11-11 | OpenGL context failure crashes or stays silent (5 files) | CONFLICT | `GLCanvas3D.cpp`, `OpenGLManager.cpp`; no tests. Landed `0f47117209`. Divergences: this base has `GLCanvas3D::render`, not `_render_frame`, so the `_set_current()` split lives there; `_set_shown_canvas_current()` is absent (unpicked commit), so `load_gcode_preview` gets only the `init_opengl()` guard; the `SCENE_CANVAS_NAME` constant in upstream's context is not added. "Notification" is a one-shot `show_error` dialog guarded by `m_make_current_failure_reported`, not a `NotificationManager` entry; the `NotificationManager` hunks are null-font guards | 05 |
| `71c9f556f0` | 11-13 | Crash editing object speed without a matching variant (`Tab.cpp`) | CONFLICT | **`Tab.cpp`; landed `91fba6e8b3`.** The fork's `switch_excluder` lambda differs (captures `nozzle_volumes`), so the fallback is ported inside it. It needs `find_variant_index`, absent here (arrives in `205de9ce63`/`a56d1bf33e`), so that helper is ported with it | 06 |
| `38f12b1357` | 11-24 | Project load wipes a filament's compatible-printer list (`Preset.cpp`) | CONFLICT | **`Preset.cpp`; landed `31e929bda0`.** Placement only: this base builds and applies the project config before the preset lookup, so the two keys are filtered from `keys` before the apply and `found_by_name` is captured after it | 06 |
| `e56fd1ed44` | 11-25 | Crash deleting/merging a multi-part object, macOS (`ObjectDataViewModel.cpp`) | CONFLICT | **Landed later under ticket 23.** Under ticket 06: **not landed — defect absent at this base.** The crash is in an import-order branch of `GetChildren` that reads `m_model_object`; that branch arrives with `fa5f7e3db4` (#17050), unpublished here. This base's `GetChildren` never reads the model object, and the pick's own message says no release carries the crash. Its `tests/slic3rutils/test_object_list.cpp` is absent too | 06 |
| `27cafaa06c` | 10-31 | Decimal-comma locale misreads nozzle diameters from 3MF | CONFLICT | **`PartPlate.cpp`, `SelectMachine.cpp`; landed `c30bb752f2`.** Line drift only in both. The `GCode.cpp` path does not exist and that hunk is omitted; `test_locales_utils.cpp` was absent, taken whole minus its `atof_decimal_point` case (helper removed with GCode/) and the 1e21 float-to-string row (20-byte `to_chars` buffer here) | 06 |
| `d7534d7fb9` | 11-11 | "Fix the Crash When the Per-Extruder Printable Areas Do Not Overlap" (#17439): `result_polygon[0]` on an empty intersection. Adds `placement_bed_shape` / `get_shared_poly` | CONFLICT | **`Print.cpp`, `PartPlate.cpp/.hpp`, `Selection.cpp`; landed `a816ed8d64`.** `PrintConfig.cpp/.hpp` applied cleanly. `get_shared_poly` / `placement_bed_shape` / `get_build_volume` ported; the `get_shared_printable_polygon` hunks (`PartPlate` wipe-tower default, `Selection` drag) are omitted — that function arrives in `7c73739e1a`, absent here. `Print.cpp` predates `4303d723a1`'s tower-footprint check, so the pick's message lands with a minimal equivalent check. Tests: `test_config.cpp` whole, `test_arrange.cpp` adapted, `test_wipe_tower.cpp` absent so its case went to a new `tests/fff_print/test_print.cpp` | 06 |
| `a28c9c3a82` | 10-12 | Out-of-bounds read when a gizmo is used before the gizmo list exists (`GLGizmosManager.cpp`, #16268). Not in the first survey; exposed here once `824b216f18` (ticket 22) was ported | CLEAN | No tests upstream or here; landed `b6de2fca5e` | 33 |

## Test-hunk reality per pick

Measured with only `CMakeLists.txt` excluded:

| Situation | Picks |
|---|---|
| Tests apply | `8ffd3e514e` (new `test_drc.cpp`, `test_obj.cpp`) |
| Conflict in an existing test file | `d35ea27ea5`, `41eeaf3883`, `67a976e002`, `9b2fcaa53a`, `4a20168742`, `490d134507`, `d7534d7fb9` |
| Target test file absent here | `test_triangle_selector`, `test_printhost`, `test_object_list`, `test_locales_utils`, `test_exclusion_volumes`, `fff_print/test_wipe_tower` |
| No tests at all | `d112a0af29`, `36228c4755`, `8390d55127`, `70bc685101`, `c9d897b4d0`, `3c72223aaf`, `e410cf3656`, `5bf1571bb8`, `eda4062d68` |
| Test hunk in an existing file, pick not landed | `4c2ae6d202` (`test_3mf.cpp`; fixture needs `ModelObject::auto_drop`, absent here — dropped, instance-level pin test written instead) |

Registration is automatic for `tests/libslic3r/*.cpp` via `xmake.lua:1247`. Porting a test whose
file is absent means taking the whole upstream file; porting one that conflicts means a hand-port
in a file the fork already owns.

Ticket 01 subsequently ported the test half of `d35ea27ea5` and `41eeaf3883` by hand and took
`8ffd3e514e`'s whole new files, so only the CMake registration hunks (which have no xmake target)
were dropped.

Ticket 02 ported the `a124b7d2df` and `490d134507` 3MF cases by hand around shared archive helpers,
dropped `test_triangle_selector.cpp` (absent), ported the `203bc63f35` `test_utils.cpp` cases, and
replaced the absent `test_printhost.cpp` / `test_user_manager.cpp` with
`tests/slic3rutils/test_network_json.cpp` (shared parser, Flashforge slots, UserManager).

Ticket 06 took `test_locales_utils.cpp` whole (minus its `atof_decimal_point` case and one
float-to-string row), ported `d7534d7fb9`'s wipe-tower case into a new
`tests/fff_print/test_print.cpp` (that file is absent here), adapted its `test_arrange.cpp` case to
this base's helpers, and dropped `e56fd1ed44`'s test with the pick (defect absent).

## Adopted — profile data and config keys

| SHA / series | Disposition | Ticket |
|---|---|---|
| `15412cd812`, `91b712a237`, `ea35b9ce68`, `67645760f2`, `72f7b125c6` | New machine profiles: Bambu X2D/H2C/A2L, Snapmaker U1, Qidi X-Plus 5/X-Smart 5, Elegoo Centauri 2, Anycubic Kobra S1 Max | 03 |
| `8cb2e4e01e` | Deterministic `setting_id` — no code change needed; `generate_preset_setting_id` (`Preset.cpp:527`) is byte-identical to upstream | 03 |
| `43a83397d4`, `7d62ded630`, `8747605930` | Restore presets that were renamed; required for `renamed_from` coverage so user presets do not orphan | 03 |
| `3500a1e588` | **Not adopted**: upstream unified the id scripts and deleted `scripts/assign_vendor_setting_ids.py` / `orca_extra_profile_check.py`. The fork's copies agree with the same C++ rule | 03 |

Aggregate: 13,000 files changed (rename-detected), 13,658 paths with renames off (4,285 A /
7,697 M / 1,676 D), 65 → 72 vendor directories, 73 root indexes (7 new, 66 modified; 72
`version` fields new or bumped). **21** config keys are referenced by shipped presets and were
absent here, across 673 files. Ticket 03's 19-key measurement scanned literal `this->add()` names;
the two `filament_*_toolchange` overrides are generated from `filament_extruder_override_keys` and
were missed by that scan.

Ticket 03 landed as `dc90dcf2d6` (21 keys, their two enums, the ignore set and the script mirror),
`0cd2ff3bb9` (the 13,000-path snapshot; `git diff 808dd7dff83f HEAD -- resources/profiles` is
empty), `ba1f6242fa` (the shipped-profile key and rename tests), `f2f3c5bc43` (BOM/support-table fix
in the profile check script) and `3212071996` (the option-list fix below). Ignore set:
`filament_prime_volume` removed and the twelve retired belt keys added, so the set is 56 entries and
equals upstream's exactly. The twelve additions are inert today (none is in `print_config_def` or
pnp's registry); they were taken so ticket 10 inherits upstream's rule rather than a fork-local
variant.

**A third gate the key measurement missed.** `print_config_def` is not enough:
`Preset::remove_invalid_keys` drops every key absent from the collection's default preset, which is
built from `Preset::printer_options()` / `print_options()` / `filament_options()`. The first GUI load
of a Vivedino preset logged `contains incorrect keys: ... is_imex ... which were removed` even
though the keys were declared. `3212071996` adds all 21 keys to the three lists, and the
shipped-profile test now asserts that every key found in a preset and in `print_config_def` is also
in that type's option list. A key addition is therefore complete only when it reaches the def, the
collection list, and (if formerly ignored) the ignore set.

Renames: of the 836 preset names present at the fork base and absent at upstream head, 761 are
recorded in a new preset's `renamed_from` and 75 are genuine removals (SeeMeCNC 21, Creality 19,
Anker 13, OrcaArena 9, ...); upstream references none of the 75. The shipped `renamed_from` data has
1,858 entries across the three collections, no duplicate old name, no self-rename and no empty
entry — the invariant `update_map_system_profile_renamed` counts as an error.

Updater: shipped vendor `version` values are metadata only. `PresetUpdater::sync_printer_config`
compares `SLIC3R_VERSION` against the *OTA printer-config cache* (`data_dir/printers` /
`data_dir/ota/printers`), not the vendor profile version, and a fresh data dir has no cache to wipe.
Observed behaviour is recorded in the ticket's Answer.

Review corrections that still hold:

- `git diff 33909a51cd HEAD -- resources/profiles` was **empty**; profiles are a pure upstream
  snapshot and `BBL/cli_config.json` is not fork-specific.
- `filament_prime_volume` sat in the fork's **obsolete-key ignore set**
  (`src/libslic3r/PrintConfig.cpp:8405`; inherited from base, not fork-added), so adding the key
  alone would leave all 447 affected presets cleared. Ticket 03 removed it. The fork's set then
  equalled upstream's **plus `filament_prime_volume`, minus twelve retired belt keys**
  (`belt_preslice_global`, `belt_slice_rotation_global`, `belt_support_floor_mode`,
  `belt_support_z_offset_mode`, `first_layer_plane`, `first_layer_plane_offset`,
  `first_layer_plane_thickness`, `gcode_back_transform`, `preslice_remap_global`,
  `preslice_remap_x`, `preslice_remap_y`, `preslice_remap_z`). All twelve were added back in ticket
  03: harmless (pnp-registered keys are exempt at `PrintConfig.cpp:8410-8428`) and it keeps the set
  identical to upstream's.
- The shipped presets still reference 234 keys that upstream does not declare either (BambuStudio /
  Creality / Qidi import leftovers such as `include`, `epoxy_resin_plate_temp`, `wall_infill_order`)
  and three upstream belt keys deferred to ticket 10 (`gcode_remap_x/y/z`). The ticket 03 test
  allowlists both groups explicitly instead of wildcarding them.


## Adopted — translations

| Series | Disposition | Ticket |
|---|---|---|
| 157 commits touching `localization/**` (125 non-merge, 103 `.po`-only), +683,058/−296,957 | Wholesale replacement. Conflict-free: zero fork `.po` edits since the fork base | 07 |
| `2bd105b0ce` + `210bc927bc` | Thai added then reverted in-range — net zero; taken as part of the head snapshot | 07 |
| `f894d08881` | "Enable Basque language in preferences (#17052)": `wxLANGUAGE_BASQUE` in the Preferences combobox's hardcoded `supported_languages[]` filter plus the "Euskara" label. CLEAN; landed `575818d4e1`. Needed because the filter, not the catalog set, decides which shipped catalogs the UI offers | 07 |

Ticket 07 landed `7d23195426` (23 catalogs + `.pot`, byte-identical to upstream `808dd7dff8`,
+569,954/−135,000) and `575818d4e1` (`f894d08881`). The extra catalog is `eu`: 9,918 entries, 447
untranslated (95.5% coverage), 4,370 marked "AI Translated". `localization/i18n/list.txt` stays the
fork's copy — upstream's drops 9 files that exist here and adds 117 that do not; it is only the
`--full` regeneration input.

Two measurements that bind future translation syncs:

- **The `.po` files are not compiled by xmake.** `scripts/run_gettext.bat` (Windows) / `.sh`
  (flatpak) runs `msgfmt --check-format` into `resources/i18n/<lang>/OrcaSlicer.mo`, and `*.mo` is
  gitignored. A build tree or package only carries a catalog once that script has run; the flatpak
  manifest calls it, nothing in `xmake.lua` does.
- **Catalog set = 23, `.pot` = 9,906 msgids, every catalog = 9,906.** A future sync can assert
  these three numbers instead of re-diffing 570k lines.

Upstream's own catalogs are not fully glossary-clean: de `Extrude` (no context) reads "Extrusion"
where the glossary prescribes "Extrudieren" (at the base it read "Extrudieren"; the change is
upstream's, in-range), and ru carries two pre-existing placeholder drifts — `Filament does not match
the filament in AMS slot. ...` renders two literal `%s`, and `Select connected printers (0/6)` renders
a literal `%d`. Both ru strings are identical at `33909a51cd`, so the sync neither fixes nor
introduces them; they are recorded rather than hand-edited, so the snapshot stays byte-identical to
upstream and the next sync stays conflict-free.

Upstream ships **23** catalogs. The fork shipped 22 before ticket 07; the extra is `eu` (Basque),
which is now shipped here too, so both sides carry the same 23.

## Adopted — features (each carries a pnp prerequisite where its effect needs one)

| Series | Commits | Volume | Prerequisite | Ticket |
|---|---|---|---|---|
| UltiMaker host (`6e4be42a04` + 5 follow-ups) | 6 | +1,184 / 738 code lines, 19 files | none — `PrintHost` subclass | 08 |
| IMEX / iXex | 45 | +3,528, 12 paths | **Closed (2026-11-29).** PNP P1.0–P1.3 landed (`a72bf524` in pnp, submodule bump `a5ee18a8b4`, staged via `xmake pnp`): 8 IMEX host keys + shared `printer_extruder_id` in `HOST_RUNTIME_KEYS`, `read_3mf_plate_metadata` stamping `imex_parallel_mode`/`imex_head_filament_map`, `slicer-ir::imex` copy/mirror/parking/mode-G-code/placeholder expansion, identity-only head-map guard, Span refusal, and `imex_copy_2tool.3mf` acceptance fixture (5/5 e2e green). Fork C++/GUI half of upstream PR #13086 (`aa14598e32`) landed as `c15df4f1e7` (`IMEXHelpers`, `IMEXZones`, `IMEXArrange`, `IMEXModesCtrl`, `IMEXFilamentPickerPopover`, 16 `plate_imex_*.svg` icons, `bbs_3mf`, `PartPlate`, `Plater`, `Tab`, `ArrangeJob`, `GLCanvas3D`, `GCodeViewer`, hand-ported around fork's empty `Print::process` stub and absent color-mixing/X-Ray/render-split). Live GUI walkthrough via `cua-driver` caught and fixed two `PnpConfigTranslator.cpp` truncation bugs (`imex_mode_*` / `printer_extruder_id` collapsed to element 0; `printable_area` collapsed to point 0 while only `bed_shape` got the full polygon). Verified: `xmake build OrcaSlicer_app_gui` green, 7/7 `xmake test` (`725` assertions in `147` `[IMEX]` cases, `1,139` assertions in `pnp_config_translator_tests`), bundled `pnp_cli.exe` slices `imex_copy_2tool.3mf` (`SET_PRINT_MODE MODE=COPY01`, `T0`/`T1`), and live GUI Mirror slice (`SET_PRINT_MODE MODE=MIRROR`, alternating `T0`/`T1` across 100 layers, `24.78 m / 73.92 g`, mirrored toolpaths rendered in T1's zone) with 3 screenshots in `assets/09/` (`01-imex-prepare-zones-ghosts.png`, `02-imex-printer-modes.png`, `03-imex-sliced-preview.png`); zero open gaps | 09 |
| Belt printers | 54 | +2,625, 17 files | **Closed after reopen & audit (2026-11-29).** Initial closure (`bacd5cf2` / `834d5e1e0a`) failed audit (silent empty G-code on ordinary parts, unasserted expected files, tautological round-trip test, unused infinite-Y, unsynced tilt, missing GUI/support/brim/purge). Reopen landed in 8 paired pieces (`07883095`..`893cf4cc` in pnp; `daaffe78cb`..`ac82ed0370` + closure in fork): plate-wide `belt_z_shift`, `bed_shape` `rev_*` fix, full-XYZ tracking, belt header, frame-tilt decouple, `build_plate_tilt_y`, raft refusal, belt support floor (traditional + tree), belt brim & first-layer band (plus inherited `min_skirt_length` fix caught in live GUI slice), general flush-into (infill/support/objects), belt purge prism, and full GUI presentation/tilt-sync/G-code preview (`BeltTransform`). Verified: 13/13 `belt_acceptance_tdd`, 21/21 `slicer-ir` belt tests, 7/7 `xmake test` (39 `BeltTransform` assertions), bundled `pnp_cli.exe` re-import error `0.0000 mm` (12,433 extrusions, 352 layers), and live `cua-driver 0.68` GUI walkthrough screenshots in `assets/10/` (`01-belt-preset-plate.png`, `02-belt-gcode-preview.png`, `03-belt-raw-gcode-toggle.png`) | 10 |
| Plugin host | 168 | +23,083, 57 files | **Closed (2026-11-29).** Wasm-only (P3.1–P3.7, zero Python/pybind11). Backend landed (`e5da8dca` in pnp, submodule bump `b657ad379f`, staged via `xmake pnp`): `slicer:plugin-pages@1.0.0` WIT + `pnp_cli plugin page-data` (64 KiB/1 MiB caps), `[[pages]]` manifest validation, `.pnp-audit.json` SHA-256 audit, sequential `GCodePostProcess` filter-chain ordering in `dag.rs`, `gcode_stamp/` + `broken_manifest/` fixtures (`plugin_acceptance_tdd` 7/7 green, `slicer-scheduler` all green). Fork half landed (`f764343412`): `PnpPluginManager`, `PnpPluginDialog` (Help → Plugins...), `PnpPluginPageDialog` (WebView2 `https://pnp-plugin.local/`, strict CSP, `window.pnpPlugin.pageData` bridge), `PnpSlicingProcess` verified-plugin `--module-dir` wiring, and 28 Catch2 assertions (`xmake test` 7/7 green). Live GUI walkthrough verified in `assets/11/` (`01`–`04`), including `; PLUGIN-STAMP` in GUI-sliced G-code. Dropped Python capabilities (`pages` as Python, `script`, `printerAgent`, `slicingPipeline` hook in `Print::process`) and the 4 ticket-13 handover commits (`ecddf3d18f`, `dfd3444ae7`, `ff96cce7c3`, `a5413efc37`) recorded as rejected (substrate absent) | 11 |
| DeviceCore / printer agent — PR #14837 (`edab1c0dc1`) | 52 | 342 paths; `src` 129 files, +9,047/−2,344 | none from pnp. Brings the Bambu plug-in 02.08.01 series and `SLIC3R_VERSION` `02.08.01.55`. **Landed `e2dc72c976`**; the other 49 DeviceCore-path commits are dispositioned below | 13 |
| Design / CAD | 265 on CAD paths (~299 in the wider Design series); 140 non-merge on `src/*/CAD` + `deps/SLVS` | +45,608, 35 files | **Closed (2026-12-03).** none from pnp. **SLVS landed (ticket 14):** `deps_src/SLVS` = `JacobStoren/SolveSpaceLib@4d8704523e` (SHA-256 verified; no Conan recipe), `slvs` xmake target, `[SLVS]` smoke test 8/8, test-only link. **Decided:** OCCT 7.6.0 → 8.0.1 via Conan Center, with `78a4f2867c` #16089 non-CAD hunks, `8790b07773` #16290 and `cdd695117f` #17720, inside ticket 19 (ticket 17). Substrate adopted: `66b300987b` #15811 (21), `824b216f18` #15706 (22), `fa5f7e3db4` #17050 + `d0966a0502` #16840 (23); `d47fb804c3` AuiMgr, the `0fc62d03b9`/`e0410db22e` gate and `McpControl` ride in ticket 20 (ticket 18). **Ticket 19 landed (2026-12-01):** OCCT 8.0.1 builds from the ported repo recipe (tcl removed, Draw off, cone-seam patch), `freetype` 2.13.2 + `rapidjson` 1.1.0 in the lock; `src/libslic3r/CAD` 16 files at head; `Model::cad_recipe` + `orca_cad.bin`/legacy `SnapOrca_cad.bin` round trip with a 1 GiB cap; `[CadDocument]` 244 cases, `[SketchEdit]`/`[slvs]` 53, `[Step]` 2, `xmake test` 7/7. **Ticket 21 landed (2026-12-02):** lazy main-window pages (`a8188ca681`) on the string-notebook prerequisite (`56c28fc102` + `PositionAfter` from `1e87d56482`), with `66b300987b`/`237cd10eb5` hand-ported; 7/7 suites, 124 assertions/26 cases, five tabs walked. **Ticket 22 landed (2026-12-03):** assignable shortcuts (`0096d7da01`: `824b216f18` + six follow-ups), Speed Dial/Publish 3MF dropped, belt `B` registered, `GoToDesign` compiled out until ticket 20; 7/7 suites, `[Shortcuts]` 376 assertions/23 cases. **Ticket 23 landed (2026-12-03):** original body names on STEP/AMF/3MF import; 7/7 suites. **Ticket 20 landed (2026-12-03):** `src/slic3r/GUI/CAD/` (16 files), `AuiMgr` (`d47fb804c3`), 91 icons, studio-lighting shaders, GUI seams, `option("slic3r_cad")` + `enable_cad_feature` gate (`6af0b1d8e4`); 7/7 suites (`slic3rutils_tests` 1,266 assertions / 135 cases), full GUI walkthrough in `assets/20/`, `OrcaSlicer.dll` +10.0 MiB (+10.02 MiB package) | 14, 19–23 |

Ticket 19 landed as `afadd24be1` (`OCCT 8.0.1 + libslic3r/CAD`). **The bump was a recipe port, not a
ConanCenter swap:** ConanCenter's 8.0.1 recipe requires `tcl/8.6.10` even with
`with_tk=False`, and tcl 8.6 cannot build under VS 18 2026, so the fork's recipe was ported to
8.0.1 (tcl dropped, `BUILD_MODULE_Draw=OFF`, the #17720 seam-pcurve patch applied from
`conandata.yml`). The only Windows static binary there is `with_tk=True`, so OCCT was built from
source (51 libraries, Ninja). The graph moved with it: `freetype` 2.12.1 → 2.13.2 (8.0.1 requires
`>=2.13.2`), `rapidjson/1.1.0` becomes an unconditional OCCT requirement, and freetype 2.13.2
pulls `brotli/1.2.1`; `conan/conan.lock` and `profile_host.txt` re-resolved. `src/libslic3r/CAD`
was taken whole at `808dd7dff8` (byte-identical); `Model::cad_recipe` and the
`Metadata/orca_cad.bin` round trip (1 GiB streaming cap, legacy `SnapOrca_cad.bin` read) are the
only `Model`/`bbs_3mf` changes. Tests: the three upstream CAD files plus their fixtures, 3MF
round-trip/precedence/hostile-input cases, and a new `test_step.cpp` whose two cases import
chamfered and cone STEP files as closed solids with analytic volumes — repeatable evidence for
#16290/#17720 while upstream's `test_step.cpp` waits for ticket 23's body-name API. `slvs` moved
onto `libslic3r` and `layout.lua` ships `licenses/SLVS.txt` on all four layouts. `xmake test` 7/7;
walkthrough screenshots in `assets/19/`.

Ticket 19 per-SHA dispositions:

| Upstream SHA | Disposition | Ticket | Evidence / divergence |
|---|---|---|---|
| `78a4f2867c` (#16089) | adopted (partial, hand-ported) | 19 | `Format/STEP.cpp/.hpp`, `Format/svg.cpp`, `Shape/TextShape.cpp` OCCT 8.0.1 API hunks (`afadd24be1`); two hand-resolved hunks (STEP include block, `StepProgressIncdicator::Show`). CAD hunks arrive via the `808dd7dff8` snapshot; upstream CMake/deps OCCT hunks dropped (Conan recipe owns OCCT) |
| `8790b07773` (#16290) | adopted (via OCCT patch) | 19 | Superseded by #17720's `patches/0001-BRepMesh-seam-pcurve-selection.patch` in `conan/recipes/opencascade/conandata.yml` (keeps #16290's chamfer fix); verified by `[Step]` chamfered plate volume & closed-solid test + GUI walkthrough |
| `cdd695117f` (#17720) | adopted (partial) | 19 | `patches/0001-BRepMesh-seam-pcurve-selection.patch` applied in `conan/recipes/opencascade/conandata.yml`, plus `deps_src/admesh/connect.cpp` zero-tolerance guard (`afadd24be1`); verified by `[Step]` truncated-cone seam test + GUI walkthrough |
| `808dd7dff8` (`src/libslic3r/CAD/*`) | adopted (wholesale) | 19 | 16 CAD document/sketch/solver files taken byte-identical at `808dd7dff8` (`afadd24be1`) + `test_caddocument.cpp`, `test_sketchedit.cpp`, `test_slvs_constraints.cpp` and fixtures |

### Ticket 21 — Lazy main-window pages (closed 2026-12-02)

`66b300987b` is written against the string-based notebook refactor, which this fork had never
taken. Both prerequisite commits are in range and were ported first; without them the fixed
`TabPosition` indices shift when a lazy page is inserted or removed.

| SHA | Date | Disposition | Evidence / divergence | Ticket |
|---|---|---|---|---|
| `56c28fc102` | 07-28 | adopted (prerequisite, 16 files) | Notebook/tabs keyed by stable string ids; test/CMake hunks excluded. Hand-ported as `a8188ca681` | 21 |
| `1e87d56482` | 08-19 | adopted (partial) | `PositionAfter`, the `GetPageName` consumers needed by #15811, and `show_device()`'s `want_web_device_tab` rule (no `Device (Web)` tab for Bambu-device-tab presets); `PluginPages`/`AppConfig` simplification not applicable (fork has no `PluginPages`) | 21 |
| `66b300987b` | 09-23 | adopted (hand-port, 52 files) | 11 conflict sites. CAD hunks left to ticket 20; `m_plugin_pages` calls dropped (no `PluginPages`); `ProjectPanel::shutdown` dropped (the task it stops arrives with unpicked `ef4815b26c`); `Plater::remove_dock_panes` dropped (absent); `end_frame()` added minimally instead of `213c6569ab`'s render split | 21 |
| `237cd10eb5` | 09-26 | adopted (hand-port) | GL resources at idle, staged `PartPlate` texture loads, hidden Prepare layout, `Tab` visibility, `IdleScheduler` hunks; the `web/model/index.html` script-order hunk landed in follow-up `8c682908da` | 21 |
| `3610d8bb35` | 10-29 | adopted (follow-up `8c682908da`) | `in_nested_loop()` guard: no prebuild inside `wxYield()` or a modal loop. Not in `a8188ca681` despite first being recorded so | 21 |
| `38df8022e3` | 10-03 | adopted (via head) | `LazyPage::Show` builds before showing on MSW | 21 |
| `e2acd9ec06` | 11-03 | not adopted | UV-editor lazy build and refresh shortcuts; separate startup work, not a main-window page | — |

Verification: `xmake build OrcaSlicer_app_gui` green; `xmake test` 7/7 (64.391 s); new
`[Lazy]`/`[StagedBuild]`/`[PrebuildQueue]` cases 124 assertions in 26 cases. Walkthrough covers
Home, Prepare, Preview, Device (web) and Project, then a French dark-mode recreate. Calibration
never appeared (non-Bambu device layout), so its click-through is the ticket's recorded gap.

### Ticket 22 — Assignable keyboard shortcuts (closed 2026-12-03)

The base pick and six follow-ups landed as one hand-port, `0096d7da01`. Fork-wide divergence: this fork has no
Speed Dial and no *Publish 3MF* menu, so `Shortcut::SpeedDial`, `Shortcut::Publish3mf`, the
`Speed Dial` dialog section and `focus_keeps_space()` are dropped from every pick that carries
them. `GoToDesign` lands behind `#ifdef SLIC3R_CAD` and is compiled out until ticket 20 defines it.

| SHA | Date | Disposition | Evidence / divergence | Ticket |
|---|---|---|---|---|
| `824b216f18` (#15706) | 09-21 | adopted (hand-port, 49 of 52 files) | Conflicts in `GLCanvas3D.cpp/.hpp`, `GUI_App.cpp`, `GUI_Factories.cpp`, `KBShortcutsDialog.cpp`, `MainFrame.cpp` (11 sites), `Plater.cpp`, `Preferences.cpp`. `on_char`/`on_key` taken at the pick with its `SLIC3R_CAD` sketch-tool blocks removed (ticket 20); `KBShortcutsDialog.cpp` taken whole (the fork's copy predated the base's `L_CONTEXT` keys); fork's lazy `make_diff_dialog()` kept. Dropped: `GLGizmoHollow.cpp`, `GLGizmoSlaSupports.cpp` (SLA, rule 3), `NativeCommands.cpp` (absent), the Speed Dial preference block. `_L_CONTEXT`/`_u8L_CONTEXT` added to `I18N.hpp` (from unpicked `d6cb667b89`). `test_shortcuts.cpp` taken; its `Publish3mf` section check uses `ImportModel` | 22 |
| `93b58a2034` (#15862) | 09-25 | adopted (hand-port) | Speed Dial section and rows dropped; the `#ifndef __APPLE__` guard on the Ctrl+Tab row kept | 22 |
| `0f59cd5d05` (#16558) | 10-18 | adopted (hand-port) | `focus_keeps_space()` dropped (Speed Dial only). Test half: the three `owns_key`/modal/InputText cases ported into a new `tests/slic3rutils/test_imgui_wrapper.cpp`; upstream's wheel cases in that file belong to unpicked `92b5301bf6` and are not ported. "Speed Dial Space exemption" test now checks every Global binding | 22 |
| `857896dc6b` | 10-21 | adopted (hand-port) | `Shortcut::Quit` (Ctrl+Q); Speed Dial context dropped | 22 |
| `af16875afb` (#16301) | 10-27 | adopted (hand-port) | Go-to-tab and Ctrl+Tab cycling; the `m_design_page` focus line is `SLIC3R_CAD`-guarded | 22 |
| `42608687e5` (#16918) | 10-28 | adopted | Removes `Field.cpp`'s Ctrl+1..4 key-up handler (AltGr typing switched tabs); `GoToHome`/`GoToMultiDevice`/`GoToCalibration` added, `GoToDesign` guarded. `.claude/` skill-doc hunk dropped | 22 |
| `4b21b29cd2` (#17373) | 11-12 | adopted (hand-port) | `Shortcut::ReloadFromDisk`; `GUI_Factories.cpp` include conflict only | 22 |
| `e8a499df7b` | 10-04 | adopted (fork-native equivalent) | Ticket 10's belt `B` toggle was a raw `case 'B'` in `on_char`, which #15706 removes; registered as `Shortcut::ToggleBeltRawGcode` (Preview, `B`) dispatching to the fork's `toggle_belt_show_designed()`/`refresh_belt_view()` | 22 |
| `e34f4aa0e5`, `dda58b07cd` | 10-06/07 | not adopted | Upstream belt-series churn on the same row; the fork's belt preview is ticket 10's own | — |
| `25ec403156` (#16159) | 10-09 | not adopted (substrate absent) | Its shortcut hunk is `GizmoDisplacement`; the texture-displacement gizmo is not in this fork | — |
| `f92f75e0fa` (#13777), `4083b7996c` | 10-20/22 | not adopted (substrate absent) | `ShowCollisionVolumes` belongs to multiple/3D bed exclusion volumes, not in this fork | — |
| `7791044458` | 10-28 | not adopted (substrate absent) | `KeyChord::parse_modifier` belongs to unpicked `GUI/Mcp/` (`McpToolsUi` / `UiInspector`), not CAD `GUI/CAD/McpControl` (verified in ticket 20) | — |
| `643319c40b` | 11-09 | rejected (substrate removed) | `ToggleRunScript` for the Python Run Script panel; no Python host (ticket 11) | — |
| `1a5f91d727` | 10-02 | rejected (already listed) | Include sweep | — |

Verification: `xmake build -j6 OrcaSlicer_app_gui` green (657.672 s); `xmake test -j6` 7/7
(69.515 s); `[Shortcuts]` 376 assertions in 23 cases, `[ImGuiWrapper]` 14 in 3. Walkthrough in
[the ticket](tickets/22-assignable-shortcuts.md#resolution).

### Ticket 23 — Original body names on import (closed 2026-12-03)

All picks below landed as one hand-port, `9a1e04cfbd`.

| SHA | Date | Disposition | Evidence / divergence | Ticket |
|---|---|---|---|---|
| `fa5f7e3db4` (#17050) | 11-03 | adopted (hand-port) | Omitted: the texture-displacement check in `has_individual_part_settings()`. `StepMeshDialog.cpp` keeps the fork's *Wiki Guide* link and checkbox layout (upstream's wiki button needs `ButtonType::Circle`, absent). Tests: `test_object_list.cpp` holds only this pick's cases (the sort cases need the unpicked `ObjectOrder`); `ScopedSlic3rTemporaryDir` added to `test_utils.hpp`; `test_3mf.cpp` gains a local `store_project` and uses `load_bbs_project` | 23 |
| `d0966a0502` (#16840) | — | adopted (partial) | `Format/ProjectStrategy.hpp` split only. `Plater.hpp` forward declarations and the matching includes not taken (compile-time only) | 23 |
| `e56fd1ed44` (#17825) | 11-25 | adopted | Was "not landed" under ticket 06; #17050 introduces the defect it fixes | 23 |
| `6d1584844e` (#15406) | 08-27 | adopted (partial) | `STEP.cpp` `isUtf8`/`isGBK` only. `OBJ.cpp` hunk and its tests not taken; the 2-byte path is covered by #17050's Cyrillic `[Step]` cases | 23 |
| `d55e32fed4` (#16060) | 10-09 | adopted | AMF null dereference. Its case arrives with `test_amf.cpp` | 23 |
| `6d35ff6b9a` (#16366) | 10-12 | adopted (partial) | Only the shell / loose-face split in `getNamedSolids`. The CGAL Fix Model rewrite is not taken | 23 |

Verification: app build green; `xmake test` 7/7. Walkthrough and gaps in
[the ticket](tickets/23-import-body-names.md#resolution).

### Ticket 20 — Design tab GUI port (closed 2026-12-03)

All picks below landed together as `6af0b1d8e4`.

| SHA | Date | Disposition | Evidence / divergence | Ticket |
|---|---|---|---|---|
| `808dd7dff8` (`src/slic3r/GUI/CAD/*`, icons, test) | 11-28 | adopted (wholesale, 16 C++ files + 91 SVGs + `test_design_sketch_tool.cpp`) | Verbatim snapshot at `808dd7dff8`, including `McpControl` unchanged and 3 non-`design_*` icons (`color_palette.svg`, `toolbar_add_plate_bodies.svg`, `toolbar_add_plate_bodies_dark.svg`). Only fork-side edit inside `GUI/CAD/`: explicit lambda captures (`k_dress`, `k_bool`, `k_pat`, `mate_base`, `base`) in 8 lambdas of `DesignPanel.cpp` for MSVC C++17 `C3493`. `DesignCanvas.cpp` compiled verbatim against `PnpSlicingProcess`. `StatusPanel.cpp` and `GLGizmosManager` required zero hunks at `808dd7dff8` (`e027f8b225` already removed Prepare CAD gizmos) | 20 |
| `d47fb804c3` | — | adopted (hand-port) | `AuiMgr.{hpp,cpp}` verbatim; `GLToolbar` `CollapseSide` + `setup_collapse_toolbar()`, `GLCanvas3D` collapse toolbar, `Plater` migrated off local `FloatFrame`/`AuiMgr`, `MainFrame` View → *Reset Window Layout* | 20 |
| `0fc62d03b9` / `e0410db22e` | — | adopted (hand-port + xmake) | Runtime gate `enable_cad_feature = false` in `AppConfig`/`Preferences` (*CAD feature (experimental)*) + `Control → Design` prefs; build gate `option("slic3r_cad")` (default on, defines `SLIC3R_CAD`) in `xmake.lua` | 20 |
| `b8d45c6bb1` | — | adopted (hand-port) | Studio lighting (`lighting_model`, `world_up_eye`, `studio_shade()`) in `resources/shaders/{110,140}/phong.fs` and `GLCanvas3D::set_studio_lighting()` | 20 |
| `b67269ccc4` | — | adopted (hand-port) | `GLVolume::depth_bias` + `GL_POLYGON_OFFSET_FILL` in `3DScene.{hpp,cpp}` | 20 |
| `e7545f0bc0` | — | adopted (hand-port) | Multi-part `ObjectList::load_mesh_object(parts, name, center)` in `GUI_ObjectList.{hpp,cpp}` | 20 |
| `01aa6903f0` | — | adopted (hand-port) | `GLCanvas3D::_refresh_if_shown_on_screen()` returning `bool` | 20 |
| `b32f28e712` | — | adopted (partial) | Only `Button::SetIconSpacing(int)` / `m_icon_spacing = 5` in `Widgets/Button.{hpp,cpp}`, called by `DesignPanel.cpp:264` | 20 |

Verification: `xmake build -j4 OrcaSlicer_app_gui` green; `xmake test -j4` 7/7 (`slic3rutils_tests`
1,266 assertions in 135 cases, up from 1,014 / 103); shipped package delta `OrcaSlicer.dll`
+10,467,328 B (+9.98 MiB, +17.1%), full package +91 files / +10,507,466 B (+10.02 MiB, +2.20%).
Walkthrough (`assets/20/01`–`07`) and gaps in [the ticket](tickets/20-design-tab-gui.md#resolution).

Ticket 12's prerequisite specification is
[assets/12/pnp-prerequisites.md](assets/12/pnp-prerequisites.md): it pins the host-key sets, the
IMEX plate-metadata transport, the belt transform order, the Wasm plugin/page ABI, the acceptance
fixtures and the merge gates. Order: belt (10) → IMEX (09) → plugin (11).

Ticket 08 landed as `dc370ee79b`. The whole host was taken **at upstream head** rather than at
`6e4be42a04`, because the five follow-ups are all in-range and the head file also carries
`e40030cf81`'s hunks (its only `UltiMaker.*` change deletes the host's private
`get_err_code_from_body` in favour of the shared `PrintHost::get_err_code_from_body` ported by
ticket 02). The other hunks — `PrintConfig.cpp/.hpp`, `PrintHost.cpp`,
`PhysicalPrinterDialog.cpp/.hpp` — applied cleanly with `git apply --3way`. Dropped: the
`src/slic3r/CMakeLists.txt` registration (CMake removed), `OrcaSlicer.pot` and
`localization/i18n/list.txt` (ticket 07 owns the catalogs and already carries the strings), and the
profile half (`git diff 808dd7dff8 HEAD -- resources/profiles/UltiMaker` is empty). The host is
verified against a local stub up to the connection/auth/API-key paths; the upload POST is a gap
recorded in the ticket, because the GUI's Print action never reached the send dialog.

Ticket 13 landed as `e2dc72c976`: PR #14837's merge diff (`edab1c0dc1^1..edab1c0dc1`), taken
whole. Source verdict: **CLEAN**. `git apply --3way` over `src`, `tests`, `version.inc` and
`resources/{hms,images,printers}` (342 paths) left no conflict markers. The survey's "110
commits" assumed a per-commit replay, but the July DeviceCore commits depend on the PR's
non-DeviceCore commits, so a per-commit replay conflicts at the first pick. Fork-side edit: one
include swap in `SelectMachine.cpp` (`BackgroundSlicingProcess.hpp` → `PnpSlicingProcess.hpp`).
Dropped: CMake hunks, and the two `src/slic3r/plugin/**` capability headers. **Version:**
`SLIC3R_VERSION` → `02.08.01.55` (`version.inc` + `xmake.lua` mirror), by user decision; it is
the Bambu plug-in compatibility number, while the app version stays `2.5.0-pnp`. Tests:
`test_dev_mapping.cpp` and `test_network_versions.cpp` are taken whole (globbed), and
`test_bambu_networking.cpp` is updated.

The 49 non-merge DeviceCore/DeviceTab-path commits outside the PR:

| Disposition | SHAs |
|---|---|
| Ticket 11 (rejected — substrate absent) | `ecddf3d18f`, `dfd3444ae7`, `ff96cce7c3`, `a5413efc37` (Python plugins / lifecycle events / Python printer-agent infrastructure; Wasm-only host does not adopt Python or C++ lifecycle events) |
| Ticket 15 (dispositioned below) | `1534268183`, `159e577543`, `38f5c84e7f`, `aae83220f1`, `e9d421050e`, `4aa0e1d60b`, `176bb6062f`, `a5be8075e9`, `b86501cd3c`, `96d7742974`, `a8a597c6d5`, `188782518d`, `de3af0b7de`, `913c622574`, `a5210459ee`, `b6ca378b23`, `f7f0c82abb`, `8d528b2a8f` |
| Already landed | `27cafaa06c` (ticket 06, `c30bb752f2`) |
| Deferred, not DeviceCore features | `66b300987b` lazy-loaded panels (**since adopted as ticket 21**, CAD substrate), `71bb400e46` multi-variant, `63044b7661` layout inspector, `d6cb667b89` localization refactor, `eb5b9a77b9` string improvements, `23bd320076` two bugs + warnings |
| Rejected, no behaviour change | Header/include/warning sweeps: `1a5f91d727`, `84657ff11e`, `4895bc03b4`, `73d32d4791`, `23546e71ce`, `6639a32b0c`, `6cd5feed79`, `30902561c0`, `9cb9f9694f`, `59acdedd06`, `e7ca4fb87e`, `d127db4d99`, `f18eb21b82`, `0f5891f25d`, `eebc82cc95`, `0b6bbd85bd`, `fcf6f0a3a5`, `36740ffdd8`, `1e4b48c548`, `524fd5e9c0`; plus `e821665e4b` (Claude PO tool) |

### Ticket 15 — DeviceCore follow-ups

All 18 candidates were measured against `pnp/main` after ticket 13, then re-measured after each
landing. Three commits outside the list were added: the two direct follow-ups of `4aa0e1d60b`, without
which its translation is incomplete, and `32b1e69fdd`, which `913c622574`'s test needs.

| SHA | Disposition | Landed as | Source | Note |
|---|---|---|---|---|
| `f7f0c82abb` | Adopted | `9ace75112a` | CLEAN | Dark-theme backgrounds. **Not** `__APPLE__`-only as ticket 15 assumed: the `Plater.cpp` chip colours, the `SelectMachine.cpp` timelapse popup and the `sys_color_changed` re-apply also run on Windows |
| `176bb6062f` | Adopted | `18080919c9` | CLEAN | Startup use-after-free iterating `m_local_machines` while erasing |
| `b86501cd3c` | Adopted | `b31e580216` | CLEAN | `unsigned_studio` dialog latched once per connection episode |
| `8d528b2a8f` | Adopted | `37018ee7fb` | CLEAN | No `set_user_selected_machine` from the subscribe-retry path |
| `a5be8075e9` | Adopted | `b0a1348e9a` | CLEAN | `load_last_machine` uses cloud machines and the remembered one; no arbitrary LAN auto-connect |
| `a5210459ee` | Adopted (hand-port) | `feffa5f3a9` | CONFLICT | AMS firmware map ordered; context-only conflict on the fork's "Orca: unordered" comments |
| `188782518d` | Adopted (hand-port) | `86ab0703a7` | CONFLICT | Moonraker `bind_detect` uses the entered address. The C11 fallback is limited to Bambu by checking the printer agent active at insert, not `MachineObject::printer_agent_id`, which comes from `159e577543` and is absent here |
| `a8a597c6d5` | Adopted (hand-port) | `792ecef383` | CONFLICT | `reselect_cloud_machine()` skips LAN printers. Only the insertion point conflicted (`get_my_machine_list` takes no agent id here) |
| `4aa0e1d60b` | Adopted (hand-port) | `3b8ea74b88` | CONFLICT | **Closes a ticket 03 regression.** Ticket 03's profile snapshot brought content-addressed ids (`Bambu PLA Basic @base` went from `GFA00` to `OFoiVqVM`) without this translation. `bambu_filament_ids.json` is taken at head `808dd7dff8`, and the translation is added to the fork's five `start_*` bodies (upstream uses a `dispatch_start` template). Omitted: `ColorDecomposeSupport.cpp` (absent), `scripts/`, the CI workflow, and `docs/HLSD` |
| `506dd497db` | Adopted (added) | `21a4c171f6` | CONFLICT | H2C nozzle-rack keys `cate` / `fila_id` added to the rewrite. Include-only conflict |
| `a3e4841796` | Adopted (added) | `84305227fa` | CONFLICT | Colour-code lookup falls back to the Bambu id. Include-only conflict |
| `913c622574` | Partial | `fb534fde5b` | CONFLICT | Only the "keep AMS-synced filaments" half (`install_slot_filaments` and its test). The remember-last-printer half goes to ticket 16 → **ticket 25** |
| `32b1e69fdd` | Adopted (added, prerequisite) | `4ae0d50143` | CLEAN (source) | `AppConfig::set(section, key, const char*)` and a section-scoped `get_bool`. Without the overload, a string literal binds to the `bool` overload and is stored as `"true"`; the ported `913c622574` test exposed this. Here every production literal passed to the 3-argument `set` is `"true"`, so no stored value changes. Test cases ported; `test_shortcuts.cpp` is absent here |
| `1534268183` | Rejected — substrate absent | — | CONFLICT | Branch commit of #15111. It wires Python `plugin_mgr` callbacks (ticket 11 rejected these), and its swap reset needs #15111 |
| `38f5c84e7f` | Rejected — superseded | — | CONFLICT | #15111 branch twin of `a5be8075e9` (already landed). Its only difference is #15111's "no first-machine fallback" |
| `aae83220f1`, `e9d421050e` | Deferred → ticket 16 → **ticket 25** | — | CLEAN / CONFLICT | #15134 access-code merge + "Device (Web)". Adopted by ticket 16 into ticket 25 |
| `159e577543` (`dc75ce6811`) | Deferred → ticket 16 → **ticket 25** | — | CONFLICT | #15147 per-agent isolation. Adopted verbatim (no dual-write) by ticket 16 into ticket 25 |
| `de3af0b7de` | Deferred → ticket 16 → **ticket 25** | — | CONFLICT | #15550 Moonraker trusted-client auth. Adopted by ticket 16 into ticket 25 |
| `b6ca378b23` | Deferred → ticket 16 → **ticket 26** | — | CONFLICT | #16723 Qidi Box mapping & connect retries (`native_device_tab` dropped — reverted upstream by `fcab66ca9e` #17162). Adopted by ticket 16 into ticket 26 alongside the ~19 non-Bambu agent commits up to `808dd7dff8` |
| `96d7742974` | Deferred → ticket 16 → **ticket 25** | — | CONFLICT | #17062 per-printer Bambu LAN CA (`ca_file` on `BBLocalMachine`). Adopted by ticket 16 into ticket 25 |

### Ticket 16 — Printer-agent UI series (grilling, closed 2026-12-01)

Decided to adopt upstream's printer-agent UI series **without Python plugins** in PR B across
two tickets, with [ticket 21](tickets/21-lazy-main-window-pages.md) blocked on ticket 25:

- **Ticket 25 (`Printer-agent UI, device isolation, Moonraker auth and Bambu CA`):**
  `38cb1ae8d1` (#15110, newly surfaced prerequisite; `use_printer_agents` default `false`, tooltip
  reworded to built-in printer agents), `dc2796209f` (#15111, minus its two absent Python-plugin
  hunks), `fd63164268` (#15645, `PrinterAgentChoice` preset undo), `e9d421050e` / `aae83220f1`
  (#15134), `dc75ce6811` / `159e577543` (#15147, verbatim with no dual-write), `de3af0b7de`
  (#15550), `96d7742974` (#17062), and `913c622574` (#17086, remaining remember-last-printer half).
- **Ticket 26 (`Non-Bambu built-in printer agents sync`):** `MoonrakerPrinterAgent`,
  `QidiPrinterAgent`, `CrealityPrintAgent`, and `SnapmakerPrinterAgent` synced to `808dd7dff8` —
  taking `b6ca378b23` (#16723 minus `native_device_tab`, reverted by `fcab66ca9e` #17162),
  `187baae4ee` (#16968, fixes `.gcode.3mf` zip uploaded as `.gcode` under `use_printer_agents`),
  non-Python Moonraker/Qidi transport hunks from `a5413efc37` (#15710/#104), and the hang/freeze/
  filament-sync commits (`da4d766d46`, `a2b1a2f3e7`, `1d977f02fd`, `07da005fab`, `bac7112046`,
  `4804b54cd1`, `f92dc78be0`, `e00f4b7008`, `0d1c53d36e`, `20388f846d`, `58fc8a7c1f`, `fabad6114a`,
  `2054242884`, `d67e0d8dc4`, `c77020e654`, `0b1d825142`, `54f46ca3b0`).

### Ticket 25 — Printer-agent UI, device isolation, Moonraker auth and Bambu CA (closed 2026-12-01)

All eight picks landed on `pnp/main`. Source applicability measured with
`git show <sha> | git apply --3way --check -v --exclude='tests/*'` before each pick, then re-measured
after each landing (the later picks' conflicts are against upstream's own newer tree, not the fork
base). Commit order is upstream's; `#15134` and `#15147` share one commit because they touch the
same AppConfig/DeviceManager surface and the access-code merge is #15147's prerequisite.

| SHA | Disposition | Landed as | Source | Note |
|---|---|---|---|---|
| `38cb1ae8d1` (#15110) | Adopted | `f8df539a66` | CLEAN | `use_printer_agents` default `false`; tooltip reworded to **built-in printer agents** (fork plugin host is Wasm-only) |
| `dc2796209f` (#15111) | Adopted, two hunks omitted | `530e383456` | CONFLICT | Python-plugin hunks dropped (`GUI_App::init_plugin_gui_wiring`, NetworkAgentFactory Python registration — neither exists here). `PrinterAgentChoice` renders a **flat** agent list: the fork has no `PrinterAgentInfo::plugin_identifier`/`is_plugin()`, so upstream's System agents / Plugins grouping has nothing to group |
| `fd63164268` (#15645) | Adopted | `5641175545` | CONFLICT | Uses the real registered `printer_agent` option (`get_option`) so it joins `m_opt_map`; IMEX `reload_config` block kept alongside upstream's removal of the manual sync |
| `e9d421050e` (#15134) | Adopted | `ce27649b83` | CLEAN after #15111/#15645 | `aae83220f1` subsumed. Empty code → `88888888` at both binding dialogs is upstream's transitional behaviour; #15550 narrows the Moonraker path again |
| `159e577543` (`dc75ce6811`, #15147) | Adopted verbatim, no dual-write | `ce27649b83` | CONFLICT | Only `reselect_cloud_machine()`'s insertion point conflicted. Replaces ticket 15's `188782518d` C11 workaround with `obj->printer_agent_id` |
| `de3af0b7de` (#15550) | Adopted with interface adaptation | `7387be61f7` | CONFLICT | `PrinterConnectionParams` is an unpicked upstream refactor; the CA travels through a new `IPrinterAgent::set_printer_ca_file()` and `default_lan_username()`, while `connect_printer` keeps the six-argument signature. `DeviceManager` gained an injected `AppConfig`, `get_app_config()`, the `update_local_machine(m, config)` overload, and `NetworkAgent` the user-machine-list generation counter (all needed by the ported tests) |
| `96d7742974` (#17062) | Adopted | `7387be61f7` | CONFLICT | `connect_printer` calls the CA hook instead of `trust_ca_file(params...)`. ReleaseNote's CA picker members were absent here and are added |
| `913c622574` (#17086, remaining half) | Adopted | `7387be61f7` | CONFLICT | AMS half already landed as `fb534fde5b`; this is per-agent `last_selected_machine`, `restore_last_machine()`, cancel-on-logout, and the 60 s in-flight LAN connect guard. `read_user_print_info` now re-stamps a reused cloud entry to the current agent; `on_machine_alive` does the same for reused LAN entries |

**Fork-side behaviour worth knowing.** `clear_other_devices(target_agent_id)` drops My Devices stamped
by the outgoing agent so the incoming agent's discovery re-inserts them, and `set_live_printer_agent`
records the outgoing agent's last machine before tearing the selection down. The Device tab shows
`Device` + `Device (Web)` only while `use_printer_agents` is on (since ticket 21, not for presets that
drive the Bambu device tab); with it off the fork keeps exactly its
old tab bar and send flow. An empty Moonraker API key now sends **no** `X-Api-Key` header;
`has_access_right()` treats Moonraker as bound with an empty key and `revoke_access()` as unbound
regardless of key.

**Tests.** `xmake test` 7/7 green: `libslic3r_tests` 655 cases / 91,548 assertions (including four new
`[AppConfig]` cases) and `slic3rutils_tests` 39 cases / 326 assertions (new `[DeviceAccess]`,
`[NetworkDiscovery]`, `[MoonrakerDiscovery]`, `[BBLCertDir]`, `[DeviceManager][integration]`). Upstream's
AMS-command cases and its `get_user_print_info` request-stamping case are **not** ported: the stamping
comes from an unpicked commit, so `read_user_print_info` treats an unstamped response as current.

### Ticket 26 — Non-Bambu built-in printer agents sync (closed 2026-12-03)

`MoonrakerPrinterAgent`, `QidiPrinterAgent`, `CrealityPrintAgent`, `SnapmakerPrinterAgent`,
`CrealityPrint`, `CrealityHostDiscovery` and `Moonraker` (print host) were taken **at head
`808dd7dff8`** with the new `AsioUtils.hpp`, `CrealityCfs.*` and `MoonrakerFilamentSources.hpp`.
The fork's only edits to those files had been earlier upstream picks. Hunks outside them were
hand-ported. Landed as `3d8636d100`, prerequisite as `5fc9ede429`.

| SHA | Disposition | Note |
|---|---|---|
| `cefdd9b609` (#16552) | Partial (added, prerequisite) | `extract_zip_entry_to_file()` + `extended_path()` only; `open_zip`, `extract_archive_confined` and the plugin hunks not taken |
| `a5413efc37` (#15710) | Partial | Taken: `PrinterConnectionParams` and default stubs on `IPrinterAgent` (replaces the fork's `set_printer_ca_file`), `connect()` + Bambu TLS lookup, `update_print_progress`, AMS `tray_slot_placeholder` reset, print-dialog nozzle-data and extruder-count gates, model name from the vendor profile (no OrcaSonar). Not taken: command g-code relocation, camera/media, optional-printer-model, upload-failure dialog, jobs' `default_lan_username()`, device-list changes, Python plugins |
| `b6ca378b23` (#16723) | Adopted without `native_device_tab` | `fcab66ca9e` (#17162) therefore has nothing to revert |
| `187baae4ee` (#16968), `bac7112046` (#17257) | Adopted | `connect()` is upstream's head body |
| `da4d766d46`, `a2b1a2f3e7`, `1d977f02fd`, `4804b54cd1`, `f92dc78be0` | Adopted | `f92dc78be0` also changes the NO_SDCARD wording for Bambu. `test_moonraker_discovery.cpp` removed, as upstream moved its cases |
| `2054242884` (#16772), `0b1d825142` (#17177) | Adopted | One include conflict in `PrintHostDialogs.*`; also affects the classic print-host path |
| `07da005fab`, `e00f4b7008`, `58fc8a7c1f`, `fabad6114a`, `d67e0d8dc4`, `c77020e654`, `54f46ca3b0` | Adopted | `Preset`/`PresetBundle` hunks apply cleanly; their two bundle tests appended by hand |
| `0d1c53d36e`, `20388f846d` | Adopted | Net zero on `Preset.*` |
| `d59155b27f` (#15032), `fbc50d3d3a`, `88806ac63e`, `e2db7e5ef1`, `1e1543f006`, `4a45621b57`, `a5d3aaefd3` | Adopted (added, in the head files) | Print-host fixes: they change behaviour with printer agents **off** |
| `2c0867619c`, `1c405f8a2c`, `7c9b38ba04`, `df101ead91`, `e821665e4b`, include/warning sweeps | Adopted (agent-file parts only) | Arrive with the head files |
| `baff031626` (#16872) | Adopted (added) | Inside the head `connect()` |
| `3bc32c8b04` (#17519) | Adopted (added) | Without `a30aa7ba8d`'s Orca-agent re-insert in the same function |

**Noticed outside the pick list, not applicability-checked, no ticket:** `65a350a0ce` (#17664,
Print Plate abort on multi-nozzle printers without a physical extruder map), `d81a212f53`
(#16970), `a30aa7ba8d` (#17141), `37115565ff` (#16455), `6112429980` (#17021), `9696797638`
(#17468), `5298e49dd2` (#14841, raw Python traceback in upload errors).

**Tests.** Upstream's `test_moonraker_printer_agent`, `test_qidi_printer_agent`,
`test_moonraker_filament_sources`, `test_creality_cfs_match`, `test_creality_print`,
`test_snapmaker_filament_match`, `test_preset_collection` and `test_device_access` taken whole;
`test_dev_mapping` and `test_preset_bundle_loading` cases added by hand. Upstream's
`test_printer_agent.cpp` is not ported (plugin and reverted-flag cases). 7/7 green.

### Ticket 29 — Runner-up crash and UI fixes (closed 2026-12-04)

All 10 remaining deferred picks (`176bb6062f` and `8d528b2a8f` from the original 12 already
landed in ticket 15) were applicability-checked against `pnp/main` with
`git show <sha> --format= | git apply --3way --check -v --exclude='tests/*'` and landed as 10
commits (2 CLEAN, 8 CONFLICT hand-ports).

| SHA | Date | Disposition | Landed as | Source | Note |
|---|---|---|---|---|---|
| `42009cf385` (#15873) | 09-24 | Adopted | `18226e7846` | CLEAN | Adds `_set_shown_canvas_current()` for thumbnail rendering (`GLCanvas3D.{hpp,cpp}`); no tests; Flatpak/WebKitGTK path unverifiable on Windows |
| `24cf1c6bcc` (#16579) | 10-19 | Adopted | `f735b050d9` | CLEAN | Null-base fallback in `get_selected_preset_base()` (`Preset.hpp`) and `CreatePresetsDialog.cpp`; test in `test_preset_bundle_loading.cpp` applied cleanly (5 assertions) |
| `87a5d20d4c` (#15876) | 09-24 | Adopted (hand-port) | `a568433461` | CONFLICT | `Tab.cpp`: context-only conflict with fork's `refresh_pnp_preserved_page()`; `#ifdef __WXGTK__` hide/`ScopeGuard` placed immediately before `m_active_page->activate()`. No tests; GTK path unverifiable on Windows |
| `3f90d6ccf6` (#17830) | 11-24 | Adopted (hand-port) | `3f04142875` | CONFLICT | `CreatePresetsDialog.cpp`: include-block context drift only; `wxSYS_HSCROLL_Y` height reservation applied verbatim. No tests |
| `97e2d0a6e6` (#17739) | 11-21 | Adopted (hand-port) | `f5a07368eb` | CONFLICT | `Notebook.hpp`: whitespace-only conflict on `m_pageNames` comment; `DoSetSelection`/`DoShowPage` guard applied verbatim. No tests; Wayland mutter bug unverifiable on Windows |
| `755af907c6` (#17432) | 11-24 | Adopted (hand-port) | `431dfc8ed1` | CONFLICT | `GLCanvas3D.cpp` CLEAN; `GLCanvas3D.hpp` context-only conflict (`down_on_toolbar` absent here). No tests |
| `16efd3458b` (#16431) | 10-14 | Adopted (hand-port) | `8ddeeee2da` | CONFLICT | `bbs_3mf.cpp`: fork predates non-throwing `error_code` probes in `has_restore_data()`, so `boost::system::error_code ec` was added to the three `exists()` calls alongside the lock-claiming fix. All 3 new `has_restore_data` test cases ported into `test_3mf.cpp` (18 assertions on Windows; non-WIN32 chmod test `#ifndef _WIN32`-guarded; 1-line hunk on absent earlier probe test omitted) |
| `91d9cf01d0` (#17774) | 11-23 | Adopted (hand-port) | `d347fe86f7` | CONFLICT | `Tab.cpp` CLEAN; `PrintApply.cpp` context-only drift (fork predates nozzle-range normalization block). Upstream `tests/fff_print/test_multifilament.cpp` is absent and native slicing is removed, so the `Print::apply` map-truncation test is ported into `tests/fff_print/test_print.cpp` (3 assertions) without the `gcode_body(slice(...))` assertion |
| `808dd7dff8` (#17851) | 11-25 | Adopted (hand-port) | `51e9b3fefb` | CONFLICT | `LocalesUtils.{hpp,cpp}` (`atof_decimal_point` absent here) and `objparser.cpp` (line drift); all 36 `strtod` calls replaced with `Slic3r::strtod_decimal_point`. All tests ported (`ProcessCommaNumericLocale`, `test_locales_utils.cpp` 22 assertions, `test_obj.cpp` 17 assertions — all executed and passed on Windows under `German_Germany.1252`) |
| `91db25f2cf` (#17383) | 11-10 | Adopted (hand-port) | `deff501504` | CONFLICT | `GLGizmoMeasure.hpp` CLEAN; single conflict block in `GLGizmoMeasure.cpp` resolved by taking upstream's non-returning `if (m_curr_feature.has_value())` block so selected features still draw when no feature is hovered. No tests |

## Deferred — named, not applicability-checked

*(Empty — all 12 originally deferred picks have now landed: 2 in ticket 15 and 10 in ticket 29.)*

## Rejected — defect absent from this fork

| SHA | Why rejected |
|---|---|
| `32f6db87e8` | "Fix validation of legacy bed exclusion areas" patches `is_valid_bed_exclude_area(...)` — a validator this fork has never had (`grep` = 0 in `PrintConfig.cpp/.hpp`). With no validator, no legacy area is rejected, so there is no defect to fix and the ticket's walkthrough would pass on today's build. Taking it would mean first porting the validator series (`c01ac8ff44`, `dbae415127`, `f832cae2eb`, `21760cc979`) — a feature, not a fix. **Correction:** an earlier draft made this pick the *reason* ticket 06 needed `d7534d7fb9`; the dependency does not exist. |

## Rejected — substrate removed

| SHA / series | Why rejected |
|---|---|
| 322 commits touching `GCode.cpp` / `GCode/` | Deleted; subject matter owned by `pnp_cli` |
| `258f927a0f` | Patches `GUI/BackgroundSlicingProcess.cpp`, deleted |
| `1f8111526c` | Contains a `SLAPrint.cpp` hunk; SLA removed (other hunks individually portable if ever needed) |
| `a816435087`, `6b51185fd6`, `0d6022477b`, `5941c5603d` | Calibration-wizard crashes; the calibration UI is a mock and its generators are gone |
| `185b7084d2`, `2cfdddf8b0`, `f540cf87a8`, `d9be71b1ca` | `Tab.cpp` IMEX code; `m_ixex_mode_combo` and friends do not exist at base (ticket 09 introduces them) |
| `9e5bfc272c` | Compare-Presets crash needs `GUI/ConfigValueFormatter.cpp`, absent |
| ~299 Design/CAD commits as upstream series | Superseded by ticket 14, which ports the feature |
| 168 plugin commits as upstream series | Superseded by ticket 11 with explicit re-qualification |

## Rejected — no value, or inverted by a later revert

| SHA | Why rejected |
|---|---|
| `87ca2bc42e` → reverted by `6ef02a67db` | Redone as `f05444dc94`; slicing-side |
| `d322b1a156` → reverted by `ba22973919` | Assembly parts / height ranges, net zero |
| `b46916a8be`/`edc2f8bf90`, `bf024ed34e`/`d51ad889fd` | Revert + reapply pairs, net zero |
| `d401d4f837`, `0028e65763`, `a860e533eb`, `bca3588ab0`, `dc0e269186`, `576cce2f72`, `d087941289`, `86153752e6` | OTA/CI scaffolding, marked temporary upstream |
| 165 docs/CI-only commits, 50 build-system-only commits | No target: xmake + Conan replaced CMake; CI is fork-specific |
| `826e36fb1e` (`enable_cooling_filter`) | Absent at upstream head; renamed to `support_cooling_filter` / `cooling_filter_enabled`, both already here (`PrintConfig.cpp:4180,4184`) |

## How to extend this ledger

Add a row before opening a ticket, with the source verdict recorded, and never record a pick as
clean from an exit code alone. Every CONFLICT row names the file that conflicted and what the
hand-port changed. Every row that ships without its tests says so.
