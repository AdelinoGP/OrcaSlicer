---
title: DeviceCore / printer agent
status: closed
type: implementation
assignee: "Adelino Penedo"
blocked-by: []
---

# DeviceCore / printer agent

## Question

Take upstream's 110 commits of printer-agent and `DeviceCore` work: 94 files, +6,931/−1,409,
17 of them new (13 `DeviceCore`, 4 `DeviceTab`).

The fork is unusually well placed for this port and should take it early among the features: it
already ships 56 `DeviceCore` files, and diverges from the fork base by only **three** files
(+2/−67). There is no removed-core dependency — `DevCalib.cpp:9` and `DevNozzleSystem.cpp:14`
include `libslic3r/PrintConfig.hpp` and nothing from `Print`/`GCode`/`SLAPrint`. The cost is not
portability; it is steady churn across `GUI_App.cpp` (30 commits), `SelectMachine.cpp` (27),
`Plater.cpp` (24), `Preset.cpp` (17), `Tab.cpp` (16).

## Scope

| Piece | Notes |
|---|---|
| 13 new `DeviceCore` files | Mostly additive — the cheapest half |
| 4 new `DeviceTab` files | Device tab surfaces the fork already ships |
| Per-driver deltas | `SelectMachine.cpp`, `Preset.cpp`, `PresetBundle.cpp` changes are hand-ported; they are preset-selection logic, not network code |
| `GUI_App.cpp` / `MainFrame.cpp` wiring | The permanent fork-side diff |

Interaction with ticket 02: `e40030cf81` (network JSON hardening) touches the same six drivers.
Land ticket 02 first, then this ticket, so the hardening is in place before the drivers change
shape. Re-run `git apply --check` per pick at that point rather than trusting the 2026-11-25
survey.

## Sequencing

1. Ticket 01 and 02 first (hardening), so driver code is hardened before it moves.
2. New files, then per-driver deltas, then `GUI_App`/`MainFrame` wiring.
3. Every `Plater.cpp`, `Tab.cpp`, `Preset.cpp` hunk is hand-ported and documented.

## Verification

1. Build and `xmake test` green.
2. Walkthrough, screenshots:
   - Device tab lists a discovered LAN printer.
   - Printer switch does not misroute the device view.
   - Per-driver status surfaces (Duet, ESP3D, Flashforge, MKS, PrintHost) still parse their
     responses; use stubs for the ones no hardware is present for.
   - `SelectMachine` flows: selecting a machine preset updates device configuration without crash.
3. State in the PR body which drivers were checked against real hardware and which against stubs.
   Do not imply hardware coverage that did not happen.

## Risks

- 110 commits across the GUI's most-divergent files — the churn, not the port, is the cost. This
  is the ticket where "always hand-port" accumulates the most permanent surface, and the ledger
  must record it as such.
- New device-management code can reach the network on startup; a regression here is a hang or a
  firewall prompt, not a crash, so the walkthrough includes app startup on a clean profile.

## Done when

New files ported, driver deltas hand-ported and documented, wiring in place, build and tests
green, walkthrough screenshots including a clean-startup case, ledger row updated.

## Answer

Resolved 2026-11-27. **Landed as `e2dc72c976`**: upstream PR #14837, "Support the 02.08.01
network plug-in and resync the Bambu device workflow" (merge `edab1c0dc1`, 52 commits), taken as
one squashed pick. That PR is the DeviceCore port. The rest of the "110 commits" is split out
below.

### What the survey got wrong

- **The unit is one PR, not 110 picks.** 66 non-merge commits touch `GUI/DeviceCore` or
  `GUI/DeviceTab`. Their July core (`47f7e09e84` … `0b4cb89f7c`) is the inside of #14837, and it
  depends on that PR's other commits (`7cc572be47`, `d591d50ca0`, `e8f8a4bb7d`, `5cf7e27c23`,
  `ffda4282eb`, …), which touch `DeviceManager`, `SelectMachine` and `AmsMappingPopup`. Replaying
  the DeviceCore-path commits alone conflicted at the first pick. The PR's own diff
  (`edab1c0dc1^1..edab1c0dc1`, `src`, `tests`, `version.inc`, `resources/{hms,images,printers}`)
  **3-way applied with no conflict markers** (342 paths).
- **It carries a plug-in version bump.** #14837 moves the Bambu network plug-in to the 02.08.01
  series and bumps `SLIC3R_VERSION` `02.06.00.51` → `02.08.01.55`; the plug-in download is keyed
  on that value. The user chose to land the whole PR with the bump (grilling, 2026-11-27).
  `SoftFever_VERSION` (`2.5.0-pnp`), the app version, does not change.

### What landed and what did not

- Taken: all of the PR's `src` and `tests` (excluding CMake), `version.inc`, HMS data (new
  `20P`/`26A`/`31B` families), four images, and the `O1D`/`O1E` printer JSON.
- Fork-side edit: `SelectMachine.cpp:36` gained `#include "BackgroundSlicingProcess.hpp"`, which
  is swapped to `PnpSlicingProcess.hpp`, as the fork already does in
  `DevMappingNozzle.cpp`/`DevUtilBackend.cpp`. Those earlier fork divergences (that include, and
  `boost::lexical_cast` nozzle diameters from ticket 06) survived the merge.
- Dropped: `CMakeLists.txt` hunks (xmake globs `GUI/**.cpp` and `tests/slic3rutils/*.cpp`). Also
  dropped: `src/slic3r/plugin/pluginTypes/printerAgent/PrinterAgentPluginCapability*.hpp`. Those
  are the Python plugin mirror of the new `bind(dev_model)`/`get_hms_snapshot`; the fork has no
  plugin host.
