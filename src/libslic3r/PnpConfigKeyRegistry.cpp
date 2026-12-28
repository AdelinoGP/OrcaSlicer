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
#include <cctype>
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

// Rich schema metadata per registered key (ticket 10): internal flag,
// override granularity, placement hint and visible_if predicate. Kept
// separately from ConfigOptionDef so the append-only Orca definition layout is
// untouched.
std::map<std::string, PnpConfigKeyMeta> s_pnp_key_meta;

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

PnpConfigKeyMeta meta_from_def(const PnpConfigKeyDef &k)
{
    PnpConfigKeyMeta meta;
    meta.internal                 = k.internal;
    meta.overridable_per_object   = k.overridable_per_object;
    meta.overridable_per_region   = k.overridable_per_region;
    meta.overridable_per_layer    = k.overridable_per_layer;
    meta.module                   = k.module;
    meta.module_label             = k.module_label;
    meta.ui_placement             = k.ui_placement;
    meta.visible_if_json          = k.visible_if_json;
    meta.has_visible_if           = k.has_visible_if;
    return meta;
}

// Apply the schema's `value_labels` to an enum def: enum_values keep the wire
// identifiers (what the backend accepts) while enum_labels carry the human
// labels the Orca Choice control renders.
void apply_value_labels(ConfigOptionDef &def, const PnpConfigKeyDef &k)
{
    if (k.type != coEnum && k.type != coEnums)
        return;
    std::vector<std::string> labels;
    labels.reserve(k.enum_values.size());
    for (const std::string &value : k.enum_values) {
        auto it = k.value_labels.find(value);
        labels.push_back(it != k.value_labels.end() && !it->second.empty() ? it->second : value);
    }
    def.enum_labels = std::move(labels);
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
        apply_value_labels(*def, k);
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
    s_pnp_key_meta[k.key] = meta_from_def(k);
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
            ConfigOptionDef *existing = const_cast<ConfigOptionDef *>(print_config_def.get(k.key));
            if (existing != nullptr && existing->type != k.type) {
                // Append-only: never re-type an existing key. Existing undo/redo
                // snapshots and presets depend on the original option type.
                BOOST_LOG_TRIVIAL(warning)
                    << "pnp: config key '" << k.key << "' changed declared type (" << int(existing->type)
                    << " -> " << int(k.type) << "); keeping the existing definition";
            }
            // Metadata refresh is safe (no ordinal/type consequences) and keeps
            // live schema edits (placement / override flags / labels) current.
            s_pnp_key_meta[k.key] = meta_from_def(k);
            if (existing != nullptr)
                apply_value_labels(*existing, k);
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
            ConfigOptionDef *existing = const_cast<ConfigOptionDef *>(print_config_def.get(k.key));
            if (existing != nullptr && existing->type != k.type) {
                BOOST_LOG_TRIVIAL(warning)
                    << "pnp: config key '" << k.key << "' changed declared type; keeping the existing definition";
            }
            s_pnp_key_meta[k.key] = meta_from_def(k);
            if (existing != nullptr)
                apply_value_labels(*existing, k);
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

namespace {

std::string lower_trimmed(std::string s)
{
    size_t begin = 0;
    while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin])))
        ++ begin;
    size_t end = s.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(s[end - 1])))
        -- end;
    std::string out = s.substr(begin, end - begin);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool is_scope_native_tab(PnpPresetScope scope, PnpNativeTab tab)
{
    switch (scope) {
    case PnpPresetScope::Print:
        return tab == PnpNativeTab::Quality || tab == PnpNativeTab::Strength || tab == PnpNativeTab::Speed
            || tab == PnpNativeTab::Support || tab == PnpNativeTab::Multimaterial || tab == PnpNativeTab::Others;
    case PnpPresetScope::Filament:
        return tab == PnpNativeTab::Filament;
    case PnpPresetScope::Printer:
        return tab == PnpNativeTab::Printer;
    }
    return false;
}

bool key_is_dynamic_candidate(const std::string &key)
{
    return pnp_registered_config_key(key) && pnp_config_key_is_active(key);
}

bool json_values_equal(const nlohmann::json &a, const nlohmann::json &b)
{
    if (a.is_number() && b.is_number())
        return a.get<double>() == b.get<double>();
    return a == b;
}

bool json_truthy(const nlohmann::json &v)
{
    if (v.is_null()) return false;
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0.0;
    if (v.is_string()) return !v.get<std::string>().empty();
    if (v.is_array() || v.is_object()) return !v.empty();
    return false;
}

