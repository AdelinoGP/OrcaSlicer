---
title: DeviceCore follow-ups — agent isolation and later device fixes
status: closed
type: implementation
assignee: "claude-agent"
blocked-by: [13]
---

# DeviceCore follow-ups — agent isolation and later device fixes

## Question

Ticket 13 landed upstream PR #14837 (`edab1c0dc1`), the July Bambu device resync. Which of the
DeviceCore-path commits that landed upstream **after** that PR should follow it, and how should
each one land on top of it?

Graduated from [ticket 13](13-devicecore.md#remainder). None of these has been checked for
applicability. Re-run the ledger method (`git apply --3way --check`, then look for markers) on
each commit against `pnp/main` after ticket 13.

## Candidates

| Group | SHAs | Note |
|---|---|---|
| Agent-isolation series | `1534268183`, `159e577543`, `38f5c84e7f`, `aae83220f1`, `e9d421050e`, `4aa0e1d60b` | Device and access-code changes with no `src/slic3r/plugin/**` paths. They may still assume `a5413efc37`'s agent refactor, which went to ticket 11; check before taking any of them |
| Startup / Device tab | `176bb6062f` (LAN startup crash), `a5be8075e9` (no auto-connect on tab entry), `b86501cd3c` (dev-mode dialog spam), `8d528b2a8f` (printer switch) | `176bb6062f` and `8d528b2a8f` come from the ledger's deferred list |
| LAN / auth | `96d7742974` (per-printer CA), `a8a597c6d5` (LAN drop when cloud connects), `188782518d` (bind by entered address), `de3af0b7de` (Moonraker trusted-client auth) | Touch the agent layer; check against ticket 11's scope |
| AMS / send | `913c622574` (remember last printer, keep AMS-synced filaments), `a5210459ee` (AMS type in settings), `b6ca378b23` (Qidi Box mapping) | |
| macOS only | `f7f0c82abb` (dark-theme backgrounds) | Unverifiable here; the hunks are guarded by `__APPLE__` |

## Verification

Use the same standard as ticket 13: build `OrcaSlicer_app_gui` explicitly (a bare `xmake -j2` is
a no-op on Windows, see ticket 13), run `xmake test` (7 suites), and do a startup and Device-tab
walkthrough. Name which drivers were checked against stubs and which against hardware.

## Resolution

Resolved 2026-11-30. **13 commits landed** on `pnp/main`: 10 of the 18 candidates (one of them
partial) and 3 additions. **2 rejected, 6 deferred** to the new
[ticket 16](16-printer-agent-series.md). The per-SHA table is in the
[ledger](../ledger.md#ticket-15--devicecore-follow-ups).

### Landed

| Upstream | Landed as | How |
|---|---|---|
| `f7f0c82abb` dark-theme backgrounds | `9ace75112a` | CLEAN |
| `176bb6062f` LAN startup use-after-free | `18080919c9` | CLEAN |
| `b86501cd3c` dev-mode dialog latched | `b31e580216` | CLEAN |
| `8d528b2a8f` printer-switch crash | `37018ee7fb` | CLEAN |
| `a5be8075e9` no LAN auto-connect on Device tab entry | `b0a1348e9a` | CLEAN |
| `a5210459ee` AMS type combo ordered | `feffa5f3a9` | hand-port, context only |
| `188782518d` bind by entered address | `86ab0703a7` | hand-port: C11 check uses the live agent, not `printer_agent_id` |
| `a8a597c6d5` LAN session kept on cloud connect | `792ecef383` | hand-port, insertion point only |
| `4aa0e1d60b` filament ids translated at the printer boundary | `3b8ea74b88` | hand-port: five `start_*` bodies instead of `dispatch_start`; map taken at head |
| `506dd497db` (added) nozzle-rack `cate`/`fila_id` keys | `21a4c171f6` | include-only conflict |
| `a3e4841796` (added) colour codes by Bambu id | `84305227fa` | include-only conflict |
| `913c622574` AMS-synced filaments kept across restarts | `fb534fde5b` | **partial**: the remember-last-printer half goes to ticket 16 |
| `32b1e69fdd` (added) `AppConfig::set(…, const char*)`, section-scoped `get_bool` | `4ae0d50143` | prerequisite of the `913c622574` test |

### What the survey got wrong

- **`4aa0e1d60b` was a live regression fix, not a follow-up.** Ticket 03's vendor snapshot
  brought upstream's content-addressed filament ids: `Bambu PLA Basic @base` is `OFoiVqVM`
  here, and it was `GFA00` at `pnp-fork-base`. The translation runtime did not come with it.
  Until `3b8ea74b88`, this fork sent Orca ids to Bambu printers and the AMS, and could not match
  an AMS tray's Bambu id to a preset. Two later upstream fixes to the same translator
  (`506dd497db`, `a3e4841796`) were needed as well.
- **`f7f0c82abb` is not `__APPLE__`-only.** Its `Plater.cpp` chip colours, the `SelectMachine.cpp`
  timelapse popup and the `sys_color_changed` re-apply also run on Windows.
- **The "agent-isolation series" is three upstream PRs.** #15111 (printer-agent UI, never
  ticketed), #15134 (access codes) and #15147 (per-agent devices). `1534268183` and `38f5c84e7f`
  are branch commits inside #15111. `aae83220f1` is inside #15134's squash `e9d421050e`.
  `159e577543` is #15147. None of them lands without #15111, so they graduate to ticket 16 as
  one decision rather than six picks.

### Rejected

- `1534268183`: wires Python `plugin_mgr` load/unload callbacks (rejected in ticket 11), and its
  agent-swap reset is #15111's `set_live_printer_agent`.
- `38f5c84e7f`: the #15111-branch twin of `a5be8075e9`, which landed. Its only difference is
  #15111's "no first-machine fallback".

### Verification

- **Build:** `xmake build -j2 OrcaSlicer_app_gui`, green. It was rebuilt after the last source
  commit (`4ae0d50143`).
- **Tests:** `xmake test` 7/7, 0 failures. New cases:
  - `slic3rutils_tests "[BambuFilamentIds]"`: 24 assertions in 3 cases.
  - `libslic3r_tests "Installed slot filaments keep their slots when selections reload"`:
    3 assertions.
  - `libslic3r_tests "[AppConfig][Regression]"`: 6 assertions in 3 cases.
  - The slot-filament test first failed on its "before" baseline. Root cause:
    `set("presets", "machine", "Test Printer")` bound to `AppConfig::set(…, bool)` and stored
    `"true"`. That is the defect `32b1e69fdd` fixes; with it, the test passes unmodified.
- **Walkthrough** on a throwaway `--datadir` (ticket 13's datadir, with the 02.08.01.60
  plug-in). The fixture seeded three `local_machines` entries with no access code at TEST-NET
  addresses (`192.0.2.10–12`, unroutable):
  1. **Startup with saved LAN printers lacking access** (`176bb6062f`). The main window came up.
     12 s after launch the config was rewritten with all three entries erased. That is the
     erase-while-iterating path the pick fixes, and the run did not crash.
  2. **Device tab** shows "No printer" and Network plug-in v02.08.01.60. No LAN printer was
     auto-connected (`a5be8075e9`) ([01](../assets/15/01-device-tab-seeded-lan-printers.png)).
  3. **Exit** is clean (`~GUI_App: exit`). The log has 0 `[error]` lines, and no new crash dump
     was written (the newest in `CrashDumps` dates from 2026-11-26).
  4. The build-tree `resources/` copy was stale again (ticket 13's finding):
     `bambu_filament_ids.json` was copied in by hand before the run.
- **Second walkthrough, dark theme on Windows** (`f7f0c82abb`): H2D preset, `dark_color_mode=1`.
  1. Prepare's Left/Right Nozzle title chips render on the dark card. Before the pick they were
     `*wxWHITE` on Windows ([02](../assets/15/02-dark-extruder-cards.png)).
  2. Preferences → Enable dark Mode off, live: the chips turn white with grey labels
     ([03](../assets/15/03-light-after-live-switch.png)).
  3. Back on, live: the chips turn dark again ([04](../assets/15/04-dark-after-live-switch.png)).
     This is the `Sidebar::sys_color_changed` re-apply the pick adds.
  4. The Device tab printer picker opens and renders dark. "My Device" lists no stale entries
     ([05](../assets/15/05-printer-picker-no-seeded-lan.png)). This datadir was copied after
     run 1 had already erased the seeded entries, so the picker is not separate evidence of
     the erase. The popup only opens for a real OS-pointer hover plus click
     (`cua-driver` desktop scope); a synthetic window click does not open it.
  5. Exit is clean, with no new crash dump. The log has three
     `PartPlate::calc_exclude_triangles: Unable to create exclude triangles` errors on the H2D
     plate. No ticket 15 pick touches `PartPlate`, so they are not attributed here; they were
     not checked against a pre-change build.

### Gaps

- **No printer hardware and no stub.** Nothing was checked against these: the filament-id
  translation on live MQTT/print traffic (unit-tested only), the AMS type combo, the dev-mode
  dialog latch, the cloud-connect LAN reselect, Moonraker bind-by-address, the printer-switch
  crash, and AMS-sync slot persistence across a real restart.
- **Dark theme:** the `SelectMachine` timelapse-storage popup and the HMS / firmware panels were
  not opened (they need a selected printer). macOS is unverifiable here.
- Found, not fixed: on Windows, `AppConfig::load` does `total_string.substr(last_pos+2)` after
  the final `}`. A conf that ends at `}` with no trailing checksum line therefore aborts startup
  with "invalid string position". The code dates from the BambuStudio import (`1555904bef`)
  and is unchanged at upstream head. Only a hand-edited conf reaches it. See Out of scope on
  the map.
