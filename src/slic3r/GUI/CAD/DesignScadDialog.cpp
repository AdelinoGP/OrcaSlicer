#include "slic3r/GUI/CAD/DesignScadDialog.hpp"

#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/PnpBackend.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/Utils.hpp"

#include <wx/button.h>
#include <wx/filedlg.h>
#include <wx/notebook.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <boost/filesystem.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace fs = boost::filesystem;

namespace Slic3r {
namespace GUI {

namespace {

constexpr const char* kDefaultStarterScript =
    "// Parametric OpenSCAD feature\n"
    "/* [Dimensions] */\n"
    "width = 30; // [5:1:200]\n"
    "depth = 20; // [5:1:200]\n"
    "height = 15; // [2:1:200]\n"
    "\n"
    "cube([width, depth, height]);\n";

bool read_utf8_file(const fs::path& p, std::string& out, std::string& err)
{
    boost::nowide::ifstream ifs(p.string(), std::ios::binary);
    if (!ifs) {
        err = "Could not open file for reading: " + p.string();
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    if (ifs.bad()) {
        err = "Failed while reading file: " + p.string();
        return false;
    }
    out = oss.str();
    return true;
}

bool write_utf8_file(const fs::path& p, const std::string& text, std::string& err)
{
    boost::nowide::ofstream ofs(p.string(), std::ios::binary | std::ios::trunc);
    if (!ofs) {
        err = "Could not open file for writing: " + p.string();
        return false;
    }
    ofs.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!ofs) {
        err = "Failed while writing file: " + p.string();
        return false;
    }
    return true;
}

} // namespace

DesignScadDialog::DesignScadDialog(wxWindow* parent, const Spec* initial, bool has_initial_solid)
    : DPIDialog(parent, wxID_ANY, _L("OpenSCAD Feature"),
                wxDefaultPosition, wxSize(600, 620),
                wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_has_valid_solid(has_initial_solid)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    const Spec seed = initial ? *initial : Spec{
        /*name=*/{},
        /*source=*/kDefaultStarterScript,
        /*params=*/{},
        /*extrude_height=*/0.0,
        /*source_path=*/{},
        /*mesh_tolerance=*/0.01,
        /*mesh_merge_angle=*/5.0
    };
    m_feature_name = seed.name;
    m_source_path  = seed.source_path;

    auto* root = new wxBoxSizer(wxVERTICAL);

    m_notebook = new wxNotebook(this, wxID_ANY);

    // --- Tab 1: Parameters (Customizer + Extrude Height + Raw Overrides + Mesh -> B-rep) ---
    auto* params_page = new wxPanel(m_notebook, wxID_ANY);
    auto* params_sz   = new wxBoxSizer(wxVERTICAL);

    m_customizer = new ScadCustomizerPanel(params_page, /*show_raw_overrides=*/true, /*show_mesh_settings=*/true);
    m_customizer->set_schema({}, seed.params, seed.extrude_height, seed.mesh_tolerance, seed.mesh_merge_angle);
    params_sz->Add(m_customizer, 1, wxEXPAND | wxALL, 2);

    auto* params_bar = new wxBoxSizer(wxHORIZONTAL);
    m_btn_refresh_params = new wxButton(params_page, wxID_ANY, _L("Refresh Parameters"));
    m_btn_refresh_params->SetToolTip(_L("Re-parse the OpenSCAD script to refresh Customizer controls."));
    m_btn_refresh_params->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { run_inspect(true); });
    params_bar->Add(m_btn_refresh_params, 0, wxALIGN_CENTER_VERTICAL);
    params_bar->AddStretchSpacer(1);
    params_sz->Add(params_bar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    params_page->SetSizer(params_sz);

    // --- Tab 2: Script (Source Editor + File Actions + Diagnostics) ---
    auto* script_page = new wxPanel(m_notebook, wxID_ANY);
    auto* script_sz   = new wxBoxSizer(wxVERTICAL);

    auto* file_bar = new wxBoxSizer(wxHORIZONTAL);
    m_btn_import_file = new wxButton(script_page, wxID_ANY, _L("Import .scad…"));
    m_btn_reload_file = new wxButton(script_page, wxID_ANY, _L("Reload from disk"));
    m_btn_export_file = new wxButton(script_page, wxID_ANY, _L("Export .scad…"));
    m_btn_import_file->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_import_file(); });
    m_btn_reload_file->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_reload_file(); });
    m_btn_export_file->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_export_file(); });
    file_bar->Add(m_btn_import_file, 0, wxRIGHT, 6);
    file_bar->Add(m_btn_reload_file, 0, wxRIGHT, 6);
    file_bar->Add(m_btn_export_file, 0, wxRIGHT, 8);
    m_source_path_lbl = new wxStaticText(script_page, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
    file_bar->Add(m_source_path_lbl, 1, wxALIGN_CENTER_VERTICAL);
    script_sz->Add(file_bar, 0, wxEXPAND | wxALL, 6);

    wxFont mono(10, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
    m_script_ctrl = new wxTextCtrl(script_page, wxID_ANY, wxString::FromUTF8(seed.source),
                                   wxDefaultPosition, wxDefaultSize,
                                   wxTE_MULTILINE | wxTE_DONTWRAP | wxTE_RICH2);
    m_script_ctrl->SetFont(mono);
    script_sz->Add(m_script_ctrl, 3, wxEXPAND | wxLEFT | wxRIGHT, 6);

    auto* diag_lbl = new wxStaticText(script_page, wxID_ANY, _L("Diagnostics:"));
    script_sz->Add(diag_lbl, 0, wxLEFT | wxRIGHT | wxTOP, 6);
    m_diagnostics_ctrl = new wxTextCtrl(script_page, wxID_ANY, wxEmptyString,
                                        wxDefaultPosition, wxSize(-1, 100),
                                        wxTE_MULTILINE | wxTE_READONLY | wxHSCROLL);
    m_diagnostics_ctrl->SetFont(mono);
    script_sz->Add(m_diagnostics_ctrl, 1, wxEXPAND | wxALL, 6);
    script_page->SetSizer(script_sz);

    m_notebook->AddPage(params_page, _L("Parameters"), true);
    m_notebook->AddPage(script_page, _L("Script"), false);
    // Refresh Customizer automatically when switching from Script back to Parameters.
    m_notebook->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [this](wxBookCtrlEvent& e) {
        if (e.GetSelection() == 0 && !m_busy)
            run_inspect(true);
        e.Skip();
    });
    root->Add(m_notebook, 1, wxEXPAND | wxALL, 6);

    // --- Status & Action Row ---
    m_status_lbl = new wxStaticText(this, wxID_ANY,
        has_initial_solid ? _L("Edit parameters or script, then click Evaluate to update the body.")
                          : _L("Import or edit an OpenSCAD script, then click Evaluate."));
    root->Add(m_status_lbl, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    auto* action_row = new wxBoxSizer(wxHORIZONTAL);
    m_btn_evaluate    = new wxButton(this, wxID_ANY, _L("Evaluate"));
    m_btn_cancel_eval = new wxButton(this, wxID_ANY, _L("Cancel Eval"));
    m_btn_confirm     = new wxButton(this, wxID_OK, _L("Confirm"));
    m_btn_cancel      = new wxButton(this, wxID_CANCEL, _L("Cancel"));

    m_btn_cancel_eval->Enable(false);
    m_btn_confirm->Enable(m_has_valid_solid);

    m_btn_evaluate->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_evaluate(); });
    m_btn_cancel_eval->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { cancel_worker(); });
    m_btn_confirm->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { accept(); });
    m_btn_cancel->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { cancel(); });

    action_row->Add(m_btn_evaluate, 0, wxRIGHT, 6);
    action_row->Add(m_btn_cancel_eval, 0, wxRIGHT, 12);
    action_row->AddStretchSpacer(1);
    action_row->Add(m_btn_confirm, 0, wxRIGHT, 6);
    action_row->Add(m_btn_cancel, 0);
    root->Add(action_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent&) { cancel(); });
    Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& e) {
        if (e.GetKeyCode() == WXK_ESCAPE) {
            if (m_busy) cancel_worker();
            else        cancel();
        } else {
            e.Skip();
        }
    });

    SetSizer(root);
    SetMinSize(FromDIP(wxSize(520, 500)));
    SetSize(FromDIP(wxSize(600, 620)));
    if (parent != nullptr) {
        const wxRect pr = parent->GetScreenRect();
        const int em = em_unit();
        SetPosition(wxPoint(std::max(pr.GetLeft(), pr.GetRight() - GetSize().x - 2 * em), pr.GetTop() + 6 * em));
    } else {
        CenterOnParent();
    }

    update_source_path_ui();
    wxGetApp().UpdateDlgDarkUI(this);

    // Populate initial Customizer parameters asynchronously (fast, read-only inspect).
    run_inspect(true);
}

