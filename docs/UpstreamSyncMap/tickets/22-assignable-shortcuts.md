---
title: Assignable keyboard shortcuts
status: closed
type: implementation
assignee: "Adelino Penedo"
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

## Resolution

Resolved 2026-12-03; landed as **`0096d7da01`**. Keys are now looked up in one `ShortcutRegistry` (`Shortcuts.cpp`,
`KeyChord.cpp`) and can be rebound under Preferences → Control → Keyboard → *Keyboard shortcuts*.
Bindings persist in the `shortcuts` section of `OrcaSlicer.conf`. Per-pick dispositions are in
[the ledger](../ledger.md#ticket-22--assignable-keyboard-shortcuts-closed-2026-12-03).

### Decisions

- **`GoToDesign` lands now, compiled out.** Upstream already guards it with `#ifdef SLIC3R_CAD`
  (from `42608687e5`). This fork does not define that macro until ticket 20, so the entry, its
  table row and its `MainFrame` case cost nothing now and turn on with the Design tab.
- **Speed Dial and Publish 3MF are dropped from the registry.** Neither exists in this fork, so
  `SpeedDial`, `Publish3mf`, the *Speed Dial* dialog section and `focus_keeps_space()` are removed
  from every pick that carries them. The test that exempted Speed Dial's bare Space now checks
  every Global binding, which makes it stricter.
- **The belt toggle joins the registry.** #15706 removes the canvas key switch where ticket 10's
  `B` toggle lived. Following upstream `e8a499df7b`, it becomes `ToggleBeltRawGcode` (Preview, `B`)
  and calls the fork's own `toggle_belt_show_designed()` / `refresh_belt_view()`.
- **Minimal i18n shim.** `_L_CONTEXT`/`_u8L_CONTEXT` were added to `I18N.hpp` as aliases of the
  existing contextual `translate` calls. They come from the unpicked `d6cb667b89`.

### Verification

- `xmake build -j6 OrcaSlicer_app_gui`: `build ok` (657.672 s, full rebuild).
- `xmake test -j6`: **7/7 suites passed** (69.515 s). `[Shortcuts]` 376 assertions in 23 cases;
  `[ImGuiWrapper]` 14 assertions in 3 cases (new `test_imgui_wrapper.cpp`).
- Walkthrough of the build tree with a throwaway copy of the configured walkthrough datadir
  (Anet/Voron, dark mode):
  - The default `Ctrl+P` opened Preferences. Control → Keyboard → *Edit…* opened the dialog on
    its Global page, with Speed Dial and Publish absent ([01](../assets/22/01-shortcuts-dialog-global.png)).
  - Rebound *Go to the Preview tab* (unbound by default) to `F3`
    ([02](../assets/22/02-capture-f3.png), [03](../assets/22/03-rebound-preview-f3.png)).
    `OrcaSlicer.conf` immediately held `"go_to_preview": "F3"`.
  - `Ctrl+Q` (new `Quit` shortcut) closed the app, exit code 0. After a relaunch, `F3` on the
    Prepare canvas switched to Preview ([04](../assets/22/04-after-restart-f3-preview.png)): the
    binding persists and fires.
  - Defaults still behave: `Tab` on the Preview canvas returned to Prepare
    ([05](../assets/22/05-tab-preview-to-prepare.png)); `?` on the Prepare canvas opened the
    dialog on its Prepare page ([06](../assets/22/06-question-mark-prepare-page.png)); the Preview
    page lists *Show raw G-code (belt only)* on `B` ([07](../assets/22/07-preview-page-belt-b.png)).
- **Gaps / observations, not fixed here:**
  - The belt toggle itself was not pressed on a belt printer (none configured). Only its dialog
    row is verified.
  - Global shortcuts do not fire while the Home web page has keyboard focus (`F3` on Home did
    nothing). Upstream documents this in `af16875afb`: CHAR_HOOK gets no keys while a web page
    has focus.
  - In dark mode, the capture dialog's hint line ("Use Ctrl or Alt, or a key that does not type a
    character.") is in the UI tree but not visible on screen. This is cosmetic and was not
    investigated.
  - After scrolling Preferences → Control, the *Left Mouse Drag* combo was once drawn empty. This
    was seen once and not reproduced or investigated.
  - macOS/Linux paths (`RawCtrl`, the Cmd+Tab exception) were not built.
