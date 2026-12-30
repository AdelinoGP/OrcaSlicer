---
title: pnp-web proving-ground vertical slice and sibling Wayfinder map handoff
status: closed
type: prototype
assignee:
blocked-by: [05, 06, 07, 13]
---

## Question

How should the `D:\slicerProject\pnp-web` proving-ground vertical slice present the full `slicer-frontend` contract — schema-driven settings, module/claim selection, PnP profile selection (plus Orca profile import), and 3D toolpath & custom-role preview — and what exact sibling Wayfinder map should `pnp-web` inherit for the remaining full web-slicer features?

Grounded by [Generic module enable-disable and role-claim holder resolution](05-generic-module-lifecycle-and-claim-resolution.md), [Orca compatibility adapter separation and dual-layer preview contract](06-orca-adapter-separation-and-dual-preview-contract.md), [Frontend-neutral PnP profile engine and Orca profile importer](07-pnp-profile-engine-and-orca-importer.md), and [pnp-web stack selection, repo bootstrap, and multi-threaded pnp-wasm worker slice](13-pnp-web-stack-and-bootstrap.md), prototype, iterate with the user, and build:

- **Schema-driven settings UI**: Generate grouped, typed controls directly from `slicer-frontend`'s **Canonical Schema** (`value_labels`, units, ranges, scopes, advanced/expert tiers, placement hints) with zero hardcoded setting lists.
- **Module & Role Claim picker**: Consume the **Module Catalog** to toggle optional **Integrated Modules** and pick holders for contested **Role Claims** dynamically, updating the generated settings surface live.
- **Profile selector & Orca import**: Load the embedded starter PnP **Profiles** (printer/filament/process) and allow importing an Orca profile JSON or `.3mf` project via `slicer-frontend`.
- **3D toolpath & custom-role preview**: Render the loaded mesh and sliced toolpaths (with layer slider, custom module extrusion-role legend/colors/toggles, and 3D overlays from the frontend-neutral preview contract) alongside live slice progress/cancel and G-code export.
- **Parity proof & sibling map handoff**: Verify the same `slicer-frontend` contract drives both `Orca(pnp_gui)` and `pnp-web` cleanly, then chart the sibling Wayfinder map inside `D:\slicerProject\pnp-web\docs\` covering the graduated full web-slicer features (plate arrangement, transform/paint/support gizmos, full preset CRUD/library, interactive SCAD editor, `<iframe>` plugin-page bridge).

Deliverable: Working proving-ground vertical slice in `D:\slicerProject\pnp-web` with screenshot/browser verification, plus the charted sibling Wayfinder map in `D:\slicerProject\pnp-web`.
