---
title: Orca compatibility adapter separation and dual-layer preview contract
status: closed
type: grilling
assignee: gemini-helium + user (HITL grilling)
blocked-by: [01, 04]
---

## Question

How should `pinch_n_print_cli` cleanly separate shared **Format Importers** (Orca/Bambu 3MF archive loading) from Orca GUI quirks (a dedicated **Frontend Compatibility Adapter**), AND define the dual-layer custom extrusion-role + frontend-neutral preview/overlay contract consumed by both `Orca(pnp_gui)` and `pnp-web`?

Grounded by [Backend coupling, schema metadata, and wasm32 blocker audit](01-backend-coupling-and-wasm32-audit.md) and [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), settle and build:

- **Format Importer vs. Orca Compatibility Adapter boundary**:
  - Keep Orca/Bambu 3MF archive reading (`project_settings.config`, `model_settings.config`, `layer_config_ranges.xml`, paint attributes) in the shared **Format Importer** layer so `pnp-web` and other frontends can load user `.3mf` files directly.
  - Extract Orca GUI quirks out of core crates (`slicer-gcode`, `slicer-config`, `slicer-runtime`) into an isolated **Frontend Compatibility Adapter** crate/module (e.g., `slicer-adapter-orca`, selected via frontend profile/flag): `; OrcaSlicer-compatible` producer preamble, `>= 80` config-block key padding, `printer_model = Generic PNP Printer` spoof, Orca alias/enum appendix remaps, and declarative Orca-to-PnP config translation metadata where appropriate.
- **Dual-layer custom extrusion roles & preview/overlay contract**:
  - **Layer 1 (Standard G-code)**: Stop collapsing `ExtrusionRole::Custom(name)` to anonymous `;TYPE:Custom`; preserve structured role identities (`;TYPE:Custom:<id>` or canonical role table in header comments with display label + default RGB color) while letting the Orca-compat emitter profile remain parseable by Orca.
  - **Layer 2 (Frontend-neutral preview/overlay IR)**: Define a versioned, transport-agnostic preview/overlay payload exposed through `slicer-frontend` carrying custom role definitions (id, display name, default RGB color, owning module), toolpath/layer preview summaries or structured toolpath chunks (for `pnp-web` without fragile G-code scraping), and module-contributed 3D diagnostic/support overlays (unifying/extending `support-preview` and `visual-debug`).

Deliverable: Isolated Orca compatibility adapter + clean core G-code emitter + dual-layer custom-role & preview/overlay contract in `pinch_n_print_cli`, covered by contract and golden tests verifying zero Orca-only leakage in neutral mode and full backward compatibility in Orca-compat mode.

## Resolution (HITL Grilling, 2026-12-26)

1. **Feature-flagged submodule (no extra crate)**: Isolate Orca GUI quirks (`; OrcaSlicer-compatible` preamble, `>= 80` config-block padding, `printer_model` spoof, enum/alias remaps) inside a feature-flagged submodule (`slicer-gcode::compat::orca`, plus a pure Orca key/enum normalization hook for 3MF import) selected via `compat_profile` (defaulting to `orca` on legacy `pnp_cli slice` and `neutral` on `slicer-frontend` RPC / `pnp-wasm`), rather than creating a separate crate.
2. **Layer 1 standard G-code custom roles**: Emit `;TYPE:Custom:<id>` plus a compact header role-table comment (display label + default RGB color) in both `neutral` and `orca` modes so updated `Orca(pnp_gui)`/`libvgcode` renders them dynamically while older Orca falls back cleanly.
3. **Layer 2 versioned Preview/Overlay IR (`preview-ir` `1.0.0`)**: Expose a frontend-neutral preview/overlay payload through `slicer-frontend` carrying `custom_roles[]` (`id`, `label`, `rgb`, `owner_module`), structured per-layer toolpath buffers (so `pnp-web` renders 3D toolpaths directly without scraping G-code text), and unified 3D `overlays[]` subsuming `support-preview` and `visual-debug`.
4. **Shared 3MF Format Importer**: Keep `.3mf` archive reading (`project_settings.config`, `model_settings.config`, `layer_config_ranges.xml`, paint attributes) with `&[u8]` in-memory entry points inside shared `slicer-model-io`, invoking the pure Orca key/enum normalization hook only when importing Orca 3MFs.
