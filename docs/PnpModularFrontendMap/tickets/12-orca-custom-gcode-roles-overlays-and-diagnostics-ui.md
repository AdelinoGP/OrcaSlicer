---
title: Orca dynamic custom G-code roles, 3D overlays, visual-debug, and slicer-report UI
status: open
type: grilling
assignee:
blocked-by: [02, 06]
---

## Question

How should `Orca(pnp_gui)` extend its G-code preview pipeline (`GCodeProcessor`, `libvgcode`, `GCodeViewer`) to render dynamic custom module extrusion roles/colors and frontend-neutral 3D overlays, AND surface PnP's `visual-debug` and HTML/JSON `slicer-report` / diagnostics natively?

Grounded by [Orca PnP gap, live-reload, override, and libvgcode audit](02-orca-pnp-gap-and-surface-inventory.md) and [Orca compatibility adapter separation and dual-layer preview contract](06-orca-adapter-separation-and-dual-preview-contract.md), settle and build:

- **Dynamic custom extrusion roles & colors**:
  - Extend `ExtrusionRole` / `GCodeProcessor` / `LibVGCodeWrapper` / `src/libvgcode/` / `GCodeViewer` (replacing fixed `std::array<..., 20>` role tables with dynamic custom-role slots up to 255 or a sidecar role table) so any module-emitted `Custom:<id>` role displays with its declared name, default RGB color, visibility toggle, and legend entry instead of collapsing to `Unknown`.
- **Module-contributed 3D overlays**:
  - Generalize `PnpSupportPreview`'s GL overlay rendering to consume the frontend-neutral preview/overlay payload from [Orca compatibility adapter separation and dual-layer preview contract](06-orca-adapter-separation-and-dual-preview-contract.md) (supporting multiple named overlay buckets/colors and layer visibility).
- **Native `visual-debug` and `slicer-report` / diagnostics UI**:
  - Add clean GUI affordances in `Orca(pnp_gui)` to inspect PnP slice diagnostics, open/view the generated self-contained HTML `slicer-report` (via `wxWebView` or system browser), run `pnp_cli module diagnose` with structured feedback, and invoke/display `visual-debug` views (e.g., filled areas, diagnostic overlays, preparation geometry) for the current plate/layer.

Deliverable: Commits in `Orca(pnp_gui)` + Catch2 tests covering dynamic custom-role parsing, `libvgcode` role table/visibility/color handling, overlay mesh building, and diagnostics/report invocation.
