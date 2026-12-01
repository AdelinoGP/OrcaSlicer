---
title: Printer-agent UI series — agent mode, access codes, per-agent devices
status: closed
type: grilling
assignee: "antigravity"
blocked-by: [15]
---

# Printer-agent UI series — agent mode, access codes, per-agent devices

## Question

Should this fork adopt upstream's printer-agent UI series without the Python plugin host? If
yes, in what order, and against which persisted-config migration?

Graduated from [ticket 15](15-devicecore-follow-ups.md#resolution). Ticket 15 could not land
any of the commits below on their own. Each one builds on substrate this base does not have:

| Upstream | What it is | Why it is blocked here |
|---|---|---|
| `dc2796209f` PR #15111 "printer agent UI" (merge, 21 files, +631/−276) | The `use_printer_agents` toggle, the "Device (legacy)" web page, `set_live_printer_agent`, `clear_other_devices` | Not in this base, and no ticket owns it. Its branch commits `1534268183` and `38f5c84e7f` also wire Python plugin load/unload callbacks, which ticket 11 rejected. |
| `e9d421050e` PR #15134 "access codes and device tab" (squash of the `refactor/access-codes` branch, which carries `aae83220f1`) | Merges `access_code`/`user_access_code` into one field with a legacy read fallback. An empty code becomes `88888888`. Its MainFrame and Plater hunks switch the web Device page on `use_printer_agents`. | `aae83220f1` applies CLEAN. It changes persisted behaviour, though, and its only motivation is the agent-mode flow. `e9d421050e` conflicts in MainFrame and Plater over `use_printer_agents`. |
| `dc75ce6811` PR #15147 = `159e577543` "isolate devices across agents" | `printer_agent_id` and per-agent `access_code` on `BBLocalMachine` and `MachineObject`. Filters the device lists by agent. | Edits `set_live_printer_agent` and `clear_other_devices` from #15111. It also changes the `local_machines` AppConfig schema, which needs a migration decision. |
| `de3af0b7de` #15550 Moonraker trusted-client auth | Stops sending `X-Api-Key: 88888888` to Moonraker when the preset has no key. Adds a revoked state and agent-scoped discovery delivery. | Built on #15134 and #15147. The **defect is present here** (read from the code, not reproduced). `GUI_App::select_machine` and `MoonrakerPrinterAgent::announce_printhost_device` store `88888888`, and `init_device_info` turns the access code into `api_key`, which is sent as `X-Api-Key`. |
| `b6ca378b23` #16723 Qidi Box mapping | Qidi slot mapping, the `native_device_tab` agent flag, and connect retries | Starts "with printer agents on", so it needs #15111. It conflicts in 7 files. |
| `96d7742974` #17062 per-printer CA for Bambu LAN | Adds `ca_file` on `BBLocalMachine` and a session cert dir for the plug-in | Edits the #15147 `local_machines` schema. It conflicts in 8 files. |
| `913c622574` #17086, the "remember last printer" half | Per-agent `last_selected_machine`, `restore_last_machine`, and a guard for a LAN connect still in flight | Keys on #15147's `printer_agent_id`. Ticket 15 landed the AMS-slot half (`fb534fde5b`). |

## What the decision has to settle

1. **Mode.** Adopt `use_printer_agents` as a user toggle, as upstream does? The alternative is to
   keep this base's implicit agent-by-preset switching and port only the device-isolation
   behaviour.
2. **Persisted config.** #15134 and #15147 change how `access_code` and `local_machines` are
   stored. Each needs a read fallback for configs written by this build, and a decision on
   what an older fork build reads back.
3. **Moonraker auth.** If the series is declined, the 401 defect still needs a fork-local fix.
   Name it.

## Verification (if adopted)

Use ticket 13's standard: build `OrcaSlicer_app_gui` explicitly, run `xmake test`, then do a
Device-tab walkthrough that switches agents (Bambu ↔ Moonraker preset). Name which drivers
were checked against stubs and which against hardware.

## Resolution

Resolved 2026-12-01, grilling with the user. **Adopt upstream's printer-agent UI series without
Python plugins, split into two implementation tickets in PR B:**
[ticket 25](25-printer-agent-ui-core.md) (core UI, isolation, Moonraker auth, Bambu CA, last
printer) → [ticket 26](26-non-bambu-printer-agents-sync.md) (non-Bambu built-in printer agents
sync).

### Corrections to the table above (measured before grilling)

- **Missing prerequisite:** `dc2796209f` (#15111) depends on `38cb1ae8d1` (**#15110**, +12 lines
  in `AppConfig.cpp` and `Preferences.cpp`), which adds the `use_printer_agents` developer flag
  (default `false`).
- **Python-plugin coupling in #15111 is trivially strippable:** Across 21 files (+631/−276), only
  two hunks touch the rejected Python plugin host (`GUI_App::init_plugin_gui_wiring` callbacks
  and removing `NetworkAgentFactory::is_current_printer_agent_plugin`, neither of which exists
  here). Everything else is pure C++ GUI/agent code (`PrinterAgentChoice` in `TabPrinter`,
  `set_live_printer_agent`, `clear_other_devices`, UI-thread `CallAfter` for
  `parse_user_print_info`, `show_unsupported_dlg`, dual Device tabs, `SelectMachineDialog`
  routing). Direct follow-up `fd63164268` (**#15645**) fixes `PrinterAgentChoice` preset undo.
- **`#16723` (`b6ca378b23`) and non-Bambu built-in agents:**
  - Upstream **reverted** `#16723`'s `native_device_tab` flag in `fcab66ca9e` (**#17162**), so
    `native_device_tab` is dropped.
  - Between `pnp/main` and `b6ca378b23~1`, `MoonrakerPrinterAgent.*` and `QidiPrinterAgent.*`
    diverged by +676/−398 lines across ~19 unpicked non-Bambu agent commits — notably
    `187baae4ee` (**#16968**, without which enabling `use_printer_agents` uploads a `.gcode.3mf`
    zip as `.gcode` to Moonraker printers), `da4d766d46` (#16604 exit hang), `a2b1a2f3e7`
    (#16668 offline startup freeze), `1d977f02fd` (#16675 thread lifetime), and `07da005fab`
    (#16679 Qidi AMS sync).

### Decisions

1. **Mode (`use_printer_agents`).** Adopt `use_printer_agents` as an opt-in Preferences →
   Developer toggle, **off by default** (`#15110` + `#15111` minus Python hunks + `#15645`).
   Reword its tooltip to refer to **built-in printer agents** rather than "printer plug-in
   agents", matching the fork's Wasm-only [plugin host](11-plugin-host.md). Default-off leaves
   existing non-Bambu users on the classic WebView + `PrintHost` workflow with zero behaviour
   change until they opt in.
2. **Persisted config (`#15134`, `#15147`, `#17062`, `#17086`).** Match upstream `#15147`
   verbatim (**no dual-write**):
   - **Forward:** existing configs migrate losslessly via `get_access_code_with_legacy_fallback`
     (BBL/empty agent falls back to flat `access_code`/`user_access_code`) and
     `last_selected_machine` (falls back to `user_last_selected_machine`).
   - **Rollback:** older fork builds ignore unknown keys (`printer_agent_id`, `access_code`,
     `ca_file`, `last_selected_machine`) without crashing and preserve pre-existing BBL bindings;
     LAN printers *newly bound* after `#15147` store `access_code` only under `local_machines`
     and must re-enter the access code once on downgrade. Documented in `map.md`.
3. **Moonraker auth, Bambu CA, last printer.** Adopted in upstream order inside
   [ticket 25](25-printer-agent-ui-core.md): `#15110` → `#15111` (no Python) → `#15645` →
   `#15134` → `#15147` (also replacing ticket 15's temporary `188782518d` C11 workaround) →
   `#15550` (Moonraker trusted-client auth) → `#17062` (per-printer Bambu LAN CA) → `#17086`
   (remaining remember-last-printer half).
4. **Qidi Box mapping & non-Bambu built-in agents.** Graduated to
   [ticket 26](26-non-bambu-printer-agents-sync.md) (blocked by ticket 25): syncs
   `MoonrakerPrinterAgent`, `QidiPrinterAgent`, `CrealityPrintAgent`, and
   `SnapmakerPrinterAgent` to upstream head `808dd7dff8`, taking `#16723` (minus the reverted
   `native_device_tab` flag), `#16968`, and the hang/freeze/sync fixes with their C++ Catch2
   tests.
5. **PR placement & ordering.** Both tickets 25 and 26 belong to **PR B** (alongside tickets 13
   and 15). [Ticket 21](21-lazy-main-window-pages.md) (`#15811`) is updated to
   `blocked-by: [18, 25]` so `MainFrame::show_device` and `Plater::on_tab_selection_changing`
   land in upstream order without a double hand-port.
6. **ADR:** None needed (direct upstream alignment with `use_printer_agents` off by default).
