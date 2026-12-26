---
title: pnp-web stack selection, repo bootstrap, and multi-threaded pnp-wasm worker slice
status: closed
type: grilling
assignee: gemini-helium + user (HITL grilling)
blocked-by: [08]
---

## Question

What web UI / 3D rendering stack and project layout should `D:\slicerProject\pnp-web` use, and how do we bootstrap it as a standalone sibling repository that runs multi-threaded `pnp-wasm` inside a COOP/COEP Web Worker to slice an in-memory STL/3MF end-to-end?

Grounded by [Multi-threaded wasm32 integrated engine and pnp-wasm crate](08-wasm32-multithreaded-integrated-engine.md), settle and build:

- **Tech stack & packaging boundary**: Choose the TypeScript build tool, UI framework (e.g., Vite + React / Svelte / Solid), and 3D viewport engine (e.g., Three.js / WebGPU) for a full-featured sibling web slicer, plus how `pnp-web` consumes the compiled `pnp-wasm` package (local workspace/path package from `pinch_n_print_cli` with reproducible rebuild script).
- **COOP/COEP multi-threaded Web Worker harness**: Configure `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp` in dev/preview serving, initialize `pnp-wasm`'s `wasm-bindgen-rayon` worker pool off the main thread, and wire a typed RPC wrapper around `slicer-frontend`'s JSON request/response/event contract (including cooperative cancellation and live progress streaming).
- **End-to-end smoke slice**: Wire minimal file drop/open (STL/3MF bytes in memory) → `slicer-frontend` slice with default starter config → live progress/cancel UI → downloadable G-code, proving multi-threaded `pnp-wasm` executes cleanly in a real browser with zero Orca dependency.

Deliverable: Initialized `D:\slicerProject\pnp-web` repository with documented dev/build commands, multi-threaded `pnp-wasm` Web Worker integration, and automated browser smoke test proving an in-memory STL/3MF slices and exports G-code.

## Resolution (HITL Grilling, 2026-12-26)

1. **Frontend stack**: **Vite + SolidJS + TypeScript + Tailwind CSS** (fine-grained reactivity for slicer controls and layer sliders, native module Web Worker bundling, and COOP/COEP Vite dev/preview headers for `SharedArrayBuffer`).
2. **3D viewport engine**: **Three.js `WebGPURenderer` (`three/webgpu`)** — WebGPU from day one with automatic transparent WebGL2 fallback and zero-copy `Float32Array` `BufferGeometry` ingestion from `preview-ir`.
3. **`pnp-wasm` packaging**: Local path dependency (`"pnp-wasm": "file:../pinch_n_print_cli/target/pnp-wasm-pkg"`) paired with an `npm run build:wasm` script invoking `cargo xtask build-wasm` (zero committed binaries, fast local rebuild loop).
