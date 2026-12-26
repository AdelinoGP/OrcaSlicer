---
title: Orca live plugin lifecycle, all pipeline stages, and unsealed config registry
status: open
type: grilling
assignee:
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
