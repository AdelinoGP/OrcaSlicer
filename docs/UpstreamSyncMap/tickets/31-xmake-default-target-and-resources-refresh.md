---
title: xmake build-harness fixes — Windows default target and resources/ refresh
status: open
type: implementation
assignee: ""
blocked-by: []
---

# xmake build-harness fixes — Windows default target and `resources/` refresh

## Question

Fix two pre-existing fork-local `xmake.lua` build-harness defects discovered during
[ticket 13](13-devicecore.md#verification) and hit again during
[ticket 15](15-devicecore-follow-ups.md#verification):

1. **Bare `xmake -j2` is a no-op on Windows:** `xmake.lua:60-65` calls
   `set_default("OrcaSlicer_app_gui")` at root scope, which does not select that target in xmake
   (`set_default(true/false)` is a per-target boolean API, not a root-scope target-name selector).
   As a result, `xmake -j2` prints `"build ok"` in ~0.1 s without compiling anything, hiding
   compile errors until someone runs `xmake build OrcaSlicer_app_gui` explicitly.
2. **Build-tree `resources/` copy goes permanently stale:** `xmake.lua:932-942` returns early in
   `after_build` whenever `bin_dir/resources` already exists:
   ```lua
   if os.exists(dest) then
       return
   end
   ```
   On Windows without Developer Mode (where `os.ln` fails and falls back to `os.cp`), any later
   addition or edit under `resources/` (new HMS JSON, `bambu_filament_ids.json`, shaders, icons,
   profiles) is silently missing from the build-tree executable directory until wiped by hand.

## Scope

1. **Fix default target selection (`xmake.lua`):**
   - Replace the broken root-scope `set_default("OrcaSlicer_app_gui")` /
     `set_default("libslic3r", ...)` calls with proper per-target `set_default(true)` /
     `set_default(false)` (or xmake's supported default-target mechanism) so that:
     - On Windows, bare `xmake -j2` builds `OrcaSlicer_app_gui` (and its dependency `OrcaSlicer`
       DLL / `libslic3r`), matching `AGENTS.md`.
     - Test targets (`*_tests`) remain non-default unless intended, so `xmake -j2` does not
       unnecessarily compile all 7 test binaries while `xmake test` still builds and runs them.
     - Non-Windows paths remain structurally valid.
2. **Fix `resources/` freshness in `after_build` (`xmake.lua:932-942`):**
   - Keep the zero-cost symlink/junction fast path when `dest` is already a link/junction pointing
     to `src` (note: Windows directory junctions via `mklink /J` work **without** Developer Mode
     or elevation, unlike symlinks — evaluate junction-first before falling back to copy!).
   - When `dest` is a plain copied directory (fallback path), refresh/sync changed and added
     files (and remove stale ones, or re-copy / incremental sync) rather than returning early on
     `os.exists(dest)`, without blowing up incremental build times unnecessarily.

## Verification

1. Touch a source file in `src/slic3r/` or `src/libslic3r/` and run bare `xmake -j2` (no target
   name) on Windows → actually compiles and relinks `OrcaSlicer.dll` / `orca-slicer.exe`.
2. Modify/add a file in `resources/` (or remove a stale marker file) and rebuild → the change is
   reflected in `build/.../resources/` without manual deletion, both when a junction/symlink is
   used and when testing the copy fallback.
3. `xmake test` — all 7 Catch2 suites still build and pass.
4. `xmake package` — portable packaging still succeeds cleanly.

## Done when

Bare `xmake -j2` builds the GUI binary on Windows, `resources/` in the build tree never silently
goes stale across rebuilds, `xmake test` (7/7) and `xmake package` pass, and the changes are
committed on `pnp/main`.
