#include "PnpPluginDialog.hpp"

#include "I18N.hpp"
#include "PnpBackend.hpp"
#include "Widgets/WebView.hpp"

#include <sstream>
#include <thread>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/process.hpp>
#ifdef _WIN32
#include <boost/process/windows.hpp>
#include <WebView2.h>
#endif

#include <nlohmann/json.hpp>

#include <wx/button.h>
#include <wx/choicdlg.h>
#include <wx/dirdlg.h>
#include <wx/listctrl.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/webview.h>

namespace Slic3r {
namespace GUI {

namespace fs = boost::filesystem;
namespace bp = boost::process;

namespace {

// JS shim injected at document start before any plugin page script runs (P3.5).
// Exposes ONLY `window.pnpPlugin.pageData(pageId, request) -> Promise<string>`
// and also enforces the strict CSP meta tag if the page did not include one.
std::string build_bridge_user_script(const PnpPluginRecord &plugin)
{
    nlohmann::json allowed_pages = nlohmann::json::array();
    for (const auto &p : plugin.pages)
        allowed_pages.push_back(p.name);

    std::ostringstream js;
    js << "(function() {\n"
       << "  if (window.__pnpPluginInstalled) return;\n"
       << "  window.__pnpPluginInstalled = true;\n"
       << "  try {\n"
       << "    var csp = " << nlohmann::json(PNP_PLUGIN_PAGE_CSP).dump() << ";\n"
       << "    var addCsp = function() {\n"
       << "      if (document.head && !document.querySelector('meta[http-equiv=\"Content-Security-Policy\"]')) {\n"
       << "        var m = document.createElement('meta');\n"
       << "        m.httpEquiv = 'Content-Security-Policy';\n"
       << "        m.content = csp;\n"
       << "        document.head.insertBefore(m, document.head.firstChild);\n"
       << "      }\n"
       << "    };\n"
       << "    if (document.head) addCsp(); else document.addEventListener('DOMContentLoaded', addCsp);\n"
       << "  } catch (_) {}\n"
       << "  var allowed = new Set(" << allowed_pages.dump() << ");\n"
       << "  var nextId = 1;\n"
       << "  var pending = new Map();\n"
       << "  window.__pnpPluginResolve = function(id, ok, payload) {\n"
       << "    var entry = pending.get(id);\n"
       << "    if (!entry) return;\n"
       << "    pending.delete(id);\n"
       << "    if (ok) entry.resolve(payload); else entry.reject(new Error(payload));\n"
       << "  };\n"
       << "  window.pnpPlugin = Object.freeze({\n"
       << "    pageData: function(pageId, request) {\n"
       << "      return new Promise(function(resolve, reject) {\n"
       << "        if (typeof pageId !== 'string' || !allowed.has(pageId)) {\n"
       << "          reject(new Error('pageId is not declared in plugin manifest: ' + String(pageId)));\n"
       << "          return;\n"
       << "        }\n"
       << "        var reqStr = (request === undefined || request === null) ? '{}' :\n"
       << "                     (typeof request === 'string' ? request : JSON.stringify(request));\n"
       << "        var id = nextId++;\n"
       << "        pending.set(id, { resolve: resolve, reject: reject });\n"
       << "        var msg = JSON.stringify({ type: 'pnp_page_data', id: id, pageId: pageId, request: reqStr });\n"
       << "        if (window.wx && typeof window.wx.postMessage === 'function') {\n"
       << "          window.wx.postMessage(msg);\n"
       << "        } else if (window.chrome && window.chrome.webview && window.chrome.webview.postMessage) {\n"
       << "          window.chrome.webview.postMessage(msg);\n"
       << "        } else {\n"
       << "          pending.delete(id);\n"
       << "          reject(new Error('host script message bridge unavailable'));\n"
       << "        }\n"
       << "      });\n"
       << "    }\n"
       << "  });\n"
       << "})();\n";
    return js.str();
}

// Run `pnp_cli plugin page-data` synchronously (called from a worker thread).
bool invoke_pnp_page_data(const PnpPluginRecord &plugin,
                          const std::string     &page_id,
                          const std::string     &request,
                          std::string           &out_json,
                          std::string           &out_err)
{
    const PnpBackend &backend = PnpBackend::get();
    if (!backend.available()) {
        out_err = "pnp_cli backend is unavailable: " + backend.failure_reason();
        return false;
    }

    std::vector<std::string> args {
        "plugin",
        "page-data",
        "--no-default-module-paths",
        "--module-dir", plugin.bundle_dir.string(),
        "--module",     plugin.id,
        "--page",       page_id,
        "--request",    request,
    };

    try {
        bp::ipstream out_stream;
        bp::ipstream err_stream;
        bp::child    child(backend.cli_path().string(),
                        bp::args(args),
                        bp::std_out > out_stream,
                        bp::std_err > err_stream,
                        bp::std_in < bp::null
#ifdef _WIN32
                        ,
                        bp::windows::create_no_window
#endif
        );

        std::ostringstream stdout_buf;
        std::ostringstream stderr_buf;
        std::thread        err_reader([&err_stream, &stderr_buf]() {
            stderr_buf << err_stream.rdbuf();
        });
        stdout_buf << out_stream.rdbuf();
        err_reader.join();
        child.wait();

        int code = child.exit_code();
        if (code != 0) {
            std::string err_text = stderr_buf.str();
            while (!err_text.empty() && (err_text.back() == '\n' || err_text.back() == '\r'))
                err_text.pop_back();
            out_err = err_text.empty()
                          ? ("pnp_cli plugin page-data exited with code " + std::to_string(code))
                          : err_text;
            return false;
        }

        out_json = stdout_buf.str();
        // Validate that the returned payload is parseable JSON before handing it to the page.
        try {
            (void) nlohmann::json::parse(out_json);
        } catch (const std::exception &e) {
            out_err = std::string("malformed JSON response from plugin page-data: ") + e.what();
            return false;
        }
        return true;
    } catch (const std::exception &e) {
        out_err = std::string("failed to spawn pnp_cli plugin page-data: ") + e.what();
        return false;
    }
}

std::string build_file_url(const fs::path &p)
{
    std::string s = p.generic_string();
    if (!s.empty() && s.front() != '/')
        s = "/" + s;
    return "file://" + s;
}

} // namespace

// ---------------------------------------------------------------------------
// PnpPluginPageDialog
// ---------------------------------------------------------------------------

PnpPluginPageDialog::PnpPluginPageDialog(wxWindow              *parent,
                                         const PnpPluginRecord &plugin,
                                         const PnpPluginPage   &page)
    : wxDialog(parent,
               wxID_ANY,
               wxString::FromUTF8(plugin.display_name + " — " + page.title),
               wxDefaultPosition,
               wxSize(720, 520),
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
    , m_plugin(plugin)
    , m_page(page)
    , m_alive(std::make_shared<std::atomic<bool>>(true))
{
    auto *root = new wxBoxSizer(wxVERTICAL);

    m_browser = WebView::CreateWebView(this, "about:blank");
    if (m_browser != nullptr) {
        m_browser->AddUserScript(wxString::FromUTF8(build_bridge_user_script(m_plugin)),
                                 wxWEBVIEW_INJECT_AT_DOCUMENT_START);
        m_browser->Bind(wxEVT_WEBVIEW_LOADED, &PnpPluginPageDialog::on_webview_loaded, this);
        m_browser->Bind(wxEVT_WEBVIEW_NAVIGATING, &PnpPluginPageDialog::on_navigation_request, this);
        m_browser->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED,
                        &PnpPluginPageDialog::on_script_message, this);
        root->Add(m_browser, 1, wxEXPAND | wxALL, 0);
    } else {
        auto *fallback = new wxStaticText(
            this, wxID_ANY,
            _L("WebView is unavailable on this system; cannot render plugin page."));
        root->Add(fallback, 1, wxEXPAND | wxALL, 16);
    }

    auto *btn_row = new wxBoxSizer(wxHORIZONTAL);
    btn_row->AddStretchSpacer();
    auto *close_btn = new wxButton(this, wxID_CLOSE, _L("Close"));
    close_btn->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CLOSE); });
    btn_row->Add(close_btn, 0, wxALL, 8);
    root->Add(btn_row, 0, wxEXPAND);

    SetSizer(root);
    CentreOnParent();
}

