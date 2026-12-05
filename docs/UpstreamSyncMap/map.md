---
labels: [wayfinder:map]
title: Upstream OrcaSlicer sync (2.5.0-pnp → 2.6.0-dev)
---

# Upstream OrcaSlicer sync

## Destination

The 3,554 upstream commits between `pnp-fork-base` and upstream head are triaged once, and the
worthwhile ones land in this fork — hardening, crash and format fixes, profile data, translations,
and the feature subsystems that survive the fork's removals — each with a pnp-side prerequisite
named where the GUI cannot honour it alone.

Three things are true when this map is done:

1. Every candidate in the range has a recorded disposition in [the ledger](ledger.md)
   (adopted / deferred / rejected + reason). A future pass reads the ledger instead of
   re-surveying 3,554 commits.
2. The adopted picks are on `pnp/main` with build, test, and screenshot evidence per ticket.
3. Each feature ticket names what `pnp_cli` must implement before its UI is truthful, and that
   work is scheduled rather than hidden behind a disabled control.

**Extension (user request, 2026-11-30):** once the Design tab lands, `pnp_cli`'s OpenSCAD
ingestion is exposed through it, through Prepare `File → Import`, and through `McpControl`
([ticket 24](tickets/24-pnp-openscad-in-design-tab.md), graduated to
[tickets 27](tickets/27-pnp-scad-cli-prerequisites.md)–[28](tickets/28-design-tab-openscad-and-windows-mcp.md)).
This is fork-native work, not an upstream pick, and the only part of this map that is not a sync.

## Notes

- **Range.** Base is tag `pnp-fork-base` = `33909a51cd` (2026-07-16, upstream `2.5.0-dev`,
  `SLIC3R_VERSION 02.06.00.51`). Head is `refs/remotes/main/main` = `808dd7dff83f`
  (2026-11-25, `2.6.0-dev` / `02.08.01.55`). Between them: 3,554 commits, 2,977 non-merge, with
  132 fork-local commits ahead. Note the base is **`2.5.0-dev`, not tag `v2.5.0`**: that tag is
  3,292 commits later and is not an ancestor of `main/main`.
- This map is a successor to [BootstrapMap ticket 002](../BootstrapMap/tickets/002-upstream-sync-strategy.md),
  which set the cherry-pick-only policy; it does not replace it.
- Domain: C++17/wxWidgets fork (this repo) + Rust backend (`pinch_n_print_cli/` submodule, binary
  `pnp_cli`). Windows x64 is the only verified target.
- Tracker: local markdown, same convention as the other maps. Tickets live in [tickets/](tickets/);
  frontmatter `status/type/assignee/blocked-by` is authoritative. Frontier = open, unassigned, all
  `blocked-by` closed.
- **Ledger is the artefact that matters.** [ledger.md](ledger.md) carries one row per candidate:
  upstream SHA, disposition, ticket id, evidence.

## Standing rules (decided 2026-11-25, grilling)

1. **Cherry-pick only, no merge.** Reaffirmed against a 3,554-commit gap: upstream still ships
   `CMakeLists.txt` and a live `Print::process`, so a merge would re-litigate the slicing rip-out
   across hundreds of files for no functional gain. ~1,000 in-range commits are permanently
   unreachable for this reason, not for lack of value.
2. **Relevance = fixes, security, profile data.** Upstream *features* enter only through a ticket,
   never as a drive-by pick. A ticket names a pnp prerequisite when the feature's effect is
   produced by `pnp_cli` (tickets 09, 10, 11) or when it does not (tickets 08, 13, 14); the
   prerequisite is the rule, not the ticket format.
3. **Removal boundary stands.** No pick may resurrect SLA, the calibration generators, native
   slicing (`Print::process` — an empty stub at `src/libslic3r/Print.cpp:2238`), or anything under
   the deleted `GCode.cpp` / `GCode/`.
4. **Always hand-port on conflict**, including *partial* picks with deliberately omitted hunks.
   Every fork-side divergence is recorded in the ledger, because it is permanent merge surface.
5. **Applicability is measured, never inferred.** A pick is `CLEAN` only when
   `git show <sha> | git apply --3way --check -v --exclude='tests/*'` produces no conflict markers.
   **Exit codes alone are unsound**: `--3way --check` returns 0 while leaving markers, which is
   how a first draft over-reported 19 clean picks instead of 12.
6. **Test hunks are a separate, per-pick decision.** Their paths differ here, so source verdicts
   exclude `tests/**`. Registration is **automatic** for `tests/libslic3r/*.cpp`
   (`xmake.lua:1247`); only `tests/pnp` lists files explicitly. Porting a test whose file is absent
   means taking the whole upstream file; porting one that conflicts means a hand-port in a file the
   fork owns. The ledger keeps the per-pick table.
