#include "PnpModuleLifecycle.hpp"

#include "GUI_App.hpp"
#include "MainFrame.hpp"
#include "PnpBackend.hpp"
#include "PnpConfigKeys.hpp"
#include "PnpConfigTranslator.hpp"
#include "Plater.hpp"
#include "Tab.hpp"

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"

#include <mutex>

#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>

namespace Slic3r { namespace GUI {

namespace {

std::mutex        g_lifecycle_mutex;
PnpLifecycleState g_lifecycle_state;

constexpr const char *APP_CONFIG_DISABLED_KEY = "pnp_disabled_modules";
constexpr const char *APP_CONFIG_HOLDERS_KEY  = "pnp_claim_holders";

void refresh_pnp_settings_tabs()
{
    for (Tab *tab : wxGetApp().tabs_list) {
        if (tab == nullptr)
            continue;
        if (tab->rebuild_pnp_pages())
            continue;
        // Other tabs' controls read the amber "pnp does not bind this" tint
        // when they build; clearing their page controls makes the next
        // activation rebuild them with the updated universe.
        tab->clear_pages();
        if (wxGetApp().mainframe != nullptr &&
            wxGetApp().mainframe->is_active_and_shown_tab(tab))
            tab->activate_selected_page([]() {});
    }
}

} // namespace

void pnp_lifecycle_init_from_app_config(const AppConfig &app_config)
{
    PnpLifecycleState state = pnp_lifecycle_state_from_json_strings(
        app_config.get(APP_CONFIG_DISABLED_KEY), app_config.get(APP_CONFIG_HOLDERS_KEY));
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    g_lifecycle_state = std::move(state);
}

PnpLifecycleState pnp_lifecycle_state()
{
    std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
    return g_lifecycle_state;
}

void pnp_lifecycle_set_state(const PnpLifecycleState &state, bool persist)
{
    {
        std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
        g_lifecycle_state = state;
    }
    if (!persist)
        return;
    if (AppConfig *app_config = wxGetApp().app_config; app_config != nullptr) {
        app_config->set(APP_CONFIG_DISABLED_KEY, pnp_lifecycle_disabled_json(state));
        app_config->set(APP_CONFIG_HOLDERS_KEY, pnp_lifecycle_holders_json(state));
        app_config->save();
    }
}

PnpConfigKeySyncResult pnp_lifecycle_sync_registry_from_probe()
{
    const std::string &schema_json = PnpBackend::get().schema_json();
    if (schema_json.empty())
        return {};

    const nlohmann::json doc = nlohmann::json::parse(schema_json, nullptr, false);
    if (doc.is_discarded() || !doc.is_object())
        return {};

    const PnpLifecycleState state = pnp_lifecycle_state();
    const nlohmann::json effective = pnp_schema_doc_with_disabled_modules(doc, state.disabled_modules);

    PnpConfigKeySyncResult sync = PnpConfigKeys::sync_from_schema_document(effective);

    PnpConfigTranslator::PnpKeyUniverse universe =
        PnpConfigTranslator::pnp_key_universe_from_schema(effective);
    BOOST_LOG_TRIVIAL(info) << "pnp: config key universe has " << universe.size() << " keys ("
                            << pnp_active_config_keys().size() << " active registered keys)";
    PnpConfigTranslator::set_pnp_key_universe(std::move(universe));
    PnpConfigTranslator::set_pnp_claim_catalog(
        PnpConfigTranslator::pnp_claim_catalog_from_schema(effective));
    return sync;
}

PnpLiveReloadReport pnp_live_reload(const PnpLifecycleState *new_state,
                                    bool                     do_probe,
                                    bool                     refresh_ui)
{
    PnpLiveReloadReport report;

    if (new_state != nullptr)
        pnp_lifecycle_set_state(*new_state, true);

    PnpBackend &backend = PnpBackend::get();
    if (do_probe) {
        backend.probe();
        backend.show_failure_notification();
        // show_failure_notification() may close the CustomNotification slot on
        // a successful re-probe, so the drift report has to run after it.
        report_pnp_schema_drift();
    }
    report.backend_available = backend.available();
    report.sync              = pnp_lifecycle_sync_registry_from_probe();

    std::vector<std::string> backfill_keys = report.sync.added_keys;
    backfill_keys.insert(backfill_keys.end(), report.sync.activated_keys.begin(),
                         report.sync.activated_keys.end());
    const std::vector<std::string> &deactivated = report.sync.deactivated_keys;

    PresetBundle *bundle = wxGetApp().preset_bundle;
    if (bundle != nullptr) {
        auto visit_collections = [&](auto &&fn) {
            fn(bundle->prints);
            fn(bundle->filaments);
            fn(bundle->printers);
        };

        // Hide disabled/uninstalled module keys: snapshot user-edited values
        // into carriers, then erase the live options from every preset.
        if (!deactivated.empty()) {
            visit_collections([&](PresetCollection &collection) {
                pnp_snapshot_preset_collection(collection, deactivated);
            });
            Plater *plater = wxGetApp().plater();
            if (plater != nullptr) {
                for (const std::string &key : deactivated) {
                    if (pnp_snapshot_config_key(key, bundle->project_config,
                                                plater->model().pnp_unknown_config))
                        ++ report.carriers_migrated;
                }
            }
        }

        // Backfill new / re-enabled keys into live presets and migrate matching
        // carrier entries back into the live config.
        if (!backfill_keys.empty()) {
            visit_collections([&](PresetCollection &collection) {
                const PnpPresetMigrationResult r =
                    pnp_backfill_preset_collection(collection, backfill_keys);
                report.presets_hydrated += r.hydrated;
                report.presets_migrated += r.migrated;
            });
            Plater *plater = wxGetApp().plater();
            if (plater != nullptr) {
                for (const std::string &key : backfill_keys) {
                    if (pnp_backfill_config_key(key, bundle->project_config,
                                                plater->model().pnp_unknown_config))
                        ++ report.carriers_migrated;
                }
            }
        }

        if (refresh_ui)
            refresh_pnp_settings_tabs();
    }

    report.active_keys = pnp_active_config_keys();
    BOOST_LOG_TRIVIAL(info) << "pnp: live reload done: +" << report.sync.added << " keys, "
                            << report.sync.activated_keys.size() << " re-activated, "
                            << report.sync.deactivated_keys.size() << " deactivated; presets hydrated="
                            << report.presets_hydrated << " migrated=" << report.presets_migrated
                            << " carriers=" << report.carriers_migrated;
    return report;
}

}} // namespace Slic3r::GUI
