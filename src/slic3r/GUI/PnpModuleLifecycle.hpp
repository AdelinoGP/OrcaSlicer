#pragma once

// PNP fork (PnpModularFrontendMap ticket 09): unified live-reload coordinator.
//
// One entry point (pnp_live_reload) wires: persisted module/claim selection
// (pnp_disabled_modules / pnp_claim_holders) -> backend re-probe with installed
// plugin dirs -> disabled-filtered schema -> append-only key registry sync ->
// PnpKeyUniverse update -> live preset backfill / carrier migration ->
// settings tab rebuild, without an app restart. Called at startup (registry
// sync only, before PresetBundle exists), from Preferences re-probe, and from
// the unified Module & Plugin Manager Apply/install/uninstall actions.

#include "PnpModuleCatalog.hpp"

#include "libslic3r/PrintConfig.hpp"

#include <vector>

namespace Slic3r {
class AppConfig;
namespace GUI {

struct PnpLiveReloadReport
{
    bool                  backend_available { false };
    PnpConfigKeySyncResult sync;
    std::vector<std::string> active_keys;
    size_t                presets_hydrated { 0 };
    size_t                presets_migrated { 0 };
    size_t                carriers_migrated { 0 };
};

// Load the persisted module/claim selection from AppConfig into the process
// state. Call once at startup before the first probe.
void pnp_lifecycle_init_from_app_config(const AppConfig &app_config);

// Current selection (thread-safe copy; read by the slicing worker when
// injecting the reserved lifecycle config keys into the translated config).
PnpLifecycleState pnp_lifecycle_state();

// Replace the selection, optionally persisting it to AppConfig
// (`pnp_disabled_modules` / `pnp_claim_holders`).
void pnp_lifecycle_set_state(const PnpLifecycleState &state, bool persist);

// Reconcile the append-only config-key registry + PnpKeyUniverse against the
// backend's current schema_json, filtered by the current disabled modules.
// Safe before PresetBundle exists (startup path). Returns empty on no schema.
PnpConfigKeySyncResult pnp_lifecycle_sync_registry_from_probe();

// Full live reload. When new_state is non-null it is installed/persisted
// first. when do_probe is true the backend is re-probed (including installed
// plugin dirs) and failure/drift notifications are refreshed. When a
// PresetBundle is live, activated/added keys are backfilled into every preset
// with matching carriers migrated out; deactivated keys have user-edited
// values snapshotted into pnp_unknown_config carriers and hidden; settings
// tabs are rebuilt.
PnpLiveReloadReport pnp_live_reload(const PnpLifecycleState *new_state = nullptr,
                                    bool                     do_probe   = true,
                                    bool                     refresh_ui = true);

} // namespace GUI
} // namespace Slic3r
