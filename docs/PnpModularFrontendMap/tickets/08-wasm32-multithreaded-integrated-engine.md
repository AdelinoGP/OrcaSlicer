---
title: Multi-threaded wasm32 integrated engine and pnp-wasm crate
status: open
type: grilling
assignee:
blocked-by: [01, 04]
---

## Question

How do we decouple guest-component compilation from `target_arch = "wasm32"`, complete ADR-0056 §6 (compiling out `wasmtime` and native OS/C++ dependencies), and build a multi-threaded `wasm32-unknown-unknown` (`SharedArrayBuffer` + `wasm-bindgen-rayon`) `pnp-wasm` **Transport Adapter** over `slicer-frontend`?

Grounded by [Backend coupling, schema metadata, and wasm32 blocker audit](01-backend-coupling-and-wasm32-audit.md) and [Transport-agnostic slicer-frontend facade and wire contract](04-slicer-frontend-facade-and-wire-contract.md), settle and build:

- **Decouple guest mode from `target_arch = "wasm32"`**: Replace `#[cfg(target_arch = "wasm32")]` guest-component gates across `slicer-macros`, `slicer-sdk`, `slicer-integrated-modules`, and core modules with an explicit guest-component feature/cfg, so **Integrated Modules** compile natively inside a `wasm32` host binary while external `.wasm` guest builds remain unchanged.
- **Sever `wasmtime`, C++, and OS blockers**:
  - Split transport-agnostic dispatch/selection/marshal traits out of `slicer-wasm-host` (completing ADR-0056 §6) so `slicer-runtime` builds with `default-features = false` and zero `wasmtime` dependency.
  - Remove `slicer-gcode` and `slicer-runtime`'s transitive `slicer-helpers` (`meshopt` C++) coupling.
  - Add in-memory (`&[u8]` / `Read + Seek`) entrypoints to `slicer-model-io`, abstract clock/timing (`web-time` / pluggable clock), gate `std::process`/`directories`/`std::fs`, verify `boostvoronoi` & `uuid` (`js` feature) on `wasm32`, and make `slicer-scad` usable behind an optional `scad` feature without `std::thread::Builder`.
- **Multi-threaded `pnp-wasm` crate (`wasm-bindgen` + `wasm-bindgen-rayon`)**:
  - Build `crates/pnp-wasm` wrapping `slicer-frontend` with `wasm-bindgen-rayon` thread-pool initialization (`initThreadPool`), streaming JS progress callbacks, cooperative cancellation, and `xtask` build/packaging support (producing a clean JS/TS + `.wasm` package consumable by `D:\slicerProject\pnp-web`).
  - Integrated modules only (no browser Wasm-in-Wasm host).

Deliverable: Working multi-threaded `wasm32-unknown-unknown` build of `pnp-wasm` + `xtask` build command + automated `wasm-pack` / Node or headless-browser smoke test proving an in-memory STL/3MF slices end-to-end through `slicer-frontend`.
