# Orca PnP Gap, Live-Reload, Override, and `libvgcode` Audit

> Research asset for [ticket 02](../tickets/02-orca-pnp-gap-and-surface-inventory.md) in [PnpModularFrontendMap](../map.md).
> Every file path, symbol, line range, and invariant below was verified directly against `D:\slicerProject\Orca(pnp_gui)` source files. No code was modified.

---

## Executive Summary

Five structural findings dominate the modular PnP gap inside `Orca(pnp_gui)`:

1. **Inverted degraded-branch bug & lingering translator debt**: [`Tab.cpp:3275`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L3275) checks `} else if (pnp_config_keys_sealed())` instead of `!pnp_config_keys_sealed()`, making the read-only preserved-key fallback page unreachable when probing actually fails. Meanwhile `PnpConfigTranslator.cpp` still carries an 85-entry `TIER_A_KEYS` fallback, 3 `UNDECLARED_LIVE_KEYS`, 2 `PNP_LEGACY_ALIASES`, 1 host-injected skip key (`slice_has_paint`), static `PATTERN_ROWS` (missing `internal_solid_infill_pattern` despite `pnp_pattern_key()` returning true for it), and ~20 curated Tier-B transforms.
2. **One-shot startup seal & memoized `Preset::printer_options()`**: `s_pnp_keys_sealed` prevents post-startup key registration, and even if lifted, [`Preset::printer_options()`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Preset.cpp#L1572-L1581) caches its vector in a function-local `static s_opts` populated during `PresetBundle::PresetBundle()`. `cereal::load<DynamicPrintConfig>` asserts every undo/redo `serialization_key_ordinal` still exists in `by_serialization_key_ordinal`, so live registration **must be append-only** (never erasing keys, changing types, or invalidating `s_pnp_enum_maps` pointers).
3. **Static class-based filters strip dynamic PnP keys from object/modifier/layer overrides**: `ModelConfig`, `Metadata/model_settings.config`, and `Metadata/layer_config_ranges.xml` already store/serialize arbitrary registered keys generically. However, `TabPrintObject`, `TabPrintPart`, `TabPrintLayer`, and `SettingsFactory::get_options()`/`get_bundle()` intersect against static `PrintObjectConfig().keys()` / `PrintRegionConfig().keys()`, stripping all dynamic PnP keys from the UI. `pnp_page_groups()` also drops all `Filament`/`Printer`-scoped PnP keys, and `PnpModelExport` only translates/guards the global `Metadata/project_settings.config` sidecar.
4. **Plugin host allows all 17 stages locally, but omits installed plugins from probes & previews**: Contrary to older V1 assumptions, [`is_known_stage_id()`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginManager.cpp#L138-L160) already accepts all 17 pipeline stages (only page-only bundles without `[stage]` are rejected). However, [`PnpBackend::run_probe()`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpBackend.cpp#L122) and [`PnpSupportPreview`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSupportPreview.cpp#L43-L48) omit `pnp_active_installed_plugin_dirs()`, so installed plugins' config keys never register. `PnpPluginPageDialog` exposes a read-only `window.pnpPlugin.pageData` bridge with no config-patch writeback.
5. **Dual 20-entry `ExtrusionRole` enums with mismatched indices**: Both `Slic3r::ExtrusionRole` and `libvgcode::EGCodeExtrusionRole` are fixed `uint8_t` enums of size 20 (`erCount == 20`, `COUNT == 20`) with **different enum ordinals** for Orca's 5 extra roles, backed by `std::array<..., 20>` visibility/color tables and hard assertions. Unknown `;TYPE:` tags (including `Custom:<id>`) silently collapse to `erNone`. There are zero existing references to `visual-debug` or `slicer-report` in `src/`.

---

## 1. Hardcoded PnP Assumptions & Remaining `SchemaBridgeMap` Debt

### 1.1 Static key tables and alias/skip lists

| Symbol | Location | Count | Contents / Behavior | Removal / Replacement Condition |
|---|---|---|---|---|
| `TIER_A_KEYS` | [`PnpConfigTranslator.cpp:47-136`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L47-L136) | 85 | Unprobed fallback identity list (includes `support_type`, `infill_shift_step`, host-speed keys, `use_relative_e_distances`). Demoted from authority by SchemaBridgeMap ticket 05; only consulted when `universe == nullptr`. | Can be deleted once unprobed `translate()` is removed or replaced with explicit offline schema snapshot. |
| `UNDECLARED_LIVE_KEYS` | [`PnpConfigTranslator.cpp:146-150`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L146-L150) | 3 | `support_type`, `support_family`, `infill_shift_step` — read by PnP outside manifest/host declarations. Appended to `PnpKeyUniverse` in `pnp_key_universe_from_schema()` (`:800-801`) only when the parsed universe is non-empty. | Delete once PnP declares all three on the `config-schema` wire. |
| `PNP_LEGACY_ALIASES` | [`PnpConfigKeys.cpp:52-55`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigKeys.cpp#L52-L55) | 2 | `first_layer_line_width -> initial_layer_line_width`, `support_overhang_angle -> support_threshold_angle`. Mirror of Rust `CONFIG_KEY_ALIASES`; backend errors if both spellings arrive. `parse_schema()` (`:181-193`) drops aliases when the canonical key is present. | Delete once `config-schema` reports aliases declaratively. |
| `pnp_host_injected_skip_keys()` | [`PnpConfigKeys.cpp:198-202`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigKeys.cpp#L198-L202), [`PnpConfigKeys.hpp:62`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigKeys.hpp#L62) | 1 | `{"slice_has_paint"}` — injected by host at slice time, hidden from the generated PNP page in `Tab.cpp:3264`. | Delete once PnP emits `internal: true` on the field descriptor. |
| `SPARSE_PATTERNS` / `SOLID_PATTERNS` / `PATTERN_ROWS` | [`PnpConfigTranslator.cpp:227-240`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L227-L240) | 3 rows | Hardcoded pattern → fill-role holder map: `sparse_infill_pattern -> sparse_fill_holder` (`rectilinear`, `gyroid`, `lightning`), `top_surface_pattern -> top_fill_holder` (`rectilinear`), `bottom_surface_pattern -> bottom_fill_holder` (`rectilinear`). Unknown values fall back to `rectilinear-infill` with `LossyFallback` warning (`:486-498`). | Derive dropdown entries and holder mapping dynamically from Module Catalog claim holders (`sparse-fill`, `top-fill`, `bottom-fill`, `bridge-fill`). |
| `pnp_pattern_key()` | [`PnpConfigTranslator.cpp:909-913`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L909-L913) | 4 keys | Matches `sparse_infill_pattern`, `top_surface_pattern`, `bottom_surface_pattern`, **and `internal_solid_infill_pattern`** — mismatch with `PATTERN_ROWS`, which omits `internal_solid_infill_pattern`, causing `pnp_pattern_value_supported()` (`:903-907`) to return `false` for every value of `internal_solid_infill_pattern` (tinted yellow in [`OptionsGroup.cpp:44-50`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/OptionsGroup.cpp#L44-L50)). | Align with claim-derived holder map. |
| `pnp_bridge_fill_holder` | [`PrintConfig.cpp:2250`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PrintConfig.cpp#L2250), [`PnpConfigTranslator.cpp:502`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L502) | 1 | Fork-only Orca config key renamed to `bridge_fill_holder`. | Replace with generic claim-holder selector UI once Module Catalog ships. |
| `ignored_legacy_keys()` exemption | [`PrintConfig.cpp:8916-8940`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PrintConfig.cpp#L8916-L8940) | dynamic | Exempts runtime-registered PnP keys (specifically `support_sharp_tails`) from Orca's obsolete-key drop list when `pnp_config_keys_sealed()` is true. | Keep exempting registered PnP keys, but check registration membership without coupling to the one-shot seal flag. |
| `orca_page_names` | [`PnpConfigKeyRegistry.cpp:173`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PnpConfigKeyRegistry.cpp#L173) | 4 | `{"Support", "Quality", "Speed", "Walls"}` — informational flag `PnpPageGroup::matches_orca_page` only; no merging occurs. | Replace with schema tab placement hints. |
| `GCodeProcessor::s_IsBBLPrinter` | [`PnpSlicingProcess.cpp:80`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSlicingProcess.cpp#L80) | 1 | Forced `false` during `ingest_pnp_gcode()` because PnP emits no `printer_model`, leaving the BBL tag table active otherwise (collapsing the preview legend). | Isolate behind the Orca Frontend Compatibility Adapter / emitter profile. |

### 1.2 Complete curated Tier-B inventory in `PnpConfigTranslator.cpp`

All rows inside `PnpConfigTranslator::translate()` ([`PnpConfigTranslator.cpp:399-767`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L399-L767)) run **after** the identity pass (`:390-397`) so unit/enum transforms overwrite raw identity copies:

| Orca Source Key(s) | PnP Target Key(s) | Line Range | Transform / Note |
|---|---|---|---|
| `printable_area` | `printable_area`, `bed_shape` | `:406-416` | Flattens `ConfigOptionPoints` to `[x0, y0, x1, y1, ...]` mm (overrides `vector_elem0_to_json` truncation). |
| `imex_mode_names`, `imex_mode_active_tools`, `imex_mode_gcodes` | same names | `:423-431` | Emits full string array (raw unescaped strings). |
| `printer_extruder_id` | `printer_extruder_id` | `:432-439` | Emits full int array. |
| `curr_bed_type` + `<bed>_plate_temp_initial_layer` | `bed_temperature_initial_layer_single` | `:442-450` | Resolves active bed type via `get_bed_temp_1st_layer_key()`. |
| `initial_layer_print_height` | `first_layer_height` | `:459` | Rename (`copy_as`). |
| `infill_direction` | `infill_angle` | `:460` | Rename (`copy_as`). |
| `sparse_infill_density` | `infill_density`, `sparse_infill_density` | `:468-473` | Fan-out + unit split: `infill_density = v / 100.0` (fraction), `sparse_infill_density = v` (percent). |
| `sparse_infill_speed` | `infill_speed`, `sparse_infill_speed` | `:475-480` | Fan-out (same value to module + host speed keys). |
| `sparse_infill_pattern`, `top_surface_pattern`, `bottom_surface_pattern` | `sparse_fill_holder`, `top_fill_holder`, `bottom_fill_holder` | `:486-498` | Enum → module id via `PATTERN_ROWS`; unsupported values fall back to `rectilinear-infill` + `LossyFallback` warning. |
| `pnp_bridge_fill_holder` | `bridge_fill_holder` | `:502` | Rename (`copy_as`). |
| `ironing_type` | `ironing_enabled` | `:505-508` | Bool (`!= "no ironing"`). |
| `ironing_flow`, `ironing_spacing` | `ironing_flow_rate`, `ironing_spacing_mm`, `ironing_flow` | `:511-522` | Fan-out; `ironing_flow` unit-fixed to `clamp(v / 100.0, 0.01, 1.0)`. |
| `line_width`, `initial_layer_line_width`, `inner_wall_line_width`, `outer_wall_line_width`, `sparse_infill_line_width`, `internal_solid_infill_line_width`, `top_surface_line_width`, `bridge_line_width` | same names | `:539-550` | Resolves `ConfigOptionFloatOrPercent` percentages against `nozzle_diameter` (`get_abs_value(nozzle_d)`). |
| `min_feature_size`, `wall_transition_length` | same names | `:555-561` | Resolves `coPercent` against `nozzle_diameter` to mm. |
| `wall_transition_filter_deviation` | `wall_transition_filter_deviation` | `:564-569` | Converts percent-of-nozzle to PnP internal units (`round(pct/100 * nozzle_d * 10000)`). |
| `overhang_1_4_speed` | `overhang_1_4_speed` | `:572-583` | Resolves percent against `outer_wall_speed`; erases key if `outer_wall_speed` absent. |
| `wipe_speed`, `initial_layer_travel_speed` | same names | `:589-605` | Resolves percent against `travel_speed`; erases key if `travel_speed` absent. |
| `min_bead_width`, `initial_layer_min_bead_width` | same names | `:608-614` | Converts percent-of-nozzle to PnP internal units (`round(pct/100 * nozzle_d * 10000)`). |
| `tree_support_wall_count` | `tree_support_wall_count` | `:618-624` | Drops value `< 1` ("auto") with `LossyFallback` warning (PnP requires `[1, 10]`). |
| `seam_position` | `seam_mode` | `:628-640` | `back -> rear`, `nearest`/`random` identity, others (`aligned`, `aligned_back`) → `nearest` + `LossyFallback`. |
| `skirt_loops`, `brim_type` | `skirt_brim_enabled` | `:644-652` | Bool (`skirt_loops > 0 \|\| brim_type != "no_brim"`). |
| `spiral_mode` | `spiral_vase` | `:654` | Rename (`copy_as`). |
| `raft_layers` (+ `enable_support` check) | `support_raft_layers` | `:667-676` | Rename; warns `UnsupportedFeature` if `raft_layers > 0` and supports disabled. |
| `support_top_z_distance` | `support_top_z_distance_mm` | `:678` | Rename (`copy_as`). |
| `wall_generator` | `wall_generator` | `:681-684` | Serializes `coEnum` to string (`"classic"`/`"arachne"`). |
| `wall_sequence` | `wall_sequence` | `:688-701` | Maps `"inner wall/outer wall" -> "InnerOuter"`, `"outer wall/inner wall" -> "OuterInner"`, `"inner-outer-inner wall" -> "InnerOuterInner"`, else `"InnerOuter"` + `LossyFallback`. |
| `fuzzy_skin`, `fuzzy_skin_thickness`, `fuzzy_skin_point_distance` | `apply_to_all`, `thickness`, `point_distance` | `:714-736` | Maps `all -> true`, `external -> false`, `allwalls -> true` (`LossyFallback`), `hole -> false` (`LossyFallback`); omits `thickness`/`point_distance` when disabled. |
| `z_hop` | `travel_z_hop` | `:738` | Rename (`copy_as`). |
| `retraction_length` | `retract_length` | `:739` | Rename (`copy_as`). |
| `retraction_speed` | `retract_speed` | `:740` | Rename (`copy_as`). |
| `wall_loops` | `wall_count` | `:741` | Rename (`copy_as`). |
| `enable_prime_tower` | `wipe_tower_enabled` | `:742` | Rename (`copy_as`). |
| `prime_tower_width` | `wipe_tower_width` | `:743` | Rename (`copy_as`). |
| `prime_volume` | `wipe_tower_purge_volume` | `:744` | Rename (`copy_as`). |

**Additional Orca-compat helpers inside `apply_schema_guard()`** ([`PnpConfigTranslator.cpp:929-1202`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L929-L1202)):
- `is_orca_nil()` (`:964-974`): drops `"nil"` / `["nil"]` values for non-string schema fields.
- `orca_enum_as_bool()` (`:976-988`): hardcodes `dont_filter_internal_bridges` (`disabled`/`nofilter`) and `enable_extra_bridge_layer` (`disabled`/`apply_to_all`).
- `flatten_point_strings()` (`:994-1010`): converts `"XxY"` strings to flattened float lists.
- `coerce_to_declared_type()` (`:1022-1071`): wraps scalars into 1-element lists for `*-list` fields and coerces number/string boundaries.
- `tier_d_class()` (`:188-194`): hardcodes `gcode_flavor` as `UnsupportedFeature`; all others default to `NotYetMapped`.

### 1.3 `PnpPluginManager.cpp` stage allowlist & hand-rolled TOML parser

- **Stage allowlist** ([`PnpPluginManager.cpp:138-160`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginManager.cpp#L138-L160)): `is_known_stage_id()` **already allows all 17 PnP stages** (`PrePass::MeshAnalysis`, `LayerPlanning`, `SeamPlanning`, `SupportGeometry`; `Layer::Preparation`, `SlicePostProcess`, `Perimeters`, `PerimetersPostProcess`, `Infill`, `InfillPostProcess`, `Support`, `SupportPostProcess`, `PathOptimization`, `AnchoredEvents`; `PostPass::LayerFinalization`, `GCodePostProcess`, `TextPostProcess`). The hardcoded constraint in `PnpPluginManager.cpp` is:
  - Missing `[stage]` is rejected as `"page-only plugins are not supported in v1"` ([`:326-328`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginManager.cpp#L326-L328)).
  - Adding a new backend stage requires updating this duplicated C++ `std::set<std::string>` (better: validate stage ids against the backend's Module Catalog).
- **Hand-rolled TOML parser** ([`parse_manifest_file()`, `:236-367`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginManager.cpp#L236-L367)): line-by-line string splitting with `strip_toml_comment()` / `parse_toml_string_value()`. It parses **only**:
  - `[module]`: `id`, `version`, `display-name`, `description`, `author`, `license`
  - `[stage]`: `id`
  - `[[pages]]`: `name`, `title`, `entry` (validated relative `pages/*.html`, no symlinks, no traversal)
  - Everything else (`claims`, `requires_claims`, `config`, `capabilities`, `region_splits`, `paint_only`, multiline strings, arrays, inline tables, booleans, numbers) is **silently ignored**.

### 1.4 `Tab.cpp:3275` inverted degraded-branch bug

In `TabPrint::build()` ([`Tab.cpp:3263-3285`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L3263-L3285)):

```cpp
    if (pnp_config_keys_sealed() && !pnp_registered_config_keys().empty()) {
        ... // live generated PNP Backend page
    } else if (pnp_config_keys_sealed()) {
        // Degraded and healthy-but-nothing-to-render both mean no page;
        // only a failed probe (seal never set) falls back to the read-only
        // preserved-key page. ...
        auto pnp_page = add_options_page(L("PNP Backend"), "custom-gcode_other");
        build_pnp_preserved_page(pnp_page.get());
    }
```

- **Bug**: The condition is `pnp_config_keys_sealed()` instead of `!pnp_config_keys_sealed()`. When `pnp_cli` probe fails, `s_pnp_keys_sealed` remains `false`, so the fallback page is **never created** (and `TabPrint::refresh_pnp_preserved_page()` at [`:3310`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L3310) checks `if (pnp_config_keys_sealed()) return;` expecting the unsealed state!). Conversely, when a healthy probe registers 0 keys, the UI erroneously builds the degraded "preserved settings" page.

---

## 2. Startup Seal & Live Reload Blast Radius

### 2.1 Startup registration sequence & globals

Startup order in [`GUI_App.cpp:3053-3077`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GUI_App.cpp#L3053-L3077):
1. `PnpBackend::get().probe()`
2. `PnpConfigKeys::register_from_schema(pnp.schema_json())` → `pnp_register_config_keys(...)`
3. `PnpConfigTranslator::set_pnp_key_universe(...)` (must follow step 2 because `register_from_schema()` calls unprobed `translate(defaults, nullptr)` to derive curated targets)
4. `preset_bundle = new PresetBundle()` (materializes default presets from `Preset::*_options()`)
5. Later in `post_init()` ([`GUI_App.cpp:987-991`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GUI_App.cpp#L987-L991)): `show_failure_notification()`, `report_pnp_unresolved_preset_keys()`, `report_pnp_schema_drift()`.

Registry state in [`PnpConfigKeyRegistry.cpp:24-38`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PnpConfigKeyRegistry.cpp#L24-L38):
- `bool s_pnp_keys_sealed` — set `true` at `:124`; blocks any second call at `:56-62`.
- `std::vector<std::string> s_pnp_registered_keys` — registration order.
- `std::vector<PnpPresetScope> s_pnp_registered_scopes` — parallel vector to `s_pnp_registered_keys`.
- `std::vector<std::unique_ptr<t_config_enum_values>> s_pnp_enum_maps` — owns enum maps whose raw pointers are stored in `ConfigOptionDef::enum_keys_map`.

### 2.2 Every reader/holder affected by live schema reload

| Component | Exact Location | Assumption / Invariant | Live-Reload Requirement |
|---|---|---|---|
| `ConfigDef::add()` & `serialization_key_ordinal` | [`Config.cpp:340-349`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Config.cpp#L340-L349), [`Config.hpp:2572`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Config.hpp#L2572) | Function-local `static size_t serialization_key_ordinal_last` (not thread-safe, main thread only). Inserts into `std::map options` and `std::map by_serialization_key_ordinal`. | **Append-only on UI thread**: never erase an entry from `print_config_def` or change an existing key's `ConfigOptionType`. `std::map` guarantees pointer stability across inserts. |
| Cereal undo/redo snapshots | [`PrintConfig.hpp:2433-2459`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PrintConfig.hpp#L2433-L2459) | `cereal::load<DynamicPrintConfig>` asserts `serialization_key_ordinal > 0` and `it != by_serialization_key_ordinal.end()` (`:2440-2441`). `cereal::save` asserts `optdef != nullptr && optdef->serialization_key_ordinal > 0` (`:2452-2453`). | Existing undo/redo snapshots stay 100% valid under append-only registration; removing or re-typing a key crashes debug builds and corrupts loads. Disabled/uninstalled modules should **hide** their keys in UI / skip sending them, not erase their `ConfigOptionDef`. |
| `s_pnp_enum_maps` | [`PnpConfigKeyRegistry.cpp:38`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PnpConfigKeyRegistry.cpp#L38), `:90-97` | `ConfigOptionEnumGeneric` holds bare `const t_config_enum_values*`. | Keep existing `unique_ptr<t_config_enum_values>` alive forever (never erase/replace). Vector reallocation is safe because heap addresses of owned maps don't move. |
| `Preset::print_options()` & `Preset::filament_options()` | [`Preset.cpp:1550-1551`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Preset.cpp#L1550-L1551) | Return direct references to mutable `s_Preset_print_options` / `s_Preset_filament_options`. | Safe for append-only updates on UI thread (watch for held iterators). |
| `Preset::printer_options()` | [`Preset.cpp:1572-1581`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Preset.cpp#L1572-L1581) | **Function-local `static std::vector<std::string> s_opts`** memoized on first call (inside `PresetBundle::PresetBundle()` at `PresetBundle.cpp:375`). `Preset::append_pnp_options()` (`:1560-1570`) appends to `s_Preset_printer_options`, **NOT** `s_opts`. | Must stop memoizing permanently (either rebuild on generation bump or mutate `s_opts` inside `append_pnp_options()`). |
| `PresetBundle` & `PresetCollection` | [`PresetBundle.cpp:372-429`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PresetBundle.cpp#L372-L429) | Default presets and every loaded/edited/saved preset are populated when created. Existing presets in memory will lack newly appended keys until hydrated. | On live append, hydrate default options into `default_preset()`, `get_edited_preset()`, `get_saved_preset()`, and loaded presets (and re-run `pnp_unknown_config` promotion if a newly installed plugin now declares a previously unknown preserved key). |
| `PnpKeyUniverse` & `s_universe_generation` | [`PnpConfigTranslator.cpp:181-183`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpConfigTranslator.cpp#L181-L183), `:844-901` | Already unsealed and generation-counted; `pnp_key_is_unimplemented()` (`:882-901`) invalidates its static cache on `s_universe_generation` change. | Already live-reload friendly. |
| `Preferences.cpp` re-probe | [`Preferences.cpp:1688-1694`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Preferences.cpp#L1688-L1694) | Calls `pnp.probe()`, `show_failure_notification()`, `report_pnp_schema_drift()`, but **does not** re-register keys, refresh `PnpKeyUniverse`, hydrate presets, or rebuild tabs. | Wire Preferences re-probe and plugin install/uninstall/toggle into one unified live-reload coordinator. |
| `TabPrint` / `TabFilament` / `TabPrinter` rebuild | [`Tab.cpp:2741`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L2741), `:3263-3285`, `:3360-3361`, `:4533`, `:5209-5229`, [`Tab.cpp:7089-7150`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L7089-L7150) | `m_pages` is constructed once in `build()`. Only `purge_pnp_preserved_key()` rebuilds one optgroup via `pnp_rebuild_optgroup_lines()` + `clear_pages()` + `activate_selected_page()`. | Need a safe rebuild/re-populate path for generated PNP pages/sections across all three tabs + `rebuild_page_tree()` + `TabPrintObject`/`TabPrintPart`/`TabPrintLayer` + `GUI_ObjectList`. Preserve active selection and avoid dangling widget pointers. |
| `pnp_config_keys_sealed()` callers | [`Tab.cpp:3263`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L3263), `:3275`, `:3310`; [`PrintConfig.cpp:8931`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PrintConfig.cpp#L8931) | Treat seal as binary "probe succeeded once forever". | Split into `pnp_has_probed()` (or `pnp_schema_generation()`) vs. active module set. |

---

## 3. Scoped Tabs & Object / Modifier / Layer-Range Override Seams

### 3.1 Scoped preset tabs (`TabPrint`, `TabFilament`, `TabPrinter`)

- [`pnp_page_groups()`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PnpConfigKeyRegistry.cpp#L132-L179) hard-filters to `PnpPresetScope::Print` only (`:147-148`):
  ```cpp
  if (pnp_registered_key_scope(key) != PnpPresetScope::Print)
      continue;
  ```
  Reason documented at `:138-143`: rendering a `Filament`- or `Printer`-scoped key inside `TabPrint` crashes on `nullptr` option lookup because the value lives in a different preset's `DynamicPrintConfig`.
- `TabFilament::build()` ([`Tab.cpp:4533-4905`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L4533-L4905)) and `TabPrinter::build()` / `build_fff()` ([`Tab.cpp:5209-5542`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L5209-L5542)) have **no** `pnp_page_groups(scope)` call at all. Filament/Printer-scoped PnP keys are registered in `print_config_def` and round-trip in presets, but render nowhere.
- **Note**: `TabPrint::build()` (`:3263-3273`) also puts all Print keys in one flat `"PNP Backend"` page with no placement hints into native Orca pages (Quality, Strength, Speed, Support, etc.).

### 3.2 Object, Modifier (Part), and Layer-range static key filters

Every override UI path filters against static C++ subclasses instead of `print_config_def` + schema override flags:

| Surface | Exact Location | Current Hardcoded Filter | Impact on Dynamic PnP Keys |
|---|---|---|---|
| `TabPrintModel` | [`Tab.cpp:3562-3597`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L3562-L3597) | `m_keys(intersect(Preset::print_options(), keys))`; `m_prints` built from `Preset::print_options()`; `build()` runs `g->remove_option_if(!has_key(key))` and deletes empty optgroups/pages. | Any key absent from `keys` is stripped from the UI, even if it is in `Preset::print_options()`. |
| `TabPrintObject` | [`Tab.cpp:4117-4121`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L4117-L4121) | `concat(PrintObjectConfig().keys(), PrintRegionConfig().keys())` | Strips **every** dynamic PnP key. |
| `TabPrintPart` | [`Tab.cpp:4131-4139`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L4131-L4139) | `concat({"support_type"}, PrintRegionConfig().keys())` + `m_support_type_restricted = true` (`:3800-3802` restricts `support_type` to parameter modifiers). | Strips **every** dynamic PnP key. |
| `TabPrintLayer` | [`Tab.cpp:4148-4152`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Tab.cpp#L4148-L4152) | `concat({ "layer_height" }, PrintRegionConfig().keys())` | Strips **every** dynamic PnP key. |
| `SettingsFactory::get_options()` | [`GUI_Factories.cpp:171-182`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GUI_Factories.cpp#L171-L182) | Returns `PrintRegionConfig().keys()` (+ `PrintObjectConfig().keys()` if `!is_part`). | Context menus and object-list settings panels omit all dynamic PnP keys. |
| `SettingsFactory::get_bundle()` | [`GUI_Factories.cpp:263-298`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GUI_Factories.cpp#L263-L298) | Erases any key not in `get_options(!is_object_settings)` (+ `"layer_height"` for layer settings); `is_improper_category()` (`:46-51`) drops empty categories and `"Support material"` for non-objects. | Existing stored dynamic overrides vanish from the object tree (`GUI_ObjectList::add_settings_item()` at `:3865-3910`) and `GUI_ObjectSettings` (`:101-102`). |
| `OBJECT_CATEGORY_SETTINGS` / `PART_CATEGORY_SETTINGS` | [`GUI_Factories.cpp:80-169`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GUI_Factories.cpp#L80-L169) | Static curated maps of visible object/part keys and priorities. | Dynamic PnP keys have no entries. |
| `ObjectList::del_settings_from_config()` | [`GUI_ObjectList.cpp:2745-2766`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GUI_ObjectList.cpp#L2745-L2766) | Preserves only `extruder` (and `layer_height` for layers) on reset. | Works generically for any other key once present. |

### 3.3 Storage & 3MF export seam (`ModelConfig`, `PnpModelExport`, `bbs_3mf.cpp`)

- **What already works generically**:
  - `ModelConfig` ([`PrintConfig.hpp:2318-2394`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/PrintConfig.hpp#L2318-L2394)) wraps `DynamicPrintConfig` directly with a timestamp counter — any key registered in `print_config_def` can be stored, diffed, and undo/redone per object, volume, or layer range.
  - `Metadata/model_settings.config` ([`bbs_3mf.cpp:8228-8230`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Format/bbs_3mf.cpp#L8228-L8230) for object config; [`:8290-8292`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Format/bbs_3mf.cpp#L8290-L8292) for volume config) iterates `keys()` generically and writes `<metadata key="..." value="..."/>`.
  - `Metadata/layer_config_ranges.xml` ([`bbs_3mf.cpp:7948-7953`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/Format/bbs_3mf.cpp#L7948-L7953)) iterates `range.second.keys()` generically and writes `<option opt_key="...">...</option>`.
- **Translation / validation gap**:
  - [`PnpModelExport.cpp:142-151`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpModelExport.cpp#L142-L151) and [`PnpModelSidecar.cpp:74-90`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpModelSidecar.cpp#L74-L90) only translate and run `apply_schema_guard()` over the global `Metadata/project_settings.config` sidecar.
  - Per-object, per-volume, and per-layer-range overrides in `model_settings.config` and `layer_config_ranges.xml` are emitted raw via `opt_serialize(key)` — **no Tier-B translation, no percent/unit resolution (e.g., `line_width`, `sparse_infill_density`, `wall_sequence`, `sparse_infill_pattern`), and no schema guard**.

---

## 4. Plugin Host & `wxWebView` Bidirectional Page Seam

### 4.1 Plugin discovery / probe / preview asymmetry

| Call Site | Location | Passes `pnp_active_installed_plugin_dirs()`? | Consequence |
|---|---|---|---|
| `PnpSlicingProcess::run_pnp_cli()` | [`PnpSlicingProcess.cpp:537-541`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSlicingProcess.cpp#L537-L541) | **Yes** (appends `--module-dir <dir>` per verified installed bundle) | Slicing sees installed plugins. |
| `PnpBackend::run_probe()` | [`PnpBackend.cpp:122`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpBackend.cpp#L122) | **No** (only `--module-dir m_module_dir`) | Installed plugins' config keys never register in `print_config_def` or `PnpKeyUniverse`. |
| `PnpSupportPreview` | [`PnpSupportPreview.cpp:43-48`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSupportPreview.cpp#L43-L48) | **No** (only `--module-dir backend.module_dir()`) | Installed support plugins are invisible to support-preview. |
| `invoke_pnp_page_data()` | [`PnpPluginDialog.cpp:108-115`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginDialog.cpp#L108-L115) | N/A (passes `--no-default-module-paths --module-dir plugin.bundle_dir`) | Isolated to the single plugin bundle. |

### 4.2 `PnpPluginDialog` lifecycle gaps

[`PnpPluginDialog`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginDialog.cpp#L342-L558) (opened from Help → Plugins... at [`MainFrame.cpp:2824`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/MainFrame.cpp#L2824)):
- `on_install()` (`:483-504`) and `on_uninstall()` (`:506-519`) call `refresh_plugins()` only. They **do not** trigger backend re-probe, append-only key registration, `PnpKeyUniverse` update, or UI tab rebuild.
- Has no per-module enable/disable toggle or claim-holder selection controls.
- Lists only `id`, `version`, `stage`, `status`, `source`, `pages` (`PnpPluginRecord` in [`PnpPluginManager.hpp:43-66`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginManager.hpp#L43-L66)); lacks `claims`, `requires_claims`, `provenance`, `region_splits`, `paint_only`.
- Note on stage restriction: `is_known_stage_id()` already permits all 17 pipeline stages; lifting any remaining `GCodePostProcess`-only restriction happens on the backend/host side (plus keeping `is_known_stage_id()` driven by the backend rather than hardcoded).

### 4.3 `PnpPluginPageDialog` & `wxWebView` bidirectional seam

Current implementation in [`PnpPluginDialog.cpp:41-95`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginDialog.cpp#L41-L95) and [`:185-333`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginDialog.cpp#L185-L333):
- Uses `WebView::CreateWebView(this, "about:blank")` (`:200`).
- Injects `build_bridge_user_script()` at `wxWEBVIEW_INJECT_AT_DOCUMENT_START` (`:202-203`), enforcing `PNP_PLUGIN_PAGE_CSP` ([`PnpPluginManager.hpp:110-112`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginManager.hpp#L110-L112): `default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'none'`).
- On Windows WebView2 (`:240-255`), maps a single hardcoded virtual host `https://pnp-plugin.local/` to `m_plugin.bundle_dir` via `SetVirtualHostNameToFolderMapping(..., COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY)`. Cross-platform fallback uses `file://` (`:257-261`). `on_navigation_request()` (`:266-276`) vetoes anything outside `m_allowed_origin`.
- **Single read-only message channel**: `on_script_message()` (`:278-324`) ignores every message where `type != "pnp_page_data"`. It re-audits the bundle SHA-256 (`:299-305`), spawns `pnp_cli plugin page-data` on a detached thread (`:307-319`), and replies via `window.__pnpPluginResolve(id, ok, payload)` (`:326-333`).
- **Missing for bidirectional config patches**:
  1. New message types (e.g., `pnp_get_config`, `pnp_apply_config_patch`) alongside `pnp_page_data` in `build_bridge_user_script()` and `on_script_message()`.
  2. Host-side schema validation of every patch key/value against the plugin's own declared schema (and/or `print_config_def` type/min/max/enum bounds) before mutating state — reject unknown or out-of-scope keys.
  3. Main-thread writeback into the target preset/object `DynamicPrintConfig` (via `Tab::load_key_value` / `Preset::config` + `plater()->take_snapshot()` + dirty-state update + `Tab::update_changed_ui()`).
  4. Optional per-plugin virtual host origin (`https://pnp-plugin-<sanitized_id>.local/`) so concurrent/modeless dialogs never collide on `pnp-plugin.local`.

---

## 5. G-Code Custom Roles, 3D Overlays, `visual-debug`, and `slicer-report` UI Touchpoints

### 5.1 Fixed 20-entry `ExtrusionRole` / `EGCodeExtrusionRole` inventory

Notice the **ordinal mismatch** between Orca's core enum and `libvgcode`'s enum — both have 20 entries, so direct casts are unsafe:

| Core `Slic3r::ExtrusionRole` ([`ExtrusionEntity.hpp:20-43`](file:///D:/slicerProject/Orca(pnp_gui)/src/libslic3r/ExtrusionEntity.hpp#L20-L43)) | `libvgcode::EGCodeExtrusionRole` ([`src/libvgcode/include/Types.hpp:131-159`](file:///D:/slicerProject/Orca(pnp_gui)/src/libvgcode/include/Types.hpp#L131-L159)) |
|---|---|
| `erNone` (0) .. `erTopSolidInfill` (6) | `None` (0) .. `TopSolidInfill` (6) |
| `erBottomSurface` (7), `erIroning` (8), `erBridgeInfill` (9), `erInternalBridgeInfill` (10), `erGapFill` (11) | `Ironing` (7), `BridgeInfill` (8), `GapFill` (9), `Skirt` (10), `SupportMaterial` (11) |
| `erSkirt` (12), `erBrim` (13), `erSupportMaterial` (14), `erSupportMaterialInterface` (15), `erSupportTransition` (16), `erWipeTower` (17), `erCustom` (18), `erMixed` (19) | `SupportMaterialInterface` (12), `WipeTower` (13), `Custom` (14), `BottomSurface` (15), `InternalBridgeInfill` (16), `Brim` (17), `SupportTransition` (18), `Mixed` (19) |
| `erCount` = 20 | `COUNT` = 20 (`GCODE_EXTRUSION_ROLES_COUNT = 20`) |

Every fixed-role touchpoint across the pipeline:

| File | Line(s) | Symbol / Construct | Constraint / Risk |
|---|---|---|---|
| `src/libslic3r/ExtrusionEntity.hpp` | `:20-43` | `enum ExtrusionRole : uint8_t` (`erCount = 20`) | Fixed enum. |
| `src/libslic3r/ExtrusionEntity.cpp` | `:583-609` | `role_to_string()` | `switch` with `default: assert(false)`. |
| `src/libslic3r/ExtrusionEntity.cpp` | `:611-653` | `string_to_role()` | Returns `erNone` for any unknown string — **`Custom:<id>` collapses to `erNone`**. |
| `src/libslic3r/GCode/GCodeProcessor.cpp` | `:82-104`, `:4132-4143` | `Reserved_Tags_compatible`, `process_tags()` | Parses `;TYPE:<role>` via `string_to_role()`; no custom role string table on `GCodeProcessorResult`. |
| `src/slic3r/GUI/PnpSlicingProcess.cpp` | `:80` | `GCodeProcessor::s_IsBBLPrinter = false` | Required workaround so `;TYPE:` uses non-BBL table. |
| `src/slic3r/GUI/LibVGCode/LibVGCodeWrapper.cpp` | `:71-127` | `convert(EGCodeExtrusionRole)` / `convert(Slic3r::ExtrusionRole)` | Closed 20-case switches; `default` maps to `erNone` / `None`. |
| `src/slic3r/GUI/LibVGCode/LibVGCodeWrapper.cpp` | `:192-292` | `convert(const GCodeProcessorResult&, ...)` | Copies only scalar `convert(curr.extrusion_role)` into `PathVertex`. |
| `src/libvgcode/include/Types.hpp` | `:131-159` | `EGCodeExtrusionRole`, `GCODE_EXTRUSION_ROLES_COUNT` | Fixed `uint8_t` enum, count 20. |
| `src/libvgcode/include/PathVertex.hpp` | `:60` | `EGCodeExtrusionRole role` | No sidecar/custom role index field (would remain compact as `uint8_t`/`uint16_t` index into a per-viewer dynamic role table). |
| `src/libvgcode/include/Viewer.hpp` | `:380-388` | `get_extrusion_bounding_box()` default role vector | Lists all 19 non-None roles statically. |
| `src/libvgcode/src/Settings.hpp` | `:49-71` | `std::array<bool, EGCodeExtrusionRole::COUNT> extrusion_roles_visibility` | Fixed-size 20-element array. |
| `src/libvgcode/src/ExtrusionRoles.hpp` | `:31` | `std::map<EGCodeExtrusionRole, Item> m_items` | Already dynamic map — easiest piece to generalize. |
| `src/libvgcode/src/ViewerImpl.hpp` | `:108-116`, `:242` | `get_extrusion_bounding_box()` default list; `std::array<Color, COUNT> m_extrusion_roles_colors` | Fixed-size 20-element array. |
| `src/libvgcode/src/ViewerImpl.cpp` | `:283-304` | `DEFAULT_EXTRUSION_ROLES_COLORS` | Fixed-size 20-element array. |
| `src/libvgcode/src/ViewerImpl.cpp` | `:1174`, `:1439`, `:1444`, `:1719`, `:1822`, `:1847` | Direct `extrusion_roles_visibility[size_t(role)]` indexing | Out-of-bounds UB if `role >= COUNT`. |
| `src/libvgcode/src/ViewerImpl.cpp` | `:1569`, `:1574`, `:1580`, `:1666` | Direct `m_extrusion_roles_colors[size_t(role)]` indexing & `sizeof` | Out-of-bounds UB if `role >= COUNT`; `get_used_cpu_memory()` uses `sizeof`. |
| `src/slic3r/GUI/GCodeViewer.cpp` | `:305-329` | `to_string(EGCodeExtrusionRole)` | Closed 20-case switch. |
| `src/slic3r/GUI/GCodeViewer.cpp` | `:1352-1359` | Bounding-box role filter list | Lists 18 roles statically (missing `Custom`). |
| `src/slic3r/GUI/GCodeViewer.cpp` | `:4203-4204` | `assert(static_cast<size_t>(role) < GCODE_EXTRUSION_ROLES_COUNT)` | Hard assertion in legend builder. |
| `src/slic3r/GUI/GCodeViewer.cpp` | `:4442-4443` | `if (role >= EGCodeExtrusionRole::COUNT) continue;` | Silently drops any role index `>= 20` from legend & visibility toggle. |

> **Recommended seam for custom roles**: Reserve a dynamic role table (e.g., `uint16_t role_id` or sidecar `role_id >= 20` with name/display_label/color/visibility vector inside `libvgcode::ViewerImpl`), populated both from `;TYPE:Custom:<id>` tags parsed by `GCodeProcessor` and from the dual-layer PnP preview/overlay sidecar metadata. Leave the 20 built-in enum entries untouched for backwards compatibility with existing Orca/Bambu G-code.

### 5.2 Existing 3D GL overlay & post-slice event patterns

Two proven fork patterns are ready to generalize for arbitrary module 3D overlays and `visual-debug`:

1. **Worker-thread CLI JSON → `TriangleMesh` GL overlay** ([`PnpSupportPreview.hpp`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSupportPreview.hpp), [`PnpSupportPreview.cpp`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSupportPreview.cpp), [`PnpSupportPreviewDoc.cpp`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSupportPreviewDoc.cpp), [`GLGizmoFdmSupports.cpp:930-990`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Gizmos/GLGizmoFdmSupports.cpp#L930-L990)):
   - Clean split: GUI-free JSON parser + mesh builder (`PnpSupportPreviewDoc.cpp`, unit-testable in `tests/pnp`), plus worker runner (`PnpSupportPreview.cpp`) with Job Object binding and `std::atomic<bool>& cancel`.
   - Posts dirty redraw via `wxGetApp().plater()->CallAfter(...)`; UI thread consumes meshes and swaps `GLVolume` instances.
2. **ADR-0002 coalesced worker-to-canvas status events** ([`PnpSlicingProcess.cpp:570-600`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSlicingProcess.cpp#L570-L600), [`SlicingProcessEvents.hpp:26`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/SlicingProcessEvents.hpp#L26), [`GLCanvas3D.cpp:8310-8390`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/GLCanvas3D.cpp#L8310-L8390)):
   - Worker coalesces updates to ≤ 1 event / 50 ms via `wxQueueEvent(EVT_SLICING_LAYER_STATUS)` carrying `LayerStatusSnapshot`; `GLCanvas3D::set_slice_progress()` marks `texture_dirty` and schedules a repaint.

### 5.3 `visual-debug` and `slicer-report` UI touchpoints

- **Current state**: Zero matches for `visual-debug`, `visual_debug`, `VisualDebug`, `slicer-report`, `slicer_report`, or `SlicerReport` exist anywhere in `src/`.
- **Best reuse surfaces**:
  - **HTML `slicer-report`**: Reuse `WebView::CreateWebView()` ([`WebView.hpp:9`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Widgets/WebView.hpp#L9), [`WebView.cpp:250`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/Widgets/WebView.cpp#L250)) and the CSP + virtual-host sandbox pattern from `PnpPluginPageDialog` ([`PnpPluginDialog.cpp:185-276`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpPluginDialog.cpp#L185-L276)) — opens post-slice from `PnpSlicingProcess` completion ([`PnpSlicingProcess.cpp:695-730`](file:///D:/slicerProject/Orca(pnp_gui)/src/slic3r/GUI/PnpSlicingProcess.cpp#L695-L730)) or from a Preview/Help menu entry.
  - **`visual-debug` (layer/geometry snapshots)**: Feed parsed geometry/polyline/polygon layers through the `PnpSupportPreviewDoc` GL-volume pattern (selectable layer/module toggle) and/or embed SVG/canvas snapshots in the same sandboxed `wxWebView` report dialog.
