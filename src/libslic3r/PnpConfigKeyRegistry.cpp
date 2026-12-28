///|/ PNP fork — SchemaBridgeMap ticket 02, extended by PnpModularFrontendMap
///|/ ticket 09 (live plugin lifecycle, unsealed append-only registry).
///|/
///|/ Runtime registration of the pnp backend's config keys into Orca's config
///|/ core. Lives in its own translation unit because it is the one place that
///|/ needs to see both the config definition (PrintConfig.hpp) and the preset
///|/ option lists (Preset.hpp).
///|/
///|/ Registration is append-only on the UI thread: keys are never erased from
///|/ print_config_def, never re-typed, and the owned enum maps are never freed.
///|/ That keeps cereal's serialization_key_ordinal table and raw
///|/ ConfigOptionEnumGeneric pointers valid for existing undo/redo snapshots
///|/ while modules can still be installed, enabled, disabled and uninstalled
///|/ mid-session.
#include "PrintConfig.hpp"
#include "Preset.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>

#include <nlohmann/json.hpp>

#include <boost/log/trivial.hpp>

namespace Slic3r {

namespace {

// True once pnp registration/sync has run at least once. A failed probe
// leaves this false so the degraded preserved-key page renders.
bool                       s_pnp_keys_sealed = false;
std::vector<std::string>   s_pnp_registered_keys;
// Scope per registered key, in registration order (parallel to
// s_pnp_registered_keys): the page builder must render only Print-scoped keys
// on the Process tab (ticket 12 crash: a printer-scoped coString whose value
// lives in the printer preset reads nullptr from the print preset's config).
std::vector<PnpPresetScope> s_pnp_registered_scopes;
std::set<std::string>      s_pnp_registered_set;

// Active subset of the registered keys: keys declared by the currently loaded
// enabled modules/host. Inactive keys keep their ConfigOptionDef slot and
// preset-list membership but are hidden from the generated UI page and excluded
// from the PnpKeyUniverse unless their module returns.
std::vector<std::string>   s_pnp_active_keys;
std::set<std::string>      s_pnp_active_set;

// Enum domains for dynamically-registered coEnum keys.
//
// ConfigOptionEnumGeneric holds a bare `const t_config_enum_values*`, so the
// map must outlive every option built from the def. Append-only registration
// never erases or replaces an entry, so a raw pointer into them stays valid for
// the process lifetime (vector reallocation is safe: heap addresses do not move).
std::vector<std::unique_ptr<t_config_enum_values>> s_pnp_enum_maps;

bool pnp_key_is_registered_impl(const std::string &key)
{
    return s_pnp_registered_set.count(key) != 0;
}

void activate_registered_key(const std::string &key)
{
    if (s_pnp_active_set.insert(key).second)
        s_pnp_active_keys.emplace_back(key);
}

void deactivate_registered_key(const std::string &key)
{
    if (s_pnp_active_set.erase(key) == 0)
        return;
    auto it = std::find(s_pnp_active_keys.begin(), s_pnp_active_keys.end(), key);
    if (it != s_pnp_active_keys.end())
        s_pnp_active_keys.erase(it);
}

// Append one new key definition to print_config_def. Caller guarantees the key
// is neither registered nor bound by an Orca definition.
void append_new_key_def(const PnpConfigKeyDef &k)
{
    ConfigOptionDef *def = print_config_def.add_pnp_key(k.key, k.type);
    def->label    = k.label.empty() ? k.key : k.label;
    def->category = k.category;
    def->tooltip  = k.tooltip;
    def->sidetext = k.sidetext;
    // The schema's `advanced` flag picks the generated PNP page's mode tier
    // (ticket 04): the flag defaults to false, so unannotated host keys land in
    // Advanced, not Expert.
    def->mode     = k.advanced ? comExpert : comAdvanced;
    if (k.has_min)
        def->min = float(k.min);
    if (k.has_max)
        def->max = float(k.max);

    if (k.type == coEnum || k.type == coEnums) {
        auto map = std::make_unique<t_config_enum_values>();
        for (size_t i = 0; i < k.enum_values.size(); ++ i)
            (*map)[k.enum_values[i]] = int(i);
        def->enum_values   = k.enum_values;
        def->enum_labels   = k.enum_values;
        def->enum_keys_map = map.get();
        s_pnp_enum_maps.emplace_back(std::move(map));
    }

    // Build the default by deserializing pnp's own textual default through
    // Orca's deserializer, so the two sides cannot disagree on the value.
    std::unique_ptr<ConfigOption> opt(def->create_empty_option());
    if (! k.default_value.empty() && ! opt->deserialize(k.default_value)) {
        BOOST_LOG_TRIVIAL(warning)
            << "pnp: config key '" << k.key << "' declares default '" << k.default_value
            << "' which does not parse as " << int(k.type) << "; using the zero value";
        opt.reset(def->create_empty_option());
    }
    def->set_default_value(opt.release());

    s_pnp_registered_keys.emplace_back(k.key);
    s_pnp_registered_scopes.emplace_back(k.scope);
    s_pnp_registered_set.insert(k.key);
}

bool pnp_key_matches_collection(const std::string &key, Preset::Type type)
{
    const PnpPresetScope scope = pnp_registered_key_scope(key);
    switch (type) {
    case Preset::TYPE_FILAMENT: return scope == PnpPresetScope::Filament;
    case Preset::TYPE_PRINTER:  return scope == PnpPresetScope::Printer;
    case Preset::TYPE_PRINT:    return scope == PnpPresetScope::Print;
    default:                    return false;
    }
}

// Convert a carrier JSON fragment (ticket 03 format: the JSON value as it
// appeared in the file) into the textual form ConfigOption::deserialize expects.
bool carrier_fragment_to_value_string(const nlohmann::json &fragment,
                                      ConfigOptionType       type,
                                      std::string           &out)
{
    if (fragment.is_string()) {
        out = fragment.get<std::string>();
        return true;
    }
    if (fragment.is_boolean()) {
        out = fragment.get<bool>() ? "1" : "0";
        return true;
    }
    if (fragment.is_number()) {
        out = fragment.dump();
        return true;
    }
    if (fragment.is_array()) {
        // Mirror ConfigBase::load_from_json's array handling: coStrings are
        // quoted and ';'-separated, other vectors are comma-separated.
        const bool   escape_strings = (type == coStrings);
        const char   sep            = escape_strings ? ';' : ',';
        bool         first          = true;
        for (const auto &item : fragment) {
            if (! first)
                out.push_back(sep);
            first = false;
            if (item.is_string()) {
                const std::string text = item.get<std::string>();
                if (escape_strings) {
                    out.push_back('"');
                    out += escape_string_cstyle(text);
                    out.push_back('"');
                } else {
                    out += text;
                }
            } else if (item.is_boolean()) {
                out += item.get<bool>() ? "1" : "0";
            } else if (item.is_number()) {
                out += item.dump();
            } else {
                return false;
            }
        }
        return true;
    }
    return false;
}

// Snapshot a live option into the carrier's JSON-fragment format, mirroring
// ConfigBase::save_to_json so the entry round-trips verbatim.
std::string option_to_carrier_fragment(const ConfigOption &opt)
{
    if (opt.is_scalar()) {
        if (opt.type() == coString)
            return nlohmann::json(static_cast<const ConfigOptionString &>(opt).value).dump();
        return nlohmann::json(opt.serialize()).dump();
    }
    const ConfigOptionVectorBase *vec = static_cast<const ConfigOptionVectorBase *>(&opt);
    return nlohmann::json(vec->vserialize()).dump();
}

} // namespace

bool pnp_config_keys_sealed() { return s_pnp_keys_sealed; }

const std::vector<std::string>& pnp_registered_config_keys() { return s_pnp_registered_keys; }

bool pnp_registered_config_key(const std::string &key)
{
    return pnp_key_is_registered_impl(key);
}

const std::vector<std::string>& pnp_active_config_keys() { return s_pnp_active_keys; }

bool pnp_config_key_is_active(const std::string &key)
{
    return s_pnp_active_set.count(key) != 0;
}

PnpPresetScope pnp_registered_key_scope(const std::string &key)
{
    for (size_t i = 0; i < s_pnp_registered_keys.size(); ++ i)
        if (s_pnp_registered_keys[i] == key)
            return s_pnp_registered_scopes[i];
    return PnpPresetScope::Print;
}

PnpConfigKeySyncResult pnp_sync_config_keys(const std::vector<PnpConfigKeyDef> &keys)
{
    PnpConfigKeySyncResult result;

    std::set<std::string> declared;
    for (const PnpConfigKeyDef &k : keys)
        if (! k.key.empty())
            declared.insert(k.key);

    // Deactivate previously registered keys absent from the live schema.
    for (const std::string &key : s_pnp_active_keys) {
        if (declared.count(key) == 0)
            result.deactivated_keys.push_back(key);
    }
    for (const std::string &key : result.deactivated_keys) {
        deactivate_registered_key(key);
        BOOST_LOG_TRIVIAL(info) << "pnp: config key '" << key << "' is now inactive (module disabled/uninstalled); def slot kept alive";
    }

    std::vector<std::string> added_print, added_filament, added_printer;
    std::set<std::string>    seen;
    for (const PnpConfigKeyDef &k : keys) {
        if (k.key.empty() || ! seen.insert(k.key).second)
            continue;

        if (pnp_key_is_registered_impl(k.key)) {
            const ConfigOptionDef *existing = print_config_def.get(k.key);
            if (existing != nullptr && existing->type != k.type) {
                // Append-only: never re-type an existing key. Existing undo/redo
                // snapshots and presets depend on the original option type.
                BOOST_LOG_TRIVIAL(warning)
                    << "pnp: config key '" << k.key << "' changed declared type (" << int(existing->type)
                    << " -> " << int(k.type) << "); keeping the existing definition";
            }
            if (s_pnp_active_set.count(k.key) == 0) {
                activate_registered_key(k.key);
                result.activated_keys.push_back(k.key);
            }
            continue;
        }

        if (print_config_def.has(k.key))
            // An Orca key of the same name already binds this setting — the
            // identity-routing case, and Orca's own definition wins.
            continue;

        append_new_key_def(k);
        activate_registered_key(k.key);
        result.added_keys.push_back(k.key);
        switch (k.scope) {
        case PnpPresetScope::Filament: added_filament.emplace_back(k.key); break;
        case PnpPresetScope::Printer:  added_printer.emplace_back(k.key);  break;
        case PnpPresetScope::Print:
        default:                       added_print.emplace_back(k.key);    break;
        }
    }
    result.added = result.added_keys.size();

    Preset::append_pnp_options(PnpPresetScope::Print,    added_print);
    Preset::append_pnp_options(PnpPresetScope::Filament, added_filament);
    Preset::append_pnp_options(PnpPresetScope::Printer,  added_printer);

    s_pnp_keys_sealed = true;
    BOOST_LOG_TRIVIAL(info) << "pnp: synced config keys: " << result.added << " added, "
                            << result.activated_keys.size() << " activated, "
                            << result.deactivated_keys.size() << " deactivated ("
                            << s_pnp_active_keys.size() << "/" << s_pnp_registered_keys.size() << " active)";
    return result;
}

size_t pnp_register_config_keys(const std::vector<PnpConfigKeyDef> &keys)
{
    // Append-only entry point: keys not seen before are appended and activated;
    // already-registered keys are left untouched (returning 0 for a repeat call),
    // and previously active keys not mentioned here stay active.
    std::vector<std::string> added_print, added_filament, added_printer;
    size_t                   added = 0;

    for (const PnpConfigKeyDef &k : keys) {
        if (k.key.empty())
            continue;
        if (pnp_key_is_registered_impl(k.key)) {
            const ConfigOptionDef *existing = print_config_def.get(k.key);
            if (existing != nullptr && existing->type != k.type) {
                BOOST_LOG_TRIVIAL(warning)
                    << "pnp: config key '" << k.key << "' changed declared type; keeping the existing definition";
            }
            activate_registered_key(k.key);
            continue;
        }
        if (print_config_def.has(k.key))
            // An Orca key of the same name already binds this setting — that is
            // the identity-routing case, and Orca's own definition wins.
            continue;

        append_new_key_def(k);
        activate_registered_key(k.key);
        ++ added;
        switch (k.scope) {
        case PnpPresetScope::Filament: added_filament.emplace_back(k.key); break;
        case PnpPresetScope::Printer:  added_printer.emplace_back(k.key);  break;
        case PnpPresetScope::Print:
        default:                       added_print.emplace_back(k.key);    break;
        }
    }

    Preset::append_pnp_options(PnpPresetScope::Print,    added_print);
    Preset::append_pnp_options(PnpPresetScope::Filament, added_filament);
    Preset::append_pnp_options(PnpPresetScope::Printer,  added_printer);

    s_pnp_keys_sealed = true;
    BOOST_LOG_TRIVIAL(info) << "pnp: appended " << added << " backend config keys ("
                            << s_pnp_registered_keys.size() << " registered, "
                            << s_pnp_active_keys.size() << " active)";
    return added;
}

bool pnp_backfill_config_key(const std::string &key, DynamicPrintConfig &config,
                             ConfigBase::t_unknown_config_values &carrier)
{
    const ConfigOptionDef *def = print_config_def.get(key);
    if (def == nullptr)
        return false;

    if (config.option(key) == nullptr)
        config.optptr(key, true); // creates the option from the def default

    auto it = carrier.find(key);
    if (it == carrier.end())
        return false;

    const nlohmann::json parsed = nlohmann::json::parse(it->second, nullptr, false);
    std::string          value_str;
    if (parsed.is_discarded() || ! carrier_fragment_to_value_string(parsed, def->type, value_str)) {
        BOOST_LOG_TRIVIAL(warning)
            << "pnp: preserved key '" << key << "' has an unreadable fragment; leaving it in the carrier";
        return false;
    }

    ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
    try {
        config.set_deserialize(key, value_str, ctx);
    } catch (const std::exception &ex) {
        BOOST_LOG_TRIVIAL(warning)
            << "pnp: could not restore preserved key '" << key << "': " << ex.what()
            << "; leaving it in the carrier";
        return false;
    }
    carrier.erase(it);
    BOOST_LOG_TRIVIAL(info) << "pnp: migrated preserved key '" << key << "' into the live config";
    return true;
}

bool pnp_snapshot_config_key(const std::string &key, DynamicPrintConfig &config,
                             ConfigBase::t_unknown_config_values &carrier)
{
    ConfigOption *opt = config.option(key);
    if (opt == nullptr)
        return false;

    const ConfigOptionDef *def = print_config_def.get(key);
    bool                   edited = true;
    if (def != nullptr && def->default_value) {
        try {
            edited = !(*opt == *def->default_value);
        } catch (...) {
            edited = true;
        }
    }

    if (edited)
        carrier[key] = option_to_carrier_fragment(*opt);
    else
        carrier.erase(key);

    const bool erased = config.erase(key);
    if (edited) {
        BOOST_LOG_TRIVIAL(info) << "pnp: snapshotted key '" << key
                                << "' into pnp_unknown_config before hiding it";
    }
    return erased;
}

PnpPresetMigrationResult pnp_backfill_preset_collection(PresetCollection &collection,
                                                        const std::vector<std::string> &keys)
{
    PnpPresetMigrationResult result;
    std::vector<std::string> matching;
    for (const std::string &key : keys)
        if (pnp_key_matches_collection(key, collection.type()))
            matching.push_back(key);
    if (matching.empty())
        return result;

    collection.visit_presets([&](Preset &preset) {
        for (const std::string &key : matching) {
            const bool absent_before = preset.config.option(key) == nullptr;
            const bool restored = pnp_backfill_config_key(key, preset.config, preset.pnp_unknown_config);
            if (absent_before)
                ++ result.hydrated;
            if (restored)
                ++ result.migrated;
        }
    });
    return result;
}

void pnp_snapshot_preset_collection(PresetCollection &collection,
                                    const std::vector<std::string> &keys)
{
    std::vector<std::string> matching;
    for (const std::string &key : keys)
        if (pnp_key_matches_collection(key, collection.type()))
            matching.push_back(key);
    if (matching.empty())
        return;

    collection.visit_presets([&](Preset &preset) {
        for (const std::string &key : matching)
            pnp_snapshot_config_key(key, preset.config, preset.pnp_unknown_config);
    });
}

std::vector<PnpPageGroup> pnp_page_groups(const std::vector<std::string> &skip_keys)
{
    std::set<std::string> skipped(skip_keys.begin(), skip_keys.end());
    // Bucket by def->category (the schema `group`), per the ordering the
    // prototype locked: descending key count, ties alphabetical. Stable
    // without any fork-side group list. Only Print-scoped, currently active
    // keys take part: the generated page lives on the Process tab whose config
    // is the print preset's; a printer/filament-scoped key's value is not in
    // that config, and reloading it reads a nullptr option (ticket 12 crash).
    // Disabled/uninstalled module keys are hidden until re-activated.
    std::map<std::string, std::vector<std::string>, std::less<>> buckets;
    for (const std::string &key : pnp_registered_config_keys()) {
        if (skipped.count(key) != 0)
            continue;
        if (! pnp_config_key_is_active(key))
            continue;
        if (pnp_registered_key_scope(key) != PnpPresetScope::Print)
            continue;
        const ConfigOptionDef *def = print_config_def.get(key);
        if (def == nullptr)
            continue;
        buckets[def->category].emplace_back(key);
    }

    std::vector<PnpPageGroup> groups;
    groups.reserve(buckets.size());
    for (auto &pair : buckets) {
        std::sort(pair.second.begin(), pair.second.end());
        groups.push_back({pair.first, std::move(pair.second), false});
    }
    std::stable_sort(groups.begin(), groups.end(), [](const PnpPageGroup &a, const PnpPageGroup &b) {
        if (a.keys.size() != b.keys.size())
            return a.keys.size() > b.keys.size();
        return a.category < b.category;
    });

    // Names a group that Orca's own settings pages already use. The group does
    // NOT merge into that page (the prototype: the PNP page is the one place
    // backend-declared settings live); this exists so the ticket's review can
    // see the overlap and the banner copy can name it.
    static const char* const orca_page_names[] = {"Support", "Quality", "Speed", "Walls"};
    for (PnpPageGroup &g : groups)
        for (const char *name : orca_page_names)
            if (g.category == name)
                g.matches_orca_page = true;
    return groups;
}

} // namespace Slic3r
