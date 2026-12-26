# Backend Coupling, Schema Metadata, and `wasm32` Blocker Audit

> Research asset for [ticket 01](../tickets/01-backend-coupling-and-wasm32-audit.md) of [PnpModularFrontendMap](../map.md).  
> Audited directly against `D:\slicerProject\pinch_n_print_cli` (all 16 crates in `crates/`, 24 core modules + 1 community module manifest, `vendor/clipper2-rust`, and `vendor/openrscad`). No code files modified.

---

## Executive Summary & Key Surprises

1. **Orca coupling splits cleanly into three buckets**: (a) reusable **Format Importer** code in `slicer-model-io` (3MF sidecar, paint bitstream, `layer_config_ranges.xml`, `project_settings.config`, project-3MF detection), (b) **Orca GUI Compatibility** quirks heavily concentrated in `slicer-gcode/src/serialize.rs` and `slicer-gcode/src/emit.rs` (plus `rebased_extruder` and `s_IsBBLPrinter` spoofing), and (c) **Canonical / Domain Vocabulary** (key names, enum defaults, and geometry conventions derived from OrcaSlicer/PrusaSlicer/Bambu Studio across `slicer-ir`, `slicer-config`, `slicer-core`, and modules).
2. **All three "undeclared reads" from `SchemaBridgeMap` ticket 02 are now declared on disk**:
   - `support_type`: declared in `HOST_RUNTIME_KEYS` (`crates/slicer-ir/src/resolved_config.rs:1957`) **and** as a typed DSL field `plain support_type: SupportType = SupportType::NormalAuto;` (`crates/slicer-ir/src/resolved_config.rs:4177`). Because `build_host_key_entries()` inserts `ResolvedConfig::host_config_keys()` before `HOST_RUNTIME_KEYS` and deduplicates by key name, the DSL row wins in `host[]`.
   - `support_family`: declared in `HOST_RUNTIME_KEYS` (`crates/slicer-ir/src/resolved_config.rs:1967`).
   - `infill_shift_step`: declared in `modules/core-modules/rectilinear-infill/rectilinear-infill.toml:46`.
3. **Unparsed TOML keys exist in core manifests**: `ratio_over` (2 occurrences in `modules/core-modules/classic-perimeters/classic-perimeters.toml:114,119`) and `required = true` (1 occurrence in `modules/core-modules/wipe-tower/wipe-tower.toml:104`) are present in `[config.schema.*]` tables but silently ignored by `parse_config_field_entry()` (`crates/slicer-scheduler/src/manifest.rs:1645`).
4. **Module metadata is parsed or present on disk and then dropped before the wire**: `[module].display-name`, `description`, `author`, and `license` exist in all 25 module manifests but are not even stored on `LoadedModule`. `version`, `stage`, `claims`, `requires_claims`, `incompatible_with`, `requires_modules`, `after`, `before`, `priority`, `provenance`, `pages`, `region_splits`, `paint_only`, `selector`, `base_key`, `denied_scopes`, `vector_scope`, and `omit_from_config_block` are stored in memory on `LoadedModule`/`ConfigFieldEntry`/`HostRuntimeKey` but omitted by `build_config_schema_json_with_capabilities()` and `build_host_key_entries()`.
5. **`slicer-wasm-host` is much easier to split than its crate name suggests**: out of 36 source files, **22 are already 100% `wasmtime`-free** (including `selection.rs`, `support_aggregation.rs`, `support_overlap.rs`, `support_territory.rs`, `exact_z_query.rs`, `finalization_drain.rs`, `pool.rs`, `profiling.rs`, all 9 `marshal/*.rs` files, and `preparation_{input,native,projection,store}.rs`). Only 11 files touch `wasmtime`/`wasmtime_wasi` (plus `execution_plan_live.rs` and `preparation.rs` which are split targets).
6. **Three subtle `wasm32` / build-graph surprises**:
   - `crates/slicer-runtime/Cargo.toml:26-44` enables **18 of 24** `slicer-integrated-modules` features (omitting `classic-perimeters`, `arachne-perimeters`, `tree-support-planner`, `traditional-support-planner`, `wave-overhangs`, and `raft-default`), and root `Cargo.toml` excludes `modules/core-modules/raft-default` from `members`.
   - `directories = "6"` is listed in `crates/slicer-runtime/Cargo.toml:58` but has **zero references** in `crates/slicer-runtime/src/` (only `crates/slicer-scheduler/src/module_search_path.rs:104` calls it). Similarly, `crates/slicer-model-io/Cargo.toml:18` enables `uuid` features `["v4", "v5"]`, but `loader.rs` only calls `uuid::Uuid::new_v5(...)` (no `new_v4` / `getrandom` call in `src/`).
   - `rust-toolchain.toml` pins stable `channel = "1.96.0"` (with `targets = ["wasm32-unknown-unknown"]`), and controlled-perimeter builds lock `xtask/src/rustc_driver.rs`'s exact `ALLOWED_*` compiler identity. `wasm-bindgen-rayon` requires nightly + `-Z build-std=panic_abort,std` + `+atomics,+bulk-memory,+mutable-globals`, so `pnp-wasm` needs a separate nightly toolchain invocation rather than bumping the workspace toolchain pin.
   - `vendor/openrscad/crates/openrscad-geom/Cargo.toml:22-24` **already** gates C++ `manifold-csg` behind `cfg(not(target_arch = "wasm32"))` and uses pure-Rust `manifold-rust = "0.13.1"` on `wasm32`! The real `scad` blocker on `wasm32` is `std::thread::Builder::new().spawn(...)` in `crates/slicer-scad/src/engine.rs:355` (plus auditing `ttf-parser` features in `openrscad-eval`).

---

## 1. Orca Coupling Classification Across Every Crate

Every workspace crate in `crates/` (16 crates) plus `vendor/clipper2-rust` and `modules/core-modules/*` is classified below into:
- **None / Clean**: No Orca-specific logic or wire quirks.
- **Format Importer (Shared)**: Parses Orca/Bambu 3MF project archives, sidecars, paint data, and project settings — keep reusable across all frontends.
- **Canonical / Domain Vocabulary**: Uses OrcaSlicer-compatible config key names, defaults, or ported geometry conventions as PnP's canonical model.
- **Orca GUI Compat (Isolate)**: Quirks that exist purely so OrcaSlicer's desktop loader/viewer accepts output or round-trips its UI config — candidate for extraction into a Frontend Compatibility Adapter.

### 1.1 Crate-by-Crate Matrix (All 16 Crates in `crates/`)

