---
labels: [wayfinder:map]
title: First-grade modular PnP support and frontend-agnostic backend seam
---

# First-grade modular PnP support and frontend-agnostic backend seam

## Destination

Pinch 'n Print becomes cleanly **frontend-agnostic** (supporting multiple modular frontends — both desktop subprocess and multi-threaded in-browser WebAssembly), while `Orca(pnp_gui)` gains **full first-grade support** for modular PnP features — **built, not just planned**. Four things are true when this map is done:

1. **Transport-agnostic backend seam (`slicer-frontend`)**: `pinch_n_print_cli` exposes a single versioned, in-memory JSON request/response/event facade owning the **Canonical Schema** (keeping existing FFF key names stable), the **Module Catalog**, generic per-module enable/disable and **Role Claim** holder selection, a frontend-neutral **Profile** engine with Orca importer, and dual-layer custom extrusion-role + preview/overlay metadata. Shared **Format Importers** (Orca/Bambu 3MF) stay shared; Orca GUI quirks live in an isolated **Frontend Compatibility Adapter** outside core PnP crates. `pnp_cli` and `pnp-wasm` are thin **Transport Adapters** over the same contract.
2. **Multi-threaded `wasm32` integrated engine (`pnp-wasm`)**: `pinch_n_print_cli`'s integrated edition compiles cleanly to `wasm32-unknown-unknown` with `SharedArrayBuffer` + `wasm-bindgen-rayon`, integrated modules only, optional `scad` feature, with `wasmtime`/C++/OS blockers severed and guest-component `cfg` decoupled from `target_arch = "wasm32"`.
3. **First-grade modular PnP support in `Orca(pnp_gui)`**: Any valid pipeline-stage **Plugin Bundle** (e.g. `dragon-curve` infill, perimeters, supports, post-process) can be installed, toggled, and configured with **live schema & UI reload without restart** (installed plugins included in probe, unsealed append-only `print_config_def`); Print/Filament/Printer and Object/Modifier/Layer-range PnP overrides work; schema placement hints place settings into native Orca tabs or dedicated module sections (retiring remaining `SchemaBridgeMap` debt); sandboxed HTML `[[pages]]` support schema-validated config patches; custom module extrusion roles/colors and 3D overlays render in `GCodeViewer`/`libvgcode`; and `visual-debug` + `slicer-report`/diagnostics are surfaced natively.
4. **Proving-ground web slicer vertical slice (`D:\slicerProject\pnp-web`)**: A new sibling repository consuming multi-threaded `pnp-wasm` in a COOP/COEP Web Worker — loading STL/3MF in memory, rendering dynamic schema-driven settings, module/claim picker, and PnP profile selector, slicing with live progress/cancel, displaying a 3D toolpath & custom-role preview, and exporting G-code — proving zero Orca coupling and handing off remaining full web-slicer features to a dedicated sibling Wayfinder map in `pnp-web`.

## Notes

- **Domain & repos in play**: C++17/wxWidgets desktop frontend (`Orca(pnp_gui)`, this repo), Rust modular slicer backend (`pinch_n_print_cli/` submodule), and a new sibling web frontend repository (`D:\slicerProject\pnp-web`, bootstrapped during this map). Glossary lives in [GLOSSARY.md](../../GLOSSARY.md) and [pinch_n_print_cli/GLOSSARY.md](../../pinch_n_print_cli/GLOSSARY.md).
- **This map executes.** Overrides wayfinder's plan-only default: tickets decide *and* build, following [SchemaBridgeMap](../SchemaBridgeMap/map.md) discipline — clean commits per ticket across the relevant repo(s), compile verified per ticket, targeted automated tests (`xmake test`, `cargo test`, `wasm32` build/test, browser smoke) where behavior changes.
- **Successor context**: Builds directly on [BootstrapMap](../BootstrapMap/map.md), [SchemaBridgeMap](../SchemaBridgeMap/map.md), and [UpstreamSyncMap](../UpstreamSyncMap/map.md) (notably tickets `11-plugin-host` and `12-pnp-prerequisites`). Absorbs the open config-bridge debt left in `SchemaBridgeMap` (`UNDECLARED_LIVE_KEYS`, `internal` flag for `slice_has_paint`, enum `value_labels`, claim-derived pattern dropdowns, live-page orphan purge).
- **Skills**: HITL `grilling` tickets consult `grilling` and `domain-modeling`; `prototype` tickets consult `prototype`; `research` tickets consult `research`.
- **Tracker**: Local markdown. Tickets live in [tickets/](tickets/) (`NN-<slug>.md`); frontmatter `status/type/assignee/blocked-by` is authoritative. Claim = set `assignee`. Frontier = open, unassigned, all `blocked-by` closed. Research outputs live in [assets/](assets/).

