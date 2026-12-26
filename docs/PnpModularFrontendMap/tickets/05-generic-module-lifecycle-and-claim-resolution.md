---
title: Generic module enable-disable and role-claim holder resolution
status: open
type: grilling
assignee:
blocked-by: [01, 04]
---

## Question

How should `slicer-scheduler`, `slicer-runtime`, and `slicer-frontend` support generic per-module enable/disable and generic per-claim holder selection — replacing today's hardcoded `*_fill_holder` / `wall_generator` / alphabetical-first dedup rules — so any frontend can dynamically configure core and community modules (such as `com.example.dragon-curve` or optional post-process modules)?

Grounded by [Backend coupling, schema metadata, and wasm32 blocker audit](01-backend-coupling-and-wasm32-audit.md) and [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), settle and build:

- **Generic module enable/disable semantics**: Define how a request or config disables or enables optional/community/post-process modules by `module.id`, what happens if a disabled module is required by an active claim or IR dependency (fail-closed validation error vs. fallback), and whether disabled modules still appear in the **Module Catalog** with their enabled state.
- **Generic Role Claim resolution**: Define the canonical config/request shape for selecting a holder for any contested `claim:*` (global and per-region where supported), how legacy selectors (`sparse_fill_holder`, `top_fill_holder`, `bottom_fill_holder`, `bridge_fill_holder`, `wall_generator`, `support_type`/`support_family`) coexist or delegate cleanly without breaking existing presets/tests, and how `claim:authored-coloring` grants work cleanly with community infill modules.
- **Catalog advertisement of selectable roles**: Ensure the **Module Catalog** emitted by `slicer-frontend` clearly advertises which **Role Claims** are user-selectable, which modules compete for each claim, and which modules are toggleable, so frontends need zero hardcoded holder tables (`PATTERN_ROWS` etc.).

Deliverable: Generic module enable/disable and claim-holder selection implemented in `slicer-scheduler`/`slicer-runtime`/`slicer-frontend`/`pnp_cli`, verified with unit + e2e slice tests (including selecting a community module like `dragon-curve` and toggling optional modules).
