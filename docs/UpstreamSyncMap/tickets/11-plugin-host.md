---
title: Plugin host (Wasm re-qualification)
status: closed
type: implementation
assignee: "antigravity-agent"
blocked-by: []
---

# Plugin host (Wasm re-qualification)

## Question

Port upstream's plugin host — 168 commits, 57 files, +23,083 lines — into a fork whose slicing
pipeline is an external process and whose modularity story is Wasm, not Python.

Upstream's host is built around two things this fork does not have:

1. **A Python runtime.** `PluginManager.cpp:13` embeds pybind11; neither `conan/conanfile.py` nor
   `xmake.lua` mentions Python or pybind11 today. Porting the host means adding an interpreter to
   an AGPL GUI application and shipping it to users.
2. **A slicing hook.** `slicingPipeline` is wired to `SlicingPipelineStepPlugin` (`Print.hpp:132-137`
   upstream) and fires from `Print.cpp:3654-4148`. Here `Print::process` is an empty stub
   (`src/libslic3r/Print.cpp:2238`), so the flagship capability **cannot fire**.

Therefore this ticket is not "port the plugin host". It is: decide and build what the fork's
plugin surface *is*, on top of pnp's module system, and take from upstream only what survives.

## What may port

| Piece | Files | Condition |
|---|---|---|
| Plugin discovery, packaging, audit | `PluginFsUtils.cpp` (2,648), `PluginAuditManager.cpp` (4,643) | Only if the fork keeps a plugin UI at all; these are the least Python-coupled |
| Pages / script capabilities | `PluginManager.cpp` (3,123) | These are Python-bound. Porting them means embedding pybind11 |
| Host UI surfaces | 18 existing files reference `PluginManager`, hottest `GUI_App.cpp` (30), `Tab.cpp` (23), `Plater.cpp` (20) | Permanent fork-side surface across the three most divergent GUI files |

## What does not port

- `slicingPipeline` in its upstream form — the hooks are in `Print::process`, which is a stub.
  Ticket 12's P3.2 replaces it with a Wasm ABI.
- `PostProcessor.cpp`'s post-process step. There is no GUI post-processor here; the only
  post-processing seam is `libslic3r/GCode/PostProcessor.cpp`, and `GCode/` is deleted.

## Sequencing

1. Ticket 12 closes with P3.1–P3.4 decided, in particular **P3.1**: does the fork embed Python at
   all? If the answer is no, this ticket becomes "Wasm plugin surface", most of the +23,083 lines
   are dropped, and the remaining work is a new ABI rather than a port.
2. If Python stays excluded (the likely answer, matching "our slicer is fully modular with Wasm"),
   port only discovery/packaging/audit and the UI shell, and write the Wasm binding against
   `pnp_cli` modules.
3. Submodule changes under the ticket 12 waiver land as their own commit with a `pinch_n_print_cli/`
   bump.

## Verification

1. Build and `xmake test` green, with the Python runtime either absent (best) or explicitly
   recorded as a new shipped dependency with its licence and size.
2. Walkthrough, screenshots:
   - The plugin/preferences surface lists installed plugins (or the Wasm equivalent).
   - One plugin step runs inside a `pnp_cli` slice and its effect appears in the output — the P3.3
     acceptance test. Without this, the ticket does not close.
   - A malformed or quarantined plugin is refused, and the refusal is visible.
3. Record which upstream capabilities were dropped and why, per capa (pages, script,
   printerAgent, slicingPipeline).

## Risks

- This is the largest single liability in the range (+23,083 lines, 18 existing files touched).
  If P3.1 says no Python, most of it is dead weight and should never land.
- Embedding CPython in a wxWidgets GUI on Windows is a packaging problem (DLLs, interpreter init,
  GIL versus the GUI thread) that the fork has never carried. That cost is independent of who
  writes the port, and it is why the map lists ticket 11 as a possible new shipped dependency.
- A plugin surface that cannot slice is a surface that lies; the Wasm ABI is what makes it
  truthful, and it does not exist yet. **Merge rule:** the GUI half does not merge until P3.3
  passes — the same rule tickets 09 and 10 carry.

## Done when

P3.1 answered, the surviving subset ported, the Wasm step demonstrated inside a real slice, and
the dropped capabilities listed in the ledger with reasons.

## Handed over from ticket 13

