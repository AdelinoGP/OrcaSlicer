// PNP fork (PnpModularFrontendMap ticket 11): tests for the versioned
// `window.pnpPlugin` v1 bridge, isolated plugin origins, CSP/navigation veto,
// schema validation, ownership-tiered patch application, and preset dirty state.

#include <catch2/catch_test_macros.hpp>

#include "libslic3r/Preset.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "slic3r/GUI/PnpPluginBridge.hpp"
#include "slic3r/GUI/PnpPluginManager.hpp"

#include <algorithm>
#include <cfloat>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

using namespace Slic3r;
using namespace Slic3r::GUI;

namespace {

PnpConfigKeySpec make_spec(const std::string &key, const std::string &owner, ConfigOptionType type,
                           bool active = true, bool internal = false,
                           double min = -FLT_MAX, double max = FLT_MAX,
                           std::vector<std::string> enum_values = {})
{
    PnpConfigKeySpec spec;
    spec.key          = key;
    spec.owner_module = owner;
    spec.type         = type;
    spec.active       = active;
    spec.internal     = internal;
    spec.min          = min;
    spec.max          = max;
    spec.enum_values  = std::move(enum_values);
    return spec;
}

PnpConfigKeySpecLookup lookup_from_map(const std::map<std::string, PnpConfigKeySpec> &specs)
{
    return [&specs](const std::string &key, PnpConfigKeySpec &out, std::string &code,
                    std::string &reason) {
        auto it = specs.find(key);
        if (it == specs.end()) {
            code   = "unknown_key";
            reason = "unknown test key";
            return false;
        }
        if (! it->second.active) {
            code   = "inactive_key";
            reason = "inactive test key";
            return false;
        }
        if (it->second.internal) {
            code   = "internal_key";
            reason = "internal test key";
            return false;
        }
        out = it->second;
        return true;
    };
}

std::function<nlohmann::json(const std::string &)>
current_from_values(const std::map<std::string, nlohmann::json> &values)
{
    return [values](const std::string &key) -> nlohmann::json {
        auto it = values.find(key);
        return it == values.end() ? nlohmann::json(nullptr) : it->second;
    };
}

// Register unique synthetic keys once in this test binary so live registry
// lookups/mutations can be tested through the real registry.
bool ensure_live_ticket11_keys()
{
    static const bool registered = []() {
        auto make_def = [](const std::string &key, ConfigOptionType type, const std::string &default_value,
                           const std::string &module, bool has_min = false, double min = 0.0,
                           bool has_max = false, double max = 0.0,
                           std::vector<std::string> enum_values = {}, bool internal = false) {
            PnpConfigKeyDef def;
            def.key           = key;
            def.type          = type;
            def.scope         = PnpPresetScope::Print;
            def.default_value = default_value;
            def.label         = key;
            def.category      = "Ticket 11 Plugin Pages";
            def.module        = module;
            def.module_label  = module;
            def.has_min       = has_min;
            def.min           = min;
            def.has_max       = has_max;
            def.max           = max;
            def.enum_values   = std::move(enum_values);
            def.internal      = internal;
            return def;
        };

        std::vector<PnpConfigKeyDef> defs = {
            make_def("t11_own_float", coFloat, "0.5", "com.example.page-plugin", true, 0.0, true, 10.0),
            make_def("t11_own_int", coInt, "0", "com.example.page-plugin", true, -5.0, true, 5.0),
            make_def("t11_own_enum", coEnum, "alpha", "com.example.page-plugin", false, 0.0, false, 0.0,
                     {"alpha", "beta"}),
            make_def("t11_other_float", coFloat, "1.0", "com.example.other", true, 0.0, true, 5.0),
            make_def("t11_internal_flag", coBool, "0", "com.example.page-plugin", false, 0.0, false, 0.0,
                     {}, true),
        };
        pnp_register_config_keys(defs);
        return pnp_registered_config_key("t11_own_float") &&
               pnp_config_key_is_active("t11_own_float") &&
               pnp_registered_config_key("t11_other_float") &&
               pnp_registered_config_key("t11_internal_flag");
    }();
    return registered;
}

} // namespace

