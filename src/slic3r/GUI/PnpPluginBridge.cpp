#include "PnpPluginBridge.hpp"

#include "PnpPluginManager.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <set>
#include <sstream>

namespace Slic3r {
namespace GUI {

namespace {

bool fail_check(PnpPatchValueCheck &out, const char *code, const std::string &reason)
{
    out.ok     = false;
    out.code   = code;
    out.reason = reason;
    return false;
}

bool number_in_range(double value, const PnpConfigKeySpec &spec, PnpPatchValueCheck &out)
{
    if (! std::isfinite(value))
        return fail_check(out, "out_of_range", "value is not finite");
    if (value < spec.min || value > spec.max) {
        std::ostringstream oss;
        oss << "value " << value << " is outside range [" << spec.min << ", " << spec.max << "]";
        return fail_check(out, "out_of_range", oss.str());
    }
    return true;
}

bool parse_int_value(const nlohmann::json &value, const PnpConfigKeySpec &spec,
                     int &out_int, PnpPatchValueCheck &out)
{
    if (! value.is_number_integer() && ! value.is_number_unsigned())
        return fail_check(out, "invalid_type", "expected an integer value");
    if (value.is_number_unsigned()) {
        const unsigned long long u = value.get<unsigned long long>();
        if (u > static_cast<unsigned long long>(std::numeric_limits<int>::max()))
            return fail_check(out, "out_of_range", "integer value is outside the 32-bit signed range");
        out_int = static_cast<int>(u);
    } else {
        const long long v = value.get<long long>();
        if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max())
            return fail_check(out, "out_of_range", "integer value is outside the 32-bit signed range");
        out_int = static_cast<int>(v);
    }
    return number_in_range(static_cast<double>(out_int), spec, out);
}

bool json_string_from_percent(const nlohmann::json &value, double &out_number)
{
    if (! value.is_string())
        return false;
    const std::string text = value.get<std::string>();
    if (text.size() < 2 || text.back() != '%')
        return false;
    const std::string number_text = text.substr(0, text.size() - 1);
    if (number_text.empty())
        return false;
    char *end = nullptr;
    const double parsed = std::strtod(number_text.c_str(), &end);
    if (end == nullptr || *end != '\0')
        return false;
    out_number = parsed;
    return true;
}

bool navigation_path_is_safe(const std::string &url)
{
    std::string path = url;
    const size_t query = path.find_first_of("?#");
    if (query != std::string::npos)
        path = path.substr(0, query);
    if (path.find('\\') != std::string::npos)
        return false;
    for (unsigned char c : path)
        if (c < 0x20)
            return false;
    if (path.size() >= 3 && path.compare(0, 3, "../") == 0)
        return false;
    if (path == ".." || (path.size() >= 3 && path.compare(path.size() - 3, 3, "/..") == 0))
        return false;
    if (path.find("/../") != std::string::npos)
        return false;
    if (path.find("/./") != std::string::npos)
        return false;
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// Origin / CSP / bridge script
// ---------------------------------------------------------------------------

std::string pnp_plugin_sanitize_host_label(const std::string &plugin_id)
{
    std::string mapped;
    mapped.reserve(plugin_id.size());
    bool last_dash = false;
    for (unsigned char raw : plugin_id) {
        char c = static_cast<char>(std::tolower(raw));
        const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
        if (keep) {
            mapped.push_back(c);
            last_dash = (c == '-');
        } else if (! last_dash) {
            mapped.push_back('-');
            last_dash = true;
        }
    }

    // Clean each DNS label: no leading/trailing '-', no empty labels, <= 63 chars.
    std::string cleaned;
    size_t      start = 0;
    while (start <= mapped.size()) {
        const size_t dot = mapped.find('.', start);
        std::string  label = mapped.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        while (! label.empty() && label.front() == '-')
            label.erase(label.begin());
        while (! label.empty() && label.back() == '-')
            label.pop_back();
        if (! label.empty()) {
            if (label.size() > 63)
                label.resize(63);
            while (! label.empty() && label.back() == '-')
                label.pop_back();
            if (! cleaned.empty())
                cleaned.push_back('.');
            cleaned += label;
        }
        if (dot == std::string::npos)
            break;
        start = dot + 1;
    }

    if (cleaned.empty())
        return "plugin";
    // Keep room for the ".pnp-plugin.local" suffix inside the 253-char DNS limit.
    if (cleaned.size() > 200)
        cleaned.resize(200);
    while (! cleaned.empty() && (cleaned.back() == '-' || cleaned.back() == '.'))
        cleaned.pop_back();
    return cleaned.empty() ? std::string("plugin") : cleaned;
}

std::string pnp_plugin_virtual_host(const std::string &plugin_id)
{
    return pnp_plugin_sanitize_host_label(plugin_id) + ".pnp-plugin.local";
}

std::string pnp_plugin_origin(const std::string &plugin_id)
{
    return "https://" + pnp_plugin_virtual_host(plugin_id) + "/";
}

bool pnp_plugin_navigation_allowed(const std::string &allowed_origin, const std::string &url)
{
    if (url.empty())
        return false;
    if (url == "about:blank")
        return true;
    if (allowed_origin.empty())
        return false;
    if (url.rfind(allowed_origin, 0) != 0)
        return false;
    if (! navigation_path_is_safe(url))
        return false;
    return true;
}

std::string pnp_plugin_csp_header()
{
    return PNP_PLUGIN_PAGE_CSP;
}

std::string pnp_plugin_build_bridge_script(const std::vector<std::string> &allowed_pages)
{
    nlohmann::json pages_json = nlohmann::json::array();
    for (const std::string &page : allowed_pages)
        pages_json.push_back(page);

    std::ostringstream js;
    js << "(function() {\n"
       << "  if (window.__pnpPluginInstalled) return;\n"
       << "  window.__pnpPluginInstalled = true;\n"
       << "  try {\n"
       << "    var csp = " << nlohmann::json(pnp_plugin_csp_header()).dump() << ";\n"
       << "    var addCsp = function() {\n"
       << "      if (document.head && !document.querySelector('meta[http-equiv=\"Content-Security-Policy\"]')) {\n"
       << "        var m = document.createElement('meta');\n"
       << "        m.httpEquiv = 'Content-Security-Policy';\n"
       << "        m.content = csp;\n"
       << "        document.head.insertBefore(m, document.head.firstChild);\n"
       << "      }\n"
       << "    };\n"
       << "    if (document.head) addCsp(); else document.addEventListener('DOMContentLoaded', addCsp);\n"
       << "  } catch (_) {}\n"
       << "  var BRIDGE_VERSION = " << nlohmann::json(PNP_PLUGIN_BRIDGE_VERSION).dump() << ";\n"
       << "  var allowed = new Set(" << pages_json.dump() << ");\n"
       << "  var nextId = 1;\n"
       << "  var pending = new Map();\n"
       << "  var listeners = [];\n"
       << "  var post = function(message) {\n"
       << "    if (window.wx && typeof window.wx.postMessage === 'function') {\n"
       << "      window.wx.postMessage(message);\n"
       << "      return;\n"
       << "    }\n"
       << "    if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === 'function') {\n"
       << "      window.chrome.webview.postMessage(message);\n"
       << "      return;\n"
       << "    }\n"
       << "    if (window.parent && window.parent !== window) {\n"
       << "      window.parent.postMessage({ __pnpPluginBridge: true, message: message }, '*');\n"
       << "      return;\n"
       << "    }\n"
       << "    throw new Error('host script message bridge unavailable');\n"
       << "  };\n"
       << "  var send_request = function(message) {\n"
       << "    return new Promise(function(resolve, reject) {\n"
       << "      var id = nextId++;\n"
       << "      message.id = id;\n"
       << "      pending.set(id, { resolve: resolve, reject: reject });\n"
       << "      try {\n"
       << "        post(JSON.stringify(message));\n"
       << "      } catch (e) {\n"
       << "        pending.delete(id);\n"
       << "        reject(e);\n"
       << "      }\n"
       << "    });\n"
       << "  };\n"
       << "  window.__pnpPluginResolve = function(id, ok, payload) {\n"
       << "    var entry = pending.get(id);\n"
       << "    if (!entry) return;\n"
       << "    pending.delete(id);\n"
       << "    if (ok) entry.resolve(payload);\n"
       << "    else entry.reject(new Error(typeof payload === 'string' ? payload : JSON.stringify(payload)));\n"
       << "  };\n"
       << "  window.__pnpPluginConfigChanged = function(event) {\n"
       << "    var copy = listeners.slice();\n"
       << "    for (var i = 0; i < copy.length; ++i) {\n"
       << "      try { copy[i](event); } catch (_) {}\n"
       << "    }\n"
       << "  };\n"
       << "  if (window.parent && window.parent !== window) {\n"
       << "    window.addEventListener('message', function(ev) {\n"
       << "      if (ev.source !== window.parent) return;\n"
       << "      var data = ev.data;\n"
       << "      if (!data || typeof data !== 'object' || data.source !== 'pnp-plugin-host') return;\n"
       << "      if (data.type === 'pnp_plugin_resolve')\n"
       << "        window.__pnpPluginResolve(data.id, !!data.ok, data.payload);\n"
       << "      else if (data.type === 'pnp_plugin_config_changed')\n"
       << "        window.__pnpPluginConfigChanged(data.event);\n"
       << "    });\n"
       << "  }\n"
       << "  var bridge = {\n"
       << "    version: BRIDGE_VERSION,\n"
       << "    pageData: function(pageId, request) {\n"
       << "      if (typeof pageId !== 'string' || !allowed.has(pageId)) {\n"
       << "        return Promise.reject(new Error('pageId is not declared in plugin manifest: ' + String(pageId)));\n"
       << "      }\n"
       << "      var reqStr = (request === undefined || request === null) ? '{}' :\n"
       << "                   (typeof request === 'string' ? request : JSON.stringify(request));\n"
       << "      return send_request({ type: 'pnp_page_data', pageId: pageId, request: reqStr });\n"
       << "    },\n"
       << "    getConfig: function(keys) {\n"
       << "      if (keys !== undefined && keys !== null) {\n"
       << "        if (!Array.isArray(keys) || keys.some(function(k) { return typeof k !== 'string'; })) {\n"
       << "          return Promise.reject(new TypeError('getConfig(keys) expects an array of key strings'));\n"
       << "        }\n"
       << "      }\n"
       << "      return send_request({ type: 'pnp_get_config', keys: (keys === undefined || keys === null) ? null : keys });\n"
       << "    },\n"
       << "    proposeConfigPatch: function(patch) {\n"
       << "      if (patch === null || typeof patch !== 'object' || Array.isArray(patch)) {\n"
       << "        return Promise.reject(new TypeError('proposeConfigPatch(patch) expects a plain object of {key: value}'));\n"
       << "      }\n"
       << "      var cloned;\n"
       << "      try { cloned = JSON.parse(JSON.stringify(patch)); }\n"
       << "      catch (e) { return Promise.reject(e); }\n"
       << "      return send_request({ type: 'pnp_propose_config_patch', patch: cloned });\n"
       << "    },\n"
       << "    onConfigChanged: function(callback) {\n"
       << "      if (typeof callback !== 'function') {\n"
       << "        throw new TypeError('onConfigChanged(callback) expects a function');\n"
       << "      }\n"
       << "      listeners.push(callback);\n"
       << "      return function() {\n"
       << "        var i = listeners.indexOf(callback);\n"
       << "        if (i >= 0) listeners.splice(i, 1);\n"
       << "      };\n"
       << "    }\n"
       << "  };\n"
       << "  window.pnpPlugin = Object.freeze(bridge);\n"
       << "})();\n";
    return js.str();
}

// ---------------------------------------------------------------------------
// Schema validation / ownership tiering
// ---------------------------------------------------------------------------

bool pnp_lookup_live_config_key_spec(const std::string &key,
                                     PnpConfigKeySpec &out_spec,
                                     std::string &out_code,
                                     std::string &out_reason)
{
    out_spec = PnpConfigKeySpec{};
    out_spec.key = key;
    out_code.clear();
    out_reason.clear();

    if (key.empty()) {
        out_code   = "unknown_key";
        out_reason = "config key is empty";
        return false;
    }
    const ConfigOptionDef *def = print_config_def.get(key);
    if (def == nullptr) {
        out_code   = "unknown_key";
        out_reason = "config key '" + key + "' is not declared in the live config schema";
        return false;
    }

    const bool registered = pnp_registered_config_key(key);
    if (registered) {
        if (! pnp_config_key_is_active(key)) {
            out_code   = "inactive_key";
            out_reason = "config key '" + key + "' is inactive (its module is disabled or absent)";
            return false;
        }
        if (pnp_key_is_internal(key)) {
            out_code   = "internal_key";
            out_reason = "config key '" + key + "' is internal and cannot be accessed by plugin pages";
            return false;
        }
        const PnpConfigKeyMeta *meta = pnp_config_key_meta(key);
        out_spec.owner_module = (meta != nullptr && ! meta->module.empty()) ? meta->module : "host";
        out_spec.internal     = false;
    } else {
        // Orca built-in / identity-matched host key: cross-module host owned.
        out_spec.owner_module = "host";
        out_spec.internal     = false;
    }

    out_spec.type        = def->type;
    out_spec.min         = static_cast<double>(def->min);
    out_spec.max         = static_cast<double>(def->max);
    out_spec.enum_values = def->enum_values;
    return true;
}

PnpPatchValueCheck pnp_validate_patch_value(const PnpConfigKeySpec &spec,
                                            const nlohmann::json &value)
{
    PnpPatchValueCheck out;
    if (! spec.active) {
        out.code   = "inactive_key";
        out.reason = "config key '" + spec.key + "' is inactive";
        return out;
    }
    if (spec.internal) {
        out.code   = "internal_key";
        out.reason = "config key '" + spec.key + "' is internal";
        return out;
    }

    switch (spec.type) {
    case coBool:
        if (! value.is_boolean())
            return fail_check(out, "invalid_type", "expected a boolean value"), out;
        out.normalized = value;
        out.ok         = true;
        return out;
    case coInt: {
        int parsed = 0;
        if (! parse_int_value(value, spec, parsed, out))
            return out;
        out.normalized = parsed;
        out.ok         = true;
        return out;
    }
    case coFloat:
    case coPercent: {
        if (! value.is_number())
            return fail_check(out, "invalid_type",
                              spec.type == coPercent ? "expected a numeric percent value" : "expected a numeric value"), out;
        const double parsed = value.get<double>();
        if (! number_in_range(parsed, spec, out))
            return out;
        out.normalized = parsed;
        out.ok         = true;
        return out;
    }
    case coFloatOrPercent: {
        if (value.is_string()) {
            double parsed = 0.0;
            if (! json_string_from_percent(value, parsed))
                return fail_check(out, "invalid_type", "expected a number or a string like \"50%\""), out;
            if (! number_in_range(parsed, spec, out))
                return out;
            out.normalized = value.get<std::string>();
            out.ok         = true;
            return out;
        }
        if (! value.is_number())
            return fail_check(out, "invalid_type", "expected a number or a percent string like \"50%\""), out;
        const double parsed = value.get<double>();
        if (! number_in_range(parsed, spec, out))
            return out;
        out.normalized = parsed;
        out.ok         = true;
        return out;
    }
    case coString:
        if (! value.is_string())
            return fail_check(out, "invalid_type", "expected a string value"), out;
        out.normalized = value;
        out.ok         = true;
        return out;
    case coEnum: {
        if (! value.is_string())
            return fail_check(out, "invalid_type", "expected an enum string value"), out;
        const std::string text = value.get<std::string>();
        if (std::find(spec.enum_values.begin(), spec.enum_values.end(), text) == spec.enum_values.end()) {
            std::string allowed;
            for (size_t i = 0; i < spec.enum_values.size(); ++i)
                allowed += (i ? ", " : "") + spec.enum_values[i];
            return fail_check(out, "invalid_enum",
                              "value '" + text + "' is not one of: " + allowed), out;
        }
        out.normalized = text;
        out.ok         = true;
        return out;
    }
    case coFloats:
    case coPercents: {
        if (! value.is_array())
            return fail_check(out, "invalid_type", "expected an array of numbers"), out;
        std::vector<double> parsed;
        parsed.reserve(value.size());
        for (const auto &item : value) {
            if (! item.is_number())
                return fail_check(out, "invalid_type", "expected an array of numbers"), out;
            const double number = item.get<double>();
            if (! number_in_range(number, spec, out))
                return out;
            parsed.push_back(number);
        }
        out.normalized = parsed;
        out.ok         = true;
        return out;
    }
    case coInts: {
        if (! value.is_array())
            return fail_check(out, "invalid_type", "expected an array of integers"), out;
        std::vector<int> parsed;
        parsed.reserve(value.size());
        for (const auto &item : value) {
            int number = 0;
            if (! parse_int_value(item, spec, number, out))
                return out;
            parsed.push_back(number);
        }
        out.normalized = parsed;
        out.ok         = true;
        return out;
    }
    case coStrings: {
        if (! value.is_array())
            return fail_check(out, "invalid_type", "expected an array of strings"), out;
        std::vector<std::string> parsed;
        parsed.reserve(value.size());
        for (const auto &item : value) {
            if (! item.is_string())
                return fail_check(out, "invalid_type", "expected an array of strings"), out;
            parsed.push_back(item.get<std::string>());
        }
        out.normalized = parsed;
        out.ok         = true;
        return out;
    }
    case coBools: {
        if (! value.is_array())
            return fail_check(out, "invalid_type", "expected an array of booleans"), out;
        nlohmann::json parsed = nlohmann::json::array();
        for (const auto &item : value) {
            if (! item.is_boolean())
                return fail_check(out, "invalid_type", "expected an array of booleans"), out;
            parsed.push_back(item.get<bool>());
        }
        out.normalized = std::move(parsed);
        out.ok         = true;
        return out;
    }
    default:
        return fail_check(out, "unsupported_type",
                          "config key '" + spec.key + "' has a type that plugin pages cannot patch"), out;
    }
}

PnpPatchPlan pnp_plan_config_patch(
    const std::string &plugin_module_id,
    const nlohmann::json &patch,
    const PnpConfigKeySpecLookup &lookup,
    const std::function<nlohmann::json(const std::string &)> &get_current_value)
{
    PnpPatchPlan plan;
    if (! patch.is_object()) {
        plan.error = "config patch must be a JSON object of {key: value}";
        return plan;
    }

    for (auto it = patch.begin(); it != patch.end(); ++it) {
        const std::string key = it.key();
        PnpConfigKeySpec  spec;
        std::string       code;
        std::string       reason;
        if (! lookup || ! lookup(key, spec, code, reason)) {
            plan.rejected.push_back({key,
                                     code.empty() ? "unknown_key" : code,
                                     reason.empty() ? ("config key '" + key + "' is not declared in the live schema") : reason});
            continue;
        }
        PnpPatchValueCheck check = pnp_validate_patch_value(spec, it.value());
        if (! check.ok) {
            plan.rejected.push_back({key, check.code, check.reason});
            continue;
        }
        nlohmann::json old_value =
            get_current_value ? get_current_value(key) : nlohmann::json(nullptr);
        PnpPatchDiff diff{key, std::move(old_value), std::move(check.normalized), spec.owner_module};
        if (! plugin_module_id.empty() && spec.owner_module == plugin_module_id)
            plan.direct.push_back(std::move(diff));
        else
            plan.needs_confirmation.push_back(std::move(diff));
    }
    return plan;
}

nlohmann::json PnpPatchResult::to_json() const
{
    nlohmann::json doc = nlohmann::json::object();
    doc["applied"] = nlohmann::json::array();
    for (const PnpPatchApplied &item : applied) {
        doc["applied"].push_back({
            {"key", item.key},
            {"old_value", item.old_value},
            {"new_value", item.new_value},
            {"owner", item.owner_module},
        });
    }
    doc["rejected"] = nlohmann::json::array();
    for (const PnpPatchRejection &item : rejected) {
        doc["rejected"].push_back({
            {"key", item.key},
            {"code", item.code},
            {"reason", item.reason},
        });
    }
    doc["user_cancelled"] = nlohmann::json::array();
    for (const PnpPatchDiff &item : user_cancelled) {
        doc["user_cancelled"].push_back({
            {"key", item.key},
            {"old_value", item.old_value},
            {"new_value", item.new_value},
            {"owner", item.owner_module},
        });
    }
    return doc;
}

PnpPatchResult pnp_execute_config_patch(const PnpPatchPlan &plan,
                                        const PnpPatchConfirmFn &confirm,
                                        const PnpPatchApplyFn &apply)
{
    PnpPatchResult result;
    if (! plan.ok()) {
        result.rejected.push_back({"", "invalid_patch", plan.error});
        return result;
    }
    result.rejected = plan.rejected;

    auto apply_one = [&](const PnpPatchDiff &diff) {
        std::string error;
        if (apply && apply(diff, error)) {
            result.applied.push_back({diff.key, diff.old_value, diff.new_value, diff.owner_module});
        } else {
            result.rejected.push_back({diff.key, "apply_failed",
                                       error.empty() ? "failed to apply config value" : error});
        }
    };

    for (const PnpPatchDiff &diff : plan.direct)
        apply_one(diff);

    if (! plan.needs_confirmation.empty()) {
        const bool confirmed = confirm && confirm(plan.needs_confirmation);
        if (! confirmed) {
            for (const PnpPatchDiff &diff : plan.needs_confirmation)
                result.user_cancelled.push_back(diff);
        } else {
            for (const PnpPatchDiff &diff : plan.needs_confirmation)
                apply_one(diff);
        }
    }
    return result;
}

std::string pnp_format_patch_confirmation(const std::string &plugin_id,
                                          const std::vector<PnpPatchDiff> &diffs)
{
    std::ostringstream oss;
    oss << "Plugin '" << (plugin_id.empty() ? "(unknown)" : plugin_id)
        << "' wants to change settings outside its own module.\n\n";
    for (const PnpPatchDiff &diff : diffs) {
        oss << "  " << diff.key << ": " << diff.old_value.dump() << " -> " << diff.new_value.dump()
            << "  (owner: " << diff.owner_module << ")\n";
    }
    oss << "\nApply these changes?";
    return oss.str();
}

nlohmann::json pnp_patch_changed_event_json(const std::vector<PnpPatchApplied> &applied,
                                            const std::string &source_plugin_id)
{
    nlohmann::json event = nlohmann::json::object();
    event["source_plugin_id"] = source_plugin_id;
    event["changes"] = nlohmann::json::array();
    for (const PnpPatchApplied &item : applied) {
        event["changes"].push_back({
            {"key", item.key},
            {"old_value", item.old_value},
            {"new_value", item.new_value},
            {"owner", item.owner_module},
        });
    }
    return event;
}

bool pnp_validate_get_config_keys(const std::vector<std::string> *requested_keys,
                                  std::vector<std::string> &out_keys,
                                  std::string &out_error)
{
    out_keys.clear();
    out_error.clear();
    if (requested_keys == nullptr) {
        for (const std::string &key : pnp_active_config_keys()) {
            if (pnp_key_is_internal(key))
                continue;
            out_keys.push_back(key);
        }
        return true;
    }
    std::set<std::string> seen;
    for (const std::string &key : *requested_keys) {
        PnpConfigKeySpec spec;
        std::string      code;
        std::string      reason;
        if (! pnp_lookup_live_config_key_spec(key, spec, code, reason)) {
            out_error = reason;
            return false;
        }
        if (seen.insert(key).second)
            out_keys.push_back(key);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Config value JSON conversion / mutation
// ---------------------------------------------------------------------------

nlohmann::json pnp_config_option_to_json(const ConfigOption *opt)
{
    if (opt == nullptr || opt->is_nil())
        return nlohmann::json(nullptr);
    switch (opt->type()) {
    case coBool:
        return opt->getBool();
    case coInt:
        return opt->getInt();
    case coEnum:
        return opt->serialize();
    case coFloat:
    case coPercent:
        return opt->getFloat();
    case coFloatOrPercent: {
        const auto *fop = static_cast<const ConfigOptionFloatOrPercent *>(opt);
        if (fop->percent)
            return fop->serialize();
        return fop->value;
    }
    case coString:
        return static_cast<const ConfigOptionString *>(opt)->value;
    case coStrings:
        return static_cast<const ConfigOptionStrings *>(opt)->values;
    case coFloats:
        return static_cast<const ConfigOptionFloats *>(opt)->values;
    case coPercents:
        return static_cast<const ConfigOptionPercents *>(opt)->values;
    case coInts:
        return static_cast<const ConfigOptionInts *>(opt)->values;
    case coBools: {
        const auto *bools = static_cast<const ConfigOptionBools *>(opt);
        nlohmann::json arr = nlohmann::json::array();
        for (unsigned char v : bools->values)
            arr.push_back(v != 0);
        return arr;
    }
    default:
        return opt->serialize();
    }
}

nlohmann::json pnp_config_value_to_json(const DynamicPrintConfig &config,
                                        const std::string &key)
{
    if (const ConfigOption *opt = config.option(key))
        return pnp_config_option_to_json(opt);
    if (const ConfigOptionDef *def = print_config_def.get(key))
        if (def->default_value)
            return pnp_config_option_to_json(def->default_value.get());
    return nlohmann::json(nullptr);
}

bool pnp_apply_json_value_to_config(DynamicPrintConfig &config,
                                    const std::string &key,
                                    const nlohmann::json &value,
                                    std::string &error)
{
    error.clear();
    const ConfigOptionDef *def = print_config_def.get(key);
    if (def == nullptr) {
        error = "config key '" + key + "' is not declared in the live config schema";
        return false;
    }

    try {
        std::unique_ptr<ConfigOption> opt;
        switch (def->type) {
        case coBool:
            if (! value.is_boolean()) { error = "expected a boolean value"; return false; }
            opt = std::make_unique<ConfigOptionBool>(value.get<bool>());
            break;
        case coInt:
            if (! value.is_number_integer() && ! value.is_number_unsigned()) {
                error = "expected an integer value";
                return false;
            }
            opt = std::make_unique<ConfigOptionInt>(value.get<int>());
            break;
        case coFloat:
            if (! value.is_number()) { error = "expected a numeric value"; return false; }
            opt = std::make_unique<ConfigOptionFloat>(value.get<double>());
            break;
        case coPercent:
            if (! value.is_number()) { error = "expected a numeric percent value"; return false; }
            opt = std::make_unique<ConfigOptionPercent>(value.get<double>());
            break;
        case coFloatOrPercent: {
            if (value.is_string()) {
                double parsed = 0.0;
                if (! json_string_from_percent(value, parsed)) {
                    error = "expected a number or a percent string like \"50%\"";
                    return false;
                }
                opt = std::make_unique<ConfigOptionFloatOrPercent>(parsed, true);
            } else if (value.is_number()) {
                opt = std::make_unique<ConfigOptionFloatOrPercent>(value.get<double>(), false);
            } else {
                error = "expected a number or a percent string like \"50%\"";
                return false;
            }
            break;
        }
        case coString:
            if (! value.is_string()) { error = "expected a string value"; return false; }
            opt = std::make_unique<ConfigOptionString>(value.get<std::string>());
            break;
        case coStrings: {
            if (! value.is_array()) { error = "expected an array of strings"; return false; }
            std::vector<std::string> values;
            for (const auto &item : value) {
                if (! item.is_string()) { error = "expected an array of strings"; return false; }
                values.push_back(item.get<std::string>());
            }
            opt = std::make_unique<ConfigOptionStrings>(std::move(values));
            break;
        }
        case coFloats: {
            if (! value.is_array()) { error = "expected an array of numbers"; return false; }
            std::vector<double> values;
            for (const auto &item : value) {
                if (! item.is_number()) { error = "expected an array of numbers"; return false; }
                values.push_back(item.get<double>());
            }
            opt = std::make_unique<ConfigOptionFloats>(std::move(values));
            break;
        }
        case coPercents: {
            if (! value.is_array()) { error = "expected an array of numbers"; return false; }
            std::vector<double> values;
            for (const auto &item : value) {
                if (! item.is_number()) { error = "expected an array of numbers"; return false; }
                values.push_back(item.get<double>());
            }
            opt = std::make_unique<ConfigOptionPercents>(std::move(values));
            break;
        }
        case coInts: {
            if (! value.is_array()) { error = "expected an array of integers"; return false; }
            std::vector<int> values;
            for (const auto &item : value) {
                if (! item.is_number_integer() && ! item.is_number_unsigned()) {
                    error = "expected an array of integers";
                    return false;
                }
                values.push_back(item.get<int>());
            }
            opt = std::make_unique<ConfigOptionInts>(std::move(values));
            break;
        }
        case coBools: {
            if (! value.is_array()) { error = "expected an array of booleans"; return false; }
            std::vector<unsigned char> values;
            for (const auto &item : value) {
                if (! item.is_boolean()) { error = "expected an array of booleans"; return false; }
                values.push_back(item.get<bool>() ? 1 : 0);
            }
            opt = std::make_unique<ConfigOptionBools>(std::move(values));
            break;
        }
        case coEnum: {
            if (! value.is_string()) { error = "expected an enum string value"; return false; }
            const std::string text = value.get<std::string>();
            int index = -1;
            if (def->enum_keys_map != nullptr) {
                auto found = def->enum_keys_map->find(text);
                if (found != def->enum_keys_map->end())
                    index = found->second;
            } else {
                auto found = std::find(def->enum_values.begin(), def->enum_values.end(), text);
                if (found != def->enum_values.end())
                    index = static_cast<int>(found - def->enum_values.begin());
            }
            if (index < 0) {
                error = "value '" + text + "' is not a valid enum value for '" + key + "'";
                return false;
            }
            std::unique_ptr<ConfigOption> created(def->create_empty_option());
            if (! created) {
                error = "failed to construct enum option for '" + key + "'";
                return false;
            }
            created->setInt(index);
            opt = std::move(created);
            break;
        }
        default:
            error = "config key '" + key + "' has a type that plugin pages cannot patch";
            return false;
        }
        if (! opt) {
            error = "failed to construct value for '" + key + "'";
            return false;
        }
        config.set_key_value(key, opt.release());
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}

} // namespace GUI
} // namespace Slic3r
