---
title: CAD GUI substrate — adopt or hand-port around
status: closed
type: grilling
assignee: "claude-agent"
blocked-by: [14]
---

# CAD GUI substrate — adopt or hand-port around

## Question

The Design tab's GUI is built on upstream features this base does not have. For each one,
decide whether to adopt it as a feature in its own right (rule 2: features enter only through a
ticket), or to hand-port the Design seams around its absence. Graduated from
[ticket 14](14-design-cad.md#resolution). Also settle the experimental gate and `McpControl`,
which ticket 14 said both to keep and to drop.

## Resolution

Resolved 2026-11-30, grilling with the user. **All three upstream features are adopted as tickets
of their own.** They run in order, and all three ride in **PR C** with the CAD work.

| Substrate | Disposition |
|---|---|
| Lazy main-window pages `66b300987b` #15811 | **Adopt:** [ticket 21](21-lazy-main-window-pages.md). Ticket 13 had deferred it as "not a DeviceCore feature". |
| Assignable shortcuts `824b216f18` #15706 + follow-ups | **Adopt:** [ticket 22](22-assignable-shortcuts.md), blocked by 21. Both conflict in `MainFrame`, `GUI_App` and `Plater`, so they run one after the other to avoid a double hand-port. |
| Keep body names on import `fa5f7e3db4` #17050 | **Adopt:** [ticket 23](23-import-body-names.md), blocked by 22. Its in-range precondition `d0966a0502` #16840 (brings `ProjectStrategy.hpp`) is picked inside the same ticket, the way ticket 02 carried `92ab583ecc`. |
| Dockable sidebar `d47fb804c3` (`AuiMgr`) | **Inside [ticket 20](20-design-tab-gui.md).** It is a CAD-series commit. Its `GLCanvas3D`/`GLToolbar`/`MainFrame`/`Plater` hunks are seams like the others. |
| Experimental gate `0fc62d03b9`, `e0410db22e` | **Keep both.** Port upstream's Preferences toggle "CAD feature (experimental)", off by default. Add an xmake `option("slic3r_cad")`, default on, that defines `SLIC3R_CAD`. This is upstream's own experimental flag, not a gate against a PNP gap, so rule 10 does not apply. |
| `McpControl` | **Port as-is.** Its transport is POSIX Unix sockets (`#ifndef _WIN32`), so it compiles to a stub on Windows and opens elsewhere only when `ORCA_CAD_MCP` is set. `DesignPanel` and `MainFrame` then land verbatim. |
