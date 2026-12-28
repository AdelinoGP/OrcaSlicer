// PNP fork (PnpModularFrontendMap ticket 12): GUI-free diagnostics helpers.

#include "PnpDiagnosticsCore.hpp"
#include "PnpSupportPreview.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace Slic3r { namespace GUI {

namespace {

std::string html_page_head(const std::string& title)
{
    std::string out = "<!DOCTYPE html><html><head><meta charset=\"utf-8\">";
    // Never let a report or diagnose document fetch remote resources or run
    // script inside Orca's wxWebView.
    out += "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'; img-src data:;\">";
    out += "<title>" + pnp_html_escape(title) + "</title><style>"
           "body{font-family:system-ui,'Segoe UI',sans-serif;margin:16px;background:#1f2227;color:#e8eaed;}"
           "h1{font-size:18px}h2{font-size:14px;margin-top:18px;color:#b8c0cc}"
           "table{border-collapse:collapse;width:100%;font-size:12px}"
           "th,td{border:1px solid #3a3f47;padding:5px 7px;text-align:left;vertical-align:top}"
           "th{background:#2b3038}.ok{color:#6ee787}.bad{color:#ff7b72}.warn{color:#e3b341}"
           "code,.mono{font-family:Consolas,monospace}.badge{display:inline-block;padding:1px 6px;border-radius:4px;background:#30363d;margin-right:6px}"
           ".card{background:#262a30;border:1px solid #3a3f47;border-radius:6px;padding:10px;margin:8px 0}"
           "img{max-width:100%;border:1px solid #3a3f47;border-radius:4px;background:#111}"
           "</style></head><body>";
    out += "<h1>" + pnp_html_escape(title) + "</h1>";
    return out;
}

std::string html_page_tail()
{
    return "</body></html>";
}

} // namespace

PnpDiagnoseReport parse_module_diagnose_json(const std::string& json_text)
{
    PnpDiagnoseReport report;
    report.raw_json = json_text;
    json root = json::parse(json_text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        report.error = "module diagnose output is not a JSON object";
        return report;
    }
    report.pass = root.value("pass", false);
    report.modules_loaded = root.value("modules_loaded", 0);
    report.stages = root.value("stages", 0);
    if (const auto it = root.find("modules"); it != root.end() && it->is_array()) {
        for (const json& node : *it) {
            if (!node.is_object())
                continue;
            PnpDiagnoseModule mod;
            mod.id = node.value("id", std::string());
            mod.provenance = node.value("provenance", std::string());
            report.modules.push_back(std::move(mod));
        }
    }
    if (const auto it = root.find("diagnostics"); it != root.end() && it->is_array()) {
        for (const json& node : *it) {
            if (!node.is_object())
                continue;
            PnpDiagnoseDiagnostic diag;
            diag.level = node.value("level", std::string());
            diag.file = node.value("file", std::string());
            if (const auto field = node.find("field"); field != node.end() && field->is_string())
                diag.field = field->get<std::string>();
            diag.message = node.value("message", std::string());
            report.diagnostics.push_back(std::move(diag));
        }
    }
    report.ok = true;
    return report;
}

std::vector<std::string> build_module_diagnose_args(const std::string& module_dir,
                                                    const std::vector<std::string>& extra_module_dirs)
{
    std::vector<std::string> args { "module", "diagnose" };
    if (!module_dir.empty()) {
        args.push_back("--module-dir");
        args.push_back(module_dir);
    }
    for (const std::string& dir : extra_module_dirs) {
        if (dir.empty())
            continue;
        args.push_back("--module-dir");
        args.push_back(dir);
    }
    return args;
}

void append_slice_report_args(std::vector<std::string>& args, const std::string& report_path)
{
    if (report_path.empty())
        return;
    args.push_back("--report");
    args.push_back(report_path);
}

