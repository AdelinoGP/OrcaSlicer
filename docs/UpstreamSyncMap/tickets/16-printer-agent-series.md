---
title: Printer-agent UI series — agent mode, access codes, per-agent devices
status: open
type: grilling
assignee: ""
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
