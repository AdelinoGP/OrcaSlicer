---
title: Printer-agent UI, device isolation, Moonraker auth and Bambu CA
status: closed
type: implementation
assignee: "opencode-agent"
blocked-by: [16]
---

# Printer-agent UI, device isolation, Moonraker auth and Bambu CA

## Question

Port upstream's printer-agent UI foundation, per-agent device/credential isolation, Moonraker
trusted-client auth, per-printer Bambu LAN CA support, and per-agent last-selected-printer
restore — without Python plugins. Graduated from [ticket 16](16-printer-agent-series.md#resolution);
rides in **PR B** alongside [ticket 13](13-devicecore.md) and [ticket 15](15-devicecore-follow-ups.md).

## Ordered picks

Apply in upstream order, measuring applicability (`git apply --3way --check`, inspect markers)
before each pick and recording every divergence in [the ledger](../ledger.md):

1. **`38cb1ae8d1` (#15110) — `use_printer_agents` developer toggle.**
   Default `false` in `AppConfig::set_defaults()` and Preferences → Developer. Reword the tooltip
   to refer to **built-in printer agents** rather than "printer plug-in agents" (this fork's
   plugin host is Wasm-only per [ticket 11](11-plugin-host.md)).
2. **`dc2796209f` (#15111) — Printer-agent UI.**
   Take `PrinterAgentChoice` (moving the Printer Agent dropdown from `PhysicalPrinterDialog` into
   `TabPrinter`), `set_live_printer_agent`, `clear_other_devices`, the `CallAfter` UI-thread
   marshal for `parse_user_print_info`, `ORCA_NETWORK_ERR_*` + `show_unsupported_dlg`, dual
   Device / Device (legacy) tabs, and `SelectMachineDialog` routing when `use_printer_agents` is
   on. **Omit** the two Python-plugin hunks (`GUI_App::init_plugin_gui_wiring` callbacks and
   removing `NetworkAgentFactory::is_current_printer_agent_plugin`, neither of which exists here).
3. **`fd63164268` (#15645) — Fix `PrinterAgentChoice` preset undo.**
   Direct follow-up to #15111 in `OptionsGroup.cpp` and `Tab.cpp`.
4. **`e9d421050e` (#15134, subsumes `aae83220f1`) — Unified `access_code` and "Device (Web)".**
   Merges `access_code`/`user_access_code` with a legacy read fallback, renames "Device (legacy)"
   to "Device (Web)", and falls back to the discovered machine's IP when `print_host` is empty.
5. **`dc75ce6811` / `159e577543` (#15147) — Per-agent device & credential isolation.**
   Adds `printer_agent_id` and `access_code` to `BBLocalMachine` (`local_machines`) and
   `MachineObject`; filters device lists per agent; updates `clear_other_devices(target_agent_id)`.
   Keep upstream's BBL-only legacy flat-key fallback **with no dual-write** (decided in ticket 16).
   Replace ticket 15's temporary `188782518d` C11 workaround in `DevManager.cpp` with
   `obj->printer_agent_id`.
6. **`de3af0b7de` (#15550) — Moonraker trusted-client auth.**
   Stops substituting `"88888888"` when `printhost_apikey` is empty (no `X-Api-Key` header sent),
   adds `m_access_revoked` on logout, `AppConfig::clear_local_machine_access_code`, and
   session-scoped discovery delivery in `NetworkAgent`. Port its C++ Catch2 tests
   (`test_appconfig.cpp`, `test_device_access.cpp`, `test_network_discovery.cpp`,
   `test_moonraker_discovery.cpp` — check `tests/slic3rutils/` registration in `xmake.lua`).
7. **`96d7742974` (#17062) — Per-printer CA for Bambu LAN.**
   Adds optional `ca_file` on `BBLocalMachine` (omitted from JSON when empty) and `<data_dir>/cert`
   session cert directory for the network plug-in. Port `test_bbl_cert_dir.cpp` and the
   `test_appconfig.cpp` / `test_device_manager_integration.cpp` cases.
8. **`913c622574` (#17086, remaining half) — Remember last printer per agent.**
   Adds `last_selected_machine` section keyed by agent id (with read fallback to
   `user_last_selected_machine`), `restore_last_machine()`, and the 60 s in-flight Bambu LAN
   connect guard. (The AMS-slot half already landed in ticket 15 as `fb534fde5b`.) Port its
   `test_device_manager_integration.cpp` cases.

## Known

- **Persisted config compatibility (decided in ticket 16):**
  - Forward reads of configs written by older fork builds are lossless (legacy read fallbacks for
    flat `access_code`/`user_access_code` and `user_last_selected_machine`; missing fields on
    `local_machines` default to empty).
  - Older fork builds ignore unknown keys without crashing and preserve pre-existing BBL bindings;
    LAN printers *newly bound* after #15147 only store `access_code` under `local_machines` and
    must re-enter the access code once on downgrade.
- `tests/slic3rutils/` currently has only 5 files; check `xmake.lua` to see whether new
  `tests/slic3rutils/*.cpp` files are globbed or explicitly listed, and verify none of the ported
  test files pull in Python headers (`pybind11` / `python_test_support.hpp`).
- [Ticket 21](21-lazy-main-window-pages.md) (`#15811`) is blocked by this ticket so
  `MainFrame::show_device` and `Plater::on_tab_selection_changing` land in upstream order.

## Verification

- Build `OrcaSlicer_app_gui` by name (`xmake build -j2 OrcaSlicer_app_gui`) and run `xmake test`
  (all 7 suites green, including the newly ported Catch2 cases).
- Refresh the build-tree `resources/` copy if needed (known harness defect in `map.md`).
- Live GUI walkthrough with screenshots:
  1. Default mode (`use_printer_agents = false`): non-Bambu preset keeps WebView Device tab and
     legacy send flow; Printer Settings → Basic Information shows the `PrinterAgentChoice`
     dropdown (and undo works per #15645); `PhysicalPrinterDialog` no longer carries the duplicate
     fake-enum dropdown.
  2. Agent mode (`use_printer_agents = true` in Preferences → Developer): verify tooltip wording
     (built-in printer agents), confirm toggling live rebuilds the tab bar to show both `Device`
     and `Device (Web)`, and switch between a Bambu preset and a Moonraker preset confirming
     agent swap clears stale devices and isolates per-agent bindings.
  3. Moonraker trusted-client auth: verify against a local HTTP stub (or unit test + stub) that
     an empty `printhost_apikey` sends **no** `X-Api-Key` header (never `88888888`).
  4. Name explicitly which drivers were checked against stubs and which against hardware.

## Resolution

Closed 2026-12-01. All eight picks landed on `pnp/main` as five commits, in upstream order:

| Upstream | Commit | What it is |
|---|---|---|
| `38cb1ae8d1` (#15110) | `f8df539a66` | `use_printer_agents` developer flag, off by default, tooltip reworded to **built-in printer agents** |
| `dc2796209f` (#15111) | `530e383456` | Printer-agent UI: `PrinterAgentChoice` in Printer Settings, `set_live_printer_agent`, `clear_other_devices`, UI-thread marshal for `parse_user_print_info`, `ORCA_NETWORK_ERR_*` + `show_unsupported_dlg`, dual Device / Device (legacy) tabs, `SelectMachineDialog` routing |
| `fd63164268` (#15645) | `5641175545` | `PrinterAgentChoice` joins `m_opt_map` through the registered `printer_agent` option, so preset undo works |
| `e9d421050e` (#15134) + `159e577543` (#15147) | `ce27649b83` | Unified `access_code` with a BBL-only legacy fallback, "Device (Web)", per-agent `printer_agent_id`/`access_code` on `BBLocalMachine` and `MachineObject`, agent-filtered device lists, and the C11 workaround replaced by `obj->printer_agent_id` |
| `de3af0b7de` (#15550) + `96d7742974` (#17062) + `913c622574` (#17086 half) | `7387be61f7` | Moonraker trusted-client auth, per-printer Bambu LAN CA, per-agent `last_selected_machine` + `restore_last_machine()` + 60 s in-flight connect guard |

### Fork divergences (also in [the ledger](../ledger.md#ticket-25--printer-agent-ui-device-isolation-moonraker-auth-and-bambu-ca-closed-2026-12-01))

- **No Python plugin surface.** `GUI_App::init_plugin_gui_wiring` and the
  `NetworkAgentFactory` Python registration functions are omitted (absent here since ticket 11).
  `PrinterAgentChoice` shows one flat list: the fork's `PrinterAgentInfo` has no
  `plugin_identifier`/`is_plugin()` to group by.
- **CA plumbing without `PrinterConnectionParams`.** The fork still has the six-argument
  `IPrinterAgent::connect_printer`, so the CA travels through a new `set_printer_ca_file()` virtual
  (BBL's implementation calls the ported `trust_ca_file`), and `default_lan_username()` was added.
- **Testability seams.** `DeviceManager` accepts an injected `AppConfig` and exposes
  `get_app_config()`; `update_local_machine()` has an `(object, config)` overload;
  `NetworkAgent` gained the user-machine-list generation counter. These are the upstream pieces the
  ported tests need and are not behaviour changes in production (the app passes its own config).
- `connects_through_moonraker_agent()` names the Qidi/Snapmaker/CrealityPrint ids as literals; ticket
  26 will replace them with the named constants when it syncs those agents.

### Verification

- `xmake build -j2 OrcaSlicer_app_gui` — build ok (EXIT=0).
- `xmake test` — **7/7 suites green**: `libslic3r_tests` 655 cases / 91,548 assertions,
  `slic3rutils_tests` 37 cases / 314 assertions. New cases: four `[AppConfig]`, one `[DeviceAccess]`
  group, `[NetworkDiscovery]`, `[MoonrakerDiscovery]`, `[BBLCertDir]`, and `[DeviceManager][integration]`.
- Live GUI walkthrough, screenshots in `assets/25/`:
  - `01-preferences-developer-toggle.png` — Preferences → Developer shows
    "(Experimental) Use printer agents instead of print hosts", unchecked by default.
  - `02-default-mode-tab-bar.png`, `03-default-mode-prepare.png` — with the flag off, the tab bar is
    unchanged (Project / Prepare / Preview / Device), no second device tab.
  - `04-agent-mode-tab-bar.png`, `05-agent-mode-prepare.png` — with `use_printer_agents = true` in
    `OrcaSlicer.conf`, the app starts and renders the Prepare page normally.
- Moonraker auth is verified by unit test, not by a live stub: `[DeviceAccess]` asserts that an empty
  key yields `has_access_right()` for Moonraker, that `revoke_access()` blocks `connect()` without
  calling the agent, and that another agent's saved binding is left alone.
- No hardware was used. Nothing was checked against a real printer.

### Gaps

- **Printer Settings → Basic Information screenshot not captured.** The "edit preset" control that
  opens the Printer Settings tab is hover-revealed and stays hidden while the fresh profile has no
  printer preset selected; the automated click never reached it. The dropdown's construction is
  covered by code review and the `[DeviceManager]` cases, not by a screenshot.
- **Dual Device / Device (Web) tabs not observed.** `MainFrame::show_device()` only rebuilds the tab
  bar on a printer-preset change, and the walkthrough profile had no selectable printer preset, so
  agent mode showed a single Device tab. The code path is the ported `show_device()`; verifying it
  live needs a profile with a printer preset, which this machine did not have.
- **Agent-switch behaviour** (Bambu ↔ Moonraker clearing stale devices, per-agent bindings) is covered
  by `[DeviceManager][integration]` and `[DeviceAccess]` rather than a live switch: no Bambu hardware
  and no Moonraker instance were available.
- `test_device_manager_integration.cpp` omits upstream's AMS-command cases and its
  `get_user_print_info` request-stamping case: the AMS cases belong to ticket 15's half, and the
  stamping comes from an unpicked upstream commit (an unstamped response is treated as current).
