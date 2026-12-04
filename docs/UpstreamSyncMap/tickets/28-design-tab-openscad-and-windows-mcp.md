---
title: OpenSCAD in the Design tab, Prepare import, and Windows McpControl
status: closed
type: implementation
assignee: "antigravity"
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

## Answer (2026-12-04)

Implemented in **`c59d5f8583`** on `pnp/main`, completing PR G alongside [PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner](27-pnp-scad-cli-prerequisites.md).

### Changes

1. **`CadFeature` SCAD persistence (`src/libslic3r/CAD/CadDocument.hpp`):**
   - Added `scad_source`, `scad_params`, `scad_extrude_height`, `scad_source_path`,
     `scad_mesh_tolerance`, `scad_mesh_merge_angle`, and `is_scad()` on `CadFeature` (stored on
     `CadFeatureType::Import` with `imported_solid` kept as the cached evaluated B-rep fallback).
   - Appended all six fields at the end of `CadFeature::save` / `load` under the existing v5/v6
     length-framed layout (**`ORCA_CAD_RECIPE_VERSION` remains `6`**). Materializes
     `imported_solid = brep_from_string(brep)` immediately after reading `brep` so older recipes
     that EOF on trailing appended fields still restore `imported_solid`.
   - `CadDocument::recompute()` and `deserialize_recipe()` remain 100% pure: zero `pnp_cli`
     execution and zero disk reads of `scad_source_path` on `.3mf` load.
2. **Design-tab OpenSCAD workflow (`src/slic3r/GUI/CAD/DesignScadDialog.{hpp,cpp}`, `DesignPanel.{hpp,cpp}`, `resources/images/design_scad.svg`):**
   - Added **OpenSCAD…** (`Shift+O`, `design_scad.svg`) to the Design toolbar, gated by
     `PnpBackend::get().scad_available()` with a warning notification when unavailable.
   - Added unified modeless `DesignScadDialog` (reusing `ScadCustomizerPanel`) for creating and
     editing `f.is_scad()` features: **Parameters** tab (grouped Customizer controls: sliders,
     spin controls, checkboxes, dropdowns, text/vector inputs, tooltips, 2D Extrude Height,
     mesh-to-B-rep tolerance & merge angle, raw `NAME=EXPR` overrides) and **Script** tab
     (monospace editor, Import `.scad`, manual Reload from disk, Export `.scad`, and Diagnostics
     pane mapping UTF-8 byte spans to `line:col`).
   - Explicit **Evaluate** / **Cancel Eval** run `PnpScadRunner::evaluate` + `GeometryEngine::mesh_to_brep()`
     on a worker thread under the 30 s deadline; **Confirm / Cancel** commit transactionally via
     `doc.checkpoint()` / rollback so downstream features recompute cleanly and errors preserve
     the prior body. Integrated `m_scad_dlg` with `DesignPanel::mcp_busy()`, feature tree double-click
     edit dispatch, and `"design_scad"` tree row icons.
3. **Prepare-tab `.scad` import (`src/slic3r/GUI/PnpScadImportDialog.{hpp,cpp}`, `GUI_App.cpp`, `Plater.cpp`):**
   - Registered `.scad` in `FT_MODEL` file dialogs and `pattern_drop` drag-and-drop, compiled
     outside `GUI/CAD/` so Prepare import remains independent of `slic3r_cad`.
   - Runs `PnpScadRunner::inspect` first: opens compact modal `PnpScadImportDialog` when
     Customizer parameters are declared or initial 3D evaluation returns `SCAD_NEEDS_EXTRUSION`
     (with dark-mode-aware amber highlighting on the Extrude Height field); otherwise evaluates
     directly onto the build plate with a cancelable progress dialog.
4. **Windows `AF_UNIX` `McpControl` & SCAD JSON-RPC tools (`src/slic3r/GUI/CAD/McpControl.{hpp,cpp}`):**
   - Lifted the JSON-RPC dispatch layer out of `#ifndef _WIN32` and implemented Winsock `AF_UNIX`
     transport (`winsock2.h` + `afunix.h`) defaulting to
     `%LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock` when `ORCA_CAD_MCP=1`.
   - Creates the default directory with an explicit protected owner-only DACL (verified via
     `icacls`: current user SID only, zero inherited ACEs), verifies custom directories are
     owner-restricted, refuses to overwrite non-socket paths (`IO_REPARSE_TAG_AF_UNIX` check),
     and removes the socket file at process exit.
   - Added `scad_inspect`, `scad_create`, `scad_update`, and `scad_get` to `describe_tools` (40
     tools total) and `is_scad` on SCAD features in `describe_scene`. Subprocess inspection,
     evaluation, and `mesh_to_brep()` execute on the MCP worker thread under the 30 s deadline,
     marshaling only busy-checks (`-32002`), document read/write, `recompute()`, and
     `mcp_after_change()` onto the wx main thread.