DesignScadDialog::~DesignScadDialog()
{
    m_alive->store(false, std::memory_order_release);
    m_cancel_token.store(true, std::memory_order_release);
    if (m_worker.joinable())
        m_worker.join();
}

void DesignScadDialog::on_dpi_changed(const wxRect&) { Layout(); }
void DesignScadDialog::on_sys_color_changed() { wxGetApp().UpdateDlgDarkUI(this); }

DesignScadDialog::Spec DesignScadDialog::current_spec() const
{
    Spec sp;
    sp.name             = m_feature_name;
    sp.source           = std::string(m_script_ctrl->GetValue().ToUTF8().data());
    sp.params           = m_customizer->collect_params();
    sp.extrude_height   = m_customizer->extrude_height_mm();
    sp.source_path      = m_source_path;
    sp.mesh_tolerance   = m_customizer->mesh_tolerance();
    sp.mesh_merge_angle = m_customizer->mesh_merge_angle();
    return sp;
}

void DesignScadDialog::update_source_path_ui()
{
    const bool has_path = !m_source_path.empty();
    if (m_btn_reload_file)
        m_btn_reload_file->Enable(has_path && !m_busy);
    if (m_source_path_lbl) {
        m_source_path_lbl->SetLabel(has_path ? wxString::FromUTF8(m_source_path) : _L("(inline script)"));
        m_source_path_lbl->SetToolTip(has_path ? wxString::FromUTF8(m_source_path) : wxString());
    }
}

