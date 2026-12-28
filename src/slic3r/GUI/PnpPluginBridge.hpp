#pragma once

// PNP fork (PnpModularFrontendMap ticket 11): versioned `window.pnpPlugin` v1
// bridge contract, per-plugin sandbox origin derivation, schema-validated
// ownership-tiered config patch core, and config value JSON conversion.
//
// GUI-free by design so the same contract stays unit-testable and shareable
// with sandboxed `<iframe>` hosts (pnp-web): no wx, no file IO, no logging.
//
// The JavaScript contract implemented by pnp_plugin_build_bridge_script() is
// documented in docs/PnpModularFrontendMap/assets/04-pnp-plugin-bridge-v1.md.

#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"

namespace Slic3r { namespace GUI {

// JS bridge contract version surfaced as `window.pnpPlugin.version`.
constexpr const char *PNP_PLUGIN_BRIDGE_VERSION = "1";

// ---- Security / isolated per-plugin origins --------------------------------

// Sanitize a plugin module id into a DNS-safe, lowercase host label prefix.
// Allowed characters are [a-z0-9.-]; runs of other characters collapse to a
// single '-'; empty/dot-only labels become "plugin".
std::string pnp_plugin_sanitize_host_label(const std::string &plugin_id);

// `https://<sanitized-plugin-id>.pnp-plugin.local` (no trailing slash).
std::string pnp_plugin_virtual_host(const std::string &plugin_id);

// `https://<sanitized-plugin-id>.pnp-plugin.local/` — the only origin a plugin
// page may navigate within.
std::string pnp_plugin_origin(const std::string &plugin_id);

// Off-origin navigation veto: true only for `about:blank` or a URL inside the
// plugin's own allowed origin (path traversal / backslash / control chars
// rejected).
bool pnp_plugin_navigation_allowed(const std::string &allowed_origin,
                                   const std::string &url);

// Allowed strict CSP value for plugin pages (no network connect, self scripts).
std::string pnp_plugin_csp_header();

// Build the document-start user script injecting `window.pnpPlugin` v1 for a
// plugin whose manifest declares `allowed_pages`. The script enforces the
// strict CSP meta tag, exposes the frozen versioned bridge and speaks both the
// wxWebView script-message transport and the sandboxed-iframe postMessage
// transport.
std::string pnp_plugin_build_bridge_script(const std::vector<std::string> &allowed_pages);

// ---- Schema validation / ownership tiers -----------------------------------

// Live schema metadata for one config key, resolved from Orca's registered
// `print_config_def` and the dynamic PnP registry.
struct PnpConfigKeySpec
{
    std::string              key;
    ConfigOptionType         type { coNone };
    bool                     active { true };
    bool                     internal { false };
    // Module id that owns the key (`PnpConfigKeyMeta.module`), or "host" for
    // Orca built-ins and host[] keys.
    std::string              owner_module { "host" };
    double                   min { -3.4028234663852886e+38 }; // -FLT_MAX
    double                   max {  3.4028234663852886e+38 }; //  FLT_MAX
    std::vector<std::string> enum_values;
};

// Lookup a key against the live registry: fails with code "unknown_key",
// "inactive_key" or "internal_key" when the key is absent, inactive, or
// internal (internal keys are neither readable nor patchable by pages).
using PnpConfigKeySpecLookup = std::function<bool(const std::string &key,
                                                  PnpConfigKeySpec &out_spec,
                                                  std::string &out_code,
                                                  std::string &out_reason)>;

// Lookup against Orca's live `print_config_def` + PnpConfigKeyRegistry.
bool pnp_lookup_live_config_key_spec(const std::string &key,
                                     PnpConfigKeySpec &out_spec,
                                     std::string &out_code,
                                     std::string &out_reason);

struct PnpPatchValueCheck
{
    bool          ok { false };
    nlohmann::json normalized;
    std::string   code;
    std::string   reason;
};

// Validate one proposed JSON value against `spec` (type, range, enum domain).
// `code` on failure is one of: inactive_key, internal_key, invalid_type,
// out_of_range, invalid_enum, unsupported_type.
PnpPatchValueCheck pnp_validate_patch_value(const PnpConfigKeySpec &spec,
                                            const nlohmann::json &value);

struct PnpPatchDiff
{
    std::string    key;
    nlohmann::json old_value;
    nlohmann::json new_value;
    std::string    owner_module;
};

struct PnpPatchRejection
{
    std::string key;
    std::string code;
    std::string reason;
};

// Result of validating + classifying a patch before any state mutation.
// `direct` = valid keys owned by the calling plugin's own module; they apply
// immediately. `needs_confirmation` = valid cross-module or host keys; they
// require an explicit user confirmation diff modal before applying.
struct PnpPatchPlan
{
    std::vector<PnpPatchDiff>      direct;
    std::vector<PnpPatchDiff>      needs_confirmation;
    std::vector<PnpPatchRejection> rejected;
    std::string                    error; // non-empty when patch itself is malformed
    bool ok() const { return error.empty(); }
};

// Validate every key in `patch` (JSON object of {key: value}) BEFORE any
// mutation. `get_current_value` supplies the current value for the diff.
PnpPatchPlan pnp_plan_config_patch(
    const std::string &plugin_module_id,
    const nlohmann::json &patch,
    const PnpConfigKeySpecLookup &lookup,
    const std::function<nlohmann::json(const std::string &)> &get_current_value);

struct PnpPatchApplied
{
    std::string    key;
    nlohmann::json old_value;
    nlohmann::json new_value;
    std::string    owner_module;
};

struct PnpPatchResult
{
    std::vector<PnpPatchApplied>   applied;
    std::vector<PnpPatchRejection> rejected;
    std::vector<PnpPatchDiff>      user_cancelled;

