// PNP fork (PnpModularFrontendMap ticket 12): dynamic custom extrusion roles.
//
// Layer 1 G-code keeps `;TYPE:Custom:<id>` markers and declares their display
// metadata in a `; PNP_CUSTOM_ROLES <json>` header table (see
// pinch_n_print_cli/crates/slicer-gcode/src/roles.rs). Built-in Orca roles
// keep their fixed 0..19 ordinals; custom roles are assigned dynamic slots in
// 20..254 so the uint8_t ExtrusionRole value continues to travel unchanged
// through GCodeProcessorResult and libvgcode.
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Slic3r {

static constexpr uint8_t PNP_CUSTOM_ROLE_FIRST_SLOT = 20;
static constexpr uint8_t PNP_CUSTOM_ROLE_LAST_SLOT  = 254;
static constexpr size_t  PNP_CUSTOM_ROLE_SLOT_COUNT = PNP_CUSTOM_ROLE_LAST_SLOT - PNP_CUSTOM_ROLE_FIRST_SLOT + 1;

struct PnpCustomRoleDef
{
    std::string                id;
    std::string                label;
    std::array<uint8_t, 3>     rgb { 128, 128, 128 };
    std::string                owner_module { "unknown" };
    uint8_t                    slot { 0 };
};

// Stable fallback color matching Rust's `default_custom_role_color` (FNV-1a
// over the role ID). Used when a `;TYPE:Custom:<id>` appears without a header
// declaration or the declaration has no parsable `#RRGGBB` value.
std::array<uint8_t, 3> pnp_default_custom_role_color(const std::string& id);

// Layer-1 single-line escaping for `;TYPE:Custom:<id>` (percent, CR, LF).
std::string pnp_encode_custom_role_id(const std::string& id);
std::string pnp_decode_custom_role_id(const std::string& encoded);

// Parse a `#RRGGBB` color.
bool pnp_parse_custom_role_rgb(const std::string& text, std::array<uint8_t, 3>& out);

// Parse a JSON array of `{ id, label, rgb, owner_module }` objects (the body
// of the `; PNP_CUSTOM_ROLES` header comment or preview-ir `custom_roles`).
bool pnp_parse_custom_roles_json(const std::string& json_text,
                                 std::vector<PnpCustomRoleDef>& out,
                                 std::string* error = nullptr);

// Parse the full comment (with or without the leading ';' / spaces) and
// return false when it is not a PNP_CUSTOM_ROLES comment. `is_role_table`
// distinguishes "not this comment" from "this comment but malformed JSON".
bool pnp_parse_custom_role_table_comment(const std::string& comment,
                                         std::vector<PnpCustomRoleDef>& out,
                                         bool* is_role_table = nullptr,
                                         std::string* error = nullptr);

// Assigns slots 20..254 to custom role IDs. Declared roles are registered in
// header order; a `;TYPE:Custom:<id>` marker seen before the declaration (or
// without one) creates a deterministic fallback entry whose metadata is
// upgraded in place when a declaration arrives.
class PnpCustomRoleRegistry
{
public:
    void reset();

    // Register/update a declared role. If the id already exists (fallback or
    // duplicate declaration) its slot is preserved and metadata updated.
    const PnpCustomRoleDef* declare(const PnpCustomRoleDef& def);

    // Resolve a Layer-1 encoded custom role ID (as it appears after
    // `;TYPE:Custom:`), allocating a fallback slot on first sight.
    const PnpCustomRoleDef* resolve_encoded(const std::string& encoded_id);
    const PnpCustomRoleDef* resolve_raw(const std::string& raw_id);

    const PnpCustomRoleDef* find_by_id(const std::string& id) const;
    const PnpCustomRoleDef* find_by_slot(uint8_t slot) const;
    const std::vector<PnpCustomRoleDef>& roles() const { return m_roles; }
    bool empty() const { return m_roles.empty(); }
    size_t size() const { return m_roles.size(); }

    static bool is_custom_slot(uint8_t slot)
    {
        return slot >= PNP_CUSTOM_ROLE_FIRST_SLOT && slot <= PNP_CUSTOM_ROLE_LAST_SLOT;
    }

private:
    PnpCustomRoleDef* find_or_create(const std::string& raw_id);

    std::vector<PnpCustomRoleDef> m_roles; // ordered by slot
    std::map<std::string, uint8_t> m_by_id;
    uint8_t m_next_slot { PNP_CUSTOM_ROLE_FIRST_SLOT };
};

} // namespace Slic3r