| Crate | Primary Classification | Exact Coupling Sites & Symbols | Notes / Action |
|---|---|---|---|
| `pnp-cli` | Thin CLI / Adapter | `crates/pnp-cli/src/main.rs:974` (`ConfigSchemaCapabilities`), `crates/pnp-cli/src/plugin_cmd.rs:7` (`call_plugin_page_data`) | Thin subprocess wrapper; will wrap `slicer-frontend`. |
| `pnp-cli-locator` | None / Clean | Host test/tooling helper (`workspace_root`, `newest_source_mtime`, `staleness_reason`, `pnp_cli_bin`) | Dev/host only; excluded from `pnp-wasm`. |
| `slicer-config` | Canonical / Domain Vocabulary | `crates/slicer-config/src/lib.rs:143` (`HostChannels::from_live`), `:1225` (`assemble_registry`), `:443` (`config_block_map`); `crates/slicer-config/src/ingestion.rs:697` (array explosion); `crates/slicer-config/src/resolution.rs:1140-1244` (1-based `filament_map` validation via `resolve_tool_topology`) | Re-exports `CONFIG_KEY_ALIASES` / `canonical_config_key`. Array explosion and 1-based `filament_map` match Orca/Bambu 3MF project conventions (shared). |
| `slicer-core` | Canonical / Domain Vocabulary | Ported geometry/segmentation conventions (e.g. edge ownership, `paint_segmentation/*`, `arachne/*`, `beading/*`, `ORCA_DEFAULT_MITER_LIMIT`) | Pure algorithm parity with OrcaSlicer; zero GUI wire quirks. |
| `slicer-gcode` | **Orca GUI Compat (Isolate)** | See §1.2 table — heavy concentration in `serialize.rs` and `emit.rs` | Primary extraction target for an Orca-compat emitter profile vs neutral `Custom:<id>` G-code emitter. |
| `slicer-helpers` | None / Clean (native deps) | `decimate.rs`, `repair.rs`, `split.rs`, `import/step.rs` | Pure geometry/STEP helpers; `wasm32` blocker is `meshopt` (see §3.3). |
| `slicer-integrated-modules` | None / Clean | `crates/slicer-integrated-modules/src/lib.rs` (`integrated_registrations`, `native_entries`, `prepared_native_entries`) | Only registers embedded manifests and native entry points. |
| `slicer-ir` | Canonical / Domain Vocabulary (minor compat helpers) | `crates/slicer-ir/src/config_schema.rs:128` (`CONFIG_KEY_ALIASES`, `canonical_config_key`); `crates/slicer-ir/src/resolved_config.rs:1246` (`parse_orca_point_string`), `:1902` (`printer_model` in `HOST_RUNTIME_KEYS`), `:152` (`format!("{:?}", self.wall_generator)` emitting `"Classic"`/`"Arachne"`), `:214` (`support_type.as_canonical_str()`); `crates/slicer-ir/src/slice_ir.rs:3071-3195` (`SupportType`, `canonical_support_family`); `crates/slicer-ir/src/imex.rs:110-160` (`printer_extruder_id` 1-based → 0-based) | Keep `CONFIG_KEY_ALIASES` and `SupportType` as canonical compat aliases; avoid leaking Rust `Debug` enum spellings (`"Classic"`, `"Arachne"`, `"InnerOuter"`) onto wire so `translate_appendix_enum` becomes unnecessary. |
| `slicer-macros` | None / Clean (guest cfg issue) | Proc-macro codegen only; no Orca GUI logic | See §3.1 for `#[cfg(target_arch = "wasm32")]` decoupling. |
| `slicer-model-io` | **Format Importer (Shared)** + 1 minor rebasing helper | See §1.3 table — `loader.rs`, `sidecar.rs`, `layer_config_ranges.rs` | Keep all 3MF/paint/sidecar/layer-range parsing shared across all frontends; add `&[u8]`/`Read + Seek` entry points alongside `&Path`. |
| `slicer-runtime` | Canonical + minor Orca post-process env | `crates/slicer-runtime/src/run.rs:3340-3358` (`run_post_process_script` setting `SLIC3R_PP_HOST`, `SLIC3R_PP_OUTPUT_NAME`, `<output>.pp` working copy); `builtins/support_analysis_producer.rs` (auto/manual `support_type` semantics) | Post-process script hook is native-only OS execution (`Command::new`). |
| `slicer-scad` | None / Clean | OpenSCAD adapter (`engine.rs`, `lib.rs`) | No Orca coupling. |
| `slicer-scheduler` | Canonical / Domain Vocabulary | `crates/slicer-scheduler/src/execution_plan.rs:246` (`WALL_GENERATOR_CONFIG_KEY`), `:259` (`SPIRAL_VASE_CONFIG_KEY`), `:284` (`SUPPORT_GENERATOR_CONFIG_KEY`), `:286` (`SUPPORT_FAMILY_CONFIG_KEY`), `:302` (`select_support_family`) | Selector logic currently hardcodes Orca-named keys (`wall_generator`, `spiral_vase`, `support_type`) instead of generic module/claim selection. |
| `slicer-schema` | None / Clean | WIT stage specs (`STAGES`, `VALID_STAGES`, `VALID_CONFIG_TYPES`, `RECOGNIZED_CLAIMS`, `CORE_REGION_SPLIT_PRIORITIES`) | Single comment referencing OrcaSlicer `Print::extruder_count` in `wit/deps/common.wit:183`. |
| `slicer-sdk` | None / Clean (guest cfg issue) | Guest/native SDK views and builders | See §3.1 for `#[cfg(target_arch = "wasm32")]` decoupling. |
| `slicer-wasm-host` | Canonical / Domain Vocabulary | `selection.rs:563,571` (`canonical_support_family`), `support_territory.rs:3` (`support_type`), `marshal/native.rs:1702-1719,1898-1901` (`support_family`/`support_type`) | No Orca GUI wire formatting. |
| `modules/core-modules/*` (24 crates) | Canonical / Domain Vocabulary | Shared key names & defaults (e.g., `wipe-tower/src/lib.rs:139` calling `slicer_ir::parse_orca_point_string`); `classic-perimeters`/`arachne-perimeters`/`traditional-support`/`tree-support`/`seam-placer` match Orca defaults/algorithms | No Orca GUI wire quirks. |

### 1.2 Orca GUI Compatibility Quirks (Isolate to Frontend Compatibility Adapter)

