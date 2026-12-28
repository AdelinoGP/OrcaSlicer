// PNP fork (PnpModularFrontendMap ticket 12): diagnostics command construction
// and result parsing tests (module diagnose, slicer-report, visual-debug).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "slic3r/GUI/PnpDiagnosticsCore.hpp"

using namespace Slic3r::GUI;

TEST_CASE("module diagnose command construction and JSON parsing", "[pnp][diagnostics]")
{
    const std::vector<std::string> args = build_module_diagnose_args("C:/pnp/modules", { "C:/plugins/a", "C:/plugins/b" });
    REQUIRE(args.size() == 8);
    REQUIRE(args[0] == "module");
    REQUIRE(args[1] == "diagnose");
    REQUIRE(args[2] == "--module-dir");
    REQUIRE(args[3] == "C:/pnp/modules");
    REQUIRE(args[4] == "--module-dir");
    REQUIRE(args[5] == "C:/plugins/a");
    REQUIRE(args[6] == "--module-dir");
    REQUIRE(args[7] == "C:/plugins/b");

    const std::string json =
        R"({"pass":false,"modules_loaded":3,"stages":2,)"
        R"("modules":[{"id":"com.example.dragon","provenance":"external"},{"id":"infill.rectilinear","provenance":"integrated"}],)"
        R"("diagnostics":[{"level":"error","file":"plugins/a/module.toml","field":"stage","message":"unknown stage"},)"
        R"({"level":"warning","file":"plugins/b/module.toml","message":"deprecated key"}]})";
    const PnpDiagnoseReport parsed = parse_module_diagnose_json(json);
    REQUIRE(parsed.ok);
    REQUIRE_FALSE(parsed.pass);
    REQUIRE(parsed.modules_loaded == 3);
    REQUIRE(parsed.stages == 2);
    REQUIRE(parsed.modules.size() == 2);
    REQUIRE(parsed.modules[0].id == "com.example.dragon");
    REQUIRE(parsed.modules[0].provenance == "external");
    REQUIRE(parsed.diagnostics.size() == 2);
    REQUIRE(parsed.diagnostics[0].level == "error");
    REQUIRE(parsed.diagnostics[0].field == "stage");
    REQUIRE(parsed.diagnostics[1].level == "warning");
    REQUIRE(parsed.diagnostics[1].field.empty());

    const PnpDiagnoseReport broken = parse_module_diagnose_json("{nope");
    REQUIRE_FALSE(broken.ok);
    REQUIRE_FALSE(broken.error.empty());

    const std::string html = build_diagnose_html(parsed);
    REQUIRE_THAT(html, Catch::Matchers::ContainsSubstring("com.example.dragon"));
    REQUIRE_THAT(html, Catch::Matchers::ContainsSubstring("Content-Security-Policy"));
    REQUIRE_THAT(html, Catch::Matchers::ContainsSubstring("unknown stage"));
}

TEST_CASE("slicer-report argument and embedded JSON parsing", "[pnp][diagnostics]")
{
    std::vector<std::string> args { "slice", "--report-old" };
    append_slice_report_args(args, "C:/tmp/report.html");
    REQUIRE(args.size() == 4);
    REQUIRE(args[2] == "--report");
    REQUIRE(args[3] == "C:/tmp/report.html");
    append_slice_report_args(args, "");
    REQUIRE(args.size() == 4);

    const std::string html =
        "<html><body><h1>report</h1>"
        "<script type=\"application/json\" id=\"slicer-report-data\">{"
        "\"total_wallclock_ms\":1234.5,\"peak_host_memory_bytes\":4096,"
        "\"layer_count\":40,\"module_count\":7,\"threads_observed\":[\"t0\",\"t1\"],"
        "\"phases\":{\"prepass\":{\"wall_ms\":100.0,\"worker_total_ms\":100.0},"
        "\"perlayer\":{\"wall_ms\":900.0,\"worker_total_ms\":1200.0},"
        "\"postpass\":{\"wall_ms\":50.0,\"worker_total_ms\":50.0}},"
        "\"module_aggregates\":[{\"module_id\":\"a\"},{\"module_id\":\"b\"}],"
        "\"per_layer_summary\":[{\"layer_index\":0},{\"layer_index\":1},{\"layer_index\":2}]"
        "}</script></body></html>";
    std::string error;
    const PnpSlicerReportSummary summary = parse_slicer_report_html(html, &error);
    REQUIRE(summary.ok);
    REQUIRE(error.empty());
    REQUIRE(summary.layer_count == 40);
    REQUIRE(summary.module_count == 7);
    REQUIRE(summary.threads_observed == 2);
    REQUIRE(summary.module_aggregates == 2);
    REQUIRE(summary.per_layer_summary == 3);
    REQUIRE(summary.total_wallclock_ms > 1234.0);
    REQUIRE(summary.peak_host_memory_bytes > 4095.0);
    REQUIRE(summary.prepass_wall_ms > 99.0);
    REQUIRE(summary.perlayer_wall_ms > 899.0);
    REQUIRE(summary.postpass_wall_ms > 49.0);

    const PnpSlicerReportSummary missing = parse_slicer_report_html("<html></html>", &error);
    REQUIRE_FALSE(missing.ok);
    REQUIRE_FALSE(error.empty());
}

