// PNP fork (SchemaBridgeMap ticket 02): runtime registration of pnp's config
// keys into Orca's config core.
//
// Two halves, tested separately because only one of them can run twice:
//   * parse_schema() is pure - a synthetic config-schema document in, defs out.
//   * pnp_register_config_keys() is a one-shot sealed seam, so exactly one test
//     case may call it. That case therefore asserts everything about the
//     registered state at once.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Format/STL.hpp"
#include "slic3r/GUI/PnpConfigKeys.hpp"
#include "slic3r/GUI/PnpConfigTranslator.hpp"

using namespace Slic3r;
using namespace Slic3r::GUI;

namespace {

// A config-schema reply in the shape pnp emits at wire 1.1.0: module manifest
// fields under "schema", host-declared keys under "host".
nlohmann::json synthetic_schema()
{
    return nlohmann::json::parse(R"JSON({
      "schema_version": "1.1.0",
      "schema": [
        {
          "module": "com.core.wave-overhangs",
          "fields": [
            {"key": "wave_overhang_line_spacing", "type": "float", "default": "0.35",
             "min": 0.01, "max": 5.0, "display": "Wave Overhang Line Spacing",
             "group": "Wave Overhangs", "unit": "mm", "description": "spacing",
             "scope": "print"},
            {"key": "wave_overhang_max_iterations", "type": "int", "default": "0",
             "min": 0.0, "max": 500.0, "display": "Wave Overhang Max Iterations",
             "group": "Wave Overhangs", "scope": "print"},
            {"key": "gap_fill_medial_axis_on_painted", "type": "bool", "default": "false",
             "display": "Run gap-fill on painted slices", "group": "Quality",
             "scope": "print"},
            {"key": "retract_mode", "type": "enum", "default": "gcode",
             "values": ["gcode", "firmware"], "display": "Retraction Mode",
             "group": "Travel Retraction", "scope": "print", "advanced": true},
            {"key": "support_interface_flow", "type": "percent", "default": "100%",
             "display": "Support Interface Flow", "group": "Support", "scope": "print"},
            {"key": "layer_height", "type": "float", "default": "0.2",
             "display": "Layer height", "group": "Quality", "scope": "print"},
            {"key": "wave_overhang_broken_enum", "type": "enum", "default": "x",
             "values": [], "display": "Broken", "group": "Wave Overhangs"},
            {"key": "slice_has_paint", "type": "bool", "default": "false",
             "display": "Slice contains painted regions (host-injected)", "group": "Quality",
             "scope": "print", "internal": true},
            {"key": "wave_overhang_future_type", "type": "quaternion", "default": "0",
             "display": "From a newer backend", "group": "Wave Overhangs"},
            {"key": "support_threshold_angle", "type": "float", "default": "30",
             "display": "Support Threshold Angle", "group": "Support", "scope": "print"},
            {"key": "support_overhang_angle", "type": "float", "default": "30",
             "display": "Support Overhang Angle", "group": "Support", "scope": "print"}
          ]
        }
      ],
      "host": [
        {"key": "thumbnail_path", "type": "string", "default": null, "scope": "printer"},
        {"key": "fill_authored_coloring", "type": "string-list", "default": "", "scope": "filament"},
        {"key": "nonplanar_shell_count", "type": "int", "default": "0", "scope": "print"},
        {"key": "machine_max_jerk_x", "type": "float", "default": "20", "scope": "printer"},
        {
          "key": "support_sharp_tails", "type": "bool", "default": true, "scope": "print",
          "display": "Support Sharp Tails", "group": "Support",
          "description": "Orca-obsolete name that pnp's host runtime reads (ticket 13)"
        },
        {"key": "wave_overhang_line_spacing", "type": "float", "default": "9.9", "scope": "print"}
      ]
    })JSON");
}

// Stands in for the real "is this key already routed?" predicate: name identity
// against print_config_def, plus one curated-table target.
//
// Fixed rather than read live off print_config_def, because the registration
// case below mutates that global and Catch2 may run it first - a live
// predicate would then report keys as bound that only this binary bound.
// `identity_keys_really_are_orca_keys` pins that these names are genuinely
// Orca's.
const std::set<std::string>& identity_keys()
{
    static const std::set<std::string> keys = {"layer_height", "machine_max_jerk_x", "support_threshold_angle"};
    return keys;
}

bool default_already_bound(const std::string &key)
{
    return identity_keys().count(key) > 0 || key == "support_interface_flow";
}

const PnpConfigKeyDef *find(const std::vector<PnpConfigKeyDef> &defs, const std::string &key)
{
    auto it = std::find_if(defs.begin(), defs.end(),
                           [&key](const PnpConfigKeyDef &d) { return d.key == key; });
    return it == defs.end() ? nullptr : &*it;
}

} // namespace

TEST_CASE("identity_keys_really_are_orca_keys", "[pnp][config_keys]")
{
    // The routing rule is name identity against print_config_def, so the
    // fixture's stand-in predicate is only meaningful if these are real Orca
    // keys. machine_max_jerk_x is built in a loop (PrintConfig.cpp:4941),
    // which ticket 01's literal-scrape inventory missed.
    for (const std::string &key : identity_keys()) {
        INFO("orca key " << key);
        CHECK(print_config_def.has(key));
    }
}

TEST_CASE("pnp config-schema types map onto Orca option types", "[pnp][config_keys]")
{
    ConfigOptionType type = coNone;

    SECTION("every type pnp declares has an Orca counterpart") {
        struct Case { const char *wire; ConfigOptionType expect; };
        const Case cases[] = {
            {"bool", coBool}, {"int", coInt}, {"float", coFloat}, {"string", coString},
            {"enum", coEnum}, {"percent", coPercent}, {"float_or_percent", coFloatOrPercent},
            {"float-list", coFloats}, {"string-list", coStrings},
        };
        for (const Case &c : cases) {
            INFO("wire type " << c.wire);
            REQUIRE(PnpConfigKeys::map_wire_type(c.wire, type));
            CHECK(type == c.expect);
        }
    }

    SECTION("an unknown type is rejected rather than guessed") {
        // A newer backend may declare a type this fork cannot build a default
        // for. Registering it as the wrong type would corrupt the value on the
        // first preset round-trip.
        CHECK_FALSE(PnpConfigKeys::map_wire_type("quaternion", type));
        CHECK_FALSE(PnpConfigKeys::map_wire_type("", type));
    }
}

