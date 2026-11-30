#pragma once

// PnpPluginManager: Wasm-only plugin discovery, bundle install/uninstall, and
// SHA-256 audit for Orca(pnp_gui) (UpstreamSyncMap ticket 11 / ticket 12 P3.1-P3.7).
//
// No Python or pybind11 runtime is embedded. Every plugin is a directory bundle
// containing a TOML module manifest (`plugin.toml` or `<stem>.toml`), a paired
// Wasm component (`plugin.wasm`), optional `pages/*.{html,css,js}` assets, and
// optional `LICENSE`.
//
// Installed bundles live under `<data_dir>/plugins/<sanitized_id>/` and carry
// `.pnp-audit.json` with SHA-256 digests recorded at install time. Any hash
// mismatch marks the plugin Modified and refuses to run it until re-installed.
// Modules discovered through SLICER_MODULE_PATH or extra search dirs have no
// install record, are marked Unverified, and may run.

#include <string>
#include <vector>

#include <boost/filesystem/path.hpp>

namespace Slic3r {
namespace GUI {

enum class PnpPluginSource {
    Installed,
    SearchPath,
};

enum class PnpPluginStatus {
    Verified,   // Installed bundle whose SHA-256 audit matches all recorded files.
    Unverified, // Search-path module with no install audit record (runnable).
    Modified,   // Installed bundle whose files do not match .pnp-audit.json (refused).
    Invalid,    // Malformed manifest, missing stage/wasm, or invalid page asset (refused).
};

struct PnpPluginPage {
    std::string name;
    std::string title;
    std::string entry; // Relative path under pages/, e.g. "pages/status.html"
};

struct PnpPluginRecord {
    std::string id;
    std::string version;
    std::string display_name;
    std::string description;
    std::string author;
    std::string license;
    std::string stage;
    std::vector<PnpPluginPage> pages;

    boost::filesystem::path bundle_dir;
    boost::filesystem::path manifest_path;
    boost::filesystem::path wasm_path;

    PnpPluginSource source { PnpPluginSource::Installed };
    PnpPluginStatus status { PnpPluginStatus::Invalid };
    std::string     diagnostic;

    bool is_runnable() const
    {
        return status == PnpPluginStatus::Verified || status == PnpPluginStatus::Unverified;
    }

    bool has_page(const std::string &page_id) const;
    const PnpPluginPage *find_page(const std::string &page_id) const;
};

// Lowercase hex SHA-256 digest of a file using OpenSSL EVP.
std::string pnp_sha256_file_hex(const boost::filesystem::path &path, std::string &err);

// Default user plugin install directory: `<data_dir>/plugins`.
boost::filesystem::path pnp_default_plugins_root();

// Inspect a single plugin bundle directory, parse/validate its manifest, and
// verify its `.pnp-audit.json` SHA-256 record when installed (or present).
PnpPluginRecord pnp_inspect_plugin_bundle(const boost::filesystem::path &bundle_dir,
                                          PnpPluginSource                source);

// Discover all plugins in `plugins_root` (Installed) plus `SLICER_MODULE_PATH`
// and `extra_search_dirs` (SearchPath).
std::vector<PnpPluginRecord> pnp_discover_plugins(
    const boost::filesystem::path              &plugins_root,
    const std::vector<boost::filesystem::path> &extra_search_dirs = {});

// Validate `source_dir`, copy its allowed bundle files into a staging directory
// under `plugins_root`, write `.pnp-audit.json`, and atomically install it.
// Leaves no partial install on failure.
bool pnp_install_plugin_bundle(const boost::filesystem::path &source_dir,
                               const boost::filesystem::path &plugins_root,
                               PnpPluginRecord               &out_record,
                               std::string                   &err);

// Remove an installed plugin bundle directory that is a direct child of `plugins_root`.
bool pnp_uninstall_plugin_bundle(const boost::filesystem::path &bundle_dir,
                                 const boost::filesystem::path &plugins_root,
                                 std::string                   &err);

// Return the bundle directories of every runnable Installed plugin (Verified only;
// Modified and Invalid bundles are excluded). Passed to `pnp_cli slice --module-dir`.
std::vector<boost::filesystem::path> pnp_active_installed_plugin_dirs(
    const boost::filesystem::path &plugins_root);

// Human-readable label for status / source.
const char *pnp_plugin_status_label(PnpPluginStatus status);
const char *pnp_plugin_source_label(PnpPluginSource source);

// Allowed CSP header value per ticket 12 P3.5.
constexpr const char *PNP_PLUGIN_PAGE_CSP =
    "default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; "
    "img-src 'self' data:; connect-src 'none'";

} // namespace GUI
} // namespace Slic3r
