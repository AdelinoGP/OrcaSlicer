---
title: Keep original body names on STEP, AMF and 3MF import
status: closed
type: implementation
assignee: "Adelino Penedo"
blocked-by: [22]
---

# Keep original body names on STEP, AMF and 3MF import

## Question

Port `fa5f7e3db4` #17050 (34 files, +3,322/−211) together with its in-range precondition
`d0966a0502` #16840 (9 files, +99/−73). #16840 forward-declares GUI types in `Plater.hpp` and adds
`Format/ProjectStrategy.hpp`. The Design tab loads a CAD 3MF through #17050's
`is_geometry_only_3mf` and its staged name-keeping. Adopted as groundwork by
[ticket 18](18-cad-gui-substrate.md#resolution).

## Known

- `git apply --3way --check` of `fa5f7e3db4`'s `src/**` leaves conflict markers in
  `AppConfig.cpp`, `AMF.cpp`, `STEP.cpp/.hpp`, `Model.cpp/.hpp`, `GUI_ObjectList.cpp/.hpp`,
  `ObjectDataViewModel.cpp`, `Plater.cpp/.hpp`, `Preferences.cpp` and `StepMeshDialog.cpp`.
  Ticket 19's OCCT bump also edits `STEP.cpp`, so whichever lands second re-resolves that file.
- Once this lands, re-check `e56fd1ed44`. The ledger records it as "not landed — defect absent at
  this base", because its crash lives in the import-order branch of `GetChildren` that #17050
  introduces.

## Verification

- Build `OrcaSlicer_app_gui` by name, and run `xmake test` (seven suites), including any upstream
  test hunks taken under rule 6.
- Walkthrough:
  - Import a multi-body STEP, an AMF and a geometry-only 3MF, and confirm the object list shows
    the original body names.
  - Confirm a 3MF project still keeps its own part names.

## Resolution

Resolved 2026-12-03; landed as **`9a1e04cfbd`**. STEP, AMF and
geometry-only 3MF imports keep the file's body names. Per-pick dispositions are in
[the ledger](../ledger.md#ticket-23--original-body-names-on-import-closed-2026-12-03).

### Decisions

- **Two more upstream fixes were needed.** The `[Step]` and `[AMF]` tests failed without them:
  - `6d1584844e` (#15406), `STEP.cpp` hunks only. The fork's `isUtf8` rejected 2-byte sequences,
    so Cyrillic and accented body names were discarded.
  - `d55e32fed4` (#16060). An AMF `<metadata>` without `type` was a null dereference in this fork.
- **The fork's early `TopAbs_COMPOUND` branch in `getNamedSolids` is removed**, as upstream has it.
  It skipped the single-body naming.
- **Split compound now keeps surface bodies.** The shell and loose-face block from `6d35ff6b9a`
  (#16366) is taken with this port; the rest of that commit is not.
- **`e56fd1ed44` is landed.** The import-order branch it guards now exists here.
- **`d0966a0502` is partial.** `ProjectStrategy.hpp` is split out. The `Plater.hpp` include
  pruning is not taken: it changes no behaviour and #17050 builds without it.
- **Texture displacement is omitted** from `ModelObject::has_individual_part_settings()`; the fork
  has no such feature.

### Verification

- `xmake build -j6 OrcaSlicer_app_gui`: `build ok`.
- `xmake test`: **7/7 suites passed**. `libslic3r_tests` 91,990 assertions in 697 cases;
  `slic3rutils_tests` 1,014 assertions in 103 cases.
- Walkthrough of the build tree with a throwaway copy of its data dir. Files were opened from the
  command line, not through `File -> Import`.
  - Multi-body STEP with *Split compound* ticked: `Part10`, `Part2`, `Тело & shell`
    ([01](../assets/23/01-step-body-names.png)).
  - AMF ([dialog](../assets/23/02-amf-dialog.png)): `AmfAssembly` with `AmfBracket`, `AmfSpacer`
    ([03](../assets/23/03-amf-body-names.png)).
  - Geometry-only 3MF ([dialog](../assets/23/04-3mf-dialog.png)): `CadAssembly` with `CadFlange`,
    `CadPin` ([05](../assets/23/05-3mf-body-names.png)).
  - 3MF project (a copy of `OrcaBadge.3mf` with renamed parts and a current version stamp): the
    project's own part names are shown ([06](../assets/23/06-project-part-names.png)).

### Gaps and observations

- `File -> Import`, drag and drop, Preferences rows, the name-cleanup dialog, *Load as a single
  object*, *Sort parts by name*, Split to parts and part dragging were not clicked through.
- **Existing configs keep `is_split_compound = false`.** The new default applies only where the key
  is absent. The STEP dialog then opens with *Keep original names* ticked and *Split compound*
  clear, and a multi-body part gets Orca's names unless *Split compound* is ticked.
- The Setup Wizard stayed on "Loading" with the build tree's data dir and was closed. That data
  dir's logs from 2026-12-01, before this change, also start the wizard; the hang itself was not
  checked against a pre-change build.
- macOS and Linux were not built.
