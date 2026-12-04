---
title: PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner
status: closed
type: implementation
assignee: "antigravity"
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

## Answer (2026-12-04)

Implemented all backend prerequisites (`S1`–`S5` from
[assets/24/pnp-scad-prerequisites.md](../assets/24/pnp-scad-prerequisites.md)), `xmake` SCAD
staging and third-party license bundling, `PnpBackend::scad_available()`, and the shared wx-free
`PnpScadRunner` subprocess client with Catch2 coverage.

### Commits

- **Backend (`pinch_n_print_cli`, `795f58e0`, submodule bump `db52ea1f21`, staged via `xmake pnp`):**
  - **S1 (`xtask/src/dist.rs`, `xtask/src/main.rs`):** Added `--scad` / `--no-scad` and repeatable
    `--extra-feature <NAME>` to `cargo xtask dist`, validated against `crates/pnp-cli/Cargo.toml`
    (rejecting unknown features, `integrated-*` features, and `TEST_SUPPORT_FEATURE`). Bare
    `cargo xtask dist` stays SCAD-off so Ubuntu CI `dist-editions` remains green.
  - **MSVC linker fix (`Cargo.toml`):** Omitted wasmtime's unused `profiling` (VTune / `ittapi-sys`)
    feature from `[workspace.dependencies] wasmtime` to prevent MSVC `LNK2005` symbol collisions
    against `manifold-csg-sys` (oneTBB's `itt_notify.obj`) when `pnp-cli/scad` links alongside
    `wasmtime`.
  - **S2 (`crates/slicer-scheduler/src/manifest.rs`, `crates/pnp-cli/src/main.rs`):** Bumped
    `CONFIG_SCHEMA_WIRE_VERSION` from `"1.3.0"` → `"1.4.0"`, added `ConfigSchemaCapabilities` /
    `build_config_schema_json_with_capabilities`, and emitted `"capabilities": { "scad": bool }`
    reflecting `cfg!(feature = "scad")`.
  - **S3 (`crates/slicer-scad/src/{lib,engine}.rs`, `crates/slicer-model-io/src/lib.rs`, `crates/pnp-cli/src/scad_cmd.rs`):**
    Added adapter-owned `ScadInspection` / `ScadParamSpec` / `ScadParamValue` / `ScadParamControl`
    types and `slicer_scad::inspect_parameters`, masking non-`Stmt::Assign` top-level AST spans and
    multi-line block comments before running `openrscad_syntax::customizer::extract` so assignments
    inside `module`/`if`/`for`/block bodies never leak into Customizer parameters. Exposed
    `pnp_cli scad inspect --input <path|-> [--label <name>]` (single JSON document to stdout,
    `schema_version: "1.0.0"`, both feature-on and feature-off).
  - **S4 (`crates/slicer-model-io/src/loader.rs`, `crates/pnp-cli/src/scad_cmd.rs`):** Added
    `pnp_cli scad eval --input <path|-> --output <path> [--output-format stl|obj|3mf] [--label <name>] [--scad-param NAME=EXPR]... [--scad-extrude-height MM]`
    using `slicer_scad::evaluate` + `assemble_scad_mesh_ir` + atomic temp-file mesh writes (never
    leaving partial output on error), preserving full `diagnostics[]` with byte `span`s on stdout.
  - **S5 (`crates/pnp-cli/tests/fixtures/scad/`, `crates/pnp-cli/tests/scad_cli_subcommands.rs`):**
    Committed `parametric_box.scad`, `flat_badge_2d.scad`, `syntax_error.scad`, and
    `external_include.scad` plus ungated integration tests covering both feature-on and feature-off
    builds.
- **Fork (`Orca(pnp_gui)`, `31d13586d2`):**
  - Added `option("pnp_scad")` (default `true`, active when `slic3r_cad` is enabled) in `xmake.lua`,
    forwarded `--scad` in `xmake/modules/pnp/stage.lua`, and encoded `scad=0|1` into `.pnp-stamp`
    so toggling `--pnp_scad` triggers automatic restaging.
  - Added `installer/licenses/Manifold-LICENSE.txt` and staged all 4 SCAD license notices
    (`OpenRSCAD-LICENSE-APACHE.txt`, `OpenRSCAD-LICENSE-MIT.txt`, `Manifold-LICENSE.txt`,
    `LiberationFonts-OFL.txt`) alongside `SLVS.txt` under `licenses/` across all 4 layouts in
    `xmake/modules/pnp/layout.lua`.
  - Extended `PnpBackend` (`src/slic3r/GUI/PnpBackend.{hpp,cpp}`) to parse `capabilities.scad`
    during startup probe and expose `PnpBackend::scad_available() const`.
  - Added wx-free `PnpScadRunner` (`src/slic3r/GUI/PnpScadRunner.{hpp,cpp}`) with stdin piping,
    major-version (`1`) verification, atomic output staging, and Win32 per-invocation Job Object /
    POSIX process-group tree termination on cancellation or wall-clock timeout (default 30 s).
  - Added `tests/pnp/test_pnp_scad_runner.cpp` to `pnp_runtime_tests` (`108` assertions in `5` test
    cases against the staged `pnp_cli.exe` and the four S5 fixtures, including timeout & cancel
    process-tree kill tests).

### Verification

- **Rust:**
  - `cargo test -p xtask dist::` — 13/13 passed.
  - `cargo test -p slicer-scheduler --lib build_config_schema_json` — 5/5 passed.
  - `cargo test -p slicer-scad --no-default-features` & `cargo test -p slicer-scad --features openrscad` — all unit, contract, process-limit, and doc tests passed.
  - `cargo test -p pnp-cli --features scad scad` — 21/21 passed (6 placement + 1 feature contract + 4 subcommands + 10 `scad_cli_ingest`).
  - `cargo test -p pnp-cli --no-default-features --test scad_cli_subcommands --test scad_cli_feature_contract` — 3/3 passed (`capabilities.scad == false`, structured `SCAD_SUPPORT_DISABLED` JSON).
  - `cargo clippy` (`--all-targets -- -D warnings`) clean in both feature-off and SCAD-on states; `cargo tree -p pnp-cli` default graph confirmed free of `slicer-scad`/`openrscad`/`manifold`.
- **Staging & binary size delta:**
  - `xmake pnp` staged `pnp_cli.exe` with `.pnp-stamp` = `795f58e0d3f84dda83892b1b11cd7895343766d2 scad=1`, `schema_version: "1.4.0"`, `capabilities.scad: true`.
  - Shipped `pnp_cli.exe` size: **54,248,960 bytes** (51.74 MiB, before) → **62,294,528 bytes** (59.41 MiB, after `pnp-cli/scad`) — delta **+8,045,568 bytes (+7.67 MiB)**.
- **Fork build, tests & packaging:**
  - `xmake build -j2 OrcaSlicer_app_gui` green (bundled SCAD-enabled `pnp_cli.exe`).
  - `xmake test` — **7/7 suites passed** (`pnp_runtime_tests` includes `108` new `[scad]` assertions in `5` cases).
  - `xmake package` staged `build/package/OrcaSlicer_2.5.0-pnp_windows_x64/` with `capabilities.scad=True` and all 5 third-party notices in `licenses/` (`LiberationFonts-OFL.txt`, `Manifold-LICENSE.txt`, `OpenRSCAD-LICENSE-APACHE.txt`, `OpenRSCAD-LICENSE-MIT.txt`, `SLVS.txt`).
- **Unblocks:** [OpenSCAD in the Design tab, Prepare import, and Windows McpControl](28-design-tab-openscad-and-windows-mcp.md) (now on the frontier; both blockers 20 and 27 are closed).