TEST_CASE("parse_schema turns a config-schema reply into registerable defs", "[pnp][config_keys]")
{
    std::vector<PnpConfigKeys::SkippedKey> skipped;
    const auto defs = PnpConfigKeys::parse_schema(synthetic_schema(), default_already_bound, &skipped);

    const auto was_skipped = [&skipped](const std::string &key) {
        return std::any_of(skipped.begin(), skipped.end(),
                           [&key](const PnpConfigKeys::SkippedKey &s) { return s.key == key; });
    };

    SECTION("module metadata is carried onto the def") {
        const PnpConfigKeyDef *d = find(defs, "wave_overhang_line_spacing");
        REQUIRE(d != nullptr);
        CHECK(d->type == coFloat);
        CHECK(d->label == "Wave Overhang Line Spacing");
        CHECK(d->category == "Wave Overhangs");
        CHECK(d->sidetext == "mm");
        CHECK(d->tooltip == "spacing");
        CHECK(d->default_value == "0.35");
        REQUIRE(d->has_min);
        REQUIRE(d->has_max);
        CHECK(d->min == 0.01);
        CHECK(d->max == 5.0);
        CHECK(d->scope == PnpPresetScope::Print);
    }

    SECTION("enum domains survive as enum_values") {
        const PnpConfigKeyDef *d = find(defs, "retract_mode");
        REQUIRE(d != nullptr);
        CHECK(d->type == coEnum);
        CHECK(d->enum_values == std::vector<std::string>{"gcode", "firmware"});

        // Ticket 04: the advanced tier flag rides the same wire record.
        CHECK(d->advanced == true);
        // ...and defaults to false when the field omits it (host keys).
        const PnpConfigKeyDef* plain = find(defs, "wave_overhang_line_spacing");
        REQUIRE(plain != nullptr);
        CHECK(plain->advanced == false);
    }

    SECTION("host keys are registered, and carry their declared preset scope") {
        // Ticket 01's central finding: config-schema used to report only the
        // module half, leaving 62 host keys with no def and no persistence.
        const PnpConfigKeyDef *thumb = find(defs, "thumbnail_path");
        REQUIRE(thumb != nullptr);
        CHECK(thumb->scope == PnpPresetScope::Printer);
        // A cli_opt with no value declares no default; that is not a zero.
        CHECK(thumb->default_value.empty());

        const PnpConfigKeyDef *coloring = find(defs, "fill_authored_coloring");
        REQUIRE(coloring != nullptr);
        CHECK(coloring->scope == PnpPresetScope::Filament);
        CHECK(coloring->type == coStrings);

        const PnpConfigKeyDef *shells = find(defs, "nonplanar_shell_count");
        REQUIRE(shells != nullptr);
        CHECK(shells->scope == PnpPresetScope::Print);
    }

    SECTION("a key already routed by name identity gets no generated control") {
        // layer_height exists in print_config_def, so Orca's own definition
        // binds it - name match wins over the PNP page.
        CHECK(find(defs, "layer_height") == nullptr);
        CHECK(was_skipped("layer_height"));
        // Identity holds for keys Orca builds in a loop too. machine_max_jerk_x
        // is one (PrintConfig.cpp:4941); ticket 01's inventory scraped literal
        // this->add("...") sites only and so listed it as pnp-only.
        CHECK(find(defs, "machine_max_jerk_x") == nullptr);
        CHECK(was_skipped("machine_max_jerk_x"));
    }

    SECTION("a key already routed by the curated table gets no generated control") {
        CHECK(find(defs, "support_interface_flow") == nullptr);
        CHECK(was_skipped("support_interface_flow"));
    }

    SECTION("undeclarable keys are skipped with a reason, not dropped silently") {
        CHECK(find(defs, "wave_overhang_future_type") == nullptr);
        CHECK(was_skipped("wave_overhang_future_type"));
        // An enum with an empty domain cannot be deserialized or presented.
        CHECK(find(defs, "wave_overhang_broken_enum") == nullptr);
        CHECK(was_skipped("wave_overhang_broken_enum"));
    }

    SECTION("a legacy alias of a declared canonical key is skipped, not registered") {
        // The backend rejects a config carrying both spellings of an aliased
        // key ("expected one config key value, got both"), so the alias must
        // never become a first-class key: the canonical carries the value.
        // support_threshold_angle is an Orca key (identity-routed), so its
        // legacy alias support_overhang_angle must be dropped here.
        CHECK(find(defs, "support_overhang_angle") == nullptr);
        const auto alias_skip = std::find_if(skipped.begin(), skipped.end(),
            [](const PnpConfigKeys::SkippedKey &s) { return s.key == "support_overhang_angle"; });
        REQUIRE(alias_skip != skipped.end());
        CHECK(alias_skip->reason.find("legacy alias of support_threshold_angle") != std::string::npos);
        // The canonical itself is an Orca key: no generated control either.
        CHECK(find(defs, "support_threshold_angle") == nullptr);
        CHECK(was_skipped("support_threshold_angle"));
    }

    SECTION("a key declared in both halves is registered once") {
        // Modules and host built-ins may read the same key; that is not a
        // conflict, and registering it twice would trip ConfigDef::add.
        const auto occurrences = std::count_if(
            defs.begin(), defs.end(),
            [](const PnpConfigKeyDef &d) { return d.key == "wave_overhang_line_spacing"; });
        CHECK(occurrences == 1);
        // The module half wins, so the module's metadata is what survives.
        CHECK(find(defs, "wave_overhang_line_spacing")->default_value == "0.35");
    }

    SECTION("an empty or malformed document yields nothing") {
        CHECK(PnpConfigKeys::parse_schema(nlohmann::json::object(), default_already_bound).empty());
        CHECK(PnpConfigKeys::parse_schema(nlohmann::json::array(), default_already_bound).empty());
    }

    SECTION("a pre-1.1.0 reply still registers its module half") {
        nlohmann::json old_wire = synthetic_schema();
        old_wire.erase("host");
        const auto old_defs = PnpConfigKeys::parse_schema(old_wire, default_already_bound);
        CHECK(find(old_defs, "thumbnail_path") == nullptr);
        CHECK(find(old_defs, "wave_overhang_line_spacing") != nullptr);
    }
}

namespace {

// Catch2 re-enters a TEST_CASE body once per SECTION, but the seam registers
// exactly once per process - so registration has to happen behind a
// function-local static, not in the case body.
struct Registration
{
    std::vector<PnpConfigKeyDef> defs;
    size_t                       count = 0;
};

const Registration& registered_once()
{
    static const Registration r = [] {
        Registration out;
        out.defs  = PnpConfigKeys::parse_schema(synthetic_schema(), default_already_bound);
        out.count = pnp_register_config_keys(out.defs);
        return out;
    }();
    return r;
}

} // namespace

TEST_CASE("registered pnp keys become first-class Orca keys", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();

    CHECK(reg.count == reg.defs.size());
    CHECK(reg.count > 0);
    CHECK(pnp_config_keys_sealed());

    SECTION("the key exists in print_config_def with its declared type and default") {
        const ConfigOptionDef *d = print_config_def.get("wave_overhang_line_spacing");
        REQUIRE(d != nullptr);
        CHECK(d->type == coFloat);
        CHECK(d->label == "Wave Overhang Line Spacing");
        REQUIRE(bool(d->default_value));
        CHECK(d->default_value->serialize() == "0.35");

        const ConfigOptionDef *i = print_config_def.get("wave_overhang_max_iterations");
        REQUIRE(i != nullptr);
        CHECK(i->type == coInt);
        CHECK(i->default_value->serialize() == "0");

        const ConfigOptionDef *b = print_config_def.get("gap_fill_medial_axis_on_painted");
        REQUIRE(b != nullptr);
        CHECK(b->type == coBool);
        CHECK(b->default_value->serialize() == "0");
    }

    SECTION("an enum key gets a live keys map, so its default deserializes") {
        const ConfigOptionDef *d = print_config_def.get("retract_mode");
        REQUIRE(d != nullptr);
        REQUIRE(d->enum_keys_map != nullptr);
        CHECK(d->enum_keys_map->at("firmware") == 1);
        REQUIRE(bool(d->default_value));
        CHECK(d->default_value->serialize() == "gcode");
    }

    SECTION("a registered key is serializable, which the undo/redo stack needs") {
        const ConfigOptionDef *d = print_config_def.get("wave_overhang_line_spacing");
        REQUIRE(d->serialization_key_ordinal > 0);
        CHECK(print_config_def.by_serialization_key_ordinal.at(d->serialization_key_ordinal) == d);
    }

    SECTION("keys land in the preset list their declared scope names") {
        const auto has = [](const std::vector<std::string> &list, const std::string &key) {
            return std::find(list.begin(), list.end(), key) != list.end();
        };
        CHECK(has(Preset::print_options(), "wave_overhang_line_spacing"));
        CHECK(has(Preset::print_options(), "nonplanar_shell_count"));
        // Mis-scoping round-trips a key into the wrong preset file, so these
        // must not fall through to the print list.
        CHECK(has(Preset::printer_options(), "machine_max_jerk_x"));
        CHECK_FALSE(has(Preset::print_options(), "machine_max_jerk_x"));
        CHECK(has(Preset::filament_options(), "filament_ironing_speed"));
        CHECK_FALSE(has(Preset::print_options(), "filament_ironing_speed"));
    }

    SECTION("a registered key round-trips through a DynamicPrintConfig") {
        DynamicPrintConfig        cfg;
        ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
        cfg.set_deserialize("wave_overhang_line_spacing", "1.25", ctx);
        CHECK(cfg.opt_float("wave_overhang_line_spacing") == 1.25);
        CHECK(cfg.opt_serialize("wave_overhang_line_spacing") == "1.25");
    }

    // SchemaBridgeMap ticket 13. `support_sharp_tails` names a key Orca
    // declares obsolete -- it sits in the ignore set that handle_legacy tests
    // BEFORE the print_config_def.has() test -- while pnp's host runtime reads
    // it as a live key (host-keys.toml [resolved_config], default true).
    // Registration must win over Orca's obsolete history: after registration
    // the key has a def, saves into presets and projects, and then has to load
    // back, which today's ordering silently prevents by clearing the key to ""
    // before the def is ever consulted. The value falls to its default -- in
    // pnp's case true -- so a user's false arrives as true on every load.
    SECTION("a registered key whose name Orca ignores still deserializes") {
        DynamicPrintConfig cfg;
        ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
        cfg.set_deserialize("support_sharp_tails", "0", ctx);
        // Presence first: on the broken ordering the key is silently dropped
        // here, and dereferencing a missing option would crash the binary
        // instead of reporting the regression.
        const ConfigOptionBool *opt = cfg.option<ConfigOptionBool>("support_sharp_tails");
        REQUIRE(opt != nullptr);
        CHECK(opt->value == 0);

        // The ignore set must not push this registered key into the
        // unknown-key carrier either: it IS defined by this build.
        CHECK(std::find(ctx.unrecogized_keys.begin(), ctx.unrecogized_keys.end(),
                        "support_sharp_tails") == ctx.unrecogized_keys.end());
    }

    // Same seam, the negative direction: without a probe nothing is
    // registered, so Orca's obsolete-key handling must still apply unchanged
    // (the GUI-free CLI and headless 3mf paths never register). This is what
    // forbids the tempting fix of simply moving the has() test above the
    // ignore set -- silent_mode and tree_support_with_infill have live stock
    // defs yet must keep dropping.
    SECTION("an unregistered name Orca ignores is still dropped") {
        REQUIRE_FALSE(print_config_def.has("support_remove_small_overhangs"));
        DynamicPrintConfig cfg;
        ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
        cfg.set_deserialize("support_remove_small_overhangs", "true", ctx);
        CHECK(cfg.option("support_remove_small_overhangs") == nullptr);
        CHECK(std::find(ctx.unrecogized_keys.begin(), ctx.unrecogized_keys.end(),
                        "support_remove_small_overhangs") != ctx.unrecogized_keys.end());
    }

    SECTION("the seal rejects a second registration") {
        // Ticket 09: registration is append-only. Re-registering the same keys
        // adds nothing (returns 0), keeps their slots/ordinals untouched and
        // never deactivates or shrinks the registered list.
        const size_t before = pnp_registered_config_keys().size();
        CHECK(pnp_register_config_keys(reg.defs) == 0);
        CHECK(pnp_registered_config_keys().size() == before);
    }

    // SchemaBridgeMap ticket 04 + 11: the schema `advanced` flag rides the wire
    // and picks the generated PNP page's mode tier. false -> comAdvanced (the
    // flag's own default, so unannotated host keys land there too), true ->
    // comExpert. Nothing generated reaches Simple mode either way.
    SECTION("the schema advanced flag becomes the def's mode tier") {
        const ConfigOptionDef* non = print_config_def.get("wave_overhang_line_spacing");
        REQUIRE(non != nullptr);
        CHECK(non->mode == comAdvanced);

        const ConfigOptionDef* adv = print_config_def.get("retract_mode");
        REQUIRE(adv != nullptr);
        CHECK(adv->mode == comExpert);
    }
}

