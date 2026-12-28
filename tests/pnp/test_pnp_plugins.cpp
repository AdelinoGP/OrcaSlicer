#include <catch2/catch_test_macros.hpp>

#include "PnpConfigKeys.hpp"
#include "PnpConfigTranslator.hpp"
#include "PnpModuleCatalog.hpp"
#include "PnpPluginManager.hpp"

#include <boost/filesystem.hpp>
#include <fstream>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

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

// A non-postprocess external Plugin Bundle (Layer::Infill, like the
// dragon-curve community module).
nlohmann::json dragon_catalog_doc()
{
    return nlohmann::json::parse(R"JSON({
      "schema_version": "1.6.0",
      "capabilities": {"scad": false},
      "schema": [
        {
          "module": "com.example.dragon-curve",
          "fields": [
            {"key": "dragon_curve_strength", "type": "float", "default": "0.4",
             "display": "Dragon Curve Strength", "group": "Dragon Curve", "scope": "print"}
          ]
        }
      ],
      "host": [],
      "modules": [
        {
          "id": "com.example.dragon-curve",
          "version": "1.2.3",
          "stage": "Layer::Infill",
          "provenance": "external",
          "claims": ["claim:sparse-fill"],
          "requires_claims": ["claim:layer-planning"],
          "pages": [{"name": "status", "title": "Dragon status", "entry": "pages/status.html"}],
          "region_splits": [],
          "paint_only": false,
          "enabled": true,
          "toggleable": true,
          "enabled_by_default": true,
          "display_name": "Dragon Curve",
          "description": "Infill dragon curve module",
          "author": "Community",
          "license": "MIT"
        }
      ],
      "claims": [
        {
          "claim_id": "claim:sparse-fill",
          "display_name": "Sparse Infill",
          "candidates": ["com.core.rectilinear-infill", "com.example.dragon-curve"],
          "default_holder": "com.core.rectilinear-infill",
          "region_overridable": true,
          "selectable": true
        }
      ]
    })JSON");
}

PnpCatalogProbeFn static_probe(const std::string &json)
{
    return [json](const fs::path &, std::string &out_json, std::string &) {
        out_json = json;
        return true;
    };
}

PnpCatalogProbeFn failing_probe(const std::string &err)
{
    return [err](const fs::path &, std::string &, std::string &out_err) {
        out_err = err;
        return false;
    };
}

void create_bundle_files(const fs::path &dir, bool with_pages = true)
{
    // The TOML body is no longer parsed by the GUI; the backend catalog owns
    // metadata. Only the manifest/wasm files and page assets matter locally.
    write_text(dir / "plugin.toml", "[module]\nid = \"com.example.dragon-curve\"\nversion = \"1.2.3\"\n");
    write_valid_wasm_stub(dir / "plugin.wasm");
    if (with_pages) {
        write_text(dir / "pages" / "status.html", "<!doctype html><html><body>dragon</body></html>");
        write_text(dir / "pages" / "status.js", "console.log('dragon');");
    }
    write_text(dir / "LICENSE", "MIT");
}

} // namespace

