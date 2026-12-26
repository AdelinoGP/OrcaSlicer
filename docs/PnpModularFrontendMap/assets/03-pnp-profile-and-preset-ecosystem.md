# Profile, Preset Inheritance, and 3MF Config Ecosystem Survey

> Research asset for ticket [03-pnp-profile-and-preset-ecosystem-research.md](../tickets/03-pnp-profile-and-preset-ecosystem-research.md).
> Verified directly against `D:\slicerProject\Orca(pnp_gui)` and `D:\slicerProject\pinch_n_print_cli` (2026-12-25).

## Executive Summary

OrcaSlicer's preset ecosystem stores **14,886 JSON files (23.82 MB; 15,846 total files / 48.91 MB including bed STLs/textures)** across **72 vendor directories** plus a shared `OrcaFilamentLibrary` and `blacklist.json`. Presets form a three-part split (`machine`, `filament`, `process`) with single-parent `inherits` chains, multi-variant/multi-extruder string arrays (including 2× stride normal/silent pairs), and a `"nil"` sentinel meaning "do not override machine value".

Pinch 'n Print (`pinch_n_print_cli`) already implements a clean, deterministic typed scope stack in `slicer-config` (`Global < Object < LayerRange < Modifier < PaintSemantic < Extruder(e) < Tool(f)`, ADR-0075) and parses Orca's three 3MF sidecars (`project_settings.config`, `model_settings.config`, `layer_config_ranges.xml`). However, four structural gaps block a frontend-neutral Profile engine and faithful Orca preset import:

1. **Broken `scope` taxonomy in PnP**: `declare_resolved_config!`, `SPEED_KEYS`, and `module_field_scope()` all hardcode `SCOPE_PRINT`, and `RegistryEntry` drops `scope` entirely. Only **3** `HOST_RUNTIME_KEYS` declare `SCOPE_FILAMENT`.
2. **Sparse `VectorScope` coverage**: PnP declares only **10** host keys as per-`Tool` or per-`Extruder` vectors (plus `nozzle_diameter` repeated across 11 module manifests), versus Orca's 120+ variant-indexed keys. Orca's extruder-variant axis and normal/silent pair stride (`printer_options_with_variant_2`) have no PnP schema representation.
3. **Asymmetric 3MF ingestion & `&Path`-only APIs**: `slicer-model-io` only exposes `&Path` entry points (blocking in-memory `pnp-wasm`), drops unrecognized object metadata keys via an allowlist, and converts nested JSON objects/nulls to `""`. On the Orca side, `pnp_unknown_config` preserves unknown keys for `project_settings.config` and embedded presets, but **not** for `layer_config_ranges.xml` or `model_settings.config`.
4. **Cross-repo 1-based vs. 0-based indexing seams**: `extruder`, `filament_map`, `layer_config_ranges.xml` object ordinals, `printer_extruder_id`, and `filament_self_index` are 1-based in Orca files; PnP rebases some at load (`rebased_extruder`), validates others as 1-based (`resolve_tool_topology`), and silently drops or diverges on others.

For `pnp-web`, shipping a curated starter corpus of **15–18 profiles (<35 KB raw JSON, or flattened into native PnP profiles)** derived from `Custom/` (116.6 KB across 78 JSONs) and `OrcaFilamentLibrary/filament/` (`base/` + `Generic *.json`, 45.3 KB combined) covers single-extruder Klipper/Marlin, multi-tool ToolChanger, and all common polymers with zero vendor bloat.

---

## 1. Orca Profile Catalog & Inheritance Semantics

### 1.1 Repository Footprint

