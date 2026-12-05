---
title: AppConfig::load Windows abort on .conf ending at '}' with no trailing line
status: closed
type: implementation
assignee: "claude-code"
blocked-by: []
---

# `AppConfig::load` Windows abort on `.conf` ending at `}` with no trailing line

## Question

Fix the pre-existing Windows crash in `AppConfig::load` (`src/libslic3r/AppConfig.cpp:741-744` and
backup-recovery path `767-769`) where loading an `OrcaSlicer.conf` (or `.conf.bak`) that ends at
`}` with no trailing newline/checksum line aborts startup with `std::out_of_range`
(`"invalid string position"`).

Found during [ticket 15](15-devicecore-follow-ups.md#gaps) while hand-editing a config fixture.
The code dates from the BambuStudio import (`1555904bef`) and is unchanged at upstream head, so it
is a fork-local fix rather than an upstream pick.

## Root cause

In `src/libslic3r/AppConfig.cpp`:
```cpp
size_t last_pos = total_string.find_last_of('}');
std::string left_string = total_string.substr(0, last_pos+1);
//skip the "\n"
std::string right_string = total_string.substr(last_pos+2);
```
- When `total_string` ends at `}` (or `}\n` with CRLF/LF edge cases), `last_pos + 2 > total_string.size()`, so `std::string::substr` throws `std::out_of_range`.
- When `total_string` contains no `}` at all (`last_pos == std::string::npos`), `last_pos + 1` wraps to `0` and `last_pos + 2` wraps to `1` (or throws on an empty file).
- The `catch` block at line 756 only catches `nlohmann::detail::parse_error`, so `std::out_of_range` escapes uncaught and aborts startup.
- The exact same pattern is duplicated in the `.bak` recovery block at lines `767-769`.

## Scope

1. **Harden `AppConfig::load` on Windows (`src/libslic3r/AppConfig.cpp`):**
   - Guard both the primary load path (`741-744`) and the `.bak` recovery path (`767-769`) —
     ideally via a small shared helper so the two paths cannot drift:
     - Handle `last_pos == std::string::npos` cleanly (treat as corrupt / let JSON parse fail
       into backup recovery rather than throwing `std::out_of_range`).
     - Extract `right_string` safely when `last_pos + 1 >= total_string.size()` or when the
       trailing newline is `\r\n`, `\n`, or absent (so a hand-edited `.conf` ending at `}` logs
       the existing missing-checksum info message and parses `left_string` normally).
2. **Preserve existing behaviour for valid files:**
   - A standard `OrcaSlicer.conf` with a valid `# MD5 checksum ...` trailing line must still pass
     the checksum check without logging a warning.
3. **Add Catch2 regression tests (`tests/libslic3r/`):**
   - Test loading a `.conf` ending at `}` with no trailing newline.
   - Test loading a `.conf` ending at `}\n` (no checksum line).
   - Test loading an empty / brace-less `.conf` (and `.conf.bak` recovery with a `.bak` ending at
     `}`).
   - Test loading a normal `.conf` with a valid MD5 checksum line.

## Verification

1. `xmake build -j2 OrcaSlicer_app_gui` green.
2. `xmake test` — all 7 Catch2 suites green, including the new `[AppConfig]` regression cases.
3. Quick GUI smoke check: launch `orca-slicer.exe --datadir <tmp>` with a hand-edited
   `OrcaSlicer.conf` ending at `}` (no trailing newline) → starts cleanly without aborting.

## Done when

Both primary and backup load paths in `AppConfig::load` handle missing trailing lines / missing
`}` without throwing `std::out_of_range`, Catch2 tests and GUI smoke check pass, and the fix is
committed on `pnp/main`.

## Answer

**Correction.** A `.conf` ending at `}\n` (LF, or CRLF read in text mode) never threw: `last_pos + 2`
then equals the file size. The throwing inputs were a `}` with nothing after it and an empty file,
in either the `.conf` or the `.bak`.

**Fix.** `e2f9fc7d00`: both load paths use one `split_config_file` helper, which yields empty parts
instead of throwing. A brace-less file now fails JSON parsing and goes to backup recovery. A `.bak`
without a valid checksum is still rejected and removed, as before.

### Verification

Windows x64, build tree, scratch `--datadir`.

- Before the fix, 4 of the new test cases failed with `invalid string position`; after it,
  `[AppConfig]` passes (129 assertions, 12 cases).
- `xmake build -j2 OrcaSlicer_app_gui` green; `xmake test` 7/7.
- GUI, `.conf` ending at `}`: the previously packaged build exited with code 1 and logged
  `invalid string position`. The fixed build logged the missing-checksum info line and opened the
  main window and Setup Wizard:
  [startup-no-trailing-newline.png](../assets/32/startup-no-trailing-newline.png).
- Relaunch on the `.conf` that run saved (with its checksum line): no checksum message, and the app
  was still running when stopped after 25 s.

### Gaps

- `.bak` recovery was exercised by tests only, not in the GUI.
- The non-Windows load path is unchanged and unbuilt.
