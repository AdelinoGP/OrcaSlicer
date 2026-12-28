// PNP fork (PnpModularFrontendMap ticket 12): GUI-free helpers for the PnP
// diagnostics / slicer-report / visual-debug UI.
//
// Everything here is pure string/JSON/command construction and parsing so the
// pnp_runtime_tests Catch2 binary can pin the wire contracts without pulling
// in wxWidgets or a pnp_cli process.

#pragma once

#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

// ---- pnp_cli module diagnose -------------------------------------------------
struct PnpDiagnoseModule
{
    std::string id;
    std::string provenance;
};

struct PnpDiagnoseDiagnostic
{
    std::string level;
    std::string file;
    std::string field;
    std::string message;
};

struct PnpDiagnoseReport
{
    bool                          ok = false;
    std::string                   error;
    bool                          pass = false;
    int                           modules_loaded = 0;
    int                           stages = 0;
    std::vector<PnpDiagnoseModule>     modules;
    std::vector<PnpDiagnoseDiagnostic> diagnostics;
    std::string                   raw_json;
};

// Parse the JSON printed by `pnp_cli module diagnose`.
PnpDiagnoseReport parse_module_diagnose_json(const std::string& json_text);

// Build the argv tail `module diagnose --module-dir <module_dir> ...`.
std::vector<std::string> build_module_diagnose_args(const std::string& module_dir,
                                                    const std::vector<std::string>& extra_module_dirs = {});

// ---- slicer-report (--report <path.html>) -----------------------------------
struct PnpSlicerReportSummary
{
    bool        ok = false;
    double      total_wallclock_ms = 0.;
    double      peak_host_memory_bytes = 0.;
    int         layer_count = 0;
    int         module_count = 0;
    int         threads_observed = 0;
    int         module_aggregates = 0;
    int         per_layer_summary = 0;
    double      prepass_wall_ms = 0.;
    double      perlayer_wall_ms = 0.;
    double      postpass_wall_ms = 0.;
};

// Parse the `<script type="application/json" id="slicer-report-data">` block
// embedded in a pnp_cli `--report` HTML document.
PnpSlicerReportSummary parse_slicer_report_html(const std::string& html, std::string* error = nullptr);

// Append `--report <report_path>` to a pnp_cli slice argument list.
void append_slice_report_args(std::vector<std::string>& args, const std::string& report_path);

// ---- visual-debug request / manifest ----------------------------------------
// Build a schema 1.1.0 standalone-G-code visual-debug request for one layer:
// filament lines, filled areas and isolated diagnostic overlays
// (travel/retractions/z_hops/tool_changes).
bool build_visual_debug_request_json(const std::string& gcode_path,
                                     long long layer_index,
                                     double line_width_mm,
                                     std::string& out_json,
                                     std::string* error = nullptr);

struct PnpVisualDebugImage
{
    std::string source;
    std::string tap;
    std::string visualization;
    std::string png_path;
    bool        has_layer_index = false;
    long long   layer_index = 0;
    bool        has_layer_z = false;
    double      layer_z = 0.;
    int         viewport_width = 0;
    int         viewport_height = 0;
    std::vector<std::string> warnings;
};

struct PnpVisualDebugManifest
{
    bool        ok = false;
    std::string error;
    std::string schema_version;
    std::string frame;
    std::string source_kind;
    int         resolution_scale = 0;
    std::vector<PnpVisualDebugImage> images;
    std::vector<std::string> warnings;
};

PnpVisualDebugManifest parse_visual_debug_manifest_json(const std::string& json_text);

// ---- self-contained HTML builders -------------------------------------------
std::string pnp_html_escape(const std::string& text);
std::string build_diagnose_html(const PnpDiagnoseReport& report);
std::string build_visual_debug_html(const PnpVisualDebugManifest& manifest,
                                    const std::string& output_dir = std::string(),
                                    const std::string& image_base_prefix = std::string());
std::string build_preview_ir_summary_html(const std::string& preview_ir_json);

// Minimal base64 encoder for embedding local visual-debug PNGs in the
// sandboxed wxWebView document.
std::string pnp_base64_encode(const std::string& bytes);

} } // namespace Slic3r::GUI
