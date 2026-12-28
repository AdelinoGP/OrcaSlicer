///|/ Copyright (c) Prusa Research 2023 Enrico Turri @enricoturri1966, Pavel Mikuš @Godrak
///|/
///|/ libvgcode is released under the terms of the AGPLv3 or higher
///|/
#pragma once

// PnpModularFrontendMap ticket 12: dynamic extrusion-role table for libvgcode.
//
// Built-in roles keep their fixed 0..19 slots and default colors. Parts may
// declare custom module roles in dynamic slots 20..254
// (ExtrusionRoleInfo); the table owns their default RGB colors, visibility
// toggles, and legend labels. Kept free of OpenGL so it can be unit-tested
// directly.

#include "../include/Types.hpp"

#include <array>
#include <map>
#include <string>
#include <vector>

namespace libvgcode {

class ExtrusionRoleTable
{
public:
    ExtrusionRoleTable();

    // Drop all custom-role definitions and reset custom slots (colors,
    // visibility) before loading a new G-code document.
    void begin_load();
    // Register/update a custom role declaration in its dynamic slot.
    void define(const ExtrusionRoleInfo& info);
    void define_all(const std::vector<ExtrusionRoleInfo>& infos);

    const ExtrusionRoleInfo* find(EGCodeExtrusionRole role) const;
    bool is_custom(EGCodeExtrusionRole role) const { return find(role) != nullptr; }
    size_t custom_count() const { return m_custom.size(); }

    // Display/legend label for a custom role; empty for built-in/unknown.
    std::string get_name(EGCodeExtrusionRole role) const;

    bool is_valid(EGCodeExtrusionRole role) const;
    bool is_visible(EGCodeExtrusionRole role) const;
    void set_visible(EGCodeExtrusionRole role, bool visible);
    void toggle_visibility(EGCodeExtrusionRole role);

    const Color& get_color(EGCodeExtrusionRole role) const;
    void set_color(EGCodeExtrusionRole role, const Color& color);
    void reset_default_colors();

    static const Color& dummy_color();

private:
    static bool slot_of(EGCodeExtrusionRole role, std::size_t& out);

    std::array<Color, GCODE_EXTRUSION_ROLES_CAPACITY> m_colors;
    std::array<bool, GCODE_EXTRUSION_ROLES_CAPACITY>  m_visible;
    std::map<std::size_t, ExtrusionRoleInfo>          m_custom;
};

} // namespace libvgcode