| File & Line | Symbol | Exact Behavior | Why It Is GUI-Compat (Not Core PnP) |
|---|---|---|---|
| `crates/slicer-gcode/src/serialize.rs:200-203` | `serialize_header_block` | Emits `; OrcaSlicer-compatible output generated by Pinch'n'Print` | Required solely to bypass OrcaSlicer's `ConfigBase::load_from_gcode_file` "Unknown producer" gate so `filaments_count` and `T<n>` survive. |
| `crates/slicer-gcode/src/serialize.rs:211-225` | `serialize_header_block` | Emits 1-based `; filament: 1,2,...` (with `"1"` fallback) | Matches OrcaSlicer viewer's `used_filaments[idx] + 1` convention. |
| `crates/slicer-gcode/src/serialize.rs:462-473` | `serialize_config_block` | Synthesizes `; printer_model = Generic PNP Printer` when absent | Prevents OrcaSlicer's `s_IsBBLPrinter` heuristic from assuming Bambu hardware on drag-in. |
| `crates/slicer-gcode/src/serialize.rs:495-507, 931-945` | `ORCA_CONFIG_ALIAS_KEYS` / `config_block_alias_rows` | Maps `("resolution", "resolution")` and `("spiral_mode", "spiral_vase")` into `CONFIG_BLOCK` before raw passthrough | Appendix-only alias projection for OrcaSlicer's `ConfigBase::load_from_gcode_file`. |
| `crates/slicer-gcode/src/serialize.rs:537-542, 655-689, 955-963` | `translate_appendix_enum` / `render_appendix_alias_value` | Translates `wall_sequence` (`InnerOuter`→`"inner wall/outer wall"` etc.), `wall_generator` (`Classic`→`"classic"`, `Arachne`→`"arachne"`), `wall_direction` (`counter_clockwise`→`"ccw"`, `clockwise`→`"cw"`), `seam_position` (`rear`→`"back"`), and bool→enum for `dont_filter_internal_bridges` (`0`/`1`→`"disabled"`/`"nofilter"`) and `enable_extra_bridge_layer` (`0`/`1`→`"disabled"`/`"apply_to_all"`) | Purely OrcaSlicer `ConfigOptionEnum::deserialize` wire-spelling compatibility; PnP modules keep reading internal spellings. |
| `crates/slicer-gcode/src/serialize.rs:589-594, 697-792, 826-912` | `CONFIG_BLOCK_ACCEPTED_TARGET` (`96`), `ORCA_CONFIG_REJECTED_KEYS` (57 keys), `orca_config_key_is_loadable`, `ORCA_CONFIG_PADDING` (53 rows), `config_block_padding_rows` | Pads `; CONFIG_BLOCK_START`…`END` with neutral cosmetic Orca keys until `accepted >= 96` | Works around OrcaSlicer's `ConfigBase::load_from_gcode_file` hard floor of 80 accepted pairs (canonical `80 + 16` margin). |
| `crates/slicer-gcode/src/serialize.rs:914-918` | `SUPPORT_CONFIG_DEFAULTS` | Emits fallback `support_expansion=0`, `support_top_z_distance=0.2`, `support_bottom_z_distance=0.2` when absent | Serializer default padding for serializers constructed without a resolved config. |
| `crates/slicer-gcode/src/serialize.rs:549-571` | `serialize_config_block` list formatting | Numeric lists joined with `,` (`coFloats`), non-numeric lists joined with `;` (`coStrings`), bools as `1`/`0` | OrcaSlicer `ConfigOptionBool` / `ConfigOptionFloats` / `ConfigOptionStrings` serialization rules. |
| `crates/slicer-gcode/src/emit.rs:772-797, 1707` | `orca_type_label` | Maps `ExtrusionRole` variants to Orca's `string_to_role` strings; collapses **all** `ExtrusionRole::Custom(_)` to `";TYPE:Custom"` (dropping the custom ID), `ThinWall`→`Inner wall`, `RaftInfill`→`Support`, `SupportBaseInterface`→`Support interface` | Destroys custom-role identity unless paired with a neutral `Custom:<id>` emitter mode + preview sidecar IR. |

### 1.3 Format Importer Code (Reusable Across All Frontends — Keep Shared)

| File & Line | Symbol(s) | What It Parses | Reuse Status |
|---|---|---|---|
| `crates/slicer-model-io/src/loader.rs:359,378` | `load_model`, `load_model_with_options` | STL, OBJ, 3MF (multi-object, modifiers, negative parts, paint triangles) | **Shared**, but currently `&Path`-only (blocker for `pnp-wasm`; see §3.3). |
| `crates/slicer-model-io/src/loader.rs:1046,1235,1310` | `rebased_extruder` | Converts 1-indexed 3MF `<metadata key="extruder">` values to 0-indexed `ConfigValue::Int` (also `loader.rs:2469,2799` for painted `ToolIndex`) | **Shared 3MF format semantics** (3MF Orca/Bambu archives are 1-based on disk). Only `serialize_header_block`'s `; filament:` output is emitter-side. |
| `crates/slicer-model-io/src/loader.rs:1450` | `read_3mf_project_settings` | `Metadata/project_settings.config` JSON sidecar | **Shared**; needs byte/reader API. |
| `crates/slicer-model-io/src/loader.rs:1499` | `read_3mf_plate_metadata` | Plate metadata from `Metadata/model_settings.config` | **Shared**; needs byte/reader API. |
| `crates/slicer-model-io/src/loader.rs:3603-3708` | `is_project_3mf` | Detects BambuStudio / OrcaSlicer project 3MFs (`Application` starting with `BambuStudio-`/`OrcaSlicer-` or semver-like `OrcaSlicer` tag) so bed-placement skips re-centering projects | **Shared** format behavior. |
| `crates/slicer-model-io/src/loader.rs:2507,2705` | Paint bitstream decoder | Reversed-nibble `TriangleSelector::serialize` paint triangles (MMU/support/seam) | **Shared** format behavior. |
| `crates/slicer-model-io/src/sidecar.rs:1-340` | `parse_3mf_sidecar`, `parse_3mf_sidecar_with_limits`, `ParsedSidecar`, `ObjectSidecarInfo`, `PartSidecarInfo`, `PartSubtype` | `Metadata/model_settings.config` XML (per-object, per-part subtypes, per-plate metadata) | **Already `R: Read + Seek`!** Ready for in-memory `Cursor<&[u8]>` in `pnp-wasm`. |
| `crates/slicer-model-io/src/layer_config_ranges.rs:164` | `read_3mf_layer_config_ranges`, `map_layer_config_ranges`, `RawLayerConfigRange`, `MappedLayerConfigRange` | `Metadata/layer_config_ranges.xml` per-object Z-range overrides | **Shared**; `read_3mf_layer_config_ranges` takes `&Path` and should gain a `Read + Seek` entry point. |
| `crates/slicer-ir/src/resolved_config.rs:1246` | `parse_orca_point_string` | Parses `"250x210"` polygon point strings in 3MF sidecars (also used by `modules/core-modules/wipe-tower/src/lib.rs:139`) | **Shared** format parser. |

---

## 2. Manifest, Host-Key, and Wire-Schema Gap Matrix

### 2.1 Wire Format Today (`CONFIG_SCHEMA_WIRE_VERSION = "1.4.0"`)

Emitted by `build_config_schema_json_with_capabilities()` (`crates/slicer-scheduler/src/manifest.rs:2362-2409`) via `pnp_cli module config-schema`:
- Top-level keys: `schema_version` (`"1.4.0"`), `capabilities: { scad: bool }`, `schema: [{ module: String, fields: [...] }]`, `host: [...]`.
- Per-module field (`schema[].fields[]`): `key`, `type`, `default`, `min`, `max`, `step`, `display`, `description`, `group`, `unit`, `advanced`, `values`, `max_length`, `min_list_length`, `max_list_length`, `tags`, `scope` (hardcoded `"print"` via `module_field_scope()` at `manifest.rs:2235`).
- Per-host field (`host[]`, from `build_host_key_entries()` at `manifest.rs:2257-2320`): `key`, `type`, `default`, `scope`, `display`, `group`, `unit`, `description`, `min`, `max`, `values`, `advanced`.
- Wildcard keys (`<prefix>:*`) are stripped from `schema[].fields[]` (`is_wildcard_config_key()` at `manifest.rs:2419`).