7. **Translations: wholesale.** Safe because the fork has made **zero** `.po` edits since the fork
   base. Catalogs must match the
   [localization glossary](https://github.com/OrcaSlicer/OrcaSlicer_WIKI/blob/main/guides/localization_glossary.md)
   per `AGENTS.md`.
8. **Dependencies move only when forced** — a security advisory, or unblocking a pick.
   `conan/conan.lock` stays the authority; upstream CMake/vendored churn has no target here.
9. **Profiles ship with their keys, and with the ignore-set fix.** The refresh lands together with
   the missing config keys and with removal of `filament_prime_volume` from the obsolete-key
   ignore set — otherwise the keys are present and still cleared.
10. **No defensive UI gating.** [BootstrapMap ticket 012](../BootstrapMap/tickets/012-v1-ui-surface-restrictions.md)
    decided the fork builds no hiding, gating or blocking against a PNP gap. The warning channel is
    a separate axis — [ticket 013](../BootstrapMap/tickets/013-config-warning-ux.md) chose log-only
    and was later reopened, so gaps now surface as a `WarningNotificationLevel` notification; that
    is informational, not a gate. A feature whose backend half is missing **does not merge**
    rather than merging behind a dead control.
11. **Ticket size ≈ 6 picks**; tickets are the working unit, and each ticket ends with a GUI
    walkthrough rather than each pick.
12. **Verification per ticket:** `xmake -j2` build + `xmake test` (seven suites), then a real GUI
    walkthrough of the behaviour the ticket changes, with screenshots. Agent-run; the user
    spot-checks.

## Measured facts behind these rules

Verified in this repo against the fetched upstream, 2026-11-25:

| Fact | Measurement |
|---|---|
| Range | 3,554 commits / 2,977 non-merge; 1,497 touch `src/slic3r/GUI/**`, 699 are GUI-only |
| Out of reach by construction | 322 commits touch deleted `GCode.cpp`/`GCode/`; 265 on CAD paths; 168 plugin host; SLA/calibration series |
| Hardening wave | 8 picks — **4 CLEAN**, 4 CONFLICT (source hunks, tests excluded) |
| Crash/format shortlist | 16 adopted picks — **8 CLEAN**, 8 CONFLICT; plus `d7534d7fb9` (CONFLICT) = 17 |
| Fix picks overall | 24 picks: 12 CLEAN / 12 CONFLICT; with the added prerequisite, 25 rows and 13 conflicts |
| Config-key gap | upstream 1,016 `this->add()` keys vs fork 848 → **170 missing**; **19** referenced by shipped presets across **673 files** |
| Ignore-set trap | `filament_prime_volume` is in the fork's obsolete-key ignore set (`PrintConfig.cpp:8405`), so adding the key alone leaves 447 presets cleared |
| No profile-load test | `grep -rl resources/profiles tests/` is empty; no suite parses the shipped JSON |
| Profiles are pure upstream | `git diff 33909a51cd HEAD -- resources/profiles` is **empty** — no fork-local profile edits |
| Profile churn | 13,000 files changed (rename-detected), 145 vendor directories, **72** vendor index `version` bumps |
| Translations | 157 commits (125 non-merge, 103 `.po`-only), +683,058/−296,957; upstream 23 catalogs including `eu` |
| Feature portability | UltiMaker +1,184 (6 commits) / CAD +45,608 / DeviceCore +6,931 (56 files already here, 3 diverged) / IMEX +3,528 / plugins +23,083 / belt +2,625 |

## What existing users will notice

The docs are honest about behaviour changes, not just fixes:

- Downloads are renamed to a free filename (`41eeaf3883`) — a file with a clashing name no longer
  overwrites.
- Some accessory files stop opening (`203bc63f35`). An attachment outside the extracted auxiliary
  directory is refused, and a file type that can run as a program asks for confirmation first.
- Project names, authors and descriptions from a 3MF are no longer rendered as live HTML
  (`203bc63f35`): names are text, descriptions keep only plain formatting, http(s) links and https
  images.
- 3MFs with a cyclic component graph, a plate id below 1, or malformed paint data are now refused
  or repaired instead of crashing or exhausting memory (`a124b7d2df`, `490d134507`).
- A printer that answers with HTML or truncated JSON no longer takes the app (or the upload queue)
  down (`e40030cf81`).
- Malformed OBJ/DRC files that were tolerated are now refused (`8ffd3e514e`).
- A filament's compatible-printer list survives project load (`38f12b1357`).
- Auto Drop for 2.4.x projects keeps the project's value instead of re-enabling itself
  (`4c2ae6d202`).
- GPU failure now raises a notification instead of failing silently (`3c72223aaf`).
- Adding the missing keys makes those options *present but inert for slicing* until `pnp_cli`
  consumes them. Unmapped options are tinted amber per BootstrapMap 013's reopening; whether these
  keys render tinted cannot be verified until tickets 09/10 add their controls, and stock filament
  presets may begin warning once the keys are mapped.
- Bambu printers now use the **02.08.01 network plug-in** series. A fresh install downloads it,
  and it hot-reloads without a restart. The Device tab, AMS mapping, send checks and print
  options follow upstream's July resync (`edab1c0dc1`). Projects saved by this build carry
  `02.08.01.55`, so an older fork build will see them as coming from a newer version.
- Bambu printers and the AMS receive Bambu's own filament ids again. Ticket 03's profile
  snapshot brought upstream's content-addressed ids (`GFA00` → `OFoiVqVM`); until ticket 15
  (`4aa0e1d60b`) nothing translated them at the printer boundary.
- Filaments an AMS sync put in the slots stay there after a restart (`913c622574`, partial).
  A cloud reconnect no longer drops the session of a LAN Bambu printer (`a8a597c6d5`).
- [Ticket 25](tickets/25-printer-agent-ui-core.md) landed the opt-in
  `(Experimental) Use printer agents instead of print hosts` toggle (Preferences → Developer,
  **off by default**, routing through built-in C++ printer agents), and moved the Printer Agent
  selector from Physical Printer Settings into Printer Settings. Existing configs migrate
  losslessly; rolling back to an older fork build does not crash and keeps pre-existing Bambu LAN
  bindings, but LAN printers newly bound after `#15147` require re-entering the access code once.
- A 23rd UI language appears: **Basque (Euskara)**, listed in Preferences → Language. It arrives
  with the upstream catalog snapshot and upstream's own opt-in (`f894d08881`).
- Keyboard shortcuts can be rebound (Preferences → Control → Keyboard; [ticket 22](tickets/22-assignable-shortcuts.md)).
  The defaults are unchanged, with these exceptions. `Ctrl+Q` quits on Windows. `Ctrl+Tab` /
  `Ctrl+Shift+Tab` cycle the main tabs. `Ctrl+1`…`Ctrl+4` typed in a settings field no longer
  switch tabs: AltGr layouts typed `{ ~ #` through that path. Unbound "Go to the … tab" shortcuts
  are available. A binding saved by this build lands in a `shortcuts` section of `OrcaSlicer.conf`,
  which older builds ignore.
- STEP, AMF and geometry-only 3MF imports keep the file's body names, and ask how to load them
  ([ticket 23](tickets/23-import-body-names.md)). New installs default to splitting STEP compounds;
  existing configs keep their setting, and multi-body parts then keep Orca's names. Splitting now
  also imports surface bodies that were dropped before.
- The parametric **Design** tab is available behind Preferences → General → Features →
  *CAD feature (experimental)* (**off by default**, restart required; [ticket 20](tickets/20-design-tab-gui.md)).
  Existing users see no Design tab until opted in; the Prepare and Design sidebars now share the
  dockable/collapsible `AuiMgr` layout (View → *Reset Window Layout*). CAD-only `.3mf` projects
  opened while the toggle is off warn without losing `Metadata/orca_cad.bin` on save.
- [Ticket 26](tickets/26-non-bambu-printer-agents-sync.md) syncs the Moonraker, Qidi, Creality and
  Snapmaker printer agents. **With printer agents off** users also see: Moonraker "Upload and
  Print" lets Moonraker start the job itself; the Creality send dialog opens immediately and fills
  in the CFS slots when the printer answers; a Creality printer that stops responding times out
  instead of hanging. The print dialog no longer blocks when a printer (Bambu included) reports no
  nozzle type or size, and "Storage needs to be inserted" now reads "Insert storage or free up
  space". A filament type with no matching preset is no longer synced as some other material.
- With [PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner](tickets/27-pnp-scad-cli-prerequisites.md)
  and [OpenSCAD in the Design tab, Prepare import, and Windows McpControl](tickets/28-design-tab-openscad-and-windows-mcp.md)
  landed, `.scad` scripts can be authored/customized as parametric Design-tab features (with cached
  B-rep fallbacks so older builds still open the `.3mf`, and zero auto-execution on load),
  imported directly onto the Prepare plate, and driven over Windows `AF_UNIX` `McpControl`
  (`%LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock`). Self-contained single-script SCAD only in
  v1 (`include`/`use`/`import`/`surface` remain denied by `DenyAllResolver`).

## Build and packaging consequences

- **No app version bump; one plug-in compatibility bump.** `SoftFever_VERSION` stays
  `2.5.0-pnp`. [Ticket 13](tickets/13-devicecore.md) moved `SLIC3R_VERSION`
  `02.06.00.51` → `02.08.01.55` with upstream PR #14837, because that value keys the Bambu
  network plug-in download (user decision, 2026-11-27). The `version_inc` mirror and
  `version_guard` in `xmake.lua` moved in step. The same value stamps 3MF/preset metadata
  and drives the "newer version" check (see the ticket). The 72 vendor `version` fields ticket 03 bumps are **profile-data** versions, not app
  versions — but ticket 03 must still check how `PresetUpdater::sync_printer_config` behaves when
  a 2.8-era vendor profile lands under a 2.6 app number.
- **Submodule drift.** Tickets 09, 10 and 11 may edit `pinch_n_print_cli/` under the ticket 12
  waiver. That moves submodule HEAD, which the `.pnp-stamp` guard
  ([SchemaBridgeMap ticket 16](../SchemaBridgeMap/tickets/16-restage-on-bump-guard.md)) compares
  against the staged backend; every such commit must be followed by `xmake pnp`, and the build
  fails loudly until it is. That is by design.
- **No new shipped dependency except possibly one.** Tickets 01–13 add none. Ticket 11 adds
  nothing now that P3.1 chose Wasm-only; its HTML pages are host-rendered local assets, not a
  runtime. Ticket 14 vendored SLVS (GPLv3) in `deps_src/SLVS/`, since no Conan recipe exists. Only
  the tests link it until ticket 19, and its licence file must travel with the shipped tree from
  then on. **OCCT moves 7.6.0 → 8.0.1** (ticket 17, landing in ticket 19), via the repo recipe
  (`conan/recipes/opencascade`, ported from Conan Center's 8.0.1 with tcl/Draw removed). STEP
  import changes for every user, not just Design-tab users. Once [ticket 27](tickets/27-pnp-scad-cli-prerequisites.md)
  lands, `xmake pnp` enables `pnp-cli/scad` by default when `slic3r_cad` is on (statically linking
  C++ Manifold via CMake + MSVC and embedding 12 Liberation TTF fonts, no extra Windows runtime
  DLLs), and `layout.lua` ships the OpenRSCAD, Manifold, and Liberation Fonts (SIL OFL 1.1)
  licence notices under `licenses/`.

## Open assumptions

- **Seven PRs, not one.** Every ticket is assigned:
  - **A — profiles:** ticket 03.
  - **B — fixes:** tickets 01, 02, 04, 05, 06, 07, 08, 13, 15, plus the graduated printer-agent
    tickets 25 and 26 (ticket 16 is a closed grilling and carries no code). One PR because each
    is a small, independently revertable commit; the translation snapshot rides along as its own
    commit.
  - **C — CAD:** tickets 14, 19, 20, because +45,608 lines needs its own review. It also
    carries the OCCT 8.0.1 bump (in ticket 19) and the adopted GUI groundwork, tickets 21–23
    (user decision, ticket 18). Tickets 17 and 18 are grillings and carry no code.
  - **D / E / F — IMEX, belt, plugins:** tickets 09, 10, 11. Each is a feature with a backend
    half and its own acceptance slice, so each gets its own PR. Ticket 12 closed 2026-11-27; all
    three are unblocked, in the decided order belt → IMEX → plugin.
  - **G — OpenSCAD (fork-native):** tickets 27 (`pinch_n_print_cli` SCAD prerequisites + bundling
    + `PnpScadRunner`) and 28 (Design tab + Prepare import + Windows `McpControl` + SCAD tools).
    Ticket 24 is a closed grilling and carries no code.
  One PR carrying everything would serve none of these reviews.
- **Runner-ups ticketed:** the 10 remaining lower-priority crash/UI fixes named in the ledger
  (2 of the original 12 already landed in ticket 15) are now tracked in
  [ticket 29](tickets/29-runner-up-crash-fixes.md) for applicability checking and porting.

## Tickets

| # | Ticket | Blocked by | Picks |
|---|---|---|---|
| 01 | [Security hardening — clean picks](tickets/01-security-clean-picks.md) | — | 4 |
| 02 | [Security hardening — hand-ported](tickets/02-security-hand-ports.md) | — | 4 |
| 03 | [Profile sync, keys, and the ignore set](tickets/03-profile-sync-and-keys.md) | — | data + 19 keys |
| 04 | [Crash and format fixes — clean picks](tickets/04-crash-format-batch-a.md) | — | 6 |
| 05 | [Crash and format fixes — mixed](tickets/05-crash-format-batch-b.md) | — | 6 |
| 06 | [Crash fixes — hand-ported](tickets/06-crash-format-hand-ports.md) | 03 | 5 |
| 07 | [Translation catalogs](tickets/07-translations.md) | — | 23 catalogs |
| 08 | [UltiMaker host](tickets/08-ultimaker-host.md) | — | 6 commits |
| 09 | [IMEX / iXex multi-gantry](tickets/09-imex.md) | — | 45 |
| 10 | [Belt printers](tickets/10-belt-printers.md) | — | 54 |
| 11 | [Plugin host](tickets/11-plugin-host.md) | — | 168 |
| 12 | [PNP prerequisites for ported features](tickets/12-pnp-prerequisites.md) | — | — |
| 13 | [DeviceCore / printer agent](tickets/13-devicecore.md) | — | 1 PR (52) |
| 14 | [Design / CAD](tickets/14-design-cad.md) | — | 265 |
| 15 | [DeviceCore follow-ups — agent isolation and later device fixes](tickets/15-devicecore-follow-ups.md) | 13 | 18 |
| 16 | [Printer-agent UI series — agent mode, access codes, per-agent devices](tickets/16-printer-agent-series.md) | 15 | grilling |
| 17 | [CAD geometry kernel — OCCT 7.6 or 8.0.1](tickets/17-cad-occt-baseline.md) | 14 | grilling |
| 18 | [CAD GUI substrate — adopt or hand-port around](tickets/18-cad-gui-substrate.md) | 14 | grilling |
| 19 | [CAD document model and 3MF recipe round-trip](tickets/19-cad-document-model.md) | 17 | `libslic3r/CAD` |
| 20 | [Design tab GUI port](tickets/20-design-tab-gui.md) | 17, 18, 19, 21, 22, 23 | `GUI/CAD` + seams + `AuiMgr` |
| 21 | [Lazy main-window pages](tickets/21-lazy-main-window-pages.md) | 18, 25 | #15811 + follow-ups |
| 22 | [Assignable keyboard shortcuts](tickets/22-assignable-shortcuts.md) | 21 | #15706 + follow-ups |
| 23 | [Keep original body names on STEP, AMF and 3MF import](tickets/23-import-body-names.md) | 22 | #17050 + #16840 |
| 24 | [PnP OpenSCAD in the Design tab and MCP](tickets/24-pnp-openscad-in-design-tab.md) | 18 | grilling; fork-native |
| 25 | [Printer-agent UI, device isolation, Moonraker auth and Bambu CA](tickets/25-printer-agent-ui-core.md) | 16 | 8 picks (#15110–#17086) |
| 26 | [Non-Bambu built-in printer agents sync (Moonraker, Qidi, Creality, Snapmaker)](tickets/26-non-bambu-printer-agents-sync.md) | 25 | #16723 + ~19 agent fixes |
| 27 | [PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner](tickets/27-pnp-scad-cli-prerequisites.md) | 24 | fork-native (`pnp_cli` S1–S5) |
| 28 | [OpenSCAD in the Design tab, Prepare import, and Windows McpControl](tickets/28-design-tab-openscad-and-windows-mcp.md) | 20, 27 | fork-native (Design + Prepare + MCP) |
| 29 | [Runner-up crash and UI fixes (deferred ledger triage and port)](tickets/29-runner-up-crash-fixes.md) | — | 10 deferred picks |
| 30 | [Project page abort (`0xc0000409`) on `.3mf` files containing `Auxiliaries/`](tickets/30-project-page-auxiliaries-abort.md) | — | fork-local bug |
| 31 | [xmake build-harness fixes — Windows default target and `resources/` refresh](tickets/31-xmake-default-target-and-resources-refresh.md) | — | fork-local build |
| 32 | [`AppConfig::load` Windows abort on `.conf` ending at `}` with no trailing line](tickets/32-appconfig-load-trailing-brace-abort.md) | — | fork-local bug |
| 33 | [Key press before the 3D view initializes crashes](tickets/33-gizmo-shortcut-before-init-crash.md) | — | #16268 |

Order is the decided one: security → profiles → crashes → features.

## Decisions so far

<!-- one line per closed ticket: [title](tickets/NN-slug.md) — gist -->

- [Security hardening — clean picks](tickets/01-security-clean-picks.md): four CLEAN picks landed
  as `3c18052abf`, `f8afe3a5aa`, `0d87b1d20f`, `03463e1592`; all three test halves ported (two by
  hand), 7/7 suites green, six walkthrough screenshots. STL/3MF refusals are log-only.
- [Security hardening — hand-ported](tickets/02-security-hand-ports.md): four CONFLICT picks landed
  as `77f2c943d6`, `f831718b08`, `7efd6d971d`, `69e6f9ef2d`. The cycle guard needed its in-range
  precondition `92ab583ecc`, so both are one commit; `TriangleSelector` is ported against the base's
  pre-`42f708bbb6` leaf encoding; `PrintHost` has no lifecycle events to pair, so the catch sits in
  `perform_job`. Tests: 149 + 54 + 24 assertions in the ported cases, 7/7 suites green. A harness
  fix (`14b761f8ca`) makes `slic3rutils_tests` actually run Catch2 instead of minilzo's self-test.
  Walkthrough found the Project page aborts on projects carrying `Auxiliaries/`, **on the pre-change
  package too** — pre-existing and ruled out of scope; the accessory-open guard is therefore
  unit-tested, not click-through.

Tickets 01 and 02 are closed. The map otherwise records the grilling of 2026-11-25 and the two
review rounds that followed: the applicability method (exit codes lie), the `filament_prime_volume`
ignore-set trap, the rejection of `32f6db87e8` as a defect this fork never had, the partial-port
plan for `d7534d7fb9`, and the fact that profiles are a pure upstream snapshot.

- [Profile sync, keys, and the ignore set](tickets/03-profile-sync-and-keys.md): the 13,000-path
  vendor snapshot landed as `0cd2ff3bb9` (byte-identical to upstream `808dd7dff8`), with `72` vendor
  index versions new or bumped. The key set landed first (`dc90dcf2d6`): **21** keys, not 19 — a scan
  of literal `this->add()` names misses the two generated `filament_*_toolchange` overrides. The
  obsolete-key set is now upstream's 56 entries exactly (`filament_prime_volume` out, twelve retired
  belt keys in), and `scripts/orca_extra_profile_check.py` mirrors it. Renames: 761 of 836 removed
  preset names carry `renamed_from`; the other 75 are genuine deletions upstream no longer
  references. A new test walks every shipped preset and fails on a key that is neither defined nor
  explicitly allowlisted (`ba1f6242fa`); the 234 vendor-only keys and `gcode_remap_x/y/z` (ticket
  10's) are listed by name. The first GUI load exposed a **third gate**: `remove_invalid_keys` drops
  any declared key absent from `Preset::*_options()`, so the 21 keys also joined those lists
  (`3212071996`) and the test now asserts that membership.

- [Crash and format fixes — clean picks](tickets/04-crash-format-batch-a.md): six CLEAN picks landed
  as `f2537a1757`, `b30138393b`, `8eabfd90cd`, `fd7c341c68`, `29e1a5c703`, `176f569503`. Three test
  halves were hand-ported into the fork's `test_3mf.cpp` / `test_preset_bundle_loading.cpp`; the
  `9b2fcaa53a` test switched to this base's per-variant keys (`filament_flow_ratio`,
  `filament_max_volumetric_speed`), because `pressure_advance` is not in that set here. 7/7 suites
  green; one mirrored-3MF screenshot. Five GUI-only walkthroughs were not click-through and are
  listed as gaps in the ticket.

- [Crash and format fixes — mixed](tickets/05-crash-format-batch-b.md): four of six picks landed as
  `3950da06c6`, `6d3d692e1f`, `4eb5b9f012`, `0f47117209`. Two were **not** landed because the defect
  does not exist at this base: `4c2ae6d202` (Auto Drop) repairs `a338f6ca7d`'s move of the flag to the
  object, and `c9d897b4d0` (Send dialog) patches `update_material_item_pos`, which arrives with the
  unpicked `5cf7e27c23`; an instance-level pin test (`63cf70cee6`) covers the first. `eda4062d68`
  was hand-ported into fork-owned `load_files`; `3c72223aaf`'s GL failure is a one-shot error dialog,
  not a per-frame notification. 7/7 suites green; GUI scenarios 2, 3, 4 observed, 1, 5, 6 not
  reachable (gaps in the ticket).

- [Crash fixes — hand-ported](tickets/06-crash-format-hand-ports.md): four of five picks landed as
  `a816ed8d64` (disjoint per-extruder printable areas fall back to the whole bed instead of indexing
  an empty intersection), `91fba6e8b3` (object-speed edit with no matching variant falls back to the
  extruder's first variant), `31e929bda0` (a project load no longer wipes compatible printers) and
  `c30bb752f2` (decimal-comma nozzle diameters read C-locale). `e56fd1ed44` is **not landed — defect
  absent**: its import-order read arrives with the unpicked `fa5f7e3db4`. `d7534d7fb9`'s
  `get_shared_printable_polygon` hunks are omitted (`7c73739e1a`, unpicked), and its validate message
  needed a minimal equivalent of the unpicked `4303d723a1` check. 7/7 suites green; the disjoint-area
  fixture rendered the Prepare plate, no before-fix run; the other GUI cases are gaps in the ticket.

- [Translation catalogs](tickets/07-translations.md): the 23-catalog snapshot landed as
  `7d23195426` (byte-identical to upstream `808dd7dff8`, +569,954/−135,000) with `f894d08881` as
  `575818d4e1` (Basque in the Preferences filter, "Euskara"). `eu` ships at 95.5% coverage (447 of
  9,918 untranslated); `list.txt` stays the fork's copy. `msgfmt --check-format` compiles all 23,
  but **xmake never runs gettext** — `scripts/run_gettext.bat` does, and the `.mo` files are
  gitignored, so a package needs the script run first. The de/fr glossary spot-check is 165/185 and
  170/185 exact, with only context-exempt entries, empty glossary cells and upstream's own de
  `Extrude` drift; the only placeholder drifts are two `ru` strings that already existed at the
  base. 7/7 suites green; de/fr/ja/eu captures plus the dropdown listing Euskara are in the ticket.

- [UltiMaker host support](tickets/08-ultimaker-host.md): the host landed as `dc370ee79b`, taken
  at upstream head `808dd7dff8` so the four include-cleanup follow-ups and `e40030cf81`'s hardening
  arrive with it. `PrintConfig.cpp/.hpp`, `PrintHost.cpp` and `PhysicalPrinterDialog.cpp/.hpp`
  applied cleanly; CMake, `.pot`/`list.txt` and the profile half were dropped (ticket 03 already
  made `resources/profiles` byte-identical to head). Stub walkthrough verified the dialog gate, the
  digest GETs (`system/variant`, `auth/check`, `auth/verify`), the API-key POST and a preset
  save/reload round-trip; the upload POST is a recorded gap — the Print button never reached
  `send_gcode_legacy`'s dialog. 7/7 suites green.

- [PNP prerequisites for ported features](tickets/12-pnp-prerequisites.md): the specification is
  [assets/12/pnp-prerequisites.md](assets/12/pnp-prerequisites.md); no code. Plugin host is
  **Wasm-only with HTML pages** (no Python): a plugin is an external module at
  `PostPass::GCodePostProcess`, pages are manifest-declared local assets behind a read-only
  `pnp_cli plugin page-data` bridge, and bundles are SHA-256-audited. IMEX mode travels as
  per-plate `imex_parallel_mode`/`imex_head_filament_map` with identity mapping only; belt applies
  `build_plate_tilt_x` (all three shipped profiles set 45) and must consume `gcode_remap_*`.
  Order: **belt (10) → IMEX (09) → plugin (11)**. The spec corrects two premises: the schema guard
  leaves unknown keys alone (`PnpConfigTranslator.cpp:1091`), and `plate_metadata` is parsed but
  not stamped (`docs/02_ir_schemas.md:446`); the live schema (1.3.0) has none of the new keys.

- [DeviceCore / printer agent](tickets/13-devicecore.md): upstream PR #14837 (`edab1c0dc1`, the
  02.08.01 plug-in plus the Bambu device resync) landed whole as `e2dc72c976`. It 3-way applied
  with no markers, and its only fork edit is a `PnpSlicingProcess.hpp` include swap.
  `SLIC3R_VERSION` → `02.08.01.55` by user decision. 7/7 green. The clean-profile walkthrough
  downloaded and hot-reloaded plug-in 02.08.01.60 and rendered the Device tab; no hardware or
  stub was used. Of the other 49 DeviceCore-path commits: 4 go to ticket 11, 17 to new ticket
  15, 21 are rejected as no-behaviour sweeps, 6 are deferred as non-device GUI changes, and 1
  had already landed. Found on the way: a bare `xmake -j2` is a
  no-op on Windows, and the build-tree `resources/` copy never refreshes.

- [IMEX / iXex multi-gantry support](tickets/09-imex.md): backend P1.0–P1.3 landed in
  `pinch_n_print_cli` (`a72bf524`, submodule bump `a5ee18a8b4`, staged via `xmake pnp`) and the
  fork's C++/GUI half of upstream PR #13086 (`aa14598e32`) landed as `c15df4f1e7`. All 9 P1.1
  keys appear in `pnp_cli module config-schema`; `cargo test -p slicer-runtime --test e2e imex`
  5/5 green (copy offset, primary, non-identity map refusal, mirror, Span refusal); bundled
  `pnp_cli.exe` slices `imex_copy_2tool.3mf` with `SET_PRINT_MODE MODE=COPY01` before `T0`/`T1`;
  `xmake build -j2 OrcaSlicer_app_gui` and `xmake test` 7/7 green (`725` Catch2 assertions in
  `147` `[IMEX]` cases, `1,139` in `pnp_config_translator_tests`). Live interactive walkthrough via
  `cua-driver` caught and fixed two `PnpConfigTranslator.cpp` vector-truncation bugs (`imex_mode_*`
  / `printer_extruder_id` and `printable_area`), and verified Prepare zones/ghosts/IMEX Arrange,
  Printer Settings → Multimaterial mode editor, and live `pnp_cli` Mirror-mode slicing (`SET_PRINT_MODE
  MODE=MIRROR`, alternating `T0`/`T1` mirrored toolpaths in Preview) with all 3 screenshots in
  `assets/09/` and zero open gaps.
- [Plugin host (Wasm re-qualification)](tickets/11-plugin-host.md): **no Python / no pybind11**
  (0 hits in build/shipped tree). Backend P3.1–P3.7 landed in `pinch_n_print_cli` (`e5da8dca`,
  submodule bump `b657ad379f`, staged via `xmake pnp`): `slicer:plugin-pages@1.0.0` WIT package,
  `pnp_cli plugin page-data` verb (64 KiB / 1 MiB caps, exact JSON stdout), `[[pages]]` validation,
  `.pnp-audit.json` SHA-256 verification, sequential `GCodePostProcess` filter-chain DAG fix, and
  `gcode_stamp/` + `broken_manifest/` fixtures (`plugin_acceptance_tdd` 7/7 green). Fork half
  landed as `f764343412` (`PnpPluginManager`, `PnpPluginDialog`, sandboxed `wxWebView` page host on
  `https://pnp-plugin.local/` with strict CSP and `window.pnpPlugin.pageData` bridge, Help →
  Plugins..., `PnpSlicingProcess` verified-plugin wiring, 28 Catch2 assertions). `xmake build -j2
  OrcaSlicer_app_gui` and `xmake test` 7/7 green; live GUI walkthrough verified all 4 screenshots
  in `assets/11/` including `; PLUGIN-STAMP` at line 139 of GUI-sliced G-code; dropped Python
  capabilities and the 4 ticket-13 handover commits recorded as rejected (substrate absent).

- [DeviceCore follow-ups — agent isolation and later device fixes](tickets/15-devicecore-follow-ups.md):
  13 commits landed (`9ace75112a`..`4ae0d50143`), 2 rejected, 6 deferred. The key find:
  `4aa0e1d60b` closes a **ticket 03 regression**. The profile snapshot shipped content-addressed
  filament ids without the Bambu translation, so printers and the AMS got Orca ids. Two later
  translator fixes (`506dd497db`, `a3e4841796`) were added, plus `32b1e69fdd`
  (`AppConfig::set` with a string literal stored `"true"`). The "agent-isolation series" turned
  out to be upstream PRs #15111/#15134/#15147. Their device-isolation, access-code and Moonraker
  auth follow-ons cannot land without #15111's agent mode, so they graduate to ticket 16.
  7/7 green. The walkthrough covered startup with access-less saved LAN printers, a Device tab
  with no auto-connect, the Windows dark-theme chips including live switches, the printer
  picker, and a clean exit. No hardware.

- [Design / CAD tab](tickets/14-design-cad.md): closed as an umbrella. Step 1 landed: SLVS is
  vendored at `deps_src/SLVS` (`SolveSpaceLib@4d8704523e`, hash-verified, no Conan recipe
  exists). It is built by an `slvs` xmake target and proven by an `[SLVS]` smoke test (8
  assertions: a solve, plus contradictory constraints refused). The rest is split, because
  upstream's head CAD code targets **OCCT 8.0.1** (`78a4f2867c`), not the pinned 7.6.0, and the GUI
  stands on unported lazy pages, assignable shortcuts, `AuiMgr` and geometry-only 3MF loading.
  That graduates two grillings (17, 18) and two ports (19, 20).

- [CAD geometry kernel — OCCT 7.6 or 8.0.1](tickets/17-cad-occt-baseline.md): bump to **8.0.1**
  via Conan Center's recipe, as ticket 19's first step. In 7.6, `Standard_Failure` is not a
  `std::exception`, so the head CAD code's catches would let OCCT failures crash the app. STEP
  fixes #16290 and #17720 travel with the bump.

- [CAD GUI substrate — adopt or hand-port around](tickets/18-cad-gui-substrate.md): adopt lazy
  pages (#15811), assignable shortcuts (#15706) and import body names (#17050, with #16840) as
  tickets 21 → 22 → 23, all in PR C. `AuiMgr` rides in ticket 20. Keep upstream's
  experimental-CAD preference plus an xmake `slic3r_cad` option. Port `McpControl` as-is; it is a
  stub on Windows.

- [CAD document model and 3MF recipe round-trip](tickets/19-cad-document-model.md): **OCCT 7.6.0 →
  8.0.1** and `src/libslic3r/CAD` landed. The bump is a *recipe port*, not a ConanCenter swap:
  center's 8.0.1 recipe requires `tcl/8.6.10` even with `with_tk=False` and tcl cannot build under
  VS 18 2026, so the fork recipe moved to 8.0.1 (tcl dropped, Draw off, #17720's seam-pcurve patch
  applied), with `freetype` 2.12.1 → 2.13.2 and `rapidjson/1.1.0` newly unconditional in the lock;
  OCCT built from source because the only Windows static binary is `with_tk=True`. 16 CAD files
  taken at `808dd7dff8`; `Model::cad_recipe` plus `Metadata/orca_cad.bin` (1 GiB cap) and the
  legacy `SnapOrca_cad.bin` read are the whole `Model`/`bbs_3mf` surface. `slvs` moved onto
  `libslic3r`, and `licenses/SLVS.txt` now ships in all four layouts. New headless `[Step]` cases
  import a chamfered plate and a cone as closed solids — upstream's `test_step.cpp` cannot compile
  before ticket 23, so this is the bump's repeatable geometry evidence. `xmake test` 7/7 (649
  cases, 91,373 assertions); GUI walkthrough in `assets/19/`.

- [Printer-agent UI series — agent mode, access codes, per-agent devices](tickets/16-printer-agent-series.md):
  adopt upstream's printer-agent UI foundation **without Python plugins** across two tickets in
  **PR B**: [ticket 25](tickets/25-printer-agent-ui-core.md) (`#15110` `use_printer_agents` off by
  default with built-in-agent tooltip, `#15111` minus its two absent Python-plugin hunks, `#15645`
  undo fix, `#15134` unified `access_code` + "Device (Web)", `#15147` per-agent `local_machines`
  isolation verbatim with no dual-write, `#15550` Moonraker trusted-client auth, `#17062`
  per-printer Bambu LAN CA, and `#17086` remember-last-printer) →
  [ticket 26](tickets/26-non-bambu-printer-agents-sync.md) (non-Bambu built-in agents synced to
  head `808dd7dff8`, including `#16723` minus the reverted `native_device_tab` flag from `#17162`,
  `#16968` 3MF-vs-G-code Moonraker upload fix, and ~19 hang/freeze/sync fixes).
  [Ticket 21](tickets/21-lazy-main-window-pages.md) now blocks on ticket 25 so
  `MainFrame::show_device` and `Plater::on_tab_selection_changing` land in upstream order.

- [Printer-agent UI, device isolation, Moonraker auth and Bambu CA](tickets/25-printer-agent-ui-core.md):
  eight picks landed as `f8df539a66`, `530e383456`, `5641175545`, `ce27649b83`, `7387be61f7`
  (Python-plugin hunks, the plugin-grouped agent list and `PrinterConnectionParams` omitted).
  `use_printer_agents` is off by default; per-agent `local_machines` carry `printer_agent_id`,
  `access_code` and `ca_file` with legacy read fallbacks and no dual-write; an empty Moonraker key
  sends no `X-Api-Key`; the remembered printer is keyed by agent. 7/7 suites green (655 libslic3r
  cases, 39 slic3rutils cases); Preferences toggle and both tab-bar modes captured in `assets/25/`.
  Gaps: Printer Settings dropdown and the dual Device/Device (Web) tabs were not click-reachable
  without a printer preset on this machine; agent switching is covered by unit tests, not hardware.

- [Lazy main-window pages](tickets/21-lazy-main-window-pages.md): landed as **`a8188ca681`** on the
  string-notebook substrate (`56c28fc102` plus parts of `1e87d56482`), which the
  ticket's pick list had not named. `66b300987b` #15811 and `237cd10eb5` #15878 are hand-ported;
  `38df8022e3` rides on the head subsystem files. `3610d8bb35` #16994 and the `237cd10eb5`
  `web/model/index.html` hunk were missing from `a8188ca681` and landed in a follow-up. With
  printer agents on, Bambu-device-tab presets no longer get `Device (Web)`. The main window now
  builds a tab on first show and prebuilds the rest at idle. 7/7 suites green; the three new test files add
  124 assertions in 26 cases. Home, Prepare, Preview, Device (web) and Project were walked in
  light and, after a Preferences language switch to French, in dark mode. **Gap:** the Calibration
  tab never appeared (the configured Anet/Voron printer has no Bambu device tab, and a loaded
  Bambu project kept the web Device layout), so its click-through is unverified even though the
  idle queue registers and skips it correctly.

- [PnP OpenSCAD in the Design tab and MCP](tickets/24-pnp-openscad-in-design-tab.md): the pnp-side
  contract is [assets/24/pnp-scad-prerequisites.md](assets/24/pnp-scad-prerequisites.md) (no code).
  Design tab gets a **parametric SCAD feature** stored on `CadFeatureType::Import` with appended
  v5/v6 length-framed fields (`imported_solid` as cached B-rep fallback, zero version bump, no
  auto-execution on `.3mf` load), reusing existing `GeometryEngine::mesh_to_brep()` (5° coplanar
  merge) and a unified modeless Customizer/Script dialog; Prepare tab gets smart `.scad` import.
  `DenyAllResolver` stays (single-script v1) with a cancelable 30 s process timeout. Windows
  `McpControl` uses Winsock `AF_UNIX` under owner-ACL `%LOCALAPPDATA%\OrcaSlicer\mcp\` and adds
  `scad_inspect`/`scad_create`/`scad_update`/`scad_get` (running `pnp_cli` on the worker thread).
  `pnp-cli/scad` enables by default in `xtask dist`/`xmake` when `slic3r_cad` is on, ships
  OpenRSCAD/Manifold/Liberation OFL 1.1 notices, advertises `capabilities.scad` in `module
  config-schema`, and adds `pnp_cli scad {inspect, eval}` with structured JSON spans. Graduated
  into fork-native **PR G**: [ticket 27](tickets/27-pnp-scad-cli-prerequisites.md) (unblocked now)
  → [ticket 28](tickets/28-design-tab-openscad-and-windows-mcp.md) (blocked by 20, 27).

- [Assignable keyboard shortcuts](tickets/22-assignable-shortcuts.md): `824b216f18` (#15706) plus
  six follow-ups landed as **`0096d7da01`**. One registry now handles key dispatch, menu labels and
  a rebindable dialog (Preferences → Control → Keyboard). Speed Dial and Publish 3MF are dropped
  because this fork has neither. Ticket 10's belt `B` becomes `ToggleBeltRawGcode`, and
  `GoToDesign` is compiled out until ticket 20 defines `SLIC3R_CAD`. 7/7 suites,
  `[Shortcuts]` 376 assertions; a binding changed to `F3` survived a restart and fired.

- [Original body names on import](tickets/23-import-body-names.md): `fa5f7e3db4` (#17050) is
  hand-ported with `e56fd1ed44` and part of `d0966a0502` as `9a1e04cfbd`; four fixes or fragments it depended on
  came along. 7/7 suites; STEP, AMF, geometry-only 3MF and project names walked.

- [Non-Bambu printer agents sync](tickets/26-non-bambu-printer-agents-sync.md): the Moonraker,
  Qidi, Creality and Snapmaker agents are at head `808dd7dff8` as `3d8636d100` (prerequisite
  `5fc9ede429`). `PrinterConnectionParams` replaced ticket 25's CA hook; `native_device_tab`
  was never taken. Taking `Moonraker.cpp`/`CrealityPrint.*` at head also changes the classic
  print-host path. 7/7 suites; the Qidi agent was walked against a stub (plain `.gcode` vs
  `.gcode.3mf`, Box mapping, silent-printer startup and exit). Creality and Snapmaker are
  unit-tested only; no hardware.

- [PnP CLI OpenSCAD prerequisites, bundling, and PnpScadRunner](tickets/27-pnp-scad-cli-prerequisites.md):
  backend S1–S5 landed in `pinch_n_print_cli` (`795f58e0`, submodule bump `db52ea1f21`, staged via
  `xmake pnp`) and the fork build/runner half landed as `31d13586d2`. `xtask dist --scad` +
  `xmake` `pnp_scad` (encoded in `.pnp-stamp`) bundle SCAD-enabled `pnp_cli.exe` (`+8,045,568`
  bytes / `+7.67 MiB`, 51.74 → 59.41 MiB) with all 4 SCAD license notices in `licenses/`.
  `module config-schema` (wire `1.4.0`) advertises `capabilities.scad`, `pnp_cli scad {inspect,
  eval}` emit structured JSON with byte spans over file or stdin (`-`), and wx-free
  `PnpScadRunner` supervises timeout/cancel process-tree termination via per-call Job Objects.
  Dropped wasmtime's unused `profiling` (`ittapi-sys`) feature to avoid MSVC `LNK2005` collisions
  with `manifold-csg-sys` oneTBB. Rust SCAD-on/off + clippy clean; `xmake test` 7/7 green (`108`
  new `[scad]` assertions in `pnp_runtime_tests`); `xmake package` verified. Unblocks ticket 28.

- [OpenSCAD in the Design tab, Prepare import, and Windows McpControl](tickets/28-design-tab-openscad-and-windows-mcp.md):
  landed as `c59d5f8583` (completing fork-native **PR G**). Appends 6 SCAD fields to
  `CadFeatureType::Import` under the existing v5/v6 length-framed recipe layout (no version bump,
  `imported_solid` cached fallback, zero auto-execution or disk read on `.3mf` load; 57 new
  `[CadDocument][scad][recipe]` Catch2 assertions). Adds the Design tab **OpenSCAD…** toolbar
  entry (`design_scad.svg`, gated on `PnpBackend::scad_available()`), unified modeless
  `DesignScadDialog` (Customizer controls + 2D Extrude Height + mesh-to-B-rep settings + raw
  overrides + Script/Diagnostics tab with line:col spans, async worker eval + transactional
  commit/rollback), and Prepare-tab `.scad` import (`PnpScadImportDialog` when parameters or
  `SCAD_NEEDS_EXTRUSION` apply, direct import otherwise). Lifts `McpControl` JSON-RPC out of
  `#ifndef _WIN32` with Windows Winsock `AF_UNIX` under protected owner-only DACL
  `%LOCALAPPDATA%\OrcaSlicer\mcp\orca-cad-mcp.sock` and adds worker-thread `scad_inspect`,
  `scad_create`, `scad_update`, and `scad_get` tools (40 tools total). `xmake build -j2
  OrcaSlicer_app_gui` and `xmake test` 7/7 green; all five GUI & Windows `AF_UNIX` MCP
  walkthrough scenarios verified with 10 screenshots in `assets/28/`.

- [Runner-up crash and UI fixes](tickets/29-runner-up-crash-fixes.md): all 10 remaining deferred
  ledger picks landed on `pnp/main` as 10 commits (`18226e7846`, `f735b050d9`, `a568433461`,
  `3f04142875`, `f5a07368eb`, `431dfc8ed1`, `8ddeeee2da`, `d347fe86f7`, `51e9b3fefb`,
  `deff501504`; 2 CLEAN, 8 hand-ported), emptying the ledger's deferred list. `xmake build -j4
  OrcaSlicer_app_gui` green; `xmake test` 7/7 green (65 new assertions across 7 cases, 0 skipped,
  including `strtod_decimal_point` and OBJ comma-locale tests on Windows); GUI walkthrough
  screenshots in `assets/29/` (OBJ load, Measure tool on/off-model clicks, right-drag pan and
  Prepare/Preview tab switch). Linux/macOS/Wayland paths and three non-walked UI dialogs are
  recorded as gaps.

- [Project page abort](tickets/30-project-page-auxiliaries-abort.md): a file directly under
  `Auxiliaries/` made `ProjectPanel::Reload` throw on a worker thread. Fixed with a non-throwing
  `files_in_subdirectories` helper; 7/7 suites green, and ticket 02's accessory-open click-through
  gap is closed. The loop is also in upstream head, so it was not a fork-local defect.

- [xmake build-harness fixes](tickets/31-xmake-default-target-and-resources-refresh.md): bare
  `xmake` builds the app again (the root-scope `set_default` is removed), and the build tree's
  `resources/` is a junction, or a copy mirrored on every build. xmake's recursive remove follows
  that link into the source tree; see `AGENTS.md`. 7/7 suites and `xmake package` green.

- [Key press before the 3D view initializes](tickets/33-gizmo-shortcut-before-init-crash.md):
  found during ticket 31's launch check; fixed by picking upstream `a28c9c3a82` (`b6de2fca5e`),
  a guard the survey had not picked up. Reproduced before and survived after; 7/7 suites green.

- [`AppConfig::load` abort on a conf ending at `}`](tickets/32-appconfig-load-trailing-brace-abort.md):
  fixed in `e2f9fc7d00` with one split helper for the `.conf` and `.bak` paths; an empty file
  aborted too, `}` plus a newline never did. 7/7 suites green; reproduced before and starts after.

## Out of scope (graduated to fork-local tickets)

The pre-existing fork-local defects below are not upstream picks, so they were kept out of the
upstream-sync PRs; each now has its own follow-up ticket:

- The Project page abort (`0xc0000409`, ucrtbase) on a project with a file directly under
  `Auxiliaries/` — pre-existing and not an upstream pick. Fixed by
  [ticket 30](tickets/30-project-page-auxiliaries-abort.md).
- Two build-harness defects found by [ticket 13](tickets/13-devicecore.md#verification): bare
  `xmake -j2` is a no-op on Windows (`set_default("OrcaSlicer_app_gui")` at `xmake.lua:62`
  selects nothing), and `after_build` (`xmake.lua:932-942`) skips refreshing `resources/` once
  present. Fixed by [ticket 31](tickets/31-xmake-default-target-and-resources-refresh.md).
- `AppConfig::load` on Windows aborts with "invalid string position" when the conf ends at `}`
  with no trailing line (`substr(last_pos+2)` at `src/libslic3r/AppConfig.cpp:744,769`). Found by
  [ticket 15](tickets/15-devicecore-follow-ups.md#gaps) while hand-editing a fixture; dates from
  the BambuStudio import and is unchanged at upstream head. Fixed by
  [ticket 32](tickets/32-appconfig-load-trailing-brace-abort.md).