TEST_CASE("visual-debug request construction and manifest parsing", "[pnp][diagnostics]")
{
    std::string request_json;
    std::string error;
    REQUIRE(build_visual_debug_request_json("C:/tmp/model.gcode", 7, 0.42, request_json, &error));
    REQUIRE(error.empty());
    const nlohmann::json req = nlohmann::json::parse(request_json);
    REQUIRE(req.at("schema_version") == "1.1.0");
    REQUIRE(req.at("source").at("kind") == "gcode");
    REQUIRE(req.at("source").at("path") == "C:/tmp/model.gcode");
    REQUIRE(req.at("layers").size() == 1);
    REQUIRE(req.at("layers")[0] == 7);
    REQUIRE(req.at("gcode_line_width_mm").get<double>() == 0.42);
    REQUIRE(req.at("visualizations").size() == 3);
    REQUIRE(req.at("visualizations")[2].at("type") == "diagnostic_overlay");
    REQUIRE(req.at("visualizations")[2].at("options").at("overlays").size() == 4);

    std::string bad_json;
    REQUIRE_FALSE(build_visual_debug_request_json("", 0, 0.4, bad_json, &error));
    REQUIRE_FALSE(error.empty());
    REQUIRE_FALSE(build_visual_debug_request_json("C:/tmp/model.gcode", -1, 0.4, bad_json, &error));

    const std::string manifest_json =
        R"({"schema_version":"1.1.0","source":{"kind":"gcode","path":"C:/tmp/model.gcode"},)"
        R"("resolution_scale":1,"frame":"model","warnings":["bundle warning"],)"
        R"("images":[{"source":"gcode","tap":"final_gcode","layer_index":7,"layer_z":1.4,)"
        R"("visualization":"filament_lines","png_path":"images/final_gcode_layer_7_filament_lines.png",)"
        R"("viewport":{"width":1024,"height":1024},"warnings":["image warning"]},)"
        R"({"source":"gcode","tap":"final_gcode","visualization":"silhouette","png_path":"images/sil.png",)"
        R"("viewport":{"width":512,"height":512},"warnings":[]}]})";
    const PnpVisualDebugManifest manifest = parse_visual_debug_manifest_json(manifest_json);
    REQUIRE(manifest.ok);
    REQUIRE(manifest.schema_version == "1.1.0");
    REQUIRE(manifest.frame == "model");
    REQUIRE(manifest.source_kind == "gcode");
    REQUIRE(manifest.warnings.size() == 1);
    REQUIRE(manifest.images.size() == 2);
    const PnpVisualDebugImage& img = manifest.images[0];
    REQUIRE(img.has_layer_index);
    REQUIRE(img.layer_index == 7);
    REQUIRE(img.has_layer_z);
    REQUIRE(img.layer_z == 1.4);
    REQUIRE(img.visualization == "filament_lines");
    REQUIRE(img.png_path == "images/final_gcode_layer_7_filament_lines.png");
    REQUIRE(img.viewport_width == 1024);
    REQUIRE(img.warnings.size() == 1);
    REQUIRE_FALSE(manifest.images[1].has_layer_index);

    const std::string html = build_visual_debug_html(manifest, "C:/tmp/vd", "file:///");
    REQUIRE_THAT(html, Catch::Matchers::ContainsSubstring("filament_lines"));
    REQUIRE_THAT(html, Catch::Matchers::ContainsSubstring("file:///C:/tmp/vd/images/final_gcode_layer_7_filament_lines.png"));
    REQUIRE_THAT(html, Catch::Matchers::ContainsSubstring("Content-Security-Policy"));
}

TEST_CASE("diagnostics HTML escaping and base64", "[pnp][diagnostics]")
{
    REQUIRE(pnp_html_escape("<a href=\"x\">&'") == "&lt;a href=&quot;x&quot;&gt;&amp;&#39;");
    REQUIRE(pnp_base64_encode("") == "");
    REQUIRE(pnp_base64_encode("f") == "Zg==");
    REQUIRE(pnp_base64_encode("fo") == "Zm8=");
    REQUIRE(pnp_base64_encode("foo") == "Zm9v");
    REQUIRE(pnp_base64_encode("PNP") == "UE5Q");
}
