---
title: DeviceCore follow-ups — agent isolation and later device fixes
status: open
type: implementation
assignee: ""
blocked-by: [13]
---

# DeviceCore follow-ups — agent isolation and later device fixes

## Question

Ticket 13 landed upstream PR #14837 (`edab1c0dc1`), the July Bambu device resync. Which of the
DeviceCore-path commits that landed upstream **after** that PR should follow it, and how should
each one land on top of it?

Graduated from [ticket 13](13-devicecore.md#remainder). None of these has been checked for
applicability. Re-run the ledger method (`git apply --3way --check`, then look for markers) on
each commit against `pnp/main` after ticket 13.

## Candidates

| Group | SHAs | Note |
|---|---|---|
| Agent-isolation series | `1534268183`, `159e577543`, `38f5c84e7f`, `aae83220f1`, `e9d421050e`, `4aa0e1d60b` | Device and access-code changes with no `src/slic3r/plugin/**` paths. They may still assume `a5413efc37`'s agent refactor, which went to ticket 11; check before taking any of them |
| Startup / Device tab | `176bb6062f` (LAN startup crash), `a5be8075e9` (no auto-connect on tab entry), `b86501cd3c` (dev-mode dialog spam), `8d528b2a8f` (printer switch) | `176bb6062f` and `8d528b2a8f` come from the ledger's deferred list |
| LAN / auth | `96d7742974` (per-printer CA), `a8a597c6d5` (LAN drop when cloud connects), `188782518d` (bind by entered address), `de3af0b7de` (Moonraker trusted-client auth) | Touch the agent layer; check against ticket 11's scope |
| AMS / send | `913c622574` (remember last printer, keep AMS-synced filaments), `a5210459ee` (AMS type in settings), `b6ca378b23` (Qidi Box mapping) | |
| macOS only | `f7f0c82abb` (dark-theme backgrounds) | Unverifiable here; the hunks are guarded by `__APPLE__` |

## Verification

Use the same standard as ticket 13: build `OrcaSlicer_app_gui` explicitly (a bare `xmake -j2` is
a no-op on Windows, see ticket 13), run `xmake test` (7 suites), and do a startup and Device-tab
walkthrough. Name which drivers were checked against stubs and which against hardware.