PnpPluginPageDialog::~PnpPluginPageDialog()
{
    m_alive->store(false);
}

void PnpPluginPageDialog::on_webview_loaded(wxWebViewEvent &)
{
    if (m_page_navigated || m_browser == nullptr)
        return;
    m_page_navigated = true;

    std::string target_url;
#ifdef _WIN32
    // Map a local per-plugin virtual host to the bundle directory so strict CSP
    // (`script-src 'self'; connect-src 'none'`) works on a real local origin.
    if (auto *wv2 = static_cast<ICoreWebView2 *>(m_browser->GetNativeBackend())) {
        ICoreWebView2_3 *wv2_3 = nullptr;
        if (SUCCEEDED(wv2->QueryInterface(IID_PPV_ARGS(&wv2_3))) && wv2_3 != nullptr) {
            std::wstring host = L"pnp-plugin.local";
            std::wstring dir  = m_plugin.bundle_dir.wstring();
            HRESULT      hr   = wv2_3->SetVirtualHostNameToFolderMapping(
                host.c_str(), dir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY);
            wv2_3->Release();
            if (SUCCEEDED(hr)) {
                m_allowed_origin = "https://pnp-plugin.local/";
                target_url       = m_allowed_origin + m_page.entry;
            }
        }
    }
#endif
    if (target_url.empty()) {
        fs::path full_entry = m_plugin.bundle_dir / m_page.entry;
        m_allowed_origin    = build_file_url(m_plugin.bundle_dir);
        target_url          = build_file_url(full_entry);
    }

    m_browser->LoadURL(wxString::FromUTF8(target_url));
}

