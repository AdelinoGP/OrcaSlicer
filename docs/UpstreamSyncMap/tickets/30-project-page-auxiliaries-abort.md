---
title: Project page abort (0xc0000409) on .3mf files containing Auxiliaries/
status: closed
type: implementation
assignee: "claude-code"
blocked-by: []
---

# Project page abort (`0xc0000409`) on `.3mf` files containing `Auxiliaries/`

## Question

Diagnose and fix the pre-existing fork-local abort (`0xc0000409`, `STATUS_STACK_BUFFER_OVERRUN` /
CRT fail-fast in `ucrtbase.dll`) when opening the **Project** page on any `.3mf` archive that
carries an `Auxiliaries/` directory.

This defect was discovered during [ticket 02](02-security-hand-ports.md#gaps) and reproduced on
the pre-change portable package (`build/package/OrcaSlicer_2.5.0-pnp_windows_x64/`), confirming it
is pre-existing and not an upstream pick regression. It also blocked the click-through
verification of ticket 02's accessory-open restriction (`desktop_open_project_attachment` /
`is_safe_to_open_file_name`).

## Scope

1. **Reproduce & isolate root cause:**
   - Build a minimal `.3mf` fixture containing an `Auxiliaries/` entry (e.g. a benign `.txt`
     attachment and an unsafe/traversal attachment).
   - Open it in `orca-slicer.exe` and navigate to the **Project** tab to reproduce the
     `0xc0000409` abort in `ucrtbase.dll` (inspect crash dump / stack trace, `Project.cpp`,
     `Auxiliary.cpp`, `AuxiliaryModel`, and `resources/web/model/`).
2. **Fix the abort:**
   - Eliminate the CRT fail-fast / invalid parameter / uncaught exception / buffer issue while
     preserving backward compatibility with `.3mf` archives containing `Auxiliaries/` (and
     preserving ticket 02's path-containment and safe-extension guards).
3. **Regression test:**
   - Add a targeted Catch2 test covering the failing code path (auxiliary extraction / model
     loading / path handling) so the crash cannot regress silently.

## Verification

1. `xmake build -j2 OrcaSlicer_app_gui` green.
2. `xmake test` — all 7 Catch2 suites green, including the new regression test.
3. Live GUI walkthrough with screenshots in `docs/UpstreamSyncMap/assets/30/`:
   - Open a `.3mf` containing `Auxiliaries/` and switch to the **Project** tab → page loads
     cleanly without aborting and lists the auxiliary files.
   - Click-through verify ticket 02's accessory-open guard: a benign attachment inside the
     auxiliary root opens cleanly, while an executable/unsafe attachment prompts for confirmation
     and a path-traversal entry is refused.
   - Clean app exit with no new crash dump.

## Done when

Root cause is fixed on `pnp/main`, regression test passes in `xmake test` (7/7), Project page
loads `.3mf` files with `Auxiliaries/` cleanly in a GUI walkthrough with screenshots, and ticket
02's accessory-open click-through gap is closed.

## Answer

**Root cause.** `ProjectPanel::Reload` opened a `directory_iterator` on every direct child of
`Auxiliaries/`, including plain files. On a file it throws
`boost::filesystem::directory_iterator::construct: Not a directory`. The call runs on a
`boost::thread` with no handler, so the process hit `abort()`: `0xc0000409` in `ucrtbase.dll`. The
exception text is also in the crash dumps left from ticket 02's walkthrough.

**Two corrections to the question above.**

- The trigger is a file **directly under** `Auxiliaries/`. A project whose attachments all sit
  inside category folders loaded cleanly before the fix.
- It is **not fork-local**. The same loop is in `pnp-fork-base` and in the fetched upstream head
  `808dd7dff8`. Upstream was not run.

**Fix.** The walk moved to `files_in_subdirectories` (`src/libslic3r/utils.cpp`), which skips
anything that is not a file inside a directory and never throws. `ProjectPanel::Reload` uses it. The
worker thread also catches and logs exceptions from `Reload`, whose other filesystem calls can still
throw. A root-level file stays in the project but is not listed, because the page lists categories
only. Ticket 02's guards are unchanged.

### Verification

- Before the fix, a project with one `Auxiliaries/readme.txt` crashed with `0xc0000409` in 2 of 2
  runs; a category-only project stayed up.
- The new `[utils]` case failed against a faithful extraction of the old loop with the same `Not a
  directory` exception, and passes after the fix (6 assertions). It covers the helper; that
  `ProjectPanel` calls it is covered by the walkthrough.
- `xmake build -j2 OrcaSlicer_app_gui` green; `xmake test` 7/7 green.
- Walkthrough (Windows x64, build tree): root-file, category-only and mixed fixtures open the
  Project tab; no new crash dump; clean exit through the close button.
  - [project-page-accessories.png](../assets/30/project-page-accessories.png): BOM and Other lists.
  - Benign `notes.txt` opened in Notepad (window `notes.txt - Notepad`; not captured, since Notepad
    can show unrelated tabs).
  - `run-me.bat` prompted ([unsafe-attachment-prompt.png](../assets/30/unsafe-attachment-prompt.png));
    **No** logged `not opening` and ran nothing.
  - The archive's `Others/../../traversal.txt` entry was skipped on load and written nowhere.

### Method notes and gaps

- Attachment icons were clicked through WebView2's DevTools port
  (`WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS`), because the web view ignores posted background input.
- The open guard's traversal refusal has no UI path. It was exercised by posting
  `open_3mf_accessory` from the page with a `..` path and an absolute path to an existing `.txt`
  outside the auxiliary root; both logged `not opening` and opened nothing.
- Not walked: answering **Yes** to the prompt, and double-click opening in the *Edit Project Info*
  editor.
- Linux and macOS were not built or run.
