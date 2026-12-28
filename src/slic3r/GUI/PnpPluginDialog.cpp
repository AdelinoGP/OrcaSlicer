#include "PnpPluginDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "PnpBackend.hpp"
#include "PnpDiagnostics.hpp"
#include "PnpPluginBridge.hpp"
#include "Tab.hpp"
#include "Widgets/WebView.hpp"
#include "libslic3r/PresetBundle.hpp"

#include <algorithm>
#include <set>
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
#include <wx/checklst.h>
#include <wx/choicdlg.h>
#include <wx/choice.h>
#include <wx/dirdlg.h>
#include <wx/listctrl.h>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/webview.h>

namespace Slic3r {
namespace GUI {

namespace fs = boost::filesystem;
namespace bp = boost::process;

namespace {

PnpCatalogProbeFn backend_probe()
{
    return [](const fs::path &bundle_dir, std::string &out_json, std::string &out_err) {
        return pnp_probe_bundle_catalog(bundle_dir, out_json, out_err);
    };
}

// PnpModularFrontendMap ticket 11: open plugin page dialogs alive on the UI
// thread, so accepted config patches can broadcast `onConfigChanged` to every
// open plugin page.
std::vector<PnpPluginPageDialog *> g_open_plugin_pages;

void broadcast_plugin_config_changed(const std::vector<PnpPatchApplied> &applied,
                                     const std::string &source_plugin_id)
{
    if (applied.empty())
        return;
    const std::string event_json =
        pnp_patch_changed_event_json(applied, source_plugin_id).dump();
    const std::vector<PnpPluginPageDialog *> targets = g_open_plugin_pages;
    for (PnpPluginPageDialog *dialog : targets)
        dialog->deliver_config_changed(event_json);
}

bool verify_live_plugin(const PnpPluginRecord &plugin, std::string &error)
{
    // Re-verify the `.pnp-audit.json` SHA-256 record before every dispatch.
    PnpPluginRecord live =
        pnp_inspect_plugin_bundle(plugin.bundle_dir, plugin.source, backend_probe());
    if (! live.is_runnable()) {
        error = "plugin refused (" + std::string(pnp_plugin_status_label(live.status)) +
                "): " + live.diagnostic;
        return false;
    }
    return true;
}

Preset::Type preset_type_for_config_key(const std::string &key)
{
    if (pnp_registered_config_key(key)) {
        switch (pnp_registered_key_scope(key)) {
        case PnpPresetScope::Filament: return Preset::TYPE_FILAMENT;
        case PnpPresetScope::Printer:  return Preset::TYPE_PRINTER;
        case PnpPresetScope::Print:
        default:                       return Preset::TYPE_PRINT;
        }
    }
    const auto contains = [&key](const std::vector<std::string> &keys) {
        return std::find(keys.begin(), keys.end(), key) != keys.end();
    };
    if (contains(Preset::print_options()))    return Preset::TYPE_PRINT;
    if (contains(Preset::filament_options())) return Preset::TYPE_FILAMENT;
    if (contains(Preset::printer_options()))  return Preset::TYPE_PRINTER;
    return Preset::TYPE_PRINT;
}

DynamicPrintConfig *edited_config_for_type(Preset::Type type)
{
    PresetBundle *bundle = wxGetApp().preset_bundle;
    if (bundle == nullptr)
        return nullptr;
    switch (type) {
    case Preset::TYPE_FILAMENT: return &bundle->filaments.get_edited_preset().config;
    case Preset::TYPE_PRINTER:  return &bundle->printers.get_edited_preset().config;
    case Preset::TYPE_PRINT:
    default:                    return &bundle->prints.get_edited_preset().config;
    }
}

nlohmann::json current_config_value(const std::string &key)
{
    DynamicPrintConfig *config = edited_config_for_type(preset_type_for_config_key(key));
    if (config == nullptr)
        return nlohmann::json(nullptr);
    return pnp_config_value_to_json(*config, key);
}

bool apply_patch_diff(const PnpPatchDiff &diff, std::string &error)
{
    Preset::Type type = preset_type_for_config_key(diff.key);
    Tab *tab = wxGetApp().get_tab(type);
    if (tab == nullptr) {
        error = "settings tab for '" + diff.key + "' is unavailable";
        return false;
    }
    std::vector<std::pair<std::string, nlohmann::json>> values;
    values.emplace_back(diff.key, diff.new_value);
    std::vector<std::string> applied;
    std::vector<std::pair<std::string, std::string>> errors;
    tab->pnp_apply_plugin_config_values(values, &applied, &errors);
    if (! errors.empty()) {
        error = errors.front().second;
        return false;
    }
    if (applied.empty()) {
        error = "value was not applied by the settings tab";
        return false;
    }
    return true;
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
        std::vector<std::string> allowed_pages;
        for (const PnpPluginPage &p : m_plugin.pages)
            allowed_pages.push_back(p.name);
        m_browser->AddUserScript(wxString::FromUTF8(pnp_plugin_build_bridge_script(allowed_pages)),
                                 wxWEBVIEW_INJECT_AT_DOCUMENT_START);
        m_browser->Bind(wxEVT_WEBVIEW_LOADED, &PnpPluginPageDialog::on_webview_loaded, this);
        m_browser->Bind(wxEVT_WEBVIEW_NAVIGATING, &PnpPluginPageDialog::on_navigation_request, this);
        m_browser->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED,
                        &PnpPluginPageDialog::on_script_message, this);
        root->Add(m_browser, 1, wxEXPAND | wxALL, 0);
        g_open_plugin_pages.push_back(this);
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
    g_open_plugin_pages.erase(
        std::remove(g_open_plugin_pages.begin(), g_open_plugin_pages.end(), this),
        g_open_plugin_pages.end());
}

void PnpPluginPageDialog::deliver_config_changed(const std::string &event_json)
{
    if (m_browser == nullptr)
        return;
    const std::string script =
        "if (typeof window.__pnpPluginConfigChanged === 'function') "
        "window.__pnpPluginConfigChanged(" + event_json + ");";
    WebView::RunScript(m_browser, wxString::FromUTF8(script));
}

void PnpPluginPageDialog::on_webview_loaded(wxWebViewEvent &)
{
    if (m_page_navigated || m_browser == nullptr)
        return;
    m_page_navigated = true;

    std::string target_url;
#ifdef _WIN32
    // Map an isolated per-plugin virtual host to the bundle directory so strict
    // CSP (`script-src 'self'; connect-src 'none'`) works on a real local origin
    // and concurrent plugin dialogs never share an origin.
    if (auto *wv2 = static_cast<ICoreWebView2 *>(m_browser->GetNativeBackend())) {
        ICoreWebView2_3 *wv2_3 = nullptr;
        if (SUCCEEDED(wv2->QueryInterface(IID_PPV_ARGS(&wv2_3))) && wv2_3 != nullptr) {
            const std::string virtual_host = pnp_plugin_virtual_host(m_plugin.id);
            std::wstring      host         = wxString::FromUTF8(virtual_host).ToStdWstring();
            std::wstring      dir          = m_plugin.bundle_dir.wstring();
            HRESULT           hr           = wv2_3->SetVirtualHostNameToFolderMapping(
                host.c_str(), dir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY);
            wv2_3->Release();
            if (SUCCEEDED(hr)) {
                m_allowed_origin = pnp_plugin_origin(m_plugin.id);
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
    const std::string url = evt.GetURL().ToUTF8().data();
    if (pnp_plugin_navigation_allowed(m_allowed_origin, url))
        return;
    // Block external navigation (P3.5: local per-plugin origin only, no network).
    BOOST_LOG_TRIVIAL(warning) << "PnpPluginPageDialog: blocked external navigation to " << url;
    evt.Veto();
}

void PnpPluginPageDialog::on_script_message(wxWebViewEvent &evt)
{
    const std::string raw = evt.GetString().ToUTF8().data();
    nlohmann::json msg;
    try {
        msg = nlohmann::json::parse(raw);
    } catch (const std::exception &) {
        return;
    }
    if (!msg.is_object())
        return;

    const std::string type = msg.value("type", std::string());
    const long long   call_id = msg.value("id", 0LL);

    if (type == "pnp_page_data") {
        const std::string page_id = msg.value("pageId", std::string());
        const std::string request = msg.value("request", std::string("{}"));

        if (!m_plugin.has_page(page_id)) {
            resolve_js_call(call_id, false,
                            "page '" + page_id + "' is not declared in plugin manifest");
            return;
        }

        // Re-verify audit before invoking Wasm (P3.7).
        std::string verify_error;
        if (!verify_live_plugin(m_plugin, verify_error)) {
            resolve_js_call(call_id, false, verify_error);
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
        return;
    }

    if (type == "pnp_get_config") {
        std::string verify_error;
        if (!verify_live_plugin(m_plugin, verify_error)) {
            resolve_js_call(call_id, false, verify_error);
            return;
        }
        bool has_keys = false;
        std::vector<std::string> requested;
        if (auto it = msg.find("keys"); it != msg.end() && !it->is_null()) {
            if (!it->is_array()) {
                resolve_js_call(call_id, false, "getConfig keys must be an array of strings or null");
                return;
            }
            has_keys = true;
            for (const auto &item : *it) {
                if (!item.is_string()) {
                    resolve_js_call(call_id, false, "getConfig keys must be an array of strings or null");
                    return;
                }
                requested.push_back(item.get<std::string>());
            }
        }
        std::vector<std::string> keys;
        std::string              error;
        if (!pnp_validate_get_config_keys(has_keys ? &requested : nullptr, keys, error)) {
            resolve_js_call(call_id, false, error);
            return;
        }
        nlohmann::json result = nlohmann::json::object();
        for (const std::string &key : keys)
            result[key] = current_config_value(key);
        resolve_js_json(call_id, true, result);
        return;
    }

    if (type == "pnp_propose_config_patch") {
        std::string verify_error;
        if (!verify_live_plugin(m_plugin, verify_error)) {
            resolve_js_call(call_id, false, verify_error);
            return;
        }
        nlohmann::json patch;
        if (auto it = msg.find("patch"); it != msg.end()) {
            if (it->is_string()) {
                patch = nlohmann::json::parse(it->get<std::string>(), nullptr, false);
                if (patch.is_discarded()) {
                    resolve_js_call(call_id, false, "config patch must be a JSON object of {key: value}");
                    return;
                }
            } else {
                patch = *it;
            }
        }
        if (!patch.is_object()) {
            resolve_js_call(call_id, false, "config patch must be a JSON object of {key: value}");
            return;
        }

        const PnpPatchPlan plan = pnp_plan_config_patch(
            m_plugin.id, patch,
            [](const std::string &key, PnpConfigKeySpec &spec, std::string &code, std::string &reason) {
                return pnp_lookup_live_config_key_spec(key, spec, code, reason);
            },
            [](const std::string &key) { return current_config_value(key); });
        if (!plan.ok()) {
            resolve_js_call(call_id, false, plan.error);
            return;
        }

        auto confirm = [this](const std::vector<PnpPatchDiff> &diffs) {
            wxMessageDialog dlg(
                this,
                wxString::FromUTF8(pnp_format_patch_confirmation(m_plugin.id, diffs)),
                _L("Confirm Plugin Config Change"),
                wxYES_NO | wxNO_DEFAULT | wxICON_QUESTION);
            dlg.SetYesNoLabels(_L("Apply Changes"), _L("Cancel"));
            return dlg.ShowModal() == wxID_YES;
        };
        auto apply = [](const PnpPatchDiff &diff, std::string &error) {
            return apply_patch_diff(diff, error);
        };
        const PnpPatchResult result = pnp_execute_config_patch(plan, confirm, apply);
        resolve_js_json(call_id, true, result.to_json());
        broadcast_plugin_config_changed(result.applied, m_plugin.id);
        return;
    }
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

void PnpPluginPageDialog::resolve_js_json(long long           call_id,
                                          bool                ok,
                                          const nlohmann::json &payload)
{
    if (m_browser == nullptr)
        return;
    std::ostringstream js;
    js << "window.__pnpPluginResolve(" << call_id << ", " << (ok ? "true" : "false") << ", "
       << payload.dump() << ");";
    WebView::RunScript(m_browser, wxString::FromUTF8(js.str()));
}

// ---------------------------------------------------------------------------
// Shared plugin page launcher (Module & Plugin Manager + module settings)
// ---------------------------------------------------------------------------

bool pnp_open_plugin_page(wxWindow *parent, const PnpPluginRecord &plugin)
{
    if (!plugin.is_runnable()) {
        if (parent != nullptr)
            wxMessageBox(wxString::FromUTF8(
                             "This plugin cannot be opened because its audit status is " +
                             std::string(pnp_plugin_status_label(plugin.status)) + ":\n\n" +
                             plugin.diagnostic),
                         _L("Plugin Refused"), wxOK | wxICON_ERROR, parent);
        return false;
    }
    if (plugin.pages.empty())
        return false;

    const PnpPluginPage *chosen = &plugin.pages.front();
    if (plugin.pages.size() > 1 && parent != nullptr) {
        wxArrayString titles;
        for (const auto &pg : plugin.pages)
            titles.Add(wxString::FromUTF8(pg.title + " (" + pg.name + ")"));
        wxSingleChoiceDialog picker(parent, _L("Choose a plugin page to open:"), _L("Plugin Pages"), titles);
        if (picker.ShowModal() != wxID_OK)
            return false;
        chosen = &plugin.pages[static_cast<size_t>(picker.GetSelection())];
    }

    PnpPluginPageDialog page_dlg(parent, plugin, *chosen);
    page_dlg.ShowModal();
    return true;
}

bool pnp_open_plugin_page_for_module(wxWindow *parent, const std::string &module_id)
{
    const std::vector<PnpPluginRecord> plugins =
        pnp_discover_plugins(pnp_default_plugins_root(), {}, backend_probe());
    for (const PnpPluginRecord &plugin : plugins) {
        if (plugin.id != module_id)
            continue;
        if (plugin.pages.empty()) {
            if (parent != nullptr)
                wxMessageBox(wxString::FromUTF8("Module '" + module_id + "' declares no [[pages]]."),
                             _L("Plugin Pages"), wxOK | wxICON_INFORMATION, parent);
            return false;
        }
        return pnp_open_plugin_page(parent, plugin);
    }
    if (parent != nullptr)
        wxMessageBox(wxString::FromUTF8("No audited plugin bundle with pages was found for module '" +
                                        module_id + "'."),
                     _L("Plugin Pages"), wxOK | wxICON_INFORMATION, parent);
    return false;
}

// ---------------------------------------------------------------------------
// PnpPluginDialog — unified Module & Plugin Manager
// ---------------------------------------------------------------------------

PnpPluginDialog::PnpPluginDialog(wxWindow *parent)
    : wxDialog(parent,
               wxID_ANY,
               _L("Module & Plugin Manager"),
               wxDefaultPosition,
               wxSize(980, 680),
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
{
    auto *root = new wxBoxSizer(wxVERTICAL);

    auto *header = new wxStaticText(
        this, wxID_ANY,
        _L("Manage integrated/external modules, audited Wasm plugin bundles, and role claim holders. Apply re-probes the backend and reloads settings live."));
    root->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);

    m_notebook = new wxNotebook(this, wxID_ANY);

    // ---- Page 1: Installed Modules & Plugins --------------------------------
    auto *modules_page = new wxPanel(m_notebook);
    auto *modules_sizer = new wxBoxSizer(wxVERTICAL);

    m_module_list = new wxCheckListBox(modules_page, wxID_ANY, wxDefaultPosition, wxSize(-1, 260));
    modules_sizer->Add(m_module_list, 1, wxEXPAND | wxALL, 8);

    m_module_details = new wxTextCtrl(modules_page, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                      wxSize(-1, 150), wxTE_MULTILINE | wxTE_READONLY | wxBORDER_SUNKEN);
    modules_sizer->Add(m_module_details, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    auto *module_btn_row = new wxBoxSizer(wxHORIZONTAL);
    m_btn_install   = new wxButton(modules_page, wxID_ANY, _L("Install from Folder..."));
    m_btn_uninstall = new wxButton(modules_page, wxID_ANY, _L("Uninstall"));
    m_btn_open_page = new wxButton(modules_page, wxID_ANY, _L("Open Page..."));
    m_btn_diagnostics = new wxButton(modules_page, wxID_ANY, _L("Diagnostics..."));
    m_btn_refresh   = new wxButton(modules_page, wxID_ANY, _L("Refresh"));
    module_btn_row->Add(m_btn_install, 0, wxRIGHT, 6);
    module_btn_row->Add(m_btn_uninstall, 0, wxRIGHT, 6);
    module_btn_row->Add(m_btn_open_page, 0, wxRIGHT, 6);
    module_btn_row->Add(m_btn_diagnostics, 0, wxRIGHT, 6);
    module_btn_row->Add(m_btn_refresh, 0, wxRIGHT, 6);
    modules_sizer->Add(module_btn_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    modules_page->SetSizer(modules_sizer);
    m_notebook->AddPage(modules_page, _L("Installed Modules & Plugins"), true);

    // ---- Page 2: Role Claim Holders -----------------------------------------
    auto *claims_page = new wxPanel(m_notebook);
    auto *claims_sizer = new wxBoxSizer(wxVERTICAL);

    m_claim_list = new wxListCtrl(claims_page, wxID_ANY, wxDefaultPosition, wxSize(-1, 240),
                                  wxLC_REPORT | wxLC_SINGLE_SEL | wxBORDER_SUNKEN);
    m_claim_list->InsertColumn(0, _L("Claim"), wxLIST_FORMAT_LEFT, 170);
    m_claim_list->InsertColumn(1, _L("Role"), wxLIST_FORMAT_LEFT, 150);
    m_claim_list->InsertColumn(2, _L("Default Holder"), wxLIST_FORMAT_LEFT, 160);
    m_claim_list->InsertColumn(3, _L("Current Holder"), wxLIST_FORMAT_LEFT, 160);
    m_claim_list->InsertColumn(4, _L("Candidates"), wxLIST_FORMAT_LEFT, 240);
    claims_sizer->Add(m_claim_list, 1, wxEXPAND | wxALL, 8);

    auto *claim_pick_row = new wxBoxSizer(wxHORIZONTAL);
    m_claim_label = new wxStaticText(claims_page, wxID_ANY, _L("Select a role claim to change its holder."));
    claim_pick_row->Add(m_claim_label, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    m_claim_choice = new wxChoice(claims_page, wxID_ANY);
    claim_pick_row->Add(m_claim_choice, 0, wxALIGN_CENTER_VERTICAL);
    claims_sizer->Add(claim_pick_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    m_claim_details = new wxTextCtrl(claims_page, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                     wxSize(-1, 110), wxTE_MULTILINE | wxTE_READONLY | wxBORDER_SUNKEN);
    claims_sizer->Add(m_claim_details, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    claims_page->SetSizer(claims_sizer);
    m_notebook->AddPage(claims_page, _L("Role Claim Holders"), false);

    root->Add(m_notebook, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 12);

    m_status_bar = new wxStaticText(this, wxID_ANY, wxEmptyString);
    root->Add(m_status_bar, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 8);

    auto *btn_row = new wxBoxSizer(wxHORIZONTAL);
    m_btn_apply = new wxButton(this, wxID_ANY, _L("Apply & Reload"));
    auto *btn_close = new wxButton(this, wxID_CLOSE, _L("Close"));
    btn_row->Add(m_btn_apply, 0, wxRIGHT, 8);
    btn_row->AddStretchSpacer();
    btn_row->Add(btn_close, 0);
    root->Add(btn_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 12);

    m_module_list->Bind(wxEVT_LISTBOX, &PnpPluginDialog::on_module_selected, this);
    m_module_list->Bind(wxEVT_CHECKLISTBOX, &PnpPluginDialog::on_module_toggled, this);
    m_module_list->Bind(wxEVT_LISTBOX_DCLICK, &PnpPluginDialog::on_module_activated, this);
    m_claim_list->Bind(wxEVT_LIST_ITEM_SELECTED, &PnpPluginDialog::on_claim_selected, this);
    m_claim_choice->Bind(wxEVT_CHOICE, &PnpPluginDialog::on_claim_holder_changed, this);
    m_btn_install->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_install, this);
    m_btn_uninstall->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_uninstall, this);
    m_btn_open_page->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_open_page, this);
    m_btn_diagnostics->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { pnp_open_diagnostics_dialog(this); });
    m_btn_refresh->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_refresh, this);
    m_btn_apply->Bind(wxEVT_BUTTON, &PnpPluginDialog::on_apply, this);
    btn_close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CLOSE); });

    SetSizer(root);
    CentreOnParent();

    m_state = m_pending = pnp_lifecycle_state();
    refresh_all();
}

void PnpPluginDialog::refresh_all()
{
    refresh_plugins();
    refresh_catalog();
    refresh_module_list();
    refresh_claim_list();

    size_t integrated = 0, external = 0;
    for (const auto &m : m_catalog.modules) {
        if (m.is_integrated())
            ++ integrated;
        else
            ++ external;
    }
    m_status_bar->SetLabel(wxString::Format(
        _L("Modules: %zu integrated, %zu external; %zu local bundle(s); %zu claim(s)  —  plugins dir: %s"),
        integrated, external, m_plugins.size(), m_catalog.claims.size(),
        wxString::FromUTF8(pnp_default_plugins_root().string())));
}

void PnpPluginDialog::refresh_plugins()
{
    m_plugins = pnp_discover_plugins(pnp_default_plugins_root(), {}, backend_probe());
}

void PnpPluginDialog::refresh_catalog()
{
    const std::string &schema_json = PnpBackend::get().schema_json();
    if (!schema_json.empty()) {
        const nlohmann::json doc = nlohmann::json::parse(schema_json, nullptr, false);
        if (!doc.is_discarded())
            m_catalog = pnp_module_catalog_from_json(doc);
        else
            m_catalog = PnpModuleCatalog{};
    } else {
        m_catalog = PnpModuleCatalog{};
    }
    pnp_catalog_apply_disabled_modules(m_catalog, m_state.disabled_modules);
}

void PnpPluginDialog::refresh_module_list()
{
    m_module_rows.clear();
    m_module_list->Clear();

    auto plugin_index_for = [this](const std::string &id) -> int {
        for (size_t i = 0; i < m_plugins.size(); ++ i)
            if (m_plugins[i].id == id)
                return static_cast<int>(i);
        return -1;
    };

    for (size_t i = 0; i < m_catalog.modules.size(); ++ i) {
        const PnpModuleCatalogEntry &entry = m_catalog.modules[i];
        ModuleRow row;
        row.id                = entry.id;
        row.catalog_idx       = static_cast<int>(i);
        row.plugin_idx        = plugin_index_for(entry.id);
        row.toggleable        = entry.toggleable;
        row.enabled_by_default = entry.enabled_by_default;
        m_module_rows.push_back(row);

        std::string label = entry.label();
        if (!entry.id.empty() && entry.label() != entry.id)
            label += " (" + entry.id + ")";
        label += "  [" + (entry.provenance.empty() ? "unknown" : entry.provenance) + "]";
        if (!entry.stage.empty())
            label += "  " + entry.stage;
        if (!entry.version.empty())
            label += "  v" + entry.version;
        label += entry.enabled ? "  — enabled" : "  — disabled";
        m_module_list->Append(wxString::FromUTF8(label));
        const int idx = static_cast<int>(m_module_list->GetCount()) - 1;
        m_module_list->Check(static_cast<unsigned int>(idx), entry.enabled);
    }

    // Local bundles the backend catalog did not advertise (invalid/modified
    // bundles, or an older backend without modules[]): show them so the user
    // can see diagnostics and uninstall/replace them.
    for (size_t i = 0; i < m_plugins.size(); ++ i) {
        const PnpPluginRecord &rec = m_plugins[i];
        if (!rec.id.empty() && m_catalog.find_module(rec.id) != nullptr)
            continue;
        ModuleRow row;
        row.id          = rec.id.empty() ? rec.bundle_dir.filename().string() : rec.id;
        row.plugin_idx  = static_cast<int>(i);
        row.toggleable  = false;
        m_module_rows.push_back(row);

        std::string label = rec.display_name.empty() ? row.id : rec.display_name;
        label += "  [" + std::string(pnp_plugin_source_label(rec.source)) + "/" +
                 std::string(pnp_plugin_status_label(rec.status)) + "]";
        if (!rec.diagnostic.empty())
            label += "  — " + rec.diagnostic;
        m_module_list->Append(wxString::FromUTF8(label));
        m_module_list->Check(static_cast<unsigned int>(m_module_list->GetCount() - 1), false);
    }

    if (!m_module_rows.empty())
        m_module_list->SetSelection(0);
    update_selection_details();
}

void PnpPluginDialog::refresh_claim_list()
{
    m_claim_list->DeleteAllItems();
    for (size_t i = 0; i < m_catalog.claims.size(); ++ i) {
        const PnpClaimCatalogEntry &claim = m_catalog.claims[i];
        const auto override_it = m_pending.claim_holders.find(claim.claim_id);
        const std::string current = override_it != m_pending.claim_holders.end()
                                        ? override_it->second
                                        : claim.default_holder;
        long idx = m_claim_list->InsertItem(static_cast<long>(i), wxString::FromUTF8(claim.claim_id));
        m_claim_list->SetItem(idx, 1, wxString::FromUTF8(claim.display_name));
        m_claim_list->SetItem(idx, 2, wxString::FromUTF8(claim.default_holder));
        m_claim_list->SetItem(idx, 3, wxString::FromUTF8(current));
        std::string candidates;
        for (size_t j = 0; j < claim.candidates.size(); ++ j) {
            if (j > 0)
                candidates += ", ";
            candidates += claim.candidates[j];
        }
        m_claim_list->SetItem(idx, 4, wxString::FromUTF8(candidates));
    }
    if (!m_catalog.claims.empty())
        m_claim_list->SetItemState(0, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
    refresh_claim_choice();
}

const PnpClaimCatalogEntry *PnpPluginDialog::selected_claim() const
{
    long sel = m_claim_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || static_cast<size_t>(sel) >= m_catalog.claims.size())
        return nullptr;
    return &m_catalog.claims[static_cast<size_t>(sel)];
}

void PnpPluginDialog::refresh_claim_choice()
{
    m_claim_choice->Clear();
    const PnpClaimCatalogEntry *claim = selected_claim();
    if (claim == nullptr) {
        m_claim_label->SetLabel(_L("No selectable role claims reported by the backend."));
        m_claim_choice->Enable(false);
        m_claim_details->SetValue(_L("The backend Module Catalog did not advertise any claims[] entries."));
        return;
    }

    const auto override_it = m_pending.claim_holders.find(claim->claim_id);
    const std::string current = override_it != m_pending.claim_holders.end()
                                    ? override_it->second
                                    : claim->default_holder;
    int found = -1;
    for (size_t i = 0; i < claim->candidates.size(); ++ i) {
        m_claim_choice->Append(wxString::FromUTF8(claim->candidates[i]));
        if (claim->candidates[i] == current)
            found = static_cast<int>(i);
    }
    if (found >= 0)
        m_claim_choice->SetSelection(found);
    m_claim_choice->Enable(claim->selectable && !claim->candidates.empty());
    m_claim_label->SetLabel(wxString::Format(
        _L("Holder for %s (%s) — default: %s"),
        wxString::FromUTF8(claim->display_name.empty() ? claim->claim_id : claim->display_name),
        wxString::FromUTF8(claim->claim_id),
        wxString::FromUTF8(claim->default_holder)));

    std::ostringstream oss;
    oss << "Claim: " << claim->claim_id << "\n";
    oss << "Display name: " << claim->display_name << "\n";
    oss << "Default holder: " << claim->default_holder << "\n";
    oss << "Current holder: " << current << "\n";
    oss << "Selectable: " << (claim->selectable ? "yes" : "no")
        << "   Region overridable: " << (claim->region_overridable ? "yes" : "no") << "\n";
    oss << "Candidates: ";
    for (size_t i = 0; i < claim->candidates.size(); ++ i) {
        if (i > 0)
            oss << ", ";
        oss << claim->candidates[i];
    }
    m_claim_details->SetValue(wxString::FromUTF8(oss.str()));
}

const PnpPluginRecord *PnpPluginDialog::selected_plugin() const
{
    const ModuleRow *row = selected_module_row();
    if (row == nullptr || row->plugin_idx < 0 ||
        static_cast<size_t>(row->plugin_idx) >= m_plugins.size())
        return nullptr;
    return &m_plugins[static_cast<size_t>(row->plugin_idx)];
}

const PnpPluginDialog::ModuleRow *PnpPluginDialog::selected_module_row() const
{
    int sel = m_module_list->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= m_module_rows.size())
        return nullptr;
    return &m_module_rows[static_cast<size_t>(sel)];
}

PnpPluginDialog::ModuleRow *PnpPluginDialog::module_row_for_id(const std::string &id)
{
    for (auto &row : m_module_rows)
        if (row.id == id)
            return &row;
    return nullptr;
}

void PnpPluginDialog::update_selection_details()
{
    const ModuleRow *row = selected_module_row();
    const PnpPluginRecord *plugin = selected_plugin();
    if (row == nullptr) {
        m_module_details->SetValue(_L("No module selected."));
        if (m_btn_uninstall != nullptr)
            m_btn_uninstall->Enable(false);
        if (m_btn_open_page != nullptr)
            m_btn_open_page->Enable(false);
        return;
    }

    std::ostringstream oss;
    oss << "ID: " << row->id << "\n";
    if (row->catalog_idx >= 0 && static_cast<size_t>(row->catalog_idx) < m_catalog.modules.size()) {
        const PnpModuleCatalogEntry &entry = m_catalog.modules[static_cast<size_t>(row->catalog_idx)];
        oss << "Name: " << entry.label() << "\n";
        oss << "Version: " << (entry.version.empty() ? "(unknown)" : entry.version)
            << "   Stage: " << (entry.stage.empty() ? "(missing)" : entry.stage) << "\n";
        oss << "Provenance: " << (entry.provenance.empty() ? "(unknown)" : entry.provenance)
            << "   Enabled: " << (entry.enabled ? "yes" : "no")
            << "   Toggleable: " << (entry.toggleable ? "yes" : "no")
            << "   Enabled by default: " << (entry.enabled_by_default ? "yes" : "no") << "\n";
        if (!entry.claims.empty()) {
            oss << "Claims: ";
            for (size_t i = 0; i < entry.claims.size(); ++ i)
                oss << (i ? ", " : "") << entry.claims[i];
            oss << "\n";
        }
        if (!entry.requires_claims.empty()) {
            oss << "Requires claims: ";
            for (size_t i = 0; i < entry.requires_claims.size(); ++ i)
                oss << (i ? ", " : "") << entry.requires_claims[i];
            oss << "\n";
        }
        if (!entry.pages.empty()) {
            oss << "Pages: ";
            for (size_t i = 0; i < entry.pages.size(); ++ i)
                oss << (i ? ", " : "") << entry.pages[i].title << " (" << entry.pages[i].name << ")";
            oss << "\n";
        }
        if (!entry.description.empty())
            oss << "Description: " << entry.description << "\n";
        if (!entry.author.empty() || !entry.license.empty())
            oss << "Author: " << entry.author << "   License: " << entry.license << "\n";
    }

    if (plugin != nullptr) {
        oss << "Bundle: " << plugin->bundle_dir.string() << "\n";
        oss << "Source: " << pnp_plugin_source_label(plugin->source)
            << "   Status: " << pnp_plugin_status_label(plugin->status) << "\n";
        if (!plugin->diagnostic.empty())
            oss << "Diagnostic (REFUSED): " << plugin->diagnostic << "\n";
    } else if (row->catalog_idx >= 0) {
        oss << "Bundle: integrated module (no external plugin directory)\n";
    }

    m_module_details->SetValue(wxString::FromUTF8(oss.str()));
    m_btn_uninstall->Enable(plugin != nullptr && plugin->source == PnpPluginSource::Installed);
    m_btn_open_page->Enable(plugin != nullptr && plugin->is_runnable() && !plugin->pages.empty());
}

void PnpPluginDialog::on_module_selected(wxCommandEvent &)
{
    update_selection_details();
}

void PnpPluginDialog::on_module_activated(wxCommandEvent &)
{
    wxCommandEvent dummy;
    on_open_page(dummy);
}

void PnpPluginDialog::on_module_toggled(wxCommandEvent &evt)
{
    const int idx = evt.GetInt();
    if (idx < 0 || static_cast<size_t>(idx) >= m_module_rows.size())
        return;
    const ModuleRow &row = m_module_rows[static_cast<size_t>(idx)];
    if (row.catalog_idx < 0)
        return;
    const bool checked = m_module_list->IsChecked(static_cast<unsigned int>(idx));

    auto &disabled = m_pending.disabled_modules;
    disabled.erase(std::remove(disabled.begin(), disabled.end(), row.id), disabled.end());
    if (!checked) {
        disabled.push_back(row.id);
        m_status_bar->SetLabel(wxString::Format(
            _L("Pending: disable %s (click Apply & Reload to apply live)."), wxString::FromUTF8(row.id)));
    } else {
        m_status_bar->SetLabel(wxString::Format(
            _L("Pending: enable %s (click Apply & Reload to apply live)."), wxString::FromUTF8(row.id)));
    }
    update_selection_details();
}

void PnpPluginDialog::on_claim_selected(wxListEvent &)
{
    refresh_claim_choice();
}

void PnpPluginDialog::on_claim_holder_changed(wxCommandEvent &)
{
    const PnpClaimCatalogEntry *claim = selected_claim();
    if (claim == nullptr)
        return;
    const int sel = m_claim_choice->GetSelection();
    if (sel < 0 || static_cast<size_t>(sel) >= claim->candidates.size())
        return;
    const std::string chosen = claim->candidates[static_cast<size_t>(sel)];
    if (chosen == claim->default_holder)
        m_pending.claim_holders.erase(claim->claim_id);
    else
        m_pending.claim_holders[claim->claim_id] = chosen;

    long item = m_claim_list->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (item >= 0)
        m_claim_list->SetItem(item, 3, wxString::FromUTF8(chosen));
    m_status_bar->SetLabel(wxString::Format(
        _L("Pending: %s holder = %s (click Apply & Reload to apply live)."),
        wxString::FromUTF8(claim->claim_id), wxString::FromUTF8(chosen)));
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
    if (!pnp_install_plugin_bundle(source_dir, pnp_default_plugins_root(), installed, err, backend_probe())) {
        wxMessageBox(wxString::FromUTF8("Plugin installation refused:\n\n" + err),
                     _L("Plugin Install Refused"), wxOK | wxICON_ERROR, this);
        return;
    }

    // Live reload: the new bundle is now in the probe's --module-dir list, so
    // its schema keys/catalog register, presets backfill, and tabs rebuild.
    pnp_live_reload(nullptr, true, true);
    m_state = m_pending = pnp_lifecycle_state();
    refresh_all();
    m_status_bar->SetLabel(wxString::Format(
        _L("Installed '%s' (%s) — SHA-256 audit recorded and settings reloaded live."),
        wxString::FromUTF8(installed.display_name),
        wxString::FromUTF8(installed.version)));
}

void PnpPluginDialog::on_uninstall(wxCommandEvent &)
{
    const PnpPluginRecord *p = selected_plugin();
    if (p == nullptr || p->source != PnpPluginSource::Installed) {
        wxMessageBox(_L("Select an installed external module to uninstall."),
                     _L("Module & Plugin Manager"), wxOK | wxICON_INFORMATION, this);
        return;
    }

    // Copy paths before the reload mutates m_plugins.
    const fs::path bundle_dir = p->bundle_dir;
    const std::string name    = p->display_name.empty() ? p->id : p->display_name;
    std::string err;
    if (!pnp_uninstall_plugin_bundle(bundle_dir, pnp_default_plugins_root(), err)) {
        wxMessageBox(wxString::FromUTF8("Uninstall failed:\n\n" + err),
                     _L("Plugin Uninstall Error"), wxOK | wxICON_ERROR, this);
        return;
    }

    // Live reload drops the uninstalled module from the probe; its keys are
    // deactivated and user edits snapshotted into pnp_unknown_config carriers.
    pnp_live_reload(nullptr, true, true);
    m_state = m_pending = pnp_lifecycle_state();
    refresh_all();
    m_status_bar->SetLabel(wxString::Format(
        _L("Uninstalled '%s' — schema and settings reloaded live."), wxString::FromUTF8(name)));
}

void PnpPluginDialog::on_open_page(wxCommandEvent &)
{
    const PnpPluginRecord *p = selected_plugin();
    if (p == nullptr) {
        // Modules catalogued without an external bundle (e.g. integrated) may
        // still have an installed bundle discovered separately by module id.
        const ModuleRow *row = selected_module_row();
        if (row != nullptr && !row->id.empty())
            pnp_open_plugin_page_for_module(this, row->id);
        else
            wxMessageBox(_L("This module has no external plugin page bundle selected."),
                         _L("Module & Plugin Manager"), wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (p->pages.empty())
        return;
    pnp_open_plugin_page(this, *p);
}

void PnpPluginDialog::on_refresh(wxCommandEvent &)
{
    pnp_live_reload(nullptr, true, true);
    m_state = m_pending = pnp_lifecycle_state();
    refresh_all();
    m_status_bar->SetLabel(_L("Refreshed: re-probed backend module catalog and reloaded settings."));
}

void PnpPluginDialog::on_apply(wxCommandEvent &)
{
    PnpLifecycleState next = m_pending;

    // Rebuild the disabled list from the checkboxes, preserving disabled ids
    // for modules that are not currently loaded (e.g. temporarily uninstalled).
    std::set<std::string> disabled(next.disabled_modules.begin(), next.disabled_modules.end());
    for (size_t i = 0; i < m_module_rows.size(); ++ i) {
        const ModuleRow &row = m_module_rows[i];
        if (row.catalog_idx < 0)
            continue;
        if (m_module_list->IsChecked(static_cast<unsigned int>(i)))
            disabled.erase(row.id);
        else
            disabled.insert(row.id);
    }
    next.disabled_modules.assign(disabled.begin(), disabled.end());
    m_pending = next;

    const PnpLiveReloadReport report = pnp_live_reload(&m_pending, true, true);
    m_state = m_pending = pnp_lifecycle_state();
    refresh_all();
    m_status_bar->SetLabel(wxString::Format(
        _L("Applied live: %zu key(s) added, %zu re-activated, %zu deactivated; %zu preset value(s) preserved/restored."),
        report.sync.added, report.sync.activated_keys.size(), report.sync.deactivated_keys.size(),
        report.presets_migrated + report.carriers_migrated));
}

} // namespace GUI
} // namespace Slic3r