void PnpPluginPageDialog::on_navigation_request(wxWebViewEvent &evt)
{
    std::string url = evt.GetURL().ToUTF8().data();
    if (url == "about:blank")
        return;
    if (!m_allowed_origin.empty() && url.rfind(m_allowed_origin, 0) == 0)
        return;
    // Block external navigation (P3.5: local per-plugin origin only, no network).
    BOOST_LOG_TRIVIAL(warning) << "PnpPluginPageDialog: blocked external navigation to " << url;
    evt.Veto();
}

void PnpPluginPageDialog::on_script_message(wxWebViewEvent &evt)
{
    std::string raw = evt.GetString().ToUTF8().data();
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(raw);
    } catch (const std::exception &) {
        return;
    }

    if (!msg.is_object() || msg.value("type", std::string()) != "pnp_page_data")
        return;

    long long   call_id = msg.value("id", 0LL);
    std::string page_id = msg.value("pageId", std::string());
    std::string request = msg.value("request", std::string("{}"));

    if (!m_plugin.has_page(page_id)) {
        resolve_js_call(call_id, false,
                        "page '" + page_id + "' is not declared in plugin manifest");
        return;
    }

    // Re-verify audit before invoking Wasm (P3.7).
    PnpPluginRecord live = pnp_inspect_plugin_bundle(m_plugin.bundle_dir, m_plugin.source);
    if (!live.is_runnable()) {
        resolve_js_call(call_id, false,
                        "plugin refused (" + std::string(pnp_plugin_status_label(live.status)) +
                            "): " + live.diagnostic);
        return;
    }

    auto alive  = m_alive;
    auto plugin = m_plugin;
    std::thread([this, alive, plugin, call_id, page_id, request]() {
        std::string out_json;
        std::string out_err;
        bool        ok = invoke_pnp_page_data(plugin, page_id, request, out_json, out_err);
        if (!alive->load())
            return;
        this->CallAfter([this, alive, call_id, ok, out_json, out_err]() {
            if (!alive->load())
                return;
            resolve_js_call(call_id, ok, ok ? out_json : out_err);
        });
    }).detach();
}

void PnpPluginPageDialog::resolve_js_call(long long          call_id,
                                          bool               ok,
                                          const std::string &payload)
{
    if (m_browser == nullptr)
        return;
    std::ostringstream js;
    js << "window.__pnpPluginResolve(" << call_id << ", " << (ok ? "true" : "false") << ", "
       << nlohmann::json(payload).dump() << ");";
    WebView::RunScript(m_browser, wxString::FromUTF8(js.str()));
}

// ---------------------------------------------------------------------------
// PnpPluginDialog
// ---------------------------------------------------------------------------