### 2.2 Complete Gap Matrix (Manifest TOML & Host Channels vs Wire `1.4.0`)

Scan across **all 25 module manifests** (24 in `modules/core-modules/`, 1 in `modules/community-modules/dragon-curve/dragon-curve.toml`):

| Field / Section | Present in TOMLs? | Parsed into `LoadedModule` / Struct? | Emitted in `config-schema` `1.4.0`? | Exact Location / Gap |
|---|---|---|---|---|
| `module.id` | 25/25 | Yes (`LoadedModule::id`) | Yes (`schema[].module`) | Emitted only if module has ≥1 non-wildcard config field! Modules with 0 user-facing fields are omitted from `schema[]` (`manifest.rs:2367-2374`). |
| `module.version` | 25/25 | Yes (`LoadedModule::version`) | **No** | Dropped by `build_config_schema_json_with_capabilities`. |
| `module.display-name` | 25/25 | **No** | **No** | Ignored in `ingest_manifest_text` (`manifest.rs:956`). |
| `module.description` | 25/25 | **No** | **No** | Ignored in `ingest_manifest_text`. |
| `module.author` | 25/25 | **No** | **No** | Ignored in `ingest_manifest_text`. |
| `module.license` | 25/25 | **No** | **No** | Ignored in `ingest_manifest_text`. |
| `module.priority` | 0/25 (optional) | Yes (`LoadedModule::priority`, default `0` core / `1000` community) | **No** | Dropped on wire. |
| `stage.id` | 25/25 | Yes (`LoadedModule::stage`) | **No** | Dropped on wire. |
| `ir-access.reads` / `writes` | 25/25 | Yes (`LoadedModule::ir_reads`, `ir_writes`) | **No** | Dropped on wire. |
| `claims.holds` | 25/25 | Yes (`LoadedModule::claims`) | **No** | Dropped on wire. |
| `claims.requires` | 25/25 | Yes (`LoadedModule::requires_claims`) | **No** | Dropped on wire. |
| `compatibility.incompatible-with` | 25/25 | Yes (`LoadedModule::incompatible_with`) | **No** | Dropped on wire. |
| `compatibility.requires` | 25/25 | Yes (`LoadedModule::requires_modules`) | **No** | Dropped on wire. |
| `compatibility.after` / `before` | 0/25 (optional) | Yes (`LoadedModule::after`, `before`) | **No** | Dropped on wire. |
| `compatibility.min-host-version` / `min-ir-schema` / `max-ir-schema` | 25/25 | Yes | **No** | Dropped on wire. |
| `hints.estimated-ms-per-layer` | 25/25 | **No** | **No** | Never read in `ingest_manifest_text`. |
| `hints.layer-parallel-safe` | 25/25 | Yes (`LoadedModule::layer_parallel_safe`) | **No** | Dropped on wire. |
| `provenance` (`External` vs `Integrated`) | Runtime-assigned | Yes (`LoadedModule::provenance`) | **No** | Dropped on wire. |
| `[[pages]]` (`name`, `title`, `entry`) | 0/25 (supported by parser) | Yes (`LoadedModule::pages`, `PluginPageDeclaration` at `manifest.rs:28`) | **No** | Parsed & validated (`parse_and_validate_pages`, `manifest.rs:1330`), dropped on wire. |
| `[[region_split]]` (`semantic`, `priority`, `value_type`) | 3/25 | Yes (`LoadedModule::region_splits`, `RegionSplitDeclaration` at `manifest.rs:60`) | **No** | Dropped on wire. |
| `paint_only` | 0/25 (documented in `fuzzy-skin.toml:51`) | Yes (`LoadedModule::paint_only`) | **No** | Dropped on wire. |
| `[preparation]` (`interface`, `input_reads`, `views`) | 1/25 (`lightning-infill.toml:30`) | Separate parser (`slicer_scheduler::preparation::parse_preparation_declaration`) | **No** | Dropped on wire. |
| `[config.overridable-per-region]` | 2/25 (`dragon-curve.toml:144`, `machine-gcode-emit.toml:246`) | **No** | **No** | Not parsed in `manifest.rs` at all! |
| `[config.overridable-per-layer]` | 2/25 (`dragon-curve.toml:147`, `machine-gcode-emit.toml:249`) | **No** | **No** | Not parsed in `manifest.rs` at all! |
| `config.schema.<k>.selector` | 0/25 (unit-tested in `manifest.rs:2520`) | Yes (`ConfigFieldEntry::selector`, `HostRuntimeKey::selector`) | **No** | Dropped from both `schema[].fields[]` and `host[]` (`manifest.rs:2268, 2380`). |
| `config.schema.<k>.denied_scopes` | 65 fields | Yes (`ConfigFieldEntry::denied_scopes`, `HostConfigKey::denied_scopes`, `HostRuntimeKey::denied_scopes`) | **No** | Dropped from both `schema[].fields[]` and `host[]`. |
| `config.schema.<k>.base_key` | 39 fields | Yes (`ConfigFieldEntry::base_key`) | **No** | Dropped from `schema[].fields[]`. |
| `config.schema.<k>.vector_scope` | 11 fields | Yes (`ConfigFieldEntry::vector_scope`, `HostConfigKey::vector_scope`, `HostRuntimeKey::vector_scope`) | **No** | Marked `#[serde(skip)]` in `config_schema.rs:95`; omitted in `manifest.rs`. |
| `config.schema.<k>.config_block` (`omit_from_config_block`) | 0/25 (on `HostKeyMeta` for `thumbnail_path` & `mmu_segmented_region_*`) | Yes (`ConfigFieldEntry::omit_from_config_block`, `HostKeyMeta::omit_from_config_block`) | **No** | Marked `#[serde(skip)]` in `config_schema.rs:91`; omitted in `manifest.rs`. |
| `config.schema.<k>.ratio_over` | 2 fields (`classic-perimeters.toml:114,119`) | **No** | **No** | Silently ignored by `parse_config_field_entry` (predates/duplicates `base_key`). |
| `config.schema.<k>.required` | 1 field (`wipe-tower.toml:104`) | **No** | **No** | Silently ignored by `parse_config_field_entry`. |
| `config.schema.<k>.scope` | 0/25 | Hardcoded `SCOPE_PRINT` (`manifest.rs:2235`) | Always `"print"` | Modules have no way to declare `filament` or `printer` scope (even `dragon-curve.toml` declares `filament_density`). |
| `internal` flag (e.g. `slice_has_paint`) | 0/25 | **No** | **No** | Open `SchemaBridgeMap` debt — not modeled in `ConfigFieldEntry` or `HostKeyMeta`. |
| `value_labels` (enum human labels) | 0/25 | **No** | **No** | Open `SchemaBridgeMap` debt — only raw `values: Vec<String>` exists. |
| `visible_if` (conditional visibility) | 0/25 | **No** | **No** | Not modeled yet (deferred pending canonical schema grammar). |
| Tab / UI placement hints | 0/25 | **No** | **No** | Only free-form `group` string and `tags: Vec<String>` exist. |
| `host[].step`, `host[].tags`, `host[].max_length`, `host[].min_list_length`, `host[].max_list_length` | Host channels | Not in `HostKeyMeta` (`resolved_config.rs:1740`) | **No** | `host[]` emits a narrower shape than `schema[].fields[]` (missing 5 fields). |