Measured under `D:\slicerProject\Orca(pnp_gui)\resources\profiles\`:

| Metric | Value | Notes |
| --- | ---: | --- |
| Top-level directories | 72 | 70 printer vendors + `Custom` + `OrcaFilamentLibrary` |
| Top-level `.json` manifests | 73 | 1 per directory + `blacklist.json` |
| Total `.json` files | 14,886 | 23.82 MB uncompressed |
| Total files (incl. STLs, PNGs, SVGs) | 15,846 | 48.91 MB uncompressed |
| Largest sample vendor (`BBL/`) | 2,494 files | `filament/`: 2,054; `machine/`: 162; `process/`: 278 |
| `Custom/` JSONs | 78 | 116.6 KB |
| `OrcaFilamentLibrary/filament/base/` JSONs | 22 | 27.2 KB |
| `OrcaFilamentLibrary/filament/Generic *.json` | 35 | 18.1 KB |

### 1.2 Vendor Bundle & Profile JSON Schemas

All key constants live in `src/libslic3r/Preset.hpp` (`BBL_JSON_KEY_*`, lines 44–84; `ORCA_JSON_KEY_RENAMED_FROM`, line 84). Loading is orchestrated by `PresetBundle::load_vendor_configs_from_json` (`src/libslic3r/PresetBundle.cpp:4705`).

#### Vendor Root Manifest (`resources/profiles/<Vendor>.json`)

Example: `resources/profiles/Custom.json` (326 lines) and `resources/profiles/OrcaFilamentLibrary.json` (5,775 lines).

- Header: `name`, `version` (parsed via `Semver::parse`), optional `url`, `description`, `force_update`.
- Lists of `{ "name": string, "sub_path": string }`:
  - `machine_model_list`
  - `process_list`
  - `filament_list`
  - `machine_list`
- Load order in `PresetBundle::load_vendor_configs_from_json`:
  1. Vendor header + `machine_model_list` (lines 4756–4928)
  2. `process_list` (lines 5221–5235)
  3. `filament_list` (lines 5237–5256) — when `vendor_name == ORCA_FILAMENT_LIBRARY`, caches `m_config_maps` and `m_filament_id_maps` so downstream vendors can inherit across bundles
  4. `machine_list` (line 5258+)
- When `LoadConfigBundleAttribute::LoadFilamentOnly` is set (`load_system_filaments_json`, line 2380), machine models, machines, and processes are cleared and only filaments load.

#### `machine_model` (`type: "machine_model"`)

Example: `resources/profiles/Custom/machine/MyKlipper.json`:

- Identity: `model_id` (e.g. `"my_klipper_01"`), `name`, `machine_tech` (`"FFF"` or `"SL*"` → `ptSLA`), `family`.
- Variants: `nozzle_diameter` is a **semicolon-delimited string** (e.g. `"0.4;0.2;0.6;0.8"`), parsed via `Slic3r::unescape_strings_cstyle` into `VendorProfile::PrinterModel::variants` (`PresetBundle.cpp:4837–4851`).
- Default materials: `default_materials` (semicolon-delimited string; `Preset.cpp:369–371` also accepts legacy `default_filaments` in INI bundles). Cross-references `OrcaFilamentLibrary` names such as `"Generic PLA @System"`.
- Visual/hardware metadata: `bed_model`, `bed_texture`, `hotend_model`, `image_bed_type`, `not_support_bed_type`, and double-extruder texture rects.

#### `machine` (Printer), `filament`, and `process` (Print)

| Field | Role | Verified Behavior |
| --- | --- | --- |
| `type` | `"machine"` \| `"filament"` \| `"process"` | Matches collection (`Preset::TYPE_PRINTER`, `TYPE_FILAMENT`, `TYPE_PRINT`). |
| `name` | Unique profile name | Used for lookup, duplicate detection (`PresetBundle.cpp:5145–5153`), and `@<printer>` alias splitting (`PresetBundle.cpp:5192–5199`: text before `@` becomes `alias`; the `@`-stripped form is pushed to `renamed_from` if empty). |
| `inherits` | Single parent profile name | Resolved in order: current bundle `config_maps` → `base_bundle->m_config_maps` (for `OrcaFilamentLibrary`) → `default_preset_for()` / `default_preset()` (`PresetBundle.cpp:4987–5025`). Missing parent is an error and skips the preset. |
| `from` | `"system"` \| `"user"` \| `"project"` | Origin tag written by `ConfigBase::save_to_json` (`Config.cpp:1564`) and read via `BBL_JSON_KEY_FROM`. |
| `instantiation` | `"true"` \| `"false"` (string, not JSON bool!) | Required on system profiles (`PresetBundle.cpp:4973–4981`). `"false"` marks an abstract base profile: stored in `config_maps` for inheritance, **not** registered as a selectable preset (`PresetBundle.cpp:5030–5041`, except `"Template"` vendor). |
| `setting_id` | 16-char base62 ID (or vendor code like `"GM001"`) | On system profiles with `instantiation == "true"` and empty `setting_id`, computed deterministically via `generate_preset_setting_id(vendor, type, name)` (`Preset.cpp:527`, `PresetBundle.cpp:5169–5172`; must match `scripts/assign_vendor_setting_ids.py`). Distinct from cloud-sync user `setting_id`. |
| `filament_id` | Filament family ID (e.g. `"OFDSrzZ8"`) | Mandatory on non-Template system filaments (`PresetBundle.cpp:5177–5185`); **inherited from parent** if omitted (`PresetBundle.cpp:5002–5012`). |
| `renamed_from` | Legacy profile name(s) | Parsed with `unescape_strings_cstyle` (`PresetBundle.cpp:5047–5052`); checked when mapping `AppConfig` visibility (`Preset.cpp:885–886`). |
| `compatible_printers` | String array of printer names | Empty/absent = compatible with all printers. For user printers (`!active_printer.preset.is_system`), `is_compatible_with_parent_printer` (`Preset.cpp:808–816`) checks `active_printer.preset.inherits()` — only **one level** up (FIXME comment notes grandparent isn't checked). |
| `compatible_printers_condition` | Boolean expression string | Evaluated via `PlaceholderParser::evaluate_boolean_expression` **only when `compatible_printers` is empty** (`Preset.cpp:834–845`). Receives `printer_preset` and `num_extruders` as `extra_config` (`Preset.cpp:855–859`). Parse errors fail-open to `true`. |
| `compatible_prints` / `compatible_prints_condition` | Print compatibility filter | Same pattern in `is_compatible_with_print` (`Preset.cpp:780–800`). Cross-vendor filtering is disabled in Orca (commented out at lines 782–785 and 820–823). |
| `m_excluded_from` | Exclusion list for `OrcaFilamentLibrary` | Checked against both `active_printer.preset.name` and `active_printer.preset.inherits()` (`Preset.cpp:826–833`). |

### 1.3 Variant & Multi-Extruder Array Semantics

Orca encodes almost every filament, speed, acceleration, retraction, and machine-limit key as a **string array** (even for single-extruder printers, e.g. `"nozzle_temperature": ["220"]`). Four static sets in `src/libslic3r/PrintConfig.cpp` govern array lengths and expansion:

| Set (`PrintConfig.cpp`) | Count / Scope | Axis Length Driver | Key Examples |
| --- | --- | --- | --- |
| `print_options_with_variant` (lines 9008–9053) | 44 keys (`TYPE_PRINT`) | `print_extruder_variant.size()` | `initial_layer_speed`, `outer_wall_speed`, `inner_wall_speed`, `sparse_infill_speed`, `overhang_1_4_speed`..`4_4`, `default_acceleration`, `travel_jerk`, `print_extruder_id`, `print_extruder_variant` |
| `filament_options_with_variant` (lines 9055–9107) | 49 keys (`TYPE_FILAMENT`) | `filament_extruder_variant.size()` | `filament_flow_ratio`, `filament_max_volumetric_speed`, `nozzle_temperature`, `nozzle_temperature_initial_layer`, `filament_retraction_length`, `filament_z_hop`, `filament_wipe`, `activate_air_filtration` |
| `printer_extruder_options` (lines 9110–9119) | 8 keys (1 per physical extruder) | `nozzle_diameter.size()` | `extruder_type`, `nozzle_diameter`, `default_nozzle_volume_type`, `extruder_printable_area`, `extruder_printable_height`, `min_layer_height`, `max_layer_height`, `extruder_max_nozzle_count` |
| `printer_options_with_variant_1` (lines 9121–9153) | 27 unique keys (`nozzle_volume` listed twice) | `printer_extruder_variant.size()` | `retraction_length`, `z_hop`, `retraction_speed`, `deretraction_speed`, `wipe`, `nozzle_type`, `printer_extruder_id`, `printer_extruder_variant`, `hotend_cooling_rate`, `hotend_heating_rate` |
| `printer_options_with_variant_2` (lines 9155–9173) | 16 keys (`TYPE_PRINTER`) | **`printer_extruder_variant.size() * 2`** | `machine_max_acceleration_{x,y,z,e,extruding,retracting,travel}`, `machine_max_speed_{x,y,z,e}`, `machine_max_jerk_{x,y,z,e}`, `machine_max_junction_deviation` — stored as `(normal, silent)` pairs per variant (`PrintConfig.cpp:10944`) |

Concrete example from `resources/profiles/Custom/machine/fdm_toolchanger_common.json`:
- 5 extruders × 3 variants (`Direct Drive Standard`, `Direct Drive High Flow`, `Direct Drive Extra High Flow`) = **15 entries** in `printer_extruder_id`, `printer_extruder_variant`, and every `variant_1` key.
- Every `variant_2` key (`machine_max_acceleration_*`, `machine_max_speed_*`, etc.) has **30 entries** (`15 * 2`).
- In `OrcaFilamentLibrary/filament/Generic PLA @System.json`, `filament_extruder_variant` has **6 entries** (Direct Drive × 3 flow levels + Bowden × 3 flow levels), matched positionally by `filament_max_volumetric_speed`.
- The `"nil"` string sentinel in filament arrays (e.g. `fdm_filament_common.json`: `"filament_retraction_length": ["nil"]`) means "inherit/do not override the printer's value". `extend_default_config_length` (`Preset.cpp:232–278`) preserves `"nil"` for keys matching `is_filament_extruder_override_key(key)` while replacing `"nil"` with `defaults.option(key)` for others.

### 1.4 Inheritance & Composition Fallback Chains

1. **System preset load** (`PresetBundle::load_vendor_configs_from_json`, `PresetBundle.cpp:4987–5041`):
   - `default_config` = parent in `config_maps` (or `base_bundle->m_config_maps` for `OrcaFilamentLibrary`) if `inherits` is present; otherwise `collection->default_preset_for(config_src).config` (for printers) or `collection->default_preset().config`.
   - `config = *default_config; config.apply(config_src); extend_default_config_length(config, true, *default_config);`
   - Invalid/misplaced keys are stripped via `Preset::remove_invalid_keys(config, *default_config)`.
   - Notice `instantiation == "false"` profiles are **flattened eagerly** into `config_maps` before children inherit from them, so child lookup is O(1) — not a runtime recursive walk.
2. **User preset load** (`PresetBundle.cpp:1543–1585`):
   - Looks up `inherits` via `collection->find_preset2(inherits_value, true)`, normalizes via `Preset::normalize_inherits`.
   - If `inherits` is non-empty and missing, the preset is **skipped** (line 1561).
   - If `inherits` is empty (custom root preset), falls back to `collection->default_preset_for(config)`.
3. **Runtime full config merge** (`PresetBundle::full_fff_config`, `PresetBundle.cpp:4009–4290`):
   - Layering order (lowest → highest):
     1. `FullPrintConfig::defaults()`
     2. `prints.get_edited_preset().config`
     3. `filaments.default_preset().config` (ensures `filament_preset_id` exists)
     4. `printers.get_edited_preset().config`
     5. `project_config`
     6. Variant projection via `update_values_to_printer_extruders` (`variant_1`, then `variant_2`, then `print_options_with_variant`)
     7. Active filament preset(s) — single-filament calls `out.apply(filament_config)`; multi-filament combines vectors per slot (lines 4125–4247) and clamps `support_filament` / `support_interface_filament` / `wipe_tower_filament` and `*_filament_id` to `[0, num_filaments]`
   - **Documented latent bug (`PresetBundle.cpp:4079–4089`)**: `full_fff_config` intentionally processes `printer_options_with_variant_1` before `printer_options_with_variant_2`. Because `variant_1` shrinks `printer_extruder_id` / `printer_extruder_variant`, the subsequent `variant_2` pass reads original full-width arrays through shrunk indices, mis-reading multi-variant presets whose `variant_2` columns differ (e.g. X2D `machine_max_speed_e`). An Orca importer must read `variant_2` against the **original** unshrunk variant list.
   - Cross-preset metadata emitted onto the merged config: `inherits_group`, `different_settings_to_system`, `compatible_machine_expression_group`, `compatible_process_expression_group`, `print_compatible_printers`, `filament_ids`, `filament_map`, `filament_self_index`, `extruder_ams_count`.
4. **Printer variant validation** (`PresetBundle.cpp:5120–5143`): in validation mode, an instantiated printer's `printer_variant` must begin with its `nozzle_diameter` (with optional non-numeric suffix like `"0.8HF"`, or `"+"`-joined for multi-nozzle like `"0.4+0.6"`).

---

## 2. 3MF Project & Override Sidecars

### 2.1 Archive Members & Layering Order

Orca constants are defined in `src/libslic3r/Format/bbs_3mf.cpp:211–231` and matched case-insensitively during import (`bbs_3mf.cpp:2005–2075`):

| ZIP Member | Format | Orca Handler | PnP (`slicer-model-io`) Handler | Layering / Scope |
| --- | --- | --- | --- | --- |
| `Metadata/project_settings.config` | JSON (`from: "project"`, `name: "project_settings"`) | `_extract_project_config_from_archive` (`bbs_3mf.cpp:2878–2879`) → `config.load_from_json(..., &model.pnp_unknown_config)` | `read_3mf_project_settings` / `parse_project_settings_json` (`loader.rs:1450–1580`) | Project-wide flattened preset snapshot (`Global` scope; arrays explode via `VectorScope` in `slicer-config`). |
| `Metadata/process_settings_*.config`, `filament_settings_*.config`, `machine_settings_*.config` (and legacy `print_setting_*.config` INI) | JSON (or INI for legacy `print_setting_`) | `_extract_project_embedded_presets_from_archive` (`bbs_3mf.cpp:2889–2975`) → `preset->is_project_embedded = true` | **Not read** | Embedded base presets; exported back via `_add_project_embedded_presets_to_archive` (`bbs_3mf.cpp:8142–8180`). |
| `Metadata/model_settings.config` | XML (`<config><object id="…"><metadata/><part id="…" subtype="…"><metadata/></part></object><plate><metadata/></plate></config>`) | `_extract_xml_from_archive` → `_handle_start_config_object` / `_handle_start_config_volume` (`bbs_3mf.cpp:4505–4560`) | `parse_3mf_sidecar` (`sidecar.rs:68–315`) | Per-plate (`plate_metadata`), per-object (`object_metadata`), and per-part/modifier (`PartSubtype`: `NormalPart`, `ModifierPart`, `NegativePart`, `SupportEnforcer`, `SupportBlocker`). |
| `Metadata/layer_config_ranges.xml` | XML (`<objects><object id="1"><range min_z="…" max_z="…"><option opt_key="…">…</option></range></object></objects>`) | `_extract_layer_config_ranges_from_archive` (`bbs_3mf.cpp:3135–3180`); exported at lines 7924–7977 | `read_3mf_layer_config_ranges` + `map_layer_config_ranges` (`layer_config_ranges.rs:160–248`) | Per-object world-Z half-open intervals `[min_z, max_z)`. |

In `slicer-runtime/src/run.rs:2170–2205`, CLI/API `--config` wins over `opts.config_overrides`, and `read_3mf_plate_metadata` currently forwards **only** `imex_parallel_mode` and `imex_head_filament_map` into `config_source` (if not already present).

### 2.2 1-Based vs. 0-Based Indexing Map

| Concept / Field | Orca 3MF / JSON Authored Index | PnP Runtime / Internal Index | Conversion / Validation Site |
| --- | --- | --- | --- |
| `<object><metadata key="extruder" value="…"/>` & `<part><metadata key="extruder"…/>` | **1-based** (`"1"` = first filament/extruder; `0` = inherit/invalid, normalized to `1` in `bbs_3mf.cpp:2414–2429`) | **0-based** (`ConfigValue::Int`) | `loader.rs:1310–1321` (`rebased_extruder`: `if parsed >= 1 { parsed - 1 } else { 0 }`) |
| `filament_map` | **1-based** (`[1, 2, …]` linking logical tool slot → physical extruder) | **0-based** in `ToolTopology::filament_map` | `slicer-config/src/resolution.rs:1185–1205` (`*value - 1`; rejects `0` or `> extruder_count` with `InvalidFilamentMap`) |
| `Metadata/layer_config_ranges.xml` `<object id="…">` | **1-based ordinal** over `model.objects` (NOT 3MF XML object ID) | Mapped to `ObjectId` via `object_ids[ordinal - 1]` | Written in `bbs_3mf.cpp:7931–7937` (`object_cnt++`); mapped in `layer_config_ranges.rs:222–240` (rejects `0` or `> len`) |
| `Metadata/model_settings.config` `<object id="…">` | 3MF model XML `object id` | Keyed by `u32` in `ParsedSidecar::objects` | `sidecar.rs:138–150`, `bbs_3mf.cpp:4508` |
| `slice_info` `<nozzle extruder_id="…">` | **1-based** | **0-based** | `bbs_3mf.cpp:4978` (`atoi(...) - 1`) |
| `custom_gcode_per_layer.xml` `plate_id` | **1-based** | **0-based** vector index | `bbs_3mf.cpp:3469` (`plate_id - 1`) |
| `filament_self_index` | **1-based** (`i + 1`) | Not used in PnP | `PresetBundle.cpp:4243` |
| `tool_config:<idx>:<key>` / `extruder_config:<idx>:<key>` | N/A (PnP wire syntax) | **0-based** `u32` | `slicer-config/src/ingestion.rs:1133–1162` |
| `printer_extruder_id` / `print_extruder_id` | **1-based** (`"1"`, `"2"`, …) | **1-based** `Vec<u32>` in `BeltConfig::extruder_ids` | `resolved_config.rs:617–660`, test at line 5692 (`vec![1, 2]`) |
| `support_filament` / `support_interface_filament` / `*_filament_id` | **0** = default/same as model, **1..N** = filament slot | Int `>= 0` (unseeded `default: None` in `HOST_RUNTIME_KEYS`) | `PresetBundle.cpp:4260–4277`, `resolved_config.rs:2022–2125` |

### 2.3 `pnp_unknown_config` Preservation & Gaps

Orca's SchemaBridgeMap ticket 03 added tolerate-and-preserve support in `ConfigBase::load_from_json` / `save_to_json` (`src/libslic3r/Config.cpp:846–1080, 1564–1620`):

- Unknown keys (either `PrintConfigDef::handle_legacy` clearing them so `substitution_context.unrecogized_keys` grows, or `UnknownOptionException`) are stored verbatim as `value.dump()` in `t_unknown_config_values` (`std::map<std::string, std::string>`).
- On save, `save_to_json(..., &extra)` re-parses and emits each preserved key **unless** the live config now defines it (live value wins, stale carrier dropped).
- **Wired carriers**:
  - `Model::pnp_unknown_config` (`Model.hpp:1552`) — `Metadata/project_settings.config` (`bbs_3mf.cpp:2878–2879, 8137`).
  - `Preset::pnp_unknown_config` (`Preset.hpp:277`) — project-embedded presets (`bbs_3mf.cpp:2919, 2961, 8161`) and user JSON presets (`Preset.cpp:735–741, 764–765, 1727`; `PresetBundle.cpp:1572`).
- **Not wired (data loss risk for dynamic PnP keys)**:
  - `Metadata/layer_config_ranges.xml` (`bbs_3mf.cpp:3170`) calls `config.set_deserialize(opt_key, value, config_substitutions)` with no unknown-key carrier.
  - `Metadata/model_settings.config` only parses recognized object/volume keys into `ModelConfig`.
  - Vendor/system `load_vendor_configs_from_json` (`PresetBundle.cpp:4966`) intentionally passes `unknown_out = nullptr`.

### 2.4 `slicer-model-io` Limitations Relevant to Frontend-Neutral Profiles & `pnp-wasm`

1. **`&Path`-only public API**: `load_model`, `load_model_with_options`, `read_3mf_project_settings`, `read_3mf_plate_metadata`, `read_3mf_layer_config_ranges`, and `is_project_3mf` all take `&Path` (no `&[u8]` / `Read + Seek` public entry points). `pnp-wasm` needs in-memory variants.
2. **Allowlist truncation on object metadata**: `object_metadata_to_config_data` (`loader.rs:1227–1280`) only forwards a hard-coded list of ~24 keys (`extruder`, `enable_support`, `support_type`, `wall_loops`, `layer_height`, `sparse_infill_*`, etc.) and drops every other key with a `debug` log — including any custom PnP module override placed on an object in `model_settings.config`. (By contrast, per-part modifier metadata at lines 1039–1060 forwards all keys except `subtype`.)
3. **JSON type quirks**: `json_to_config_value` (`loader.rs:1555–1580`) collapses `Null` and `Object` to `ConfigValue::String("")`. In `object_metadata_to_config_data`, only `extruder` and `enable_support` are pre-converted; everything else stays `ConfigValue::String` until registry ingestion.
4. **Silent fallback vs. atomic failure**: `parse_3mf_sidecar` (`sidecar.rs:60–115`) returns an empty `ParsedSidecar` + `log::warn!` on malformed XML or over-cap bytes (`ModelLoadLimits`: 512 MiB per member, 1 GiB total, `limits.rs:34–40`), whereas `read_3mf_layer_config_ranges` fails atomically with `LayerRangeParseError`.
5. **Dual-layer `sparse_infill_density` handling**: per-part modifier parsing validates `[0, 1]` via `parse_density_value` (`loader.rs:1287–1303`) but retains the authored spelling (`"40%"` vs. `Float(0.4)`).

---

## 3. PnP `ResolvedConfig` & Multi-Tool Config Model

### 3.1 Scopes, Precedence, and Resolution Pipeline

`slicer-config` models configuration in seven ordered scopes (`crates/slicer-config/src/ingestion.rs:13–45`), resolved by `resolve_scope_stack` (`crates/slicer-config/src/resolution.rs:1298–1370`):

```text
Global < Object(id) < LayerRange { object_id, range_index } < Modifier { object_id, modifier_id }
       < PaintSemantic(name) < Extruder(e) < Tool(f)
