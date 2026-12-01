---
title: Assignable keyboard shortcuts
status: open
type: implementation
assignee: ""
blocked-by: [21]
---

# Assignable keyboard shortcuts

## Question

Port upstream's assignable keyboard shortcuts: `824b216f18` #15706 (52 files, +2,663/−1,277),
plus the in-range follow-ups on `Shortcuts.cpp` (15 commits) and `KeyChord.*` (4). The Design
tab uses the `Shortcut` registry and `Shortcut::GoToDesign`. Adopted as groundwork by
[ticket 18](18-cad-gui-substrate.md#resolution).

## Known

- `git apply --3way --check` of `824b216f18`'s `src/**` leaves conflict markers in
  `GLCanvas3D.cpp/.hpp`, `GUI_App.cpp`, `GUI_Factories.cpp`, `KBShortcutsDialog.cpp`,
  `MainFrame.cpp`, `Plater.cpp` and `Preferences.cpp`.
- It edits two SLA files removed under rule 3 (`GLGizmoHollow.cpp`, `GLGizmoSlaSupports.cpp`)
  and `NativeCommands.cpp`, which is absent here. Drop those hunks and record them in the ledger.
- `Shortcut::GoToDesign` points at a tab that does not exist until ticket 20. Decide whether it
  lands now as an inactive entry or waits for ticket 20.

## Verification

- Build `OrcaSlicer_app_gui` by name, and run `xmake test` (seven suites).
- Walkthrough:
  - Rebind one shortcut in Preferences, restart, and confirm the binding persists and fires.
  - Confirm the default bindings behave as before; `KBShortcutsDialog` lists them.
