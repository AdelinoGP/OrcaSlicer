#include "PnpPluginManager.hpp"

#include "libslic3r/Utils.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>

#include <boost/filesystem.hpp>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>

namespace Slic3r {
namespace GUI {

namespace fs = boost::filesystem;

namespace {

constexpr const char *AUDIT_FILENAME = ".pnp-audit.json";

std::string trim_ws(const std::string &s)
{
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start])))
        ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1])))
        --end;
    return s.substr(start, end - start);
}

bool is_safe_relative_path(const std::string &rel)
{
    if (rel.empty() || rel.front() == '/' || rel.front() == '\\')
        return false;
    if (rel.size() >= 2 && std::isalpha(static_cast<unsigned char>(rel[0])) && rel[1] == ':')
        return false;
    fs::path p(rel);
    if (p.is_absolute())
        return false;
    for (const auto &comp : p) {
        std::string s = comp.string();
        if (s.empty() || s == "." || s == "..")
            return false;
    }
    return true;
}

bool has_symlink_component(const fs::path &root, const std::string &rel)
{
    fs::path cur = root;
    for (const auto &comp : fs::path(rel)) {
        cur /= comp;
        boost::system::error_code ec;
        fs::file_status st = fs::symlink_status(cur, ec);
        if (!ec && st.type() == fs::symlink_file)
            return true;
    }
    return false;
}

bool is_allowed_page_asset_ext(const fs::path &p)
{
    std::string ext = p.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".html" || ext == ".css" || ext == ".js";
}

bool is_valid_wasm_binary(const fs::path &wasm_path, std::string &err)
{
    std::ifstream in(wasm_path.string(), std::ios::binary);
    if (!in) {
        err = "cannot open wasm binary: " + wasm_path.string();
        return false;
    }
    std::array<unsigned char, 8> header {};
    in.read(reinterpret_cast<char *>(header.data()), static_cast<std::streamsize>(header.size()));
    if (in.gcount() < 8) {
        err = "wasm file is truncated (< 8 bytes)";
        return false;
    }
    if (header[0] != 0x00 || header[1] != 0x61 || header[2] != 0x73 || header[3] != 0x6d) {
        err = "wasm file does not start with \\0asm magic";
        return false;
    }
    // Check file size > 8 (placeholder wasm files are 8 bytes).
    boost::system::error_code ec;
    auto sz = fs::file_size(wasm_path, ec);
    if (ec || sz <= 8) {
        err = "wasm file is a placeholder (<= 8 bytes), not a compiled component";
        return false;
    }
    return true;
}

