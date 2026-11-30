#pragma once

// PnpPluginDialog & PnpPluginPageDialog: GUI surfaces for discovering, installing,
// uninstalling, auditing, and viewing pages of Wasm plugins (UpstreamSyncMap ticket 11).

#include "PnpPluginManager.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <wx/dialog.h>

class wxButton;
class wxListCtrl;
class wxListEvent;
class wxStaticText;
class wxTextCtrl;
class wxWebView;
class wxWebViewEvent;

namespace Slic3r {
namespace GUI {

// Hosts a single manifest-declared plugin HTML page in a sandboxed wxWebView with
// strict CSP and the single read-only `window.pnpPlugin.pageData(pageId, request)` bridge.
class PnpPluginPageDialog : public wxDialog
{
public:
    PnpPluginPageDialog(wxWindow              *parent,
                        const PnpPluginRecord &plugin,
                        const PnpPluginPage   &page);
    ~PnpPluginPageDialog() override;

private:
    void on_webview_loaded(wxWebViewEvent &evt);
    void on_navigation_request(wxWebViewEvent &evt);
    void on_script_message(wxWebViewEvent &evt);
    void resolve_js_call(long long call_id, bool ok, const std::string &payload);

    PnpPluginRecord                m_plugin;
    PnpPluginPage                  m_page;
    wxWebView                     *m_browser { nullptr };
    bool                           m_page_navigated { false };
    std::string                    m_allowed_origin;
    std::shared_ptr<std::atomic<bool>> m_alive;
};

// Main Plugins management dialog: lists installed and search-path Wasm plugins,
// shows SHA-256 audit status (Verified / Unverified / Modified / Invalid), and
// lets the user install from a folder, uninstall, refresh, or open a plugin page.
class PnpPluginDialog : public wxDialog
{
public:
    explicit PnpPluginDialog(wxWindow *parent);

private:
    void refresh_plugins();
    void update_selection_details();
    const PnpPluginRecord *selected_plugin() const;

    void on_item_selected(wxListEvent &evt);
    void on_item_activated(wxListEvent &evt);
    void on_install(wxCommandEvent &evt);
    void on_uninstall(wxCommandEvent &evt);
    void on_open_page(wxCommandEvent &evt);
    void on_refresh(wxCommandEvent &evt);

    std::vector<PnpPluginRecord> m_plugins;
    wxListCtrl                  *m_list { nullptr };
    wxTextCtrl                  *m_details { nullptr };
    wxStaticText                *m_status_bar { nullptr };
    wxButton                    *m_btn_install { nullptr };
    wxButton                    *m_btn_uninstall { nullptr };
    wxButton                    *m_btn_open_page { nullptr };
    wxButton                    *m_btn_refresh { nullptr };
};

} // namespace GUI
} // namespace Slic3r