```

Pipeline stages:

1. **Registry assembly** (`slicer-config/src/lib.rs`, `HostChannels::from_live()`): merges `ResolvedConfig::host_config_keys()` (DSL `cli`/`cli_opt` rows), `SPEED_KEYS` (`FeedrateConfig`), `HOST_RUNTIME_KEYS`, and loaded module manifests. Reconciles `vector_scope` (disagreement is fatal, `lib.rs:339, 1050–1077`), unions `denied_scopes`, intersects numeric bounds, and handles `CONFIG_KEY_ALIASES` (currently only 2 entries: `first_layer_line_width` → `initial_layer_line_width`, `support_overhang_angle` → `support_threshold_angle`, `slicer-ir/src/config_schema.rs:131–137`).
2. **Ingestion** (`ConfigIngestor`):
   - Explicit wire prefixes (`ingestion.rs:1104–1162`): `object_config:<id>:<key>`, `paint_config:<semantic>:<key>`, `tool_config:<u32>:<key>`, `extruder_config:<u32>:<key>`.
   - **Array explosion** (`prepare_scoped_entry`, `ingestion.rs:703–790`): in tolerant mode at `Global` scope, when a registry key has `vector_scope != None` and a non-`-list` scalar `field_type`, an authored array explodes such that **index `0` lands in `Global`** (so it never clobbers `Object`/`Modifier` overrides on tool 0!) and **index `i >= 1` lands in `Tool(i)` or `Extruder(i)`**. Canonical `"nil"` strings are ignored without recording index evidence; empty arrays warn and unset the key. Explicit `tool_config:`/`extruder_config:` entries always outrank exploded array elements (`explicit` flag in `commit`, lines 906–914).
   - `ingest_layer_ranges` (`ingestion.rs:539–655`): sorts per object by `(min_z, max_z, source_index)`, validates `[min_z, max_z)` half-open intervals, rejects denied keys, and rejects unequal non-`layer_height` values on overlapping ranges (`LayerRangeLoadError::ConflictingOverlap`).
3. **Tool topology derivation** (`resolve_tool_topology`, `resolution.rs:1156–1245`): derives `tool_count` and `extruder_count` from `ConfigScope::Tool`/`Extruder`, `observed_tool_vector_len`, `observed_extruder_vector_len`, and `referenced_tools`. Parses 1-based `filament_map` into 0-based `ToolTopology::filament_map`. Single-extruder machines pad unmapped tools to extruder `0`; multi-extruder machines fail loudly with `UnmappedMultiExtruderTools`.
4. **Scope merge + Phase B**: applies deltas in canonical order (validating `denied_scopes` per scope), runs `seed_registry_defaults`, runs `expand_automatic_values`, and clamps `resolution >= RESOLUTION_FLOOR_MM` (1 µm).

`denied_scopes` vocabulary (`slicer-ir/src/resolved_config.rs:1802–1824`):
- `WHOLE_PRINT_ONLY_SCOPES`: `["object", "layer_range", "modifier", "paint_semantic", "extruder", "tool"]`
- `TOOL_CAPABLE_SCOPES` / `EXTRUDER_CAPABLE_SCOPES`: `["object", "layer_range", "modifier", "paint_semantic"]` (keeping `extruder` and `tool` statable).

### 3.2 Gaps Between Orca's 3-Preset Split and PnP's `scope` Annotations

| Gap | Exact Evidence | Impact on Profiles & Importer |
| --- | --- | --- |
| **DSL fields hardcoded to `SCOPE_PRINT`** | `slicer-ir/src/resolved_config.rs:3842` (`cli` arm) and `:3939` (`cli_opt` arm) emit `scope: SCOPE_PRINT` unconditionally. | Printer and filament keys in `ResolvedConfig` (e.g. `printable_area`, `filament_density`, `filament_diameter`, `filament_flush_temp`, `machine_max_*`, `retract_length`, `enable_pressure_advance`, `pressure_advance`) are mis-tagged `"print"` on the `config-schema` wire — unless shadowed by a `HOST_RUNTIME_KEYS` row. |
| **Module fields hardcoded to `SCOPE_PRINT`** | `crates/slicer-scheduler/src/manifest.rs:2213–2215`: `fn module_field_scope() -> &'static str { SCOPE_PRINT }`. | No module can declare a filament- or printer-scoped key (e.g. per-filament scarf/flow/post-process or per-printer kinematic tuning). |
| **Speed keys hardcoded to `SCOPE_PRINT`** | `crates/slicer-config/src/lib.rs:160`: `SPEED_KEYS` sets `scope: SCOPE_PRINT`. | Acceptable for Orca `process` presets, though `print_options_with_variant` speeds vary by extruder variant in Orca. |
| **`RegistryEntry` drops `scope`** | `crates/slicer-config/src/lib.rs:92–128` has no `scope` field. | `slicer-config` cannot validate or export a preset split by `printer`/`filament`/`process` from the assembled registry alone; only `build_host_key_entries()` sees `HostConfigKey::scope`. |
| **Mis-scoped `HOST_RUNTIME_KEYS`** | `resolved_config.rs:1853–2595`: **38 `SCOPE_PRINTER`**, **17 `SCOPE_PRINT`**, **only 3 `SCOPE_FILAMENT`** (`filament_colour`, `filament_cost`, `filament_max_volumetric_speed`). `nozzle_temperature_range_high` (`:2140`) is `SCOPE_PRINT` despite `vector_scope: VectorScope::Tool`. | Exporting/importing Orca `filament` presets loses key ownership unless a separate scope table is added. |
| **Sparse `VectorScope` coverage** | Only **10 host keys** declare non-`None` `vector_scope`: `Tool` = `filament_density`, `filament_diameter`, `filament_flush_temp`, `filament_flush_volumetric_speed`, `filament_max_volumetric_speed`, `nozzle_temperature_range_high`; `Extruder` = `enable_pressure_advance`, `pressure_advance`, `retract_length`, `nozzle_diameter` (also repeated in 11 `modules/core-modules/*/*.toml` manifests). | Orca arrays for `nozzle_temperature`, `retraction_speed`, `z_hop`, `filament_flow_ratio`, `wipe`, `deretraction_speed`, `*_speed` (`print_options_with_variant`), etc. will **not** explode per tool/extruder in tolerant ingestion today. |
| **No extruder-variant or normal/silent pair model** | `resolved_config.rs:4427–4429`: explicitly states `machine_max_*` are normal/stealth pairs, not per-index vectors (`VectorScope::None`). | Orca `printer_options_with_variant_2` arrays of length `2 * variants` and multi-variant filament arrays (e.g. 6 entries in `Generic PLA @System.json`) must be collapsed to a chosen `(extruder_index, variant_name, stealth_mode)` tuple during import. |
| **No `filament_map` / `tool_index` alias for `"nil"`** | `"nil"` is dropped silently in `prepare_scoped_entry` (`ingestion.rs:728–731`), only for numeric scalar keys. | String/enum filament override keys (`filament_z_hop_types: ["nil"]`, `filament_wipe: ["nil"]`) need uniform `"nil"` → unset handling in the Orca importer. |
| **Two-tier `Extruder` vs. `Tool` conflates with `filament_preset` vs. `nozzle`** | In PnP, `Extruder(e)` is below `Tool(f)`. In Orca, `filament` overrides `machine` retraction keys when non-`"nil"`, while `process` speeds are indexed by `print_extruder_id`/`variant`. | The Orca importer should map non-`"nil"` filament overrides onto `Tool(f)` (slot) and machine hardware limits/nozzle/retraction defaults onto `Extruder(e)` (physical head), preserving `Global` for slot/head 0. |

