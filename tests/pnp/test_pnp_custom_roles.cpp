// PNP fork (PnpModularFrontendMap ticket 12): dynamic custom extrusion-role
// header parsing and slot assignment tests.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <vector>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/GCode/PnpCustomRoles.hpp"

using namespace Slic3r;

namespace {

PnpCustomRoleDef role_def(const std::string& id, const std::string& label, uint8_t r, uint8_t g, uint8_t b,
                          const std::string& owner = "unknown")
{
    PnpCustomRoleDef def;
    def.id = id;
    def.label = label;
    def.rgb = { r, g, b };
    def.owner_module = owner;
    return def;
}

} // namespace

TEST_CASE("custom-role Fallback color matches the Rust FNV-1a palette", "[pnp][custom_roles]")
{
    REQUIRE(pnp_default_custom_role_color("com.example.dragon") == std::array<uint8_t, 3>{ 42, 161, 152 });
    REQUIRE(pnp_default_custom_role_color("com.example.dragon-infill") == std::array<uint8_t, 3>{ 220, 50, 47 });
    REQUIRE(pnp_default_custom_role_color("infill") == std::array<uint8_t, 3>{ 203, 75, 22 });
}

TEST_CASE("custom-role id encoding escapes only Layer-1 separators", "[pnp][custom_roles]")
{
    REQUIRE(pnp_encode_custom_role_id("com.example.dragon") == "com.example.dragon");
    REQUIRE(pnp_encode_custom_role_id("a%b\nc\rd") == "a%25b%0Ac%0Dd");
    REQUIRE(pnp_decode_custom_role_id("a%25b%0Ac%0Dd") == "a%b\nc\rd");
    // Unknown / truncated escapes are preserved verbatim.
    REQUIRE(pnp_decode_custom_role_id("100%zz") == "100%zz");
}

TEST_CASE("PNP_CUSTOM_ROLES header comment parses declared metadata", "[pnp][custom_roles]")
{
    const std::string line =
        "; PNP_CUSTOM_ROLES [{\"id\":\"com.example.dragon\",\"label\":\"Dragon infill\",\"rgb\":\"#112233\",\"owner_module\":\"com.example\"},"
        "{\"id\":\"com.example.support\",\"label\":\"Support+\",\"rgb\":\"#AABBCC\",\"owner_module\":\"com.example.support\"}]";
    std::vector<PnpCustomRoleDef> roles;
    bool is_role_table = false;
    std::string error;
    REQUIRE(pnp_parse_custom_role_table_comment(line, roles, &is_role_table, &error));
    REQUIRE(is_role_table);
    REQUIRE(error.empty());
    REQUIRE(roles.size() == 2);
    REQUIRE(roles[0].id == "com.example.dragon");
    REQUIRE(roles[0].label == "Dragon infill");
    REQUIRE(roles[0].rgb == std::array<uint8_t, 3>{ 0x11, 0x22, 0x33 });
    REQUIRE(roles[0].owner_module == "com.example");
    REQUIRE(roles[1].rgb == std::array<uint8_t, 3>{ 0xAA, 0xBB, 0xCC });

    std::vector<PnpCustomRoleDef> not_roles;
    is_role_table = false;
    REQUIRE_FALSE(pnp_parse_custom_role_table_comment(";TYPE:Inner wall", not_roles, &is_role_table, &error));
    REQUIRE_FALSE(is_role_table);

    bool bad_table = false;
    REQUIRE_FALSE(pnp_parse_custom_role_table_comment("; PNP_CUSTOM_ROLES [not json", not_roles, &bad_table, &error));
    REQUIRE(bad_table);
    REQUIRE_FALSE(error.empty());
}

