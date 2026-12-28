// PNP fork (PnpModularFrontendMap ticket 12): dynamic custom extrusion roles.

#include "PnpCustomRoles.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#include <nlohmann/json.hpp>

namespace Slic3r {

namespace {

constexpr std::array<std::array<uint8_t, 3>, 6> CUSTOM_ROLE_PALETTE {{
    { 220,  50,  47 },
    {  38, 139, 210 },
    { 133, 153,   0 },
    { 203,  75,  22 },
    { 108, 113, 196 },
    {  42, 161, 152 },
}};

std::string trim_copy(const std::string& s)
{
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b])))
        ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
        --e;
    return s.substr(b, e - b);
}

int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

uint8_t clamp_channel(int v)
{
    return static_cast<uint8_t>(std::max(0, std::min(255, v)));
}

} // namespace

std::array<uint8_t, 3> pnp_default_custom_role_color(const std::string& id)
{
    // FNV-1a 64-bit, identical to slicer_gcode::roles::default_custom_role_color.
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (unsigned char byte : id) {
        hash ^= static_cast<uint64_t>(byte);
        hash *= 0x00000100000001b3ULL;
    }
    return CUSTOM_ROLE_PALETTE[static_cast<size_t>(hash) % CUSTOM_ROLE_PALETTE.size()];
}

std::string pnp_encode_custom_role_id(const std::string& id)
{
    std::string out;
    out.reserve(id.size());
    for (char c : id) {
        switch (c) {
        case '%':  out += "%25"; break;
        case '\r': out += "%0D"; break;
        case '\n': out += "%0A"; break;
        default:   out += c;     break;
        }
    }
    return out;
}

std::string pnp_decode_custom_role_id(const std::string& encoded)
{
    std::string out;
    out.reserve(encoded.size());
    for (size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '%' && i + 2 < encoded.size()) {
            const int hi = hex_nibble(encoded[i + 1]);
            const int lo = hex_nibble(encoded[i + 2]);
            if (hi >= 0 && lo >= 0) {
                const int value = (hi << 4) | lo;
                if (value == '%' || value == '\r' || value == '\n') {
                    out += static_cast<char>(value);
                    i += 2;
                    continue;
                }
            }
        }
        out += encoded[i];
    }
    return out;
}

bool pnp_parse_custom_role_rgb(const std::string& text, std::array<uint8_t, 3>& out)
{
    const std::string t = trim_copy(text);
    if (t.size() != 7 || t[0] != '#')
        return false;
    int channels[3] = { 0, 0, 0 };
    for (int i = 0; i < 3; ++i) {
        const int hi = hex_nibble(t[1 + i * 2]);
        const int lo = hex_nibble(t[2 + i * 2]);
        if (hi < 0 || lo < 0)
            return false;
        channels[i] = (hi << 4) | lo;
    }
    out = { static_cast<uint8_t>(channels[0]), static_cast<uint8_t>(channels[1]), static_cast<uint8_t>(channels[2]) };
    return true;
}

bool pnp_parse_custom_roles_json(const std::string& json_text,
                                 std::vector<PnpCustomRoleDef>& out,
                                 std::string* error)
{
    out.clear();
    nlohmann::json root = nlohmann::json::parse(json_text, nullptr, false);
    if (root.is_discarded() || !root.is_array()) {
        if (error != nullptr)
            *error = "custom role table is not a JSON array";
        return false;
    }
    for (const nlohmann::json& node : root) {
        if (!node.is_object())
            continue;
        PnpCustomRoleDef def;
        if (auto it = node.find("id"); it != node.end() && it->is_string())
            def.id = it->get<std::string>();
        if (def.id.empty())
            continue;
        def.label = def.id;
        if (auto it = node.find("label"); it != node.end() && it->is_string() && !it->get<std::string>().empty())
            def.label = it->get<std::string>();
        def.rgb = pnp_default_custom_role_color(def.id);
        if (auto it = node.find("rgb"); it != node.end()) {
            std::array<uint8_t, 3> parsed {};
            bool ok = false;
            if (it->is_string()) {
                ok = pnp_parse_custom_role_rgb(it->get<std::string>(), parsed);
            } else if (it->is_array() && it->size() == 3 && (*it)[0].is_number() && (*it)[1].is_number() && (*it)[2].is_number()) {
                parsed = { clamp_channel((*it)[0].get<int>()),
                           clamp_channel((*it)[1].get<int>()),
                           clamp_channel((*it)[2].get<int>()) };
                ok = true;
            }
            if (ok)
                def.rgb = parsed;
        }
        if (auto it = node.find("owner_module"); it != node.end() && it->is_string() && !it->get<std::string>().empty())
            def.owner_module = it->get<std::string>();
        out.push_back(std::move(def));
    }
    return true;
}