PnpSlicerReportSummary parse_slicer_report_html(const std::string& html, std::string* error)
{
    PnpSlicerReportSummary summary;
    const std::string id_attr = "id=\"slicer-report-data\"";
    const size_t id_pos = html.find(id_attr);
    if (id_pos == std::string::npos) {
        if (error != nullptr)
            *error = "slicer-report-data JSON block not found";
        return summary;
    }
    const size_t open_end = html.find('>', id_pos);
    if (open_end == std::string::npos) {
        if (error != nullptr)
            *error = "slicer-report-data block has no closing tag start";
        return summary;
    }
    const size_t close_pos = html.find("</script>", open_end);
    if (close_pos == std::string::npos) {
        if (error != nullptr)
            *error = "slicer-report-data block is unterminated";
        return summary;
    }
    const std::string payload = html.substr(open_end + 1, close_pos - open_end - 1);
    json root = json::parse(payload, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        if (error != nullptr)
            *error = "slicer-report-data is not valid JSON";
        return summary;
    }
    auto read_num = [&root](const char* key) -> double {
        const auto it = root.find(key);
        return (it != root.end() && it->is_number()) ? it->get<double>() : 0.;
    };
    auto read_int = [&root](const char* key) -> int {
        const auto it = root.find(key);
        return (it != root.end() && it->is_number()) ? it->get<int>() : 0;
    };
    summary.total_wallclock_ms = read_num("total_wallclock_ms");
    summary.peak_host_memory_bytes = read_num("peak_host_memory_bytes");
    summary.layer_count = read_int("layer_count");
    summary.module_count = read_int("module_count");
    if (const auto it = root.find("threads_observed"); it != root.end() && it->is_array())
        summary.threads_observed = static_cast<int>(it->size());
    if (const auto it = root.find("module_aggregates"); it != root.end() && it->is_array())
        summary.module_aggregates = static_cast<int>(it->size());
    if (const auto it = root.find("per_layer_summary"); it != root.end() && it->is_array())
        summary.per_layer_summary = static_cast<int>(it->size());
    if (const auto phases = root.find("phases"); phases != root.end() && phases->is_object()) {
        auto read_phase = [&phases](const char* name) -> double {
            const auto it = phases->find(name);
            if (it == phases->end() || !it->is_object())
                return 0.;
            const auto wall = it->find("wall_ms");
            return (wall != it->end() && wall->is_number()) ? wall->get<double>() : 0.;
        };
        summary.prepass_wall_ms = read_phase("prepass");
        summary.perlayer_wall_ms = read_phase("perlayer");
        summary.postpass_wall_ms = read_phase("postpass");
    }
    summary.ok = true;
    return summary;
}

bool build_visual_debug_request_json(const std::string& gcode_path,
                                     long long layer_index,
                                     double line_width_mm,
                                     std::string& out_json,
                                     std::string* error)
{
    out_json.clear();
    if (gcode_path.empty()) {
        if (error != nullptr)
            *error = "visual-debug needs a sliced G-code path (slice the plate first)";
        return false;
    }
    if (layer_index < 0) {
        if (error != nullptr)
            *error = "visual-debug layer index must be non-negative";
        return false;
    }
    if (!(line_width_mm > 0.))
        line_width_mm = 0.4;
    json req;
    req["schema_version"] = "1.1.0";
    req["source"] = { { "kind", "gcode" }, { "path", gcode_path } };
    req["layers"] = json::array({ layer_index });
    req["taps"] = json::array();
    req["visualizations"] = json::array({
        { { "type", "filament_lines" } },
        { { "type", "filled_areas" } },
        { { "type", "diagnostic_overlay" }, { "options", { { "overlays", { "travel", "retractions", "z_hops", "tool_changes" } } } } }
    });
    req["resolution_scale"] = 1;
    req["gcode_line_width_mm"] = line_width_mm;
    req["frame"] = "model";
    out_json = req.dump(2);
    return true;
}