// SchemaBridgeMap ticket 04 + 11: the generated PNP page's layout, derived
// (not listed) from the registered defs so it cannot drift from registration.
// Runs in this binary only, because the seam registers once per process.
TEST_CASE("the generated page layout derives from the registered defs", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    const std::vector<PnpPageGroup> groups = pnp_page_groups(PnpPresetScope::Print);

    SECTION("every print-scoped non-internal registered key renders exactly once") {
        // Scope to the synthetic schema's keys: ticket 09 makes the registry
        // append-only for the whole process, so later live-registration tests
        // in this binary may have appended additional keys.
        size_t synthetic_print = 0;
        for (const PnpConfigKeyDef &d : reg.defs) {
            if (d.scope != PnpPresetScope::Print)
                continue;
            if (d.internal || pnp_key_is_internal(d.key)) {
                for (const PnpPageGroup &g : groups)
                    CHECK(std::find(g.keys.begin(), g.keys.end(), d.key) == g.keys.end());
                continue;
            }
            if (pnp_key_native_tab(d.key) != PnpNativeTab::None) {
                for (const PnpPageGroup &g : groups)
                    CHECK(std::find(g.keys.begin(), g.keys.end(), d.key) == g.keys.end());
                continue;
            }
            ++ synthetic_print;
            size_t occurrences = 0;
            for (const PnpPageGroup &g : groups)
                occurrences += std::count(g.keys.begin(), g.keys.end(), d.key);
            INFO("key " << d.key);
            CHECK(pnp_config_key_is_active(d.key));
            CHECK(occurrences == 1);
        }
        CHECK(synthetic_print > 0);

        // Internal keys are registered (the translator still sends them) but
        // never rendered. Non-print-scoped keys live in other presets'
        // configs, so they render on their own scope tab's page, never here.
        size_t non_print = 0;
        for (const PnpConfigKeyDef &d : reg.defs)
            non_print += d.scope != PnpPresetScope::Print ? 1 : 0;
        CHECK(non_print > 0); // thumbnail_path (printer) + fill_authored_coloring (filament)

        // Every rendered group key is an active, non-internal, print-scoped.
        for (const PnpPageGroup &g : groups)
            for (const std::string &key : g.keys) {
                CHECK(pnp_registered_config_key(key));
                CHECK(pnp_config_key_is_active(key));
                CHECK_FALSE(pnp_key_is_internal(key));
                CHECK(pnp_registered_key_scope(key) == PnpPresetScope::Print);
            }
    }

    SECTION("keys bucket by the def's category, alphabetical inside") {
        auto contains = [&groups](const char* category, const std::string& key) {
            for (const PnpPageGroup& g : groups)
                if (g.category == category)
                    return std::find(g.keys.begin(), g.keys.end(), key) != g.keys.end();
            return false;
        };
        CHECK(contains("Wave Overhangs", "wave_overhang_line_spacing"));
        CHECK(contains("Wave Overhangs", "wave_overhang_max_iterations"));
        // Two synthetic keys whose only routing difference is the group string:
        // bucketing must follow the def, not the declaration order.
        CHECK(contains("Quality", "gap_fill_medial_axis_on_painted"));
    }

    SECTION("group order is descending key count, ties alphabetical") {
        for (size_t i = 1; i < groups.size(); ++i)
            CHECK(groups[i - 1].keys.size() >= groups[i].keys.size());
        for (size_t i = 1; i < groups.size(); ++i)
            if (groups[i - 1].keys.size() == groups[i].keys.size())
                CHECK(groups[i - 1].category < groups[i].category);
    }

    SECTION("multi-scope keys render on their matching scope tab's page, not Print") {
        auto page_has = [](const std::vector<PnpPageGroup>& gs, const std::string& key) {
            for (const PnpPageGroup& g : gs)
                if (std::find(g.keys.begin(), g.keys.end(), key) != g.keys.end())
                    return true;
            return false;
        };
        CHECK_FALSE(page_has(groups, "thumbnail_path"));
        CHECK_FALSE(page_has(groups, "fill_authored_coloring"));
        CHECK(pnp_registered_key_scope("thumbnail_path") == PnpPresetScope::Printer);

        const std::vector<PnpPageGroup> printer_groups = pnp_page_groups(PnpPresetScope::Printer);
        const std::vector<PnpPageGroup> filament_groups = pnp_page_groups(PnpPresetScope::Filament);
        CHECK(page_has(printer_groups, "thumbnail_path"));
        CHECK(page_has(filament_groups, "fill_authored_coloring"));
        CHECK_FALSE(page_has(groups, "thumbnail_path"));
        CHECK_FALSE(page_has(groups, "fill_authored_coloring"));
    }

    SECTION("an empty category collapses into one group, not a bare-key bucket") {
        // Host keys carry no group unless the DSL annotates one; non-print-
        // scoped hosts are filtered out by scope (above), but a print-scoped
        // unannotated host key must still land in the same (empty-string)
        // optgroup rather than disappear.
        bool has_empty = false;
        for (const PnpPageGroup& g : groups)
            has_empty |= g.category.empty();
        CHECK(has_empty);
        for (const PnpPageGroup& g : groups)
            if (g.category.empty())
                CHECK(std::find(g.keys.begin(), g.keys.end(), "nonplanar_shell_count") != g.keys.end());
    }

    SECTION("schema internal:true drops the key from the page entirely") {
        // slice_has_paint is host-injected (classic-perimeters.toml) and marked
        // internal on the wire: its def exists and the translator sends the
        // value, but no user control is rendered.
        CHECK(print_config_def.has("slice_has_paint"));
        CHECK(pnp_key_is_internal("slice_has_paint"));
        for (const PnpPageGroup& g : groups)
            CHECK(std::find(g.keys.begin(), g.keys.end(), "slice_has_paint") == g.keys.end());
    }

    SECTION("a group named like an Orca page stays on the PNP page, flagged") {
        for (const PnpPageGroup& g : groups) {
            if (g.category == "Support")
                CHECK(g.matches_orca_page);
            else if (g.category == "Wave Overhangs")
                CHECK_FALSE(g.matches_orca_page);
        }
    }
}