TEST_CASE("PnpPluginManager probes the Module Catalog, audits, detects tamper, and uninstalls", "[pnp][plugins]")
{
    ScopedTempDir tmp;
    fs::path      src          = tmp.path / "src_bundle";
    fs::path      plugins_root = tmp.path / "installed_plugins";
    create_bundle_files(src);
    const PnpCatalogProbeFn probe = static_probe(dragon_catalog_doc().dump());

    // Search-path inspection marks bundle Unverified (runnable, no audit record)
    // and carries backend Module Catalog metadata (non-postprocess stage, claims).
    PnpPluginRecord search_rec = pnp_inspect_plugin_bundle(src, PnpPluginSource::SearchPath, probe);
    REQUIRE(search_rec.status == PnpPluginStatus::Unverified);
    REQUIRE(search_rec.is_runnable());
    REQUIRE(search_rec.id == "com.example.dragon-curve");
    REQUIRE(search_rec.version == "1.2.3");
    REQUIRE(search_rec.stage == "Layer::Infill");
    REQUIRE(search_rec.provenance == "external");
    REQUIRE(search_rec.claims == std::vector<std::string>{"claim:sparse-fill"});
    REQUIRE(search_rec.requires_claims == std::vector<std::string>{"claim:layer-planning"});
    REQUIRE(search_rec.paint_only == false);
    REQUIRE(search_rec.toggleable == true);
    REQUIRE(search_rec.pages.size() == 1);
    REQUIRE(search_rec.pages[0].name == "status");

    // Install into plugins_root records SHA-256 audit and yields Verified.
    PnpPluginRecord installed;
    std::string     err;
    REQUIRE(pnp_install_plugin_bundle(src, plugins_root, installed, err, probe));
    REQUIRE(err.empty());
    REQUIRE(installed.status == PnpPluginStatus::Verified);
    REQUIRE(installed.is_runnable());
    REQUIRE(installed.claims == std::vector<std::string>{"claim:sparse-fill"});
    REQUIRE(fs::is_regular_file(installed.bundle_dir / ".pnp-audit.json"));

    auto active = pnp_active_installed_plugin_dirs(plugins_root);
    REQUIRE(active.size() == 1);
    REQUIRE(active[0] == installed.bundle_dir);

    // Discovery through the same probe exposes the installed bundle.
    const auto discovered = pnp_discover_plugins(plugins_root, {}, probe);
    REQUIRE(discovered.size() == 1);
    CHECK(discovered[0].status == PnpPluginStatus::Verified);
    CHECK(discovered[0].stage == "Layer::Infill");

    // Tamper with installed plugin.wasm -> Modified, not runnable, excluded from active dirs.
    {
        std::ofstream out((installed.bundle_dir / "plugin.wasm").string(),
                          std::ios::binary | std::ios::app);
        out.put('\xFF');
    }
    PnpPluginRecord tampered = pnp_inspect_plugin_bundle(installed.bundle_dir, PnpPluginSource::Installed, probe);
    REQUIRE(tampered.status == PnpPluginStatus::Modified);
    REQUIRE_FALSE(tampered.is_runnable());
    REQUIRE(tampered.diagnostic.find("modified") != std::string::npos);
    REQUIRE(pnp_active_installed_plugin_dirs(plugins_root).empty());

    // Uninstall removes the bundle cleanly.
    REQUIRE(pnp_uninstall_plugin_bundle(installed.bundle_dir, plugins_root, err));
    REQUIRE_FALSE(fs::exists(installed.bundle_dir));
}

TEST_CASE("PnpPluginManager refuses bundles rejected by the backend catalog without partial install", "[pnp][plugins]")
{
    ScopedTempDir tmp;
    fs::path      plugins_root = tmp.path / "installed_plugins";
    const PnpCatalogProbeFn probe = static_probe(dragon_catalog_doc().dump());

    SECTION("missing manifest is refused locally")
    {
        fs::path bad = tmp.path / "no_manifest";
        write_valid_wasm_stub(bad / "plugin.wasm");

        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(bad, plugins_root, out, err, probe));
        REQUIRE(err.find("manifest") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root, {}, probe).empty());
    }

    SECTION("backend rejection (unknown stage id) is refused")
    {
        fs::path bad = tmp.path / "bad_stage";
        create_bundle_files(bad);

        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(
            bad, plugins_root, out, err, failing_probe("unknown stage id 'Bogus::Stage'")));
        REQUIRE(err.find("unknown stage") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root, {}, probe).empty());
    }

    SECTION("duplicate catalog [[pages]] name is refused")
    {
        fs::path bad = tmp.path / "dup_page";
        create_bundle_files(bad);
        nlohmann::json doc = dragon_catalog_doc();
        nlohmann::json page = nlohmann::json::object();
        page["name"]  = "status";
        page["title"] = "Dup";
        page["entry"] = "pages/status.html";
        doc["modules"][0]["pages"].push_back(page);
        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(bad, plugins_root, out, err, static_probe(doc.dump())));
        REQUIRE(err.find("duplicate") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root, {}, probe).empty());
    }

    SECTION("catalog page entry path traversal is refused")
    {
        fs::path bad = tmp.path / "traversal";
        create_bundle_files(bad);
        nlohmann::json doc = dragon_catalog_doc();
        nlohmann::json evil = nlohmann::json::object();
        evil["name"]  = "evil";
        evil["title"] = "Evil";
        evil["entry"] = "pages/../plugin.toml";
        doc["modules"][0]["pages"] = nlohmann::json::array({evil});
        PnpPluginRecord out;
        std::string     err;
        REQUIRE_FALSE(pnp_install_plugin_bundle(bad, plugins_root, out, err, static_probe(doc.dump())));
        REQUIRE(err.find("pages/*.html") != std::string::npos);
        REQUIRE(pnp_discover_plugins(plugins_root, {}, probe).empty());
    }
}