PnpVisualDebugManifest parse_visual_debug_manifest_json(const std::string& json_text)
{
    PnpVisualDebugManifest manifest;
    json root = json::parse(json_text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        manifest.error = "visual-debug manifest is not a JSON object";
        return manifest;
    }
    manifest.schema_version = root.value("schema_version", std::string());
    manifest.frame = root.value("frame", std::string());
    manifest.resolution_scale = root.value("resolution_scale", 0);
    if (const auto source = root.find("source"); source != root.end() && source->is_object())
        manifest.source_kind = source->value("kind", std::string());
    if (const auto warnings = root.find("warnings"); warnings != root.end() && warnings->is_array()) {
        for (const json& w : *warnings)
            if (w.is_string())
                manifest.warnings.push_back(w.get<std::string>());
    }
    if (const auto images = root.find("images"); images != root.end() && images->is_array()) {
        for (const json& node : *images) {
            if (!node.is_object())
                continue;
            PnpVisualDebugImage image;
            image.source = node.value("source", std::string());
            image.tap = node.value("tap", std::string());
            image.visualization = node.value("visualization", std::string());
            image.png_path = node.value("png_path", std::string());
            if (const auto li = node.find("layer_index"); li != node.end() && li->is_number()) {
                image.has_layer_index = true;
                image.layer_index = li->get<long long>();
            }
            if (const auto lz = node.find("layer_z"); lz != node.end() && lz->is_number()) {
                image.has_layer_z = true;
                image.layer_z = lz->get<double>();
            }
            if (const auto vp = node.find("viewport"); vp != node.end() && vp->is_object()) {
                image.viewport_width = vp->value("width", 0);
                image.viewport_height = vp->value("height", 0);
            }
            if (const auto w = node.find("warnings"); w != node.end() && w->is_array()) {
                for (const json& item : *w)
                    if (item.is_string())
                        image.warnings.push_back(item.get<std::string>());
            }
            manifest.images.push_back(std::move(image));
        }
    }
    manifest.ok = true;
    return manifest;
}

