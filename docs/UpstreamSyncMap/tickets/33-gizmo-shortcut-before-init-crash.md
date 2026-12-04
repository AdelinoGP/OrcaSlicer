---
title: Key press before the 3D view initializes crashes in open_gizmo_by_shortcut
status: open
type: implementation
assignee: ""
blocked-by: []
---

# Key press before the 3D view initializes crashes in `open_gizmo_by_shortcut`

## Question

Fix an access violation when a key reaches the 3D canvas before its gizmos are created. Seen once
during the [ticket 31](31-xmake-default-target-and-resources-refresh.md) launch check (build
`e479520099`, first run with an empty `--datadir`), a few seconds after the main window appeared.
No input was sent by the agent, so the key most likely came from the desktop user.

Crash log stack: `GLCanvas3D::on_key` -> `handle_shortcut` ->
`GLGizmosManager::open_gizmo_by_shortcut`, `c0000005` reading address `0x50`.

## Root cause

`GLGizmosManager::open_gizmo_by_shortcut` reads `m_gizmos[Emboss]`, but `m_gizmos` is filled by
`GLGizmosManager::init()` at the canvas's first GL initialization. `Emboss` is index 10, which
matches the `0x50` read. Upstream head `808dd7dff8` guards with `!m_enabled || m_gizmos.empty()`;
the fork's hand port in `0096d7da01` ([ticket 22](22-assignable-shortcuts.md)) has only
`!m_enabled`.

## Scope

1. Restore the `m_gizmos.empty()` guard.
2. Check the rest of the `0096d7da01` hand port for other dropped guards on the key path.

## Verification

1. `xmake -j2` green, `xmake test` 7/7.
2. Reproduce first: press a shortcut key before opening the Prepare page, then confirm the fixed
   build survives it.

## Done when

The key press is ignored instead of crashing, and the fix is committed on `pnp/main`.
