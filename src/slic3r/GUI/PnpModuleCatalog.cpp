#include "PnpModuleCatalog.hpp"

#include <set>
#include <sstream>

#include <boost/algorithm/string.hpp>

namespace Slic3r { namespace GUI {

namespace {

std::string json_str(const nlohmann::json &obj, const char *field)
{
    auto it = obj.find(field);
    if (it == obj.end() || it->is_null())
        return {};
    if (it->is_string())
        return it->get<std::string>();
    return it->dump();
}

bool json_bool_or(const nlohmann::json &obj, const char *field, bool fallback)
{
    auto it = obj.find(field);
    if (it == obj.end() || ! it->is_boolean())
        return fallback;
    return it->get<bool>();
}

std::vector<std::string> json_string_array(const nlohmann::json &obj, const char *field)
{
    std::vector<std::string> out;
    auto it = obj.find(field);
    if (it == obj.end() || ! it->is_array())
        return out;
    for (const auto &v : *it)
        if (v.is_string())
            out.emplace_back(v.get<std::string>());
    return out;
}

std::vector<std::string> split_csv(const std::string &text)
{
    std::vector<std::string> out;
    std::stringstream ss(text);
    std::string token;
    while (std::getline(ss, token, ',')) {
        boost::trim(token);
        if (! token.empty())
            out.emplace_back(token);
    }
    return out;
}

} // namespace

const PnpModuleCatalogEntry *PnpModuleCatalog::find_module(const std::string &id) const
{
    for (const auto &m : modules)
        if (m.id == id)
            return &m;
    return nullptr;
}

PnpModuleCatalogEntry *PnpModuleCatalog::find_module(const std::string &id)
{
    for (auto &m : modules)
        if (m.id == id)
            return &m;
    return nullptr;
}

const PnpClaimCatalogEntry *PnpModuleCatalog::find_claim(const std::string &claim_id) const
{
    for (const auto &c : claims)
        if (c.claim_id == claim_id)
            return &c;
    return nullptr;
}

PnpModuleCatalog pnp_module_catalog_from_json(const nlohmann::json &doc)
{
    PnpModuleCatalog catalog;
    if (! doc.is_object())
        return catalog;

    catalog.schema_version = json_str(doc, "schema_version");

    auto modules = doc.find("modules");
    if (modules != doc.end() && modules->is_array()) {
        catalog.has_modules = true;
        for (const auto &m : *modules) {
            if (! m.is_object())
                continue;
            PnpModuleCatalogEntry entry;
            entry.id                = json_str(m, "id");
            if (entry.id.empty())
                continue;
            entry.version           = json_str(m, "version");
            entry.stage             = json_str(m, "stage");
            entry.provenance        = json_str(m, "provenance");
            entry.claims            = json_string_array(m, "claims");
            entry.requires_claims   = json_string_array(m, "requires_claims");
            entry.paint_only        = json_bool_or(m, "paint_only", false);
            entry.enabled           = json_bool_or(m, "enabled", true);
            entry.toggleable        = json_bool_or(m, "toggleable", false);
            entry.enabled_by_default = json_bool_or(m, "enabled_by_default", true);
            entry.display_name      = json_str(m, "display_name");
            entry.description       = json_str(m, "description");
            entry.author            = json_str(m, "author");
            entry.license           = json_str(m, "license");

            auto pages = m.find("pages");
            if (pages != m.end() && pages->is_array()) {
                for (const auto &p : *pages) {
                    if (! p.is_object())
                        continue;
                    entry.pages.push_back({json_str(p, "name"), json_str(p, "title"), json_str(p, "entry")});
                }
            }
            auto splits = m.find("region_splits");
            if (splits != m.end() && splits->is_array()) {
                for (const auto &s : *splits) {
                    if (! s.is_object())
                        continue;
                    PnpCatalogRegionSplit split;
                    split.semantic   = json_str(s, "semantic");
                    split.value_type = json_str(s, "value_type");
                    auto pr = s.find("priority");
                    if (pr != s.end() && pr->is_number_unsigned())
                        split.priority = pr->get<unsigned>();
                    else if (pr != s.end() && pr->is_number_integer() && pr->get<long long>() >= 0)
                        split.priority = static_cast<unsigned>(pr->get<long long>());
                    entry.region_splits.push_back(std::move(split));
                }
            }
            catalog.modules.push_back(std::move(entry));
        }
    }

    auto claims = doc.find("claims");
    if (claims != doc.end() && claims->is_array()) {
        catalog.has_claims = true;
        for (const auto &c : *claims) {
            if (! c.is_object())
                continue;
            PnpClaimCatalogEntry entry;
            entry.claim_id           = json_str(c, "claim_id");
            if (entry.claim_id.empty())
                continue;
            entry.display_name       = json_str(c, "display_name");
            entry.candidates         = json_string_array(c, "candidates");
            entry.default_holder     = json_str(c, "default_holder");
            entry.region_overridable = json_bool_or(c, "region_overridable", false);
            entry.selectable         = json_bool_or(c, "selectable", false);
            catalog.claims.push_back(std::move(entry));
        }
    }
    return catalog;
}

void pnp_catalog_apply_disabled_modules(PnpModuleCatalog &catalog,
                                        const std::vector<std::string> &disabled_modules)
{
    const std::set<std::string> disabled(disabled_modules.begin(), disabled_modules.end());
    for (auto &m : catalog.modules)
        m.enabled = m.enabled_by_default && disabled.count(m.id) == 0;
}

nlohmann::json pnp_schema_doc_with_disabled_modules(const nlohmann::json &doc,
                                                    const std::vector<std::string> &disabled_modules)
{
    if (! doc.is_object())
        return doc;

    nlohmann::json out = doc;
    std::set<std::string> disabled(disabled_modules.begin(), disabled_modules.end());

    // Modules whose catalog entry declares enabled_by_default=false are disabled
    // even when not listed explicitly (mirrors ConfigSchemaDoc::apply_disabled_modules).
    auto modules = out.find("modules");
    if (modules != out.end() && modules->is_array()) {
        for (auto &m : *modules) {
            if (! m.is_object())
                continue;
            const std::string id = json_str(m, "id");
            if (! json_bool_or(m, "enabled_by_default", true))
                disabled.insert(id);
        }
        for (auto &m : *modules) {
            if (! m.is_object())
                continue;
            const std::string id = json_str(m, "id");
            m["enabled"] = json_bool_or(m, "enabled_by_default", true) && disabled.count(id) == 0;
        }
    }

    auto schema = out.find("schema");
    if (schema != out.end() && schema->is_array()) {
        nlohmann::json kept = nlohmann::json::array();
        for (const auto &module : *schema) {
            if (! module.is_object()) {
                kept.push_back(module);
                continue;
            }
            const std::string module_id = json_str(module, "module");
            if (disabled.count(module_id) == 0)
                kept.push_back(module);
        }
        out["schema"] = std::move(kept);
    }

    return out;
}

std::string pnp_lifecycle_disabled_json(const PnpLifecycleState &state)
{
    return nlohmann::json(state.disabled_modules).dump();
}

std::string pnp_lifecycle_holders_json(const PnpLifecycleState &state)
{
    nlohmann::json obj = nlohmann::json::object();
    for (const auto &kv : state.claim_holders)
        obj[kv.first] = kv.second;
    return obj.dump();
}

PnpLifecycleState pnp_lifecycle_state_from_json_strings(const std::string &disabled_json,
                                                        const std::string &holders_json)
{
    PnpLifecycleState state;
    if (! disabled_json.empty()) {
        const nlohmann::json j = nlohmann::json::parse(disabled_json, nullptr, false);
        if (! j.is_discarded()) {
            if (j.is_array()) {
                for (const auto &v : j)
                    if (v.is_string() && ! v.get<std::string>().empty())
                        state.disabled_modules.emplace_back(v.get<std::string>());
            } else if (j.is_string()) {
                state.disabled_modules = split_csv(j.get<std::string>());
            }
        }
    }
    if (! holders_json.empty()) {
        const nlohmann::json j = nlohmann::json::parse(holders_json, nullptr, false);
        if (! j.is_discarded()) {
            if (j.is_object()) {
                for (auto it = j.begin(); it != j.end(); ++ it)
                    if (it.value().is_string() && ! it.key().empty())
                        state.claim_holders[it.key()] = it.value().get<std::string>();
            } else if (j.is_array()) {
                for (const auto &v : j) {
                    if (! v.is_string())
                        continue;
                    const auto eq = v.get<std::string>().find('=');
                    if (eq != std::string::npos && eq > 0 && eq + 1 < v.get<std::string>().size())
                        state.claim_holders[v.get<std::string>().substr(0, eq)] =
                            v.get<std::string>().substr(eq + 1);
                }
            }
        }
    }
    return state;
}

void pnp_lifecycle_write_config(const PnpLifecycleState &state, nlohmann::json &config)
{
    if (! config.is_object())
        config = nlohmann::json::object();
    if (! state.disabled_modules.empty())
        config["pnp_disabled_modules"] = state.disabled_modules;
    if (! state.claim_holders.empty()) {
        nlohmann::json holders = nlohmann::json::object();
        for (const auto &kv : state.claim_holders)
            holders[kv.first] = kv.second;
        config["pnp_claim_holders"] = std::move(holders);
    }
}

PnpLifecycleState pnp_lifecycle_read_config(const nlohmann::json &config)
{
    PnpLifecycleState state;
    if (! config.is_object())
        return state;

    if (auto it = config.find("pnp_disabled_modules"); it != config.end()) {
        if (it->is_array()) {
            for (const auto &v : *it)
                if (v.is_string() && ! v.get<std::string>().empty())
                    state.disabled_modules.emplace_back(v.get<std::string>());
        } else if (it->is_string()) {
            state.disabled_modules = split_csv(it->get<std::string>());
        }
    }

    if (auto it = config.find("pnp_claim_holders"); it != config.end()) {
        if (it->is_object()) {
            for (auto h = it->begin(); h != it->end(); ++ h)
                if (h.value().is_string())
                    state.claim_holders[h.key()] = h.value().get<std::string>();
        } else if (it->is_array()) {
            for (const auto &v : *it) {
                if (! v.is_string())
                    continue;
                const std::string text = v.get<std::string>();
                const auto eq = text.find('=');
                if (eq != std::string::npos && eq > 0 && eq + 1 < text.size())
                    state.claim_holders[text.substr(0, eq)] = text.substr(eq + 1);
            }
        } else if (it->is_string()) {
            for (const std::string &part : split_csv(it->get<std::string>())) {
                const auto eq = part.find('=');
                if (eq != std::string::npos && eq > 0 && eq + 1 < part.size())
                    state.claim_holders[part.substr(0, eq)] = part.substr(eq + 1);
            }
        }
    }
    return state;
}

}} // namespace Slic3r::GUI