### 2.3 Verification of the Three Historically "Undeclared" Reads

| Key | Ticket / Historical Claim | Verified Ground Truth on Disk |
|---|---|---|
| `support_type` | Listed in `SchemaBridgeMap` ticket 02 as undeclared extensions-map read | **Declared TWICE**: (1) `HOST_RUNTIME_KEYS` at `crates/slicer-ir/src/resolved_config.rs:1957` (`field_type: "string"`, `scope: SCOPE_PRINT`, `default: None`, `meta: HostKeyMeta::NONE`, `selector: false`, `denied_scopes: &[]`), and (2) typed DSL field `plain support_type: SupportType = SupportType::NormalAuto;` at `crates/slicer-ir/src/resolved_config.rs:4177`. Because `build_host_key_entries()` inserts `ResolvedConfig::host_config_keys()` before `HOST_RUNTIME_KEYS` and deduplicates by key name (`seen.insert`), the typed DSL entry shadows the `HOST_RUNTIME_KEYS` entry on the wire. |
| `support_family` | Listed in `SchemaBridgeMap` ticket 02 as undeclared extensions-map read | **Declared** in `HOST_RUNTIME_KEYS` at `crates/slicer-ir/src/resolved_config.rs:1967` (`field_type: "string"`, `scope: SCOPE_PRINT`, `default: None`, `meta: HostKeyMeta::NONE`, `selector: false`, `denied_scopes: &[]`). |
| `infill_shift_step` | Listed in `SchemaBridgeMap` ticket 02 as undeclared module read | **Declared** in `modules/core-modules/rectilinear-infill/rectilinear-infill.toml:46` (`type = "float"`, `default = 0.0`, `display = "Infill Shift Step"`, `group = "Infill"`), read via `config.require_float("infill_shift_step")` in `modules/core-modules/rectilinear-infill/src/lib.rs:174`. |

> **Note on `HOST_RUNTIME_KEYS` total**: There are **58** `HostRuntimeKey` entries in `crates/slicer-ir/src/resolved_config.rs:1849-2595` (including `wall_generator` with `selector: true`, `use_relative_e_distances`, `thumbnail_path`, `support_type`, `support_family`, `printer_model`, `gcode_flavor`, `post_process`, all `belt_*`, all `imex_*`, `*_filament_id`, `nozzle_diameter`, `filament_map`). Only `wall_generator` has `selector: true`, and `selector` is not emitted on `host[]`.

### 2.4 Every Hardcoded Claim / Module Resolution Site

There is **no** generic per-module enable/disable flag and **no** generic per-claim holder selection map anywhere in the scheduler/runtime/host. Every current selection site is hardcoded as follows:

| Crate & Location | Symbol | Hardcoded Mechanism |
|---|---|---|
| `crates/slicer-scheduler/src/validation.rs:11-46, 94-112` | `FILL_CLAIM_IDS`, `FillHolders`, `resolve_held_claims` | Hardcodes the 4 fill claims (`claim:top-fill`, `claim:bottom-fill`, `claim:bridge-fill`, `claim:sparse-fill`) plus special-cased `"claim:raft-fill"`. |
| `crates/slicer-scheduler/src/validation.rs:580-668` | `validate_claim_conflicts` | Hardcodes `FAMILY_SCOPED_SUPPORT_CLAIMS` (`support-generator`, `support-planner`, `support-family:traditional`, `support-family:tree`) and `non_transitionable_claims` (`perimeter-generator`, `seam-placer`, `layer-planner`, `mesh-analyzer`). Exempts `FILL_CLAIM_IDS` and `FAMILY_SCOPED_SUPPORT_CLAIMS` from global conflict checks. |
| `crates/slicer-scheduler/src/execution_plan.rs:246-269, 396-401, 527-545` | `WALL_GENERATOR_CONFIG_KEY`, `SPIRAL_VASE_CONFIG_KEY`, `PERIMETER_GENERATOR_CLAIM`, `CLASSIC_PERIMETERS_MODULE_ID`, `ARACHNE_PERIMETERS_MODULE_ID`, `wall_generator_preferred_module_id` | Hardcodes `perimeter-generator` resolution strictly between `com.core.classic-perimeters` and `com.core.arachne-perimeters` using `wall_generator` (`"arachne"` vs default `"classic"`), forced to classic when `spiral_vase == true`. |
| `crates/slicer-scheduler/src/execution_plan.rs:284-340, 546-565` | `SUPPORT_GENERATOR_CONFIG_KEY`, `SUPPORT_FAMILY_CONFIG_KEY`, `select_support_family`, `module_claims_match_active_region` | Retains all `support-family:*` planners/renderers at load time (`dedup_same_claim_modules_typed`) and routes per active region at dispatch time via `slicer_ir::canonical_support_family(support_type.or(support_family))`. Note: the `_support_type` parameter on `dedup_same_claim_modules*` is retained only for signature compatibility and is unused. |
| `crates/slicer-scheduler/src/execution_plan.rs:566-570` | `dedup_same_claim_modules_typed` | **All other contested `(stage, claim)` pairs**: picks `candidate_ids[0]` (alphabetically first `module.id`) with no config override. |
| `crates/slicer-scheduler/src/execution_plan.rs:82` | `bind_module_config_view` | Hardcodes injecting `support_type` and `support_family` into the read set of any module holding a `support-family:*` claim. |
| `crates/slicer-wasm-host/src/execution_plan_live.rs:489-526` | `load_live_modules_for_plan_manifest_first` | Reads only `WALL_GENERATOR_CONFIG_KEY`, `SPIRAL_VASE_CONFIG_KEY`, `SUPPORT_GENERATOR_CONFIG_KEY`, and `SUPPORT_FAMILY_CONFIG_KEY` to feed `dedup_same_claim_modules_with_typed_wall_generator`. |
| `crates/slicer-wasm-host/src/selection.rs:496, 548-571` | `eligible_carrier_entries` / layer selection | Hardcodes `FILL_CLAIM_IDS` exclusion, `"claim:raft-fill"` check, and `support-family:` prefix matching via `canonical_support_family`. |
| `crates/slicer-wasm-host/src/support_aggregation.rs:296` | `support_aggregation` | Hardcodes `format!("support-family:{}", entry.family_id)` ownership enforcement. |
| `crates/slicer-runtime/src/run.rs:178-206` | `configured_fill_holders` | Hardcodes validating only the 4 `*_fill_holder` fields on `ResolvedConfig` (`top_fill_holder`, `bottom_fill_holder`, `bridge_fill_holder`, `sparse_fill_holder`). |
| `crates/slicer-runtime/src/run.rs:2386-2425` | `run_slice` extension suppression | Suppresses built-in integrated module **only** on exact `module.id` match; does not support user disable toggles or claim-level overrides. |
| `crates/slicer-schema/src/lib.rs:572-586` | `RECOGNIZED_CLAIMS` | Static 8-entry list omitting `support-planner`, `support-family:*`, `claim:*-fill`, `claim:raft-fill`, `claim:ironing`, `claim:authored-coloring` (though `manifest.rs::validate_claim_ids` no longer enforces it). |

