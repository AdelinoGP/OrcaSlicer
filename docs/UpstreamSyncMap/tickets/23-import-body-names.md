---
title: Keep original body names on STEP, AMF and 3MF import
status: open
type: implementation
assignee: ""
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