std::string pnp_html_escape(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&#39;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string build_diagnose_html(const PnpDiagnoseReport& report)
{
    std::string out = html_page_head("PNP Module Diagnose");
    if (!report.ok) {
        out += "<p class=\"bad\">Diagnose failed: " + pnp_html_escape(report.error) + "</p>";
        return out + html_page_tail();
    }
    out += "<div class=\"card\"><span class=\"badge " + std::string(report.pass ? "ok" : "bad") + "\">"
         + (report.pass ? "PASS" : "FAIL") + "</span>"
         + "Modules loaded: <b>" + std::to_string(report.modules_loaded) + "</b> &nbsp; Stages: <b>"
         + std::to_string(report.stages) + "</b> &nbsp; Diagnostics: <b>"
         + std::to_string(report.diagnostics.size()) + "</b></div>";
    out += "<h2>Modules</h2><table><tr><th>ID</th><th>Provenance</th></tr>";
    for (const PnpDiagnoseModule& mod : report.modules)
        out += "<tr><td class=\"mono\">" + pnp_html_escape(mod.id) + "</td><td>" + pnp_html_escape(mod.provenance) + "</td></tr>";
    out += "</table>";
    if (!report.diagnostics.empty()) {
        out += "<h2>Diagnostics</h2><table><tr><th>Level</th><th>File</th><th>Field</th><th>Message</th></tr>";
        for (const PnpDiagnoseDiagnostic& diag : report.diagnostics) {
            const char* cls = diag.level == "error" ? "bad" : (diag.level == "warning" ? "warn" : "ok");
            out += "<tr><td class=\"" + std::string(cls) + "\">" + pnp_html_escape(diag.level) + "</td><td class=\"mono\">"
                 + pnp_html_escape(diag.file) + "</td><td>" + pnp_html_escape(diag.field) + "</td><td>"
                 + pnp_html_escape(diag.message) + "</td></tr>";
        }
        out += "</table>";
    }
    return out + html_page_tail();
}

std::string build_visual_debug_html(const PnpVisualDebugManifest& manifest,
                                    const std::string& output_dir,
                                    const std::string& image_base_prefix)
{
    std::string out = html_page_head("PNP Visual Debug");
    if (!manifest.ok) {
        out += "<p class=\"bad\">Visual-debug failed: " + pnp_html_escape(manifest.error) + "</p>";
        return out + html_page_tail();
    }
    out += "<div class=\"card\">schema <b>" + pnp_html_escape(manifest.schema_version) + "</b> &nbsp; source <b>"
         + pnp_html_escape(manifest.source_kind) + "</b> &nbsp; frame <b>" + pnp_html_escape(manifest.frame)
         + "</b> &nbsp; images <b>" + std::to_string(manifest.images.size()) + "</b></div>";
    if (!manifest.warnings.empty()) {
        out += "<div class=\"card warn\">";
        for (const std::string& w : manifest.warnings)
            out += "<div>" + pnp_html_escape(w) + "</div>";
        out += "</div>";
    }
    if (manifest.images.empty())
        out += "<p class=\"warn\">The visual-debug bundle contains no rendered images.</p>";
    for (const PnpVisualDebugImage& image : manifest.images) {
        out += "<div class=\"card\"><div><span class=\"badge\">" + pnp_html_escape(image.visualization)
             + "</span><span class=\"badge\">" + pnp_html_escape(image.tap)
             + "</span><span class=\"badge\">layer " + (image.has_layer_index ? std::to_string(image.layer_index) : std::string("n/a"))
             + "</span><span class=\"mono\">" + pnp_html_escape(image.png_path) + "</span></div>";
        const std::string rel = image.png_path.empty() ? std::string() : (output_dir.empty() ? image.png_path : output_dir + "/" + image.png_path);
        if (!rel.empty()) {
            const std::string src = image_base_prefix.empty() ? rel : image_base_prefix + rel;
            out += "<div><img src=\"" + pnp_html_escape(src) + "\" alt=\"" + pnp_html_escape(image.visualization) + "\"></div>";
        }
        out += "</div>";
    }
    return out + html_page_tail();
}

std::string build_preview_ir_summary_html(const std::string& preview_ir_json)
{
    PnpSupportPreviewParse parsed = parse_preview_ir(preview_ir_json);
    std::string out = html_page_head("PNP Preview IR Overlays");
    if (!parsed.ok) {
        out += "<p class=\"bad\">preview-ir parse failed: " + pnp_html_escape(parsed.error) + "</p>";
        return out + html_page_tail();
    }
    out += "<div class=\"card\">preview-ir <b>" + pnp_html_escape(parsed.doc.preview_ir_version)
         + "</b> &nbsp; buckets <b>" + std::to_string(parsed.doc.overlays.size())
         + "</b> &nbsp; custom roles <b>" + std::to_string(parsed.doc.custom_role_ids.size()) + "</b></div>";
    if (!parsed.doc.custom_role_ids.empty()) {
        out += "<h2>Custom Roles</h2><table><tr><th>ID</th></tr>";
        for (const std::string& id : parsed.doc.custom_role_ids)
            out += "<tr><td class=\"mono\">" + pnp_html_escape(id) + "</td></tr>";
        out += "</table>";
    }
    out += "<h2>Overlay Buckets</h2><table><tr><th>Color</th><th>Name</th><th>Owner</th><th>Polygons</th><th>Polylines</th><th>Markers</th><th>Volumes</th></tr>";
    for (const PnpOverlayBucket& bucket : parsed.doc.overlays) {
        char rgb[16];
        std::snprintf(rgb, sizeof(rgb), "#%02X%02X%02X", bucket.rgb[0], bucket.rgb[1], bucket.rgb[2]);
        out += "<tr><td><span style=\"display:inline-block;width:14px;height:14px;background:" + std::string(rgb)
             + "\"></span></td><td class=\"mono\">" + pnp_html_escape(bucket.name) + "</td><td>"
             + pnp_html_escape(bucket.owner_module) + "</td><td>" + std::to_string(bucket.polygons.size())
             + "</td><td>" + std::to_string(bucket.polylines.size()) + "</td><td>"
             + std::to_string(bucket.markers.size()) + "</td><td>" + std::to_string(bucket.volumes.size()) + "</td></tr>";
    }
    out += "</table>";
    return out + html_page_tail();
}

std::string pnp_base64_encode(const std::string& bytes)
{
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 2 < bytes.size()) {
        const unsigned v = (static_cast<unsigned char>(bytes[i]) << 16)
                         | (static_cast<unsigned char>(bytes[i + 1]) << 8)
                         | static_cast<unsigned char>(bytes[i + 2]);
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += table[(v >> 6) & 63];
        out += table[v & 63];
        i += 3;
    }
    if (i < bytes.size()) {
        unsigned v = static_cast<unsigned char>(bytes[i]) << 16;
        if (i + 1 < bytes.size())
            v |= static_cast<unsigned char>(bytes[i + 1]) << 8;
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += (i + 1 < bytes.size()) ? table[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

} } // namespace Slic3r::GUI