---

## 3. Exact `wasm32-unknown-unknown` + `wasm-bindgen-rayon` Blocker Map

### 3.1 `#[cfg(target_arch = "wasm32")]` Guest-Component Overloading Audit

Currently, `target_arch = "wasm32"` is used to mean **"compiled as a Wasmtime WIT guest component"** — which breaks when compiling the **host engine** (`pnp-wasm`) to `wasm32-unknown-unknown`!

| Crate & File | Exact `#[cfg]` Sites | What It Incorrectly Gates on `target_arch = "wasm32"` | Decoupling Action |
|---|---|---|---|
| `crates/slicer-macros/src/lib.rs` | `:426, 448, 450, 482, 487, 527, 532, 539, 544` (`not(wasm32)`) and `:737, 783, 1839, 2035, 2095, 2689, 2770, 2920, 3138, 3373, 4742, 4800, 4860, 4940, 5019, 5086, 5147, 5210` (`wasm32`) | Hides `__slicer_native_entry()` / `__slicer_prepared_native_entry()` on `wasm32` and emits `extern "C"` guest export shims with `#[export_name]` on `wasm32`. | Gate guest shims behind an explicit feature (e.g., `guest-component`) or `target_os = "wasi"`, and emit `__slicer_native_entry()` whenever NOT building a guest component (including `pnp-wasm` on `wasm32-unknown-unknown`). |
| `crates/slicer-sdk/Cargo.toml` | `:19` (`cfg(not(target_arch = "wasm32"))`), `:27` (`cfg(target_arch = "wasm32")`) | Switches dependencies between native host and WIT guest bindings. | Move guest deps behind an explicit `wit-guest` feature (kept off for `pnp-wasm`). |
| `crates/slicer-sdk/src/lib.rs` | `:40` (`#[cfg(not(target_arch = "wasm32"))]`) | Gates `pub mod native;` out on `wasm32`. | Always compile `native` module when building integrated host engine (not `wit-guest`). |
| `crates/slicer-sdk/src/native.rs` | `:7` (`#![cfg(not(target_arch = "wasm32"))]`) | Completely disables `NativeLayerRequest`, `NativePrepassRequest`, `NativePostpassRequest`, `NativeStageEntry`, etc. on `wasm32`. | Replace with `#![cfg(not(feature = "wit-guest"))]` (or equivalent explicit feature). |
| `crates/slicer-sdk/src/host.rs` | `:30, 34, 1040, 1066, 1093, 1129, 1218, 1228` (`wasm32`) and `:1057, 1084, 1101, 1110, 1144, 1155, 1179, 1186, 1199` (`not(wasm32)`) | Stubs out `with_canonical_lightning_widths`, `with_tool_topology`, `ToolTopology`, and host callbacks on `wasm32` assuming WIT guest calls; imports `std::time::Instant` at `:28`. | Decouple guest WIT imports from `target_arch = "wasm32"`; also replace/gate `std::time::Instant` (see §3.3). |
| `crates/slicer-sdk/src/host_batch.rs` | `:145-286, 320` | Routes `offset_polygons_batch`, `clip_polygons_batch`, `simplify_polygon_batch`, `raycast_z_down_batch`, `surface_normal_at_batch` to WIT guest imports on `wasm32`. | Gate WIT forwarding behind `feature = "wit-guest"`; keep direct in-process execution for `pnp-wasm`. |
| `crates/slicer-sdk/src/preparation.rs` | `:289, 303, 493, 700, 718, 741` | Switches preparation APIs between native and guest paths based on `target_arch = "wasm32"`. | Gate on `wit-guest`. |
| `crates/slicer-sdk/src/preparation_visual.rs` | `:3, 80, 90` | Switches `PreparationProjectionOutput::from_host_writer` vs `from_callbacks`. | Gate on `wit-guest`. |
| `crates/slicer-sdk/src/profile.rs` | `:224, 282, 299, 324, 328` | Installs WIT guest profiling sink (`install_guest_sink`, `register_scope`) on `wasm32`. | Gate on `wit-guest`. |
| `crates/slicer-integrated-modules/src/lib.rs` | `:399` (`#[cfg(not(target_arch = "wasm32"))]`) | Gates `prepared_native_entries()` off on `wasm32`. | Gate on `not(feature = "wit-guest")` (or remove arch gate entirely since integrated modules are always native-dispatched in `pnp-wasm`). |
| `crates/slicer-wasm-host/src/marshal/mod.rs` & `native.rs` | `mod.rs:4, 185`; `native.rs:7` (`#![cfg(not(target_arch = "wasm32"))]`) | Disables native marshalling on `wasm32`. | Remove arch gate when moving `marshal/` into the `wasmtime`-free crate. |
| `modules/core-modules/*/Cargo.toml` (all 24 core modules) + `wit-guest/Cargo.toml` | `[target.'cfg(target_arch = "wasm32")'.dependencies]` | Unconditionally pulls guest-only deps (e.g. `wit-bindgen`) whenever compiled for `wasm32` — even when linked as integrated modules into `pnp-wasm`! | Move guest deps to `wit-guest` crate or behind an opt-in Cargo feature (also update scaffolding template in `crates/pnp-cli/src/module_new.rs:206-207`). |
| `modules/core-modules/*/src/**` | Verified **clean** | Zero `#[cfg(target_arch = "wasm32")]` inside module `src/*.rs` (only comments in `*/wit-guest/src/lib.rs`). | No source changes needed in module implementations for the `cfg` split. |

> **Bonus finding**: `crates/slicer-runtime/Cargo.toml:26-44` only enables **18 of 24** `slicer-integrated-modules` features; `classic-perimeters`, `arachne-perimeters`, `tree-support-planner`, `traditional-support-planner`, `wave-overhangs`, and `raft-default` are **not** in that list (and `raft-default` is not in root `Cargo.toml` `[workspace].members`). `pnp-wasm` should explicitly select the full integrated set it wants to bundle.

### 3.2 `slicer-wasm-host` Split Map for `wasmtime`-Free Runtime (ADR-0056 §6)

Every `slicer-wasm-host/src/*.rs` module audited for `wasmtime`/`wasmtime_wasi` dependencies alongside every import from `slicer-runtime/src/` and `pnp-cli/src/`:

