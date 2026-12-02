---
title: OpenSCAD in the Design tab, Prepare import, and Windows McpControl
status: open
type: implementation
assignee: ""
blocked-by: [20, 27]
---

# OpenSCAD in the Design tab, Prepare import, and Windows McpControl

## Question

Expose `pnp_cli`'s OpenSCAD engine through the ported Design tab (as a parametric SCAD feature),
through Prepare-tab `File → Import` / drag-and-drop, and through `McpControl` — including the
Windows `AF_UNIX` transport for `McpControl`.

Graduated from [ticket 24](24-pnp-openscad-in-design-tab.md#resolution), built on
[ticket 20](20-design-tab-gui.md) (Design tab GUI) and
[ticket 27](27-pnp-scad-cli-prerequisites.md) (`pnp_cli` SCAD prerequisites + `PnpScadRunner`).
This is fork-native work and rides in **PR G**.

## Scope

### 1. `CadFeature` SCAD persistence (`src/libslic3r/CAD/CadDocument.{hpp,cpp}`)
- Store parametric SCAD features on **`CadFeatureType::Import`** (matching upstream's `Text` on
  `CadFeatureType::Sketch`), keeping `imported_solid` as the cached evaluated B-rep fallback.
- Append fields at the end of `CadFeature::save` / `load` under the existing v5/v6 length-framed
  layout (**no `ORCA_CAD_RECIPE_VERSION` bump**):
  - `scad_source` (`std::string`, inline UTF-8 script; non-empty ⇒ `is_scad() == true`)
  - `scad_params` (`std::map<std::string, std::string>`, `NAME -> EXPR` overrides)
  - `scad_extrude_height` (`double`, `<= 0.0` means unset / 3D)
  - `scad_source_path` (`std::string`, optional display/reload hint — **never auto-read on load**)
  - `scad_mesh_tolerance` (`double`, default `0.01`)
  - `scad_mesh_merge_angle` (`double`, default `5.0`)
- `libslic3r::CadDocument::recompute()` remains **100% pure and subprocess-free**: it replays
  `imported_solid` directly and **never auto-executes SCAD on `.3mf` project load** (matches
  ticket 02's hostile-input posture and guarantees older fork builds / SCAD-less builds still
  render the cached solid unchanged).

### 2. Design-tab SCAD workflow (`src/slic3r/GUI/CAD/`)
- Add an **OpenSCAD…** entry to the Design tab toolbar / import actions (guarded by
  `PnpBackend::get().scad_available()` with a clear notification if a custom `pnp_cli` override
  lacks SCAD — never silent failure).
- **Unified modeless SCAD Editor/Customizer dialog** (`DesignScadDialog`, following
  `DesignTextDialog`'s pattern), opened both when creating a new SCAD feature and when editing an
  existing `f.is_scad()` feature row:
  - **Parameters tab:** Auto-generated OpenSCAD Customizer controls from `PnpScadRunner::inspect`
    (grouped collapsible/labeled sections, sliders, numeric spin controls, checkboxes, dropdowns,
    text/vector inputs, tooltips) + raw `NAME=EXPR` override table + 2D Extrude Height field
    (highlighted when `SCAD_NEEDS_EXTRUSION` occurs). Parameters are feature-scoped in v1.
  - **Script tab:** Inline monospace source editor, **Import `.scad`**, manual **Reload from
    disk** (reads `scad_source_path` only on explicit click), **Export `.scad`**, and an inline
    diagnostics pane showing `pnp_cli` error codes, messages, and source line/column spans
    (converted from UTF-8 byte spans).
  - Explicit **Evaluate** + **Cancel** buttons running `PnpScadRunner::evaluate` off the wx main
    thread under the 30 s wall-clock deadline, converting the resulting mesh via
    `GeometryEngine::mesh_to_brep(its, tolerance, merge_angle_deg, stats)`, and surfacing
    `MeshBrepStats` warnings if non-watertight/open.
  - **Confirm / Cancel** commits transactionally (`doc.checkpoint()` / rollback on failure) so
    downstream Design features (booleans, holes, cuts, transforms, mates, planar fillets/chamfers)
    recompute cleanly against the updated `imported_solid`.

### 3. Prepare-tab `.scad` import (`src/slic3r/GUI/Plater.cpp`, file filters)
- Register `.scad` in Prepare `File → Import` and drag-and-drop (`Plater::priv::load_files`).
- Run fast `PnpScadRunner::inspect` first:
  - If the script declares Customizer parameters (or if initial evaluation returns
    `SCAD_NEEDS_EXTRUSION`), open a compact **SCAD Import Parameters** dialog (Customizer controls
    + Extrude Height + Evaluate/Cancel with 30 s timeout) before loading the resulting mesh onto
    the plate as a standard `ModelObject`.
  - If no parameters are declared and 3D evaluation succeeds cleanly, import straight onto the
    plate with a cancelable progress bar (zero extra click).
  - On failure (syntax error, `DenyAllResolver` refusal, timeout, SCAD-less `pnp_cli`), surface
    the structured diagnostic message clearly without crashing or adding a broken object.

### 4. Windows `McpControl` transport & SCAD MCP tools (`src/slic3r/GUI/CAD/McpControl.{hpp,cpp}`)
- **Windows `AF_UNIX` transport:**
  - Lift lines `16..2183` (the zero-POSIX JSON-RPC dispatch layer) out of `#ifndef _WIN32`.
  - Implement Windows transport using Winsock `AF_UNIX` (`winsock2.h` + `afunix.h`, `WSAStartup`,
    `closesocket`, `recv`/`send`) with default path
    `%LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock` when `ORCA_CAD_MCP=1` (or custom path via
    `ORCA_CAD_MCP=<path>`).
  - Create `%LOCALAPPDATA%\OrcaSlicer\mcp` with an explicit **owner-only DACL** (current user SID
    only, no inherited access for other users); refuse to overwrite an existing non-socket file,
    and warn/refuse if a custom `ORCA_CAD_MCP` path lies in a directory not restricted to the
    current user. Clean up the socket file on exit.
- **Four SCAD JSON-RPC tools** (listed in `describe_tools`):
  1. `scad_inspect` — `{source | path | feature}` → `{ok, params, diagnostics, error}` (read-only).
  2. `scad_create` — `{source | path, params?, extrude_height?, name?, tolerance?, merge_angle_deg?}` → `{ok, feature, bodies, mesh_stats, diagnostics, error}`.
  3. `scad_update` — `{feature, source?, params?, replace_params?, extrude_height?, tolerance?, merge_angle_deg?}` → transactional update with rollback on failure, returning same structured payload.
  4. `scad_get` — `{feature}` → `{source, params, extrude_height, source_path, tolerance, merge_angle_deg, schema}` (read-only).
- **Threading & busy-check:** Run `PnpScadRunner::inspect` / `evaluate` (and `mesh_to_brep`) on
  the **MCP worker thread** under the 30 s process deadline (outside `McpControl`'s 15 s wx
  main-thread `CallAfter` timeout); marshal only the busy-check (`-32002` if Design tab is busy),
  feature attach/update, `doc.recompute()`, and `panel->mcp_after_change()` onto the wx main
  thread.

## Tests & Verification

- **Build & suites:** `xmake build -j2 OrcaSlicer_app_gui` and `xmake test` (all 7 suites green):
  - `CadDocument` Catch2 tests: SCAD feature v5/v6 recipe round-trip, simulated older-reader tail
    skip (reads `CadFeatureType::Import` + `imported_solid` cleanly), and zero execution on
    `deserialize_recipe`.
  - Windows `McpControl` integration test (or scripted local `AF_UNIX` client check) exercising
    `describe_tools`, `scad_inspect`, `scad_create`, `scad_update`, `scad_get`, and
    `describe_scene` end-to-end against the running GUI.
- **GUI walkthrough with screenshots** (`docs/UpstreamSyncMap/assets/28/`):
  1. Open `parametric_box.scad` in the Design tab → Customizer controls populate → tweak a
     parameter → Evaluate updates the B-rep solid → apply a Design feature (e.g. hole/chamfer/cut)
     on a planar face → Commit to Plate.
  2. Save as `.3mf`, reopen, and confirm cached geometry renders immediately without spawning
     `pnp_cli`; then reopen the SCAD dialog and re-evaluate after a tweak.
  3. Trigger a syntax error (`syntax_error.scad`) and `external_include.scad` → diagnostics pane
     shows error code + line/column span without corrupting the existing body.
  4. Import `parametric_box.scad` and `flat_badge_2d.scad` directly on the **Prepare** tab via
     `File → Import` → Customizer/Extrude Height dialog appears and places the evaluated mesh on
     the build plate.
  5. Drive `McpControl` on Windows over `%LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock`
     (`ORCA_CAD_MCP=1`) to run `scad_inspect` → `scad_create` → `scad_update` and confirm the
     Design viewport updates live.
