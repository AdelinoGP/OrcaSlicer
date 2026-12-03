---
title: Design tab GUI port
status: closed
type: implementation
assignee: "Adelino Penedo"
blocked-by: [17, 18, 19, 21, 22, 23]
---

# Design tab GUI port

## Question

Port `src/slic3r/GUI/CAD/` (16 files, ~34k lines), the `design_*` icons, and the seams in
`MainFrame`, `GLCanvas3D`, `Plater`, `BBLTopbar`, `Preferences` and `StatusPanel`, as ticket 18
decided them. This is ticket 14's Sequencing steps 3–4.

Fixed by [ticket 18](18-cad-gui-substrate.md#resolution):

- **Lands verbatim on the adopted substrate.** The Design page is a `LazyPage<DesignPanel>`
  (ticket 21). It uses the `Shortcut` registry, including `GoToDesign` (ticket 22). The CAD-3MF
  load branch rides on #17050's `is_geometry_only_3mf` (ticket 23).
- **`d47fb804c3` (`AuiMgr`)** is ported here.
- **The experimental gate:** port the "CAD feature (experimental)" preference (off by default),
  and add an xmake `option("slic3r_cad")`, default on, that defines `SLIC3R_CAD`.
- **`McpControl`** is ported unchanged.

## Verification

Carried from [ticket 14](14-design-cad.md#verification):

- Build `OrcaSlicer_app_gui` by name, and `xmake test` 7/7.
- Walkthrough with screenshots:
  - A sketch is created, constrained and extruded.
  - An over-constraint is refused with a message.
  - A CAD project survives a `.3mf` save and reopen.
  - The exported mesh lands on the plate as a normal object.
- Record the shipped-binary size delta against the pre-port package.

## Resolution

Resolved 2026-12-03; landed as **`6af0b1d8e4`**. The parametric Design tab (`src/slic3r/GUI/CAD/`),
the dockable `AuiMgr` sidebar (`d47fb804c3`), the studio-lighting shader pass, 91 SVG icons, all
GUI seams, `test_design_sketch_tool.cpp`, and the build/runtime experimental gate are ported on
top of tickets 19 and 21–23. Per-pick dispositions are in
[the ledger](../ledger.md#ticket-20--design-tab-gui-port-closed-2026-12-03).

### Decisions

- **Verbatim `src/slic3r/GUI/CAD/` (16 files) with one MSVC conformance fix.** `DesignCanvas.cpp`
  compiled unchanged because both `Plater::background_process()` and
  `GLCanvas3D::set_process(...)` already use `PnpSlicingProcess` in this fork. `McpControl` is
  ported unchanged (Unix sockets only; Windows `AF_UNIX` transport belongs to
  [ticket 28](28-design-tab-openscad-and-windows-mcp.md)). Eight lambdas in `DesignPanel.cpp`
  required explicit captures (`k_dress`, `k_bool`, `k_pat`, `mate_base`, `base`) for MSVC C++17
  error `C3493`.
- **Three extra non-`design_*` icons pulled from `808dd7dff8`.** Live launch surfaced that
  `DesignPanel.cpp` also loads `color_palette.svg`, `toolbar_add_plate_bodies.svg`, and
  `toolbar_add_plate_bodies_dark.svg` (87 `design_*.svg` + `tab_design_active.svg` + 3 = 91 icons
  total). A static scan of `GUI/CAD/` confirmed no other missing upstream bitmaps.
- **Additional small upstream GUI seams pulled to compile and match upstream rendering:**
  - `Widgets/Button.{hpp,cpp}`: `SetIconSpacing(int)` and `m_icon_spacing = 5` (partial
    `b32f28e712`, called by `DesignPanel.cpp:264`).
  - `resources/shaders/{110,140}/phong.fs`: `lighting_model`, `world_up_eye`, and `studio_shade()`
    from `b8d45c6bb1`.
  - `3DScene.{hpp,cpp}`: `GLVolume::depth_bias` + `GL_POLYGON_OFFSET_FILL` (`b67269ccc4`).
  - `GUI_ObjectList.{hpp,cpp}`: multi-part `load_mesh_object(parts, name, center)` (`e7545f0bc0`).
  - `GLCanvas3D.{hpp,cpp}`: `_refresh_if_shown_on_screen()` returning `bool` (`01aa6903f0`),
    collapse-toolbar wiring (`d47fb804c3`), CAD grid / studio lighting / `DesignSketchTool` hooks,
    and `PartPlate::render(..., bool hide_chrome)`.
- **No `StatusPanel` or `GLGizmosManager` hunks.** `StatusPanel.cpp` has zero CAD hunks at
  `808dd7dff8`, and upstream `e027f8b225` already removed the Prepare-tab CAD gizmos before
  `808dd7dff8`.
- **Experimental gate:** `xmake.lua` defines `option("slic3r_cad")` (default `true`, defining
  `SLIC3R_CAD` and conditionally excluding `slvs`, `src/libslic3r/CAD/**.cpp`,
  `src/slic3r/GUI/CAD/**.cpp`, and the CAD Catch2 files when disabled). Runtime defaults keep
  `enable_cad_feature = false` (Preferences → General → Features → *CAD feature (experimental)*),
  so existing users see no Design tab until opted in.
- **`7791044458` not needed here.** `KeyChord::parse_modifier` belongs to upstream's unpicked
  `GUI/Mcp/` (`McpToolsUi` / `UiInspector`), not `GUI/CAD/McpControl`.

### Verification

- `xmake f -y -m release --slic3r_cad=y` and `xmake build -j4 OrcaSlicer_app_gui`: `build ok`.
- `xmake test -j4`: **7/7 suites passed** (`0 test(s) failed out of 7`, 71.515 s).
  `slic3rutils_tests`: **1,266 assertions in 135 test cases** (up from 1,014 / 103 pre-port;
  includes `tests/slic3rutils/test_design_sketch_tool.cpp`).
- **GUI walkthrough** (throwaway `--datadir`, `cua-driver`, release binary):
  1. Default-off check: with `enable_cad_feature: false`, the Design tab is hidden.
  2. Preferences → General → Features → *CAD feature (experimental)* enabled
     ([01](../assets/20/01-preferences-cad-feature.png)); after restart the Design tab appears
     between Home and Prepare with the dockable sidebar, collapse chevron, ribbon, and
     origin-centered CAD grid ([02](../assets/20/02-design-tab-open.png)).
  3. Created `Sketch 1` on XY plane, drew a corner rectangle, constrained width to `80` mm
     (height `63.16` mm, 8 geometric constraints, 2 DOF)
     ([03](../assets/20/03-sketch-constrained.png)).
  4. Applied a conflicting Vertical constraint on the horizontal top edge: refused cleanly with
     the red status banner **`Constraint rejected (over-constrained)`** and 8 constraints preserved
     ([04](../assets/20/04-overconstraint-refused.png)).
  5. Confirmed `Sketch 1`, extruded `25` mm (`Extrude 2`, `Body 1 — Extrude 2`), orbited to 3/4
     isometric view showing studio face shading and B-rep edges
     ([05](../assets/20/05-extruded-solid.png)).
  6. Saved project via `Ctrl+S` to `t20_cad_project.3mf` (16,002 bytes; confirmed
     `Metadata/orca_cad.bin` = 2,922 bytes inside archive), quit cleanly (`Ctrl+Q`), relaunched,
     reopened `t20_cad_project.3mf` via `Ctrl+O`, and switched to Design: `Sketch 1`, `Extrude 2`,
     and `Body 1 — Extrude 2` (`OK — 12 triangles`) restored intact
     ([06](../assets/20/06-reopened-3mf-design.png)).
  7. Clicked **Commit to Plate**: automatically switched to Prepare with `Design Body` on the
     build plate (`80 × 63.1584 × 25 mm`, `126,317 mm³`, `12 triangles`) as a normal selectable
     object ([07](../assets/20/07-committed-to-plate.png)).
  8. Clean exit; zero CAD, bitmap, or shader errors in the session log.
- **Shipped-binary and package size delta** (`xmake package`, Windows x64 release, vs pre-port
  baseline at `4089ffad92`):

  | Artifact | Pre-port (`4089ffad92`) | Post-port (`6af0b1d8e4`) | Delta |
  |---|---:|---:|---:|
  | `orca-slicer.exe` | 257,536 B | 257,536 B | +0 B |
  | `OrcaSlicer.dll` | 61,300,224 B | 71,767,552 B | +10,467,328 B (+9.98 MiB, +17.1%) |
  | `OrcaSlicer_2.5.0-pnp_windows_x64/` | 18,316 files / 476,953,054 B | 18,407 files / 487,460,520 B | +91 files / +10,507,466 B (+10.02 MiB, +2.20%) |

  (`OrcaSlicer.dll` grows by ~10.0 MiB because linking `GUI/CAD` pulls in both the Design UI and
  the previously unreferenced OCCT/SLVS/libslic3r-CAD symbols.)

### Gaps and observations

- **`--slic3r_cad=n` build was not compiled.** The xmake option and `#ifdef SLIC3R_CAD` guards
  are in place, but only the default `--slic3r_cad=y` configuration was built and tested.
- **Floating / detached sidebar drag-out** and **View → Reset Window Layout** were not clicked
  through (only the docked sidebar and collapse chevron were visually verified).
- **Advanced CAD tools** (revolve, loft, sweep, fillet/chamfer, boolean, pattern, mate connectors,
  STEP/SVG/mesh import into Design, Control → Design preferences) were not individually clicked
  through beyond the required sketch/constrain/over-constrain/extrude/3MF/commit walkthrough.
- **Build-tree `resources/` directory is a copy, not a symlink** in this Windows build tree:
  running the build-tree executable directly required syncing newly added `resources/images/` and
  updated `resources/shaders/` into `build/windows/x64/release/resources/`. `xmake package` copies
  fresh from repo `resources/` automatically.
- **macOS and Linux were not built.**
