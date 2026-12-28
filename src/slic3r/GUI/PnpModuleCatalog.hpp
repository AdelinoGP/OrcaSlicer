#pragma once

// PNP fork (PnpModularFrontendMap ticket 09): GUI-free parser and helpers for
// the backend-owned Module Catalog (`config-schema` 1.6.0 `modules[]` and
// `claims[]`), disabled-module schema filtering, and the reserved
// `pnp_disabled_modules` / `pnp_claim_holders` lifecycle config keys.
//
// Pure: no wx, no file IO, no logging. Shared by the live-reload coordinator,
// the unified Module & Plugin Manager dialog, PnpPluginManager, and unit tests.

#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace Slic3r { namespace GUI {

struct PnpCatalogPage
{
    std::string name;
    std::string title;
    std::string entry;
};

struct PnpCatalogRegionSplit
{
    std::string semantic;
    std::string value_type;
    unsigned    priority { 0 };
};

struct PnpModuleCatalogEntry
{
    std::string                      id;
    std::string                      version;
    std::string                      stage;
    std::string                      provenance; // "integrated" or "external"
    std::vector<std::string>         claims;
    std::vector<std::string>         requires_claims;
    std::vector<PnpCatalogPage>      pages;
    std::vector<PnpCatalogRegionSplit> region_splits;
    bool                             paint_only { false };
    bool                             enabled { true };
    bool                             toggleable { false };
    bool                             enabled_by_default { true };
    std::string                      display_name;
    std::string                      description;
    std::string                      author;
    std::string                      license;

    bool is_integrated() const { return provenance == "integrated"; }
    bool is_external() const { return provenance == "external"; }
    std::string label() const { return display_name.empty() ? id : display_name; }
};

struct PnpClaimCatalogEntry
{
    std::string              claim_id;
    std::string              display_name;
    std::vector<std::string> candidates;
    std::string              default_holder;
    bool                     region_overridable { false };
    bool                     selectable { false };
};

struct PnpModuleCatalog
{
    std::string                  schema_version;
    bool                         has_modules { false };
    bool                         has_claims { false };
    std::vector<PnpModuleCatalogEntry> modules;
    std::vector<PnpClaimCatalogEntry>  claims;

    const PnpModuleCatalogEntry *find_module(const std::string &id) const;
    PnpModuleCatalogEntry       *find_module(const std::string &id);
    const PnpClaimCatalogEntry  *find_claim(const std::string &claim_id) const;
};

// Parse `modules[]` and `claims[]` out of a `config-schema` JSON document.
// Missing/older fields default safely (an older 1.4/1.5 document yields an
// empty catalog with has_modules == false).
PnpModuleCatalog pnp_module_catalog_from_json(const nlohmann::json &doc);

// Apply request/config-level disabled-module state to the advertised catalog:
// sets each module's `enabled` to `enabled_by_default && !disabled.contains(id)`.
void pnp_catalog_apply_disabled_modules(PnpModuleCatalog &catalog,
                                        const std::vector<std::string> &disabled_modules);

// Produce a copy of a `config-schema` document whose `schema[]` entries belong
// only to currently active modules: modules listed in `disabled_modules` and
// modules with `enabled_by_default == false` have their field blocks removed
// (host keys and other modules stay intact), and `modules[].enabled` reflects
// the same selection. Used before key registration/universe computation so a
// disabled module's keys are inactive and hidden.
nlohmann::json pnp_schema_doc_with_disabled_modules(const nlohmann::json &doc,
                                                    const std::vector<std::string> &disabled_modules);

// App-level module lifecycle selection persisted in AppConfig and injected into
// slice config via the reserved keys `pnp_disabled_modules` / `pnp_claim_holders`.
struct PnpLifecycleState
{
    std::vector<std::string>          disabled_modules;
    std::map<std::string, std::string> claim_holders;
};

std::string        pnp_lifecycle_disabled_json(const PnpLifecycleState &state);
std::string        pnp_lifecycle_holders_json(const PnpLifecycleState &state);
PnpLifecycleState  pnp_lifecycle_state_from_json_strings(const std::string &disabled_json,
                                                         const std::string &holders_json);

// Write the reserved lifecycle keys into a slice config payload (only when
// non-empty; backend validates/rejects conflicts fail-closed).
void pnp_lifecycle_write_config(const PnpLifecycleState &state, nlohmann::json &config);

// Read them back out of a config document (accepts the wire shapes the backend
// accepts: array/comma-string for disabled modules; object/array/string for
// claim holders).
PnpLifecycleState pnp_lifecycle_read_config(const nlohmann::json &config);

}} // namespace Slic3r::GUI
