#pragma once

// PNP fork (PnpModularFrontendMap ticket 10): pure translation/schema-guard of
// per-object, per-modifier-volume and per-layer-range overrides in a PnP 3MF
// export. model_settings.config and layer_config_ranges.xml store Orca keys
// and raw string values; before pnp_cli reads the export, each scope's delta
// is routed through PnpConfigTranslator (identity + curated transforms) and
// validated by the schema guard, so overrides arrive translated exactly like
// the global project_settings.config sidecar.
//
// GUI-free so the translation/XML rewrite stays unit-testable without wx.

#include <map>
#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

#include <nlohmann/json_fwd.hpp>

#include "PnpConfigWarning.hpp"

namespace Slic3r {
class DynamicPrintConfig;

namespace GUI {

// Translate one override scope's authored fields (raw Orca key -> authored
// string value) into translated PnP key -> serialized text value. `base_config`
// supplies global resolution references (nozzle diameter, travel speed, ...)
// without contributing its own keys to the result. `schema_doc` may be null to
// skip the schema guard.
std::map<std::string, std::string> translate_pnp_override_fields(
    const std::map<std::string, std::string>& authored,
    const DynamicPrintConfig*                 base_config,
    const nlohmann::json*                     schema_doc,
    std::vector<PnpConfigWarning>*            warnings = nullptr);

// Rewrite Metadata/model_settings.config XML, translating every object-level
// and part-level config metadata entry in place.
std::string rewrite_pnp_model_settings_xml(
    const std::string&                        xml,
    const DynamicPrintConfig*                 base_config,
    const nlohmann::json*                     schema_doc,
    std::vector<PnpConfigWarning>*            warnings = nullptr);

// Rewrite Metadata/layer_config_ranges.xml, translating each <range>'s
// <option> configuration entries in place.
std::string rewrite_pnp_layer_ranges_xml(
    const std::string&                        xml,
    const DynamicPrintConfig*                 base_config,
    const nlohmann::json*                     schema_doc,
    std::vector<PnpConfigWarning>*            warnings = nullptr);

// Rewrite the two override-bearing members of an exported 3MF archive. A
// missing member is skipped (bare meshes have neither). Returns false only on
// archive I/O failure.
bool rewrite_pnp_3mf_model_overrides(
    const boost::filesystem::path&            path,
    const DynamicPrintConfig*                 base_config,
    const nlohmann::json*                     schema_doc,
    std::vector<PnpConfigWarning>*            warnings = nullptr);

} // namespace GUI
} // namespace Slic3r
