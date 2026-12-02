---
title: PnP OpenSCAD in the Design tab and MCP
status: closed
type: grilling
assignee: "antigravity"
blocked-by: [18]
---

# PnP OpenSCAD in the Design tab and MCP

## Question

How should the GUI expose `pnp_cli`'s OpenSCAD ingestion through the ported Design/CAD tab
and its `McpControl` agent interface? Decide the user-facing shape, the transport between
GUI and backend, and the pnp-side prerequisites. Then graduate an implementation ticket
blocked by [ticket 20](20-design-tab-gui.md).

Added by user request on 2026-11-30. This is fork-native work, not an upstream pick: it
extends the map's destination rather than syncing upstream.

## Facts (measured 2026-11-30)

**Backend (`pinch_n_print_cli/`):**

- SCAD ingestion is an **opt-in cargo feature**: `pnp-cli/scad` → `slicer-model-io/scad` →
  `slicer-scad/openrscad`. The engine is OpenRSCAD on a native Manifold kernel, which needs
  CMake and MSVC to build. Contract: `docs/scad/ingestion.md`, `docs/scad/adapter.md`,
  `docs/scad/windows-feasibility.md`.
- Two verbs accept a `.scad` input, `slice --model` and `mesh import --input`, with two extra
  flags:
  - `--scad-param NAME=EXPR` (repeatable; the later duplicate wins).
  - `--scad-extrude-height MM`. A 2D result is an error without it.

  Neither flag becomes config. A build without the feature refuses `.scad` with an actionable
  error.
- **No dist edition enables `scad`.** `dist/editions.toml` defines `developer`, `hybrid` and
  `integrated`. Each one only chooses which modules are integrated. The GUI bundles `developer`
  by default (`--pnp_dist_edition`), so today the bundled `pnp_cli` has no SCAD engine.
- There is no verb that lists a script's parameters (a customizer schema). `ScadProvenance`
  records the parameters that were applied, not the ones the script declares.

**Design tab (upstream at `808dd7dff8`, not yet ported):**

- `CadFeatureType::Import` carries an `imported_solid` **B-rep** (`TopoDS_Shape`, from STEP)
  or 2D `imported_regions` (Text/SVG). There is no mesh-backed or script-backed feature type.
  `pnp_cli mesh import` emits STL/OBJ/3MF, i.e. a mesh, not a B-rep.
- The recipe (`CadDocument::serialize_recipe`, `Metadata/orca_cad.bin`) replays features. A
  SCAD feature would add a new feature type to a persisted format (compatibility rule).

**`McpControl`:**

- Its tool surface is named operations on the CAD document: extrude, fillet, chamfer, hole,
  boolean, pattern, `constrain`, `describe_scene`, `describe_tools`, `check_interference`.
- Its transport is POSIX Unix-domain sockets only (`#ifndef _WIN32`). On Windows,
  `start_mcp_control_if_enabled()` is an empty stub ("no Windows transport yet").
- **Decided (user, 2026-11-30): the Windows transport is in scope and small.** The transport is
  the ~100-line `server_thread`: `socket`, `bind`, `listen`, `accept` and `send`, separate from
  the JSON dispatch. Windows 10 1803+ supports `AF_UNIX` through Winsock (`afunix.h`), so the
  same loop ports with `WSAStartup`/`closesocket`.
  - **Owner-only access:** POSIX gets it from `umask` + `0600`. On Windows it must come from the
    socket's location instead: a per-user directory under `%LOCALAPPDATA%` whose ACL admits only
    the current user. Alternatively, use a named pipe with an owner-only DACL.
  - **Before porting, check** that the dispatch half (inside the same `#ifndef _WIN32`) uses no
    other POSIX calls.

## What the decision has to settle

1. **User-facing shape.** Options:
   - **(a) Import as a body:** run `mesh import`, then load the mesh. Either convert it to a
     B-rep so that Design features apply, or keep it a mesh-only body.
   - **(b) Parametric SCAD feature:** source plus `NAME=EXPR` overrides live in the recipe and
     are re-evaluated by `pnp_cli` on recompute, with an editable parameter panel.
   - **(c) Plate-level import only:** a `.scad` opens like an STL, outside the Design tab.
2. **Mesh → B-rep.** If Design features must act on SCAD output: OCCT sewing
   (`BRepBuilderAPI_Sewing` + `MakeSolid`) yields faceted solids, on which fillets and
   chamfers behave poorly. Is a faceted solid acceptable, or is SCAD geometry boolean/
   transform-only?
