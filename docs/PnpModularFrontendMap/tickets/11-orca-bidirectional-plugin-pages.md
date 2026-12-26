---
title: Bidirectional schema-validated config patches from sandboxed plugin pages
status: open
type: grilling
assignee:
blocked-by: [02, 04, 09]
---

## Question

How should sandboxed module-contributed HTML `[[pages]]` (`PnpPluginPageDialog` in `Orca(pnp_gui)` using `wxWebView`, plus the matching frontend-neutral JS bridge contract for future `<iframe>` hosts like `pnp-web`) allow a module's custom UI page to both read `pageData` and submit schema-validated config patches back to the frontend safely?

Grounded by [Orca PnP gap, live-reload, override, and libvgcode audit](02-orca-pnp-gap-and-surface-inventory.md), [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), and [Orca live plugin lifecycle, all pipeline stages, and unsealed config registry](09-orca-live-plugin-lifecycle-and-unsealed-registry.md), settle and build:

- **Frontend-neutral `window.pnpPlugin` JS bridge contract**:
  - Extend the existing `window.pnpPlugin.pageData(pageId, request)` bridge with a canonical read/write surface (e.g., `getConfig(keys?)`, `proposeConfigPatch(patch)` / `subscribeConfigChanged(...)`), documented as a single contract usable identically by `wxWebView` in Orca and sandboxed `<iframe>` hosts in `pnp-web`.
- **Security, scope, and validation invariants**:
  - Keep strict CSP (`default-src 'none'; script-src 'self'; ...; connect-src 'none'`), off-origin navigation veto, and live `.pnp-audit.json` re-verification before dispatch.
  - Decide ownership/permission rules for config patches: may a plugin page patch only keys owned by its own module (default), or declared keys with explicit user confirmation/preview? Reject unknown, out-of-range, or type-invalid keys against the live **Canonical Schema** before mutating frontend state.
- **Orca UI integration**:
  - Apply accepted patches through Orca's normal preset/config mutation path so dirty indicators, undo/redo, modified-state colors, and active settings tabs update immediately.
  - Support opening `[[pages]]` cleanly from both the Module/Plugin Manager and relevant module settings sections.

Deliverable: Versioned JS bridge contract spec + `PnpPluginPageDialog` implementation in `Orca(pnp_gui)` + automated tests verifying schema validation, ownership guard, CSP preservation, and dirty/undo state on patch application.
