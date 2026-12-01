---
title: CAD document model and 3MF recipe round-trip
status: closed
type: implementation
assignee: "opencode-agent"
blocked-by: [17]
---

# CAD document model and 3MF recipe round-trip

## Question

Port `src/libslic3r/CAD/` (16 files, +11,277) and the Model-level `cad_recipe` round-trip, and
prove both headless before any GUI lands. This is ticket 14's Sequencing step 2.

## Scope

- **First, the OCCT 8.0.1 bump** ([ticket 17](17-cad-occt-baseline.md#resolution)):
  - Move to Conan Center's `opencascade/8.0.1`. Delete `conan/recipes/opencascade` if Conan
    Center's recipe builds static with `with_tk=False`, then re-lock `conan/conan.lock`.
  - Take `78a4f2867c` #16089's `STEP.cpp/.hpp`, `svg.cpp` and `TextShape.cpp` hunks, then
    `8790b07773` #16290 and `cdd695117f` #17720.
  - `xmake test` must pass all seven suites on 8.0.1 before any CAD file lands.
- `src/libslic3r/CAD/*`, taken at `808dd7dff8`. Every include resolves in this base already.
- `Model::cad_recipe`, plus `bbs_3mf.cpp`'s `Metadata/orca_cad.bin` reader and writer, including
  the legacy `Metadata/SnapOrca_cad.bin` read. The reader must honour ticket 02's size and
  hostile-input hardening.
- Move `slvs` from `libslic3r_tests` onto `libslic3r`. The shipped tree must then carry
  `deps_src/SLVS/LICENSE`, so check `xmake/modules/pnp/layout.lua`.
- Tests: `tests/libslic3r/test_slvs_constraints.cpp`, `test_sketchedit.cpp` and
  `test_caddocument.cpp` (9,312 lines). Test hunks are decided per pick (rule 6).

## Done when

OCCT is at 8.0.1 and the lock is re-resolved. A STEP-import walkthrough (a chamfered part and a
cone) renders on the plate as it did before the bump. The CAD tests are green in `xmake test` (7/7). A 3MF that carries a recipe survives a save/load
round trip in a test. A project written by the pre-port build still loads unchanged. The ledger
rows are recorded.

## Resolution

Resolved 2026-12-01. Every scope item landed; the fork now builds against OCCT 8.0.1 and carries
`src/libslic3r/CAD` with its document, sketch and constraint tests.

### OCCT 8.0.1 (step 1)

- **Repo recipe kept, ported to ConanCenter's 8.0.1** (revision `952f6475`), not replaced by
  ConanCenter's. Measured: the center recipe requires `tcl/8.6.10` **unconditionally**
  (`conanfile.py:73`), even with `with_tk=False`, and tcl 8.6 cannot build under VS 18 2026 — the
  reason the fork carried its own recipe in the first place. In OCCT 8.0.1's tree, only
  `src/Draw/**` references `CSF_TclLibs`/`CSF_TclTkLibs` (4 files, all Draw), so `BUILD_MODULE_Draw=OFF`
  removes the requirement entirely; the fork recipe drops the tcl dependency, the
  `find_package(TCL)` injection and the `CSF_TclLibs` mapping.
- **Source build, not the center binary.** The only Windows static binary on ConanCenter is
  `with_tk=True`, which would pull tcl/tk into the shipped tree. The fork recipe built all 51
  static libraries from source (Ninja, 12 jobs).
- **Cone-seam patch travels in the recipe.** `#16290` and `#17720` are OCCT source patches, not
  OrcaSlicer code: `patches/0001-BRepMesh-seam-pcurve-selection.patch` (the final selection patch;
  it keeps `#16290`'s fix) is applied through `conandata.yml` by `apply_conandata_patches`.
- **Graph move:** `opencascade/7.6.0 → 8.0.1`; `freetype/2.12.1 → 2.13.2` (8.0.1 requires
  `>=2.13.2`); OCCT now always requires `rapidjson/1.1.0` (static builds reject
  `with_rapidjson=False`); freetype 2.13.2 pulls `brotli/1.2.1` and `bzip2`. `conan/conan.lock`
  re-resolved; `conan profile_host.txt`'s `replace_requires` moved to 2.13.2. `conan/recipes/opencascade/patches/`
  7.5-era C++17/20 patches deleted (8.0.1 needs neither).

### CAD document model and 3MF recipe

- `src/libslic3r/CAD/` taken at `808dd7dff8` (16 files, 11,277 lines; OCCT 8.0.1 API). Every
  include resolves here; the compile needed no fork-side edits.
- `Model::cad_recipe` (one field, carried by `assign_copy` both ways) and the `bbs_3mf` round
  trip: `Metadata/orca_cad.bin` writer (skipped when empty), reader with a 1 GiB pre-allocation
  cap, and a read-only fallback for the pre-rename `Metadata/SnapOrca_cad.bin`. The current name
  wins over the legacy one regardless of archive order.
- Tests: `test_slvs_constraints.cpp` (406), `test_sketchedit.cpp` (837) and
  `test_caddocument.cpp` (9,312) taken whole, plus `cad_recipe_v3/v4/v5.bin` and
  `cad_brep_occt76.brep` fixtures (the version gate and the 7.6-generated B-rep are the
  compatibility evidence). Auto-registered by the `tests/libslic3r/*.cpp` glob.
- New fork-local 3MF cases in `test_3mf.cpp`: recipe survives the BBS store/load byte-for-byte
  (NULs and non-UTF-8 bytes included), a legacy `SnapOrca_cad.bin` entry still restores it, and a
  project without a recipe loads with an empty one. The legacy case rebuilds the archive entry by
  entry because the writer never emits the old name.
- `slvs` moved from `libslic3r_tests` onto `libslic3r` (it now links into the app), and
  `xmake/modules/pnp/layout.lua` copies `deps_src/SLVS/LICENSE` to `licenses/SLVS.txt` in all four
  staging layouts (portable, macOS bundle, Linux portable, Linux FHS).

### OCCT 8.0.1 non-CAD hunks

- `78a4f2867c` applied to `Format/STEP.cpp/.hpp`, `Format/svg.cpp`, `Shape/TextShape.cpp`. Two
  hunks conflicted and were hand-resolved: the STEP include block (`NCollection_Sequence.hxx`,
  `TDF_Label.hxx`) and `StepProgressIncdicator::Show` (`Standard_Boolean` → `bool`, fixed
  `setprecision` output). `<iomanip>` added to `STEP.hpp` for the latter.
- `cdd695117f`'s companion fix in `deps_src/admesh/connect.cpp`: a zero tolerance returns early
  instead of dividing by it (the ARM64 half of the same commit).
- `TDF_LabelSequence` → `NCollection_Sequence<TDF_Label>` and `Standard_*` → built-in types
  throughout STEP.cpp, as OCCT 8 requires.

### Verification

- `xmake build -j4 libslic3r` (466 s, full rebuild under the new OCCT headers),
  `xmake build -j4 libslic3r_tests`, `xmake build -j4 OrcaSlicer_app_gui` (936 s, links
  `slvs` into `orca-slicer.exe`).
- **`xmake test`: 7/7 suites passed**, 649 cases / 91,373 assertions in `libslic3r_tests`
  (`0 test(s) failed out of 7`). New tags: `[CadDocument]` 244 cases / 3,885 assertions,
  `[SketchEdit]`+`[slvs]`+`[SLVS]` 53 cases / 5,033 assertions, `[Step]` 2 cases / 16 assertions.
- **STEP geometry, headless** (`tests/libslic3r/test_step.cpp`, new): `chamfered_plate.step`
  imports as a closed solid (`its_num_open_edges == 0`, 30×20×8 mm, 4,723.53 mm³) and `cone.step`
  as a closed 24×24×18 truncated cone (4,315.9 mm³ vs the analytic 4,316.4). Both fixtures are
  written by OCCT 8.0.1 itself (scratch tool `build/scratch/gen_step.cpp`).
- **GUI walkthrough**, throwaway `--datadir` seeded from the user profile:
  1. `chamfered_plate.step` imported through File → Import: the STEP parameters dialog reported
     20 facets, the plate lands on the Voron plate at 30×20×8 mm / 4,723.53 mm³ / 20 triangles
     ([01](../assets/19/01-chamfered-plate-imported.png)).
  2. `cone.step` imported the same way and arranged beside it: 23.9995×23.9995×18 mm /
     4,315.92 mm³ / 4,036 triangles, the seam closed
     ([02](../assets/19/02-cone-and-plate-imported.png)).
  3. Exit is clean: no crash dump, and the log's 15 `[error]` lines are the seeded Home page's
     missing recent-project files plus the pre-existing
     `PartPlate::calc_exclude_triangles` line ticket 15 already recorded.
- **Packaging:** `xmake package` stages the portable tree; `licenses/SLVS.txt` is present.

### Gaps

- **Pre-port project load is covered by tests, not a GUI click-through.** The v3/v4/v5 recipe
  fixtures, the 7.6-generated `cad_brep_occt76.brep` and `test_3mf`'s shipped projects all load in
  `xmake test`; a project saved by the pre-port build was not opened from the walkthrough.
- **No upstream `test_step.cpp`.** The head file depends on `Format/ProjectStrategy.hpp` and the
  `OriginalNames` STEP API, which arrive with [ticket 23](23-import-body-names.md); taken whole it
  would not compile at this base. The `[Step]` cases above cover the bump's two geometry fixes
  instead; body-name import stays ticket 23's evidence.
- **Found, not fixed — STEP import can appear hung.** The STEP parameters dialog opens together
  with a modal `Loading...` window, and the parameters dialog ignored synthetic clicks and
  `Enter` until the app was re-activated. Whether this is the fork's `StepMeshDialog` on a worker
  thread or the driver's input path is not settled; no ticket 19 change touches that dialog's
  lifetime. Worth a fork-local look if a user reports it.
- **No macOS/Linux build** for the new dependency versions. The OCCT 8.0.1 recipe is
  cross-platform (center's is), but only Windows was built.
- The walkthrough used the bundled `developer` pnp backend; no CAD file reaches `pnp_cli` yet, so
  that is not a pnp prerequisite.