### Locked by grilling (2026-12-11)

- **Shared Transport-Agnostic Facade**: Introduce `slicer-frontend` (in-memory bytes/streams + versioned JSON request/response/event contract) wrapped thinly by both `pnp_cli` (subprocess CLI/JSONL) and `pnp-wasm` (`wasm-bindgen`).
- **Canonical Vocabulary & Adapter Boundary**: PnP owns the **Canonical Schema**, preserving existing FFF key names for compatibility. Shared **Format Importers** (including Orca/Bambu 3MF archives) remain reusable across all frontends, while Orca GUI quirks (Tier-B unit/enum remaps, `>= 80` G-code config-block padding, `printer_model` spoofing, `s_IsBBLPrinter` workarounds) move into an isolated **Frontend Compatibility Adapter** outside core PnP crates.
- **Wire Versioning Policy**: Maintain additive `1.x` compatibility on existing `pnp_cli` commands while introducing the versioned `slicer-frontend` contract (and/or `config-schema` 2.0) cleanly, cutting `Orca(pnp_gui)` over once ready.
- **Dynamic Pipeline Control**: Expose the full **Module Catalog** on the wire (`id`, `version`, `stage`, `claims`, `requires_claims`, `provenance`, `pages`, `region_splits`, `paint_only`, display metadata) and add generic per-module enable/disable plus generic per-claim holder selection in `slicer-scheduler`/`slicer-runtime`.
- **All Pipeline Stages for External Plugins**: Lift `UpstreamSyncMap` ticket 11's V1 `GCodePostProcess`-only restriction so any valid PnP pipeline-stage Wasm **Plugin Bundle** (e.g., `dragon-curve` infill, perimeters, supports, post-process) can be installed, toggled, configured, and reloaded live.
- **Rich Declarative UI + Bidirectional Sandboxed Pages**: Schema carries tab placement hints, conditional visibility (`visible_if`), enum `value_labels`, `internal` flags, and override granularity (`print`/`filament`/`printer` + `object`/`region`/`layer`). Sandboxed HTML `[[pages]]` (`wxWebView` in Orca, `<iframe>` contract for web) support both `pageData` reads and schema-validated config patches back to the frontend.
- **Dual-Layer Preview & Custom Roles**: Standard G-code preserves `Custom:<id>` role names (with optional Orca-compat emitter profile for Orca header quirks) PLUS a frontend-neutral preview/overlay sidecar/IR so both `Orca(pnp_gui)` (`libvgcode` dynamic roles + GL overlays) and `pnp-web` render custom roles and 3D overlays richly.
- **Frontend-Neutral Profiles**: `pinch_n_print_cli` introduces a frontend-neutral **Profile** format and inheritance resolver with an Orca profile importer/compat layer so existing Orca profiles and 3MFs stay 100% compatible while `pnp-web` can import them or use native PnP profiles.
- **Multi-Threaded `wasm32` from Day One**: `pnp-wasm` targets `wasm32-unknown-unknown` with `SharedArrayBuffer` + `wasm-bindgen-rayon`, integrated modules only (no browser-side Wasm-in-Wasm plugin loading), optional `scad` feature.
- **Web Slicer Location & Handoff Boundary**: `D:\slicerProject\pnp-web` is a new sibling repo. This map delivers the proving-ground vertical slice (COOP/COEP multi-threaded Web Worker, in-memory STL/3MF load, schema-driven settings + module/claim picker + PnP profile selector, live progress/cancel, 3D toolpath & custom-role preview, G-code export) and hands off remaining full web-slicer features to a sibling Wayfinder map inside `pnp-web`.

### Standing facts (verified 2026-12-11)