// SchemaBridgeMap ticket 13. The seam-level case above proves the deserializer
// accepts an ignore-set name once pnp has registered it; these two prove the
// storage surfaces the bug actually bites -- a user preset and a project 3mf
// -- round-trip the value. Both must run in the process that registered, so
// they live in this file rather than the libslic3r suites: registration is
// one-shot and only this binary calls it.
TEST_CASE("an ignore-set pnp key round-trips through a user preset file", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    namespace fs = boost::filesystem;
    const fs::path dir = fs::temp_directory_path() / fs::unique_path("pnp_t13_preset_%%%%%%%%");
    fs::create_directories(dir);

    // Save through the real Preset writer: the key's saved form is what a
    // user's file carries (Orca booleans serialize as 1/0).
    {
        Preset preset(Preset::TYPE_PRINT, "Ticket13");
        preset.config.set_key_value("support_sharp_tails", new ConfigOptionBool(false));
        preset.file = (dir / "Ticket13.json").string();
        preset.save(nullptr);
    }

    // Load it back the way PresetCollection::load_presets does -- the path
    // that handle_legacy's ignore branch today silently drops the key on.
    Preset loaded(Preset::TYPE_PRINT, "Ticket13");
    loaded.file = (dir / "Ticket13.json").string();
    DynamicPrintConfig config;
    std::map<std::string, std::string> key_values;
    std::string reason;
    ConfigBase::t_unknown_config_values unknown;
    config.load_from_json(loaded.file, ForwardCompatibilitySubstitutionRule::Disable, key_values, reason, &unknown);
    loaded.config.apply(std::move(config));

    const ConfigOptionBool *opt = loaded.config.option<ConfigOptionBool>("support_sharp_tails");
    REQUIRE(opt != nullptr);
    CHECK(opt->value == 0);
    // Escaped the unknown-key carrier too: the key IS defined by this build.
    CHECK(unknown.empty());

    fs::remove_all(dir);
}

TEST_CASE("an ignore-set pnp key round-trips through a project 3mf", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    namespace fs = boost::filesystem;

    Model model;
    const std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
    REQUIRE(load_stl(src_file.c_str(), &model));
    model.add_default_instances();

    const fs::path backup_dir = fs::temp_directory_path() / fs::unique_path("pnp_t13_3mf_%%%%%%%%");
    fs::create_directories(backup_dir);
    model.set_backup_path(backup_dir.string());

    DynamicPrintConfig config;
    config.set_key_value("support_sharp_tails", new ConfigOptionBool(false));
    config.set_key_value("layer_height", new ConfigOptionFloat(0.28));

    const std::string test_file = (fs::temp_directory_path() / fs::unique_path("pnp_t13_%%%%%%%%.3mf")).string();
    StoreParams store_params;
    store_params.path     = test_file.c_str();
    store_params.model    = &model;
    store_params.config   = &config;
    store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
    REQUIRE(store_bbs_3mf(store_params));

    Model                     dst_model;
    DynamicPrintConfig        dst_config;
    ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs             dst_plates;
    std::vector<Preset *>     project_presets;
    bool  is_bbl_3mf = false, is_orca_3mf = false;
    Semver file_version;
    const bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                     &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                     LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
    REQUIRE(loaded);

    // The key is a live registered key, not a carrier case: it must come back
    // as a config option holding the stored false, not verbatim in the
    // unknown-key carrier.
    const ConfigOptionBool *opt = dst_config.option<ConfigOptionBool>("support_sharp_tails");
    REQUIRE(opt != nullptr);
    CHECK(opt->value == 0);
    CHECK(dst_model.pnp_unknown_config.count("support_sharp_tails") == 0);
    const ConfigOptionFloat *lh = dst_config.option<ConfigOptionFloat>("layer_height");
    REQUIRE(lh != nullptr);
    CHECK_THAT(lh->value, Catch::Matchers::WithinAbs(0.28, 1e-9));

    boost::system::error_code ec;
    fs::remove(test_file, ec);
    fs::remove_all(backup_dir, ec);
    release_PlateData_list(dst_plates);
}

// Ticket 12 follow-up (all-amber PNP page). Two startup-path invariants the
// yellow tint depends on, pinned at the seams that broke:
//   * registration runs before the PresetBundle, so the default print preset's
//     config carries every registered print-scoped key (else the page's
//     reload_config would read nullptr options — the ticket 12 crash);
//   * the handled set the gap tint is derived from must include those keys
//     (else pnp_key_is_unimplemented() reports them all as gaps and the whole
//     page renders amber).
TEST_CASE("the default print preset carries every registered print-scoped key", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    // Mirror PresetBundle's print collection construction (PresetBundle.cpp:367).
    PresetCollection prints(Preset::TYPE_PRINT, Preset::print_options(),
                           static_cast<const PrintRegionConfig &>(FullPrintConfig::defaults()));

    const Preset &def_preset = prints.default_preset();
    for (const std::string &key : pnp_registered_config_keys()) {
        if (pnp_registered_key_scope(key) != PnpPresetScope::Print)
            continue;
        INFO("key " << key);
        CHECK(def_preset.config.has(key));
    }

    // And nothing is dirty against the selected preset at startup: the tab's
    // decorate() paints "modified" yellow when osInitValue is cleared, which
    // current_dirty_options() does for every differing key.
    const auto dirty = prints.current_dirty_options(true);
    for (const std::string &key : pnp_registered_config_keys()) {
        if (pnp_registered_key_scope(key) != PnpPresetScope::Print)
            continue;
        INFO("key " << key);
        CHECK(std::find(dirty.begin(), dirty.end(), key) == dirty.end());
    }
}

TEST_CASE("registered pnp keys are not reported unimplemented", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    // The universe the app installs from the same wire (GUI_App.cpp).
    PnpConfigTranslator::PnpKeyUniverse universe =
        PnpConfigTranslator::pnp_key_universe_from_schema(synthetic_schema());
    PnpConfigTranslator::set_pnp_key_universe(std::move(universe));

    // Every registered print-scoped key is declared by the backend and carried
    // by the config, so the gap tint must not claim it is unimplemented. Before
    // the fix the handled set was derived from the static defaults, which
    // cannot contain runtime-registered keys, and the whole PNP page rendered
    // amber (ticket 12 follow-up). Scope to the synthetic schema's own keys
    // (ticket 09 append-only registry may hold keys from later live tests).
    for (const PnpConfigKeyDef &d : reg.defs) {
        if (d.scope != PnpPresetScope::Print)
            continue;
        INFO("key " << d.key);
        CHECK_FALSE(PnpConfigTranslator::pnp_key_is_unimplemented(d.key));
    }
    PnpConfigTranslator::reset_pnp_key_universe();
}

TEST_CASE("the legacy alias of a canonical key is never registered or sent", "[pnp][config_keys]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    // The alias must not be registered at all: registration would put it in
    // every print preset, and the identity pass would then send both
    // spellings, failing the backend's alias-conflict rejection ("expected one
    // config key value, got both") — the slice error the user hit.
    CHECK(std::find(pnp_registered_config_keys().begin(), pnp_registered_config_keys().end(),
                    "support_overhang_angle") == pnp_registered_config_keys().end());

    // Install the universe from the same wire and translate a config carrying
    // the canonical key: the emitted JSON must contain the canonical spelling
    // only.
    PnpConfigTranslator::PnpKeyUniverse universe =
        PnpConfigTranslator::pnp_key_universe_from_schema(synthetic_schema());
    PnpConfigTranslator::set_pnp_key_universe(std::move(universe));

    DynamicPrintConfig cfg;
    cfg.set_key_value("support_threshold_angle", new ConfigOptionInt(45));
    const PnpTranslationResult translated = PnpConfigTranslator::translate(cfg);
    CHECK(translated.json.contains("support_threshold_angle"));
    CHECK_FALSE(translated.json.contains("support_overhang_angle"));

    PnpConfigTranslator::reset_pnp_key_universe();
}

