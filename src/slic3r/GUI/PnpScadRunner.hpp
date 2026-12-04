#pragma once

// PnpScadRunner: shared subprocess client for `pnp_cli scad {inspect, eval}`
// and `capabilities.scad` capability parsing (UpstreamSyncMap ticket 27).
//
// Deliberately wx-free so it can run safely on background / MCP worker threads
// and be tested directly in `pnp_runtime_tests` without linking wxWidgets.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

namespace Slic3r {
namespace GUI {

struct PnpScadInput {
    // When `use_inline_source` is true, `source_text` is piped over stdin
    // (`--input -`); otherwise `file_path` is passed to `--input <path>`.
    bool                    use_inline_source { false };
    std::string             source_text;
    boost::filesystem::path file_path;
    // Optional diagnostic label (`--label`).
    std::string             label;

    static PnpScadInput from_text(std::string text, std::string label = {})
    {
        PnpScadInput in;
        in.use_inline_source = true;
        in.source_text       = std::move(text);
        in.label             = std::move(label);
        return in;
    }

    static PnpScadInput from_file(boost::filesystem::path path, std::string label = {})
    {
        PnpScadInput in;
        in.use_inline_source = false;
        in.file_path         = std::move(path);
        in.label             = std::move(label);
        return in;
    }
};

struct PnpScadParamOverride {
    std::string name;
    std::string expression;
};

struct PnpScadSpan {
    size_t start { 0 };
    size_t end { 0 };
};

struct PnpScadDiagnostic {
    std::string                stage;
    std::string                diag_class;
    std::string                code;
    std::string                message;
    std::optional<PnpScadSpan> span;
};

struct PnpScadError {
    std::string                code;
    std::string                kind;
    std::optional<std::string> parameter;
    std::string                message;
};

struct PnpScadParamValue {
    enum class Type { Number, Bool, Text, Vector };

    Type                type { Type::Number };
    double              number_val { 0.0 };
    bool                bool_val { false };
    std::string         text_val;
    std::vector<double> vector_val;
};

struct PnpScadDropdownChoice {
    PnpScadParamValue value;
    std::string       label;
};

struct PnpScadParamControl {
    enum class Kind { Number, Slider, Checkbox, Text, Dropdown, Vector };

    Kind                               kind { Kind::Number };
    double                             min_value { 0.0 };
    std::optional<double>              step_value;
    double                             max_value { 0.0 };
    std::optional<uint32_t>            max_length;
    std::vector<PnpScadDropdownChoice> choices;
    size_t                             vector_length { 0 };
};

struct PnpScadParamSpec {
    std::string                name;
    std::optional<std::string> group;
    std::optional<std::string> description;
    PnpScadParamValue          default_value;
    PnpScadParamControl        control;
};

struct PnpScadEngineInfo {
    std::string                name;
    std::string                version;
    std::string                revision;
    std::optional<std::string> patch_digest;
    std::string                backend;
};

struct PnpScadInspectResult {
    bool                            ok { false };
    bool                            cancelled { false };
    bool                            timed_out { false };
    int                             exit_code { -1 };
    std::string                     schema_version;
    std::optional<PnpScadEngineInfo> engine;
    std::vector<PnpScadParamSpec>   params;
    std::vector<PnpScadDiagnostic>  diagnostics;
    std::optional<PnpScadError>     error;
};

struct PnpScadEvalOptions {
    std::vector<PnpScadParamOverride> params;
    std::optional<double>             extrude_height_mm;
    // Empty = infer from output mesh path extension (else `stl`).
    std::string                       output_format;
    int                               timeout_ms { 30000 };
};

struct PnpScadEvalResult {
    bool                           ok { false };
    bool                           cancelled { false };
    bool                           timed_out { false };
    int                            exit_code { -1 };
    std::string                    schema_version;
    boost::filesystem::path        output_path;
    std::string                    format;
    size_t                         mesh_count { 0 };
    size_t                         total_vertices { 0 };
    size_t                         total_triangles { 0 };
    std::vector<PnpScadDiagnostic> diagnostics;
    std::optional<PnpScadError>    error;
};

class PnpScadRunner
{
public:
    static constexpr int SUPPORTED_SCAD_SCHEMA_MAJOR = 1;
    static constexpr int DEFAULT_TIMEOUT_MS          = 30000;

    explicit PnpScadRunner(boost::filesystem::path cli_path);

    const boost::filesystem::path& cli_path() const { return m_cli_path; }

    // Inspect top-level Customizer parameters via `pnp_cli scad inspect`.
    // Enforces `timeout_ms` wall-clock deadline and `cancel_token`, terminating
    // the child process tree cleanly on timeout or cancellation.
    PnpScadInspectResult inspect(
        const PnpScadInput      &input,
        const std::atomic<bool> *cancel_token = nullptr,
        int                      timeout_ms   = DEFAULT_TIMEOUT_MS) const;

    // Evaluate a SCAD script into `output_mesh_path` via `pnp_cli scad eval`.
    // Never leaves a partial file at `output_mesh_path` on failure, cancel, or timeout.
    PnpScadEvalResult evaluate(
        const PnpScadInput            &input,
        const PnpScadEvalOptions      &options,
        const boost::filesystem::path &output_mesh_path,
        const std::atomic<bool>       *cancel_token = nullptr) const;

    // Parse `capabilities.scad` from a `pnp_cli module config-schema` JSON document.
    // Defaults to `false` when `capabilities` or `capabilities.scad` is absent or invalid.
    static bool parse_scad_capability_from_schema_json(const std::string &schema_json);

    // Run `pnp_cli module config-schema` against `cli_path` and report whether
    // `capabilities.scad` is true. Useful in headless tests without wxWidgets.
    static bool probe_scad_capability(
        const boost::filesystem::path &cli_path,
        const boost::filesystem::path &module_dir,
        std::string                   *error_out  = nullptr,
        int                            timeout_ms = DEFAULT_TIMEOUT_MS);

    // Low-level supervised execution helper exposed for process-tree kill testing.
    struct ProcessResult {
        bool        spawned { false };
        bool        cancelled { false };
        bool        timed_out { false };
        int         exit_code { -1 };
        std::string stdout_data;
        std::string stderr_data;
        std::string spawn_error;
    };

    static ProcessResult run_process_supervised(
        const boost::filesystem::path  &executable,
        const std::vector<std::string> &args,
        const std::string              *stdin_data,
        const std::atomic<bool>        *cancel_token,
        int                             timeout_ms);

private:
    boost::filesystem::path m_cli_path;
};

} // namespace GUI
} // namespace Slic3r