#### Group A — Already `wasmtime`-Free (Move to shared host-contract crate, e.g. `slicer-host-core` / `slicer-runtime`)
| `slicer-wasm-host/src/` Module | Imported by `slicer-runtime/src/` | Notes |
|---|---|---|
| `exact_z_query.rs` | `prepass.rs` (`ExactZQueryService`) | Zero `wasmtime`. |
| `finalization_drain.rs` | Internal | Zero `wasmtime`. |
| `marshal/{mod,accumulators,in_,leaf,native,origin,out,prepared,transport}.rs` | `blackboard.rs` (`perimeter_source_projection_is_identity`, `prepare_perimeter_source_regions`, `prepare_slice_regions`) | Zero `wasmtime` (`native.rs:1279` only mentions `wasmtime::Store` in a doc comment). Remove `#![cfg(not(target_arch = "wasm32"))]` on `marshal/native.rs:7` and `mod.rs:4,185`. |
| `pool.rs` | `lib.rs`, `pipeline.rs`, `layer_executor.rs`, `layer_finalization.rs`, `postpass.rs`, `run.rs` (`WasmInstancePool`, `build_wasm_instance_pool`, `InstancePoolError`, `InstancePoolMode`, `WasmArtifactMetadata`, `WasmInstanceLease`) | Zero `wasmtime` — pure pool-size planner/metadata. (Rename or alias for clarity if desired.) |
| `preparation_input.rs`, `preparation_native.rs`, `preparation_projection.rs`, `preparation_store.rs` | Via `preparation.rs` re-exports (`CommittedPreparationInputs`, `CommittedPreparationProjection`, `PreparationInputData`, `PreparationOwner`, `PreparationProjectionRequest`, `PreparationSelectionContext`, `PreparedOwnerStore`, `freeze_native`, `NativePreparationArtifact`, `PreparationFailure`, `FrozenPreparationBinding`) | Zero `wasmtime`. |
| `profiling.rs` | `instrumentation.rs`, `lib.rs`, `postpass.rs`, `preparation_lifecycle.rs`, `profiling_report.rs`, `progress_events.rs`, `progress_instrumentation.rs` (`fold_marks`, `scope_name`, `MarkEdge`, `ProfileMark`, `ScopeTotals`) | Zero `wasmtime` (only doc comments mention `FUEL_BUDGET` / `wasmtime::Store`). |
| `selection.rs` | `blackboard.rs`, `builtins/support_analysis_producer.rs`, `layer_executor.rs`, `prepass.rs` (`LayerSelectionIndex`, `LayerSelectionIndexInput`, `LayerSelectionModuleInput`, `LayerTargetSource`, `ScopedConfigSources`, `STAGES`, `build_layer_selection_index`, `region_map_key_for_sliced_region`) | Zero `wasmtime`. |
| `support_aggregation.rs` | `prepass.rs` (`aggregate_support_plan_irs_degrading_with_attributed_diagnostics`, `SupportPlanProducer`) | Zero `wasmtime`. |
| `support_overlap.rs` | Internal | Zero `wasmtime`. |
| `support_territory.rs` | `builtins/support_analysis_producer.rs` (`SUPPORT_TERRITORY_CLEARANCE_KEY`) | Zero `wasmtime`. |

#### Group B — Mixed (Split `wasmtime` arm behind feature or separate crate)
| `slicer-wasm-host/src/` Module | `wasmtime`-Free Part | `wasmtime`-Only Part |
|---|---|---|
| `execution_plan_live.rs` | `build_live_execution_plan`, manifest loading, registry assembly, claim dedup, DAG sort, native binding creation (`LiveModuleBinding`, `LiveModuleLoadOutput`, `ManifestFirstLiveLoadOutput`, `LiveModuleLoadError`) | `shared_engine(profile)`, `compile_module_component` (`std::fs::read` + `component_cache::cached_component`), `wasm_component: Option<Arc<WasmComponent>>`, `engine: Arc<WasmEngine>` |
| `preparation.rs` | Native preparation types & `freeze_native` | `use wasmtime::component::Component; use wasmtime::{Engine, Store};` (`:12-13`), `freeze_wasm` (`:146`) |
| `binding.rs` | `CompiledModuleLive`, `*StageInput` | Holds `Option<Arc<WasmComponent>>` field |
| `traits.rs` | `FinalizationStageRunner`, `LayerStageRunner`, `PostpassStageRunner`, `PrepassStageRunner` | References `WasmEngine` |
| `batch.rs` | Batched host service helpers (`rayon`) | Check `host.rs` coupling when moving |

#### Group C — Strictly `wasmtime`-Dependent (Stay in `slicer-wasm-host`, excluded from `pnp-wasm`)
- `component_cache.rs` (`wasmtime`, `std::fs`, `std::time::SystemTime`)
- `dispatch.rs` (`wasmtime`, `wasmtime_wasi`, `std::fs`, `rayon`; note `slicer-runtime/src/run.rs:3010` calls `emit_module_log_repeat_summary()`)
- `host.rs` (`wasmtime`, `wasmtime_wasi`, `std::time::Instant`; note `slicer-runtime/src/lib.rs:100` re-exports `HOST_GET_ORDERED_ENTITIES_TOTAL_CALLS`)
- `instance.rs` (`wasmtime`, `wasmtime_wasi`)
- `plugin_pages.rs` (`wasmtime`, `wasmtime_wasi` — only imported by `crates/pnp-cli/src/plugin_cmd.rs:7` via `call_plugin_page_data`, `PLUGIN_PAGE_MAX_REQUEST_BYTES`)
- `preparation_bindings.rs`, `preparation_denied.rs`, `preparation_host.rs`, `preparation_wasm.rs`

#### Direct `slicer-runtime` Cargo Dependencies to Decouple
- `crates/slicer-runtime/Cargo.toml:25`: `slicer-wasm-host = { path = "../slicer-wasm-host" }` → make optional behind a default-on `wasm-plugins` feature (off for `pnp-wasm`).
- `crates/slicer-runtime/Cargo.toml:63`: `wasmtime = { workspace = true }` is only under `[dev-dependencies]` (line 61), not `[dependencies]`. Runtime's production `wasmtime` link comes exclusively through `slicer-wasm-host`.

### 3.3 Complete Native / OS / C++ Blocker Table (Integrated Graph)

