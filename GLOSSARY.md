# Orca(pnp_gui) & Modular PnP Frontends

The GUI frontend context for Pinch 'n Print (PnP) — spanning the OrcaSlicer fork, the frontend-agnostic backend contract, and sibling frontends. Core slicing and geometry terms live in [`pinch_n_print_cli/GLOSSARY.md`](./pinch_n_print_cli/GLOSSARY.md).

## Language

**Frontend Facade**:
The transport-neutral boundary through which any slicer frontend invokes Pinch 'n Print's slicing, schema, module, profile, and preview capabilities.
_Avoid_: CLI API, backend glue

**Transport Adapter**:
A thin delivery layer carrying the **Frontend Facade** over a specific runtime boundary, such as a subprocess CLI or an in-browser WebAssembly binding.
_Avoid_: frontend adapter, wrapper

**Frontend Compatibility Adapter**:
An isolated layer translating a specific frontend's native config conventions, unit quirks, or output quirks to and from Pinch 'n Print's canonical domain.
_Avoid_: core shim, translator hacks

**Format Importer**:
A shared reader for a third-party project or geometry file format (such as an Orca/Bambu 3MF archive) usable by any frontend.
_Avoid_: frontend adapter, Orca coupling

**Canonical Schema**:
Pinch 'n Print's authoritative declaration of every configurable setting — its type, preset scope, override granularity, and UI hints — independent of any single frontend.
_Avoid_: Orca config, key table

**Module Catalog**:
The backend-reported inventory of all discovered **Integrated Modules** and external **Plugin Bundles**, including pipeline stages, held and required **Role Claims**, config schemas, and contributed UI pages.
_Avoid_: schema dump, plugin list

**Role Claim**:
A named pipeline responsibility (such as sparse infill, perimeter generation, or support planning) that a module declares it fulfills and for which a holder is selected when multiple modules compete.
_Avoid_: plugin slot, module tag

**Integrated Module**:
A slicer pipeline module compiled directly into the Pinch 'n Print engine binary, requiring no external WebAssembly host at runtime.
_Avoid_: builtin, native module

**Plugin Bundle**:
A distributable directory containing an external WebAssembly pipeline module, its manifest, optional sandboxed UI pages, and an integrity audit record.
_Avoid_: extension, script

**Profile**:
A named, inheritable collection of printer, filament, or process settings in Pinch 'n Print's frontend-neutral format.
_Avoid_: Orca preset, raw config