void DesignScadDialog::set_busy(bool busy, const wxString& status_msg)
{
    m_busy = busy;
    m_customizer->set_controls_enabled(!busy);
    if (m_btn_refresh_params) m_btn_refresh_params->Enable(!busy);
    if (m_btn_import_file)    m_btn_import_file->Enable(!busy);
    if (m_btn_reload_file)    m_btn_reload_file->Enable(!busy && !m_source_path.empty());
    if (m_btn_export_file)    m_btn_export_file->Enable(!busy);
    if (m_script_ctrl)        m_script_ctrl->SetEditable(!busy);
    if (m_btn_evaluate)       { m_btn_evaluate->Enable(!busy); m_btn_evaluate->Refresh(); }
    if (m_btn_cancel_eval)    { m_btn_cancel_eval->Enable(busy); m_btn_cancel_eval->Refresh(); }
    if (m_btn_confirm)        { m_btn_confirm->Enable(!busy && m_has_valid_solid); m_btn_confirm->Refresh(); }
    if (!status_msg.empty() && m_status_lbl)
        m_status_lbl->SetLabel(status_msg);
}

void DesignScadDialog::run_inspect(bool preserve_current_overrides)
{
    if (m_busy)
        return;
    if (!PnpBackend::get().available() || !PnpBackend::get().scad_available()) {
        m_diagnostics_ctrl->SetValue(_L("OpenSCAD support is not available in the configured pnp_cli backend."));
        return;
    }
    if (m_worker.joinable())
        m_worker.join();

    const Spec snap = current_spec();
    const std::map<std::string, std::string> overrides = preserve_current_overrides ? snap.params : std::map<std::string, std::string>{};
    const fs::path cli_path = PnpBackend::get().cli_path();
    const std::string label = !snap.source_path.empty() ? fs::path(snap.source_path).filename().string() : std::string("<inline.scad>");

    m_cancel_token.store(false, std::memory_order_release);
    set_busy(true, _L("Inspecting OpenSCAD parameters…"));

    auto alive = m_alive;
    m_worker = std::thread([this, alive, cli_path, snap, overrides, label]() {
        PnpScadRunner runner(cli_path);
        PnpScadInspectResult res = runner.inspect(
            PnpScadInput::from_text(snap.source, label),
            &m_cancel_token, PnpScadRunner::DEFAULT_TIMEOUT_MS);
        if (!alive->load(std::memory_order_acquire))
            return;
        CallAfter([this, alive, res = std::move(res), snap, overrides]() mutable {
            if (!alive->load(std::memory_order_acquire))
                return;
            finish_inspect(std::move(res), snap.source, overrides,
                           snap.extrude_height, snap.mesh_tolerance, snap.mesh_merge_angle);
        });
    });
}

