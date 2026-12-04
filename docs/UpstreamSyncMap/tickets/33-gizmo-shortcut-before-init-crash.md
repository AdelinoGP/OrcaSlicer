---
title: Key press before the 3D view initializes crashes in open_gizmo_by_shortcut
status: closed
type: implementation
assignee: "claude-code"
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
matches the `0x50` read.

## Scope

1. Guard the gizmo list on this path.
2. Check other keys on the pre-initialization canvas for the same hazard.

## Verification

1. `xmake -j2` green, `xmake test` 7/7.
2. Reproduce first: press a shortcut key before opening the Prepare page, then confirm the fixed
   build survives it.

## Done when

The key press is ignored instead of crashing, and the fix is committed on `pnp/main`.

## Answer

**Correction.** This ticket first said the ticket 22 hand port dropped upstream's guard. It did
not: upstream's `824b216f18` has the same unguarded read. The guard is a later upstream fix,
`a28c9c3a82` (#16268), which the survey had not picked up.

**Fix.** `git cherry-pick -x a28c9c3a82`, clean, landed `b6de2fca5e`. `reset_all_states`,
`open_gizmo`, `open_gizmo_by_shortcut` and `activate_gizmo` return early on an empty list.

### Verification

Windows x64, build tree, scratch `--datadir`.

- Reproduced before the fix: `M` posted to the three unrendered `wxGLCanvas` windows crashed with
  the same `c0000005`, `0x50` and stack.
- After the fix the same post is survived, and so is a further sweep of 72 unmodified keys
  (letters, digits, navigation, editing, function and punctuation keys):
  [running-after-key-sweep.png](../assets/33/running-after-key-sweep.png).
- `xmake -j4` green; `xmake test` 7/7.

### Gaps

- No automated test: `GLGizmosManager` needs a live canvas.
- Modified chords were not posted. Opening a gizmo by shortcut after initialization was not
  walked; the new guards act only on an empty list.
- The gizmo-init-failure path named by upstream was not forced.
