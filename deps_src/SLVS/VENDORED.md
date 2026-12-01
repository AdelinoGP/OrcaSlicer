# libslvs (SolveSpace constraint solver) — vendored

| | |
|---|---|
| Source | <https://github.com/JacobStoren/SolveSpaceLib> |
| Commit | `4d8704523e4bf212fadf5189f92484244f670fea` |
| Archive | `archive/4d8704523e4bf212fadf5189f92484244f670fea.zip`, SHA-256 `1c4bdde9c3c6ef20ea4b50b73601de56769f2eb131b36927d7c6489f102e6c30` |
| Licence | GPLv3 (`LICENSE`); combined with this AGPL-3.0 project the work stays AGPL |
| Version | `SLVS 3.0` (upstream OrcaSlicer's `project(SLVS VERSION 3.0)`) |

This is the exact source upstream OrcaSlicer pins in `deps/SLVS/SLVS.cmake` for its Design/CAD
tab. No Conan Center recipe exists (`solvespace*`, `slvs*`, `libslvs*` all return nothing), so
it is vendored here and built by the `slvs` target in `xmake.lua`, which ports upstream's
`deps/SLVS/CMakeLists.txt.in`.

Taken verbatim: the archive's `libslvs/` directory, top-level `LICENSE` and `README.md`. Dropped:
`libslvs/CMakeLists.txt` (replaced by the xmake target), the demo `CDemo.c`,
`example_S_Curve.cpp` and the top-level example `CMakeLists.txt`. No source edits.

The GPLv3 `LICENSE` must ship with any binary that links this library.