// Opt-in live check (ticket 11). Hidden by the leading `.` tag, same shape as
// ticket 06's: it needs a real `pnp_cli module config-schema` document, which
// only exists after `cargo xtask dist`. Point it at one and run explicitly:
//
//     pnp_config_translator_tests "[live-schema]"  (with PNP_LIVE_SCHEMA=<json>)
//
// Must run in its own process (the filter guarantees it): it registers the
// real backend's keys, and the seam refuses a second registration. What it
// proves is the generated page's derivable side against the wire the pinned
// backend actually emits -- the rendered controls themselves are manual smoke.
TEST_CASE("live backend: the derived page accounts for every registered key", "[.][pnp][config_keys][ticket11][live-schema]")
{
    const char* path = std::getenv("PNP_LIVE_SCHEMA");
    if (path == nullptr) {
        WARN("PNP_LIVE_SCHEMA is unset; skipping");
        return;
    }

    std::ifstream in(path);
    REQUIRE(in.good());
    const nlohmann::json doc = nlohmann::json::parse(in, nullptr, false);
    REQUIRE_FALSE(doc.is_discarded());

    // Shape guard (ticket 15). A probe that cannot see the module manifests
    // still answers successfully with the host half alone, and the generated
    // page then silently shrinks to host keys -- a document the GUI never
    // sees. The gate must fail on that shape rather than pass against it.
    REQUIRE(doc.contains("schema"));
    REQUIRE(doc["schema"].is_array());
    REQUIRE_FALSE(doc["schema"].empty());
    size_t module_fields = 0;
    for (const auto& m : doc["schema"])
        if (m.contains("fields") && m["fields"].is_array())
            module_fields += m["fields"].size();
    WARN("live schema: " << doc["schema"].size() << " modules, " << module_fields << " module fields");
    REQUIRE(module_fields > 0);

    const size_t registered = PnpConfigKeys::register_from_schema(doc.dump());
    WARN("registered page keys: " << registered);
    REQUIRE(pnp_config_keys_sealed());
    REQUIRE(registered > 0);

    const std::vector<PnpPageGroup> groups = pnp_page_groups(PnpPresetScope::Print);

    size_t rendered = 0;
    for (const PnpPageGroup& g : groups)
        rendered += g.keys.size();
    WARN("page: " << groups.size() << " groups, " << rendered << " controls");
    for (const PnpPageGroup& g : groups) {
        WARN("  [" << g.category << "] " << g.keys.size() << (g.matches_orca_page ? "  (orca page name)" : ""));
        for (const std::string& k : g.keys)
            WARN("      " << k);
    }

    // Every rendered key is active, non-internal, and fallback-placed; none
    // falls out silently. (The registry may hold fewer keys than the wire has
    // unique ones: identity rows are Orca's, and curated-table targets keep
    // their existing route and get no generated control.)
    CHECK(rendered <= registered);
    CHECK(rendered > 0);
    for (const PnpPageGroup& g : groups)
        for (const std::string& k : g.keys) {
            CHECK(pnp_config_key_is_active(k));
            CHECK_FALSE(pnp_key_is_internal(k));
            CHECK(pnp_key_native_tab(k) == PnpNativeTab::None);
        }

    // Group ordering holds against real-world group counts too.
    for (size_t i = 1; i < groups.size(); ++i)
        CHECK(groups[i].keys.size() <= groups[i - 1].keys.size());

    // The one declared host-injected key must arrive as internal:true on the
    // live wire; no frontend skip list exists any more.
    bool declared = false;
    if (doc.contains("schema") && doc["schema"].is_array())
        for (const auto& m : doc["schema"])
            if (m.contains("fields") && m["fields"].is_array())
                for (const auto& f : m["fields"])
                    if (f.value("key", "") == "slice_has_paint")
                        declared = true;
    if (doc.contains("host") && doc["host"].is_array())
        for (const auto& f : doc["host"])
            if (f.value("key", "") == "slice_has_paint")
                declared = true;
    WARN("slice_has_paint declared by live backend: " << declared);
    if (declared)
        CHECK(pnp_key_is_internal("slice_has_paint"));
}

// ---------------------------------------------------------------------------
// PnpModularFrontendMap ticket 09: append-only live registration, un-memoized
// printer_options(), and preset/carrier migration on module disable/re-enable.
// Appended at the end of the file so earlier capture-once assertions see the
// synthetic schema's original image.
// ---------------------------------------------------------------------------

namespace {

PnpConfigKeyDef make_live_def(const std::string &key, ConfigOptionType type,
                              const std::string &default_value,
                              PnpPresetScope scope = PnpPresetScope::Print,
                              const std::vector<std::string> &enum_values = {})
{
    PnpConfigKeyDef d;
    d.key           = key;
    d.type          = type;
    d.scope         = scope;
    d.default_value = default_value;
    d.label         = key;
    d.category      = "Live Modules";
    d.enum_values   = enum_values;
    return d;
}

} // namespace

