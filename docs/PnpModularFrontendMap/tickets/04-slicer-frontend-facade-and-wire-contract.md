---
title: Transport-agnostic slicer-frontend facade and wire contract
status: closed
type: grilling
assignee: gemini-helium + user (HITL grilling)
blocked-by: [01]
---

## Question

How should `pinch_n_print_cli` structure a shared, transport-agnostic **Frontend Facade** crate (`slicer-frontend`) and versioned JSON request/response/event contract so both `pnp_cli` (subprocess CLI/JSONL) and `pnp-wasm` (`wasm-bindgen`) expose identical capabilities with zero duplicated glue?

Grounded by [Backend coupling, schema metadata, and wasm32 blocker audit](01-backend-coupling-and-wasm32-audit.md), settle and build:

- **Crate boundary & in-memory I/O surface**: Define the core `slicer-frontend` session/request/response/event types operating on in-memory bytes and event sinks (no mandatory `std::fs` paths or `std::process`), covering: capability/catalog inspection, config validation & resolution, slicing with progress/cancel, support-preview, visual-debug, diagnostics/report, plugin `page-data`, and optional mesh/SCAD operations.
- **Full Module Catalog & rich Canonical Schema contract**: Extend the wire contract (while keeping additive `1.x` compatibility on existing `pnp_cli` commands) so every discovered module reports `id`, `version`, `stage`, `provenance`, `claims`, `requires_claims`, `pages`, `region_splits`, `paint_only`, and display metadata (`display_name`, `description`, `author`, `license`), and every config field reports `scope`, override granularity (`overridable_per_object` / `region` / `layer`), `internal` (eliminating `pnp_host_injected_skip_keys`), `value_labels` for enums, UI placement hints, and a placeholder/hook for `visible_if`.
- **Close undeclared live keys**: Declare `support_type`, `support_family`, and `infill_shift_step` through PnP's schema channels so frontends never need an `UNDECLARED_LIVE_KEYS` list.
- **Wire versioning & `pnp_cli` transport**: Define the `slicer-frontend` wire version and wire `pnp_cli` as a thin **Transport Adapter** over `slicer-frontend` while preserving existing `1.x` `pnp_cli` subcommands for backward compatibility during cutover.

Deliverable: `slicer-frontend` crate implemented and wired under `pnp_cli` in `pinch_n_print_cli`, with contract unit tests pinning schema/catalog serialization and additive `1.x` compatibility.

## Resolution (HITL Grilling, 2026-12-25)

1. **In-memory core + `native` feature**: `slicer-frontend` core operates purely on in-memory bytes (`&[u8]` models), typed JSON Request/Response structs, `FnMut(FrontendEvent)` sink, and `AtomicBool` cancel token — zero `std::fs` or `std::process` in core. An optional `native` feature adds filesystem/plugin-dir convenience wrappers for `pnp_cli`.
2. **Dual versioning (additive `1.5.0` + RPC `1.0.0`)**: Bump `pnp_cli module config-schema` additively to `"1.5.0"` (keeping `schema[]` + `host[]` + `capabilities` backward-compatible for `Orca(pnp_gui)`, adding `modules[]` full catalog + optional field metadata), AND introduce a versioned `slicer-frontend` JSON RPC envelope `"1.0.0"` shared by `pnp_cli` and `pnp-wasm`.
3. **Audit 01 cleanup included**: Deduplicate `support_type` (remove shadowing between `HOST_RUNTIME_KEYS` and typed `ResolvedConfig`), add `internal: bool` on schema fields (marking `slice_has_paint`), wire all 24 integrated-module features in `slicer-runtime` (including `raft-default` in workspace members), and parse/validate `ratio_over` & `required` cleanly in manifest parsing.
4. **Typed `ui_placement` + declarative `visible_if`**: Ship typed `ui_placement` (`tab`, optional `section`/`group`, `order`) AND structured declarative `visible_if` JSON predicates (`eq`/`ne`/`in`/`truthy` + `all`/`any`, unknown predicates safely defaulting to visible).
