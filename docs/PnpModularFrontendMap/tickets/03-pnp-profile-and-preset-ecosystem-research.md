---
title: Profile, preset inheritance, and 3MF config ecosystem survey
status: open
type: research
assignee:
blocked-by: []
---

## Question

How do OrcaSlicer's profile inheritance hierarchy, multi-extruder/tool arrays, and 3MF config sidecars map onto Pinch 'n Print's config scopes, and what must a frontend-neutral PnP **Profile** format & Orca importer support so both `Orca(pnp_gui)` and `pnp-web` can resolve presets without losing fidelity?

Produce a single grounded research asset (`assets/03-pnp-profile-and-preset-ecosystem.md`) covering:

1. **Orca profile catalog & inheritance semantics (`resources/profiles/`, `src/libslic3r/Preset*.cpp`)**:
   - Document the JSON schema for vendor bundles, `machine_model`, `machine` (printer), `filament`, and `process` (print) profiles — specifically `inherits`, `from`, `instantiation`, `compatible_printers` / `compatible_printers_condition`, `setting_id`, array-valued per-extruder/per-filament keys, and default fallback chains.
2. **3MF project & override sidecars (`src/libslic3r/Format/bbs_3mf.cpp`, `pinch_n_print_cli/crates/slicer-model-io/`)**:
   - Document how `Metadata/project_settings.config`, `Metadata/model_settings.config`, and `Metadata/layer_config_ranges.xml` layer onto base profiles, including where 1-based vs. 0-based tool/extruder indexing and `pnp_unknown_config` preservation occur.
3. **PnP `ResolvedConfig` & multi-tool config model (`pinch_n_print_cli/crates/slicer-config/`, `slicer-ir/src/resolved_config.rs`)**:
   - Document how PnP currently merges base config, per-tool/per-extruder two-tier settings, per-object/modifier deltas, and layer-range overrides, and identify any gaps between Orca's 3-preset split (printer/filament/process) and PnP's `scope` annotations (`print`, `filament`, `printer`).
4. **Minimal starter profile corpus for `pnp-web`**:
   - Identify what minimal set of generic/reference printer, filament, and process profiles (or imported Orca profiles) `pnp-web` needs out of the box to slice real models cleanly without shipping Orca's entire vendor tree.

Deliverable: `docs/PnpModularFrontendMap/assets/03-pnp-profile-and-preset-ecosystem.md`. No code changes.