bool iequals(const std::string &a, const std::string &b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

std::string sanitize_plugin_dir_name(const std::string &id)
{
    std::string out;
    out.reserve(id.size());
    for (unsigned char c : id) {
        if (std::isalnum(c) || c == '.' || c == '-' || c == '_')
            out.push_back(static_cast<char>(c));
        else
            out.push_back('_');
    }
    if (out.empty() || out == "." || out == "..")
        out = "plugin";
    return out;
}

fs::path find_manifest_in_dir(const fs::path &bundle_dir)
{
    boost::system::error_code ec;
    fs::path preferred = bundle_dir / "plugin.toml";
    if (fs::is_regular_file(preferred, ec))
        return preferred;

    std::vector<fs::path> candidates;
    for (fs::directory_iterator it(bundle_dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path &p = it->path();
        if (p.extension() == ".toml" && p.filename().string() != "Cargo.toml" &&
            fs::is_regular_file(p, ec)) {
            candidates.push_back(p);
        }
    }
    if (candidates.empty())
        return {};
    std::sort(candidates.begin(), candidates.end());
    return candidates.front();
}

// Validate [[pages]] entries delivered by the backend Module Catalog: same
// bundle-hygiene rules as before (relative pages/*.html, no traversal, no
// symlinks, file exists) but the declarations come from the backend catalog,
// not a hand-rolled TOML parser.
bool validate_catalog_pages(const PnpPluginRecord &rec, std::string &err)
{
    std::set<std::string> seen_pages;
    for (const auto &page : rec.pages) {
        if (page.name.empty() || page.title.empty() || page.entry.empty()) {
            err = "each [[pages]] entry must declare non-empty name, title, and entry";
            return false;
        }
        if (!seen_pages.insert(page.name).second) {
            err = "duplicate plugin page name '" + page.name + "' in [[pages]]";
            return false;
        }
        std::string entry = page.entry;
        std::replace(entry.begin(), entry.end(), '\\', '/');
        if (!is_safe_relative_path(entry) || entry.rfind("pages/", 0) != 0 ||
            entry.size() < 6 || entry.substr(entry.size() - 5) != ".html") {
            err = "plugin page entry '" + entry +
                  "' must be a relative 'pages/*.html' path with no traversal";
            return false;
        }
        if (has_symlink_component(rec.bundle_dir, entry)) {
            err = "plugin page entry '" + entry + "' must not traverse symlinks";
            return false;
        }
        boost::system::error_code ec;
        if (!fs::is_regular_file(rec.bundle_dir / entry, ec)) {
            err = "plugin page entry '" + entry + "' does not exist in bundle";
            return false;
        }
    }
    return true;
}

bool verify_audit_file(const PnpPluginRecord &rec, std::string &err)
{
    fs::path                  audit_path = rec.bundle_dir / AUDIT_FILENAME;
    boost::system::error_code ec;
    if (!fs::is_regular_file(audit_path, ec)) {
        err = "installed plugin bundle is modified: missing " + std::string(AUDIT_FILENAME);
        return false;
    }

    nlohmann::json doc;
    try {
        std::ifstream in(audit_path.string());
        in >> doc;
    } catch (const std::exception &e) {
        err = std::string("installed plugin bundle is modified: corrupt audit record: ") + e.what();
        return false;
    }

    if (!doc.is_object() || doc.value("schema_version", 0) != 1 || !doc.contains("files") ||
        !doc["files"].is_object()) {
        err = "installed plugin bundle is modified: invalid audit record schema";
        return false;
    }

    const auto &files     = doc["files"];
    std::string wasm_name = rec.wasm_path.filename().string();
    if (!files.contains(wasm_name) || !files[wasm_name].is_string()) {
        err = "installed plugin bundle is modified: audit record does not cover '" + wasm_name + "'";
        return false;
    }

    for (auto it = files.begin(); it != files.end(); ++it) {
        const std::string rel = it.key();
        if (!it.value().is_string()) {
            err = "installed plugin bundle is modified: non-string digest for '" + rel + "'";
            return false;
        }
        if (!is_safe_relative_path(rel)) {
            err = "installed plugin bundle is modified: unsafe path '" + rel + "' in audit record";
            return false;
        }
        if (has_symlink_component(rec.bundle_dir, rel)) {
            err = "installed plugin bundle is modified: symlink not allowed at '" + rel + "'";
            return false;
        }
        std::string expected = trim_ws(it.value().get<std::string>());
        std::string hash_err;
        std::string actual = pnp_sha256_file_hex(rec.bundle_dir / rel, hash_err);
        if (actual.empty()) {
            err = "installed plugin bundle is modified: cannot hash '" + rel + "': " + hash_err;
            return false;
        }
        if (!iequals(actual, expected)) {
            err = "installed plugin bundle is modified: SHA-256 mismatch for '" + rel + "'";
            return false;
        }
    }

    return true;
}

std::vector<fs::path> split_env_paths(const char *env_val)
{
    std::vector<fs::path> out;
    if (env_val == nullptr || *env_val == '\0')
        return out;
#ifdef _WIN32
    constexpr char SEP = ';';
#else
    constexpr char SEP = ':';
#endif
    std::string s(env_val);
    size_t      start = 0;
    while (start <= s.size()) {
        size_t pos   = s.find(SEP, start);
        size_t len   = (pos == std::string::npos) ? (s.size() - start) : (pos - start);
        std::string part = trim_ws(s.substr(start, len));
        if (!part.empty())
            out.emplace_back(part);
        if (pos == std::string::npos)
            break;
        start = pos + 1;
    }
    return out;
}

// Locate manifest + companion wasm and validate local bundle hygiene without
// consulting the backend catalog. Shared by inspect and the probe-free
// active-installed-dirs scan.
bool resolve_bundle_files(PnpPluginRecord &rec, std::string &err)
{
    boost::system::error_code ec;
    if (!fs::is_directory(rec.bundle_dir, ec)) {
        err = "plugin directory does not exist: " + rec.bundle_dir.string();
        return false;
    }
    rec.manifest_path = find_manifest_in_dir(rec.bundle_dir);
    if (rec.manifest_path.empty()) {
        err = "no plugin manifest (.toml) found in " + rec.bundle_dir.string();
        return false;
    }
    rec.wasm_path = rec.manifest_path;
    rec.wasm_path.replace_extension(".wasm");

    if (has_symlink_component(rec.bundle_dir, rec.wasm_path.filename().string())) {
        err = "companion wasm file must not be a symlink";
        return false;
    }
    if (!fs::is_regular_file(rec.wasm_path, ec)) {
        err = "missing companion wasm binary: " + rec.wasm_path.filename().string();
        return false;
    }
    if (!is_valid_wasm_binary(rec.wasm_path, err))
        return false;
    return true;
}

} // namespace

bool PnpPluginRecord::has_page(const std::string &page_id) const
{
    return find_page(page_id) != nullptr;
}

const PnpPluginPage *PnpPluginRecord::find_page(const std::string &page_id) const
{
    for (const auto &p : pages) {
        if (p.name == page_id)
            return &p;
    }
    return nullptr;
}

std::string pnp_sha256_file_hex(const fs::path &path, std::string &err)
{
    std::ifstream in(path.string(), std::ios::binary);
    if (!in) {
        err = "cannot open file: " + path.string();
        return {};
    }

    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx) {
        err = "EVP_MD_CTX_new failed";
        return {};
    }

    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int  digest_len = 0;
    bool          ok         = (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1);

    std::array<char, 16384> buf {};
    while (ok && in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        std::streamsize n = in.gcount();
        if (n > 0)
            ok = (EVP_DigestUpdate(ctx, buf.data(), static_cast<size_t>(n)) == 1);
    }

    if (ok)
        ok = (EVP_DigestFinal_ex(ctx, digest, &digest_len) == 1);
    EVP_MD_CTX_free(ctx);

    if (!ok) {
        err = "OpenSSL SHA-256 digest computation failed";
        return {};
    }

    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (unsigned int i = 0; i < digest_len; ++i)
        oss << std::setw(2) << static_cast<unsigned int>(digest[i]);
    return oss.str();
}