TEST_CASE("custom-role registry assigns dynamic slots 20..254", "[pnp][custom_roles]")
{
    PnpCustomRoleRegistry registry;
    const PnpCustomRoleDef* first = registry.declare(role_def("com.example.dragon", "Dragon infill", 0x11, 0x22, 0x33, "com.example"));
    REQUIRE(first != nullptr);
    REQUIRE(first->slot == 20);
    REQUIRE(PNP_CUSTOM_ROLE_FIRST_SLOT == 20);
    REQUIRE(PNP_CUSTOM_ROLE_LAST_SLOT == 254);
    REQUIRE(PNP_CUSTOM_ROLE_SLOT_COUNT == 235);

    // A marker seen before its declaration gets a slot and is upgraded in place.
    const PnpCustomRoleDef* fallback = registry.resolve_encoded("com.example.support");
    REQUIRE(fallback != nullptr);
    REQUIRE(fallback->slot == 21);
    REQUIRE(fallback->label == "com.example.support");
    REQUIRE(fallback->rgb == pnp_default_custom_role_color("com.example.support"));
    REQUIRE(registry.declare(role_def("com.example.support", "Support+", 0xAA, 0xBB, 0xCC, "com.example.support"))->slot == 21);
    REQUIRE(registry.find_by_slot(21)->label == "Support+");
    REQUIRE(registry.find_by_id("com.example.support")->rgb == std::array<uint8_t, 3>{ 0xAA, 0xBB, 0xCC });

    // Percent-encoded `;TYPE:Custom:` ids decode to the declared raw id.
    const PnpCustomRoleDef* encoded = registry.resolve_encoded("com.example%25dragon");
    REQUIRE(encoded != nullptr);
    REQUIRE(encoded->slot == 22);
    REQUIRE(encoded->id == "com.example%dragon");

    // Built-in slots are never handed out.
    for (const PnpCustomRoleDef& role : registry.roles())
        REQUIRE(role.slot >= 20);

    // Capacity caps at 254 (235 custom slots total).
    PnpCustomRoleRegistry full;
    for (int i = 0; i < 235; ++i) {
        const std::string id = "role-" + std::to_string(i);
        REQUIRE(full.resolve_raw(id) != nullptr);
    }
    REQUIRE(full.find_by_slot(254) != nullptr);
    REQUIRE(full.resolve_raw("role-overflow") == nullptr);
    REQUIRE(full.size() == 235);
}

TEST_CASE("GCodeProcessor parses PNP_CUSTOM_ROLES and ;TYPE:Custom:<id>", "[pnp][custom_roles]")
{
    GCodeProcessor processor;
    // pnp G-code consumes the non-BBL compatible tag table (Orca's default is
    // true and expects BBL `; FEATURE:` tags).
    GCodeProcessor::s_IsBBLPrinter = false;
    const std::string gcode =
        "; PNP_CUSTOM_ROLES [{\"id\":\"com.example.dragon\",\"label\":\"Dragon infill\",\"rgb\":\"#112233\",\"owner_module\":\"com.example\"}]\n"
        ";TYPE:Custom:com.example.dragon\n"
        "G1 X10 Y10 E1\n"
        ";TYPE:Custom:com.example.unlisted\n"
        "G1 X20 Y20 E2\n"
        ";TYPE:Inner wall\n"
        "G1 X30 Y30 E3\n";
    processor.process_buffer(gcode);

    const GCodeProcessorResult& result = processor.get_result();
    REQUIRE(result.custom_roles.size() == 2);
    REQUIRE(result.custom_roles[0].id == "com.example.dragon");
    REQUIRE(result.custom_roles[0].label == "Dragon infill");
    REQUIRE(result.custom_roles[0].slot == 20);
    REQUIRE(result.custom_roles[0].rgb == std::array<uint8_t, 3>{ 0x11, 0x22, 0x33 });
    REQUIRE(result.custom_roles[1].id == "com.example.unlisted");
    REQUIRE(result.custom_roles[1].slot == 21);
    REQUIRE(result.custom_roles[1].label == "com.example.unlisted");
    REQUIRE(result.custom_roles[1].rgb == pnp_default_custom_role_color("com.example.unlisted"));

    // Built-in ordinal 1 (erPerimeter) stays untouched and distinct from the
    // dynamic custom slots 20/21.
    REQUIRE(static_cast<uint8_t>(ExtrusionRole::erPerimeter) == 1);
    REQUIRE(is_custom_extrusion_role(static_cast<ExtrusionRole>(20)));
    REQUIRE(is_custom_extrusion_role(static_cast<ExtrusionRole>(21)));
    REQUIRE_FALSE(is_custom_extrusion_role(ExtrusionRole::erMixed));

    std::vector<uint8_t> extrusion_roles;
    for (const auto& move : result.moves)
        if (move.type == EMoveType::Extrude)
            extrusion_roles.push_back(static_cast<uint8_t>(move.extrusion_role));
    REQUIRE(extrusion_roles.size() >= 3);
    REQUIRE(extrusion_roles[0] == 20);
    REQUIRE(extrusion_roles[1] == 21);
    REQUIRE(extrusion_roles[2] == static_cast<uint8_t>(ExtrusionRole::erPerimeter));
}