TEST_CASE("append-only live registration preserves ordinals, enum pointers, and printer_options", "[pnp][config_keys][live_registry]")
{
    const Registration &reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    const ConfigOptionDef *old_def = print_config_def.get("wave_overhang_line_spacing");
    const ConfigOptionDef *old_enum = print_config_def.get("retract_mode");
    REQUIRE(old_def != nullptr);
    REQUIRE(old_enum != nullptr);
    const size_t        old_ordinal = old_def->serialization_key_ordinal;
    const size_t        old_enum_ordinal = old_enum->serialization_key_ordinal;
    const t_config_enum_values *old_enum_map = old_enum->enum_keys_map;
    REQUIRE(old_ordinal > 0);
    REQUIRE(old_enum_ordinal > 0);
    REQUIRE(old_enum_map != nullptr);
    REQUIRE(old_enum_map->at("firmware") == 1);

    // Force printer_options()'s cache BEFORE appending a printer-scoped key.
    const std::vector<std::string> &printer_before = Preset::printer_options();
    CHECK(std::find(printer_before.begin(), printer_before.end(), "live_registry_printer") == printer_before.end());

    const std::vector<PnpConfigKeyDef> live_defs = {
        make_live_def("live_registry_float", coFloat, "0.25"),
        make_live_def("live_registry_enum", coEnum, "beta", PnpPresetScope::Print, {"alpha", "beta"}),
        make_live_def("live_registry_printer", coFloat, "3.5", PnpPresetScope::Printer),
    };

    const PnpConfigKeySyncResult added = pnp_sync_config_keys(live_defs);
    CHECK(added.added == 3);
    CHECK(added.added_keys.size() == 3);
    CHECK(added.activated_keys.empty());
    CHECK(std::find(added.deactivated_keys.begin(), added.deactivated_keys.end(),
                    "wave_overhang_line_spacing") != added.deactivated_keys.end());

    // Existing keys are never re-typed or re-addressed.
    const size_t appended = pnp_register_config_keys({
        make_live_def("wave_overhang_line_spacing", coInt, "7"),
        make_live_def("retract_mode", coInt, "9"),
    });
    CHECK(appended == 0);

    const ConfigOptionDef *still = print_config_def.get("wave_overhang_line_spacing");
    REQUIRE(still != nullptr);
    CHECK(still == old_def);
    CHECK(still->type == coFloat);
    CHECK(still->serialization_key_ordinal == old_ordinal);
    CHECK(print_config_def.by_serialization_key_ordinal.at(old_ordinal) == old_def);

    const ConfigOptionDef *still_enum = print_config_def.get("retract_mode");
    REQUIRE(still_enum != nullptr);
    CHECK(still_enum == old_enum);
    CHECK(still_enum->type == coEnum);
    CHECK(still_enum->serialization_key_ordinal == old_enum_ordinal);
    CHECK(still_enum->enum_keys_map == old_enum_map);
    CHECK(still_enum->enum_keys_map->at("gcode") == 0);
    CHECK(still_enum->enum_keys_map->at("firmware") == 1);

    // New keys get fresh ordinals and live enum maps.
    const ConfigOptionDef *fresh = print_config_def.get("live_registry_float");
    const ConfigOptionDef *fresh_enum = print_config_def.get("live_registry_enum");
    const ConfigOptionDef *fresh_printer = print_config_def.get("live_registry_printer");
    REQUIRE(fresh != nullptr);
    REQUIRE(fresh_enum != nullptr);
    REQUIRE(fresh_printer != nullptr);
    CHECK(fresh->serialization_key_ordinal > old_ordinal);
    CHECK(fresh->serialization_key_ordinal > old_enum_ordinal);
    CHECK(print_config_def.by_serialization_key_ordinal.at(fresh->serialization_key_ordinal) == fresh);
    REQUIRE(fresh_enum->enum_keys_map != nullptr);
    CHECK(fresh_enum->enum_keys_map != old_enum_map);
    CHECK(fresh_enum->enum_keys_map->at("alpha") == 0);
    CHECK(fresh_enum->enum_keys_map->at("beta") == 1);

    // Preset::printer_options() sees newly appended printer keys immediately.
    const std::vector<std::string> &printer_after = Preset::printer_options();
    CHECK(std::find(printer_after.begin(), printer_after.end(), "live_registry_printer") != printer_after.end());
    CHECK(std::find(Preset::print_options().begin(), Preset::print_options().end(), "live_registry_float") != Preset::print_options().end());
    CHECK(std::find(Preset::print_options().begin(), Preset::print_options().end(), "live_registry_printer") == Preset::print_options().end());

    // Page groups show active keys only and hide deactivated keys.
    const std::vector<PnpPageGroup> groups = pnp_page_groups();
    auto page_has = [&groups](const std::string &key) {
        for (const PnpPageGroup &g : groups)
            if (std::find(g.keys.begin(), g.keys.end(), key) != g.keys.end())
                return true;
        return false;
    };
    // The earlier register call above re-activated wave_overhang_line_spacing
    // (it is registered), but the live keys are active and printer key hidden.
    CHECK(page_has("live_registry_float"));
    CHECK(page_has("live_registry_enum"));
    CHECK_FALSE(page_has("live_registry_printer"));

    // Disable: deactivate the live keys; def slots/ordinals stay alive.
    const PnpConfigKeySyncResult off = pnp_sync_config_keys({});
    CHECK(off.added == 0);
    CHECK(std::find(off.deactivated_keys.begin(), off.deactivated_keys.end(), "live_registry_float") != off.deactivated_keys.end());
    CHECK(std::find(off.deactivated_keys.begin(), off.deactivated_keys.end(), "live_registry_enum") != off.deactivated_keys.end());
    CHECK(pnp_active_config_keys().empty());
    CHECK(pnp_page_groups().empty());

    const ConfigOptionDef *kept = print_config_def.get("live_registry_float");
    REQUIRE(kept != nullptr);
    CHECK(kept->serialization_key_ordinal > old_ordinal);
    CHECK(print_config_def.get("live_registry_enum") != nullptr);
    CHECK(print_config_def.get("live_registry_enum")->enum_keys_map != nullptr);

    // Re-enable: re-activated without adding/re-typing; same def pointers.
    const PnpConfigKeySyncResult on = pnp_sync_config_keys(live_defs);
    CHECK(on.added == 0);
    CHECK(on.added_keys.empty());
    CHECK(std::find(on.activated_keys.begin(), on.activated_keys.end(), "live_registry_float") != on.activated_keys.end());
    CHECK(std::find(on.activated_keys.begin(), on.activated_keys.end(), "live_registry_enum") != on.activated_keys.end());
    CHECK(pnp_config_key_is_active("live_registry_float"));
    CHECK(print_config_def.get("live_registry_float") == kept);

    // Leave the synthetic schema's keys active for the other test cases.
    std::vector<PnpConfigKeyDef> restore_defs = live_defs;
    restore_defs.insert(restore_defs.end(), reg.defs.begin(), reg.defs.end());
    const PnpConfigKeySyncResult restore = pnp_sync_config_keys(restore_defs);
    CHECK(restore.added == 0);
    CHECK(pnp_config_key_is_active("wave_overhang_line_spacing"));
    CHECK(pnp_config_key_is_active("live_registry_float"));

    const std::vector<PnpPageGroup> groups_after = pnp_page_groups();
    bool has_live_float = false;
    for (const PnpPageGroup &g : groups_after)
        has_live_float |= std::find(g.keys.begin(), g.keys.end(), "live_registry_float") != g.keys.end();
    CHECK(has_live_float);
}

TEST_CASE("preset carrier migration restores user values losslessly across disable/re-enable", "[pnp][config_keys][live_registry]")
{
    const Registration &reg = registered_once();

    // Construct live collections before the new module keys appear, mirroring
    // a long-running session where a plugin is installed mid-stream.
    PresetCollection prints(Preset::TYPE_PRINT, Preset::print_options(),
                            static_cast<const PrintRegionConfig &>(FullPrintConfig::defaults()));

    const std::vector<PnpConfigKeyDef> defs = {
        make_live_def("live_carrier_amount", coFloat, "0.5"),
        make_live_def("live_carrier_mode", coEnum, "alpha", PnpPresetScope::Print, {"alpha", "beta"}),
    };

    const PnpConfigKeySyncResult on1 = pnp_sync_config_keys(defs);
    REQUIRE(on1.added == 2);

    // Backfill newly registered keys into the existing live presets.
    const PnpPresetMigrationResult backfill = pnp_backfill_preset_collection(prints, on1.added_keys);
    CHECK(backfill.hydrated > 0);
    CHECK(prints.default_preset().config.has("live_carrier_amount"));
    CHECK(prints.get_edited_preset().config.has("live_carrier_mode"));
    CHECK(prints.get_edited_preset().config.opt_float("live_carrier_amount") == 0.5);

    // User edits on both the working edited copy and a stored preset.
    prints.get_edited_preset().config.option("live_carrier_amount", true)->deserialize("1.75");
    prints.get_edited_preset().config.option("live_carrier_mode", true)->deserialize("beta");
    prints.default_preset().config.option("live_carrier_amount", true)->deserialize("2.5");

    // Disable/uninstall: keys deactivate, values snapshot into the carriers and
    // the live options are hidden from configs.
    const PnpConfigKeySyncResult off = pnp_sync_config_keys({});
    CHECK(std::find(off.deactivated_keys.begin(), off.deactivated_keys.end(), "live_carrier_amount") != off.deactivated_keys.end());
    CHECK(std::find(off.deactivated_keys.begin(), off.deactivated_keys.end(), "live_carrier_mode") != off.deactivated_keys.end());
    CHECK_FALSE(pnp_config_key_is_active("live_carrier_amount"));

    pnp_snapshot_preset_collection(prints, off.deactivated_keys);

    REQUIRE(prints.get_edited_preset().pnp_unknown_config.count("live_carrier_amount") == 1);
    CHECK(prints.get_edited_preset().pnp_unknown_config.count("live_carrier_mode") == 1);
    // The stored fragment is the same JSON-string form save_to_json emits.
    const nlohmann::json frag = nlohmann::json::parse(prints.get_edited_preset().pnp_unknown_config.at("live_carrier_amount"));
    REQUIRE(frag.is_string());
    CHECK(frag.get<std::string>() == "1.75");
    CHECK_FALSE(prints.get_edited_preset().config.has("live_carrier_amount"));
    CHECK_FALSE(prints.get_edited_preset().config.has("live_carrier_mode"));

    REQUIRE(prints.default_preset().pnp_unknown_config.count("live_carrier_amount") == 1);
    CHECK(nlohmann::json::parse(prints.default_preset().pnp_unknown_config.at("live_carrier_amount")).get<std::string>() == "2.5");
    CHECK_FALSE(prints.default_preset().config.has("live_carrier_amount"));

    // Re-enable: append-only sync re-activates the existing defs, backfill
    // recreates options and migrates carrier entries back losslessly.
    const PnpConfigKeySyncResult on2 = pnp_sync_config_keys(defs);
    CHECK(on2.added == 0);
    CHECK(std::find(on2.activated_keys.begin(), on2.activated_keys.end(), "live_carrier_amount") != on2.activated_keys.end());
    CHECK(std::find(on2.activated_keys.begin(), on2.activated_keys.end(), "live_carrier_mode") != on2.activated_keys.end());

    const PnpPresetMigrationResult restore = pnp_backfill_preset_collection(prints, on2.activated_keys);
    CHECK(restore.hydrated > 0);
    CHECK(restore.migrated >= 2);

    CHECK(prints.get_edited_preset().config.opt_float("live_carrier_amount") == 1.75);
    CHECK(prints.get_edited_preset().config.opt_serialize("live_carrier_mode") == "beta");
    CHECK(prints.get_edited_preset().pnp_unknown_config.empty());

    CHECK(prints.default_preset().config.opt_float("live_carrier_amount") == 2.5);
    CHECK(prints.default_preset().pnp_unknown_config.empty());

    // Arbitrary config/carrier helper (project sidecar path).
    DynamicPrintConfig project_cfg;
    ConfigBase::t_unknown_config_values project_carrier;
    project_carrier["live_carrier_amount"] = "\"0.75\"";
    CHECK(pnp_backfill_config_key("live_carrier_amount", project_cfg, project_carrier));
    CHECK(project_cfg.opt_float("live_carrier_amount") == 0.75);
    CHECK(project_carrier.empty());
    CHECK(pnp_snapshot_config_key("live_carrier_amount", project_cfg, project_carrier));
    CHECK_FALSE(project_cfg.has("live_carrier_amount"));
    CHECK(project_carrier.count("live_carrier_amount") == 1);

    // Leave the synthetic schema's keys active for the other test cases.
    std::vector<PnpConfigKeyDef> restore_defs = defs;
    restore_defs.insert(restore_defs.end(), reg.defs.begin(), reg.defs.end());
    const PnpConfigKeySyncResult restore_sync = pnp_sync_config_keys(restore_defs);
    CHECK(restore_sync.added == 0);
    CHECK(pnp_config_key_is_active("wave_overhang_line_spacing"));
    CHECK(pnp_config_key_is_active("live_carrier_amount"));
}