nlohmann::json option_value_as_json(const ConfigOption *opt)
{
    if (opt == nullptr || opt->is_nil())
        return nlohmann::json();
    switch (opt->type()) {
    case coBool: return opt->getBool();
    case coInt:  return opt->getInt();
    case coFloat: return opt->getFloat();
    case coPercent: return opt->getFloat();
    case coFloatOrPercent: {
        auto *fop = static_cast<const ConfigOptionFloatOrPercent *>(opt);
        return fop->percent ? nlohmann::json(fop->serialize()) : nlohmann::json(fop->value);
    }
    default:
        if (opt->is_vector()) {
            const auto *vec = static_cast<const ConfigOptionVectorBase *>(opt);
            if (vec->size() == 0)
                return nlohmann::json();
            if (opt->type() == coStrings)
                return nlohmann::json(static_cast<const ConfigOptionStrings *>(opt)->values);
            if (const auto vals = vec->vserialize(); !vals.empty())
                return vals.front();
            return nlohmann::json();
        }
        if (opt->type() == coString)
            return static_cast<const ConfigOptionString *>(opt)->value;
        return opt->serialize();
    }
}

bool eval_visible_if(const nlohmann::json &pred, const DynamicPrintConfig &config)
{
    if (!pred.is_object())
        return true;
    const auto lookup = [&config](const std::string &key) {
        return option_value_as_json(config.option(key));
    };
    if (pred.contains("all") && pred["all"].is_array() && pred.size() == 1) {
        for (const auto &child : pred["all"])
            if (!eval_visible_if(child, config))
                return false;
        return true;
    }
    if (pred.contains("any") && pred["any"].is_array() && pred.size() == 1) {
        if (pred["any"].empty())
            return true;
        for (const auto &child : pred["any"])
            if (eval_visible_if(child, config))
                return true;
        return false;
    }
    if (!pred.contains("key") || !pred["key"].is_string() || pred.size() != 2)
        return true; // unknown predicate: fail open (visible)
    const std::string key = pred["key"].get<std::string>();
    const nlohmann::json actual = lookup(key);
    if (pred.contains("eq")) {
        const auto &expected = pred["eq"];
        return !actual.is_null() && json_values_equal(actual, expected);
    }
    if (pred.contains("ne")) {
        const auto &expected = pred["ne"];
        return !actual.is_null() && !json_values_equal(actual, expected);
    }
    if (pred.contains("in") && pred["in"].is_array()) {
        if (actual.is_null())
            return false;
        for (const auto &candidate : pred["in"])
            if (json_values_equal(actual, candidate))
                return true;
        return false;
    }
    if (pred.contains("truthy") && pred["truthy"].is_boolean())
        return json_truthy(actual) == pred["truthy"].get<bool>();
    return true;
}

} // namespace

PnpNativeTab pnp_resolve_placement_tab(const std::string &tab, PnpPresetScope scope)
{
    const std::string t = lower_trimmed(tab);
    PnpNativeTab resolved = PnpNativeTab::None;
    if (t == "quality")             resolved = PnpNativeTab::Quality;
    else if (t == "strength")       resolved = PnpNativeTab::Strength;
    else if (t == "speed")          resolved = PnpNativeTab::Speed;
    else if (t == "support")        resolved = PnpNativeTab::Support;
    else if (t == "multimaterial" || t == "multi_material" || t == "multi-material")
        resolved = PnpNativeTab::Multimaterial;
    else if (t == "others" || t == "other") resolved = PnpNativeTab::Others;
    else if (t == "filament")       resolved = PnpNativeTab::Filament;
    else if (t == "printer" || t == "machine") resolved = PnpNativeTab::Printer;
    return is_scope_native_tab(scope, resolved) ? resolved : PnpNativeTab::None;
}

PnpNativeTab pnp_key_native_tab(const std::string &key)
{
    if (! key_is_dynamic_candidate(key))
        return PnpNativeTab::None;
    const auto it = s_pnp_key_meta.find(key);
    if (it == s_pnp_key_meta.end() || it->second.internal || ! it->second.ui_placement.present)
        return PnpNativeTab::None;
    return pnp_resolve_placement_tab(it->second.ui_placement.tab, pnp_registered_key_scope(key));
}

