#pragma once

// Shared OpenSCAD Customizer panel, diagnostic span formatting, and compact
// Prepare-tab .scad import dialog (UpstreamSyncMap ticket 28).
//
// Lives outside `GUI/CAD/` so Prepare-tab `.scad` import stays available even
// if `slic3r_cad` is disabled, while `DesignScadDialog` reuses `ScadCustomizerPanel`
// and the diagnostic helpers directly with zero duplication.

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/PnpScadRunner.hpp"
#include "libslic3r/Model.hpp"

#include <wx/panel.h>

#include <atomic>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <boost/filesystem/path.hpp>

class wxButton;
class wxCheckBox;
class wxChoice;
class wxListCtrl;
class wxScrolledWindow;
class wxSlider;
class wxSpinCtrlDouble;
class wxStaticText;
class wxTextCtrl;

namespace Slic3r {
namespace GUI {

class ProgressDialog;

struct ScadLineCol {
    size_t line{1};
    size_t col{1};
};

// Convert a UTF-8 byte offset in `utf8_src` to 1-based line and UTF-8 codepoint column.
ScadLineCol scad_byte_offset_to_line_col(const std::string& utf8_src, size_t byte_offset);

// Format `pnp_cli scad` error and diagnostics with 1-based line:col spans.
std::string scad_format_diagnostics(
    const std::string&                    utf8_src,
    const std::vector<PnpScadDiagnostic>& diagnostics,
    const std::optional<PnpScadError>&    error);

// Format a `PnpScadParamValue` as a valid OpenSCAD literal expression.
std::string scad_param_value_to_expr(const PnpScadParamValue& value);

// Generate a unique temporary `.stl` output path under the system temp directory.
boost::filesystem::path scad_make_temp_stl_path(const std::string& prefix);

// Reusable Customizer parameter editor panel shared by DesignScadDialog and
// PnpScadImportDialog.
class ScadCustomizerPanel : public wxPanel
{
public:
    ScadCustomizerPanel(wxWindow* parent,
                        bool      show_raw_overrides = true,
                        bool      show_mesh_settings = false);

    // Populate or rebuild controls from `specs` + `overrides` + optional extrude/mesh values.
    void set_schema(const std::vector<PnpScadParamSpec>&     specs,
                    const std::map<std::string, std::string>& overrides,
                    double                                    extrude_height_mm = 0.0,
                    double                                    mesh_tolerance    = 0.01,
                    double                                    mesh_merge_angle  = 5.0);

    // Collect `NAME -> EXPR` overrides (modified Customizer controls + raw table entries).
    std::map<std::string, std::string> collect_params() const;

    double extrude_height_mm() const;
    double mesh_tolerance() const;
    double mesh_merge_angle() const;

    void highlight_extrude_height(bool highlight);
    void set_controls_enabled(bool enabled);

private:
    struct ParamBinding {
        PnpScadParamSpec         spec;
        std::string              default_expr;
        bool                     initially_overridden{false};
        wxSlider*                slider{nullptr};
        wxTextCtrl*              text{nullptr};
        wxSpinCtrlDouble*        spin{nullptr};
        wxCheckBox*              check{nullptr};
        wxChoice*                choice{nullptr};
        std::vector<std::string> choice_exprs;
        double                   slider_min{0.0};
        double                   slider_step{1.0};
    };

    void rebuild_raw_list();
    void on_raw_set();
    void on_raw_remove();
    std::string read_binding_expr(const ParamBinding& b) const;

    bool m_show_raw_overrides{true};
    bool m_show_mesh_settings{false};

    wxScrolledWindow*                  m_scroll{nullptr};
    wxStaticText*                      m_empty_label{nullptr};
    wxStaticText*                      m_extrude_banner{nullptr};
    wxTextCtrl*                        m_extrude_height{nullptr};
    wxTextCtrl*                        m_mesh_tolerance{nullptr};
    wxTextCtrl*                        m_mesh_merge_angle{nullptr};
    wxListCtrl*                        m_raw_list{nullptr};
    wxTextCtrl*                        m_raw_name{nullptr};
    wxTextCtrl*                        m_raw_expr{nullptr};
    wxButton*                          m_raw_set_btn{nullptr};
    wxButton*                          m_raw_remove_btn{nullptr};

    std::vector<ParamBinding>          m_bindings;
    std::map<std::string, std::string> m_raw_overrides;
};

// Compact modal dialog used by Prepare-tab `File -> Import` / drag-and-drop when a
// `.scad` script declares Customizer parameters or returns `SCAD_NEEDS_EXTRUSION`.
class PnpScadImportDialog : public DPIDialog
{
public:
    PnpScadImportDialog(wxWindow*                            parent,
                        const boost::filesystem::path&       scad_path,
                        const std::string&                   source_text,
                        const std::vector<PnpScadParamSpec>& specs,
                        const boost::filesystem::path&       output_stl_path,
                        bool                                 needs_extrusion     = false,
                        const std::string&                   initial_diagnostics = {});
    ~PnpScadImportDialog() override;

    const PnpScadEvalResult& eval_result() const { return m_eval_result; }

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;
    void on_sys_color_changed() override;

private:
    void start_evaluate();
    void cancel_evaluate();
    void finish_evaluate(PnpScadEvalResult res);
    void set_busy(bool busy);

    boost::filesystem::path m_scad_path;
    std::string             m_source_text;
    boost::filesystem::path m_output_stl_path;

    ScadCustomizerPanel* m_customizer{nullptr};
    wxTextCtrl*          m_diagnostics{nullptr};
    wxStaticText*        m_status{nullptr};
    wxButton*            m_btn_import{nullptr};
    wxButton*            m_btn_cancel{nullptr};

    std::atomic<bool>              m_cancel_token{false};
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::thread                    m_worker;
    bool                           m_evaluating{false};
    PnpScadEvalResult              m_eval_result;
};

// Smart Prepare-tab `.scad` import entry point called from `Plater::priv::load_files`.
// Returns true if `out_model` was populated, false on user cancel or error.
bool load_scad_file_for_plater(wxWindow*                      parent,
                               const boost::filesystem::path& scad_path,
                               LoadStrategy                   strategy,
                               bool                           silence,
                               ProgressDialog*                progress_dlg,
                               bool&                          is_user_cancel,
                               Model&                         out_model,
                               std::string&                   error_out);

} // namespace GUI
} // namespace Slic3r