// ---------------------------------------------------------------------------
// PnpModularFrontendMap ticket 10: schema placement, value labels, internal,
// visible_if, override granularity, multi-scope pages.
// ---------------------------------------------------------------------------

TEST_CASE("parse_schema carries ticket 10 schema metadata onto key defs", "[pnp][config_keys][ticket10]")
{
    const nlohmann::json doc = nlohmann::json::parse(R"JSON({
      "schema_version": "1.6.0",
      "schema": [
        {"module": "com.example.meta-module", "fields": [
          {"key": "meta_placed", "type": "float", "default": "1", "display": "Placed",
           "group": "Meta Group", "scope": "print",
           "ui_placement": {"tab": "Quality", "section": "S", "group": "G", "order": 7}},
          {"key": "meta_internal", "type": "bool", "default": "false",
           "display": "Host flag", "group": "Meta", "scope": "print", "internal": true},
          {"key": "meta_enum", "type": "enum", "default": "a", "values": ["a", "b"],
           "display": "Meta enum", "group": "Meta", "scope": "print",
           "value_labels": {"a": "Alpha label", "b": "Beta label"}},
          {"key": "meta_visible", "type": "int", "default": "0", "display": "Visible",
           "group": "Meta", "scope": "print",
           "visible_if": {"all": [{"key": "meta_enum", "eq": "b"},
                                  {"key": "enable_support", "truthy": true}]}},
          {"key": "meta_obj", "type": "float", "default": "0", "display": "Obj",
           "group": "Meta", "scope": "print",
           "overridable_per_object": true, "overridable_per_region": false,
           "overridable_per_layer": true},
          {"key": "meta_denied", "type": "float", "default": "0", "display": "Denied",
           "group": "Meta", "scope": "print", "denied_scopes": ["object", "layer_range"]},
          {"key": "meta_region_derived", "type": "float", "default": "0", "display": "Region",
           "group": "Meta", "scope": "print", "denied_scopes": ["layer_range"]}
        ]}
      ],
      "host": [
        {"key": "meta_filament", "type": "float", "default": "0", "scope": "filament",
         "ui_placement": {"tab": "filament", "order": 2}},
        {"key": "meta_printer", "type": "float", "default": "0", "scope": "printer",
         "ui_placement": {"tab": "printer", "order": 3}}
      ]
    })JSON");

    const auto defs = PnpConfigKeys::parse_schema(doc, [](const std::string&) { return false; });
    const auto get = [&defs](const std::string& key) -> const PnpConfigKeyDef* {
        for (const auto& d : defs)
            if (d.key == key)
                return &d;
        return nullptr;
    };

    const PnpConfigKeyDef* placed = get("meta_placed");
    REQUIRE(placed != nullptr);
    CHECK(placed->module == "com.example.meta-module");
    CHECK(placed->module_label == "com.example.meta-module"); // no modules[] -> id fallback
    CHECK(placed->ui_placement.present);
    CHECK(placed->ui_placement.tab == "Quality");
    CHECK(placed->ui_placement.section == "S");
    CHECK(placed->ui_placement.group == "G");
    CHECK(placed->ui_placement.order == 7);

    const PnpConfigKeyDef* internal = get("meta_internal");
    REQUIRE(internal != nullptr);
    CHECK(internal->internal);

    const PnpConfigKeyDef* en = get("meta_enum");
    REQUIRE(en != nullptr);
    CHECK(en->value_labels.at("a") == "Alpha label");
    CHECK(en->value_labels.at("b") == "Beta label");

    const PnpConfigKeyDef* vis = get("meta_visible");
    REQUIRE(vis != nullptr);
    CHECK(vis->has_visible_if);
    CHECK(vis->visible_if_json.find("enable_support") != std::string::npos);

    const PnpConfigKeyDef* obj = get("meta_obj");
    REQUIRE(obj != nullptr);
    CHECK(obj->overridable_per_object);
    CHECK_FALSE(obj->overridable_per_region);
    CHECK(obj->overridable_per_layer);

    const PnpConfigKeyDef* denied = get("meta_denied");
    REQUIRE(denied != nullptr);
    CHECK_FALSE(denied->overridable_per_object);
    CHECK_FALSE(denied->overridable_per_region);
    CHECK_FALSE(denied->overridable_per_layer);

    const PnpConfigKeyDef* region = get("meta_region_derived");
    REQUIRE(region != nullptr);
    CHECK(region->overridable_per_object);
    CHECK(region->overridable_per_region);
    CHECK_FALSE(region->overridable_per_layer);

    const PnpConfigKeyDef* filament = get("meta_filament");
    REQUIRE(filament != nullptr);
    CHECK(filament->scope == PnpPresetScope::Filament);
    CHECK(filament->ui_placement.tab == "filament");
    const PnpConfigKeyDef* printer = get("meta_printer");
    REQUIRE(printer != nullptr);
    CHECK(printer->scope == PnpPresetScope::Printer);
}

