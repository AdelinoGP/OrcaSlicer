// PNP fork (PnpModularFrontendMap ticket 12): libvgcode dynamic extrusion role
// table tests (custom slots 20..254, colors, visibility toggle, legend labels).

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>

#include "libvgcode/src/ExtrusionRoleTable.hpp"

using namespace libvgcode;

namespace {

ExtrusionRoleInfo role_info(uint8_t slot, const std::string& id, const std::string& label, Color rgb)
{
    ExtrusionRoleInfo info;
    info.role = static_cast<EGCodeExtrusionRole>(slot);
    info.id = id;
    info.label = label;
    info.rgb = rgb;
    info.owner_module = "com.example";
    return info;
}

} // namespace

TEST_CASE("libvgcode ExtrusionRoleTable keeps built-in roles 0..19 intact", "[pnp][libvgcode]")
{
    ExtrusionRoleTable table;
    REQUIRE(GCODE_EXTRUSION_ROLES_COUNT == 20);
    REQUIRE(GCODE_EXTRUSION_ROLES_CAPACITY == 255);
    REQUIRE(table.get_name(EGCodeExtrusionRole::Perimeter).empty());
    REQUIRE(table.is_visible(EGCodeExtrusionRole::Perimeter));
    // Built-in default colors are unchanged.
    REQUIRE(table.get_color(EGCodeExtrusionRole::Perimeter) == Color{ 255, 230, 77 });
    REQUIRE(table.get_color(EGCodeExtrusionRole::TopSolidInfill) == Color{ 240, 64, 64 });
    REQUIRE(table.get_color(EGCodeExtrusionRole::Mixed) == Color{ 128, 128, 128 });
    REQUIRE(table.custom_count() == 0);
}

TEST_CASE("libvgcode ExtrusionRoleTable stores custom slot metadata and colors", "[pnp][libvgcode]")
{
    ExtrusionRoleTable table;
    table.begin_load();
    table.define(role_info(20, "com.example.dragon", "Dragon infill", { 0x11, 0x22, 0x33 }));
    table.define(role_info(21, "com.example.support", "Support+", { 0xAA, 0xBB, 0xCC }));

    REQUIRE(table.custom_count() == 2);
    REQUIRE(table.is_custom(static_cast<EGCodeExtrusionRole>(20)));
    const ExtrusionRoleInfo* info = table.find(static_cast<EGCodeExtrusionRole>(20));
    REQUIRE(info != nullptr);
    REQUIRE(info->id == "com.example.dragon");
    REQUIRE(table.get_name(static_cast<EGCodeExtrusionRole>(20)) == "Dragon infill");
    REQUIRE(table.get_name(static_cast<EGCodeExtrusionRole>(21)) == "Support+");
    REQUIRE(table.get_color(static_cast<EGCodeExtrusionRole>(20)) == Color{ 0x11, 0x22, 0x33 });
    REQUIRE(table.get_color(static_cast<EGCodeExtrusionRole>(21)) == Color{ 0xAA, 0xBB, 0xCC });

    // Built-in slots remain unaffected.
    REQUIRE(table.get_color(EGCodeExtrusionRole::Perimeter) == Color{ 255, 230, 77 });
    REQUIRE(table.get_name(EGCodeExtrusionRole::Perimeter).empty());

    // Custom slot colors participate in set/reset defaults.
    table.set_color(static_cast<EGCodeExtrusionRole>(20), { 1, 2, 3 });
    REQUIRE(table.get_color(static_cast<EGCodeExtrusionRole>(20)) == Color{ 1, 2, 3 });
    table.reset_default_colors();
    REQUIRE(table.get_color(static_cast<EGCodeExtrusionRole>(20)) == Color{ 0x11, 0x22, 0x33 });
    REQUIRE(table.get_color(EGCodeExtrusionRole::Perimeter) == Color{ 255, 230, 77 });

    // Out-of-range values fall back safely instead of indexing out of bounds.
    const EGCodeExtrusionRole bogus = static_cast<EGCodeExtrusionRole>(255);
    REQUIRE_FALSE(table.is_valid(bogus));
    REQUIRE_FALSE(table.is_visible(bogus));
    REQUIRE_FALSE(table.is_custom(bogus));
    REQUIRE(table.get_color(bogus) == DUMMY_COLOR);
    table.toggle_visibility(bogus);
    REQUIRE_FALSE(table.is_visible(bogus));
}

TEST_CASE("libvgcode ExtrusionRoleTable visibility toggles custom slots independently", "[pnp][libvgcode]")
{
    ExtrusionRoleTable table;
    table.begin_load();
    table.define(role_info(20, "com.example.dragon", "Dragon infill", { 1, 2, 3 }));
    table.define(role_info(21, "com.example.support", "Support+", { 4, 5, 6 }));

    REQUIRE(table.is_visible(static_cast<EGCodeExtrusionRole>(20)));
    REQUIRE(table.is_visible(static_cast<EGCodeExtrusionRole>(21)));
    table.toggle_visibility(static_cast<EGCodeExtrusionRole>(20));
    REQUIRE_FALSE(table.is_visible(static_cast<EGCodeExtrusionRole>(20)));
    REQUIRE(table.is_visible(static_cast<EGCodeExtrusionRole>(21)));
    REQUIRE(table.is_visible(EGCodeExtrusionRole::Perimeter));
    table.set_visible(static_cast<EGCodeExtrusionRole>(20), true);
    REQUIRE(table.is_visible(static_cast<EGCodeExtrusionRole>(20)));

    // A new load clears custom metadata but leaves built-in colors alone.
    table.begin_load();
    REQUIRE(table.custom_count() == 0);
    REQUIRE_FALSE(table.is_custom(static_cast<EGCodeExtrusionRole>(20)));
    REQUIRE(table.get_color(EGCodeExtrusionRole::Perimeter) == Color{ 255, 230, 77 });
}