fs::path pnp_default_plugins_root()
{
    return fs::path(Slic3r::data_dir()) / "plugins";
}

bool pnp_apply_bundle_catalog_to_record(const nlohmann::json &schema_doc,
                                        PnpPluginRecord     &rec,
                                        std::string         &err)
{
    if (!schema_doc.is_object()) {
        err = "backend module catalog response is not a JSON object";
        return false;
    }
    const PnpModuleCatalog catalog = pnp_module_catalog_from_json(schema_doc);
    if (catalog.has_modules) {
        const PnpModuleCatalogEntry *chosen = nullptr;
        for (const auto &m : catalog.modules) {
            if (m.is_external()) {
                chosen = &m;
                break;
            }
        }
        if (chosen == nullptr && !catalog.modules.empty())
            chosen = &catalog.modules.front();
        if (chosen == nullptr) {
            err = "backend module catalog reports no module in bundle";
            return false;
        }
        rec.id                = chosen->id;
        rec.version           = chosen->version;
        rec.stage             = chosen->stage;
        rec.display_name      = chosen->label();
        rec.description       = chosen->description;
        rec.author            = chosen->author;
        rec.license           = chosen->license;
        rec.provenance        = chosen->provenance;
        rec.claims            = chosen->claims;
        rec.requires_claims   = chosen->requires_claims;
        rec.region_splits     = chosen->region_splits;
        rec.paint_only        = chosen->paint_only;
        rec.toggleable        = chosen->toggleable;
        rec.enabled_by_default = chosen->enabled_by_default;
        rec.pages.clear();
        for (const auto &p : chosen->pages)
            rec.pages.push_back({p.name, p.title, p.entry});
        return true;
    }

    // Backward-compatible fallback for a pre-1.6.0 config-schema document that
    // has schema[] entries but no modules[] catalog: the backend still loaded
    // and accepted the module, so its id is authoritative; version/stage are
    // simply absent on that wire.
    auto schema = schema_doc.find("schema");
    if (schema != schema_doc.end() && schema->is_array()) {
        for (const auto &module : *schema) {
            if (!module.is_object())
                continue;
            auto id = module.find("module");
            if (id != module.end() && id->is_string() && !id->get<std::string>().empty()) {
                rec.id           = id->get<std::string>();
                rec.display_name = rec.id;
                rec.provenance   = "external";
                return true;
            }
        }
    }

    err = "backend config-schema document reports no module catalog (config-schema < 1.6.0) and no module schema entries";
    return false;
}

