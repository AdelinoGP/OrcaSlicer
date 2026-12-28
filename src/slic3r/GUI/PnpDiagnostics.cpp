// PNP fork (PnpModularFrontendMap ticket 12): native diagnostics UI.

#include "PnpDiagnostics.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "Plater.hpp"
#include "PnpBackend.hpp"
#include "PnpDiagnosticsCore.hpp"
#include "PnpPluginManager.hpp"
#include "PnpSupportPreview.hpp"
#include "Widgets/WebView.hpp"

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <boost/process.hpp>
#ifdef _WIN32
#include <boost/process/windows.hpp>
#endif

#include <wx/button.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/utils.h>
#include <wx/webview.h>

namespace bp = boost::process;
namespace fs = boost::filesystem;

namespace Slic3r { namespace GUI {

namespace {

std::string g_last_report_path;

bool read_file_bytes(const fs::path& path, std::string& out)
{
    boost::nowide::ifstream in(path.string().c_str(), std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool write_file_bytes(const fs::path& path, const std::string& data)
{
    boost::nowide::ofstream out(path.string().c_str(), std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return bool(out);
}

std::string temp_dir_string()
{
    return wxStandardPaths::Get().GetTempDir().ToUTF8().data();
}

std::string file_url_for(const fs::path& path)
{
    std::string generic = path.generic_string();
    if (generic.empty() || generic.front() != '/')
        generic = "/" + generic;
    return "file://" + generic;
}

} // namespace

const std::string& pnp_last_slicer_report_path()
{
    return g_last_report_path;
}

void pnp_set_last_slicer_report_path(const std::string& path)
{
    g_last_report_path = path;
}

void pnp_open_diagnostics_dialog(wxWindow* parent)
{
    PnpDiagnosticsDialog dlg(parent);
    dlg.ShowModal();
}

PnpDiagnosticsDialog::PnpDiagnosticsDialog(wxWindow* parent)
    : wxDialog(parent,
               wxID_ANY,
               _L("PNP Diagnostics & Slicer Report"),
               wxDefaultPosition,
               wxSize(1060, 760),
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
{
    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* top = new wxBoxSizer(wxHORIZONTAL);
    auto* report_lbl = new wxStaticText(this, wxID_ANY, _L("Slice report:"));
    m_report_path = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(g_last_report_path));
    auto* btn_browse = new wxButton(this, wxID_ANY, _L("Load Report..."));
    auto* btn_reload = new wxButton(this, wxID_ANY, _L("Reload Last"));
    top->Add(report_lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    top->Add(m_report_path, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    top->Add(btn_browse, 0, wxRIGHT, 6);
    top->Add(btn_reload, 0);
    root->Add(top, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 10);

    auto* actions = new wxBoxSizer(wxHORIZONTAL);
    auto* btn_diagnose = new wxButton(this, wxID_ANY, _L("Run Module Diagnose"));
    auto* btn_visual = new wxButton(this, wxID_ANY, _L("Run Visual Debug (current plate/layer)"));
    auto* layer_lbl = new wxStaticText(this, wxID_ANY, _L("Layer:"));
    m_layer_index = new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxSize(90, -1), wxSP_ARROW_KEYS, 0, 100000, 0);
    auto* btn_preview_ir = new wxButton(this, wxID_ANY, _L("Load Preview-IR Overlays..."));
    actions->Add(btn_diagnose, 0, wxRIGHT, 6);
    actions->Add(btn_visual, 0, wxRIGHT, 6);
    actions->Add(layer_lbl, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    actions->Add(m_layer_index, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    actions->Add(btn_preview_ir, 0);
    root->Add(actions, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);

    m_browser = WebView::CreateWebView(this, "about:blank");
    if (m_browser != nullptr) {
        m_browser->Bind(wxEVT_WEBVIEW_NAVIGATING, &PnpDiagnosticsDialog::on_navigation_request, this);
        root->Add(m_browser, 1, wxEXPAND | wxALL, 10);
    } else {
        root->Add(new wxStaticText(this, wxID_ANY,
                                   _L("WebView is unavailable on this system; diagnostics cannot be rendered.")),
                  1, wxEXPAND | wxALL, 16);
    }

    auto* status_row = new wxBoxSizer(wxHORIZONTAL);
    m_status = new wxStaticText(this, wxID_ANY, _L("Ready."));
    status_row->Add(m_status, 1, wxALIGN_CENTER_VERTICAL);
    root->Add(status_row, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);

    auto* btn_row = new wxBoxSizer(wxHORIZONTAL);
    m_btn_open_browser = new wxButton(this, wxID_ANY, _L("Open in System Browser"));
    auto* close_btn = new wxButton(this, wxID_CLOSE, _L("Close"));
    btn_row->Add(m_btn_open_browser, 0, wxRIGHT, 8);
    btn_row->AddStretchSpacer();
    btn_row->Add(close_btn, 0);
    root->Add(btn_row, 0, wxEXPAND | wxALL, 10);

    btn_browse->Bind(wxEVT_BUTTON, &PnpDiagnosticsDialog::on_load_report, this);
    btn_reload->Bind(wxEVT_BUTTON, &PnpDiagnosticsDialog::on_reload_last_report, this);
    btn_diagnose->Bind(wxEVT_BUTTON, &PnpDiagnosticsDialog::on_run_diagnose, this);
    btn_visual->Bind(wxEVT_BUTTON, &PnpDiagnosticsDialog::on_run_visual_debug, this);
    btn_preview_ir->Bind(wxEVT_BUTTON, &PnpDiagnosticsDialog::on_load_preview_ir, this);
    m_btn_open_browser->Bind(wxEVT_BUTTON, &PnpDiagnosticsDialog::on_open_in_browser, this);
    close_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_CLOSE); });

    SetSizer(root);
    CentreOnParent();

    if (!g_last_report_path.empty() && fs::exists(g_last_report_path)) {
        wxCommandEvent dummy;
        on_reload_last_report(dummy);
    } else
        set_html("<html><head><meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; style-src 'unsafe-inline'\"></head><body style=\"font-family:sans-serif;padding:16px\"><h2>PNP Diagnostics</h2>"
                 "<p>Open or reload a slicer report, run module diagnose, or run visual-debug for the current plate/layer.</p>"
                 "</body></html>");
}

void PnpDiagnosticsDialog::set_html(const std::string& html)
{
    m_current_html = html;
    if (m_browser != nullptr)
        m_browser->SetPage(wxString::FromUTF8(html), "about:blank");
}

bool PnpDiagnosticsDialog::run_cli_capture(const std::vector<std::string>& args,
                                           std::string& out_text,
                                           std::string& err_text,
                                           bool accept_exit_one)
{
    out_text.clear();
    err_text.clear();
    const PnpBackend& backend = PnpBackend::get();
    if (!backend.available()) {
        err_text = "pnp_cli backend is unavailable: " + backend.failure_reason();
        return false;
    }
    try {
        bp::ipstream out_stream;
        bp::ipstream err_stream;
        bp::child child(backend.cli_path().string(), bp::args(args),
                        bp::std_out > out_stream, bp::std_err > err_stream, bp::std_in < bp::null
#ifdef _WIN32
                        , bp::windows::create_no_window
#endif
                        , bp::limit_handles);
        std::ostringstream out_buf;
        std::ostringstream err_buf;
        std::thread err_reader([&err_stream, &err_buf]() { err_buf << err_stream.rdbuf(); });
        out_buf << out_stream.rdbuf();
        err_reader.join();
        child.wait();
        out_text = out_buf.str();
        err_text = err_buf.str();
        const int code = child.exit_code();
        // module diagnose exits 1 on error diagnostics but still prints JSON;
        // other commands must exit 0.
        return code == 0 || (accept_exit_one && code == 1);
    } catch (const std::exception& ex) {
        err_text = std::string("failed to spawn pnp_cli: ") + ex.what();
        return false;
    }
}

void PnpDiagnosticsDialog::on_navigation_request(wxWebViewEvent& evt)
{
    const std::string url = evt.GetURL().ToUTF8().data();
    if (url.empty() || url.rfind("about:", 0) == 0 || url.rfind("data:", 0) == 0)
        return;
    BOOST_LOG_TRIVIAL(warning) << "PnpDiagnosticsDialog: blocked navigation to " << url;
    evt.Veto();
}

void PnpDiagnosticsDialog::on_open_in_browser(wxCommandEvent&)
{
    if (m_current_html.empty()) {
        m_status->SetLabel(_L("Nothing to open yet."));
        return;
    }
    const fs::path path = fs::path(temp_dir_string()) / "pnp-diagnostics.html";
    if (!write_file_bytes(path, m_current_html)) {
        m_status->SetLabel(_L("Failed to write temporary diagnostics HTML."));
        return;
    }
    wxLaunchDefaultBrowser(wxString::FromUTF8(file_url_for(path)));
}

void PnpDiagnosticsDialog::on_load_report(wxCommandEvent&)
{
    wxFileDialog dlg(this, _L("Open slicer report HTML"), wxEmptyString, wxEmptyString,
                     "HTML files (*.html;*.htm)|*.html;*.htm|All files|*.*", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;
    m_report_path->SetValue(dlg.GetPath());
    std::string html;
    const fs::path path(dlg.GetPath().ToUTF8().data());
    if (!read_file_bytes(path, html)) {
        m_status->SetLabel(_L("Failed to read slicer report."));
        return;
    }
    set_html(html);
    m_status->SetLabel(wxString::FromUTF8("Loaded slicer report: " + path.string()));
}

void PnpDiagnosticsDialog::on_reload_last_report(wxCommandEvent&)
{
    const std::string raw_path = m_report_path->GetValue().ToUTF8().data();
    if (raw_path.empty()) {
        m_status->SetLabel(_L("No slicer report path is set; slice a plate or load a report file."));
        return;
    }
    std::string html;
    if (!read_file_bytes(fs::path(raw_path), html)) {
        m_status->SetLabel(wxString::FromUTF8("Report not found: " + raw_path));
        return;
    }
    set_html(html);
    m_status->SetLabel(wxString::FromUTF8("Showing slicer report: " + raw_path));
}

void PnpDiagnosticsDialog::on_run_diagnose(wxCommandEvent&)
{
    const PnpBackend& backend = PnpBackend::get();
    if (!backend.available()) {
        set_html(build_diagnose_html(PnpDiagnoseReport{ false, "pnp_cli backend is unavailable: " + backend.failure_reason() }));
        return;
    }
    m_status->SetLabel(_L("Running pnp_cli module diagnose..."));
    wxBusyCursor busy;
    std::vector<std::string> extra_dirs;
    for (const auto& dir : pnp_active_installed_plugin_dirs(pnp_default_plugins_root()))
        extra_dirs.push_back(dir.string());
    const std::vector<std::string> args = build_module_diagnose_args(backend.module_dir().string(), extra_dirs);
    std::string out_text, err_text;
    const bool spawned = run_cli_capture(args, out_text, err_text, /*accept_exit_one=*/true);
    if (!spawned) {
        set_html(build_diagnose_html(PnpDiagnoseReport{ false, err_text.empty() ? "module diagnose failed" : err_text }));
        m_status->SetLabel(_L("Module diagnose failed."));
        return;
    }
    PnpDiagnoseReport report = parse_module_diagnose_json(out_text);
    if (!report.ok && !err_text.empty())
        report.error += (report.error.empty() ? "" : " — ") + err_text;
    set_html(build_diagnose_html(report));
    m_status->SetLabel(wxString::FromUTF8(report.ok
        ? ("Module diagnose: " + std::string(report.pass ? "PASS" : "FAIL") + ", "
           + std::to_string(report.modules_loaded) + " module(s), "
           + std::to_string(report.diagnostics.size()) + " diagnostic(s).")
        : "Module diagnose output could not be parsed."));
}

void PnpDiagnosticsDialog::on_run_visual_debug(wxCommandEvent&)
{
    std::string gcode_path;
    if (Plater* plater = wxGetApp().plater()) {
        if (PartPlate* plate = plater->get_partplate_list().get_curr_plate()) {
            gcode_path = plate->get_tmp_gcode_path();
        }
    }
    std::string request_json;
    std::string error;
    const long long layer = m_layer_index->GetValue();
    if (!build_visual_debug_request_json(gcode_path, layer, 0.4, request_json, &error)) {
        set_html(build_visual_debug_html(PnpVisualDebugManifest{ false, error }));
        m_status->SetLabel(_L("Visual debug request is not available (slice the plate first)."));
        return;
    }
    if (!fs::exists(gcode_path)) {
        set_html(build_visual_debug_html(PnpVisualDebugManifest{ false, "sliced G-code does not exist at " + gcode_path }));
        m_status->SetLabel(_L("Visual debug needs a sliced plate."));
        return;
    }

    const PnpBackend& backend = PnpBackend::get();
    if (!backend.available()) {
        set_html(build_visual_debug_html(PnpVisualDebugManifest{ false, "pnp_cli backend is unavailable: " + backend.failure_reason() }));
        return;
    }

    m_status->SetLabel(_L("Running pnp_cli visual-debug..."));
    wxBusyCursor busy;
    const fs::path tmp_root = fs::path(temp_dir_string());
    const fs::path req_path = tmp_root / "pnp-visual-debug-request.json";
    const fs::path out_dir = tmp_root / "pnp-visual-debug";
    if (!write_file_bytes(req_path, request_json)) {
        set_html(build_visual_debug_html(PnpVisualDebugManifest{ false, "failed to write visual-debug request file" }));
        return;
    }
    const std::vector<std::string> args {
        "visual-debug",
        "--request", req_path.string(),
        "--output", out_dir.string(),
        "--overwrite",
    };
    std::string out_text, err_text;
    const bool spawned = run_cli_capture(args, out_text, err_text);
    if (!spawned) {
        set_html(build_visual_debug_html(PnpVisualDebugManifest{ false, err_text.empty() ? "visual-debug failed" : err_text }));
        m_status->SetLabel(_L("Visual debug failed."));
        return;
    }
    std::string manifest_text;
    if (!read_file_bytes(out_dir / "manifest.json", manifest_text)) {
        set_html(build_visual_debug_html(PnpVisualDebugManifest{ false, "visual-debug produced no manifest.json: " + err_text }));
        m_status->SetLabel(_L("Visual debug produced no manifest."));
        return;
    }
    PnpVisualDebugManifest manifest = parse_visual_debug_manifest_json(manifest_text);
    if (!manifest.ok) {
        set_html(build_visual_debug_html(manifest));
        m_status->SetLabel(_L("Visual debug manifest could not be parsed."));
        return;
    }
    // Embed each PNG as a data: URI so the sandboxed wxWebView needs no file
    // origin or network access to display the bundle.
    std::string html = build_visual_debug_html(manifest, out_dir.string());
    for (const PnpVisualDebugImage& image : manifest.images) {
        if (image.png_path.empty())
            continue;
        std::string bytes;
        if (!read_file_bytes(out_dir / image.png_path, bytes))
            continue;
        const std::string data_uri = "data:image/png;base64," + pnp_base64_encode(bytes);
        const std::string needle = "src=\"" + pnp_html_escape(out_dir.string() + "/" + image.png_path) + "\"";
        const std::string replacement = "src=\"" + data_uri + "\"";
        const size_t pos = html.find(needle);
        if (pos != std::string::npos)
            html.replace(pos, needle.size(), replacement);
    }
    set_html(html);
    m_status->SetLabel(wxString::FromUTF8("Visual debug: " + std::to_string(manifest.images.size())
                                          + " image(s) rendered for layer " + std::to_string(layer)));
}

void PnpDiagnosticsDialog::on_load_preview_ir(wxCommandEvent&)
{
    wxFileDialog dlg(this, _L("Open preview-ir JSON"), wxEmptyString, wxEmptyString,
                     "JSON files (*.json)|*.json|All files|*.*", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;
    std::string text;
    const fs::path path(dlg.GetPath().ToUTF8().data());
    if (!read_file_bytes(path, text)) {
        set_html(build_preview_ir_summary_html(""));
        m_status->SetLabel(_L("Failed to read preview-ir file."));
        return;
    }
    // Round-trip through the parser once to validate, then render the summary.
    PnpSupportPreviewParse parsed = parse_preview_ir(text);
    if (!parsed.ok) {
        set_html(build_preview_ir_summary_html(text));
        m_status->SetLabel(wxString::FromUTF8("Preview-IR parse failed: " + parsed.error));
        return;
    }
    set_html(build_preview_ir_summary_html(text));
    // Build meshes too so bucket/layer visibility semantics are exercised.
    PnpOverlayBuildOptions options;
    const auto buckets = build_overlay_mesh_buckets(parsed.doc, options);
    size_t facets = 0;
    for (const auto& bucket : buckets)
        facets += bucket.mesh.facets_count();
    m_status->SetLabel(wxString::FromUTF8("Preview-IR: " + std::to_string(parsed.doc.overlays.size())
                                          + " bucket(s), " + std::to_string(parsed.doc.overlay_element_count())
                                          + " element(s), " + std::to_string(facets) + " mesh facet(s)."));
}

} } // namespace Slic3r::GUI