3. **Recipe format.** Does a SCAD feature persist its source inline or by path? Does it embed
   the evaluated geometry as a fallback, so a project opens on a build without the engine?
   What does an older fork build read?
4. **MCP surface.** Which tools does the agent get: evaluate a script, set a parameter, list
   parameters? (The Windows transport is decided above. Choose `AF_UNIX` or a named pipe when
   implementing.)
5. **pnp prerequisites.** Options:
   - enable `scad` in a dist edition (which edition, and what the Manifold native build costs
     the bundle);
   - add a parameter-introspection verb for a customizer panel;
   - a stable machine-readable diagnostics channel (the adapter already has typed errors such
     as `InvalidParameter` and `EvaluationBudgetExceeded`).

   Per rule 10, a feature whose backend half is missing does not merge.
6. **Sandboxing and limits.** SCAD evaluation is code execution of a user-supplied file. Do
   the adapter's `ScadLimits` and the process deadline suffice for files opened from a 3MF,
   matching ticket 02's hostile-input stance?

## Done when

Each point above has a recorded decision. The pnp-side prerequisites are specified the way
[ticket 12](12-pnp-prerequisites.md) specified them for IMEX, belt and plugins. An
implementation ticket, blocked by ticket 20, holds the fork-side scope.

## Resolution

Resolved 2026-12-01, grilling with the user (two rounds). The pnp-side prerequisite contract is
specified in [assets/24/pnp-scad-prerequisites.md](../assets/24/pnp-scad-prerequisites.md), and
the implementation is split into two graduated tickets in a separate fork-native **PR G**:
[ticket 27](27-pnp-scad-cli-prerequisites.md) (`blocked-by: [24]`, unblocked immediately so backend
work can proceed in parallel with `21 → 22 → 23 → 20`) →
[ticket 28](28-design-tab-openscad-and-windows-mcp.md) (`blocked-by: [20, 27]`).

### Corrections to the measured facts above (verified 2026-12-01)

- **`GeometryEngine::mesh_to_brep()` already exists in the fork.** Landed in
  [ticket 19](19-cad-document-model.md) (`src/libslic3r/CAD/GeometryEngine.cpp:109`), it performs
  tolerance-quantized vertex dedup (`0.01 mm`) and coplanar face merging (`5°` default) directly
  into a watertight `TopoDS_Solid` — not naive `BRepBuilderAPI_Sewing`. Upstream `808dd7dff83f`'s
  `DesignPanel::on_import_mesh` and `McpControl::import_mesh` (ticket 20) already use it to create
  editable `CadFeatureType::Import` bodies.
- **OpenRSCAD already includes a Customizer extractor and full AST parser.**
  `pinch_n_print_cli/vendor/openrscad/crates/openrscad-syntax/src/customizer.rs:179`
  (`customizer::extract`) and `ast.rs:183` (`parse`) are already compiled into `slicer-scad` under
  `feature = "openrscad"`. Parameter introspection needs zero new crates or upstream OpenRSCAD
  patches — only an adapter wrapper cross-checking `customizer::extract` against top-level
  `Stmt::Assign` spans (since `customizer::extract` is a line scanner that does not track block
  nesting).
- **`McpControl` dispatch has zero POSIX calls.** Across all 2,304 lines of upstream
  `808dd7dff83f:src/slic3r/GUI/CAD/McpControl.cpp`, lines `16..2183` (JSON-RPC dispatch and all
  50+ tool handlers) are pure portable C++; every POSIX call is isolated to lines `2184..2295`.
  Note: `dispatch_request` marshals onto the wx main thread with a 15 s `fut.wait_for` timeout
  (line 2170).
- **Backend gaps found:**
  - `dist/editions.toml` and `xtask/src/dist.rs` only support `integrated-*` module features; no
    generic `features` / `--scad` knob exists yet. Enabling `pnp-cli/scad` links static C++
    Manifold (CMake + MSVC on Windows, no extra runtime DLLs beyond MSVC CRT) and embeds 12
    Liberation TTF fonts (**SIL OFL 1.1**, requiring license notices in `licenses/`).
  - `slicer-scad` has `DenyAllResolver` (hard-denying `include`/`use`/`import`/`surface`) and
    `ScadLimits`, **but no in-process render deadline** — `evaluation_steps` does not bound
    synchronous C++ Manifold CSG (`docs/scad/adapter.md:248-258`).
  - `pnp_cli` currently drops `ScadError::diagnostics` and byte `span`s on CLI failure
    (`crates/slicer-model-io/src/loader.rs:154`), even though `ScadError` / `ScadDiagnostic`
    already implement `serde::Serialize`, and `mesh import` rejects stdin (`-`).

