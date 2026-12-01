---
title: Non-Bambu built-in printer agents sync (Moonraker, Qidi, Creality, Snapmaker)
status: open
type: implementation
assignee: ""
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
