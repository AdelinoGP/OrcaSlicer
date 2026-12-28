#pragma once

// PnpPluginDialog & PnpPluginPageDialog: GUI surfaces for discovering, installing,
// uninstalling, auditing, and viewing pages of Wasm plugins (UpstreamSyncMap
// ticket 11), upgraded by PnpModularFrontendMap ticket 09 into a unified
// Module & Plugin Manager driven by the backend Module Catalog + claims[].

#include "PnpModuleCatalog.hpp"
#include "PnpModuleLifecycle.hpp"
#include "PnpPluginManager.hpp"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <wx/dialog.h>

class wxButton;
class wxCheckListBox;
class wxChoice;
class wxListCtrl;
class wxListEvent;
class wxNotebook;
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

// Unified Module & Plugin Manager:
//   * Installed Modules & Plugins: integrated + external modules from the
//     backend Module Catalog with per-module enable/disable toggles backed by
//     `pnp_disabled_modules`, install/uninstall of audited bundles, and
//     `[[pages]]` launcher.
//   * Role Claim Holders: selectable claims[] from the backend catalog backed
//     by `pnp_claim_holders`.
// Applying triggers pnp_live_reload(): live re-probe with installed plugin dirs,
// append-only registry sync, preset carrier migration and tab rebuild.
class PnpPluginDialog : public wxDialog
{
public:
    explicit PnpPluginDialog(wxWindow *parent);

private:
    struct ModuleRow
    {
        std::string id;
        int         catalog_idx { -1 };
        int         plugin_idx { -1 };
        bool        toggleable { true };
        bool        enabled_by_default { true };
    };

    void refresh_all();
    void refresh_plugins();
    void refresh_catalog();
    void refresh_module_list();
    void refresh_claim_list();
    void refresh_claim_choice();
    void update_selection_details();
    const PnpPluginRecord *selected_plugin() const;
    const ModuleRow *selected_module_row() const;
    const PnpClaimCatalogEntry *selected_claim() const;
    ModuleRow *module_row_for_id(const std::string &id);

    void on_item_selected(wxListEvent &evt);
    void on_item_activated(wxListEvent &evt);
    void on_module_selected(wxCommandEvent &evt);
    void on_module_toggled(wxCommandEvent &evt);
    void on_module_activated(wxCommandEvent &evt);
    void on_claim_selected(wxListEvent &evt);
    void on_claim_holder_changed(wxCommandEvent &evt);
    void on_install(wxCommandEvent &evt);
    void on_uninstall(wxCommandEvent &evt);
    void on_open_page(wxCommandEvent &evt);
    void on_refresh(wxCommandEvent &evt);
    void on_apply(wxCommandEvent &evt);

    std::vector<PnpPluginRecord>  m_plugins;
    PnpModuleCatalog              m_catalog;
    std::vector<ModuleRow>        m_module_rows;
    PnpLifecycleState             m_state;
    PnpLifecycleState             m_pending;

    wxNotebook      *m_notebook { nullptr };
    wxCheckListBox  *m_module_list { nullptr };
    wxTextCtrl      *m_module_details { nullptr };
    wxListCtrl      *m_claim_list { nullptr };
    wxChoice        *m_claim_choice { nullptr };
    wxStaticText    *m_claim_label { nullptr };
    wxTextCtrl      *m_claim_details { nullptr };
    wxTextCtrl      *m_details { nullptr };
    wxStaticText    *m_status_bar { nullptr };
    wxButton        *m_btn_install { nullptr };
    wxButton        *m_btn_uninstall { nullptr };
    wxButton        *m_btn_open_page { nullptr };
    wxButton        *m_btn_refresh { nullptr };
    wxButton        *m_btn_apply { nullptr };
};

} // namespace GUI
} // namespace Slic3r
