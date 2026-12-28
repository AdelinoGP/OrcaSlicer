#pragma once

// PNP fork (wayfinder ticket F01): pure translator from an Orca
// DynamicPrintConfig (preset_bundle->full_config(), ~925 keys) to the flat-key
// PNP JSON that rides in the 3MF's project_settings.config sidecar (read by
// `pnp_cli slice` and `pnp_cli support-preview`), plus a classified warning
// vector. Mapping table and tier semantics: .wayfinder/assets/005-preset-to-pnp-config-mapping.md.
//
// This is a pure function: no file IO, no logging, no UI. Every Tier-B/C/D
// record is emitted unconditionally; filtering against defaults and writing
// the jsonl sink is the caller's job (F03, wayfinder ticket 013).

#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "PnpConfigWarning.hpp"

namespace Slic3r {

class DynamicPrintConfig;

namespace GUI {

struct PnpTranslationResult
{
    nlohmann::json                json;     // flat JSON object of PNP config keys
    std::vector<PnpConfigWarning> warnings; // one record per unmapped/lossy orca key
    // Provenance (ticket 05): every Orca key translate() consumed, mapped to
    // the pnp keys it wrote for it. An empty target list means the row read the
    // key but deliberately sent nothing. This is what makes the handled set
    // derivable from the code that does the routing, instead of a parallel
    // list that silently drifts out of date — the failure ticket 01 found,
    // where five settings stopped reaching pnp at a submodule bump and the
    // static handled set went on calling them implemented.
    std::map<std::string, std::vector<std::string>> routed;
};

// SchemaBridgeMap ticket 06: one curated-table row whose pnp-side target the
// live backend no longer declares. The row still runs and still writes the
// name; pnp ignores a key it does not declare, so the Orca setting silently
// stops arriving. This bump produced one — `support_density`, retired for
// `support_base_pattern_spacing`.
struct PnpDeadTarget
{
    std::string orca_key; // the Orca setting the row reads
    std::string pnp_key;  // the pnp key it writes, which the backend no longer declares
};

namespace PnpConfigTranslator {

// The set of config keys the live pnp backend actually reads (SchemaBridgeMap
// ticket 05). Built from a `module config-schema` document; see
// pnp_key_universe_from_schema(). This replaces TIER_A_KEYS as the fork's
// picture of what pnp binds, so a pnp key added upstream reaches the GUI with
// no fork edit.
using PnpKeyUniverse = std::set<std::string>;


// Schema guard (F01 follow-up): validate a translated config against the
// parsed `pnp_cli module config-schema` document and repair every key whose
// wire shape pnp's config resolution would reject — a scalar against a
// declared `*-list` wraps into a one-element list (the single-filament
// `filament_cost` shape that failed every slice with `config resolution
// failed`), and elements are coerced across the number/string line as pnp's
// own acceptance rules allow. What cannot be repaired is dropped — wrong JSON
// type, out of [min, range] bounds, or unknown enum value — appending one
// lossy-fallback warning per dropped key. pnp then falls back to its own
// default, so a config mismatch degrades to a logged warning instead of a
// failed slice. Both wire halves are indexed (per-module `schema[].fields`
// and the `host` array added by wire 1.1.0); keys neither mentions are left
// untouched (pnp ignores them). Repairs are lossless and emit no warning.
void apply_schema_guard(nlohmann::json& config, const nlohmann::json& schema_doc,
                        std::vector<PnpConfigWarning>& warnings);

// Collect every key the backend declares out of a parsed `module config-schema`
// document: the per-module manifest fields plus the `host` array added by wire
// 1.1.0 (ticket 02). Pure. An older document with no `host` array yields the
// module half only, which is what those backends could describe.
PnpKeyUniverse pnp_key_universe_from_schema(const nlohmann::json& schema_doc);

// Role-claim catalog parsed from the `claims[]` table of a `config-schema`
// 1.6.0+ document (ticket 10). Replaces the hardcoded pattern tables: pattern
// dropdown support and holder translation derive every candidate and fallback
// from this catalog.
struct PnpClaimInfo
{
    std::string              claim_id;
    std::string              default_holder;
    std::vector<std::string> candidates;
};
using PnpClaimCatalog = std::map<std::string, PnpClaimInfo>;

PnpClaimCatalog pnp_claim_catalog_from_schema(const nlohmann::json& schema_doc);
void            set_pnp_claim_catalog(PnpClaimCatalog catalog);
void            reset_pnp_claim_catalog();
bool            pnp_claim_catalog_known();

// True when `schema_doc` came from a backend whose wire reports host keys (the
// `host` array added by wire 1.1.0, ticket 02). Gates the drift reconciliation
// below: against a 1.0.0 document the universe is the module half only, and
// ticket 01 measured 14 live curated rows that resolve through host keys — a
// diff there would call all 14 dead. Absence of evidence, not evidence of drift.
bool pnp_schema_reports_host_keys(const nlohmann::json& schema_doc);

// Drift reconciliation (ticket 06). Every non-identity edge in `routed` — the
// rename/remap rows — whose target `universe` does not declare. Identity edges
// (target == source) are excluded: those are the identity pass, which is
// derived from `universe` itself when probed and is the TIER_A_KEYS fallback
// when not, so neither can drift against it in a way this diff would explain.
// A row that deliberately sends nothing has no target and cannot be dead.
// Sorted by orca_key then pnp_key so the log and the notification are stable.
std::vector<PnpDeadTarget> dead_curated_targets(
    const std::map<std::string, std::vector<std::string>>& routed,
    const PnpKeyUniverse&                                  universe);

// The same diff against the curated table as it actually stands: runs the
// *unprobed* translator over a stock default config to harvest `routed`, so
// the rows are read out of the code that routes them rather than restated
// (the same derivation PnpConfigKeys::register_from_schema uses). Unprobed
// because a probed translate()'s identity pass would emit the whole universe.
std::vector<PnpDeadTarget> dead_curated_targets(const PnpKeyUniverse& universe);

// Install the universe for the process. Called at startup after the probe and
// again by the live-reload coordinator whenever modules are installed,
// disabled, enabled or uninstalled. Unlike the key registry old seal this is
// read-only data with no ordinal or preset consequences, so re-installing it is
// harmless and lets tests drive a fixture universe.
void           set_pnp_key_universe(PnpKeyUniverse universe);
// False until set_pnp_key_universe() runs — the fork has not probed, so it has
// no evidence about what pnp binds.
bool           pnp_key_universe_known();
// Clears the installed universe; returns to the unprobed state. For tests.
void           reset_pnp_key_universe();

// `universe` nullptr means "not probed": the identity pass falls back to the
// compiled-in TIER_A_KEYS list so an unprobed translate() keeps behaving as it
// did before ticket 05. The one-argument form uses the installed universe.
PnpTranslationResult translate(const DynamicPrintConfig& full_config, const PnpKeyUniverse* universe);
PnpTranslationResult translate(const DynamicPrintConfig& full_config);

// The Orca keys that reach pnp, derived rather than listed (ticket 05):
//
//     handled(k) = k is itself a key the backend declares      (identity routing)
//               or translate() routed k to at least one such key (curated table)
//
// A curated row whose target no longer exists therefore stops making its source
// count as handled, which is exactly the drift the static set could not see.
std::set<std::string> pnp_handled_keys(const PnpKeyUniverse* universe);

// True when `orca_key` has no PNP equivalent, per pnp_handled_keys() against
// the installed universe. Drives the amber label tint on unimplemented options
// in the settings tabs.
//
// With no universe installed (pnp_cli missing, or the probe failed) every key
// reads unimplemented: without a backend nothing reaches pnp at all, so the
// tint is literally true and the broken install is visible on every tab rather
// than only on the PNP page's error banner.
bool pnp_key_is_unimplemented(const std::string& orca_key);

// True when `orca_value` of a pattern key maps to a candidate module holding
// the fill-role claim the key translates to, derived from the installed
// `claims[]` catalog. Drives the per-item yellow tint in pattern dropdowns
// (including internal_solid_infill_pattern, which the old static table missed).
bool pnp_pattern_value_supported(const std::string& orca_key, const std::string& orca_value);

// True when `orca_key` is an infill-pattern enum key whose values are
// per-value checked against pnp support (sparse/top/bottom/internal solid).
// Gates the per-item dropdown tint: only these dropdowns get tinted items.
bool pnp_pattern_key(const std::string& orca_key);

} // namespace PnpConfigTranslator

}} // namespace Slic3r::GUI
