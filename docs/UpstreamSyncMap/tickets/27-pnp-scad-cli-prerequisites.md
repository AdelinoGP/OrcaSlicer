---
title: PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner
status: open
type: implementation
assignee: ""
blocked-by: [24]
---

# PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner

## Question

Implement the `pinch_n_print_cli` backend prerequisites (`S1`–`S5`) specified in
[assets/24/pnp-scad-prerequisites.md](../assets/24/pnp-scad-prerequisites.md), wire `pnp-cli/scad`
bundling + third-party license staging into `xmake`, and add the fork's shared `PnpBackend`
capability probe and `PnpScadRunner` subprocess service with Catch2 coverage.

Graduated from [ticket 24](24-pnp-openscad-in-design-tab.md#resolution). This is fork-native work
and rides in **PR G** (first half; unblocked immediately, can run in parallel with tickets
21 → 22 → 23 → 20).

## Scope

### 1. Backend (`pinch_n_print_cli/` submodule)
- **S1 (`xtask dist`):** Add `--scad` / feature support to `xtask/src/dist.rs` (and
  `dist/editions.toml` / `xtask/src/editions.rs` if needed) so `cargo xtask dist --edition <ed>
  --scad` builds `pnp-cli` with `--features scad` alongside any `integrated-*` module features,
  without breaking non-SCAD Ubuntu CI runs.
- **S2 (`module config-schema`):** Emit additive `"capabilities": { "scad": bool }` in
  `pnp_cli module config-schema` and bump its minor `schema_version` (`1.x` → `1.(x+1).0`).
- **S3 (`slicer-scad` + `pnp_cli scad inspect`):** Add `slicer_scad::inspect_parameters`
  wrapping `openrscad_syntax::customizer::extract` cross-checked against top-level
  `openrscad_syntax::parse` `Stmt::Assign` spans + `ScadLimits`, and expose
  `pnp_cli scad inspect --input <path|-> [--label <name>]` (single JSON document to stdout,
  `schema_version: "1.0.0"`).
- **S4 (`pnp_cli scad eval`):** Add `pnp_cli scad eval --input <path|-> --output <path>
  [--output-format stl|obj|3mf] [--label <name>] [--scad-param NAME=EXPR]...
  [--scad-extrude-height MM]` emitting a single structured JSON document to stdout with `ok`,
  mesh counts, provenance, `error`, and full `diagnostics[]` with byte `span`s. No partial output
  file on failure.
- **S5 (Fixtures & Rust tests):** Commit the four fixtures (`parametric_box.scad`,
  `flat_badge_2d.scad`, `syntax_error.scad`, `external_include.scad`) and Rust tests covering
  SCAD-on and SCAD-off builds.

### 2. Fork build, staging, and shared C++ runner (`Orca(pnp_gui)`)
- **Submodule bump + `xmake`:**
  - Bump `pinch_n_print_cli` submodule commit (its own commit, followed by `xmake pnp`).
  - Add `option("pnp_scad")` (default `true` when `slic3r_cad` is enabled) in `xmake.lua`, forward
    `--scad` in `xmake/modules/pnp/stage.lua`, and encode the SCAD flag in `.pnp-stamp` so
    toggling `--pnp_scad` triggers restaging.
  - Stage `licenses/OpenRSCAD-LICENSE-APACHE.txt`, `licenses/OpenRSCAD-LICENSE-MIT.txt`,
    `licenses/Manifold-LICENSE.txt`, and `licenses/LiberationFonts-OFL.txt` in
    `xmake/modules/pnp/layout.lua` across all four layouts when `pnp_bundle_cli` + `pnp_scad` are
    enabled.
- **`PnpBackend` capability probe (`src/slic3r/GUI/PnpBackend.*`):**
  - Parse `capabilities.scad` from `module config-schema` JSON (default `false` when absent) and
    expose `PnpBackend::scad_available() const`.
- **`PnpScadRunner` (`src/slic3r/GUI/PnpScadRunner.{hpp,cpp}` or `libslic3r`-clean helper + GUI wrapper):**
  - Shared client for both Design tab / MCP and Prepare tab (ticket 28):
    - `inspect(source_or_path, label, cancel_token, timeout_ms = 30000)` → parsed parameter schema + diagnostics.
    - `evaluate(source_or_path, label, params, extrude_height, output_mesh_path, cancel_token, timeout_ms = 30000)` → structured result, diagnostics with spans, and temp-file cleanup.
  - Pipes inline source over stdin (`--input -`), checks `schema_version` major == `1`, and
    **terminates the child process tree** cleanly on user cancellation or wall-clock timeout
    (default 30 s).
- **Tests (`tests/pnp/` / `pnp_runtime_tests`):**
  - Catch2 cases against the staged `pnp_cli.exe` and the four S5 fixtures: `scad_available()`,
    `inspect` (groups/controls/hidden/nested-ignored), `eval` with parameter overrides, 2D
    `SCAD_NEEDS_EXTRUSION` + extrude height, syntax error spans, `DenyAllResolver` refusal, and
    timeout/cancel termination.

## Verification

- `cargo test -p slicer-scad --features openrscad` and `cargo test -p pnp-cli --features scad scad`
  (plus feature-off check) green.
- `xmake pnp` stages `pnp_cli.exe` with `capabilities.scad == true` (`pnp_cli.exe module config-schema`).
- `xmake build -j2 OrcaSlicer_app_gui` and `xmake test` (all 7 suites green, including new
  `PnpScadRunner` tests).
- `xmake package` stages the portable tree with all 4 SCAD license notices under `licenses/`.
- Record shipped binary size delta (`pnp_cli.exe` before vs after `pnp-cli/scad`).
- No GUI walkthrough required yet (no user-facing UI lands in this ticket; ticket 28 owns the
  Design/Prepare/MCP GUI walkthrough).
