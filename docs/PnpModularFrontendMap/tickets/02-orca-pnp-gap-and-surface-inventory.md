---
title: Orca PnP gap, live-reload, override, and libvgcode audit
status: closed
type: research
assignee: gemini-helium
blocked-by: []
---

## Resolution

Completed 2026-12-25. Full C++ touchpoint and invariant audit written to [assets/02-orca-pnp-gap-and-surface-inventory.md](../assets/02-orca-pnp-gap-and-surface-inventory.md):
- Documented `Tab.cpp:3275` inverted degraded-branch bug, `TIER_A_KEYS`/`PATTERN_ROWS`/`internal_solid_infill_pattern` yellow-tint bug, and `PnpPluginManager.cpp` stage allowlist (all 17 stages already allowed) + limited TOML parser.
- Established append-only UI-thread invariant for `print_config_def`/`s_pnp_enum_maps` and surfaced `Preset::printer_options()` function-local static cache blocker.
- Mapped `TabFilament`/`TabPrinter` + `TabPrintObject`/`Part`/`Layer` + `SettingsFactory` + `PnpModelExport` gaps, `PnpBackend::run_probe()` / `PnpSupportPreview` missing plugin dirs, `PnpPluginPageDialog` read-only bridge, and every fixed 20-entry `ExtrusionRole` / `libvgcode` array.

## Question

What are the exact C++ touchpoints, invariants, and hardcoded PnP assumptions inside `Orca(pnp_gui)` that constrain live plugin/module reload, multi-scope and per-object/modifier/layer overrides, schema-driven tab placement, bidirectional plugin pages, and dynamic G-code custom roles/overlays?

Produce a single grounded research asset (`assets/02-orca-pnp-gap-and-surface-inventory.md`) covering five areas with exact file paths, line ranges, and invariants:

1. **Hardcoded PnP assumptions & remaining `SchemaBridgeMap` debt**:
   - Complete inventory of `TIER_A_KEYS`, `UNDECLARED_LIVE_KEYS`, `PNP_LEGACY_ALIASES`, `pnp_host_injected_skip_keys`, `PATTERN_ROWS`/`SPARSE_PATTERNS`/`SOLID_PATTERNS`, every curated Tier-B row in `PnpConfigTranslator.cpp`, `PnpPluginManager.cpp`'s hardcoded stage allowlist + hand-rolled TOML parser, and the `Tab.cpp:3275` degraded-branch bug.
2. **Startup seal & live reload blast radius**:
   - Trace every reader/holder of `print_config_def`, `by_serialization_key_ordinal`, `s_pnp_enum_maps`, `Preset::*_options()` (including cached function-local statics), `PresetBundle` / `PresetCollection`, undo/redo snapshots, `PnpKeyUniverse`, and `TabPrint`/`TabFilament`/`TabPrinter` page rebuild lifecycles when modules are installed, uninstalled, enabled, or disabled at runtime.
3. **Scoped tabs & Object / Modifier / Layer-range override seams**:
   - Trace `TabPrint`, `TabFilament`, `TabPrinter`, `TabPrintModel`, `TabPrintObject`, `TabPrintPart`, `TabPrintLayer`, `SettingsFactory`, `GUI_ObjectList`, `ModelConfig`, and `PnpModelExport` (`Metadata/model_settings.config`, `layer_config_ranges.xml`) to identify every static key filter and config-translation gap blocking dynamic PnP keys from participating in Filament/Printer tabs and per-object/modifier/layer overrides.
4. **Plugin host & `wxWebView` bidirectional page seam**:
   - Trace `PnpPluginManager`, `PnpPluginDialog`, `PnpPluginPageDialog`, `PnpBackend::probe()`, `PnpSlicingProcess`, and `PnpSupportPreview` to map what must change to include installed plugins in startup/live probes, lift the V1 `GCodePostProcess`-only restriction, and add schema-validated config patch callbacks alongside `window.pnpPlugin.pageData`.
5. **G-code custom roles, 3D overlays, `visual-debug`, and `slicer-report` UI touchpoints**:
   - Trace every fixed `ExtrusionRole` / `EGCodeExtrusionRole` array and assertion across `ExtrusionEntity`, `GCodeProcessor`, `LibVGCodeWrapper`, `src/libvgcode/`, and `GCodeViewer`, plus existing GL overlay (`PnpSupportPreview`, ADR-0002) and WebView/dialog surfaces suitable for `visual-debug` and HTML `slicer-report`.

Deliverable: `docs/PnpModularFrontendMap/assets/02-orca-pnp-gap-and-surface-inventory.md`. No code changes.
