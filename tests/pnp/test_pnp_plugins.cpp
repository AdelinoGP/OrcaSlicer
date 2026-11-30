#include <catch2/catch_test_macros.hpp>

#include "PnpPluginManager.hpp"

#include <boost/filesystem.hpp>
#include <fstream>
#include <string>

using namespace Slic3r::GUI;
namespace fs = boost::filesystem;

namespace {

struct ScopedTempDir {
    fs::path path;
    ScopedTempDir()
        : path(fs::temp_directory_path() / fs::unique_path("pnp-plugin-test-%%%%%%%%"))
    {
        fs::create_directories(path);
    }
    ~ScopedTempDir()
    {
        boost::system::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write_text(const fs::path &p, const std::string &content)
{
    fs::create_directories(p.parent_path());
    std::ofstream out(p.string(), std::ios::binary);
    out << content;
}

void write_valid_wasm_stub(const fs::path &p)
{
    // Valid WASM header (\0asm + component version) + extra payload bytes (> 8 bytes).
    const unsigned char bytes[] = { 0x00, 0x61, 0x73, 0x6d, 0x0d, 0x00, 0x01, 0x00, 0x01, 0x02, 0x03, 0x04 };
    fs::create_directories(p.parent_path());
    std::ofstream out(p.string(), std::ios::binary);
    out.write(reinterpret_cast<const char *>(bytes), sizeof(bytes));
}

const char *VALID_MANIFEST = R"(
[module]
id           = "com.pnp.test-stamp"
version      = "0.1.0"
display-name = "Test Stamp"
description  = "Test Wasm plugin"
author       = "PNP"
license      = "MIT"

[stage]
id = "PostPass::GCodePostProcess"

[[pages]]
name  = "status"
title = "Stamp status"
entry = "pages/status.html"
)";

void create_valid_source_bundle(const fs::path &dir)
{
    write_text(dir / "plugin.toml", VALID_MANIFEST);
    write_valid_wasm_stub(dir / "plugin.wasm");
    write_text(dir / "pages" / "status.html", "<!doctype html><html><body>ok</body></html>");
    write_text(dir / "pages" / "status.js", "console.log('ok');");
    write_text(dir / "LICENSE", "MIT");
}

} // namespace

TEST_CASE("PnpPluginManager install, audit verification, tamper detection, and uninstall", "[pnp][plugins]")
{
    ScopedTempDir tmp;
    fs::path      src          = tmp.path / "src_bundle";
    fs::path      plugins_root = tmp.path / "installed_plugins";
    create_valid_source_bundle(src);

    // Search-path inspection marks bundle Unverified (runnable, no audit record).
    PnpPluginRecord search_rec = pnp_inspect_plugin_bundle(src, PnpPluginSource::SearchPath);
    REQUIRE(search_rec.status == PnpPluginStatus::Unverified);
    REQUIRE(search_rec.is_runnable());
    REQUIRE(search_rec.id == "com.pnp.test-stamp");
    REQUIRE(search_rec.stage == "PostPass::GCodePostProcess");
    REQUIRE(search_rec.pages.size() == 1);
    REQUIRE(search_rec.pages[0].name == "status");

    // Install into plugins_root records SHA-256 audit and yields Verified.
    PnpPluginRecord installed;
    std::string     err;
    REQUIRE(pnp_install_plugin_bundle(src, plugins_root, installed, err));
    REQUIRE(err.empty());
    REQUIRE(installed.status == PnpPluginStatus::Verified);
    REQUIRE(installed.is_runnable());
    REQUIRE(fs::is_regular_file(installed.bundle_dir / ".pnp-audit.json"));

    auto active = pnp_active_installed_plugin_dirs(plugins_root);
    REQUIRE(active.size() == 1);
    REQUIRE(active[0] == installed.bundle_dir);

    // Tamper with installed plugin.wasm -> Modified, not runnable, excluded from active dirs.
    {
        std::ofstream out((installed.bundle_dir / "plugin.wasm").string(),
                          std::ios::binary | std::ios::app);
        out.put('\xFF');
    }
    PnpPluginRecord tampered = pnp_inspect_plugin_bundle(installed.bundle_dir, PnpPluginSource::Installed);
    REQUIRE(tampered.status == PnpPluginStatus::Modified);
    REQUIRE_FALSE(tampered.is_runnable());
    REQUIRE(tampered.diagnostic.find("modified") != std::string::npos);
    REQUIRE(pnp_active_installed_plugin_dirs(plugins_root).empty());

    // Uninstall removes the bundle cleanly.
    REQUIRE(pnp_uninstall_plugin_bundle(installed.bundle_dir, plugins_root, err));
    REQUIRE_FALSE(fs::exists(installed.bundle_dir));
}

TEST_CASE("PnpPluginManager refuses malformed manifests without partial install", "[pnp][plugins]")
{
    ScopedTempDir tmp;
    fs::path      plugins_root = tmp.path / "installed_plugins";

    SECTION("missing [stage] section is refused")
    {
        fs::path bad = tmp.path / "no_stage";
        write_text(bad / "plugin.toml", "[module]\nid = \"com.pnp.nostage\"\nversion = \"0.1.0\"\n");
        write_valid_wasm_stub(bad / "plugin.wasm");

        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(bad, plugins_root, out, err));
        REQUIRE(err.find("[stage]") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root).empty());
    }

    SECTION("duplicate [[pages]] name is refused")
    {
        fs::path bad = tmp.path / "dup_page";
        create_valid_source_bundle(bad);
        write_text(bad / "plugin.toml",
                   std::string(VALID_MANIFEST) +
                       "\n[[pages]]\nname = \"status\"\ntitle = \"Dup\"\nentry = \"pages/status.html\"\n");

        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(bad, plugins_root, out, err));
        REQUIRE(err.find("duplicate") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root).empty());
    }

    SECTION("page entry path traversal is refused")
    {
        fs::path bad = tmp.path / "traversal";
        create_valid_source_bundle(bad);
        write_text(bad / "plugin.toml", R"(
[module]
id = "com.pnp.escape"
version = "0.1.0"
[stage]
id = "PostPass::GCodePostProcess"
[[pages]]
name = "evil"
title = "Evil"
entry = "pages/../plugin.toml"
)");
        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(bad, plugins_root, out, err));
        REQUIRE(err.find("pages/*.html") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root).empty());
    }
}
