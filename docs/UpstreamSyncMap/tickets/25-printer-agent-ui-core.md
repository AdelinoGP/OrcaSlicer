---
title: Printer-agent UI, device isolation, Moonraker auth and Bambu CA
status: open
type: implementation
assignee: ""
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