TEST_CASE("Module Catalog exposes claims[] and disabled-module filtering", "[pnp][plugins][catalog]")
{
    nlohmann::json doc = nlohmann::json::parse(R"JSON({
      "schema_version": "1.6.0",
      "capabilities": {"scad": false},
      "schema": [
        {"module": "com.core.rectilinear-infill", "fields": [
            {"key": "core_infill_spacing", "type": "float", "default": "0.4", "scope": "print"}]},
        {"module": "com.example.dragon-curve", "fields": [
            {"key": "dragon_curve_strength", "type": "float", "default": "0.4", "scope": "print"}]},
        {"module": "com.example.optional-post", "fields": [
            {"key": "optional_post_enabled", "type": "bool", "default": "true", "scope": "print"}]}
      ],
      "host": [
        {"key": "host_probe_key_test09", "type": "float", "default": "1.0", "scope": "print"}
      ],
      "modules": [
        {"id": "com.core.rectilinear-infill", "version": "1.0.0", "stage": "Layer::Infill",
         "provenance": "integrated", "claims": ["claim:sparse-fill"], "requires_claims": [], "pages": [],
         "region_splits": [], "paint_only": false, "enabled": true, "toggleable": false,
         "enabled_by_default": true, "display_name": "Rectilinear Infill"},
        {"id": "com.example.dragon-curve", "version": "1.2.3", "stage": "Layer::Infill",
         "provenance": "external", "claims": ["claim:sparse-fill"], "requires_claims": [],
         "pages": [{"name": "status", "title": "Dragon status", "entry": "pages/status.html"}],
         "region_splits": [{"semantic": "top-bottom", "priority": 1, "value_type": "flag"}],
         "paint_only": false, "enabled": true, "toggleable": true,
         "enabled_by_default": true, "display_name": "Dragon Curve",
         "description": "Infill dragon curve", "author": "Community", "license": "MIT"},
        {"id": "com.example.optional-post", "version": "0.1.0", "stage": "PostPass::GCodePostProcess",
         "provenance": "external", "claims": [], "requires_claims": [], "pages": [],
         "region_splits": [], "paint_only": false, "enabled": true, "toggleable": true,
         "enabled_by_default": false, "display_name": "Optional Post"}
      ],
      "claims": [
        {"claim_id": "claim:sparse-fill", "display_name": "Sparse Infill",
         "candidates": ["com.core.rectilinear-infill", "com.example.dragon-curve"],
         "default_holder": "com.core.rectilinear-infill",
         "region_overridable": true, "selectable": true},
        {"claim_id": "claim:top-fill", "display_name": "Top Solid Infill",
         "candidates": ["com.core.rectilinear-infill"],
         "default_holder": "com.core.rectilinear-infill",
         "region_overridable": false, "selectable": true}
      ]
    })JSON");

    const PnpModuleCatalog catalog = pnp_module_catalog_from_json(doc);
    REQUIRE(catalog.has_modules);
    REQUIRE(catalog.has_claims);
    REQUIRE(catalog.modules.size() == 3);
    REQUIRE(catalog.claims.size() == 2);

    const PnpModuleCatalogEntry *dragon = catalog.find_module("com.example.dragon-curve");
    REQUIRE(dragon != nullptr);
    CHECK(dragon->stage == "Layer::Infill");
    CHECK(dragon->provenance == "external");
    CHECK(dragon->is_external());
    CHECK(dragon->version == "1.2.3");
    CHECK(dragon->toggleable);
    CHECK(dragon->enabled_by_default);
    CHECK(dragon->claims == std::vector<std::string>{"claim:sparse-fill"});
    CHECK(dragon->pages.size() == 1);
    REQUIRE(dragon->region_splits.size() == 1);
    CHECK(dragon->region_splits[0].semantic == "top-bottom");
    CHECK(dragon->region_splits[0].value_type == "flag");
    CHECK(dragon->display_name == "Dragon Curve");
    CHECK(dragon->author == "Community");
    CHECK(dragon->license == "MIT");

    const PnpClaimCatalogEntry *claim = catalog.find_claim("claim:sparse-fill");
    REQUIRE(claim != nullptr);
    CHECK(claim->display_name == "Sparse Infill");
    CHECK(claim->candidates == std::vector<std::string>{"com.core.rectilinear-infill", "com.example.dragon-curve"});
    CHECK(claim->default_holder == "com.core.rectilinear-infill");
    CHECK(claim->region_overridable);
    CHECK(claim->selectable);

    SECTION("disabled_modules marks catalog entries and filters schema/universe") {
        const std::vector<std::string> disabled = {"com.example.dragon-curve"};
        PnpModuleCatalog applied = catalog;
        pnp_catalog_apply_disabled_modules(applied, disabled);
        CHECK_FALSE(applied.find_module("com.example.dragon-curve")->enabled);
        CHECK(applied.find_module("com.core.rectilinear-infill")->enabled);
        // enabled_by_default=false is disabled even when not listed.
        CHECK_FALSE(applied.find_module("com.example.optional-post")->enabled);

        const nlohmann::json effective = pnp_schema_doc_with_disabled_modules(doc, disabled);
        std::set<std::string> module_blocks;
        for (const auto &m : effective["schema"])
            module_blocks.insert(m["module"].get<std::string>());
        CHECK(module_blocks.count("com.core.rectilinear-infill") == 1);
        CHECK(module_blocks.count("com.example.dragon-curve") == 0);
        CHECK(module_blocks.count("com.example.optional-post") == 0);
        CHECK(effective["host"].size() == 1);

        const PnpConfigTranslator::PnpKeyUniverse universe =
            PnpConfigTranslator::pnp_key_universe_from_schema(effective);
        CHECK(universe.count("core_infill_spacing") == 1);
        CHECK(universe.count("host_probe_key_test09") == 1);
        CHECK(universe.count("dragon_curve_strength") == 0);
        CHECK(universe.count("optional_post_enabled") == 0);

        const auto defs = PnpConfigKeys::parse_schema(effective, [](const std::string &) { return false; });
        auto has_key = [&defs](const std::string &key) {
            for (const auto &d : defs)
                if (d.key == key)
                    return true;
            return false;
        };
        CHECK(has_key("core_infill_spacing"));
        CHECK(has_key("host_probe_key_test09"));
        CHECK_FALSE(has_key("dragon_curve_strength"));
        CHECK_FALSE(has_key("optional_post_enabled"));
    }

    SECTION("lifecycle state reads/writes the reserved config keys") {
        PnpLifecycleState state;
        state.disabled_modules = {"com.example.optional-post"};
        state.claim_holders["claim:sparse-fill"] = "com.example.dragon-curve";

        const std::string dj = pnp_lifecycle_disabled_json(state);
        const std::string hj = pnp_lifecycle_holders_json(state);
        const PnpLifecycleState round = pnp_lifecycle_state_from_json_strings(dj, hj);
        CHECK(round.disabled_modules == state.disabled_modules);
        CHECK(round.claim_holders == state.claim_holders);

        nlohmann::json config = nlohmann::json::object();
        config["core_infill_spacing"] = 0.42;
        pnp_lifecycle_write_config(state, config);
        REQUIRE(config.contains("pnp_disabled_modules"));
        REQUIRE(config.contains("pnp_claim_holders"));
        CHECK(config["pnp_disabled_modules"] == nlohmann::json::array({"com.example.optional-post"}));
        CHECK(config["pnp_claim_holders"]["claim:sparse-fill"] == "com.example.dragon-curve");

        const PnpLifecycleState read = pnp_lifecycle_read_config(config);
        CHECK(read.disabled_modules == state.disabled_modules);
        CHECK(read.claim_holders == state.claim_holders);

        // Empty selection does not inject reserved keys.
        nlohmann::json empty_cfg = nlohmann::json::object();
        pnp_lifecycle_write_config(PnpLifecycleState{}, empty_cfg);
        CHECK_FALSE(empty_cfg.contains("pnp_disabled_modules"));
        CHECK_FALSE(empty_cfg.contains("pnp_claim_holders"));
    }
}