Note on `config-schema` wire: `build_config_schema_json_with_capabilities` (`slicer-scheduler/src/manifest.rs:2349–2409`) currently sits at `"1.4.0"` and emits `scope` on both `schema[].fields[]` and `host[]`, but omits `vector_scope`, `denied_scopes`, `overridable-per-region`/`layer`, and `internal`.

---

## 4. Minimal Starter Profile Corpus for `pnp-web`

### 4.1 Why Not Ship Orca's Full Vendor Tree

Shipping `resources/profiles/` into a web client adds **14,886 files / 23.82 MB** of JSON (48.91 MB with assets) and forces the client to parse vendor-specific cloud IDs, bed STLs, and BBL hardware quirks irrelevant to `pnp-web`'s proving-ground slice.

By contrast, Orca's own generic library is tiny:
- `resources/profiles/Custom/` = **78 JSON files, 116.6 KB**
- `resources/profiles/OrcaFilamentLibrary/filament/base/` = **22 JSON files, 27.2 KB**
- `resources/profiles/OrcaFilamentLibrary/filament/Generic *.json` = **35 JSON files, 18.1 KB**

### 4.2 Recommended Minimal Starter Set (16 Profiles, <35 KB Raw)

All source paths below are verified in `D:\slicerProject\Orca(pnp_gui)\resources\profiles\`:

**Printers (3 instantiated + minimal base chain)**:
1. `Custom/machine/MyKlipper 0.4 nozzle.json` (`inherits`: `fdm_klipper_common` → `fdm_machine_common`; 250×250×250 mm, single-extruder Klipper, canonical default)
2. `Custom/machine/MyMarlin 0.4 nozzle.json` (`inherits`: `fdm_machine_common`; 250×250×250 mm, Marlin flavor smoke test)
3. `Custom/machine/MyToolChanger 0.4 nozzle.json` (`inherits`: `fdm_toolchanger_common` → `fdm_klipper_common` → `fdm_machine_common`; 350×350×300 mm, 5-extruder multi-tool reference — validates `VectorScope::Extruder`/`Tool` and `filament_map`)

**Filaments (6 instantiated + minimal base chain)**:
1. `Generic PLA @System` (`OrcaFilamentLibrary/filament/Generic PLA @System.json`, 542 B; `inherits`: `fdm_filament_pla` → `fdm_filament_common`) — default
2. `Generic PETG @System` (544 B; `fdm_filament_pet`)
3. `Generic ABS @System` (542 B; `fdm_filament_abs`)
4. `Generic ASA @System` (542 B; `fdm_filament_asa`)
5. `Generic TPU @System` (455 B; `fdm_filament_tpu`)
6. `Generic PVA @System` (536 B; `fdm_filament_pva`) — soluble support / multi-tool test case

*(Note: `MyToolChanger`'s `default_materials` points to `Generic * @MyToolChanger` which carry 3-variant arrays and `compatible_printers` restrictions. In native PnP profiles, flatten the `"Direct Drive Standard"` column so one shared filament set serves all 3 printers unless the user imports an Orca profile directly.)*

**Processes (5 instantiated + minimal base chain)**:
1. `Custom/process/0.12mm Fine @MyKlipper.json` (`fdm_process_klipper_common` → `fdm_process_common`)
2. `Custom/process/0.20mm Standard @MyKlipper.json` (default)
3. `Custom/process/0.28mm Extra Draft @MyKlipper.json`
4. `Custom/process/0.20mm Standard @MyMarlin.json` (`fdm_process_marlin_common` → `fdm_process_common`)
5. `Custom/process/0.20mm Standard @MyToolChanger.json` (`fdm_process_mytoolchanger_common` → `fdm_process_klipper_common` → `fdm_process_common`)

Plus optional 1 **module-showcase process preset** authored directly in native PnP format (e.g., demonstrating a non-default `sparse_infill_holder` or `support_family` / `wall_generator`) to prove dynamic module settings persist cleanly in profiles.

*(Optional asset note: `pnp-web` does not need `Custom_350_bed.stl` or vendor cover PNGs; derive bed geometry directly from `printable_area` and `printable_height`.)*

---

## 5. Design Recommendations for the Frontend-Neutral PnP Profile Engine

1. **Native PnP Profile schema (JSON, versioned)**:
   - Fields: `format_version`, `id` (stable slug/UUID), `name`, `kind` (`"printer" | "filament" | "process" | "bundle"`), `extends` (single parent `id`, optional — resolved explicitly with cycle detection and max depth guard), `abstract` (boolean replacing Orca's string `"instantiation": "false"`), `compatibility` (structured `printer_ids`, `nozzle_diameters`, or simple predicate), `values` (typed JSON values matching Canonical Schema — real booleans/numbers/arrays, **not** stringified arrays), `per_extruder` / `per_tool` optional maps (replacing Orca's flat variant-multiplied arrays), `module_settings` (optional nested map or canonical flat keys), `unknown` (verbatim round-trip map analogous to `pnp_unknown_config`), and `provenance` (`origin`, `orca_setting_id`, `orca_filament_id`, `renamed_from`).
2. **Orca Profile Importer (isolated in compatibility adapter)**:
   - Flatten Orca's eager `inherits` chain using `config_maps` (supporting cross-bundle parent lookup against `OrcaFilamentLibrary`).
   - Select `(extruder_id, variant_name, stealth_mode = false)` **before** shrinking `printer_extruder_id`/`printer_extruder_variant` — avoiding Orca's `full_fff_config` `variant_1`-before-`variant_2` bug.
   - Convert `"nil"` array entries to **absent** (unset) across numeric, bool, string, and enum filament override keys.
   - Normalize `"true"`/`"false"`/`"0"`/`"1"` strings and stringified numbers via the Canonical Schema, preserving unrecognized keys verbatim in `unknown`.
   - Accept **in-memory bytes (`&[u8]`)** for both profile JSONs and 3MF ZIP archives so `pnp-wasm` shares the exact same importer code as `pnp_cli` and `Orca(pnp_gui)`.
3. **Fix PnP `scope` and `VectorScope` metadata at the source**:
   - Add a `host_key_scope(key)` table (parallel to `host_key_vector_scope` / `host_key_denied_scopes`) in `slicer-ir/src/resolved_config.rs` instead of hardcoding `SCOPE_PRINT` in `declare_resolved_config!`.
   - Allow module manifests (`[config.schema.<key>]`) to declare `scope = "print" | "filament" | "printer"` (defaulting to `"print"`), and carry `scope` on `slicer_config::RegistryEntry`.
   - Fix `nozzle_temperature_range_high` (`resolved_config.rs:2140`) from `SCOPE_PRINT` to `SCOPE_FILAMENT` and audit the remaining Orca variant keys (`nozzle_temperature`, `retraction_speed`, `z_hop`, `filament_flow_ratio`, etc.) to populate `VectorScope::Tool` / `VectorScope::Extruder` cleanly.
4. **Close the 3MF sidecar parity gaps**:
   - Add byte-slice entry points alongside `&Path` in `slicer-model-io` (`loader.rs`, `sidecar.rs`, `layer_config_ranges.rs`).
   - Replace `object_metadata_to_config_data`'s closed allowlist with registry-aware forwarding (or preserve unknown keys separately) so per-object dynamic PnP plugin overrides in `model_settings.config` survive load.
   - Wire `pnp_unknown_config` preservation onto `layer_config_ranges.xml` in `Orca(pnp_gui)/src/libslic3r/Format/bbs_3mf.cpp` (lines 3170 & 7949) so range overrides for uninstalled plugins round-trip cleanly.
5. **Keep 1-based ↔ 0-based conversion strictly at format boundaries**:
   - Orca 3MF importer converts `extruder`, `filament_map`, and `layer_config_ranges.xml` object ordinals to 0-based IDs at the boundary; native PnP Profiles use 0-based indices everywhere internally.