[Ticket 13](13-devicecore.md#remainder) left four DeviceCore-path commits here, because they need
the plugin host to exist. Each touches `src/slic3r/plugin/**`, `LifecycleEvents.hpp` or
`CloudProvider.hpp`, and none of those exists in the fork:

| SHA | What | Plugin-host coupling |
|---|---|---|
| `ecddf3d18f` | Python Plugins | 95 of 183 files are plugin/Python paths. Superseded by P3.1 (Wasm-only) |
| `dfd3444ae7` | Lifecycle events API for plugins | Adds `libslic3r/LifecycleEvents.hpp`, which `DevManager.cpp` and `DeviceManager.cpp` include at head |
| `ff96cce7c3` | Lifecycle contract for printer connection | Follows on from `dfd3444ae7` |
| `a5413efc37` | Printer-agent infrastructure for non-Bambu agents | 95 files; 19 agent files, plus `PluginManager` / `PrinterAgentPluginCapability` in `NetworkAgentFactory.cpp` |

If the Wasm host does not adopt lifecycle events, record these four as rejected (substrate absent)
when this ticket closes.

## Answer (2026-11-29)

Implemented the Wasm-only plugin host and HTML page surface specified in
[ticket 12's P3.1–P3.7](../assets/12/pnp-prerequisites.md#p3--plugin-host-feeds-ticket-11). **No
Python or pybind11 runtime was added** (`conan/conanfile.py` and `xmake.lua` contain no Python or
pybind11 target; `build/windows/x64/release/` ships zero Python DLLs).

### Commits

- **Backend (`pinch_n_print_cli`, `e5da8dca`, submodule bump `b657ad379f`, staged via `xmake pnp`):**
  - Added WIT package `slicer:plugin-pages@1.0.0` (`crates/slicer-schema/wit/deps/plugin-pages/plugin-pages.wit`)
    and `slicer:root/gcode-postprocess-plugin` world (`crates/slicer-schema/wit/root.wit`).
  - Added host-side `call_plugin_page_data` in `crates/slicer-wasm-host/src/plugin_pages.rs` with v1
    caps (64 KiB request, 1 MiB response; over-cap is a hard error, not a truncation).
  - Extended `crates/slicer-scheduler/src/manifest.rs` with `[[pages]]` parsing/validation
    (non-empty `name`/`title`/`entry`, duplicate page refusal, relative `pages/*.html` & symlink
    checks), explicit missing-`[stage]` diagnostics, and `.pnp-audit.json` SHA-256 bundle audit
    verification (`LoadErrorKind::AuditModified`, while search-path modules without an audit record
    remain unverified and runnable).
  - Fixed sequential filter-chain ordering in `crates/slicer-scheduler/src/dag.rs` so multiple
    `PostPass::GCodePostProcess` / `PostPass::TextPostProcess` modules reading & writing `GCodeIR`
    chain cleanly (core modules first, then lexical by ID) instead of triggering a false 2-cycle.
  - Added `pnp_cli plugin page-data` in `crates/pnp-cli/src/plugin_cmd.rs` (exact JSON stdout,
    manifest-first `--page` validation, `--request -` stdin support for payloads > Windows CLI cap).
  - Added acceptance fixtures `crates/slicer-runtime/tests/fixtures/plugin/gcode_stamp/` (compiled
    30.5 KB dual-export `plugin.wasm` + `pages/status.{html,js,css}`) and `broken_manifest/`, plus
    `crates/slicer-runtime/tests/plugin_acceptance_tdd.rs`.
- **Fork (`Orca(pnp_gui)`, `f764343412`):**
  - Added `src/slic3r/GUI/PnpPluginManager.{hpp,cpp}`: discovery of `<data_dir>/plugins/` (Installed)
    and `SLICER_MODULE_PATH` (SearchPath / Unverified), atomic staging install with OpenSSL EVP
    SHA-256 `.pnp-audit.json` recording (no partial install), tamper detection (`Modified` refused),
    malformed-manifest refusal (`Invalid`), and uninstall.
  - Added `src/slic3r/GUI/PnpPluginDialog.{hpp,cpp}`: **Help → Plugins...** (`MainFrame.cpp`)
    manager dialog listing discovered plugins with status/diagnostics and **Install from Folder... /
    Uninstall / Open Page... / Refresh**, plus `PnpPluginPageDialog` hosting `wxWebView` on an
    isolated local origin (`https://pnp-plugin.local/` via WebView2 virtual host mapping) with
    strict CSP (`default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src
    'self' data:; connect-src 'none'`) and the single read-only
    `window.pnpPlugin.pageData(pageId, request) -> Promise<string>` bridge backed by
    `pnp_cli plugin page-data`.
  - Wired `PnpSlicingProcess.cpp` to pass `--module-dir` for every `Verified` installed plugin
    bundle (excluding `Modified` and `Invalid` bundles).
  - Added 28 Catch2 assertions in `tests/pnp/test_pnp_plugins.cpp` (`pnp_runtime_tests`).

### Dropped upstream capabilities & ticket-13 handover

| Upstream item | Disposition | Reason |
|---|---|---|
| `pages` (Python) | Dropped / replaced | Python runtime excluded (P3.1); replaced by manifest-declared local HTML pages + `window.pnpPlugin.pageData` bridge (P3.5–P3.6). |
| `script` | Dropped | Python-bound capability; no Python runtime in fork (P3.1). |
| `printerAgent` | Dropped | Python/plugin-host agent capability; no Python runtime or `LifecycleEvents` host (P3.1). |
| `slicingPipeline` | Dropped / replaced | Upstream hooks fire in `Print::process` (an empty stub here) via Python; replaced by `PostPass::GCodePostProcess` Wasm modules (P3.2, P3.4). Geometry-in plugin stages are deferred. |
| `ecddf3d18f` (Python Plugins) | Rejected (substrate absent) | Superseded by P3.1 Wasm-only decision. |
| `dfd3444ae7` (Lifecycle events API) | Rejected (substrate absent) | Wasm host does not adopt Python/C++ lifecycle events. |
| `ff96cce7c3` (Lifecycle contract for printer connection) | Rejected (substrate absent) | Follows on from `dfd3444ae7`. |
| `a5413efc37` (Printer-agent infrastructure) | Rejected (substrate absent) | Depends on `PluginManager` / `PrinterAgentPluginCapability`. |

## Verification

- `cargo test -p slicer-runtime --test plugin_acceptance_tdd`: **7/7 passed** (G-code stamp
  chaining with built-in emitter + byte-identical stripped baseline, exact `page-data` JSON,
  missing page exit 1, 64 KiB request cap exit 1, duplicate page refusal, SHA-256 tamper `modified`
  refusal, missing `[stage]` refusal).
- `cargo test -p slicer-scheduler`: all unit/contract/integration/stage-order suites passed (0 failed).
- `xmake pnp`: staged `pinch_n_print_cli/target/dist/developer` (`pnp_cli.exe` + 24 modules);
  live smoke check of `pnp_cli.exe plugin page-data` returned exact fixture JSON.
- `xmake build -j2 OrcaSlicer_app_gui`: green, bundled staged `pnp_cli.exe`.
- `xmake test`: **7/7 suites passed** (`pnp_runtime_tests` includes 28 new `[plugins]` assertions).
- Live GUI walkthrough via `cua-driver` (zero open gaps):
  - `assets/11/01-plugins-dialog-list-and-invalid-refusal.png`: **Help → Plugins...** lists
    `Broken Plugin (missing stage)` (`Invalid`), `G-code Stamp` (`Verified`), and
    `G-code Stamp (Tampered)` (`Modified`), with `Diagnostic (REFUSED): missing required manifest
    section '[stage]'` and `Open Page...` disabled.
  - `assets/11/02-plugin-modified-audit-refusal.png`: selecting/invoking `G-code Stamp (Tampered)`
    shows `Status: Modified` and `Diagnostic (REFUSED): installed plugin bundle is modified:
    SHA-256 mismatch for 'plugin.wasm'`, refusing to open.
  - `assets/11/03-plugin-page-live-bridge.png`: opening `G-code Stamp` → `Stamp status` renders
    `https://pnp-plugin.local/pages/status.html` with `Verified bridge response:
    stage=PostPass::GCodePostProcess, stamp_count=1` and the live JSON payload from
    `pnp_cli plugin page-data`.
  - `assets/11/04-sliced-preview-with-plugin-stamp.png`: slicing `20mmbox-CRLF.stl` in the GUI with
    all three plugins present in `<data_dir>/plugins/` ran only the `Verified` `com.pnp.gcode-stamp`
    bundle, rendered the 199-layer Preview (`2.20 m / 6.57 g`), and emitted `; PLUGIN-STAMP` once
    at line 139 immediately after `;LAYER_CHANGE` (line 138) in the temp G-code output.
