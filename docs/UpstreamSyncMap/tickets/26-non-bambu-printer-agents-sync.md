---
title: Non-Bambu built-in printer agents sync (Moonraker, Qidi, Creality, Snapmaker)
status: closed
type: implementation
assignee: "claude-code"
blocked-by: [25]
---

# Non-Bambu built-in printer agents sync (Moonraker, Qidi, Creality, Snapmaker)

## Question

Bring this fork's four non-Bambu built-in C++ printer agents (`MoonrakerPrinterAgent`,
`QidiPrinterAgent`, `CrealityPrintAgent`, `SnapmakerPrinterAgent`) and their supporting
`SelectMachine` / `DevFilaSystem` hunks up to upstream head `808dd7dff8` so `use_printer_agents`
(landed by [ticket 25](25-printer-agent-ui-core.md)) works reliably on non-Bambu printers.
Graduated from [ticket 16](16-printer-agent-series.md#resolution); rides in **PR B**.

## Scope

Measured at `pnp/main` on 2026-12-01, `MoonrakerPrinterAgent.*` and `QidiPrinterAgent.*` alone
are +676 / −398 lines behind upstream `b6ca378b23~1` across ~19 non-Bambu agent commits. Key
changes to land (verify exact commit list vs `808dd7dff8` before starting, preserving ticket 15's
already-landed `188782518d` / `a3e4841796` and ticket 25's `de3af0b7de`):

- **Agent-mode print & transport correctness:**
  - Non-Python Moonraker/Qidi transport hunks from `a5413efc37` (#15710 / #104 "Working Moonraker
    and Qidi printer agent transport" — drop all Python/plugin hunks).
  - `187baae4ee` (#16968) — Print plate and Send to Moonraker printers extract/upload the plate's
    `.gcode` instead of uploading a `.gcode.3mf` zip as `.gcode` (respecting `use_3mf` and quoting
    filenames).
  - `b6ca378b23` (#16723) — Qidi Box slot mapping (`build_tool_slot_script`, `print_uploaded_file`),
    AMS `display_name` ("Qidi Box N"), Moonraker initial-connect retry backoff, print-dialog
    on-demand filament fetch, and address label in printer picker — **omitting** `native_device_tab`,
    which upstream reverted in `fcab66ca9e` (#17162).
  - `bac7112046` (#17257) — Keep Moonraker print host's port across sessions.
- **Connection & shutdown stability:**
  - `da4d766d46` (#16604) — Fix Moonraker status stream hanging app exit and missing dead printers.
  - `a2b1a2f3e7` (#16668) — Keep an offline Moonraker printer from freezing startup.
  - `1d977f02fd` (#16675) — Fix Moonraker connection threads outliving the printer agent.
  - `4804b54cd1` (#16878) — WSS streaming over TLS.
  - `f92dc78be0` (#16903) — Check Moonraker free space before reporting storage.
  - `2054242884` (#16772) — Fix Creality print host hanging on a printer that stops answering.
  - `0b1d825142` (#17177) — Fix freeze before Creality send dialog opens without a CFS.
- **AMS / CFS / lane filament sync:**
  - `07da005fab` (#16679) — Current-gen Qidi printer AMS sync.
  - `e00f4b7008` (#16630), `0d1c53d36e`, `20388f846d`, `58fc8a7c1f` (#14798), `fabad6114a` (#17089)
    — Moonraker lane_data color list, shared AMS matcher, Happy Hare skeleton, material mismatch.
  - `d67e0d8dc4` (#15857), `c77020e654` (#17034) — Creality Hi CFS filament sync and unnamed spool.
  - `54f46ca3b0` (#16300) — Snapmaker filament sync (nozzle temp, material type, empty colour crash).
- **Tests:** port the C++ Catch2 suites (`test_moonraker_printer_agent.cpp`,
  `test_qidi_printer_agent.cpp`, `test_moonraker_filament_sources.cpp`, `test_creality_cfs_match.cpp`,
  `test_creality_print.cpp`, `test_snapmaker_filament_match.cpp`, and `test_dev_mapping.cpp`
  additions). Keep every test strictly Python-free.

## Known

- `fcab66ca9e` (#17162) reverted `native_device_tab` from `b6ca378b23` (#16723). Taking the
  agents at upstream head `808dd7dff8` (or replaying with `native_device_tab` omitted) naturally
  avoids the reverted flag.
- Check whether any hunk in `SelectMachine.cpp` touches `BackgroundSlicingProcess.hpp` (this fork
  uses `PnpSlicingProcess.hpp`, per ticket 13) or any unported `use_3mf` / `PresetBundle` helper.
- Record every adopted/omitted SHA in [the ledger](../ledger.md) (rule 4 & rule 5).

## Verification

- Build `OrcaSlicer_app_gui` by name (`xmake build -j2 OrcaSlicer_app_gui`) and run `xmake test`
  (all 7 suites green, including all newly ported Moonraker/Qidi/Creality/Snapmaker Catch2 suites).
- Live GUI walkthrough with `use_printer_agents = true` against a local Moonraker/Qidi HTTP stub:
  1. Connect to a stubbed Moonraker/Qidi printer, verify offline startup does not freeze and clean
     exit does not hang.
  2. Open the Print Plate / SelectMachine dialog and verify the upload payload is extracted `.gcode`
     (not a `.gcode.3mf` zip) unless `use_3mf` is set, and Qidi Box slot mapping renders
     "Qidi Box N".
  3. Name explicitly which drivers were checked against stubs and which against hardware.

## Resolution

Closed 2026-12-03. Landed on `pnp/main` as two commits (local, not pushed):

| Commit | What it is |
|---|---|
| `5fc9ede429` | Partial `cefdd9b609` (#16552): `extract_zip_entry_to_file()` and `extended_path()` only, a prerequisite of #16968 that the pick list had not named |
| `3d8636d100` | The agent sync: four agents plus Creality/Moonraker print hosts at `808dd7dff8`, supporting hunks hand-ported, tests |

Per-SHA dispositions and divergences are in [the ledger](../ledger.md#ticket-26--non-bambu-built-in-printer-agents-sync-closed-2026-12-03).

### What the pick list did not say

- **Taking the files at head changes the default print-host path too**, not only agent mode.
  `Moonraker.cpp` and `CrealityPrint.*` are also the classic `PrintHost` classes, so with
  `use_printer_agents` off: Moonraker upload-and-print sends `print=true` (#15032), the Creality
  send dialog opens at once and reads the printer in the background (#17177), and the Creality
  start/slot fixes (#16772, #16794, #17365, #17633, #17702) apply.
- **Two hunks reach Bambu printers.** The print dialog no longer blocks on an unreported nozzle
  type or 0.0 diameter (#15710, upstream behaviour), and `MachineObject::connect()` lost its
  argument: the TLS choice moved into `BBLPrinterAgent`, which also now trusts the CA file from
  `PrinterConnectionParams`. No Bambu hardware or plug-in LAN connect was exercised.
- The `set_printer_ca_file()` hook that [ticket 25](25-printer-agent-ui-core.md) added is gone;
  the fork now has upstream's `PrinterConnectionParams`.
- `#17519` (send dialog blocked on a model *name*) was added. `#16872` (Moonraker over https)
  arrives inside the head `connect()`.

### Verification

- `xmake build -j2 OrcaSlicer_app_gui` — build ok.
- `xmake test` — **7/7 suites green**: `slic3rutils_tests` 232 cases / 1,906 assertions,
  `libslic3r_tests` 703 cases / 92,011 assertions. No test file includes pybind11 or Python.
- Live GUI walkthrough, scratch data directory, `use_printer_agents = true`, **Qidi agent against a
  local HTTP/websocket stub**; screenshots in `assets/26/`:
  - `01-send-dialog-qidi.png` — address label in the printer picker, Box slot mapped.
  - `02-qidi-box-slot-picker.png` — "Qidi Box 1" with the stub's slots; the PETG slot is greyed.
  - `03-agent-mode-prepare.png` — `Device` and `Device (Web)` tabs with a printer preset selected
    (the click-through ticket 25 listed as a gap).
  - `04-send-dialog-model-name.png` — model name under the printer instead of "Unknown".
  - `05-device-tab-status.png` — temperatures and Box slots from the status stream.
- Stub log, X-Plus 4 preset (`use_3mf` off), slot A3 picked: upload `OrcaCube_v2.gcode`
  (2,469,827 bytes, starts `; HEADER_BLOCK_START`), `SAVE_VARIABLE VARIABLE=value_t0
  VALUE="'slot2'"`, then `/printer/print/start`.
- Stub log, Q2 preset (`use_3mf` on): upload `OrcaCube_v2.gcode.3mf` containing
  `Metadata/plate_1.gcode`, `slot0`, print start with `plateindex` 1.
- Exit with the status stream live: the process was gone within 1.5 s of dismissing the save prompt.
- Printer that accepts TCP and never answers, remembered from the previous session: 77 UI probes
  (200 ms timeout) after the window appeared, none unanswered; three connection attempts about
  11 s apart; exit took 1,259 ms.

**Drivers checked.** Qidi: stub, live GUI and unit tests. Moonraker base: unit tests against fake
servers (and the paths Qidi inherits, live). Creality and Snapmaker: unit tests only.
**No hardware.**

**How the walkthrough was driven.** The automation tool's background clicks did not reach the
custom-drawn buttons and the session had no foreground window, so clicks were posted to the
buttons' own child windows.

### Observations (upstream behaviour, not changed)

- Qidi, Snapmaker and Creality agents with no API key send `X-Api-Key: 88888888`; only the
  Moonraker agent sends none. `GUI_App::select_machine` and `has_access_right()` are the same at
  `808dd7dff8`. Whether real Qidi firmware accepts it is untested.
- Each agent print first uploads a 16-byte `verify_job.gcode` (`PrintJob`'s LAN pre-flight).

### Gaps

- Creality send dialog (#17177), Snapmaker sync, a plain-Moonraker preset, https/wss, Device tab
  controls, and the classic (agents off) Moonraker/Creality upload were not walked.
- Not taken from `a5413efc37`: command g-code relocation to agents, camera/media controllers,
  optional-printer-model compatibility, the split upload-failure dialog, the jobs'
  `default_lan_username()`, and its `DeviceManager`/`DevManager` list changes.
- Noticed and not taken (no ticket): see the ledger. The one most likely to matter here is
  `65a350a0ce` (#17664), a Print Plate abort on multi-nozzle printers such as the Snapmaker U1.