PnpPluginDialog::PnpPluginDialog(wxWindow *parent)
    : wxDialog(parent,
               wxID_ANY,
               _L("Plugins (Wasm)"),
               wxDefaultPosition,
               wxSize(820, 520),
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
{
    auto *root = new wxBoxSizer(wxVERTICAL);

    auto *header = new wxStaticText(
        this, wxID_ANY,
        _L("Installed Wasm plugins (SHA-256 audited) and modules discovered on SLICER_MODULE_PATH."));
    root->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);

    m_list = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxSize(-1, 220),
                            wxLC_REPORT | wxLC_SINGLE_SEL | wxBORDER_SUNKEN);
    m_list->InsertColumn(0, _L("Plugin"), wxLIST_FORMAT_LEFT, 190);
    m_list->InsertColumn(1, _L("Version"), wxLIST_FORMAT_LEFT, 70);
    m_list->InsertColumn(2, _L("Stage"), wxLIST_FORMAT_LEFT, 190);
    m_list->InsertColumn(3, _L("Status"), wxLIST_FORMAT_LEFT, 95);
    m_list->InsertColumn(4, _L("Source"), wxLIST_FORMAT_LEFT, 95);
    m_list->InsertColumn(5, _L("Pages"), wxLIST_FORMAT_LEFT, 130);
    root->Add(m_list, 1, wxEXPAND | wxALL, 12);

    m_details = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(-1, 115),
                               wxTE_MULTILINE | wxTE_READONLY | wxBORDER_SUNKEN);
    root->Add(m_details, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);

    m_status_bar = new wxStaticText(this, wxID_ANY, wxEmptyString);
    root->Add(m_status_bar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    auto *btn_row = new wxBoxSizer(wxHORIZONTAL);
    m_btn_install   = new wxButton(this, wxID_ANY, _L("Install from Folder..."));
    m_btn_uninstall = new wxButton(this, wxID_ANY, _L("Uninstall"));
    m_btn_open_page = new wxButton(this, wxID_ANY, _L("Open Page..."));
    m_btn_refresh   = new wxButton(this, wxID_ANY, _L("Refresh"));
    auto *btn_close = new wxButton(this, wxID_CLOSE, _L("Close"));

    btn_row->Add(m_btn_install, 0, wxRIGHT, 6);
    btn_row->Add(m_btn_uninstall, 0, wxRIGHT, 6);
    btn_row->Add(m_btn_open_page, 0, wxRIGHT, 6);
    btn_row->Add(m_btn_refresh, 0, wxRIGHT, 6);
    btn_row->AddStretchSpacer();
    btn_row->Add(btn_close, 0);
    root->Add(btn_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);

    m_list->Bind(wxEVT_LIST_ITEM_SELECTED, &PnpPluginDialog::on_item_selected, this);
    m_list->Bind(wxEVT_LIST_ITEM_ACTIVATED, &PnpPluginDialog::on_item_activated, this);
    m_btn_install->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_install, this);
    m_btn_uninstall->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_uninstall, this);
    m_btn_open_page->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_open_page, this);
    m_btn_refresh->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_refresh, this);
    btn_close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CLOSE); });

    SetSizer(root);
    CentreOnParent();
    refresh_plugins();
}

void PnpPluginDialog::refresh_plugins()
{
    m_plugins = pnp_discover_plugins(pnp_default_plugins_root());
    m_list->DeleteAllItems();

    for (size_t i = 0; i < m_plugins.size(); ++i) {
        const auto &p = m_plugins[i];
        std::string label = p.display_name.empty()
                                ? (p.id.empty() ? p.bundle_dir.filename().string() : p.id)
                                : p.display_name;
        long idx = m_list->InsertItem(static_cast<long>(i), wxString::FromUTF8(label));
        m_list->SetItem(idx, 1, wxString::FromUTF8(p.version));
        m_list->SetItem(idx, 2, wxString::FromUTF8(p.stage));
        m_list->SetItem(idx, 3, wxString::FromUTF8(pnp_plugin_status_label(p.status)));
        m_list->SetItem(idx, 4, wxString::FromUTF8(pnp_plugin_source_label(p.source)));

        std::string pages_str;
        for (size_t j = 0; j < p.pages.size(); ++j) {
            if (j > 0)
                pages_str += ", ";
            pages_str += p.pages[j].title;
        }
        m_list->SetItem(idx, 5, wxString::FromUTF8(pages_str));
    }

    if (!m_plugins.empty())
        m_list->SetItemState(0, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);

    m_status_bar->SetLabel(wxString::Format(
        _L("Plugins directory: %s  (%zu discovered)"),
        wxString::FromUTF8(pnp_default_plugins_root().string()),
        m_plugins.size()));
    update_selection_details();
}

const PnpPluginRecord *PnpPluginDialog::selected_plugin() const
{
    long sel = m_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<size_t>(sel) >= m_plugins.size())
        return nullptr;
    return &m_plugins[static_cast<size_t>(sel)];
}