### Decisions

1. **User-facing shape (Design tab + Prepare tab):**
   - **Design tab:** Parametric SCAD feature in the feature tree, edited through a unified
     modeless SCAD Editor/Customizer dialog (`DesignTextDialog` pattern) with a **Parameters**
     tab (auto-generated Customizer controls + raw `NAME=EXPR` table + 2D extrude height) and a
     **Script** tab (inline editor + Import / manual Reload from disk / Export `.scad` +
     diagnostics with line/column spans), explicit **Evaluate** + **Cancel** buttons. Parameters
     are feature-scoped in v1 (not bound to `CadDocument::variables`).
   - **Prepare tab:** Direct `.scad` support in `File → Import` and drag-and-drop (smart import:
     runs fast `scad inspect` first; opens a compact Customizer/Extrude Height dialog when
     parameters exist or on 2D `SCAD_NEEDS_EXTRUSION`, else imports straight onto the plate with
     a cancelable progress bar).
2. **Mesh → B-rep:** Reuse `GeometryEngine::mesh_to_brep()` (`tolerance=0.01`,
   `merge_angle_deg=5.0` defaults) so SCAD features produce normal `TopoDS_Shape` `CadBody`s that
   all Design tools can operate on, surfacing `MeshBrepStats` warnings when non-watertight/open.
3. **Recipe format & compatibility:** Reuse **`CadFeatureType::Import`** + appended v5/v6
   length-framed fields (`scad_source`, `scad_params`, `scad_extrude_height`, optional
   `scad_source_path` reload hint, `scad_mesh_tolerance`, `scad_mesh_merge_angle`), following
   upstream's `Text`-on-`Sketch` precedent. No `ORCA_CAD_RECIPE_VERSION` bump. `imported_solid`
   holds the cached evaluated B-rep fallback so older fork builds and SCAD-less builds still
   render the solid, and `libslic3r::CadDocument::recompute()` stays subprocess-free.
4. **`McpControl` surface & Windows transport:**
   - **Windows transport:** Winsock `AF_UNIX` (`afunix.h`) under owner-ACL
     `%LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock` (`ORCA_CAD_MCP=1`, or custom path via
     `ORCA_CAD_MCP=<path>` with non-socket refusal + owner-ACL verification).
   - **Tools:** `scad_inspect`, `scad_create`, `scad_update`, `scad_get`. Run `pnp_cli` (and
     `mesh_to_brep`) on the **MCP worker thread** under the 30 s process deadline (outside the
     15 s wx main-thread `CallAfter` window); marshal only busy-check, B-rep attach,
     transactional `recompute()`, and `mcp_after_change()` onto the wx main thread.
5. **pnp prerequisites & bundling:** Specified in
   [assets/24/pnp-scad-prerequisites.md](../assets/24/pnp-scad-prerequisites.md) (`S1`–`S5`):
   enable `pnp-cli/scad` by default in `xtask dist` / `xmake` when `slic3r_cad` is on (shipping
   OpenRSCAD, Manifold, and Liberation OFL 1.1 notices in `licenses/`), advertise
   `capabilities.scad` in `module config-schema`, and add `pnp_cli scad {inspect, eval}` with
   stdin (`-`) and structured JSON stdout preserving full `diagnostics[]` + byte spans.
6. **Sandboxing & hostile `.3mf` policy:** Keep `DenyAllResolver` (self-contained single-script
   SCAD only in v1), enforce a cancelable **30 s wall-clock process deadline** in `PnpScadRunner`,
   and **never auto-execute SCAD or auto-read `scad_source_path` on `.3mf` open** (render the
   cached `imported_solid` fallback until the user or MCP explicitly evaluates).
7. **PR & ticket placement:** Fork-native **PR G**, split into
   [ticket 27](27-pnp-scad-cli-prerequisites.md) (backend prerequisites + bundling +
   `PnpScadRunner`) and [ticket 28](28-design-tab-openscad-and-windows-mcp.md) (Design tab +
   Prepare import + Windows `McpControl` + SCAD tools). No standalone ADR needed.