void DesignScadDialog::finish_inspect(PnpScadInspectResult               res,
                                      std::string                        source_snapshot,
                                      std::map<std::string, std::string> overrides_snapshot,
                                      double                             extrude_snapshot,
                                      double                             tol_snapshot,
                                      double                             angle_snapshot)
{
    if (m_worker.joinable())
        m_worker.join();
    set_busy(false);

    if (res.cancelled) {
        m_status_lbl->SetLabel(_L("Inspection cancelled."));
        return;
    }

    const std::string diag = scad_format_diagnostics(source_snapshot, res.diagnostics, res.error);
    if (res.ok) {
        m_customizer->set_schema(res.params, overrides_snapshot, extrude_snapshot, tol_snapshot, angle_snapshot);
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(diag));
        m_status_lbl->SetLabel(res.params.empty()
            ? _L("Ready — no Customizer parameters declared. Click Evaluate to build geometry.")
            : wxString::Format(_L("Loaded %d Customizer parameter(s). Click Evaluate to build geometry."),
                               static_cast<int>(res.params.size())));
    } else {
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(diag));
        m_status_lbl->SetLabel(_L("Script has errors — see Diagnostics in the Script tab."));
        m_notebook->SetSelection(1);
    }
    Layout();
}

void DesignScadDialog::start_evaluate()
{
    if (m_busy)
        return;
    if (!PnpBackend::get().available() || !PnpBackend::get().scad_available()) {
        m_status_lbl->SetLabel(_L("OpenSCAD is unavailable in the configured pnp_cli."));
        return;
    }
    if (m_worker.joinable())
        m_worker.join();

    const Spec snap = current_spec();
    const fs::path cli_path = PnpBackend::get().cli_path();
    const std::string label = !snap.source_path.empty() ? fs::path(snap.source_path).filename().string() : std::string("<inline.scad>");

    PnpScadEvalOptions opts;
    for (const auto& kv : snap.params)
        opts.params.push_back({kv.first, kv.second});
    if (snap.extrude_height > 0.0)
        opts.extrude_height_mm = snap.extrude_height;
    opts.output_format = "stl";
    opts.timeout_ms    = PnpScadRunner::DEFAULT_TIMEOUT_MS;

    m_cancel_token.store(false, std::memory_order_release);
    m_customizer->highlight_extrude_height(false);
    set_busy(true, _L("Evaluating OpenSCAD script and building B-rep solid…"));

    auto alive = m_alive;
    m_worker = std::thread([this, alive, cli_path, snap, label, opts]() {
        const fs::path temp_stl = scad_make_temp_stl_path("orca_scad_design");
        ScopeGuard cleanup_temp([&temp_stl]() {
            boost::system::error_code ec;
            fs::remove(temp_stl, ec);
        });

        PnpScadRunner runner(cli_path);
        PnpScadEvalResult eval_res = runner.evaluate(
            PnpScadInput::from_text(snap.source, label), opts, temp_stl, &m_cancel_token);

        TopoDS_Shape shape;
        GeometryEngine::MeshBrepStats stats;
        std::string conv_err;

        if (eval_res.ok && !m_cancel_token.load(std::memory_order_acquire)) {
            TriangleMesh mesh;
            if (!mesh.ReadSTLFile(temp_stl.string().c_str())) {
                conv_err = "Failed to read evaluated STL mesh from pnp_cli.";
            } else if (mesh.its.indices.empty()) {
                conv_err = "Evaluated OpenSCAD mesh contains no triangles.";
            } else {
                try {
                    shape = GeometryEngine::mesh_to_brep(mesh.its, snap.mesh_tolerance, snap.mesh_merge_angle, stats);
                    if (shape.IsNull())
                        conv_err = "Mesh -> B-rep conversion produced no geometry.";
                } catch (const std::exception& e) {
                    conv_err = std::string("Mesh -> B-rep conversion failed: ") + (*e.what() ? e.what() : "OCCT failure");
                }
            }
        }

        if (!alive->load(std::memory_order_acquire))
            return;
        CallAfter([this, alive, eval_res = std::move(eval_res), snap, shape, stats, conv_err = std::move(conv_err)]() mutable {
            if (!alive->load(std::memory_order_acquire))
                return;
            finish_evaluate(std::move(eval_res), std::move(snap), shape, stats, std::move(conv_err));
        });
    });
}