| Blocker | Crate / File / Line | Severity for `pnp-wasm` | Remediation Path |
|---|---|---|---|
| **`wasmtime` 47 + `wasmtime-wasi` 47** | `crates/slicer-wasm-host/Cargo.toml:18-19`; linked unconditionally via `crates/slicer-runtime/Cargo.toml:25` | **Hard compile blocker** | ADR-0056 §6 split (§3.2); gate `slicer-wasm-host` behind optional feature off for `pnp-wasm`. |
| **`slicer-helpers` → `meshopt` (C++ FFI) + `truck-stepio`/`truck-meshalgo`** | `crates/slicer-helpers/Cargo.toml:12-14`; pulled by `crates/slicer-gcode/Cargo.toml:9` **solely** for `drop_short_segments_mm` & `simplify_polyline_mm` (`crates/slicer-gcode/src/emit.rs:2961`), and by `crates/slicer-runtime/Cargo.toml:23` | **Hard compile blocker** | Move pure-Rust `drop_short_segments_mm` and `simplify_polyline_mm` out of `slicer-helpers` (e.g. into `slicer-ir` or `slicer-core`), drop `slicer-helpers` from `slicer-gcode` and make it optional in `slicer-runtime`. (`slicer-model-io` does **not** depend on `slicer-helpers`; only a comment at `loader.rs:4081` mentions it.) |
| **`slicer-model-io` `&Path`-only public APIs** | `loader.rs:359` (`load_model`), `:378` (`load_model_with_options`), `:1450` (`read_3mf_project_settings`), `:1499` (`read_3mf_plate_metadata`); `layer_config_ranges.rs:164` (`read_3mf_layer_config_ranges`) | **Functional blocker** (browser has in-memory bytes, no FS) | Add byte-slice / `Read + Seek` entry points alongside `&Path` wrappers. (`sidecar.rs:68` `parse_3mf_sidecar` and `writer.rs:42,170` `write_3mf`/`write_obj` already accept generic `Read+Seek`/`Write`!) |
| **`std::fs` in runtime & scheduler** | `crates/slicer-runtime/src/run.rs:1531, 1563, 1757, 2152, 3274, 3281, 3298, 3308`; `pipeline.rs:794, 806, 857` (`PNP_DUMP_PREPASS_IR`); `report/collector.rs:270, 272`; `slicer-scheduler/src/manifest.rs` (disk scan / `verify_bundle_audit`); `slicer-scheduler/src/module_search_path.rs:99` | **Runtime panic on `wasm32`** | `pnp-wasm` uses integrated modules only (`load_modules_from_roots_with_integrated(&[], &integrated_regs)`) and skips disk-based `post_process` / `PNP_DUMP_PREPASS_IR` / HTML report file write; gate FS calls behind `cfg(not(target_arch = "wasm32"))` or abstract I/O. |
| **`std::time::Instant::now()` / `SystemTime::now()`** | `slicer-runtime/src/run.rs:2110, 2590`; `progress_instrumentation.rs:102, 161, 196, 236, 361`; `preparation_lifecycle.rs:629, 1180`; `profiling_report.rs:483`; `report/collector.rs:138-139`; `slicer-sdk/src/host.rs:28`; (`slicer-core` `mesh_analysis.rs:692` and `overhang_annotation.rs:1552` are inside `#[test]` only) | **Runtime panic on `wasm32-unknown-unknown`** (unsupported std time!) | Replace with a thin clock shim (`web-time` or `#[cfg(target_arch = "wasm32")]` fallback using `performance.now()` / JS `Date.now()` or zero/monotonic counter). |
| **`std::process::Command`** | `crates/slicer-runtime/src/run.rs:3334, 3345` (`run_post_process_script`) | **Runtime panic / unsupported on `wasm32`** | Gate shell post-process script execution behind `cfg(not(target_arch = "wasm32"))`; return explicit unsupported error in `pnp-wasm` if `post_process` is set. |
| **`std::thread`** | `slicer-scad/src/engine.rs:355` (`std::thread::Builder::new().stack_size(...).spawn`); `slicer-runtime/src/run.rs:1389` (`available_parallelism`); `slicer-runtime/src/report/collector.rs:171` (`current().name()`/`.id()`); `slicer-runtime/src/preparation_lifecycle.rs:1040,1085,1099` (`ThreadId`); `pnp-cli/src/main.rs:824` (CLI stdin EOF cancel thread, not in `pnp-wasm`); (`slicer-sdk/src/host.rs:1307` and `progress_instrumentation.rs:508` are in tests) | **Hard blocker for `slicer-scad` on `wasm32`**; `available_parallelism` returns `Err`/1 safely without threads | In `slicer-scad/src/engine.rs`, call `evaluate_on_worker` inline (or via Web Worker) on `wasm32` (since browser `std::thread::spawn` panics or needs custom atomics wiring). Verify `report/collector.rs` and `preparation_lifecycle.rs` under `atomics` (with `wasm-bindgen-rayon`, `ThreadId` works). |
| **`directories = "6"`** | `crates/slicer-scheduler/Cargo.toml:16` (`module_search_path.rs:104`); unused in `crates/slicer-runtime/Cargo.toml:58` | **Transitive target risk / dead dep** | Remove unused `directories` from `slicer-runtime/Cargo.toml`; make `module_search_path` native-only (or optional) in `slicer-scheduler`. |
| **`uuid` v4 (`getrandom`)** | `crates/slicer-model-io/Cargo.toml:18` (`uuid = { version = "1", features = ["v4", "v5"] }`) | **Unnecessary `getrandom` compile blocker on `wasm32`** | `loader.rs:284,4913,5423,5470` **only** calls `Uuid::new_v5` (SHA-1 deterministic, no RNG!). Drop the unused `"v4"` feature (no `getrandom` JS backend needed!). |
| **`boostvoronoi = "0.12"` (`slicer-core/host-algos`)** | `crates/slicer-core/Cargo.toml:9,36` (`host-algos = ["dep:rayon", "dep:boostvoronoi"]`); enabled by `slicer-runtime/Cargo.toml:21` and `slicer-wasm-host/Cargo.toml:25` | **Needs `wasm32` compile/test verification** (`voronoi.rs:10` comment states `boostvoronoi` is not `wasm32`-safe) | Audit/verify `boostvoronoi 0.12` on `wasm32-unknown-unknown`, or split `host-algos` into `parallel` (`rayon`) and `voronoi` (`boostvoronoi`) so `pnp-wasm` can check/fix `boostvoronoi` cleanly. Note `medial_axis.rs`, `voronoi.rs`, `paint_segmentation/voronoi_graph.rs` all depend on it. |
| **`slicer-scad` / `vendor/openrscad`** | `crates/slicer-scad/src/engine.rs:355` (thread spawn); `vendor/openrscad/crates/openrscad-geom/Cargo.toml:12-24` (uses pure-Rust `manifold-rust = "0.13.1"` on `wasm32`, C++ `manifold-csg` is **already** gated `cfg(not(target_arch = "wasm32"))`!); `vendor/openrscad/crates/openrscad-eval/Cargo.toml:14-24` (`ttf-parser`, native-only mmap+fontconfig) | **Low–Medium** (mostly `engine.rs` thread + `std::fs` checks) | Already architected for `wasm32` in `openrscad-geom` & `openrscad-eval`! Only `slicer-scad/src/engine.rs`'s worker thread spawn (and any `std::fs` / font fallback paths inside `openrscad-eval`) need handling for the optional `scad` feature in `pnp-wasm`. |
| **`mimalloc` / `ctrlc` / `env_logger`** | `crates/pnp-cli/Cargo.toml` only | **None for `pnp-wasm`** | CLI binary deps only; `pnp-wasm` will not depend on `pnp-cli`. |
| **`wasm-bindgen-rayon` (nightly + atomics + `build-std`)** | `rust-toolchain.toml` pins stable `channel = "1.96.0"` with `targets = ["wasm32-unknown-unknown"]` (and `xtask/src/rustc_driver.rs` locks exact compiler identity for `--accelerated` builds) | **Build / toolchain constraint** | `wasm-bindgen-rayon` requires **nightly Rust**, `RUSTFLAGS="-C target-feature=+atomics,+bulk-memory,+mutable-globals"`, and `-Z build-std=panic_abort,std` (plus COOP/COEP headers for `SharedArrayBuffer` in browsers). Do **not** replace the workspace stable `rust-toolchain.toml`; run `pnp-wasm` builds with an explicit nightly toolchain (e.g. `cargo +nightly-... build ... --target wasm32-unknown-unknown`). |
