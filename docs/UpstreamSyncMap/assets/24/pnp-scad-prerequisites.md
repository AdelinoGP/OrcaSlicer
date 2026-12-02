---
labels: [wayfinder:asset]
title: PNP prerequisites — OpenSCAD in Design tab, Prepare import, and MCP
---

# PNP prerequisites for OpenSCAD integration

Source: [ticket 24](../../tickets/24-pnp-openscad-in-design-tab.md). Decided 2026-12-01 in a
grilling session. This file specifies the backend (`pinch_n_print_cli`) work and wire contracts
that [ticket 27](../../tickets/27-pnp-scad-cli-prerequisites.md) implements; it carries no code of
its own.

The rule this asset enforces (mirroring [ticket 12](../12/pnp-prerequisites.md) and
[map rule 10](../../map.md#standing-rules-decided-2026-11-25-grilling)): **the Design-tab /
Prepare-tab / MCP OpenSCAD UI ([ticket 28](../../tickets/28-design-tab-openscad-and-windows-mcp.md))
does not merge until every prerequisite below passes its acceptance slice and `pnp_cli` is staged
with `pnp-cli/scad` enabled.**

## Decisions

| Id | Decision | Consequence |
|---|---|---|
| S1 | **Enable `pnp-cli/scad` by default in `xtask dist` / `xmake` when `slic3r_cad` is on**, via a generic feature/SCAD knob (not a separate `*-scad` edition). | Standard Windows builds always ship with working SCAD out of the box; no split edition matrix. Shipped trees carry OpenRSCAD (Apache-2.0/MIT), Manifold (Apache-2.0), and Liberation Fonts (SIL OFL 1.1) license notices in `licenses/`. |
| S2 | **Advertise SCAD support in `module config-schema`** (`"capabilities": {"scad": bool}`). | `PnpBackend::probe()` learns SCAD availability during the existing startup handshake with zero extra process spawn, including for user-overridden `pnp_cli` paths. Minor version bump on `1.x`. |
| S3 | **Add `pnp_cli scad inspect`** (`--input <path|->`, JSON to stdout, `schema_version: "1.0.0"`). | Wraps OpenRSCAD's already-vendored `customizer::extract` cross-checked against top-level `openrscad_syntax::parse` `Stmt::Assign` spans + `max_source_bytes`. Zero new crates or OpenRSCAD patches. |
| S4 | **Add `pnp_cli scad eval`** (`--input <path|-> --output <mesh> [--output-format stl|obj|3mf] [--scad-param NAME=EXPR]... [--scad-extrude-height MM]`, single JSON document to stdout, `schema_version: "1.0.0"`). | Preserves structured `ScadError` + full `diagnostics[]` with byte `span`s (`{start, end}`) and accepts inline scripts over stdin (`-`), eliminating plain-text stderr scraping and temp-file script writes. |
| S5 | **Keep `DenyAllResolver` + `ScadLimits`; supervise wall-clock deadline externally.** | Single self-contained script only in v1 (`include`/`use`/`import`/`surface` remain hard-refused). Because `evaluation_steps` does not bound synchronous C++ Manifold CSG, the fork's `PnpScadRunner` enforces a cancelable 30 s process timeout. |

## Measured facts (verified 2026-12-01)

All paths below are under `pinch_n_print_cli/` unless noted:

- **Feature chain:** `pnp-cli/scad` (`crates/pnp-cli/Cargo.toml:32`) → `slicer-model-io/scad`
  (`crates/slicer-model-io/Cargo.toml:33`) → `slicer-scad/openrscad`
  (`crates/slicer-scad/Cargo.toml:35-40`) → vendored `matthova/openrscad` `0.14.2`
  (`1a45bd33f2886c32bda32fe6e8358a67ab03f5ef` + 2 additive patches in `vendor/openrscad/`).
- **Build cost & native deps:** `openrscad-geom` links `manifold-csg-sys` (C++ Manifold compiled
  statically via `cmake` + MSVC on Windows; Linux/macOS unverified per
  `docs/scad/windows-feasibility.md:291`). No extra runtime DLLs beyond the MSVC CRT already
  copied by `Orca/xmake/modules/pnp/layout.lua:123-142`. `openrscad-eval/src/text.rs:31-44`
  embeds 12 Liberation TTF fonts (`SIL Open Font License 1.1`, which requires redistributing the
  copyright notice and OFL text).
- **Editions gap:** `dist/editions.toml:35-47` and `xtask/src/editions.rs:14-17` parse only
  `integrate_all` and `integrated_modules`; `xtask/src/dist.rs:18-65, 132-135` maps only
  `integrated-<module>` cargo features and has no `--features` / `--scad` flag.
- **Customizer + AST already compiled in:** `vendor/openrscad/crates/openrscad-syntax/src/customizer.rs:179`
  already provides `customizer::extract(src) -> Customizer` (groups, `[Hidden]`, `[Global]`,
  sliders `[min:max]` / `[min:step:max]`, dropdowns, checkboxes, string max-length, vectors,
  descriptions). Because `customizer::extract` is a line scanner (lines 20–22, 185) and does not
  track block nesting, top-level filtering must cross-check `openrscad_syntax::parse(src)`
  (`ast.rs:183`) `Stmt::Assign` spans so assignments inside `module`/`if`/`for` blocks are not
  misreported as Customizer parameters.
- **Diagnostics gap:** `ScadError` and `ScadDiagnostic` (`crates/slicer-scad/src/lib.rs:308-482`)
  already implement `serde::Serialize`, including `span: Option<Range<usize>>`, but
  `slicer-model-io/src/loader.rs:154` formats failures through `Display`, dropping `diagnostics`
  and byte spans. `mesh import` also rejects stdin (`-`) and requires an on-disk `.scad` file
  (`helpers_cmd.rs:476`).
- **Limits & sandbox:** `DenyAllResolver` (`crates/slicer-scad/src/engine.rs:77-113`) hard-denies
  `include`, `use`, `import`, `surface`, `dxf_dim`, `dxf_cross`; `text()` uses bundled Liberation
  fonts only; `ScadLimits` (`crates/slicer-scad/src/lib.rs:128-242`) bounds steps (20M), source
  bytes (1 MiB), AST nodes/depth (200k / 256), geometry nodes (100k), facets (360), vertices/tris
  (1M / 2M), coordinates (10 m), and worker stack (256 MiB). No in-process deadline exists for
  synchronous C++ Manifold rendering (`docs/scad/adapter.md:248-258`).
- **Stream convention:** Single-document JSON responses in `pnp_cli` (`module config-schema`,
  `dag *`, `plugin page-data`, `profile --json`) write clean JSON to **stdout** with no log
  pollution; streaming progress/stats and human errors go to **stderr**.

---

## S1 — Dist, `xtask`, `xmake`, and license staging

1. **`xtask dist` & `dist/editions.toml`:**
   - Extend `xtask/src/dist.rs` (`DistArgs`) with `--scad` / `--no-scad` (or generic
     `--extra-feature <name>` + `--scad` convenience flag) and allow non-`integrated-*` optional
     features (validated against `crates/pnp-cli/Cargo.toml`, specifically `scad`) in
     `plan_edition_for_mode`.
   - Keep `pinch_n_print_cli/.github/workflows/ci.yml`'s Ubuntu `dist-editions` job green (e.g.,
     do not force `scad` on hosts without CMake when bare `cargo xtask dist` runs on Linux, or
     enable via `--scad` / platform-aware default).
2. **`Orca` `xmake` wiring:**
   - Add `option("pnp_scad")` (default `true` when `slic3r_cad` is enabled, configurable via
     `--pnp_scad=n` for non-CMake environments).
   - Update `xmake/modules/pnp/stage.lua` to pass `--scad` to `cargo xtask dist` when
     `pnp_scad` is enabled, and record the feature set in `.pnp-stamp` (or a sibling stamp line)
     so toggling `--pnp_scad` triggers automatic restaging instead of silently reusing a SCAD-less
     binary.
3. **Licenses in shipped layouts (`xmake/modules/pnp/layout.lua`):**
   - Stage into `licenses/` across all four layouts (portable, macOS bundle, Linux portable,
     Linux FHS) whenever `pnp_bundle_cli` and `pnp_scad` are enabled:
     - `licenses/OpenRSCAD-LICENSE-APACHE.txt` and `licenses/OpenRSCAD-LICENSE-MIT.txt`
       (from `pinch_n_print_cli/vendor/openrscad/`)
     - `licenses/LiberationFonts-OFL.txt`
       (from `pinch_n_print_cli/vendor/openrscad/crates/openrscad-eval/fonts/LICENSE`)
     - `licenses/Manifold-LICENSE.txt` (Apache-2.0 notice for bundled C++ Manifold).

---

## S2 — SCAD capability advertisement in `module config-schema`

Extend the top-level JSON returned by `pnp_cli module config-schema` with an additive field:

```json
{
  "schema_version": "1.4.0",
  "capabilities": {
    "scad": true
  },
  ...
}
```

Requirements:
- `"scad"` is `true` when `cfg!(feature = "scad")` is enabled in `pnp-cli`, and `false` otherwise.
- Bump only the **minor** version of `schema_version` (major stays `1`, compatible with
  `PnpBackend::SUPPORTED_CONFIG_SCHEMA_MAJOR == 1`).
- In `Orca`, `PnpBackend` parses `capabilities.scad` (defaulting to `false` when absent against an
  older `1.x` binary) and exposes `PnpBackend::scad_available() const`. No extra subprocess is
  spawned at startup.

---

## S3 — Parameter introspection (`pnp_cli scad inspect`)

### Adapter API (`crates/slicer-scad`)
Add `slicer_scad::inspect_parameters(source: &ScadSource, limits: &ScadLimits) -> Result<ScadInspection, ScadError>`
(gated behind `feature = "openrscad"`; returns `Err(ScadError::backend_disabled(...))` when off):
- Enforces `limits.max_source_bytes` and `limits.max_ast_nodes` / `limits.max_ast_depth` before
  extracting parameters.
- Parses the script via `openrscad_syntax::parse` to identify valid top-level `Stmt::Assign` spans
  and surface any `Parse` diagnostics with byte spans.
- Runs `openrscad_syntax::customizer::extract(src)` and retains only parameters whose assignment
  corresponds to a top-level `Stmt::Assign` (preventing assignments inside `module`/`if`/`for`
  blocks from leaking into the Customizer UI).
- Returns adapter-owned `Serialize` types (no `openrscad-*` types escape `slicer-scad`):
  - `engine`: `{ name, version, patch_digest }` (from `engine_info()`)
  - `params`: `Vec<ScadParamSpec>` in source order:
    - `name: String`
    - `group: Option<String>` (`None` for `[Global]` / ungrouped; `[Hidden]` excluded)
    - `description: Option<String>`
    - `value`: tagged enum `number | bool | text | vector` with default value
    - `control`: tagged enum `number | slider { min, step, max } | checkbox | text { max_length } | dropdown { choices: [{ value, label }] } | vector { length }`
  - `diagnostics`: `Vec<ScadDiagnostic>`

### CLI verb (`pnp_cli scad inspect`)
```
pnp_cli scad inspect --input <path|-> [--label <name>]
```
- Reads `.scad` UTF-8 text from `<path>` or from stdin when `--input -` (capped at
  `max_source_bytes`, matching `plugin page-data`'s bounded stdin read).
- Writes **one** JSON object to **stdout** on both success and SCAD/parse error:

```json
{
  "schema_version": "1.0.0",
  "ok": true,
  "engine": { "name": "openrscad", "version": "0.14.2" },
  "params": [
    {
      "name": "wall_thickness",
      "group": "Dimensions",
      "description": "Outer wall thickness in mm",
      "type": "number",
      "default": 2.4,
      "control": { "kind": "slider", "min": 1.0, "step": 0.2, "max": 10.0 }
    }
  ],
  "diagnostics": [],
  "error": null
}
```

- On failure (feature disabled, parse error, limit exceeded): writes `"ok": false`, populates
  `"error": { "kind": "...", "parameter": null, "message": "..." }` and `"diagnostics": [...]`
  (preserving byte `span: { "start": ..., "end": ... }`) to **stdout**, and exits non-zero (`4`
  for SCAD/parse/disabled, `2` for unreadable file or CLI misuse).
- No log or diagnostic text is written to stdout.

---

## S4 — Structured SCAD evaluation (`pnp_cli scad eval`)

```
pnp_cli scad eval \
  --input <path|-> \
  --output <path> \
  [--output-format stl|obj|3mf] \
  [--label <name>] \
  [--scad-param NAME=EXPR]... \
  [--scad-extrude-height MM]
```

Requirements:
- Accepts either a file path or `-` (stdin, bounded by `max_source_bytes`), using `--label`
  (default `<stdin>` or filename) for diagnostics.
- Uses the exact same `slicer-scad` evaluation pipeline, `DenyAllResolver`, `ScadLimits`,
  unplaced mm coordinates, and mesh writer as `pnp_cli mesh import`, without breaking or altering
  `mesh import` or `slice` CLI behavior.
- Writes **one** JSON object to **stdout** on both success and failure (no non-JSON text on
  stdout):

```json
{
  "schema_version": "1.0.0",
  "ok": true,
  "output": "C:/.../out.stl",
  "format": "stl",
  "mesh_count": 1,
  "total_vertices": 24,
  "total_triangles": 44,
  "provenance": {
    "engine": "openrscad",
    "applied_params": [ { "name": "wall_thickness", "expr": "3.0" } ],
    "extrude_height_mm": null
  },
  "diagnostics": [
    {
      "stage": "eval",
      "class": "information",
      "code": "scad_echo",
      "message": "ECHO: \"ok\"",
      "span": { "start": 42, "end": 54 }
    }
  ],
  "error": null
}
```

- On failure (`SCAD_NEEDS_EXTRUSION`, `SCAD_EMPTY_MODEL`, `SCAD_SUPPORT_DISABLED`, or any
  `ScadErrorKind` such as `Parse`, `InvalidParameter`, `EvaluationBudgetExceeded`,
  `ExternalResourceDenied`, `ComplexityLimit`):
  - Does not leave a partial mesh file at `--output`.
  - Emits `"ok": false`, `"error": { "code": "...", "kind": "...", "parameter": ..., "message": "..." }`,
    and the full `"diagnostics": [...]` array with byte `span`s to **stdout**.
  - Exits with the established SCAD exit codes (`2` CLI/IO error, `3` empty model, `4` SCAD eval
    / parse / needs-extrusion / disabled).

---

## S5 — Acceptance fixtures & tests

Fixtures live under `pinch_n_print_cli/crates/pnp-cli/tests/fixtures/scad/` (or
`crates/slicer-scad/tests/fixtures/`), shared by pnp's Rust tests and the fork's C++ / GUI tests:

| Fixture | Proves |
|---|---|
| `parametric_box.scad` | Customizer groups, slider `[min:step:max]`, dropdown, checkbox, vector, `[Hidden]` omission, nested assignment inside `module` ignored by `inspect`, and `eval` with `--scad-param` overrides changing resulting volume/bounds. |
| `flat_badge_2d.scad` | 2D output fails `eval` with `code: "SCAD_NEEDS_EXTRUSION"` without `--scad-extrude-height`, and succeeds as a watertight 3D mesh with `--scad-extrude-height 4.0`. |
| `syntax_error.scad` | Both `inspect` and `eval` return `ok: false` JSON on stdout with non-null diagnostic `span: { start, end }`. |
| `external_include.scad` | `include <secret.scad>;` is refused by `DenyAllResolver` with `kind: "external_resource_denied"`. |

Required automated checks (ticket 27 merge gate):
1. `cargo test -p slicer-scad --features openrscad` (including new `inspect_parameters` unit tests).
2. `cargo test -p pnp-cli --features scad scad` (covering `module config-schema` `capabilities.scad == true`, `scad inspect`, `scad eval`, stdin `-`, and error JSON spans).
3. `cargo test -p pnp-cli --no-default-features` / feature-off check asserting `capabilities.scad == false` and structured `BackendDisabled` JSON from `scad inspect` / `scad eval`.
4. `xmake pnp` stages `pnp_cli.exe` with `capabilities.scad == true`, `xmake package` ships the 3 license files under `licenses/`, and fork Catch2 tests for `PnpBackend::scad_available()` and `PnpScadRunner` (including 30 s timeout / cancel kill test) pass in `xmake test`.

## Deferred, explicitly

- Local `include` / `use` / `import` / `surface` search roots (e.g. BOSL2 library folders) — stays
  denied by `DenyAllResolver` in v1.
- Binding SCAD parameters to `CadDocument::variables` (`expr`) — feature-scoped overrides only in v1.
- Per-part SCAD colors/materials, persistent disk evaluation cache, and OpenSCAD `.json`
  parameter-set preset files.
- Verified Linux/macOS native Manifold builds (Windows x64 is the verified target per `AGENTS.md`).