void DesignScadDialog::cancel_worker()
{
    m_cancel_token.store(true, std::memory_order_release);
    if (m_status_lbl)
        m_status_lbl->SetLabel(_L("Cancelling…"));
}

void DesignScadDialog::finish_evaluate(PnpScadEvalResult             eval_res,
                                       Spec                          spec_snapshot,
                                       TopoDS_Shape                  shape,
                                       GeometryEngine::MeshBrepStats stats,
                                       std::string                   conversion_error)
{
    if (m_worker.joinable())
        m_worker.join();
    set_busy(false);

    if (eval_res.cancelled) {
        m_status_lbl->SetLabel(_L("Evaluation cancelled — previous body preserved."));
        return;
    }

    std::string diag = scad_format_diagnostics(spec_snapshot.source, eval_res.diagnostics, eval_res.error);

    if (!eval_res.ok) {
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(diag));
        const bool needs_ext = eval_res.error && eval_res.error->code == "SCAD_NEEDS_EXTRUSION";
        m_customizer->highlight_extrude_height(needs_ext);
        if (needs_ext) {
            m_notebook->SetSelection(0);
            m_status_lbl->SetLabel(_L("2D script requires Extrude Height (mm) — set it on Parameters and re-evaluate."));
        } else {
            m_notebook->SetSelection(1);
            m_status_lbl->SetLabel(eval_res.timed_out
                ? _L("Evaluation timed out (30 s limit) — previous body preserved.")
                : _L("OpenSCAD evaluation failed — see Diagnostics (previous body preserved)."));
        }
        return;
    }

    if (!conversion_error.empty() || shape.IsNull()) {
        if (!diag.empty()) diag += "\n";
        diag += conversion_error;
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(diag));
        m_notebook->SetSelection(1);
        m_status_lbl->SetLabel(wxString::FromUTF8(conversion_error));
        return;
    }

    // Commit evaluated solid into the Design document (recomputes downstream features transactionally).
    std::string recompute_err;
    if (on_evaluated) {
        EvalOutput out{spec_snapshot, shape, stats};
        if (!on_evaluated(out, recompute_err)) {
            if (!diag.empty()) diag += "\n";
            diag += "Downstream recompute failed (rolled back): " + recompute_err;
            m_diagnostics_ctrl->SetValue(wxString::FromUTF8(diag));
            m_notebook->SetSelection(1);
            m_status_lbl->SetLabel(wxString::Format(_L("Downstream recompute failed: %s"), wxString::FromUTF8(recompute_err)));
            return;
        }
    }

    m_has_valid_solid = true;
    m_btn_confirm->Enable(true);

    std::ostringstream summary;
    if (stats.is_solid) {
        summary << "Solid: " << stats.kept_tris << " tris -> " << stats.faces_final
                << " faces, volume " << std::fixed << std::setprecision(2) << stats.volume << " mm^3";
    } else {
        summary << "Warning: open shell (not watertight) — boundary edges: " << stats.boundary_edges
                << ", non-manifold edges: " << stats.nonmanifold_edges
                << ", " << stats.kept_tris << " tris -> " << stats.faces_final << " faces";
    }
    if (!diag.empty())
        diag += "\n";
    diag += summary.str();
    m_diagnostics_ctrl->SetValue(wxString::FromUTF8(diag));
    m_status_lbl->SetLabel(wxString::FromUTF8(summary.str()));
}