    nlohmann::json to_json() const;
};

using PnpPatchConfirmFn = std::function<bool(const std::vector<PnpPatchDiff> &)>;
using PnpPatchApplyFn   = std::function<bool(const PnpPatchDiff &, std::string &error)>;

// Apply `plan.direct` immediately through `apply`; ask `confirm` once for
// `plan.needs_confirmation` and apply only if confirmed. Returns the structured
// `{ applied, rejected, user_cancelled }` result surfaced to JS.
PnpPatchResult pnp_execute_config_patch(const PnpPatchPlan &plan,
                                        const PnpPatchConfirmFn &confirm,
                                        const PnpPatchApplyFn &apply);

// Human-readable confirmation modal body with exact key diff lines:
//   key: old_value -> new_value  (owner: module)
std::string pnp_format_patch_confirmation(const std::string &plugin_id,
                                          const std::vector<PnpPatchDiff> &diffs);

// `onConfigChanged` event JSON broadcast to open plugin pages.
nlohmann::json pnp_patch_changed_event_json(const std::vector<PnpPatchApplied> &applied,
                                            const std::string &source_plugin_id);

// Validate the optional `keys` argument of `getConfig(keys?)` against the live
// registry; nullptr means "all active non-internal registered PnP keys".
bool pnp_validate_get_config_keys(const std::vector<std::string> *requested_keys,
                                  std::vector<std::string> &out_keys,
                                  std::string &out_error);

// ---- Config value conversion / mutation ------------------------------------

// Serialize a ConfigOption to its JSON representation (enums as wire strings,
// percent values as numbers, float-or-percent percent values as "N%" strings).
nlohmann::json pnp_config_option_to_json(const ConfigOption *opt);

// Current value of `key` in `config` (or the definition default when absent).
nlohmann::json pnp_config_value_to_json(const DynamicPrintConfig &config,
                                        const std::string &key);

// Construct and set a schema-normalized JSON value into `config` (using the
// live ConfigOptionDef's type/enum map). Returns false with `error` on
// unsupported types, missing definition, or conversion failure.
bool pnp_apply_json_value_to_config(DynamicPrintConfig &config,
                                    const std::string &key,
                                    const nlohmann::json &value,
                                    std::string &error);

}} // namespace Slic3r::GUI
