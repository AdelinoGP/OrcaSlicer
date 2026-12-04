#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "PnpScadRunner.hpp"
#include "libslic3r/Format/STL.hpp"
#include "libslic3r/Model.hpp"

#include <boost/dll/runtime_symbol_info.hpp>
#include <boost/filesystem.hpp>

#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::GUI;
namespace fs = boost::filesystem;

namespace {

struct ScopedTempDir {
    fs::path path;
    ScopedTempDir()
        : path(fs::temp_directory_path() / fs::unique_path("pnp-scad-test-%%%%%%%%"))
    {
        fs::create_directories(path);
    }
    ~ScopedTempDir()
    {
        boost::system::error_code ec;
        fs::remove_all(path, ec);
    }
};

const char *cli_name()
{
#ifdef _WIN32
    return "pnp_cli.exe";
#else
    return "pnp_cli";
#endif
}

fs::path find_repo_root()
{
    boost::system::error_code ec;
#ifdef TEST_DATA_DIR
    {
        fs::path from_test_data = fs::path(TEST_DATA_DIR).parent_path().parent_path();
        if (fs::exists(from_test_data / "pinch_n_print_cli", ec) && !ec)
            return from_test_data;
    }
#endif
    fs::path src_dir   = fs::path(__FILE__).parent_path();
    fs::path candidate = src_dir.parent_path().parent_path();
    if (fs::exists(candidate / "pinch_n_print_cli", ec) && !ec)
        return candidate;
    return fs::current_path();
}

fs::path find_staged_pnp_cli()
{
    boost::system::error_code ec;
    fs::path exe_dir = boost::dll::program_location(ec).parent_path();
    if (!ec) {
        fs::path beside_exe = exe_dir / cli_name();
        if (fs::is_regular_file(beside_exe, ec) && !ec)
            return beside_exe;
    }

    fs::path repo = find_repo_root();
    const std::vector<fs::path> candidates {
        repo / "pinch_n_print_cli" / "target" / "dist" / "developer" / cli_name(),
        repo / "build" / "windows" / "x64" / "release" / cli_name(),
    };
    for (const auto &c : candidates) {
        if (fs::is_regular_file(c, ec) && !ec)
            return c;
    }
    return {};
}

fs::path scad_fixture(const std::string &name)
{
    return find_repo_root() / "pinch_n_print_cli" / "crates" / "pnp-cli" / "tests" / "fixtures" / "scad" / name;
}

std::string read_text_file(const fs::path &p)
{
    std::ifstream in(p.string(), std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream oss;
    oss << in.rdbuf();
    return oss.str();
}

} // namespace

TEST_CASE("PnpScadRunner parses capabilities.scad from config-schema JSON", "[pnp][scad]")
{
    REQUIRE(PnpScadRunner::parse_scad_capability_from_schema_json(
        R"({"schema_version":"1.4.0","capabilities":{"scad":true},"schema":[],"host":[]})"));
    REQUIRE_FALSE(PnpScadRunner::parse_scad_capability_from_schema_json(
        R"({"schema_version":"1.4.0","capabilities":{"scad":false},"schema":[],"host":[]})"));
    // Older 1.3.0 schema without `capabilities` defaults cleanly to false.
    REQUIRE_FALSE(PnpScadRunner::parse_scad_capability_from_schema_json(
        R"({"schema_version":"1.3.0","schema":[],"host":[]})"));
    REQUIRE_FALSE(PnpScadRunner::parse_scad_capability_from_schema_json("not json"));
    REQUIRE_FALSE(PnpScadRunner::parse_scad_capability_from_schema_json(""));
}

TEST_CASE("Staged pnp_cli advertises scad capability and inspects parametric_box.scad", "[pnp][scad]")
{
    fs::path cli = find_staged_pnp_cli();
    REQUIRE_FALSE(cli.empty());
    REQUIRE(fs::is_regular_file(cli));

    std::string probe_err;
    REQUIRE(PnpScadRunner::probe_scad_capability(cli, cli.parent_path() / "modules", &probe_err));
    REQUIRE(probe_err.empty());

    PnpScadRunner runner(cli);
    fs::path      box_path = scad_fixture("parametric_box.scad");
    REQUIRE(fs::is_regular_file(box_path));

    // File-path inspection.
    PnpScadInspectResult res = runner.inspect(PnpScadInput::from_file(box_path));
    REQUIRE(res.ok);
    REQUIRE_FALSE(res.cancelled);
    REQUIRE_FALSE(res.timed_out);
    REQUIRE(res.exit_code == 0);
    REQUIRE(res.schema_version == "1.0.0");
    REQUIRE(res.engine.has_value());
    REQUIRE(res.engine->name == "openrscad");
    REQUIRE_FALSE(res.error.has_value());

    REQUIRE(res.params.size() == 6);
    REQUIRE(res.params[0].name == "wall_thickness");
    REQUIRE(res.params[0].group == std::optional<std::string>("Dimensions"));
    REQUIRE(res.params[0].description.has_value());
    REQUIRE(res.params[0].default_value.type == PnpScadParamValue::Type::Number);
    REQUIRE(res.params[0].default_value.number_val == Catch::Approx(2.4));
    REQUIRE(res.params[0].control.kind == PnpScadParamControl::Kind::Slider);
    REQUIRE(res.params[0].control.min_value == Catch::Approx(1.0));
    REQUIRE(res.params[0].control.step_value.has_value());
    REQUIRE(*res.params[0].control.step_value == Catch::Approx(0.2));
    REQUIRE(res.params[0].control.max_value == Catch::Approx(10.0));

    REQUIRE(res.params[1].name == "box_size");
    REQUIRE(res.params[1].control.kind == PnpScadParamControl::Kind::Vector);
    REQUIRE(res.params[1].control.vector_length == 3);
    REQUIRE(res.params[1].default_value.vector_val.size() == 3);

    REQUIRE(res.params[2].name == "corner_style");
    REQUIRE(res.params[2].group == std::optional<std::string>("Features"));
    REQUIRE(res.params[2].control.kind == PnpScadParamControl::Kind::Dropdown);
    REQUIRE(res.params[2].control.choices.size() == 2);
    REQUIRE(res.params[2].control.choices[0].label == "Square");
    REQUIRE(res.params[2].control.choices[1].label == "Notched");

    REQUIRE(res.params[3].name == "hollow");
    REQUIRE(res.params[3].control.kind == PnpScadParamControl::Kind::Checkbox);
    REQUIRE(res.params[3].default_value.bool_val == true);

    REQUIRE(res.params[4].name == "badge_label");
    REQUIRE(res.params[4].control.kind == PnpScadParamControl::Kind::Text);
    REQUIRE(res.params[4].control.max_length == std::optional<uint32_t>(16));
    REQUIRE(res.params[4].default_value.text_val == "PNP");

    // [Global] resets group to nullopt; [Hidden] and nested module/if vars are absent.
    REQUIRE(res.params[5].name == "height_scale");
    REQUIRE_FALSE(res.params[5].group.has_value());

    // Inline stdin (`--input -`) inspection produces the exact same schema.
    PnpScadInspectResult inline_res =
        runner.inspect(PnpScadInput::from_text(read_text_file(box_path), "inline_box.scad"));
    REQUIRE(inline_res.ok);
    REQUIRE(inline_res.params.size() == res.params.size());
    REQUIRE(inline_res.params[0].name == "wall_thickness");
}

TEST_CASE("PnpScadRunner evaluates parametric_box.scad with parameter overrides", "[pnp][scad]")
{
    fs::path cli = find_staged_pnp_cli();
    REQUIRE_FALSE(cli.empty());
    PnpScadRunner runner(cli);

    ScopedTempDir tmp;
    fs::path      box_path    = scad_fixture("parametric_box.scad");
    fs::path      default_stl = tmp.path / "default.stl";
    fs::path      scaled_stl  = tmp.path / "scaled.stl";

    PnpScadEvalOptions default_opts;
    PnpScadEvalResult  r_default = runner.evaluate(PnpScadInput::from_file(box_path), default_opts, default_stl);
    REQUIRE(r_default.ok);
    REQUIRE(r_default.exit_code == 0);
    REQUIRE(r_default.schema_version == "1.0.0");
    REQUIRE(r_default.mesh_count == 1);
    REQUIRE(r_default.total_triangles > 0);
    REQUIRE(fs::is_regular_file(default_stl));

    PnpScadEvalOptions scaled_opts;
    scaled_opts.params.push_back({ "box_size", "[70, 50, 25]" });
    scaled_opts.params.push_back({ "height_scale", "2.0" });
    PnpScadEvalResult r_scaled = runner.evaluate(
        PnpScadInput::from_text(read_text_file(box_path), "override.scad"), scaled_opts, scaled_stl);
    REQUIRE(r_scaled.ok);
    REQUIRE(fs::is_regular_file(scaled_stl));

    Model model_default;
    Model model_scaled;
    REQUIRE(load_stl(default_stl.string().c_str(), &model_default));
    REQUIRE(load_stl(scaled_stl.string().c_str(), &model_scaled));
    model_default.add_default_instances();
    model_scaled.add_default_instances();
    REQUIRE_FALSE(model_default.objects.empty());
    REQUIRE_FALSE(model_scaled.objects.empty());
    REQUIRE(model_default.bounding_box_exact().size().z() == Catch::Approx(20.0).margin(0.1));
    REQUIRE(model_scaled.bounding_box_exact().size().z() == Catch::Approx(50.0).margin(0.1));
    REQUIRE(model_scaled.bounding_box_exact().size().x() == Catch::Approx(70.0).margin(0.1));
}

TEST_CASE("PnpScadRunner handles 2D SCAD_NEEDS_EXTRUSION, syntax error spans, and DenyAllResolver", "[pnp][scad]")
{
    fs::path cli = find_staged_pnp_cli();
    REQUIRE_FALSE(cli.empty());
    PnpScadRunner runner(cli);
    ScopedTempDir tmp;

    SECTION("2D script fails without extrude height and succeeds with extrude height")
    {
        fs::path           badge_path = scad_fixture("flat_badge_2d.scad");
        fs::path           fail_stl   = tmp.path / "badge_fail.stl";
        PnpScadEvalOptions opts_no_h;
        PnpScadEvalResult  r_fail = runner.evaluate(PnpScadInput::from_file(badge_path), opts_no_h, fail_stl);
        REQUIRE_FALSE(r_fail.ok);
        REQUIRE(r_fail.error.has_value());
        REQUIRE(r_fail.error->code == "SCAD_NEEDS_EXTRUSION");
        REQUIRE_FALSE(fs::exists(fail_stl));

        fs::path           ok_stl = tmp.path / "badge_ok.stl";
        PnpScadEvalOptions opts_with_h;
        opts_with_h.extrude_height_mm = 4.0;
        PnpScadEvalResult r_ok = runner.evaluate(PnpScadInput::from_file(badge_path), opts_with_h, ok_stl);
        REQUIRE(r_ok.ok);
        REQUIRE(fs::is_regular_file(ok_stl));

        Model model;
        REQUIRE(load_stl(ok_stl.string().c_str(), &model));
        model.add_default_instances();
        REQUIRE_FALSE(model.objects.empty());
        REQUIRE(model.bounding_box_exact().size().z() == Catch::Approx(4.0).margin(0.05));
    }

    SECTION("syntax_error.scad returns non-null byte spans in both inspect and eval")
    {
        fs::path             bad_path = scad_fixture("syntax_error.scad");
        PnpScadInspectResult ins      = runner.inspect(PnpScadInput::from_file(bad_path));
        REQUIRE_FALSE(ins.ok);
        REQUIRE(ins.error.has_value());
        REQUIRE(ins.error->kind == "parse");
        REQUIRE_FALSE(ins.diagnostics.empty());
        REQUIRE(ins.diagnostics[0].span.has_value());

        fs::path          out_stl = tmp.path / "syntax.stl";
        PnpScadEvalResult ev      = runner.evaluate(PnpScadInput::from_file(bad_path), PnpScadEvalOptions {}, out_stl);
        REQUIRE_FALSE(ev.ok);
        REQUIRE(ev.error.has_value());
        REQUIRE(ev.error->kind == "parse");
        REQUIRE_FALSE(ev.diagnostics.empty());
        REQUIRE(ev.diagnostics[0].span.has_value());
        REQUIRE_FALSE(fs::exists(out_stl));
    }

    SECTION("external_include.scad is refused by DenyAllResolver")
    {
        fs::path          inc_path = scad_fixture("external_include.scad");
        fs::path          out_stl  = tmp.path / "inc.stl";
        PnpScadEvalResult ev       = runner.evaluate(PnpScadInput::from_file(inc_path), PnpScadEvalOptions {}, out_stl);
        REQUIRE_FALSE(ev.ok);
        REQUIRE(ev.error.has_value());
        REQUIRE(ev.error->kind == "external_resource_denied");
        REQUIRE_FALSE(fs::exists(out_stl));
    }
}

TEST_CASE("PnpScadRunner terminates child process tree promptly on timeout and cancellation", "[pnp][scad]")
{
    ScopedTempDir tmp;

#ifdef _WIN32
    fs::path                 shell_exe = "C:\\Windows\\System32\\cmd.exe";
    std::vector<std::string> sleep_args { "/c", "ping -n 30 127.0.0.1 >nul" };
#else
    fs::path                 shell_exe = "/bin/sh";
    std::vector<std::string> sleep_args { "-c", "sleep 30" };
#endif

    SECTION("wall-clock timeout kills child tree promptly")
    {
        auto t0 = std::chrono::steady_clock::now();
        PnpScadRunner::ProcessResult r =
            PnpScadRunner::run_process_supervised(shell_exe, sleep_args, nullptr, nullptr, 150);
        auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        REQUIRE(r.spawned);
        REQUIRE(r.timed_out);
        REQUIRE_FALSE(r.cancelled);
        REQUIRE(elapsed_ms < 5000);
    }

    SECTION("cancel token kills child tree promptly")
    {
        std::atomic<bool> cancel { false };
        std::thread       canceller([&cancel]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            cancel.store(true, std::memory_order_relaxed);
        });

        auto t0 = std::chrono::steady_clock::now();
        PnpScadRunner::ProcessResult r =
            PnpScadRunner::run_process_supervised(shell_exe, sleep_args, nullptr, &cancel, 15000);
        auto elapsed_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        canceller.join();

        REQUIRE(r.spawned);
        REQUIRE(r.cancelled);
        REQUIRE_FALSE(r.timed_out);
        REQUIRE(elapsed_ms < 5000);
    }

    SECTION("pre-cancelled token aborts evaluate without spawning or creating output")
    {
        fs::path cli = find_staged_pnp_cli();
        REQUIRE_FALSE(cli.empty());
        PnpScadRunner     runner(cli);
        std::atomic<bool> cancel { true };
        fs::path          out_stl = tmp.path / "cancelled.stl";
        PnpScadEvalResult res = runner.evaluate(
            PnpScadInput::from_text("cube([10,10,10]);", "cancel.scad"), PnpScadEvalOptions {}, out_stl, &cancel);
        REQUIRE_FALSE(res.ok);
        REQUIRE(res.cancelled);
        REQUIRE_FALSE(fs::exists(out_stl));
    }
}
