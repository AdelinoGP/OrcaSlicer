---
title: Lazy main-window pages
status: closed
type: implementation
assignee: "opencode-agent"
blocked-by: [18, 25]
---

# Lazy main-window pages

## Question

Port upstream's lazy-loaded main-window panels: `66b300987b` #15811 (52 files, +2,044/−492),
plus its in-range follow-ups on `Lazy.*`, `LazyPage.*`, `IdleScheduler.*`, `PrebuildQueue.hpp`
and `StagedBuild.hpp`. The Design tab is built as `LazyPage<DesignPanel>`. Adopted as
groundwork by [ticket 18](18-cad-gui-substrate.md#resolution).

## Known

- `git apply --3way --check` of `66b300987b`'s `src/**` against `pnp/main` leaves conflict
  markers in `Auxiliary.cpp`, `GUI_App.cpp/.hpp`, `MainFrame.cpp/.hpp`, `Monitor.cpp/.hpp`,
  `ParamsPanel.cpp`, `Plater.cpp` and `StatusPanel.cpp/.hpp`. It also edits
  `CAD/DesignPanel.hpp` and `CAD/McpControl.cpp`, which are absent here. Ticket 20 takes those
  files at head.
- It touches the calibration panels, which are a mock in this fork. Make their construction lazy
  without bringing back the generators (rule 3).
- Blocked by [ticket 25](25-printer-agent-ui-core.md) (decided in
  [ticket 16](16-printer-agent-series.md#resolution)) so `MainFrame::show_device` and
  `Plater::on_tab_selection_changing` land in upstream order without a double hand-port.

## Verification

- Build `OrcaSlicer_app_gui` by name, and run `xmake test` (seven suites).
- Walkthrough:
  - Launch, then visit every main tab (Home, Prepare, Preview, Device, Project, Calibration)
    once.
  - Switch language and dark mode while some tabs are not yet built.
- Record a startup-time change only if it is measured.

## Resolution

Resolved 2026-12-02. The subsystem landed as **`a8188ca681`**. The main window builds a tab's
panel on first show and prebuilds the rest from the idle queue; the seven suites are green.

### Prerequisite: the string-based notebook

`66b300987b` is written against upstream's `56c28fc102` (notebook/tabs keyed by stable string
ids) and `1e87d56482`'s `PositionAfter` helper, neither of which this fork had. It still
addressed tabs by the fixed `TabPosition` indices, which shift as soon as `show_device()` inserts
or removes a page. Ported `56c28fc102` essentially whole (16 files; test/CMake hunks excluded),
plus two pieces of `1e87d56482`: `PositionAfter` and the `want_web_device_tab` rule in
`show_device()`. Its `PluginPages`/`AppConfig` simplification is not applicable to this fork. This
prerequisite was not in the ticket's original pick list; it is recorded in the ledger.

**Behaviour change:** with `use_printer_agents` on, a preset that drives the native Bambu device tab
(`use_bbl_device_tab()`) no longer gets the extra `Device (Web)` tab ticket 25 gave it. This follows
upstream, where that second tab would stay empty. It was not click-verified.

### Picks and hand-port divergences

| Upstream | Disposition |
|---|---|
| `66b300987b` #15811 | Adopted, hand-port. `Auxiliary`, `GUI_App`, `MainFrame`, `Monitor`, `ParamsPanel`, `Plater` and `StatusPanel` conflicted; resolved against ticket 25's `show_device` and the string page ids. Test files `test_lazy.cpp`, `test_prebuild_queue.cpp`, `test_staged_build.cpp` taken whole. CAD hunks dropped — ticket 20 supplies `DesignPanel`; `m_plugin_pages` calls dropped (this fork has no `PluginPages`); `ProjectPanel::shutdown()` dropped (the reload task it stops arrives with unpicked `ef4815b26c`); `Plater::remove_dock_panes()` dropped (not a fork method). `ImGuiWrapper::end_frame()` added minimally for the GL prebuild instead of porting `213c6569ab`'s larger render split. `LazyPage`'s default factory became a static member because MSVC rejected the template-parameter lambda in a default argument. |
| `237cd10eb5` #15878 | Adopted, hand-port: GL resources at idle, staged `PartPlate` texture loads, hidden Prepare layout, `Tab` visibility passes and its `IdleScheduler` hunks. The `resources/web/model/index.html` script-order hunk was missed by `a8188ca681` and applied in a follow-up. |
| `3610d8bb35` #16994 | Adopted in a follow-up (`in_nested_loop()`): no prebuild inside `wxYield()` or a modal loop. `a8188ca681` did **not** include it, although this ticket first recorded it as adopted. |
| `38df8022e3` | Adopted via the head `LazyPage::Show` (build before showing on MSW). |
| `e2acd9ec06` #16930 | Not adopted: the UV-editor lazy build and refresh shortcuts are separate startup work, not a main-window page. |

### Verification

- `xmake build -j6 OrcaSlicer_app_gui` green (`build ok`; final incremental pass 342.641 s).
- `xmake test -j6`: **7/7 suites passed, 0 failed** (64.391 s). The three new files contribute
  **124 assertions in 26 cases** (`[Lazy]` 59/13, `[StagedBuild]` 34/5, `[PrebuildQueue]` 31/8).
- Live walkthrough of the build tree, throwaway `--datadir`:
  - Home, Prepare, Preview, Device (legacy web) and Project visited once in light mode —
    [01](../assets/21/01-home.png), [02](../assets/21/02-prepare.png),
    [03](../assets/21/03-preview.png), [04](../assets/21/04-device-web.png),
    [05](../assets/21/05-project.png).
  - Dark mode toggled in Preferences; Home and Prepare render dark
    ([09](../assets/21/09-dark-home.png)).
  - Language switched to French through Preferences, recreating the GUI. The new frame's
    prebuild queue is logged, and Home/Device(web)/Project complete from it; the French dark
    Prepare, Device and Project are [06](../assets/21/06-dark-french-prepare.png),
    [07](../assets/21/07-dark-french-device.png), [08](../assets/21/08-dark-french-project.png).
  - Log evidence: `Lazy::ensure: built home on demand, 1 unit(s) in 14 ms`; the idle queue lists
    `gl_resources, settings_page, prepare_layout, home, monitor, calibration, multi_device,
    monitor_web, project, compare_presets`.
- **Gap:** the Calibration tab never appeared in this environment. The configured Anet/Voron
  printer has no Bambu device tab, and loading a Bambu project kept the web Device layout
  (`use_bbl_device_tab()` stayed false for the project-embedded preset). `calibration` is
  nevertheless registered in the prebuild queue and skipped while out of the book, which is the
  lazy-page path that matters here; the click-through of that page remains unverified.
- Startup time was **not measured**, so no startup delta is claimed.

### Follow-up verification (2026-12-02)

After applying the `3610d8bb35` guard and the `index.html` hunk:

- `xmake build -j6 OrcaSlicer_app_gui` green; `xmake test -j6` 7/7 suites passed.
- Launched with an empty `--datadir`. The prebuild queue was logged at 03:01:26 and no task
  completed while the setup wizard and then the new-version dialog were open. The first completion
  (`gl_resources`) came at 03:02:03, after both were closed, followed by `settings_page`,
  `prepare_layout`, `monitor_web`, `project` and `compare_presets`.
- The `index.html` script order was **not** checked visually. The build copies `resources/` only
  when the destination is absent, so an existing build tree keeps the old file.