TEST_CASE("PnpPluginBridge schema validation rejects invalid, unknown, inactive, and internal keys",
          "[pnp][plugin_bridge][ticket11]")
{
    const std::map<std::string, PnpConfigKeySpec> specs = {
        {"own_float", make_spec("own_float", "com.example.page-plugin", coFloat, true, false, 0.0, 10.0)},
        {"own_int", make_spec("own_int", "com.example.page-plugin", coInt, true, false, -5.0, 5.0)},
        {"own_bool", make_spec("own_bool", "com.example.page-plugin", coBool)},
        {"own_string", make_spec("own_string", "com.example.page-plugin", coString)},
        {"own_enum", make_spec("own_enum", "com.example.page-plugin", coEnum, true, false,
                               -FLT_MAX, FLT_MAX, {"alpha", "beta"})},
        {"own_list", make_spec("own_list", "com.example.page-plugin", coFloats, true, false, 0.0, 1.0)},
        {"own_strings", make_spec("own_strings", "com.example.page-plugin", coStrings)},
        {"own_percent", make_spec("own_percent", "com.example.page-plugin", coPercent, true, false, 0.0, 100.0)},
        {"own_fop", make_spec("own_fop", "com.example.page-plugin", coFloatOrPercent, true, false, 0.0, 200.0)},
        {"other_float", make_spec("other_float", "com.example.other", coFloat)},
        {"inactive_key", make_spec("inactive_key", "com.example.page-plugin", coFloat, false)},
        {"internal_key", make_spec("internal_key", "com.example.page-plugin", coBool, true, true)},
        {"unsupported_point", make_spec("unsupported_point", "com.example.page-plugin", coPoint)},
    };
    const auto lookup = lookup_from_map(specs);
    const auto values = current_from_values({{"own_float", 0.5}, {"own_int", 0}, {"own_enum", "alpha"}});

    auto plan = [&](const nlohmann::json &patch) {
        return pnp_plan_config_patch("com.example.page-plugin", patch, lookup, values);
    };

    SECTION("valid values are normalized and classified as own-module direct") {
        const PnpPatchPlan p = plan({
            {"own_float", 2.5},
            {"own_int", 3},
            {"own_bool", true},
            {"own_string", "hello"},
            {"own_enum", "beta"},
            {"own_list", {0.25, 1.0}},
            {"own_strings", {"a", "b"}},
            {"own_percent", 42},
            {"own_fop", "150%"},
        });
        REQUIRE(p.ok());
        CHECK(p.rejected.empty());
        CHECK(p.needs_confirmation.empty());
        CHECK(p.direct.size() == 9);
        for (const PnpPatchDiff &diff : p.direct)
            CHECK(diff.owner_module == "com.example.page-plugin");
    }

    SECTION("unknown, inactive, internal, type-invalid, out-of-range, and invalid-enum keys are rejected") {
        const PnpPatchPlan p = plan({
            {"not_a_key", 1.0},
            {"inactive_key", 1.0},
            {"internal_key", true},
            {"own_float", "not-a-number"},
            {"own_float_bad_range", 1.0}, // unknown too
            {"own_int", 12},
            {"own_bool", 1},
            {"own_enum", "gamma"},
            {"own_list", {0.5, 1.5}},
            {"own_strings", {"ok", 7}},
            {"unsupported_point", {1.0, 2.0}},
        });
        std::map<std::string, PnpPatchRejection> rejected;
        for (const PnpPatchRejection &r : p.rejected)
            rejected[r.key] = r;

        REQUIRE(p.ok());
        REQUIRE(rejected.count("not_a_key") == 1);
        CHECK(rejected["not_a_key"].code == "unknown_key");
        CHECK(rejected["inactive_key"].code == "inactive_key");
        CHECK(rejected["internal_key"].code == "internal_key");
        CHECK(rejected["own_float"].code == "invalid_type");
        CHECK(rejected["own_float_bad_range"].code == "unknown_key");
        CHECK(rejected["own_int"].code == "out_of_range");
        CHECK(rejected["own_bool"].code == "invalid_type");
        CHECK(rejected["own_enum"].code == "invalid_enum");
        CHECK(rejected["own_list"].code == "out_of_range");
        CHECK(rejected["own_strings"].code == "invalid_type");
        CHECK(rejected["unsupported_point"].code == "unsupported_type");
        CHECK(p.direct.empty());
        const PnpPatchPlan int_float = plan({{"own_int", 1.5}});
        REQUIRE(int_float.rejected.size() == 1);
        CHECK(int_float.rejected[0].code == "invalid_type");
    }

    SECTION("range bounds are inclusive and type mismatches are rejected") {
        CHECK(plan({{"own_float", 0.0}}).direct.size() == 1);
        CHECK(plan({{"own_float", 10.0}}).direct.size() == 1);
        CHECK(plan({{"own_float", 10.01}}).rejected.size() == 1);
        CHECK(plan({{"own_float", -0.01}}).rejected.size() == 1);
        CHECK(plan({{"own_int", -5}}).direct.size() == 1);
        CHECK(plan({{"own_int", 6}}).rejected.size() == 1);
        CHECK(plan({{"own_int", 1.5}}).rejected.size() == 1);
        CHECK(plan({{"own_float", true}}).rejected.size() == 1);
        CHECK(plan({{"own_enum", "delta"}}).rejected.size() == 1);
        CHECK(plan({{"own_enum", 0}}).rejected.size() == 1);
        CHECK(plan({{"own_percent", 101}}).rejected.size() == 1);
        CHECK(plan({{"own_fop", "not-a-percent"}}).rejected.size() == 1);
        CHECK(plan({{"own_fop", "150%"}}).direct.size() == 1);
        CHECK(plan({{"own_fop", 12.5}}).direct.size() == 1);
    }

    SECTION("validate value directly enforces inactive and internal flags") {
        const PnpPatchValueCheck inactive =
            pnp_validate_patch_value(make_spec("x", "m", coFloat, false), 1.0);
        CHECK_FALSE(inactive.ok);
        CHECK(inactive.code == "inactive_key");
        const PnpPatchValueCheck internal =
            pnp_validate_patch_value(make_spec("x", "m", coFloat, true, true), 1.0);
        CHECK_FALSE(internal.ok);
        CHECK(internal.code == "internal_key");
    }

    SECTION("malformed patch is rejected before any mutation") {
        const PnpPatchPlan bad = plan(nlohmann::json::array({1, 2, 3}));
        CHECK_FALSE(bad.ok());
        bool confirm_called = false;
        bool apply_called   = false;
        const PnpPatchResult result = pnp_execute_config_patch(
            bad, [&](const std::vector<PnpPatchDiff> &) { confirm_called = true; return true; },
            [&](const PnpPatchDiff &, std::string &) { apply_called = true; return true; });
        CHECK_FALSE(confirm_called);
        CHECK_FALSE(apply_called);
        REQUIRE(result.rejected.size() == 1);
        CHECK(result.rejected[0].code == "invalid_patch");
    }
}