void PnpPluginDialog::update_selection_details()
{
    const PnpPluginRecord *p = selected_plugin();
    if (p == nullptr) {
        m_details->SetValue(_L("No plugin selected. Click \"Install from Folder...\" to install a Wasm plugin bundle."));
        m_btn_uninstall->Enable(false);
        m_btn_open_page->Enable(false);
        return;
    }

    std::ostringstream oss;
    oss << "ID: " << (p->id.empty() ? "(unknown)" : p->id)
        << "   Version: " << (p->version.empty() ? "(unknown)" : p->version)
        << "   Stage: " << (p->stage.empty() ? "(missing)" : p->stage) << "\n";
    oss << "Status: " << pnp_plugin_status_label(p->status)
        << "   Source: " << pnp_plugin_source_label(p->source) << "\n";
    oss << "Path: " << p->bundle_dir.string() << "\n";
    if (!p->description.empty())
        oss << "Description: " << p->description << "\n";
    if (!p->diagnostic.empty())
        oss << "Diagnostic (REFUSED): " << p->diagnostic << "\n";

    m_details->SetValue(wxString::FromUTF8(oss.str()));
    m_btn_uninstall->Enable(p->source == PnpPluginSource::Installed);
    m_btn_open_page->Enable(p->is_runnable() && !p->pages.empty());
}

void PnpPluginDialog::on_item_selected(wxListEvent &)
{
    update_selection_details();
}

void PnpPluginDialog::on_item_activated(wxListEvent &)
{
    wxCommandEvent dummy;
    on_open_page(dummy);
}

void PnpPluginDialog::on_install(wxCommandEvent &)
{
    wxDirDialog dlg(this, _L("Select Wasm plugin bundle folder"), wxEmptyString,
                    wxDD_DEFAULT_STYLE | wxDD_DIR_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK)
        return;

    fs::path        source_dir(dlg.GetPath().ToUTF8().data());
    PnpPluginRecord installed;
    std::string     err;
    if (!pnp_install_plugin_bundle(source_dir, pnp_default_plugins_root(), installed, err)) {
        wxMessageBox(wxString::FromUTF8("Plugin installation refused:\n\n" + err),
                     _L("Plugin Install Refused"), wxOK | wxICON_ERROR, this);
        return;
    }

    refresh_plugins();
    m_status_bar->SetLabel(wxString::Format(
        _L("Installed '%s' (%s) — SHA-256 audit recorded."),
        wxString::FromUTF8(installed.display_name),
        wxString::FromUTF8(installed.version)));
}

void PnpPluginDialog::on_uninstall(wxCommandEvent &)
{
    const PnpPluginRecord *p = selected_plugin();
    if (p == nullptr || p->source != PnpPluginSource::Installed)
        return;

    std::string err;
    if (!pnp_uninstall_plugin_bundle(p->bundle_dir, pnp_default_plugins_root(), err)) {
        wxMessageBox(wxString::FromUTF8("Uninstall failed:\n\n" + err),
                     _L("Plugin Uninstall Error"), wxOK | wxICON_ERROR, this);
        return;
    }
    refresh_plugins();
}

void PnpPluginDialog::on_open_page(wxCommandEvent &)
{
    const PnpPluginRecord *p = selected_plugin();
    if (p == nullptr)
        return;

    if (!p->is_runnable()) {
        wxMessageBox(wxString::FromUTF8(
                         "This plugin cannot be opened because its audit status is " +
                         std::string(pnp_plugin_status_label(p->status)) + ":\n\n" +
                         p->diagnostic),
                     _L("Plugin Refused"), wxOK | wxICON_ERROR, this);
        return;
    }

    if (p->pages.empty())
        return;

    const PnpPluginPage *chosen = &p->pages.front();
    if (p->pages.size() > 1) {
        wxArrayString titles;
        for (const auto &pg : p->pages)
            titles.Add(wxString::FromUTF8(pg.title + " (" + pg.name + ")"));
        wxSingleChoiceDialog picker(this, _L("Choose a plugin page to open:"), _L("Plugin Pages"),
                                    titles);
        if (picker.ShowModal() != wxID_OK)
            return;
        chosen = &p->pages[static_cast<size_t>(picker.GetSelection())];
    }

    PnpPluginPageDialog page_dlg(this, *p, *chosen);
    page_dlg.ShowModal();
}

void PnpPluginDialog::on_refresh(wxCommandEvent &)
{
    refresh_plugins();
}

} // namespace GUI
} // namespace Slic3r
