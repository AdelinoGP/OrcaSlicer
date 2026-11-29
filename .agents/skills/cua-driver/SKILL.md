---
name: cua-driver
description: >-
  Fast, background-first desktop GUI automation playbook for `cua-driver` on Windows
  (including wxWidgets / OpenGL apps like OrcaSlicer). Use when launching, driving,
  or capturing screenshots of desktop applications with `cua-driver`.
---

# CUA Driver Playbook (Background-First & Fast)

## 1. Session Setup (Zero-Glide, Low-Latency)

Start a named session with minimal cursor animation so moves do not pay the default
600 ms+ `steady` glide floor and 80 ms click dwell:

```bash
cua-driver call start_session '{
  "session": "<run-name>",
  "cursor_motion": {
    "timing": "fixed",
    "glide_duration_ms": 1,
    "dwell_after_click_ms": 0,
    "arc_size": 0,
    "effects": { "glow": "off", "magnet": "off", "ripple": "off", "squish": "off", "trail": "off" }
  }
}'
```

Always call `cua-driver call end_session '{"session":"<run-name>"}'` when finished.
Never stop a user-owned `cua-driver` daemon.

## 2. Background-First Delivery (Do Not Steal User Focus)

- **Default to `delivery_mode: "background"`** (omit the field). It uses UIA `Invoke` /
  `ValuePattern` and `PostMessage` without raising the window or moving the user's cursor.
- **Only escalate to `"foreground"`** if `cua-driver` returns `background_unavailable` or
  a verified no-op after reading state back.
- **Only use `scope: "desktop"`** when a widget strictly requires real OS pointer hover
  (e.g., wxWidgets `wxEVT_ENTER_WINDOW` + `wxEVT_IDLE` hover-revealed buttons or OpenGL
  `wxEVT_MOTION` pick buffers).

## 3. Pre-Seed Fixtures & Batch with `run_steps`

- **Pre-seed test inputs before `launch_app`:** Write required project settings, plate
  metadata, or profile overrides directly into the fixture (e.g., `.3mf` / temp datadir)
  instead of clicking through tabs and spinboxes in the GUI.
- **Batch known steps in `run_steps`:** Combine sequential actions (`click`, `double_click`,
  `set_value`, `type_text`, `press_key`, `hotkey`, `scroll`, `move_cursor`) in one
  `run_steps` call with `"observe": {}` instead of separate shell invocations.
  *(Note: `wait` is not allowed inside `run_steps`.)*

## 4. Exact Tool & Parameter Cheatsheet

- **`launch_app`:** Uses `"path"` and `"additional_arguments": [...]` (not `target` or `args`).
  Always launch GUI apps via `cua-driver call launch_app` so they run on the interactive
  desktop (PowerShell `Start-Process` from an isolated agent desktop will not composite OpenGL).
- **`list_windows`:** Filter by `{"pid": <int>}` or `{"app": "<exe>"}` (not `process_name`).
- **`get_window_state`:** Requires `"pid"` and `"window_id"`. Use `"include_screenshot": true`
  and `"screenshot_out_file": "<path>"` (not `screenshot_path`). Keep a screenshot in context
  before coordinate clicks (`screenshot_context_missing` occurs if the last read had
  `include_screenshot: false`).
- **Coordinates:** Window-scoped `x, y` are in **screenshot pixels** (the dimensions returned
  as `screenshot_width` × `screenshot_height`), NOT physical window pixels — `cua-driver`
  scales them automatically. `scope: "desktop"` uses physical screen coordinates.
- **`click`:** Multi-click uses `"count": 2` (not `click_count`). Prefer `"element_token":
  "<snapshot_id>:<row>"` (e.g. `"s0000000a:6"`) from the latest `get_window_state` over
  raw coordinates whenever the control is in the UIA tree.
- **Never guess schemas:** If a tool name or argument is uncertain, run
  `cua-driver describe <tool>` once.

## 5. wxWidgets / OrcaSlicer Quirks

- **`set_value` does not commit spin/text controls:** After `set_value` on a UIA `Edit`
  token, click the control (by token) and send `press_key` `"enter"` to trigger
  `wxEVT_TEXT_ENTER` / config commit.
- **Disabled dependent fields:** Setting a parent field to `0` (e.g. `skirt_loops = 0`) can
  disable child controls (`min_skirt_length`) in UIA (`element_disabled`). Edit the child
  first while enabled, or temporarily set the parent non-zero.
- **Hover-revealed & OpenGL-picked controls:** Controls hidden until `wxEVT_ENTER_WINDOW` +
  `wxEVT_IDLE` (like OrcaSlicer's `btn_edit_printer`) or GLCanvas pick icons require
  `move_cursor` (`scope: "desktop"`) + short pause + `click` (`scope: "desktop"`) while the
  target window is visible at those screen coordinates.
