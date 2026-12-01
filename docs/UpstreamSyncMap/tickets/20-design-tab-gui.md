---
title: Design tab GUI port
status: open
type: implementation
assignee: ""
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
