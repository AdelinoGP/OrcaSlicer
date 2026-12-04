#pragma once

// Unified modeless OpenSCAD Editor / Customizer dialog for the Design tab
// (UpstreamSyncMap ticket 28). Follows DesignTextDialog's modeless lifecycle:
// opened both when creating a new SCAD feature and when editing an existing
// `CadFeature::is_scad()` row. Evaluation runs off the wx main thread via
// `PnpScadRunner::evaluate` + `GeometryEngine::mesh_to_brep` under the 30 s
// deadline, with explicit Evaluate / Cancel Eval / Confirm / Cancel actions.

#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/PnpScadImportDialog.hpp"
#include "slic3r/GUI/PnpScadRunner.hpp"
#include "libslic3r/CAD/GeometryEngine.hpp"

#include <TopoDS_Shape.hxx>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>

class wxButton;
class wxNotebook;
class wxStaticText;
class wxTextCtrl;

namespace Slic3r {
namespace GUI {

class DesignScadDialog : public DPIDialog
{
public:
    struct Spec {
        std::string                        name;
        std::string                        source;
        std::map<std::string, std::string> params;
        double                             extrude_height{0.0};
        std::string                        source_path;
        double                             mesh_tolerance{0.01};
        double                             mesh_merge_angle{5.0};
    };

    struct EvalOutput {
        Spec                          spec;
        TopoDS_Shape                  shape;
        GeometryEngine::MeshBrepStats mesh_stats;
    };

    // `initial` reopens an existing SCAD feature; nullptr starts a new one.
    DesignScadDialog(wxWindow* parent, const Spec* initial = nullptr, bool has_initial_solid = false);
    ~DesignScadDialog() override;

    Spec current_spec() const;

    // Fires after a successful off-thread evaluation + mesh_to_brep conversion.
    // Return false (setting `error_out`) if downstream CadDocument recompute failed
    // so the dialog surfaces the error and keeps the previous valid state.
    std::function<bool(const EvalOutput& out, std::string& error_out)> on_evaluated;
    std::function<void()> on_accept;   // Confirm / OK
    std::function<void()> on_cancel;   // Cancel / Esc / Close

protected:
    void on_dpi_changed(const wxRect& suggested_rect) override;
    void on_sys_color_changed() override;

private:
    void run_inspect(bool preserve_current_overrides);
    void finish_inspect(PnpScadInspectResult res, std::string source_snapshot,
                        std::map<std::string, std::string> overrides_snapshot,
                        double extrude_snapshot, double tol_snapshot, double angle_snapshot);

    void start_evaluate();
    void cancel_worker();
    void finish_evaluate(PnpScadEvalResult eval_res,
                         Spec              spec_snapshot,
                         TopoDS_Shape      shape,
                         GeometryEngine::MeshBrepStats stats,
                         std::string       conversion_error);

    void on_import_file();
    void on_reload_file();
    void on_export_file();
    void update_source_path_ui();
    void set_busy(bool busy, const wxString& status_msg = wxEmptyString);
    void accept();
    void cancel();

    bool m_done{false};
    bool m_busy{false};
    bool m_has_valid_solid{false};

    std::string m_feature_name;
    std::string m_source_path;

    wxNotebook*          m_notebook{nullptr};
    ScadCustomizerPanel* m_customizer{nullptr};
    wxButton*            m_btn_refresh_params{nullptr};

    wxButton*            m_btn_import_file{nullptr};
    wxButton*            m_btn_reload_file{nullptr};
    wxButton*            m_btn_export_file{nullptr};
    wxStaticText*        m_source_path_lbl{nullptr};
    wxTextCtrl*          m_script_ctrl{nullptr};
    wxTextCtrl*          m_diagnostics_ctrl{nullptr};

    wxStaticText*        m_status_lbl{nullptr};
    wxButton*            m_btn_evaluate{nullptr};
    wxButton*            m_btn_cancel_eval{nullptr};
    wxButton*            m_btn_confirm{nullptr};
    wxButton*            m_btn_cancel{nullptr};

    std::atomic<bool>                  m_cancel_token{false};
    std::shared_ptr<std::atomic<bool>> m_alive;
    std::thread                        m_worker;
};

} // namespace GUI
} // namespace Slic3r