PnpPluginRecord pnp_inspect_plugin_bundle(const fs::path &bundle_dir, PnpPluginSource source,
                                          const PnpCatalogProbeFn &probe)
{
    PnpPluginRecord rec;
    rec.bundle_dir = bundle_dir;
    rec.source     = source;
    rec.status     = PnpPluginStatus::Invalid;

    std::string file_err;
    if (!resolve_bundle_files(rec, file_err)) {
        rec.diagnostic = file_err;
        return rec;
    }

    if (!probe) {
        rec.diagnostic = "backend module catalog probe is not available";
        return rec;
    }

    std::string schema_json;
    std::string probe_err;
    if (!probe(bundle_dir, schema_json, probe_err)) {
        rec.diagnostic = probe_err.empty() ? "backend rejected the plugin bundle" : probe_err;
        return rec;
    }

    const nlohmann::json doc = nlohmann::json::parse(schema_json, nullptr, false);
    if (doc.is_discarded()) {
        rec.diagnostic = "backend returned malformed config-schema JSON for plugin bundle";
        return rec;
    }

    std::string catalog_err;
    if (!pnp_apply_bundle_catalog_to_record(doc, rec, catalog_err)) {
        rec.diagnostic = catalog_err;
        return rec;
    }

    std::string page_err;
    if (!validate_catalog_pages(rec, page_err)) {
        rec.diagnostic = page_err;
        return rec;
    }

    boost::system::error_code ec;
    fs::path audit_path = bundle_dir / AUDIT_FILENAME;
    if (source == PnpPluginSource::Installed || fs::exists(audit_path, ec)) {
        std::string audit_err;
        if (!verify_audit_file(rec, audit_err)) {
            rec.diagnostic = audit_err;
            rec.status     = PnpPluginStatus::Modified;
            return rec;
        }
        rec.status = PnpPluginStatus::Verified;
    } else {
        rec.status = PnpPluginStatus::Unverified;
    }

    return rec;
}

std::vector<PnpPluginRecord> pnp_discover_plugins(const fs::path              &plugins_root,
                                                  const std::vector<fs::path> &extra_search_dirs,
                                                  const PnpCatalogProbeFn     &probe)
{
    std::vector<PnpPluginRecord> results;
    std::set<std::string>        seen_dirs;
    boost::system::error_code    ec;

    auto canonical_key = [](const fs::path &p) {
        boost::system::error_code cec;
        fs::path                  c = fs::weakly_canonical(p, cec);
        return (cec ? p : c).string();
    };

    auto scan_root = [&](const fs::path &root, PnpPluginSource source) {
        if (!fs::is_directory(root, ec))
            return;

        // If `root` itself directly contains a manifest, inspect it as a bundle.
        if (!find_manifest_in_dir(root).empty()) {
            if (seen_dirs.insert(canonical_key(root)).second)
                results.push_back(pnp_inspect_plugin_bundle(root, source, probe));
            return;
        }

        // Otherwise inspect immediate subdirectories (skipping hidden staging dirs).
        std::vector<fs::path> subdirs;
        for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
            const fs::path &sub  = it->path();
            std::string     name = sub.filename().string();
            if (!name.empty() && name.front() == '.')
                continue;
            if (fs::is_directory(sub, ec))
                subdirs.push_back(sub);
        }
        std::sort(subdirs.begin(), subdirs.end());
        for (const auto &sub : subdirs) {
            if (seen_dirs.insert(canonical_key(sub)).second)
                results.push_back(pnp_inspect_plugin_bundle(sub, source, probe));
        }
    };

    scan_root(plugins_root, PnpPluginSource::Installed);

    for (const auto &dir : split_env_paths(std::getenv("SLICER_MODULE_PATH")))
        scan_root(dir, PnpPluginSource::SearchPath);

    for (const auto &dir : extra_search_dirs)
        scan_root(dir, PnpPluginSource::SearchPath);

    return results;
}

