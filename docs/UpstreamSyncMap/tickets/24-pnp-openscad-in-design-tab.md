---
title: PnP OpenSCAD in the Design tab and MCP
status: open
type: grilling
assignee: ""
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
