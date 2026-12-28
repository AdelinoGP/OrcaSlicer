#pragma once

// PNP fork (SchemaBridgeMap ticket 02): turn the `pnp_cli module config-schema`
// reply into `ConfigOptionDef`s registered in Orca's config core, so every pnp
// module key with no Orca counterpart becomes a first-class Orca key.
//
// Wire contract: pnp emits the *whole* key universe, not just module manifests.
// The reply carries `schema` (per-module manifest fields) and `host` (the keys
// pnp's host built-ins read, which no manifest declares — 62 of them at
// submodule dbf3449c). Both are registered; see ticket 01's inventory for why
// the module half alone is not enough.
//
// GUI-free by design so it can be unit tested: no wx, no file IO, no logging.

#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "libslic3r/PrintConfig.hpp"

namespace Slic3r { namespace GUI { namespace PnpConfigKeys {

// Why a schema key was not turned into a registerable def. Reported so drift
// (ticket 06) can name what it skipped rather than dropping it silently.
struct SkippedKey
{
    std::string key;
    std::string reason;
};

// Parse `schema_doc` into defs for every pnp key that nothing else already
// binds.
//
// `already_bound(key)` must return true for a pnp key that some existing path
// already writes: an Orca key of the same name (the identity-routing case) or
// a curated-table target. Those keep their existing route and get no generated
// control — name match, then curated table, then PNP page, in that order.
std::vector<PnpConfigKeyDef> parse_schema(const nlohmann::json& schema_doc,
                                          const std::function<bool(const std::string&)>& already_bound,
                                          std::vector<SkippedKey>* skipped = nullptr);

// Maps a pnp wire type string onto an Orca ConfigOptionType. Returns false for
// a type this fork does not know how to build a control or a default for; the
// key is then skipped rather than registered as the wrong type.
bool map_wire_type(const std::string& wire_type, ConfigOptionType& out);

// Startup/live path: parse `schema_doc` and reconcile the append-only registry
// against it, excluding every key the curated translator already routes and
// every Orca built-in already bound by name. New keys are appended, keys absent
// from the document are marked inactive (def slots stay alive), returning what
// changed so the caller can backfill presets and migrate carriers. A malformed
// or non-object document changes nothing.
PnpConfigKeySyncResult sync_from_schema_document(const nlohmann::json& schema_doc);

// Same as above, from the raw wire JSON string. Empty/malformed input is a
// no-op returning an empty result.
PnpConfigKeySyncResult sync_from_schema(const std::string& schema_json);

// Compatibility wrapper: parse `schema_json` and append what it yields without
// deactivating keys absent from it. Returns the number of newly added keys. A
// malformed or empty document registers nothing.
size_t register_from_schema(const std::string& schema_json);

// One row of the preserved-key list on the generated PNP page. Ticket 10
// extended the original two stores (print preset + project) to the four
// per-store Purge groups shown on the live page: Print, Filament, Printer and
// Object (the open project's Model carrier).
enum class PnpPreservedSource
{
    // The edited print preset's carrier (Preset::pnp_unknown_config).
    PrintPreset,
    // The edited filament preset's carrier.
    FilamentPreset,
    // The edited printer preset's carrier.
    PrinterPreset,
    // The project 3mf's carrier (Model::pnp_unknown_config) — labelled
    // "Object" on the live page's per-store Purge buttons.
    Project,
};

struct PnpPreservedKey
{
    // The pnp key, as stored in the carrier.
    std::string        key;
    // Human-readable value. The carrier stores the key's serialized JSON
    // fragment (ticket 03), so "smart" arrives as "\"smart\"" and a list as
    // a JSON array; rows render it the way the user would have typed it.
    // A fragment that does not parse is shown raw, so nothing the file holds
    // is ever invisible.
    std::string        value;
    // Which carrier the row came from. One row per (key, carrier) pair: a
    // key present in both stores appears twice, because ticket 03 writes the
    // two carriers back independently (the preset merge and the project
    // merge) and a purge must remove exactly the store that is shown.
    PnpPreservedSource source { PnpPreservedSource::Project };
};

// Render both unknown-key carriers (ticket 03) into the rows the PNP page
// shows: every carrier entry, tagged with its store, sorted by key with the
// preset store first on ties. Empty carriers -> empty rows: the caller
// decides what to render then. GUI-free so the render stays unit-testable;
// the caller decides what a row renders as.
std::vector<PnpPreservedKey> pnp_preserved_key_rows(const ConfigBase::t_unknown_config_values& preset_carrier,
                                                    const ConfigBase::t_unknown_config_values& project_carrier);

// Four-store variant used by the live page's "Preserved Unknown Keys" section
// (Print / Filament / Printer / Object). One row per (key, store) pair, sorted
// by key then store order Print, Filament, Printer, Object.
std::vector<PnpPreservedKey> pnp_preserved_key_rows_for_stores(
    const ConfigBase::t_unknown_config_values& print_carrier,
    const ConfigBase::t_unknown_config_values& filament_carrier,
    const ConfigBase::t_unknown_config_values& printer_carrier,
    const ConfigBase::t_unknown_config_values& object_carrier);

// Human-readable store label ("Print", "Filament", "Printer", "Object").
const char* pnp_preserved_store_label(PnpPreservedSource source);

// Purge one store's carrier (all entries); returns how many keys were removed.
// GUI-free so the per-store purge behavior stays unit-testable.
size_t pnp_preserved_purge_store(PnpPreservedSource                    source,
                                 ConfigBase::t_unknown_config_values& print_carrier,
                                 ConfigBase::t_unknown_config_values& filament_carrier,
                                 ConfigBase::t_unknown_config_values& printer_carrier,
                                 ConfigBase::t_unknown_config_values& object_carrier);

// Display text of one carrier entry: the same rendering the row list uses.
// Empty string when the carrier does not hold the key.
std::string pnp_preserved_value_text(const ConfigBase::t_unknown_config_values& carrier, const std::string& key);

}}} // namespace Slic3r::GUI::PnpConfigKeys
