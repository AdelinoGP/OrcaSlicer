---
title: Backend coupling, schema metadata, and wasm32 blocker audit
status: open
type: research
assignee:
blocked-by: []
---

## Question

What is the exact symbol-level inventory inside `pinch_n_print_cli` required to design the transport-agnostic `slicer-frontend` facade, separate Orca GUI quirks from shared format importers, and compile the integrated edition to multi-threaded `wasm32-unknown-unknown`?

Produce a single grounded research asset (`assets/01-backend-coupling-and-wasm32-audit.md`) covering three areas with exact file paths, crate boundaries, and symbol names:

1. **Orca coupling classification across every crate**:
   - Distinguish **Format Importer** code (Orca/Bambu 3MF archive parsing, paint triangles, `model_settings.config`, `layer_config_ranges.xml` — reusable by all frontends) from **Orca GUI Compatibility** quirks (`slicer-gcode` `; OrcaSlicer-compatible` preamble, `orca_type_label` collapsing `Custom(_)`, `>= 80` config-block padding, `printer_model` spoofing, 1-indexed extruder rebasing where GUI-specific, `ORCA_CONFIG_ALIAS_KEYS`, `translate_appendix_enum`, etc.).
2. **Manifest, host-key, and wire-schema gap matrix**:
   - Enumerate every field parsed or present in module TOMLs (`modules/core-modules/*`, `modules/community-modules/*`) and host config channels that `config-schema` (`1.4.0`) currently drops or lacks (`version`, `stage`, `claims`, `requires_claims`, `pages`, `provenance`, `region_splits`, `paint_only`, `display-name`/`description`/`author`/`license`, `selector`, `denied_scopes`, `overridable-per-region`/`overridable-per-layer`, `internal`, `value_labels`, `visible_if`, placement hints, plus the three undeclared reads `support_type`, `support_family`, `infill_shift_step`).
   - Document every current hardcoded claim/module resolution site in `slicer-scheduler`, `slicer-wasm-host`, and `slicer-runtime`.
3. **Exact `wasm32-unknown-unknown` + `wasm-bindgen-rayon` blocker map**:
   - Audit every `#[cfg(target_arch = "wasm32")]` guest-component assumption in `slicer-macros`, `slicer-sdk`, `slicer-integrated-modules`, and `modules/core-modules/*`.
   - Map every symbol that `slicer-runtime` imports from `slicer-wasm-host` so the `wasmtime`-free split (ADR-0056 §6) has an exact crate-move plan.
   - List every native/OS/C++ blocker across the integrated dependency graph (`slicer-helpers`/`meshopt`, `std::fs`, `std::time::Instant`/`SystemTime`, `std::process`, `std::thread`, `directories`, `uuid` v4 `getrandom`, `boostvoronoi` on `wasm32`, `slicer-scad` worker thread, and `wasm-bindgen-rayon` nightly/atomics requirements).

Deliverable: `docs/PnpModularFrontendMap/assets/01-backend-coupling-and-wasm32-audit.md`. No code changes.