### Verification

- **Build & unit tests:**
  - `xmake build -j2 OrcaSlicer_app_gui` — passed.
  - `xmake test` — **7/7 suites passed** (`fff_print_tests`, `libnest2d_tests`,
    `pnp_config_translator_tests`, `pnp_runtime_tests`, `slic3rutils_tests`, `filament_group_tests`,
    `libslic3r_tests` including new `[CadDocument][scad][recipe]` case: **57 assertions** covering
    v6 round-trip with downstream `Hole`, simulated older-reader tail skip keeping `Import` +
    `imported_solid`, and zero execution / zero disk read on load).
- **Windows `AF_UNIX` `McpControl` live verification (`ORCA_CAD_MCP=1`):**
  - Confirmed `icacls "%LOCALAPPDATA%\OrcaSlicer\mcp"` grants strictly owner-only full control
    with inheritance disabled (`ADELINODESKTOP\agpen:(OI)(CI)(F)`).
  - Exercised all 10 live RPC checks via Winsock `AF_UNIX` client: `describe_tools` (40 tools
    including all 4 SCAD tools), `scad_inspect` (`parametric_box.scad` 6 params; `syntax_error.scad`
    line 2:18), `scad_create` refusals (`external_include.scad` `SCAD_EVALUATION`/`external_resource_denied`,
    2D `flat_badge_2d.scad` `SCAD_NEEDS_EXTRUSION`), `scad_create` (`McpBox`, 11 faces, `8388.10 mm³`),
    `scad_get`, `scad_update` (`8388.10 -> 23750.00 mm³`), invalid `scad_update` rollback,
    `describe_scene` (`is_scad: true`), busy refusal (`-32002`) while `DesignScadDialog` is open,
    and clean socket removal on exit.
- **GUI walkthrough screenshots (`docs/UpstreamSyncMap/assets/28/`):**
  1. Design tab `parametric_box.scad` Customizer → tweak `wall_thickness=4` → Evaluate → `Hole` → Commit to Plate:
     [01a-design-scad-customizer.png](../assets/28/01a-design-scad-customizer.png),
     [01b-design-scad-with-feature.png](../assets/28/01b-design-scad-with-feature.png),
     [01c-committed-to-plate.png](../assets/28/01c-committed-to-plate.png).
  2. Save `.3mf` (`Metadata/orca_cad.bin`) → reopen cached without running `pnp_cli` → double-click feature, tweak `box_size=[48, 34, 22]`, re-evaluate with downstream `Hole`:
     [02-design-scad-reopened-reedit.png](../assets/28/02-design-scad-reopened-reedit.png).
  3. Diagnostics without corrupting existing body (`syntax_error.scad` line 2:18-2:19, `external_include.scad` `DenyAllResolver` refusal, Cancel rollback verified via `describe_scene` + `scad_get`):
     [03a-design-scad-syntax-error.png](../assets/28/03a-design-scad-syntax-error.png),
     [03b-design-scad-external-include-refused.png](../assets/28/03b-design-scad-external-include-refused.png).
  4. Prepare tab `File → Import` for `parametric_box.scad` (Customizer modal) and `flat_badge_2d.scad` (`SCAD_NEEDS_EXTRUSION` → highlighted 2D Extrude Height `4.0 mm`) arranged on plate:
     [04a-prepare-scad-import-dialog.png](../assets/28/04a-prepare-scad-import-dialog.png),
     [04b-prepare-scad-2d-extrude-dialog.png](../assets/28/04b-prepare-scad-2d-extrude-dialog.png),
     [04c-prepare-plate-both-scad-objects.png](../assets/28/04c-prepare-plate-both-scad-objects.png).
  5. Live Design viewport update driven over Windows `AF_UNIX` `McpControl`:
     [05-mcp-live-viewport.png](../assets/28/05-mcp-live-viewport.png).