TEST_CASE("PnpPluginBridge ownership tiers auto-apply own keys and gate cross/host keys behind confirmation",
          "[pnp][plugin_bridge][ticket11]")
{
    const std::string plugin_id = "com.example.page-plugin";
    const std::map<std::string, PnpConfigKeySpec> specs = {
        {"own_a", make_spec("own_a", plugin_id, coFloat, true, false, 0.0, 10.0)},
        {"own_b", make_spec("own_b", plugin_id, coBool)},
        {"other_c", make_spec("other_c", "com.example.other", coFloat)},
        {"host_d", make_spec("host_d", "host", coFloat)},
    };
    const auto lookup = lookup_from_map(specs);
    const auto values = current_from_values({
        {"own_a", 1.0}, {"own_b", false}, {"other_c", 2.0}, {"host_d", 0.2},
    });

    SECTION("own-module keys apply directly without confirmation") {
        const PnpPatchPlan plan = pnp_plan_config_patch(
            plugin_id, {{"own_a", 3.0}, {"own_b", true}}, lookup, values);
        REQUIRE(plan.ok());
        REQUIRE(plan.direct.size() == 2);
        CHECK(plan.needs_confirmation.empty());

        int confirm_calls = 0;
        std::vector<std::string> applied_keys;
        const PnpPatchResult result = pnp_execute_config_patch(
            plan,
            [&](const std::vector<PnpPatchDiff> &) { ++confirm_calls; return true; },
            [&](const PnpPatchDiff &diff, std::string &) { applied_keys.push_back(diff.key); return true; });

        CHECK(confirm_calls == 0);
        CHECK(applied_keys == std::vector<std::string>{"own_a", "own_b"});
        REQUIRE(result.applied.size() == 2);
        CHECK(result.applied[0].key == "own_a");
        CHECK(result.applied[0].old_value == 1.0);
        CHECK(result.applied[0].new_value == 3.0);
        CHECK(result.applied[0].owner_module == plugin_id);
        CHECK(result.rejected.empty());
        CHECK(result.user_cancelled.empty());
    }

    SECTION("cross-module and host keys require confirmation and are cancelled when declined") {
        const PnpPatchPlan plan = pnp_plan_config_patch(
            plugin_id,
            {{"own_a", 4.0}, {"other_c", 2.5}, {"host_d", 0.3}},
            lookup, values);
        REQUIRE(plan.ok());
        REQUIRE(plan.direct.size() == 1);
        REQUIRE(plan.needs_confirmation.size() == 2);
        std::map<std::string, std::string> planned_owners;
        for (const PnpPatchDiff &diff : plan.needs_confirmation)
            planned_owners[diff.key] = diff.owner_module;
        CHECK(planned_owners["other_c"] == "com.example.other");
        CHECK(planned_owners["host_d"] == "host");

        int confirm_calls = 0;
        std::map<std::string, std::string> confirmed_owners;
        std::vector<std::string> applied_keys;
        const PnpPatchResult result = pnp_execute_config_patch(
            plan,
            [&](const std::vector<PnpPatchDiff> &diffs) {
                ++confirm_calls;
                for (const PnpPatchDiff &diff : diffs)
                    confirmed_owners[diff.key] = diff.owner_module;
                return false;
            },
            [&](const PnpPatchDiff &diff, std::string &) { applied_keys.push_back(diff.key); return true; });

        CHECK(confirm_calls == 1);
        CHECK(confirmed_owners == planned_owners);
        CHECK(applied_keys == std::vector<std::string>{"own_a"});
        REQUIRE(result.applied.size() == 1);
        CHECK(result.applied[0].key == "own_a");
        REQUIRE(result.user_cancelled.size() == 2);
        std::map<std::string, const PnpPatchDiff *> cancelled;
        for (const PnpPatchDiff &diff : result.user_cancelled)
            cancelled[diff.key] = &diff;
        CHECK(cancelled["other_c"]->owner_module == "com.example.other");
        CHECK(cancelled["host_d"]->owner_module == "host");
        CHECK(result.rejected.empty());

        const nlohmann::json doc = result.to_json();
        REQUIRE(doc.contains("applied"));
        REQUIRE(doc.contains("rejected"));
        REQUIRE(doc.contains("user_cancelled"));
        CHECK(doc["applied"].size() == 1);
        CHECK(doc["user_cancelled"].size() == 2);
    }

    SECTION("confirmed cross/host diffs apply and diff text names key, values, and owner") {
        const PnpPatchPlan plan = pnp_plan_config_patch(
            plugin_id, {{"other_c", 4.5}, {"host_d", 0.25}}, lookup, values);
        int confirm_calls = 0;
        std::vector<std::string> applied_keys;
        const PnpPatchResult result = pnp_execute_config_patch(
            plan,
            [&](const std::vector<PnpPatchDiff> &diffs) {
                ++confirm_calls;
                const std::string text = pnp_format_patch_confirmation(plugin_id, diffs);
                CHECK(text.find("other_c") != std::string::npos);
                CHECK(text.find("2.0 -> 4.5") != std::string::npos);
                CHECK(text.find("owner: com.example.other") != std::string::npos);
                CHECK(text.find("host_d") != std::string::npos);
                CHECK(text.find("0.2 -> 0.25") != std::string::npos);
                CHECK(text.find("owner: host") != std::string::npos);
                return true;
            },
            [&](const PnpPatchDiff &diff, std::string &) { applied_keys.push_back(diff.key); return true; });

        CHECK(confirm_calls == 1);
        std::set<std::string> applied_set(applied_keys.begin(), applied_keys.end());
        CHECK(applied_set == std::set<std::string>{"other_c", "host_d"});
        REQUIRE(result.applied.size() == 2);
        CHECK(result.user_cancelled.empty());

        const nlohmann::json event = pnp_patch_changed_event_json(result.applied, plugin_id);
        CHECK(event["source_plugin_id"] == plugin_id);
        REQUIRE(event["changes"].size() == 2);
        std::map<std::string, nlohmann::json> event_changes;
        for (const auto &change : event["changes"])
            event_changes[change["key"].get<std::string>()] = change;
        CHECK(event_changes["other_c"]["new_value"] == 4.5);
        CHECK(event_changes["host_d"]["new_value"] == 0.25);
        CHECK(event_changes["other_c"]["owner"] == "com.example.other");
        CHECK(event_changes["host_d"]["owner"] == "host");
    }

    SECTION("validation happens before mutation and apply failures are reported") {
        const PnpPatchPlan plan = pnp_plan_config_patch(
            plugin_id,
            {{"own_a", 5.0}, {"own_a_bad", 1.0}, {"other_c", 3.0}},
            lookup, values);
        std::vector<std::string> attempted;
        const PnpPatchResult result = pnp_execute_config_patch(
            plan,
            [&](const std::vector<PnpPatchDiff> &) { return true; },
            [&](const PnpPatchDiff &diff, std::string &error) {
                attempted.push_back(diff.key);
                if (diff.key == "other_c") {
                    error = "synthetic apply failure";
                    return false;
                }
                return true;
            });
        CHECK(attempted == std::vector<std::string>{"own_a", "other_c"});
        REQUIRE(result.applied.size() == 1);
        CHECK(result.applied[0].key == "own_a");
        REQUIRE(result.rejected.size() == 2);
        std::set<std::string> rejected_codes;
        for (const PnpPatchRejection &r : result.rejected)
            rejected_codes.insert(r.code);
        CHECK(rejected_codes.count("unknown_key") == 1);
        CHECK(rejected_codes.count("apply_failed") == 1);
    }
}