std::vector<PnpPageGroup> pnp_page_groups(PnpPresetScope scope)
{
    // Bucket by def->category (the schema `group`), per the ordering the
    // prototype locked: descending key count, ties alphabetical. Only active,
    // non-internal keys of the requested scope fall back here when they have
    // no valid native ui_placement.
    std::map<std::string, std::vector<std::string>, std::less<>> buckets;
    for (const std::string &key : pnp_registered_config_keys()) {
        if (! key_is_dynamic_candidate(key))
            continue;
        if (pnp_key_is_internal(key))
            continue;
        if (pnp_registered_key_scope(key) != scope)
            continue;
        if (pnp_key_native_tab(key) != PnpNativeTab::None)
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
        groups.push_back({pair.first, std::move(pair.second), false, 0});
    }
    std::stable_sort(groups.begin(), groups.end(), [](const PnpPageGroup &a, const PnpPageGroup &b) {
        if (a.keys.size() != b.keys.size())
            return a.keys.size() > b.keys.size();
        return a.category < b.category;
    });

    static const char* const orca_page_names[] = {"Support", "Quality", "Speed", "Walls"};
    for (PnpPageGroup &g : groups)
        for (const char *name : orca_page_names)
            if (g.category == name)
                g.matches_orca_page = true;
    return groups;
}

std::vector<PnpPageGroup> pnp_placed_groups(PnpPresetScope scope, PnpNativeTab tab)
{
    struct Entry { std::string key; int order; };
    std::map<std::string, std::vector<Entry>, std::less<>> buckets;
    for (const std::string &key : pnp_registered_config_keys()) {
        if (! key_is_dynamic_candidate(key))
            continue;
        if (pnp_key_is_internal(key))
            continue;
        if (pnp_registered_key_scope(key) != scope)
            continue;
        if (pnp_key_native_tab(key) != tab)
            continue;
        const ConfigOptionDef *def = print_config_def.get(key);
        const PnpConfigKeyMeta &meta = s_pnp_key_meta[key];
        std::string label = ! meta.module_label.empty() ? meta.module_label : std::string();
        if (label.empty())
            label = def != nullptr ? def->category : std::string();
        if (label.empty())
            label = ! meta.module.empty() ? meta.module : std::string("PnP Modules");
        buckets[label].push_back({key, meta.ui_placement.order});
    }

    std::vector<PnpPageGroup> groups;
    groups.reserve(buckets.size());
    for (auto &pair : buckets) {
        std::sort(pair.second.begin(), pair.second.end(), [](const Entry &a, const Entry &b) {
            return a.order != b.order ? a.order < b.order : a.key < b.key;
        });
        PnpPageGroup group;
        group.category = pair.first;
        group.order    = pair.second.empty() ? 0 : pair.second.front().order;
        for (const Entry &e : pair.second)
            group.keys.emplace_back(e.key);
        groups.push_back(std::move(group));
    }
    std::stable_sort(groups.begin(), groups.end(), [](const PnpPageGroup &a, const PnpPageGroup &b) {
        return a.order != b.order ? a.order < b.order : a.category < b.category;
    });
    return groups;
}

const PnpConfigKeyMeta *pnp_config_key_meta(const std::string &key)
{
    const auto it = s_pnp_key_meta.find(key);
    return it == s_pnp_key_meta.end() ? nullptr : &it->second;
}

bool pnp_key_is_internal(const std::string &key)
{
    const PnpConfigKeyMeta *meta = pnp_config_key_meta(key);
    return meta != nullptr && meta->internal;
}

bool pnp_key_overridable(const std::string &key, PnpOverrideScope scope)
{
    if (! key_is_dynamic_candidate(key))
        return false;
    const PnpConfigKeyMeta *meta = pnp_config_key_meta(key);
    if (meta == nullptr || meta->internal)
        return false;
    switch (scope) {
    case PnpOverrideScope::Object: return meta->overridable_per_object;
    case PnpOverrideScope::Region: return meta->overridable_per_region;
    case PnpOverrideScope::Layer:  return meta->overridable_per_layer;
    }
    return false;
}

std::vector<std::string> pnp_overridable_keys(bool per_object, bool per_region, bool per_layer)
{
    std::set<std::string> keys;
    for (const std::string &key : pnp_registered_config_keys()) {
        if (! key_is_dynamic_candidate(key))
            continue;
        const PnpConfigKeyMeta *meta = pnp_config_key_meta(key);
        if (meta == nullptr || meta->internal)
            continue;
        if ((per_object && meta->overridable_per_object) ||
            (per_region && meta->overridable_per_region) ||
            (per_layer  && meta->overridable_per_layer))
            keys.insert(key);
    }
    return std::vector<std::string>(keys.begin(), keys.end());
}

bool pnp_key_visible_in_config(const std::string &key, const DynamicPrintConfig &config)
{
    const PnpConfigKeyMeta *meta = pnp_config_key_meta(key);
    if (meta == nullptr || ! meta->has_visible_if || meta->visible_if_json.empty())
        return true;
    const nlohmann::json pred = nlohmann::json::parse(meta->visible_if_json, nullptr, false);
    if (pred.is_discarded())
        return true;
    return eval_visible_if(pred, config);
}

} // namespace Slic3r
