---
title: Orca live plugin lifecycle, all pipeline stages, and unsealed config registry
status: closed
type: grilling
assignee: gemini-helium + user (HITL grilling)
blocked-by: [02, 04, 05]
---

## Question

How should `Orca(pnp_gui)` lift the V1 `GCodePostProcess`-only plugin restriction, probe installed **Plugin Bundles** at startup and runtime, and support live module install/uninstall/enable/disable/claim-selection **without requiring an app restart**?

Grounded by [Orca PnP gap, live-reload, override, and libvgcode audit](02-orca-pnp-gap-and-surface-inventory.md), [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), and [Generic module enable-disable and role-claim holder resolution](05-generic-module-lifecycle-and-claim-resolution.md), settle and build:

- **All valid pipeline stages + backend-owned catalog**: Lift `UpstreamSyncMap` ticket 11's `GCodePostProcess`-only limit so users can install and run any valid PnP pipeline-stage Wasm **Plugin Bundle** (such as `com.example.dragon-curve` infill, perimeter, support, or post-process modules). Pass `pnp_active_installed_plugin_dirs()` into `PnpBackend::probe()`, `PnpSupportPreview`, and `PnpSlicingProcess`, and replace `PnpPluginManager.cpp`'s hardcoded stage allowlist and hand-rolled TOML parser with the backend's **Module Catalog** / validation responses (keeping `.pnp-audit.json` SHA-256 enforcement intact).
- **Unsealed append-only `print_config_def` & live preset/UI reload**:
  - Replace the startup-only seal in `PnpConfigKeyRegistry.cpp` with an append-only registration strategy that preserves existing `by_serialization_key_ordinal` indices and `s_pnp_enum_maps` pointer lifetimes (safe for undo/redo snapshots).
  - Un-cache `Preset::printer_options()`, backfill newly registered keys into live `PresetBundle`/`PresetCollection` presets (migrating matching entries out of `pnp_unknown_config` carriers on install, and preserving removed-module keys back into carriers on disable/uninstall), update `PnpKeyUniverse`, refresh tab amber tints, and rebuild affected settings tabs live.
- **Module & Claim Management UI**: Upgrade `PnpPluginDialog` (or a unified Module & Plugin Manager UI) to display both **Integrated Modules** and external **Plugin Bundles** from the **Module Catalog**, with per-module enable/disable toggles, per-**Role Claim** holder selectors, install/uninstall, and immediate live schema/UI refresh.

Deliverable: Commits in `Orca(pnp_gui)` + Catch2 tests (`pnp_config_translator`, `pnp_runtime`, `pnp_plugins`) verifying append-only live registration, preset carrier migration on module toggle, and installing/enabling a non-postprocess community module (e.g., `dragon-curve`) end-to-end without restart.

## Resolution (HITL Grilling, 2026-12-26)

1. **Append-only UI-thread reload**: Replace the startup-only seal in `PnpConfigKeyRegistry.cpp` with append-only registration on the UI thread (never erasing keys, re-typing keys, or freeing `s_pnp_enum_maps`, preserving `cereal` undo/redo ordinals and raw enum pointers); un-memoize `Preset::printer_options()`; backfill newly discovered keys into live presets and migrate matching entries out of `pnp_unknown_config` carriers.
2. **Live disable/uninstall preservation**: When a module is disabled or uninstalled mid-session, mark its keys inactive in `PnpKeyUniverse` (hiding them from active UI tabs immediately on rebuild), keep their `ConfigOptionDef` slots alive for undo/redo safety, and snapshot user-edited values into `pnp_unknown_config` carriers so re-enabling restores them losslessly.
3. **Audit 02 fixes bundled**: Fix `Tab.cpp:3275`'s inverted degraded-branch guard, pass `pnp_active_installed_plugin_dirs()` into `PnpBackend::run_probe()` and `PnpSupportPreview`, and replace `PnpPluginManager.cpp`'s hand-rolled TOML parser with the backend `Module Catalog` (keeping `.pnp-audit.json` SHA-256 verification).
4. **Unified Module & Plugin Manager**: Upgrade `PnpPluginDialog` into a unified Module & Plugin Manager with two sections — **Installed Modules & Plugins** (integrated + external, with enable/disable toggles, install/uninstall, `[[pages]]` launcher) and **Role Claim Holders** (driven by the backend `claims[]` catalog) — triggering live schema & tab reload on Apply.
