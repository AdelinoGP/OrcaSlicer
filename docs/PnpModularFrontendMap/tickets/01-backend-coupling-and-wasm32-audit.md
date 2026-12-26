---
title: Backend coupling, schema metadata, and wasm32 blocker audit
status: closed
type: research
assignee: gemini-helium
blocked-by: []
---

## Resolution

Completed 2026-12-25. Full symbol-grounded audit written to [assets/01-backend-coupling-and-wasm32-audit.md](../assets/01-backend-coupling-and-wasm32-audit.md):
- Classified Orca coupling across all 16 crates (`slicer-gcode` holds almost all Orca GUI compat quirks; `slicer-model-io` holds shared format importers).
- Audited all 25 module manifests & host channels (`support_type`, `support_family`, `infill_shift_step` are now declared on disk; mapped every dropped catalog/schema field and hardcoded claim resolution site).
- Mapped `wasm32` + `wasm-bindgen-rayon` blockers (22/36 `slicer-wasm-host` files already `wasmtime`-free; `slicer-helpers` C++ FFI pulled by `slicer-gcode` for 2 pure-Rust helpers; `slicer-model-io` `&Path`-only; `slicer-scad` OS thread; nightly toolchain needed for atomics/`build-std`).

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
