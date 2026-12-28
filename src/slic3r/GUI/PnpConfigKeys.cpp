#include "PnpConfigKeys.hpp"

#include <map>
#include <set>
#include <boost/algorithm/string/join.hpp>

#include "PnpConfigTranslator.hpp"
#include "libslic3r/Config.hpp"

namespace Slic3r { namespace GUI { namespace PnpConfigKeys {

namespace {

std::string json_string(const nlohmann::json& obj, const char* field)
{
    auto it = obj.find(field);
    if (it == obj.end() || it->is_null())
        return {};
    if (it->is_string())
        return it->get<std::string>();
    return it->dump();
}

bool json_number(const nlohmann::json& obj, const char* field, double& out)
{
    auto it = obj.find(field);
    if (it == obj.end() || ! it->is_number())
        return false;
    out = it->get<double>();
    return true;
}

PnpPresetScope parse_scope(const std::string& scope)
{
    if (scope == "filament")
        return PnpPresetScope::Filament;
    if (scope == "printer")
        return PnpPresetScope::Printer;
    // Absent or unrecognised means print, which is right for every module key
    // today and is what wire versions before 1.1.0 implied by saying nothing.
    return PnpPresetScope::Print;
}

// Legacy config-key spellings the backend accepts but treats as aliases of a
// canonical key — mirror of CONFIG_KEY_ALIASES in
// pinch_n_print_cli/crates/slicer-scheduler/src/config_resolution.rs. The
// backend REJECTS a config carrying both spellings (deterministic resolution
// over a HashMap source), so an alias must never be registered or sent: the
// canonical key carries the value. The wire cannot express the relationship
// (the manifest documents it in a comment only), so the fork keeps this small
// alias table until the backend declares aliases on the wire.
const std::pair<const char*, const char*> PNP_LEGACY_ALIASES[] = {
    {"first_layer_line_width", "initial_layer_line_width"},
    {"support_overhang_angle",  "support_threshold_angle"},
};

bool json_bool_field(const nlohmann::json& obj, const char* field, bool& out)
{
    auto it = obj.find(field);
    if (it == obj.end() || ! it->is_boolean())
        return false;
    out = it->get<bool>();
    return true;
}

// Resolve override granularity the same way the backend's FieldMetadata does:
// explicit booleans win; otherwise derive from `denied_scopes` when the field
// carries that array; absent metadata stays non-overridable (safe for older
// wire versions that predate override metadata).
void parse_override_metadata(const nlohmann::json& field, PnpConfigKeyDef& out)
{
    const bool has_obj = json_bool_field(field, "overridable_per_object", out.overridable_per_object);
    const bool has_reg = json_bool_field(field, "overridable_per_region", out.overridable_per_region);
    const bool has_lay = json_bool_field(field, "overridable_per_layer", out.overridable_per_layer);
    if (has_obj && has_reg && has_lay)
        return;

    const auto denied_it = field.find("denied_scopes");
    if (denied_it == field.end() || ! denied_it->is_array())
        return;
    std::set<std::string> denied;
    for (const auto& v : *denied_it)
        if (v.is_string())
            denied.insert(v.get<std::string>());
    const bool denies_object = denied.count("object") != 0;
    const bool denies_layer  = denied.count("layer_range") != 0;
    if (! has_obj)
        out.overridable_per_object = ! denies_object;
    if (! has_reg)
        out.overridable_per_region = ! denies_object;
    if (! has_lay)
        out.overridable_per_layer = ! denies_object && ! denies_layer;
}

void parse_ui_placement(const nlohmann::json& field, PnpConfigKeyDef& out)
{
    const auto it = field.find("ui_placement");
    if (it == field.end() || ! it->is_object())
        return;
    const std::string tab = json_string(*it, "tab");
    if (tab.empty())
        return;
    out.ui_placement.present = true;
    out.ui_placement.tab     = tab;
    out.ui_placement.section = json_string(*it, "section");
    out.ui_placement.group   = json_string(*it, "group");
    if (auto order = it->find("order"); order != it->end() && order->is_number_integer())
        out.ui_placement.order = order->get<int>();
}

// Build one def from a schema field object. `field` must carry at least "key".
bool field_to_def(const nlohmann::json& field, const std::string& module_name,
                  const std::string& module_label, PnpConfigKeyDef& out, std::string& reason)
{
    out.key = json_string(field, "key");
    if (out.key.empty()) {
        reason = "field carries no key";
        return false;
    }

    const std::string wire_type = json_string(field, "type");
    if (! map_wire_type(wire_type, out.type)) {
        reason = "unmapped wire type '" + wire_type + "'";
        return false;
    }

    out.scope         = parse_scope(json_string(field, "scope"));
    out.default_value = json_string(field, "default");
    if (out.type == coBool || out.type == coBools) {
        // pnp renders bools as JSON literals; Orca's deserializer wants 1/0.
        if (out.default_value == "true")  out.default_value = "1";
        if (out.default_value == "false") out.default_value = "0";
    }
    out.label         = json_string(field, "display");
    out.category      = json_string(field, "group");
    out.tooltip       = json_string(field, "description");
    out.sidetext      = json_string(field, "unit");
    out.module        = module_name;
    out.module_label  = module_label.empty() ? module_name : module_label;

    out.has_min = json_number(field, "min", out.min);
    out.has_max = json_number(field, "max", out.max);

    // Schema `advanced` flag (wire 1.1.0+): tier of the generated PNP page.
    // Absent (older wire, unannotated host key) means non-advanced, matching
    // pnp's own unwrap_or(false) at the declaration site.
    if (auto adv = field.find("advanced"); adv != field.end() && adv->is_boolean())
        out.advanced = adv->get<bool>();

    // Ticket 10 metadata: internal flag, override granularity, value labels,
    // ui_placement and visible_if predicate.
    json_bool_field(field, "internal", out.internal);
    parse_override_metadata(field, out);
    parse_ui_placement(field, out);
    if (const auto vi = field.find("visible_if"); vi != field.end() && ! vi->is_null()) {
        out.visible_if_json = vi->dump();
        out.has_visible_if   = true;
    }

    if (out.type == coEnum) {
        auto values = field.find("values");
        if (values != field.end() && values->is_array())
            for (const auto& v : *values)
                if (v.is_string())
                    out.enum_values.emplace_back(v.get<std::string>());
        if (out.enum_values.empty()) {
            // An enum with no domain cannot be deserialized or presented; a
            // free-text string is the honest fallback.
            reason = "enum declares no values";
            return false;
        }
        if (const auto labels = field.find("value_labels"); labels != field.end() && labels->is_object())
            for (auto it = labels->begin(); it != labels->end(); ++ it)
                if (it.value().is_string())
                    out.value_labels[it.key()] = it.value().get<std::string>();
    }
    return true;
}

} // namespace

bool map_wire_type(const std::string& wire_type, ConfigOptionType& out)
{
    // pnp's vocabulary is documented on ConfigFieldEntry::field_type
    // (crates/slicer-scheduler/src/manifest.rs).
    if (wire_type == "bool")             { out = coBool;           return true; }
    if (wire_type == "int")              { out = coInt;            return true; }
    if (wire_type == "float")            { out = coFloat;          return true; }
    if (wire_type == "string")           { out = coString;         return true; }
    if (wire_type == "enum")             { out = coEnum;           return true; }
    if (wire_type == "percent")          { out = coPercent;        return true; }
    if (wire_type == "float_or_percent") { out = coFloatOrPercent; return true; }
    if (wire_type == "float-list")       { out = coFloats;         return true; }
    if (wire_type == "string-list")      { out = coStrings;        return true; }
    return false;
}

std::vector<PnpConfigKeyDef> parse_schema(const nlohmann::json&                          schema_doc,
                                          const std::function<bool(const std::string&)>& already_bound,
                                          std::vector<SkippedKey>*                       skipped)
{
    std::vector<PnpConfigKeyDef> out;
    if (! schema_doc.is_object())
        return out;

    // Module catalog display names for the placed `<Module Name>` optgroup
    // (wire 1.5.0+/1.6.0 `modules[]`); absent on older documents, where the
    // module id is the label.
    std::map<std::string, std::string> module_labels;
    if (auto modules = schema_doc.find("modules"); modules != schema_doc.end() && modules->is_array()) {
        for (const auto& m : *modules) {
            const std::string id = json_string(m, "id");
            if (id.empty())
                continue;
            const std::string display = json_string(m, "display_name");
            module_labels[id] = display.empty() ? id : display;
        }
    }

    std::set<std::string> seen;
    auto consider = [&](const nlohmann::json& field, const std::string& module_name) {
        PnpConfigKeyDef def;
        std::string     reason;
        if (! field.is_object())
            return;
        const std::string key = json_string(field, "key");
        if (key.empty() || ! seen.insert(key).second)
            // A key declared by several modules is one key; first wins.
            return;
        if (already_bound && already_bound(key)) {
            if (skipped)
                skipped->push_back({key, "already routed by name identity or the curated table"});
            return;
        }
        const auto label_it = module_labels.find(module_name);
        const std::string module_label = label_it != module_labels.end() ? label_it->second : module_name;
        if (! field_to_def(field, module_name, module_label, def, reason)) {
            if (skipped)
                skipped->push_back({key, reason});
            return;
        }
        out.emplace_back(std::move(def));
    };

    auto schema = schema_doc.find("schema");
    if (schema != schema_doc.end() && schema->is_array())
        for (const auto& module : *schema) {
            const std::string module_name = json_string(module, "module");
            auto fields = module.find("fields");
            if (fields != module.end() && fields->is_array())
                for (const auto& field : *fields)
                    consider(field, module_name);
        }

    // Host keys (wire 1.1.0+). Absent from older backends, in which case the
    // 62 host keys stay unregistered exactly as they were before this ticket.
    auto host = schema_doc.find("host");
    if (host != schema_doc.end() && host->is_array())
        for (const auto& field : *host)
            consider(field, "host");

    // Drop legacy aliases whose canonical key is declared — by this schema or
    // by Orca itself. The backend rejects both spellings in one config, and
    // the canonical carries the value; registering the alias would put it in
    // every print preset and the identity pass would send both, failing the
    // slice with "expected one config key value, got both" (measured on the
    // live wire: support_overhang_angle). An alias whose canonical is absent
    // stays registered (fail-open: a future backend may declare the alias
    // alone).
    out.erase(std::remove_if(out.begin(), out.end(), [&](const PnpConfigKeyDef& def) {
        for (const auto& [legacy, canonical] : PNP_LEGACY_ALIASES) {
            if (def.key != legacy)
                continue;
            if (seen.count(canonical) != 0 || (already_bound && already_bound(canonical))) {
                if (skipped)
                    skipped->push_back({def.key, "legacy alias of " + std::string(canonical) + "; the canonical key carries the value"});
                return true;
            }
        }
        return false;
    }), out.end());

    return out;
}

PnpConfigKeySyncResult sync_from_schema_document(const nlohmann::json& doc)
{
    if (!doc.is_object())
        return {};

    // The pnp key names the curated table already writes. Derived by running
    // the translator over a stock default config rather than restated, so the
    // exclusion set follows the table automatically as rows are repaired
    // (ticket 09) or retired.
    //
    // This runs before registration, so the config it translates is the stock
    // Orca key set — which is exactly the input the table was written against.
    std::set<std::string> curated_targets;
    {
        const DynamicPrintConfig defaults = DynamicPrintConfig::full_print_config();
        // Explicitly the *unprobed* translation (ticket 05): with a universe
        // installed the identity pass copies every declared key under its own
        // name, so the output would be the whole universe and nothing would be
        // left to register. What this needs is the curated table's own targets.
        const PnpTranslationResult routed = PnpConfigTranslator::translate(defaults, nullptr);
        if (routed.json.is_object())
            for (auto it = routed.json.begin(); it != routed.json.end(); ++ it)
                curated_targets.insert(it.key());
    }

    // A key this registry already owns must reach pnp_sync_config_keys() again
    // on every re-probe so it can be re-activated; only Orca-builtin names and
    // curated targets are "already bound".
    const auto already_bound = [&curated_targets](const std::string& key) {
        if (pnp_registered_config_key(key))
            return false;
        return print_config_def.has(key) || curated_targets.count(key) > 0;
    };

    PnpConfigTranslator::set_pnp_claim_catalog(PnpConfigTranslator::pnp_claim_catalog_from_schema(doc));
    return pnp_sync_config_keys(parse_schema(doc, already_bound));
}

PnpConfigKeySyncResult sync_from_schema(const std::string& schema_json)
{
    if (schema_json.empty())
        return {};
    const nlohmann::json doc = nlohmann::json::parse(schema_json, nullptr, false);
    if (doc.is_discarded())
        return {};
    return sync_from_schema_document(doc);
}

size_t register_from_schema(const std::string& schema_json)
{
    if (schema_json.empty())
        return 0;

    const nlohmann::json doc = nlohmann::json::parse(schema_json, nullptr, false);
    if (doc.is_discarded())
        return 0;

    std::set<std::string> curated_targets;
    {
        const DynamicPrintConfig defaults = DynamicPrintConfig::full_print_config();
        const PnpTranslationResult routed = PnpConfigTranslator::translate(defaults, nullptr);
        if (routed.json.is_object())
            for (auto it = routed.json.begin(); it != routed.json.end(); ++ it)
                curated_targets.insert(it.key());
    }

    const auto already_bound = [&curated_targets](const std::string& key) {
        if (pnp_registered_config_key(key))
            return false;
        return print_config_def.has(key) || curated_targets.count(key) > 0;
    };

    PnpConfigTranslator::set_pnp_claim_catalog(PnpConfigTranslator::pnp_claim_catalog_from_schema(doc));
    return pnp_register_config_keys(parse_schema(doc, already_bound));
}

namespace {

std::string render_carrier_fragment(const std::string& fragment)
{
    nlohmann::json parsed = nlohmann::json::parse(fragment, nullptr, false);
    if (parsed.is_discarded() || parsed.is_string())
        return parsed.is_discarded() ? fragment : parsed.get<std::string>();
    if (parsed.is_array()) {
        std::vector<std::string> parts;
        for (const auto& v : parsed)
            parts.push_back(v.is_string() ? v.get<std::string>() : v.dump());
        return boost::algorithm::join(parts, ", ");
    }
    return parsed.dump();
}

} // namespace

const char* pnp_preserved_store_label(PnpPreservedSource source)
{
    switch (source) {
    case PnpPreservedSource::PrintPreset:    return "Print";
    case PnpPreservedSource::FilamentPreset: return "Filament";
    case PnpPreservedSource::PrinterPreset:  return "Printer";
    case PnpPreservedSource::Project:        return "Object";
    }
    return "Object";
}

std::vector<PnpPreservedKey> pnp_preserved_key_rows_for_stores(
    const ConfigBase::t_unknown_config_values& print_carrier,
    const ConfigBase::t_unknown_config_values& filament_carrier,
    const ConfigBase::t_unknown_config_values& printer_carrier,
    const ConfigBase::t_unknown_config_values& object_carrier)
{
    std::set<std::string> keys;
    for (const auto& kv : print_carrier)    keys.insert(kv.first);
    for (const auto& kv : filament_carrier) keys.insert(kv.first);
    for (const auto& kv : printer_carrier)  keys.insert(kv.first);
    for (const auto& kv : object_carrier)   keys.insert(kv.first);

    const ConfigBase::t_unknown_config_values* carriers[] = {
        &print_carrier, &filament_carrier, &printer_carrier, &object_carrier};
    const PnpPreservedSource stores[] = {
        PnpPreservedSource::PrintPreset, PnpPreservedSource::FilamentPreset,
        PnpPreservedSource::PrinterPreset, PnpPreservedSource::Project};

    std::vector<PnpPreservedKey> rows;
    rows.reserve(keys.size() * 2);
    for (const std::string& key : keys) {
        for (size_t i = 0; i < 4; ++i) {
            if (auto it = carriers[i]->find(key); it != carriers[i]->end())
                rows.push_back({key, render_carrier_fragment(it->second), stores[i]});
        }
    }
    return rows;
}

std::vector<PnpPreservedKey> pnp_preserved_key_rows(const ConfigBase::t_unknown_config_values& preset_carrier,
                                                    const ConfigBase::t_unknown_config_values& project_carrier)
{
    static const ConfigBase::t_unknown_config_values empty;
    return pnp_preserved_key_rows_for_stores(preset_carrier, empty, empty, project_carrier);
}

size_t pnp_preserved_purge_store(PnpPreservedSource                    source,
                                 ConfigBase::t_unknown_config_values& print_carrier,
                                 ConfigBase::t_unknown_config_values& filament_carrier,
                                 ConfigBase::t_unknown_config_values& printer_carrier,
                                 ConfigBase::t_unknown_config_values& object_carrier)
{
    ConfigBase::t_unknown_config_values* carrier = nullptr;
    switch (source) {
    case PnpPreservedSource::PrintPreset:    carrier = &print_carrier;    break;
    case PnpPreservedSource::FilamentPreset: carrier = &filament_carrier; break;
    case PnpPreservedSource::PrinterPreset:  carrier = &printer_carrier;  break;
    case PnpPreservedSource::Project:        carrier = &object_carrier;   break;
    }
    if (carrier == nullptr)
        return 0;
    const size_t removed = carrier->size();
    carrier->clear();
    return removed;
}

std::string pnp_preserved_value_text(const ConfigBase::t_unknown_config_values& carrier, const std::string& key)
{
    auto it = carrier.find(key);
    if (it == carrier.end())
        return {};
    nlohmann::json parsed = nlohmann::json::parse(it->second, nullptr, false);
    if (parsed.is_discarded())
        return it->second;
    if (parsed.is_string())
        return parsed.get<std::string>();
    if (parsed.is_array()) {
        std::vector<std::string> parts;
        for (const auto& v : parsed)
            parts.push_back(v.is_string() ? v.get<std::string>() : v.dump());
        return boost::algorithm::join(parts, ", ");
    }
    return parsed.dump();
}

}}} // namespace Slic3r::GUI::PnpConfigKeys