bool pnp_install_plugin_bundle(const fs::path  &source_dir,
                               const fs::path  &plugins_root,
                               PnpPluginRecord &out_record,
                               std::string     &err,
                               const PnpCatalogProbeFn &probe)
{
    // 1. Validate source bundle through the backend catalog before touching plugins_root.
    PnpPluginRecord candidate = pnp_inspect_plugin_bundle(source_dir, PnpPluginSource::SearchPath, probe);
    if (candidate.status == PnpPluginStatus::Invalid ||
        candidate.status == PnpPluginStatus::Modified) {
        err = candidate.diagnostic.empty() ? "invalid plugin bundle" : candidate.diagnostic;
        return false;
    }

    boost::system::error_code ec;
    fs::create_directories(plugins_root, ec);
    if (ec) {
        err = "cannot create plugins directory '" + plugins_root.string() + "': " + ec.message();
        return false;
    }

    // 2. Stage copy in a hidden temporary directory under plugins_root (no partial install).
    fs::path staging = plugins_root / fs::unique_path(".staging-%%%%%%%%");
    auto     cleanup_staging = [&staging]() {
        boost::system::error_code cec;
        fs::remove_all(staging, cec);
    };

    fs::create_directories(staging, ec);
    if (ec) {
        err = "cannot create staging directory: " + ec.message();
        return false;
    }

    std::map<std::string, std::string> audited_hashes;

    auto copy_and_hash = [&](const fs::path &src, const std::string &rel, bool record_hash) -> bool {
        if (has_symlink_component(source_dir, rel)) {
            err = "symlinks are not allowed in plugin bundles: " + rel;
            return false;
        }
        fs::path dst = staging / rel;
        fs::create_directories(dst.parent_path(), ec);
        if (ec) {
            err = "failed to create destination directory for '" + rel + "': " + ec.message();
            return false;
        }
        fs::copy_file(src, dst, fs::copy_option::overwrite_if_exists, ec);
        if (ec) {
            err = "failed to copy '" + rel + "': " + ec.message();
            return false;
        }
        if (record_hash) {
            std::string hash_err;
            std::string hex = pnp_sha256_file_hex(dst, hash_err);
            if (hex.empty()) {
                err = "failed to hash '" + rel + "': " + hash_err;
                return false;
            }
            audited_hashes[rel] = hex;
        }
        return true;
    };

    const std::string manifest_name = candidate.manifest_path.filename().string();
    const std::string wasm_name     = candidate.wasm_path.filename().string();

    if (!copy_and_hash(candidate.manifest_path, manifest_name, false) ||
        !copy_and_hash(candidate.wasm_path, wasm_name, true)) {
        cleanup_staging();
        return false;
    }

    // Optional LICENSE file.
    fs::path license_src = source_dir / "LICENSE";
    if (fs::is_regular_file(license_src, ec)) {
        if (!copy_and_hash(license_src, "LICENSE", false)) {
            cleanup_staging();
            return false;
        }
    }

    // Optional pages/ directory: only pages/*.{html,css,js} allowed (P3.5).
    fs::path pages_src = source_dir / "pages";
    if (fs::is_directory(pages_src, ec)) {
        for (fs::recursive_directory_iterator it(pages_src, ec), end; !ec && it != end;
             it.increment(ec)) {
            const fs::path &p = it->path();
            if (fs::is_symlink(p, ec)) {
                err = "symlinks are not allowed under pages/";
                cleanup_staging();
                return false;
            }
            if (!fs::is_regular_file(p, ec))
                continue;
            if (!is_allowed_page_asset_ext(p))
                continue;
            fs::path    rel_path = fs::relative(p, source_dir, ec);
            std::string rel_str  = rel_path.generic_string();
            if (!is_safe_relative_path(rel_str)) {
                err = "unsafe page asset path: " + rel_str;
                cleanup_staging();
                return false;
            }
            if (!copy_and_hash(p, rel_str, true)) {
                cleanup_staging();
                return false;
            }
        }
    }

    // Write .pnp-audit.json.
    nlohmann::json audit_doc;
    audit_doc["schema_version"] = 1;
    audit_doc["files"]          = audited_hashes;
    {
        std::ofstream out((staging / AUDIT_FILENAME).string());
        if (!out) {
            err = "failed to write " + std::string(AUDIT_FILENAME);
            cleanup_staging();
            return false;
        }
        out << audit_doc.dump(2) << "\n";
    }

    // 3. Move staged bundle into its final target directory.
    fs::path target = plugins_root / sanitize_plugin_dir_name(candidate.id);
    if (fs::exists(target, ec)) {
        fs::remove_all(target, ec);
        if (ec) {
            err = "failed to replace existing plugin directory: " + ec.message();
            cleanup_staging();
            return false;
        }
    }

    fs::rename(staging, target, ec);
    if (ec) {
        err = "failed to finalize plugin install: " + ec.message();
        cleanup_staging();
        return false;
    }

    out_record = pnp_inspect_plugin_bundle(target, PnpPluginSource::Installed, probe);
    if (out_record.status != PnpPluginStatus::Verified) {
        err = "post-install audit failed: " + out_record.diagnostic;
        fs::remove_all(target, ec);
        return false;
    }

    return true;
}