TEST_CASE("PnpPluginBridge derives isolated origins, enforces strict CSP and off-origin veto",
          "[pnp][plugin_bridge][ticket11]")
{
    CHECK(pnp_plugin_sanitize_host_label("com.example.dragon-curve") == "com.example.dragon-curve");
    CHECK(pnp_plugin_sanitize_host_label("COM.Example_Dragon/Curve") == "com.example-dragon-curve");
    CHECK(pnp_plugin_sanitize_host_label("  weird plugin!!  ") == "weird-plugin");
    CHECK(pnp_plugin_sanitize_host_label("") == "plugin");
    CHECK(pnp_plugin_sanitize_host_label("---") == "plugin");

    const std::string origin_a = pnp_plugin_origin("com.example.dragon-curve");
    const std::string origin_b = pnp_plugin_origin("com.example.other");
    CHECK(origin_a == "https://com.example.dragon-curve.pnp-plugin.local/");
    CHECK(origin_b == "https://com.example.other.pnp-plugin.local/");
    CHECK(origin_a != origin_b);
    CHECK(pnp_plugin_virtual_host("com.example.dragon-curve") ==
          "com.example.dragon-curve.pnp-plugin.local");

    // Off-origin navigation veto: only own origin and about:blank are allowed.
    CHECK(pnp_plugin_navigation_allowed(origin_a, "about:blank"));
    CHECK(pnp_plugin_navigation_allowed(origin_a, origin_a));
    CHECK(pnp_plugin_navigation_allowed(origin_a, origin_a + "pages/status.html"));
    CHECK(pnp_plugin_navigation_allowed(origin_a, origin_a + "pages/status.html?x=1#top"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, origin_b + "pages/status.html"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(
        origin_a, "https://com.example.dragon-curve.pnp-plugin.local.evil.example/pages/status.html"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, "https://evil.example/"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, "javascript:alert(1)"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, "data:text/html,<h1>x</h1>"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, "file:///C:/Windows/win.ini"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, origin_a + "pages/../plugin.toml"));
    CHECK_FALSE(pnp_plugin_navigation_allowed(origin_a, origin_a + "pages\\status.html"));
    CHECK_FALSE(pnp_plugin_navigation_allowed("", origin_a + "pages/status.html"));

    // Strict CSP preserved exactly.
    const std::string csp = pnp_plugin_csp_header();
    CHECK(csp == "default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
                 "img-src 'self' data:; connect-src 'none'");
    CHECK(csp == PNP_PLUGIN_PAGE_CSP);

    // Versioned window.pnpPlugin v1 bridge script.
    const std::string script = pnp_plugin_build_bridge_script({"status", "settings"});
    CHECK(script.find("window.pnpPlugin = Object.freeze") != std::string::npos);
    CHECK(script.find("version: BRIDGE_VERSION") != std::string::npos);
    CHECK(script.find("\"1\"") != std::string::npos);
    CHECK(script.find("pageData: function") != std::string::npos);
    CHECK(script.find("getConfig: function") != std::string::npos);
    CHECK(script.find("proposeConfigPatch: function") != std::string::npos);
    CHECK(script.find("onConfigChanged: function") != std::string::npos);
    CHECK(script.find("[\"status\",\"settings\"]") != std::string::npos);
    CHECK(script.find(csp) != std::string::npos);
    CHECK(script.find("window.wx.postMessage") != std::string::npos);
    CHECK(script.find("window.parent.postMessage") != std::string::npos);
    CHECK(script.find("__pnpPluginResolve") != std::string::npos);
    CHECK(script.find("__pnpPluginConfigChanged") != std::string::npos);
}

TEST_CASE("PnpPluginBridge validates against the live registry and classifies ownership",
          "[pnp][plugin_bridge][ticket11][live_registry]")
{
    REQUIRE(ensure_live_ticket11_keys());

    PnpConfigKeySpec spec;
    std::string      code;
    std::string      reason;
    REQUIRE(pnp_lookup_live_config_key_spec("t11_own_float", spec, code, reason));
    CHECK(spec.owner_module == "com.example.page-plugin");
    CHECK(spec.type == coFloat);
    CHECK(spec.min == 0.0);
    CHECK(spec.max == 10.0);

    REQUIRE(pnp_lookup_live_config_key_spec("t11_other_float", spec, code, reason));
    CHECK(spec.owner_module == "com.example.other");

    REQUIRE(pnp_lookup_live_config_key_spec("t11_internal_flag", spec, code, reason) == false);
    CHECK(code == "internal_key");

    REQUIRE(pnp_lookup_live_config_key_spec("t11_missing_key", spec, code, reason) == false);
    CHECK(code == "unknown_key");

    REQUIRE(pnp_lookup_live_config_key_spec("layer_height", spec, code, reason));
    CHECK(spec.owner_module == "host");

    const PnpPatchPlan plan = pnp_plan_config_patch(
        "com.example.page-plugin",
        {
            {"t11_own_float", 2.5},
            {"t11_own_enum", "gamma"},
            {"t11_other_float", 3.0},
            {"layer_height", 0.25},
            {"t11_internal_flag", true},
            {"t11_own_int", 99},
            {"t11_missing_key", 1.0},
        },
        [](const std::string &key, PnpConfigKeySpec &out, std::string &out_code, std::string &out_reason) {
            return pnp_lookup_live_config_key_spec(key, out, out_code, out_reason);
        },
        [](const std::string &key) -> nlohmann::json {
            if (key == "t11_own_float") return 0.5;
            if (key == "t11_own_enum") return "alpha";
            if (key == "t11_other_float") return 1.0;
            if (key == "layer_height") return 0.2;
            return nullptr;
        });
    REQUIRE(plan.ok());
    CHECK(plan.direct.size() == 1);
    CHECK(plan.needs_confirmation.size() == 2);
    CHECK(plan.rejected.size() == 4);

    std::map<std::string, std::string> rejected_codes;
    for (const PnpPatchRejection &r : plan.rejected)
        rejected_codes[r.key] = r.code;
    CHECK(rejected_codes["t11_own_enum"] == "invalid_enum");
    CHECK(rejected_codes["t11_internal_flag"] == "internal_key");
    CHECK(rejected_codes["t11_own_int"] == "out_of_range");
    CHECK(rejected_codes["t11_missing_key"] == "unknown_key");

    std::vector<std::string> keys;
    std::string              error;
    REQUIRE(pnp_validate_get_config_keys(nullptr, keys, error));
    CHECK(std::find(keys.begin(), keys.end(), "t11_own_float") != keys.end());
    CHECK(std::find(keys.begin(), keys.end(), "t11_other_float") != keys.end());
    CHECK(std::find(keys.begin(), keys.end(), "t11_internal_flag") == keys.end());

    const std::vector<std::string> requested = {"t11_own_float", "layer_height"};
    REQUIRE(pnp_validate_get_config_keys(&requested, keys, error));
    CHECK(keys == requested);

    const std::vector<std::string> bad_request = {"t11_internal_flag"};
    CHECK_FALSE(pnp_validate_get_config_keys(&bad_request, keys, error));
    CHECK(error.find("internal") != std::string::npos);
}

TEST_CASE("PnpPluginBridge applies validated patches to preset config and marks preset dirty",
          "[pnp][plugin_bridge][ticket11][live_registry]")
{
    REQUIRE(ensure_live_ticket11_keys());

    PresetCollection collection(
        Preset::TYPE_PRINT, Preset::print_options(),
        static_cast<const PrintRegionConfig &>(FullPrintConfig::defaults()));
    DynamicPrintConfig &reference = collection.get_selected_preset().config;
    DynamicPrintConfig &edited    = collection.get_edited_preset().config;
    reference.set_key_value("t11_own_float", new ConfigOptionFloat(0.5));
    edited.set_key_value("t11_own_float", new ConfigOptionFloat(0.5));
    reference.set_key_value("t11_other_float", new ConfigOptionFloat(1.0));
    edited.set_key_value("t11_other_float", new ConfigOptionFloat(1.0));
    collection.update_dirty();
    REQUIRE_FALSE(collection.current_is_dirty());

    const PnpPatchPlan plan = pnp_plan_config_patch(
        "com.example.page-plugin",
        {{"t11_own_float", 2.5}, {"t11_other_float", 3.0}},
        [](const std::string &key, PnpConfigKeySpec &out, std::string &out_code, std::string &out_reason) {
            return pnp_lookup_live_config_key_spec(key, out, out_code, out_reason);
        },
        [&edited](const std::string &key) { return pnp_config_value_to_json(edited, key); });
    REQUIRE(plan.ok());
    REQUIRE(plan.direct.size() == 1);
    REQUIRE(plan.needs_confirmation.size() == 1);

    SECTION("own-module patch applies and marks dirty immediately") {
        const PnpPatchResult result = pnp_execute_config_patch(
            plan, [](const std::vector<PnpPatchDiff> &) { return false; },
            [&](const PnpPatchDiff &diff, std::string &error) {
                return pnp_apply_json_value_to_config(edited, diff.key, diff.new_value, error);
            });
        REQUIRE(result.applied.size() == 1);
        CHECK(result.applied[0].key == "t11_own_float");
        CHECK(result.user_cancelled.size() == 1);
        CHECK(edited.option<ConfigOptionFloat>("t11_own_float")->value == 2.5);
        CHECK(edited.option<ConfigOptionFloat>("t11_other_float")->value == 1.0);
        CHECK(pnp_config_value_to_json(edited, "t11_own_float") == 2.5);

        CHECK(collection.current_is_dirty());
        const std::vector<std::string> dirty = collection.current_dirty_options();
        CHECK(std::find(dirty.begin(), dirty.end(), "t11_own_float") != dirty.end());
        CHECK(collection.update_dirty());
        CHECK(collection.get_edited_preset().is_dirty);
        CHECK(collection.get_selected_preset().is_dirty);
    }

    SECTION("confirmed cross-module patch applies and marks dirty; invalid patch leaves config untouched") {
        const PnpPatchResult result = pnp_execute_config_patch(
            plan, [](const std::vector<PnpPatchDiff> &) { return true; },
            [&](const PnpPatchDiff &diff, std::string &error) {
                return pnp_apply_json_value_to_config(edited, diff.key, diff.new_value, error);
            });
        REQUIRE(result.applied.size() == 2);
        CHECK(result.user_cancelled.empty());
        CHECK(edited.option<ConfigOptionFloat>("t11_other_float")->value == 3.0);

        collection.update_dirty();
        CHECK(collection.get_edited_preset().is_dirty);
        const std::vector<std::string> dirty = collection.current_dirty_options();
        CHECK(std::find(dirty.begin(), dirty.end(), "t11_other_float") != dirty.end());

        // A rejected key never mutates the config.
        std::string error;
        CHECK_FALSE(pnp_apply_json_value_to_config(edited, "t11_missing_key", 1.0, error));
        CHECK(error.find("not declared") != std::string::npos);
        CHECK_FALSE(pnp_apply_json_value_to_config(edited, "t11_own_float", "bad", error));
        CHECK(edited.option<ConfigOptionFloat>("t11_own_float")->value == 2.5);
    }

    SECTION("enum and float-or-percent values round-trip through config mutation") {
        std::string error;
        REQUIRE(pnp_apply_json_value_to_config(edited, "t11_own_enum", "beta", error));
        REQUIRE(pnp_apply_json_value_to_config(edited, "t11_own_float", 4.0, error));
        CHECK(pnp_config_value_to_json(edited, "t11_own_enum") == "beta");
        CHECK(pnp_config_value_to_json(edited, "t11_own_float") == 4.0);

        DynamicPrintConfig local;
        local.set_key_value("line_width", new ConfigOptionFloatOrPercent(0.4, false));
        CHECK(pnp_config_value_to_json(local, "line_width") == 0.4);
        REQUIRE(pnp_apply_json_value_to_config(local, "line_width", "120%", error));
        CHECK(pnp_config_value_to_json(local, "line_width") == "120%");
    }
}
