///|/ Copyright (c) Prusa Research 2023 Enrico Turri @enricoturri1966, Pavel Mikuš @Godrak
///|/
///|/ libvgcode is released under the terms of the AGPLv3 or higher
///|/
#include "ExtrusionRoleTable.hpp"

#include <algorithm>

namespace libvgcode {

namespace {

constexpr std::array<Color, GCODE_EXTRUSION_ROLES_COUNT> DEFAULT_BUILTIN_COLORS{ {
    { 230, 179, 179 }, // None
    { 255, 230,  77 }, // Perimeter
    { 255, 125,  56 }, // ExternalPerimeter
    {  31,  31, 255 }, // OverhangPerimeter
    { 176,  48,  41 }, // InternalInfill
    { 150,  84, 204 }, // SolidInfill
    { 240,  64,  64 }, // TopSolidInfill
    { 255, 140, 105 }, // Ironing
    {  77, 128, 186 }, // BridgeInfill
    { 255, 255, 255 }, // GapFill
    {   0, 135, 110 }, // Skirt
    {   0, 255,   0 }, // SupportMaterial
    {   0, 128,   0 }, // SupportMaterialInterface
    { 179, 227, 171 }, // WipeTower
    {  94, 209, 148 }, // Custom
    // ORCA
    { 102,  92, 199 }, // BottomSurface
    {  77, 128, 186 }, // InternalBridgeInfill
    {   0,  59, 110 }, // Brim
    {   0,  64,   0 }, // SupportTransition
    { 128, 128, 128 }, // Mixed
} };

} // namespace

const Color& ExtrusionRoleTable::dummy_color()
{
    return DUMMY_COLOR;
}

ExtrusionRoleTable::ExtrusionRoleTable()
{
    reset_default_colors();
    m_visible.fill(true);
}

bool ExtrusionRoleTable::slot_of(EGCodeExtrusionRole role, std::size_t& out)
{
    const std::size_t value = static_cast<std::size_t>(role);
    if (value >= GCODE_EXTRUSION_ROLES_CAPACITY)
        return false;
    out = value;
    return true;
}

bool ExtrusionRoleTable::is_valid(EGCodeExtrusionRole role) const
{
    std::size_t slot = 0;
    return slot_of(role, slot);
}

void ExtrusionRoleTable::begin_load()
{
    m_custom.clear();
    for (std::size_t slot = GCODE_EXTRUSION_ROLES_FIRST_CUSTOM; slot < GCODE_EXTRUSION_ROLES_CAPACITY; ++slot)
        m_colors[slot] = DUMMY_COLOR;
}

void ExtrusionRoleTable::define(const ExtrusionRoleInfo& info)
{
    std::size_t slot = 0;
    if (!slot_of(info.role, slot) || slot < GCODE_EXTRUSION_ROLES_FIRST_CUSTOM)
        return;
    m_colors[slot] = info.rgb;
    ExtrusionRoleInfo copy = info;
    m_custom[slot] = std::move(copy);
}

void ExtrusionRoleTable::define_all(const std::vector<ExtrusionRoleInfo>& infos)
{
    for (const ExtrusionRoleInfo& info : infos)
        define(info);
}

const ExtrusionRoleInfo* ExtrusionRoleTable::find(EGCodeExtrusionRole role) const
{
    std::size_t slot = 0;
    if (!slot_of(role, slot))
        return nullptr;
    const auto it = m_custom.find(slot);
    return (it == m_custom.end()) ? nullptr : &it->second;
}

std::string ExtrusionRoleTable::get_name(EGCodeExtrusionRole role) const
{
    const ExtrusionRoleInfo* info = find(role);
    if (info == nullptr)
        return std::string();
    if (!info->label.empty())
        return info->label;
    return info->id;
}

bool ExtrusionRoleTable::is_visible(EGCodeExtrusionRole role) const
{
    std::size_t slot = 0;
    return slot_of(role, slot) ? m_visible[slot] : false;
}

void ExtrusionRoleTable::set_visible(EGCodeExtrusionRole role, bool visible)
{
    std::size_t slot = 0;
    if (slot_of(role, slot))
        m_visible[slot] = visible;
}

void ExtrusionRoleTable::toggle_visibility(EGCodeExtrusionRole role)
{
    std::size_t slot = 0;
    if (slot_of(role, slot))
        m_visible[slot] = !m_visible[slot];
}

const Color& ExtrusionRoleTable::get_color(EGCodeExtrusionRole role) const
{
    std::size_t slot = 0;
    return slot_of(role, slot) ? m_colors[slot] : DUMMY_COLOR;
}

void ExtrusionRoleTable::set_color(EGCodeExtrusionRole role, const Color& color)
{
    std::size_t slot = 0;
    if (slot_of(role, slot))
        m_colors[slot] = color;
}

void ExtrusionRoleTable::reset_default_colors()
{
    for (std::size_t slot = 0; slot < GCODE_EXTRUSION_ROLES_COUNT; ++slot)
        m_colors[slot] = DEFAULT_BUILTIN_COLORS[slot];
    for (std::size_t slot = GCODE_EXTRUSION_ROLES_COUNT; slot < GCODE_EXTRUSION_ROLES_CAPACITY; ++slot)
        m_colors[slot] = DUMMY_COLOR;
    for (const auto& [slot, info] : m_custom) {
        if (slot < GCODE_EXTRUSION_ROLES_CAPACITY)
            m_colors[slot] = info.rgb;
    }
}

} // namespace libvgcode