bool pnp_uninstall_plugin_bundle(const fs::path &bundle_dir,
                                 const fs::path &plugins_root,
                                 std::string    &err)
{
    boost::system::error_code ec;
    fs::path                  canon_root   = fs::weakly_canonical(plugins_root, ec);
    fs::path                  canon_bundle = fs::weakly_canonical(bundle_dir, ec);
    if (canon_bundle.parent_path() != canon_root || canon_bundle == canon_root) {
        err = "refusing to uninstall path outside the user plugins directory";
        return false;
    }
    fs::remove_all(canon_bundle, ec);
    if (ec) {
        err = "failed to remove plugin directory: " + ec.message();
        return false;
    }
    return true;
}

std::vector<fs::path> pnp_active_installed_plugin_dirs(const fs::path &plugins_root)
{
    std::vector<fs::path> dirs;
    boost::system::error_code ec;
    if (!fs::is_directory(plugins_root, ec))
        return dirs;

    std::vector<fs::path> subdirs;
    for (fs::directory_iterator it(plugins_root, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path &sub = it->path();
        const std::string name = sub.filename().string();
        if (!name.empty() && name.front() == '.')
            continue;
        if (fs::is_directory(sub, ec))
            subdirs.push_back(sub);
    }
    std::sort(subdirs.begin(), subdirs.end());

    for (const auto &sub : subdirs) {
        PnpPluginRecord rec;
        rec.bundle_dir = sub;
        rec.source     = PnpPluginSource::Installed;
        std::string err;
        if (!resolve_bundle_files(rec, err))
            continue;
        fs::path audit_path = sub / AUDIT_FILENAME;
        if (!fs::is_regular_file(audit_path, ec))
            continue;
        if (!verify_audit_file(rec, err))
            continue;
        dirs.push_back(sub);
    }
    return dirs;
}

const char *pnp_plugin_status_label(PnpPluginStatus status)
{
    switch (status) {
    case PnpPluginStatus::Verified: return "Verified";
    case PnpPluginStatus::Unverified: return "Unverified";
    case PnpPluginStatus::Modified: return "Modified";
    case PnpPluginStatus::Invalid: return "Invalid";
    }
    return "Unknown";
}

const char *pnp_plugin_source_label(PnpPluginSource source)
{
    switch (source) {
    case PnpPluginSource::Installed: return "Installed";
    case PnpPluginSource::SearchPath: return "Search Path";
    }
    return "Unknown";
}

} // namespace GUI
} // namespace Slic3r