void DesignScadDialog::on_import_file()
{
    if (m_busy)
        return;
    wxFileDialog dlg(this, _L("Import OpenSCAD Script"), wxEmptyString, wxEmptyString,
                     _L("OpenSCAD files (*.scad)|*.scad|All files|*.*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;
    const fs::path p = fs::path(std::string(dlg.GetPath().ToUTF8().data()));
    std::string content, err;
    if (!read_utf8_file(p, content, err)) {
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(err));
        m_status_lbl->SetLabel(wxString::FromUTF8(err));
        return;
    }
    m_source_path  = p.string();
    m_feature_name = p.stem().string();
    m_script_ctrl->SetValue(wxString::FromUTF8(content));
    update_source_path_ui();
    run_inspect(/*preserve_current_overrides=*/false);
}

void DesignScadDialog::on_reload_file()
{
    if (m_busy || m_source_path.empty())
        return;
    std::string content, err;
    if (!read_utf8_file(fs::path(m_source_path), content, err)) {
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(err));
        m_status_lbl->SetLabel(wxString::FromUTF8(err));
        return;
    }
    m_script_ctrl->SetValue(wxString::FromUTF8(content));
    run_inspect(/*preserve_current_overrides=*/true);
}

void DesignScadDialog::on_export_file()
{
    if (m_busy)
        return;
    const std::string def_name = !m_source_path.empty()
        ? fs::path(m_source_path).filename().string()
        : (!m_feature_name.empty() ? (m_feature_name + ".scad") : std::string("model.scad"));
    wxFileDialog dlg(this, _L("Export OpenSCAD Script"), wxEmptyString, wxString::FromUTF8(def_name),
                     _L("OpenSCAD files (*.scad)|*.scad|All files|*.*"),
                     wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK)
        return;
    const fs::path p = fs::path(std::string(dlg.GetPath().ToUTF8().data()));
    std::string err;
    const std::string text(m_script_ctrl->GetValue().ToUTF8().data());
    if (!write_utf8_file(p, text, err)) {
        m_diagnostics_ctrl->SetValue(wxString::FromUTF8(err));
        m_status_lbl->SetLabel(wxString::FromUTF8(err));
        return;
    }
    m_status_lbl->SetLabel(wxString::Format(_L("Exported script to %s"), from_path(p.filename())));
}

void DesignScadDialog::accept()
{
    if (m_done || m_busy || !m_has_valid_solid)
        return;
    m_done = true;
    if (on_accept)
        on_accept();
}

void DesignScadDialog::cancel()
{
    if (m_done)
        return;
    m_done = true;
    m_alive->store(false, std::memory_order_release);
    m_cancel_token.store(true, std::memory_order_release);
    if (on_cancel)
        on_cancel();
}

} // namespace GUI
} // namespace Slic3r
