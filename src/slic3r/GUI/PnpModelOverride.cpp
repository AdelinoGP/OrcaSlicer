// PNP fork (PnpModularFrontendMap ticket 10): per-object / modifier / layer
// override translation and 3MF XML rewrite. See PnpModelOverride.hpp.

#include "PnpModelOverride.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <set>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>

#include <miniz.h>

#include <nlohmann/json.hpp>

#include "PnpConfigTranslator.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"

namespace Slic3r { namespace GUI {

namespace {

using json = nlohmann::json;

bool is_special_metadata_key(const std::string& key)
{
    if (key == "name" || key == "matrix" || key == "module" || key == "extruder" ||
        key == "subtype" || key == "volume_type" || key == "imported_parts_hidden")
        return true;
    return key.rfind("source_", 0) == 0;
}

std::string json_to_config_text(const json& value)
{
    if (value.is_string())
        return value.get<std::string>();
    if (value.is_boolean())
        return value.get<bool>() ? "1" : "0";
    if (value.is_number()) {
        if (value.is_number_integer())
            return value.dump();
        const double d = value.get<double>();
        if (std::isfinite(d) && std::floor(d) == d && std::fabs(d) < 1e15)
            return std::to_string(static_cast<long long>(d));
        return value.dump();
    }
    if (value.is_array()) {
        bool all_strings = true;
        for (const json& item : value)
            if (! item.is_string()) {
                all_strings = false;
                break;
            }
        if (all_strings) {
            std::vector<std::string> strs;
            strs.reserve(value.size());
            for (const json& item : value)
                strs.push_back(item.get<std::string>());
            return escape_strings_cstyle(strs);
        }
        std::string out;
        for (size_t i = 0; i < value.size(); ++ i) {
            if (i != 0)
                out.push_back(',');
            out += json_to_config_text(value[i]);
        }
        return out;
    }
    if (value.is_object())
        return value.dump();
    return {};
}

std::string xml_decode(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '&') {
            const size_t semi = text.find(';', i + 1);
            if (semi != std::string::npos) {
                const std::string entity = text.substr(i + 1, semi - i - 1);
                if (entity == "amp")       { out.push_back('&'); i = semi + 1; continue; }
                if (entity == "lt")        { out.push_back('<'); i = semi + 1; continue; }
                if (entity == "gt")        { out.push_back('>'); i = semi + 1; continue; }
                if (entity == "quot")      { out.push_back('"'); i = semi + 1; continue; }
                if (entity == "apos")      { out.push_back('\''); i = semi + 1; continue; }
                if (entity.size() > 1 && entity[0] == '#') {
                    try {
                        const unsigned long code = entity[1] == 'x' || entity[1] == 'X'
                            ? std::stoul(entity.substr(2), nullptr, 16)
                            : std::stoul(entity.substr(1));
                        if (code < 128) {
                            out.push_back(static_cast<char>(code));
                            i = semi + 1;
                            continue;
                        }
                    } catch (...) {}
                }
            }
        }
        out.push_back(text[i]);
        ++ i;
    }
    return out;
}

std::string xml_encode(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

struct XmlAttrValue
{
    std::string name;
    std::string value;
};

// Parse attributes out of a single start tag's interior (without < > /).
std::vector<XmlAttrValue> parse_tag_attributes(const std::string& interior)
{
    std::vector<XmlAttrValue> attrs;
    size_t i = 0;
    // Skip tag name.
    while (i < interior.size() && ! std::isspace(static_cast<unsigned char>(interior[i])))
        ++ i;
    while (i < interior.size()) {
        while (i < interior.size() && std::isspace(static_cast<unsigned char>(interior[i])))
            ++ i;
        if (i >= interior.size())
            break;
        if (interior[i] == '/') {
            ++ i;
            continue;
        }
        const size_t name_start = i;
        while (i < interior.size() && ! std::isspace(static_cast<unsigned char>(interior[i])) &&
               interior[i] != '=' && interior[i] != '/')
            ++ i;
        const std::string name = interior.substr(name_start, i - name_start);
        while (i < interior.size() && std::isspace(static_cast<unsigned char>(interior[i])))
            ++ i;
        if (i >= interior.size() || interior[i] != '=') {
            if (! name.empty())
                attrs.push_back({name, {}});
            continue;
        }
        ++ i; // '='
        while (i < interior.size() && std::isspace(static_cast<unsigned char>(interior[i])))
            ++ i;
        if (i >= interior.size())
            break;
        const char quote = interior[i];
        if (quote != '"' && quote != '\'') {
            const size_t value_start = i;
            while (i < interior.size() && ! std::isspace(static_cast<unsigned char>(interior[i])))
                ++ i;
            attrs.push_back({name, xml_decode(interior.substr(value_start, i - value_start))});
            continue;
        }
        ++ i;
        const size_t value_start = i;
        while (i < interior.size() && interior[i] != quote)
            ++ i;
        attrs.push_back({name, xml_decode(interior.substr(value_start, i - value_start))});
        if (i < interior.size())
            ++ i; // closing quote
    }
    return attrs;
}

std::string attr_value(const std::vector<XmlAttrValue>& attrs, const char* name)
{
    for (const auto& attr : attrs)
        if (attr.name == name)
            return attr.value;
    return {};
}

struct XmlTag
{
    enum class Kind { Start, End, SelfClosing, Special };
    Kind        kind;
    std::string name;
    size_t      start; // index of '<'
    size_t      end;   // index just past '>'
    std::string interior; // between < and >
};

XmlTag classify_tag(const std::string& xml, size_t open, size_t close)
{
    XmlTag tag;
    tag.start = open;
    tag.end   = close + 1;
    tag.interior = xml.substr(open + 1, close - open - 1);
    if (tag.interior.empty()) {
        tag.kind = XmlTag::Kind::Special;
        return tag;
    }
    if (tag.interior[0] == '?' || tag.interior[0] == '!') {
        tag.kind = XmlTag::Kind::Special;
        return tag;
    }
    bool self_closing = false;
    std::string working = tag.interior;
    size_t last = working.size();
    while (last > 0 && std::isspace(static_cast<unsigned char>(working[last - 1])))
        -- last;
    if (last > 0 && working[last - 1] == '/') {
        self_closing = true;
        working.erase(last - 1);
        tag.interior = working;
    }
    size_t name_start = 0;
    if (working[0] == '/') {
        tag.kind = XmlTag::Kind::End;
        name_start = 1;
    } else {
        tag.kind = self_closing ? XmlTag::Kind::SelfClosing : XmlTag::Kind::Start;
    }
    size_t name_end = name_start;
    while (name_end < working.size() && ! std::isspace(static_cast<unsigned char>(working[name_end])) && working[name_end] != '/')
        ++ name_end;
    tag.name = working.substr(name_start, name_end - name_start);
    return tag;
}

// Return true when [tag_start, tag_end) occupies its own line; fills full line
// span and indentation so replacements keep the file's layout.
bool tag_line_span(const std::string& xml, size_t tag_start, size_t tag_end,
                   size_t& line_start, size_t& line_end, std::string& indent)
{
    line_start = xml.rfind('\n', tag_start == 0 ? 0 : tag_start - 1);
    line_start = line_start == std::string::npos ? 0 : line_start + 1;
    size_t after = tag_end;
    while (after < xml.size() && (xml[after] == ' ' || xml[after] == '\t'))
        ++ after;
    if (after < xml.size() && xml[after] == '\r')
        ++ after;
    if (after < xml.size() && xml[after] == '\n')
        ++ after;
    else if (after != xml.size())
        return false; // not alone on the line
    for (size_t i = line_start; i < tag_start; ++ i)
        if (xml[i] != ' ' && xml[i] != '\t')
            return false;
    line_end = after;
    indent = xml.substr(line_start, tag_start - line_start);
    return true;
}

struct Edit
{
    size_t      start;
    size_t      end;
    std::string replacement;
};

void apply_edits(std::string& xml, const std::vector<Edit>& edits)
{
    std::vector<Edit> sorted = edits;
    std::sort(sorted.begin(), sorted.end(), [](const Edit& a, const Edit& b) {
        return a.start != b.start ? a.start < b.start : a.end > b.end;
    });
    for (auto it = sorted.rbegin(); it != sorted.rend(); ++ it)
        xml.replace(it->start, it->end - it->start, it->replacement);
}

struct MetadataEntry
{
    std::string key;
    std::string value;
    size_t      start;
    size_t      end;
    bool        line_span { false };
    size_t      line_start { 0 };
    size_t      line_end { 0 };
    std::string indent;
};

std::vector<Edit> build_metadata_edits(
    const std::vector<MetadataEntry>& entries,
    const DynamicPrintConfig*         base_config,
    const nlohmann::json*             schema_doc,
    std::vector<PnpConfigWarning>*    warnings)
{
    std::map<std::string, std::string> authored;
    std::vector<const MetadataEntry*> config_entries;
    for (const MetadataEntry& entry : entries) {
        if (is_special_metadata_key(entry.key))
            continue;
        authored[entry.key] = entry.value;
        config_entries.push_back(&entry);
    }
    if (config_entries.empty())
        return {};

    const std::map<std::string, std::string> translated =
        translate_pnp_override_fields(authored, base_config, schema_doc, warnings);

    std::vector<Edit> edits;
    bool first = true;
    for (const MetadataEntry* entry : config_entries) {
        const size_t span_start = entry->line_span ? entry->line_start : entry->start;
        const size_t span_end   = entry->line_span ? entry->line_end : entry->end;
        std::string  replacement;
        if (first) {
            const std::string indent = entry->line_span ? entry->indent : std::string();
            for (const auto& [key, value] : translated) {
                replacement += indent + "<metadata key=\"" + xml_encode(key) + "\" value=\"" +
                               xml_encode(value) + "\"/>";
                replacement += entry->line_span ? "\n" : "";
            }
            first = false;
        }
        edits.push_back({span_start, span_end, replacement});
    }
    return edits;
}

} // namespace

std::map<std::string, std::string> translate_pnp_override_fields(
    const std::map<std::string, std::string>& authored,
    const DynamicPrintConfig*                 base_config,
    const nlohmann::json*                     schema_doc,
    std::vector<PnpConfigWarning>*            warnings)
{
    std::map<std::string, std::string> out;
    if (authored.empty())
        return out;

    DynamicPrintConfig delta;
    std::map<std::string, std::string> raw_passthrough;
    ConfigSubstitutionContext ctx(ForwardCompatibilitySubstitutionRule::Disable);
    for (const auto& [key, value] : authored) {
        if (is_special_metadata_key(key) || ! print_config_def.has(key)) {
            raw_passthrough[key] = value;
            continue;
        }
        try {
            delta.set_deserialize(key, value, ctx);
        } catch (const std::exception&) {
            raw_passthrough[key] = value;
        }
    }

    if (! delta.empty()) {
        DynamicPrintConfig working;
        if (base_config != nullptr)
            working = *base_config;
        for (const std::string& key : delta.keys())
            if (const ConfigOption* opt = delta.option(key))
                working.set_key_value(key, opt->clone());

        const PnpTranslationResult result = PnpConfigTranslator::translate(working);
        json subset = json::object();
        for (const std::string& key : delta.keys()) {
            const auto routed = result.routed.find(key);
            if (routed == result.routed.end()) {
                // Translator does not know this key: keep the authored spelling
                // and value unchanged rather than dropping it.
                raw_passthrough[key] = authored.at(key);
                continue;
            }
            for (const std::string& target : routed->second) {
                const auto value = result.json.find(target);
                if (value != result.json.end())
                    subset[target] = *value;
            }
        }
        if (! subset.empty()) {
            std::vector<PnpConfigWarning> guard_warnings;
            if (schema_doc != nullptr && ! schema_doc->is_null() && schema_doc->is_object() &&
                ! schema_doc->empty())
                PnpConfigTranslator::apply_schema_guard(subset, *schema_doc, guard_warnings);
            if (warnings != nullptr)
                warnings->insert(warnings->end(), guard_warnings.begin(), guard_warnings.end());
            for (auto it = subset.begin(); it != subset.end(); ++ it)
                out[it.key()] = json_to_config_text(it.value());
        }
    }

    if (! raw_passthrough.empty()) {
        json raw_json = json::object();
        for (const auto& [key, value] : raw_passthrough)
            raw_json[key] = value;
        std::vector<PnpConfigWarning> guard_warnings;
        if (schema_doc != nullptr && ! schema_doc->is_null() && schema_doc->is_object() &&
            ! schema_doc->empty())
            PnpConfigTranslator::apply_schema_guard(raw_json, *schema_doc, guard_warnings);
        if (warnings != nullptr)
            warnings->insert(warnings->end(), guard_warnings.begin(), guard_warnings.end());
        for (auto it = raw_json.begin(); it != raw_json.end(); ++ it)
            if (out.count(it.key()) == 0)
                out[it.key()] = it.value().is_string() ? it.value().get<std::string>() : json_to_config_text(it.value());
    }

    // Preserve authored ordering only for determinism; std::map already sorts.
    return out;
}

std::string rewrite_pnp_model_settings_xml(
    const std::string&             xml,
    const DynamicPrintConfig*      base_config,
    const nlohmann::json*          schema_doc,
    std::vector<PnpConfigWarning>* warnings)
{
    std::string out = xml;
    std::vector<Edit> edits;
    std::vector<MetadataEntry> object_entries;
    std::vector<MetadataEntry> part_entries;
    bool in_object = false;
    bool in_part = false;
    bool in_plate = false;

    for (size_t i = 0; i < xml.size();) {
        const size_t open = xml.find('<', i);
        if (open == std::string::npos)
            break;
        const size_t close = xml.find('>', open + 1);
        if (close == std::string::npos)
            break;
        const XmlTag tag = classify_tag(xml, open, close);
        i = close + 1;
        if (tag.kind == XmlTag::Kind::Special)
            continue;
        if (tag.kind == XmlTag::Kind::Start) {
            if (tag.name == "object") {
                in_object = true;
                in_part   = false;
                object_entries.clear();
            } else if (tag.name == "part") {
                in_part = true;
                part_entries.clear();
            } else if (tag.name == "plate") {
                in_plate = true;
            } else if (tag.name == "metadata" && ! in_plate && (in_object || in_part)) {
                const auto attrs = parse_tag_attributes(tag.interior);
                const std::string key = attr_value(attrs, "key");
                if (! key.empty()) {
                    MetadataEntry entry;
                    entry.key   = key;
                    entry.value = attr_value(attrs, "value");
                    entry.start = tag.start;
                    entry.end   = tag.end;
                    entry.line_span = tag_line_span(xml, tag.start, tag.end, entry.line_start, entry.line_end, entry.indent);
                    if (in_part)
                        part_entries.push_back(std::move(entry));
                    else
                        object_entries.push_back(std::move(entry));
                }
            }
        } else if (tag.kind == XmlTag::Kind::SelfClosing) {
            if (tag.name == "metadata" && ! in_plate && (in_object || in_part)) {
                const auto attrs = parse_tag_attributes(tag.interior);
                const std::string key = attr_value(attrs, "key");
                if (! key.empty()) {
                    MetadataEntry entry;
                    entry.key   = key;
                    entry.value = attr_value(attrs, "value");
                    entry.start = tag.start;
                    entry.end   = tag.end;
                    entry.line_span = tag_line_span(xml, tag.start, tag.end, entry.line_start, entry.line_end, entry.indent);
                    if (in_part)
                        part_entries.push_back(std::move(entry));
                    else
                        object_entries.push_back(std::move(entry));
                }
            }
        } else if (tag.kind == XmlTag::Kind::End) {
            if (tag.name == "part" && in_part) {
                auto part_edits = build_metadata_edits(part_entries, base_config, schema_doc, warnings);
                edits.insert(edits.end(), part_edits.begin(), part_edits.end());
                part_entries.clear();
                in_part = false;
            } else if (tag.name == "object" && in_object) {
                auto object_edits = build_metadata_edits(object_entries, base_config, schema_doc, warnings);
                edits.insert(edits.end(), object_edits.begin(), object_edits.end());
                object_entries.clear();
                in_object = false;
            } else if (tag.name == "plate") {
                in_plate = false;
            }
        }
    }

    apply_edits(out, edits);
    return out;
}

std::string rewrite_pnp_layer_ranges_xml(
    const std::string&             xml,
    const DynamicPrintConfig*      base_config,
    const nlohmann::json*          schema_doc,
    std::vector<PnpConfigWarning>* warnings)
{
    struct OptionEntry
    {
        std::string key;
        std::string value;
        size_t      start;
        size_t      end;
    };
    std::string out = xml;
    std::vector<Edit> edits;
    std::vector<OptionEntry> range_entries;
    bool in_range = false;
    bool pending_option = false;
    std::string pending_key;
    size_t pending_start = 0;
    size_t pending_content_start = 0;

    for (size_t i = 0; i < xml.size();) {
        const size_t open = xml.find('<', i);
        if (open == std::string::npos)
            break;
        const size_t close = xml.find('>', open + 1);
        if (close == std::string::npos)
            break;
        const XmlTag tag = classify_tag(xml, open, close);
        i = close + 1;
        if (tag.kind == XmlTag::Kind::Special)
            continue;
        if (tag.kind == XmlTag::Kind::Start) {
            if (tag.name == "range") {
                in_range = true;
                range_entries.clear();
            } else if (tag.name == "option" && in_range) {
                const auto attrs = parse_tag_attributes(tag.interior);
                pending_key = attr_value(attrs, "opt_key");
                pending_start = tag.start;
                pending_content_start = tag.end;
                pending_option = true;
            }
        } else if (tag.kind == XmlTag::Kind::SelfClosing) {
            if (tag.name == "option" && in_range) {
                const auto attrs = parse_tag_attributes(tag.interior);
                OptionEntry entry;
                entry.key   = attr_value(attrs, "opt_key");
                entry.value = attr_value(attrs, "value");
                entry.start = tag.start;
                entry.end   = tag.end;
                range_entries.push_back(std::move(entry));
            }
        } else if (tag.kind == XmlTag::Kind::End) {
            if (tag.name == "option" && pending_option) {
                const std::string raw = tag.start >= pending_content_start
                    ? xml.substr(pending_content_start, tag.start - pending_content_start)
                    : std::string();
                OptionEntry entry;
                entry.key   = pending_key;
                entry.value = xml_decode(raw);
                entry.start = pending_start;
                entry.end   = tag.end;
                if (! entry.key.empty())
                    range_entries.push_back(std::move(entry));
                pending_option = false;
            } else if (tag.name == "range" && in_range) {
                std::map<std::string, std::string> authored;
                for (const OptionEntry& entry : range_entries)
                    authored[entry.key] = entry.value;
                if (! range_entries.empty()) {
                    const auto translated = translate_pnp_override_fields(authored, base_config, schema_doc, warnings);
                    bool first = true;
                    for (const OptionEntry& entry : range_entries) {
                        size_t line_start = 0, line_end = 0;
                        std::string indent;
                        const bool line_span = tag_line_span(xml, entry.start, entry.end,
                                                             line_start, line_end, indent);
                        const size_t span_start = line_span ? line_start : entry.start;
                        const size_t span_end   = line_span ? line_end : entry.end;
                        std::string replacement;
                        if (first) {
                            const std::string pad = line_span ? indent : std::string();
                            for (const auto& [key, value] : translated) {
                                replacement += pad + "<option opt_key=\"" + xml_encode(key) + "\">" +
                                               xml_encode(value) + "</option>";
                                replacement += line_span ? "\n" : "";
                            }
                            first = false;
                        }
                        edits.push_back({span_start, span_end, replacement});
                    }
                }
                range_entries.clear();
                in_range = false;
            }
        }
    }

    apply_edits(out, edits);
    return out;
}

bool rewrite_pnp_3mf_model_overrides(
    const boost::filesystem::path& path,
    const DynamicPrintConfig*      base_config,
    const nlohmann::json*          schema_doc,
    std::vector<PnpConfigWarning>* warnings)
{
    static const char* const MODEL_SETTINGS   = "Metadata/model_settings.config";
    static const char* const LAYER_RANGES     = "Metadata/layer_config_ranges.xml";

    mz_zip_archive reader;
    memset(&reader, 0, sizeof(reader));
    if (! mz_zip_reader_init_file(&reader, path.string().c_str(), 0)) {
        BOOST_LOG_TRIVIAL(error) << "rewrite_pnp_3mf_model_overrides: cannot open " << path.string();
        return false;
    }

    const mz_uint num_entries = mz_zip_reader_get_num_files(&reader);
    std::vector<std::string> names;
    std::vector<std::vector<char>> contents;
    names.reserve(num_entries);
    contents.reserve(num_entries);

    for (mz_uint i = 0; i < num_entries; ++ i) {
        mz_zip_archive_file_stat stat;
        if (! mz_zip_reader_file_stat(&reader, i, &stat) || stat.m_filename == nullptr) {
            mz_zip_reader_end(&reader);
            return false;
        }
        std::vector<char> data(stat.m_uncomp_size);
        if (stat.m_uncomp_size > 0 &&
            ! mz_zip_reader_extract_to_mem(&reader, i, data.data(), data.size(), 0)) {
            mz_zip_reader_end(&reader);
            return false;
        }
        const std::string name = stat.m_filename;
        if (boost::iequals(name, MODEL_SETTINGS) || boost::iequals(name, LAYER_RANGES)) {
            const std::string text(data.begin(), data.end());
            const std::string rewritten = boost::iequals(name, MODEL_SETTINGS)
                ? rewrite_pnp_model_settings_xml(text, base_config, schema_doc, warnings)
                : rewrite_pnp_layer_ranges_xml(text, base_config, schema_doc, warnings);
            if (rewritten != text)
                data.assign(rewritten.begin(), rewritten.end());
        }
        names.push_back(name);
        contents.push_back(std::move(data));
    }
    mz_zip_reader_end(&reader);

    const boost::filesystem::path tmp_path = path.string() + ".pnp-override.tmp";
    mz_zip_archive writer;
    memset(&writer, 0, sizeof(writer));
    if (! mz_zip_writer_init_file(&writer, tmp_path.string().c_str(), 0))
        return false;

    bool ok = true;
    for (size_t i = 0; ok && i < names.size(); ++ i) {
        if (! mz_zip_writer_add_mem(&writer, names[i].c_str(),
                                    contents[i].empty() ? "" : contents[i].data(),
                                    contents[i].size(), MZ_DEFAULT_COMPRESSION))
            ok = false;
    }
    if (ok && ! mz_zip_writer_finalize_archive(&writer))
        ok = false;
    mz_zip_writer_end(&writer);
    if (! ok) {
        boost::system::error_code ec;
        boost::filesystem::remove(tmp_path, ec);
        return false;
    }

    boost::system::error_code ec;
    boost::filesystem::remove(path, ec);
    boost::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "rewrite_pnp_3mf_model_overrides: cannot replace " << path.string()
                                 << ": " << ec.message();
        return false;
    }
    return true;
}

} // namespace GUI
} // namespace Slic3r