- `xmake.lua` `version_inc` and `version_guard` were updated to `02.08.01.55` in step.

### Side effects of the `SLIC3R_VERSION` bump

The same value is used in more places than the plug-in download (`grep SLIC3R_VERSION src`):
- the 3MF `Application` metadata;
- `project_settings` / physical-printer JSON headers;
- `X-BBL-Client-Version`;
- `cli_ver=` on Bambu media URLs;
- `Semver SEMVER`, the "made by a newer version" check in `Plater.cpp:6956`.

Projects saved by this build stamp `02.08.01.55`. An older fork build will now treat them as
newer, and upstream 2.6-dev (`02.08.01.55`) projects stop tripping that check here. The
GitHub update check is unaffected: it compares `SoftFever_VERSION`.

### Verification

- **Build:** `xmake build -j2 OrcaSlicer_app_gui`, green (133 units recompiled).
  `build/config/libslic3r_version.h` reads `02.08.01.55`, and the string `02.06.00.51` no longer
  appears in `OrcaSlicer.dll`.
  - **Finding: a bare `xmake -j2` is a no-op on Windows here.** It printed "build ok" in 0.1 s
    without compiling, both before and after a source edit. The root-scope
    `set_default("OrcaSlicer_app_gui")` (`xmake.lua:62`) does not appear to select that target.
    The first error (`SelectMachine.cpp` → missing `BackgroundSlicingProcess.hpp`) surfaced only
    under an explicit target. Not fixed here.
  - **Finding: the build-tree `resources/` is a copy that never refreshes.** `after_build` copies
    it only when absent (`xmake.lua:878-887`), and a symlink needs Developer Mode. The copy was
    missing the new HMS files until it was refreshed by hand before the walkthrough.
- **Tests:** `xmake test` 7/7, 0 failures. `slic3rutils_tests` lists the new `[DevMapping]`
  (3 cases) and `[NetworkVersions]` (5 cases) suites, 141 assertions in 16 cases.
  `libslic3r_tests "*etwork*"` passes 30 assertions in 3 cases.
- **Walkthrough** on a clean `--datadir` (screenshots in [assets/13](../assets/13/)):
  1. **Clean startup:** reaches the Setup Wizard, then the main window. It does not hang, and
     there is no firewall prompt ([01](../assets/13/01-clean-startup-wizard.png)). The log shows
     no plug-in loaded (`modern (version: )`) and no discovery traffic. It also shows two
     `GuideFrame::LoadProfileFamily` parse errors (`Prusa.json`, `UltiMaker.json`, "type must be
     string, but is null"). Neither `GuideFrame` nor `resources/profiles` is touched here, so
     they are not attributed to this pick; they are unverified against a pre-change build.
  2. **Non-Bambu printer:** the Device tab shows the Printer Connection guide
     ([02](../assets/13/02-device-tab-non-bbl.png)).
  3. **Bambu X1C (no plug-in):** Prepare renders, and the Device tab is vetoed with "skipped tab
     switch … lack of network plugins" plus the install hint
     ([03](../assets/13/03-bbl-prepare-plugin-hint.png)). This is base behaviour.
  4. **Plug-in install:** "Click here to install it" downloaded the 02.08.01 series. The log
     shows `bambu_networking_02.08.01.dll`, `version=02.08.01.60` and
     `check_networking_version: … expected=02.08.01`. It **hot-reloaded without a restart**
     ([04](../assets/13/04-plugin-downloading.png), [05](../assets/13/05-plugin-installed.png),
     [log excerpt](../assets/13/plugin-install-log-excerpt.txt)).
  5. **Device tab:** renders the resynced status page. It shows Printer Parts / Print Options /
     Safety Options / Calibration, Left/Right extruder, the HMS assistant, and "Network plug-in
     v02.08.01.60" ([06](../assets/13/06-device-status-02.08.01.png)). The printer picker opens
     with Pin-Code / Access-Code bind and no discovered devices
     ([07](../assets/13/07-printer-picker.png)).
  6. **Exit:** clean (`~GUI_App: exit`). No new crash dump; the dumps in `CrashDumps` all date
     from 2026-11-26.

### Gaps

- **No printer hardware, and no stub.** Nothing here was checked against a real Bambu printer
  or against a stub. That covers the AMS mapping, the send-flow checks, the print-options
  toggles, HMS snapshot, the DevUpgrade page with a device, and the LAN bind. The Update page
  is blank with no printer selected, and whether that matches the base was not checked. The
  per-driver host surfaces (Duet, ESP3D, Flashforge, MKS, PrintHost) are not touched by
  #14837; the ticket 02 tests still cover their parsers.
- **The plug-in download is an outward call to Bambu's server**, now keyed on `02.08.01.55`. It
  works today; the fork depends on Bambu continuing to serve that series.
- **macOS/Linux** are not built (expected, per AGENTS.md).

### Remainder

The 49 in-range non-merge DeviceCore-path commits outside #14837 are dispositioned in the ledger:
- **To [ticket 11](11-plugin-host.md#handed-over-from-ticket-13):** `ecddf3d18f`, `dfd3444ae7`,
  `ff96cce7c3`, `a5413efc37` (they need the plugin host).
- **To the new [ticket 15](15-devicecore-follow-ups.md):** the six-commit agent-isolation series,
  11 later device fixes, and the ledger-deferred `8d528b2a8f`.
- **Rejected:** 20 header-hygiene / warning sweeps (no behaviour change; 2 to 687 files each)
  and the Claude PO-tool commit.
- **Deferred, outside DeviceCore:** six general GUI changes that only brush device files.
- `27cafaa06c` already landed in ticket 06.