- **`pinch_n_print_cli` wire state**: `config-schema` is at `"1.4.0"` (`capabilities.scad`, `schema[].{module, fields}`, `host[]`); progress events are at `"1.5.0"`; `support-preview` is at `"1.2.0"`; `visual-debug` is at `"1.4.0"`; `scad` is at `"1.0.0"`. `config-schema` currently omits module `version`, `stage`, `claims`, `requires_claims`, `pages`, `provenance`, `region_splits`, `paint_only`, `display-name`/`description`/`author`/`license`, `denied_scopes`, `overridable-per-region`/`overridable-per-layer`, `internal`, and `value_labels`.
- **Module selection today**: Only `FILL_CLAIM_IDS` (`top/bottom/bridge/sparse_fill_holder`) are selectable by config; perimeters are hardcoded to `wall_generator`; supports dispatch by `support_family`/`support_type`; all other contested claims pick the alphabetically first `module.id`. No generic module enable/disable exists.
- **`wasm32` conflation & blockers**: `#[cfg(target_arch = "wasm32")]` is currently overloaded across `slicer-macros`, `slicer-sdk`, and `slicer-integrated-modules` to mean "WASM guest component". `slicer-runtime` unconditionally links `slicer-wasm-host` (`wasmtime` 47, ADR-0056 §6 unimplemented), `slicer-gcode` pulls `slicer-helpers` (`meshopt` C++ FFI) for two pure-Rust polyline functions, `slicer-model-io` only exposes `&Path` APIs, `slicer-scad` spawns an OS worker thread in `engine.rs`, and multiple crates call `std::time::Instant::now()` / `std::fs` / `std::process`.
- **`Orca(pnp_gui)` gaps**: `PnpBackend::probe()` and `PnpSupportPreview` do not pass `pnp_active_installed_plugin_dirs()`, so installed plugins' config keys never register. `print_config_def` is one-shot sealed at startup; `TabPrint` renders Print-scoped PnP keys only (and `Tab.cpp:3275` has an inverted `pnp_config_keys_sealed()` degraded-branch check); `TabPrintObject`/`TabPrintPart`/`TabPrintLayer` filter against static `PrintObjectConfig`/`PrintRegionConfig` subclasses, stripping all dynamic PnP keys; `GCodeProcessor`/`libvgcode` hardcode a 20-entry `ExtrusionRole` enum (`std::array<..., 20>`).

## Decisions so far

<!-- one line per closed ticket: [title](tickets/NN-slug.md) — gist -->

## Not yet specified

- **Schema `visible_if` expression grammar and cross-module visibility dependencies.** Needs the canonical schema metadata design from `slicer-frontend` before specifying expression syntax, cycle rules, and fallback behavior for unknown predicates.
- **Value-semantics audit of the 86 mismatched identity rows (inherited from `SchemaBridgeMap`).** Once Orca GUI quirks are isolated into the Orca compatibility adapter, walk the remaining identity-matched keys whose Orca and PnP types, units, or ranges disagree and decide which need adapter rules vs. PnP-side normalization.
- **`pnp-web` sandboxed `<iframe>` plugin-page bridge.** Mirroring Orca's bidirectional `wxWebView` `[[pages]]` bridge inside `pnp-web` depends on both the bidirectional page contract and `pnp-web`'s bootstrapped architecture.
- **`pnp-wasm` memory ceiling, streaming I/O, and non-COOP/COEP fallback UX.** Multi-threaded `SharedArrayBuffer` requires COOP/COEP headers and faces browser WASM linear-memory ceilings on large meshes; exact fallback or warning UX and streaming chunking depend on measuring the real `pnp-wasm` build.
- **Third-party community module distribution and packaging.** Beyond local directory install and `.pnp-audit.json` SHA-256 verification (e.g., archive bundles, signing, remote catalog/registry).
- **Cross-repo CI & automated verification matrix.** Coordinating `Orca(pnp_gui)` (`xmake test` + `[live-schema]`), `pinch_n_print_cli` (native + `wasm32` build/contract tests), and `pnp-web` (headless browser COOP/COEP smoke tests).
- **Unrelated `SchemaBridgeMap` geometry/slicing residuals.** Non-prismatic modifiers fanning tree planner ids, foreign support territory plate-vs-object scope, and dual internal-bridge owners remain outside this map unless exposed directly by modular override testing.

## Out of scope

- **In-process C-ABI / FFI shared library (`libpnp`)** — ruled out at charting. The multi-frontend boundary is the transport-agnostic `slicer-frontend` JSON/in-memory contract over `pnp_cli` and `pnp-wasm`.
- **Browser-side dynamic loading of external `.wasm` user plugins** — ruled out at charting. `pnp-wasm` runs **Integrated Modules** only in this map (no Wasm-in-Wasm host shim in the browser).
- **Full standalone web slicer features past the proving-ground vertical slice** — plate arrangement, transform/paint/support gizmos, full preset library CRUD, and an interactive browser SCAD editor are explicitly graduated to a sibling Wayfinder map inside `D:\slicerProject\pnp-web` once the vertical slice lands.
