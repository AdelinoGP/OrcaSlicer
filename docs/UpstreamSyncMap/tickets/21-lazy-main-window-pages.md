---
title: Lazy main-window pages
status: open
type: implementation
assignee: ""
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