TEST_CASE("schema placement, labels, visible_if and overrides behave live", "[pnp][config_keys][ticket10][live_registry]")
{
    const Registration& reg = registered_once();
    REQUIRE(pnp_config_keys_sealed());

    PnpConfigKeyDef placed_quality  = make_live_def("t10_placed_quality", coFloat, "1.0");
    placed_quality.category = "Module Quality";
    placed_quality.module = "com.example.quality-module";
    placed_quality.ui_placement = {true, "quality", "", "", 5};

    PnpConfigKeyDef placed_quality_late = make_live_def("t10_placed_quality_late", coFloat, "1.0");
    placed_quality_late.category = "Module Quality";
    placed_quality_late.module = "com.example.quality-module";
    placed_quality_late.ui_placement = {true, "Quality", "", "", 1};

    PnpConfigKeyDef bad_tab = make_live_def("t10_bad_tab", coFloat, "1.0");
    bad_tab.ui_placement = {true, "No Such Tab", "", "", 0};

    PnpConfigKeyDef scope_mismatch = make_live_def("t10_scope_mismatch", coFloat, "1.0");
    scope_mismatch.ui_placement = {true, "filament", "", "", 0}; // print key on filament tab -> fallback

    PnpConfigKeyDef internal = make_live_def("t10_internal", coString, "x");
    internal.internal = true;

    PnpConfigKeyDef enum_def = make_live_def("t10_labeled_enum", coEnum, "a", PnpPresetScope::Print, {"a", "b"});
    enum_def.value_labels = {{"a", "Human A"}, {"b", "Human B"}};

    PnpConfigKeyDef driver = make_live_def("t10_driver", coString, "off");
    driver.category = "Conditional";

    PnpConfigKeyDef conditional = make_live_def("t10_conditional", coFloat, "0");
    conditional.category = "Conditional";
    conditional.has_visible_if = true;
    conditional.visible_if_json = R"({"all":[{"key":"t10_driver","eq":"on"},{"key":"enable_support","truthy":true}]})";

    PnpConfigKeyDef obj_key = make_live_def("t10_obj_only", coFloat, "0");
    obj_key.overridable_per_object = true;
    PnpConfigKeyDef region_key = make_live_def("t10_region_only", coFloat, "0");
    region_key.overridable_per_region = true;
    PnpConfigKeyDef layer_key = make_live_def("t10_layer_only", coFloat, "0");
    layer_key.overridable_per_layer = true;
    PnpConfigKeyDef internal_override = make_live_def("t10_internal_override", coFloat, "0");
    internal_override.internal = true;
    internal_override.overridable_per_object = internal_override.overridable_per_region =
        internal_override.overridable_per_layer = true;

    PnpConfigKeyDef filament_key = make_live_def("t10_filament_key", coFloat, "0", PnpPresetScope::Filament);
    filament_key.category = "Filament Module";
    PnpConfigKeyDef printer_placed = make_live_def("t10_printer_placed", coFloat, "0", PnpPresetScope::Printer);
    printer_placed.category = "Printer Module";
    printer_placed.ui_placement = {true, "printer", "", "", 0};

    std::vector<PnpConfigKeyDef> defs = reg.defs;
    for (PnpConfigKeyDef* d : {&placed_quality, &placed_quality_late, &bad_tab, &scope_mismatch,
                               &internal, &enum_def, &driver, &conditional, &obj_key, &region_key,
                               &layer_key, &internal_override, &filament_key, &printer_placed})
        defs.push_back(*d);

    const PnpConfigKeySyncResult sync = pnp_sync_config_keys(defs);
    CHECK(sync.added + sync.activated_keys.size() == 14);

    SECTION("ui_placement.tab places keys on matching native tabs with ordered groups") {
        const auto quality = pnp_placed_groups(PnpPresetScope::Print, PnpNativeTab::Quality);
        REQUIRE(quality.size() == 1);
        CHECK(quality[0].category == "Module Quality");
        REQUIRE(quality[0].keys.size() == 2);
        CHECK(quality[0].keys[0] == "t10_placed_quality_late"); // order 1 before order 5
        CHECK(quality[0].keys[1] == "t10_placed_quality");
        CHECK(pnp_key_native_tab("t10_placed_quality") == PnpNativeTab::Quality);

        // Unknown tab / wrong-scope tab fall back to the scope's PnP Modules page.
        CHECK(pnp_key_native_tab("t10_bad_tab") == PnpNativeTab::None);
        CHECK(pnp_key_native_tab("t10_scope_mismatch") == PnpNativeTab::None);
        auto print_groups = pnp_page_groups(PnpPresetScope::Print);
        auto has_key = [](const std::vector<PnpPageGroup>& gs, const std::string& key) {
            for (const auto& g : gs)
                if (std::find(g.keys.begin(), g.keys.end(), key) != g.keys.end())
                    return true;
            return false;
        };
        CHECK(has_key(print_groups, "t10_bad_tab"));
        CHECK(has_key(print_groups, "t10_scope_mismatch"));
        CHECK_FALSE(has_key(print_groups, "t10_placed_quality"));

        // Scope routing: filament key on filament page; printer placement on printer tab.
        CHECK(has_key(pnp_page_groups(PnpPresetScope::Filament), "t10_filament_key"));
        CHECK(pnp_key_native_tab("t10_printer_placed") == PnpNativeTab::Printer);
        const auto printer_placed = pnp_placed_groups(PnpPresetScope::Printer, PnpNativeTab::Printer);
        REQUIRE(printer_placed.size() == 1);
        CHECK(printer_placed[0].keys == std::vector<std::string>{"t10_printer_placed"});
    }

    SECTION("internal keys never render anywhere") {
        CHECK(pnp_key_is_internal("t10_internal"));
        CHECK(pnp_key_native_tab("t10_internal") == PnpNativeTab::None);
        for (auto scope : {PnpPresetScope::Print, PnpPresetScope::Filament, PnpPresetScope::Printer})
            for (const auto& g : pnp_page_groups(scope))
                CHECK(std::find(g.keys.begin(), g.keys.end(), "t10_internal") == g.keys.end());
    }

    SECTION("value_labels become Orca enum_labels while wire values stay identifiers") {
        const ConfigOptionDef* d = print_config_def.get("t10_labeled_enum");
        REQUIRE(d != nullptr);
        CHECK(d->enum_values == std::vector<std::string>{"a", "b"});
        CHECK(d->enum_labels == std::vector<std::string>{"Human A", "Human B"});
    }

    SECTION("visible_if evaluates against live config values and unknown predicates stay visible") {
        DynamicPrintConfig cfg;
        ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
        cfg.set_deserialize("t10_driver", "on", ctx);
        cfg.set_deserialize("enable_support", "1", ctx);
        CHECK(pnp_key_visible_in_config("t10_conditional", cfg));

        cfg.set_deserialize("t10_driver", "off", ctx);
        CHECK_FALSE(pnp_key_visible_in_config("t10_conditional", cfg));

        cfg.set_deserialize("t10_driver", "on", ctx);
        cfg.set_deserialize("enable_support", "0", ctx);
        CHECK_FALSE(pnp_key_visible_in_config("t10_conditional", cfg));

        CHECK(pnp_key_visible_in_config("t10_placed_quality", cfg)); // no predicate
    }

    SECTION("override granularity derive from metadata and gate dynamic override keys") {
        CHECK(pnp_key_overridable("t10_obj_only", PnpOverrideScope::Object));
        CHECK_FALSE(pnp_key_overridable("t10_obj_only", PnpOverrideScope::Region));
        CHECK_FALSE(pnp_key_overridable("t10_obj_only", PnpOverrideScope::Layer));

        CHECK(pnp_key_overridable("t10_region_only", PnpOverrideScope::Region));
        CHECK_FALSE(pnp_key_overridable("t10_region_only", PnpOverrideScope::Object));
        CHECK(pnp_key_overridable("t10_layer_only", PnpOverrideScope::Layer));
        CHECK_FALSE(pnp_key_overridable("t10_layer_only", PnpOverrideScope::Region));

        // Internal keys are never offered for override.
        CHECK_FALSE(pnp_key_overridable("t10_internal_override", PnpOverrideScope::Object));
        CHECK_FALSE(pnp_key_overridable("t10_internal_override", PnpOverrideScope::Region));
        CHECK_FALSE(pnp_key_overridable("t10_internal_override", PnpOverrideScope::Layer));

        const auto obj_keys = pnp_overridable_keys(true, false, false);
        const auto reg_keys = pnp_overridable_keys(false, true, false);
        const auto lay_keys = pnp_overridable_keys(false, false, true);
        CHECK(std::find(obj_keys.begin(), obj_keys.end(), "t10_obj_only") != obj_keys.end());
        CHECK(std::find(obj_keys.begin(), obj_keys.end(), "t10_region_only") == obj_keys.end());
        CHECK(std::find(reg_keys.begin(), reg_keys.end(), "t10_region_only") != reg_keys.end());
        CHECK(std::find(lay_keys.begin(), lay_keys.end(), "t10_layer_only") != lay_keys.end());
        CHECK(std::find(obj_keys.begin(), obj_keys.end(), "t10_internal_override") == obj_keys.end());
        CHECK(std::find(obj_keys.begin(), obj_keys.end(), "t10_placed_quality") == obj_keys.end());
    }

    // Restore synthetic schema keys for other test cases (ticket 10 keys deactivate).
    const PnpConfigKeySyncResult restore = pnp_sync_config_keys(reg.defs);
    CHECK(restore.added == 0);
    CHECK(pnp_config_key_is_active("wave_overhang_line_spacing"));
    CHECK_FALSE(pnp_config_key_is_active("t10_obj_only"));
    CHECK_FALSE(pnp_key_overridable("t10_obj_only", PnpOverrideScope::Object));
}
