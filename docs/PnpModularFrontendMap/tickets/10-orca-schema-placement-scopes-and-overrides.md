---
title: Orca schema-driven placement, scopes, object-modifier overrides, and SchemaBridgeMap cleanup
status: closed
type: grilling
assignee: gemini-helium + user (HITL grilling)
blocked-by: [02, 04, 06, 09]
---

## Question

How should `Orca(pnp_gui)` route **Canonical Schema** keys across Print/Filament/Printer tabs, native Orca tabs vs. module sections, and Object/Modifier/Layer-range override tabs — while retiring the remaining hardcoded tables and `SchemaBridgeMap` tech debt?

Grounded by [Orca PnP gap, live-reload, override, and libvgcode audit](02-orca-pnp-gap-and-surface-inventory.md), [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), [Orca compatibility adapter separation and dual-layer preview contract](06-orca-adapter-separation-and-dual-preview-contract.md), and [Orca live plugin lifecycle, all pipeline stages, and unsealed config registry](09-orca-live-plugin-lifecycle-and-unsealed-registry.md), settle and build:

- **Schema-driven placement & multi-scope tabs**:
  - Route `filament`-scoped and `printer`-scoped PnP keys to generated/placed sections on `TabFilament` and `TabPrinter` (not Print-only).
  - Honor schema placement hints so a module's optgroup/fields can integrate cleanly into native Orca tabs (e.g., Quality, Strength, Speed, Support) OR dedicated module sections, keeping zero fork edits when new modules ship.
  - Honor wire `value_labels` (proper dropdown labels instead of raw identifiers), `internal = true` (deleting `pnp_host_injected_skip_keys()`), and initial conditional visibility hooks where declared.
- **Object, Modifier-Volume, and Layer-Range overrides for PnP keys**:
  - Extend `TabPrintObject`, `TabPrintPart`, `TabPrintLayer`, `SettingsFactory`, and `GUI_ObjectList` using the schema's override-granularity metadata so eligible dynamic PnP keys participate in per-object, modifier-volume, and height-range settings.
  - Ensure `PnpModelExport` translates/validates per-object, per-part, and layer-range `ModelConfig` deltas cleanly through the Orca adapter/translator rather than exporting untranslated raw overrides.
- **Retire `SchemaBridgeMap` debt & adapter cleanup**:
  - Delete `UNDECLARED_LIVE_KEYS`, `pnp_host_injected_skip_keys`, and hardcoded `PATTERN_ROWS`/`SPARSE_PATTERNS`/`SOLID_PATTERNS` (deriving pattern/holder support dynamically from the **Module Catalog**'s **Role Claims**).
  - Align `PnpConfigTranslator` cleanly with the Orca **Frontend Compatibility Adapter** from [Orca compatibility adapter separation and dual-layer preview contract](06-orca-adapter-separation-and-dual-preview-contract.md).
  - Fix the inverted `pnp_config_keys_sealed()` degraded-branch bug at `Tab.cpp:3275`, and surface surviving orphan preserved keys with per-store purge on the **live** page (closing `SchemaBridgeMap` ticket 12's open question).

Deliverable: Commits in `Orca(pnp_gui)` + targeted Catch2 tests (including `[live-schema]` gate updates) covering multi-scope tabs, schema placement, per-object/modifier/layer PnP overrides, claim-derived dropdowns, and live-page orphan purge.

## Resolution (HITL Grilling, 2026-12-26)

1. **Hybrid schema-driven placement**: Honor `ui_placement.tab` by placing a labeled `<Module Name>` optgroup at the bottom of matching native Orca tabs (`quality`, `strength`, `speed`, `support`, `multimaterial`, `others`, `filament`, `printer`) with zero fork edits per new module; fall back to the dedicated `PnP Modules` page on the matching scope tab (`TabPrint`/`TabFilament`/`TabPrinter`) when unspecified.
2. **Full Object / Modifier / Layer-Range overrides**: Relax static `PrintObjectConfig`/`PrintRegionConfig` key filters in `TabPrintObject`, `TabPrintPart`, `TabPrintLayer`, and `SettingsFactory` to admit registered dynamic PnP keys matching `overridable_per_object` / `overridable_per_region` / `overridable_per_layer`, and translate/schema-guard `model_settings.config` and `layer_config_ranges.xml` in `PnpModelExport`.
3. **Complete retirement of `SchemaBridgeMap` tables**: Delete `PATTERN_ROWS`, `UNDECLARED_LIVE_KEYS`, and `pnp_host_injected_skip_keys` completely — derive pattern/holder support and yellow unsupported tints dynamically from the backend `claims[]` catalog (fixing `internal_solid_infill_pattern` automatically) and honor `internal: true` + `value_labels` + `visible_if` from `config-schema` `1.5.0`.
4. **Live-page orphan purge**: Render an expandable "Preserved Unknown Keys" section at the bottom of the live `PnP Modules` page (hidden when empty) with per-store (`Print`/`Filament`/`Printer`/`Object`) Purge buttons.