bool pnp_parse_custom_role_table_comment(const std::string& comment,
                                         std::vector<PnpCustomRoleDef>& out,
                                         bool* is_role_table,
                                         std::string* error)
{
    if (is_role_table != nullptr)
        *is_role_table = false;
    std::string text = trim_copy(comment);
    if (!text.empty() && text.front() == ';')
        text = trim_copy(text.substr(1));
    static const char* kPrefix = "PNP_CUSTOM_ROLES";
    if (text.rfind(kPrefix, 0) != 0)
        return false;
    if (text.size() > 16 && !std::isspace(static_cast<unsigned char>(text[16])) && text[16] != '[')
        return false;
    if (is_role_table != nullptr)
        *is_role_table = true;
    std::string payload = trim_copy(text.substr(std::strlen(kPrefix)));
    if (payload.empty()) {
        if (error != nullptr)
            *error = "PNP_CUSTOM_ROLES header has no JSON payload";
        out.clear();
        return false;
    }
    return pnp_parse_custom_roles_json(payload, out, error);
}

void PnpCustomRoleRegistry::reset()
{
    m_roles.clear();
    m_by_id.clear();
    m_next_slot = PNP_CUSTOM_ROLE_FIRST_SLOT;
}

PnpCustomRoleDef* PnpCustomRoleRegistry::find_or_create(const std::string& raw_id)
{
    auto it = m_by_id.find(raw_id);
    if (it != m_by_id.end()) {
        for (PnpCustomRoleDef& role : m_roles)
            if (role.id == raw_id)
                return &role;
    }
    if (m_next_slot > PNP_CUSTOM_ROLE_LAST_SLOT)
        return nullptr;
    PnpCustomRoleDef def;
    def.id = raw_id;
    def.label = raw_id;
    def.rgb = pnp_default_custom_role_color(raw_id);
    def.owner_module = "unknown";
    def.slot = m_next_slot++;
    m_roles.push_back(std::move(def));
    m_by_id[raw_id] = m_roles.back().slot;
    return &m_roles.back();
}

const PnpCustomRoleDef* PnpCustomRoleRegistry::declare(const PnpCustomRoleDef& def)
{
    if (def.id.empty())
        return nullptr;
    if (PnpCustomRoleDef* existing = find_or_create(def.id)) {
        existing->label = def.label.empty() ? def.id : def.label;
        existing->rgb = def.rgb;
        existing->owner_module = def.owner_module.empty() ? "unknown" : def.owner_module;
        return existing;
    }
    return nullptr;
}

const PnpCustomRoleDef* PnpCustomRoleRegistry::resolve_encoded(const std::string& encoded_id)
{
    return resolve_raw(pnp_decode_custom_role_id(encoded_id));
}

const PnpCustomRoleDef* PnpCustomRoleRegistry::resolve_raw(const std::string& raw_id)
{
    if (raw_id.empty())
        return nullptr;
    return find_or_create(raw_id);
}

const PnpCustomRoleDef* PnpCustomRoleRegistry::find_by_id(const std::string& id) const
{
    auto it = m_by_id.find(id);
    if (it == m_by_id.end())
        return nullptr;
    return find_by_slot(it->second);
}

const PnpCustomRoleDef* PnpCustomRoleRegistry::find_by_slot(uint8_t slot) const
{
    for (const PnpCustomRoleDef& role : m_roles)
        if (role.slot == slot)
            return &role;
    return nullptr;
}

} // namespace Slic3r
