---
title: Frontend-neutral PnP profile engine and Orca profile importer
status: closed
type: grilling
assignee: gemini-helium + user (HITL grilling)
blocked-by: [03, 04]
---

## Question

What is the frontend-neutral PnP **Profile** format, inheritance resolver, and Orca profile importer inside `pinch_n_print_cli`, and how does `slicer-frontend` expose profile listing, resolution, diffing, and import so both `Orca(pnp_gui)` (preserving 100% backward compatibility with existing presets/3MFs) and `pnp-web` share one authoritative config-resolution story?

Grounded by [Profile, preset inheritance, and 3MF config ecosystem survey](03-pnp-profile-and-preset-ecosystem-research.md) and [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), settle and build:

- **PnP Profile format & inheritance semantics**: Define the canonical JSON/TOML schema for `printer`, `filament`, and `process` profiles (including `inherits` chains, compatibility predicates, per-tool/per-extruder arrays, and preservation of unknown/module-scoped keys when a module is absent).
- **Resolution & layering order**: Pin the deterministic merge precedence across printer → filament(s) → process → per-object → modifier volume → layer-range overrides, matching `slicer-config` / `ResolvedConfig` without Orca-specific hacks.
- **Orca profile importer**: Build an in-memory importer (in the Orca compatibility/format layer) that converts Orca vendor/user `machine`/`filament`/`process` JSON profiles (resolving Orca `inherits` chains and array quirks) into resolved PnP **Profiles** — usable from `pnp_cli` and `pnp-wasm` alike.
- **Minimal starter profile bundle**: Package a small, self-contained set of generic reference PnP profiles (printer + PLA/PETG/ABS filaments + standard quality process) embeddable by `pnp-web` out of the box.

Deliverable: PnP profile engine, Orca profile importer, starter profile bundle, and `slicer-frontend` profile endpoints in `pinch_n_print_cli` with round-trip & inheritance test coverage.

## Resolution (HITL Grilling, 2026-12-26)

1. **Canonical JSON format (`.pnp-profile.json`, `schema_version: "1.0.0"`)**: Native frontend-neutral profiles use JSON (`kind: "printer" | "filament" | "process"`, optional `inherits`, `compatible_printers` / `compatible_filaments` predicates, typed `settings` map), aligning directly with `slicer-frontend` RPC and Orca JSON with zero extra parser dependencies.
2. **Single-parent `inherits` + deterministic layering**: Resolve single-parent `inherits` chains (cycle-checked, max depth 16) per kind, then layer strictly in order: `registry defaults → printer → filament(s) [per-tool] → process → project/request → per-object → modifier volume → layer-range` (matching `slicer-config` / `ResolvedConfig`).
3. **Preserve absent-module / unknown keys**: Unknown or absent-module keys are preserved verbatim on round-trip with a non-fatal diagnostic warning and ignored during slicing unless strict validation is requested.
4. **Embedded starter corpus + in-memory Orca importer**: Embed the compact 16-profile (<35 KB) generic starter corpus behind an optional Cargo feature (`starter-profiles`, default-on in `pnp-wasm`), paired with an in-memory Orca JSON profile importer (`import_orca_profile(&[u8])`) usable from both `pnp_cli` and `pnp-wasm`.
