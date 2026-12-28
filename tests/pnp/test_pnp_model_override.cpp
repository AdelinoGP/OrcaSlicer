// PNP fork (PnpModularFrontendMap ticket 10): per-object / modifier / layer
// override translation and 3MF metadata rewrite.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem.hpp>

#include <miniz.h>

#include <nlohmann/json.hpp>

#include <cstring>
#include <string>

#include "slic3r/GUI/PnpConfigTranslator.hpp"
#include "slic3r/GUI/PnpModelOverride.hpp"
#include "libslic3r/PrintConfig.hpp"

using json = nlohmann::json;
using namespace Slic3r;
using namespace Slic3r::GUI;

namespace {

PnpConfigTranslator::PnpKeyUniverse fixture_universe()
{
    return {"line_width", "enable_support", "wave_overhang_line_spacing", "retract_mode"};
}

PnpConfigTranslator::PnpClaimCatalog fixture_claims()
{
    PnpConfigTranslator::PnpClaimCatalog catalog;
    PnpConfigTranslator::PnpClaimInfo sparse;
    sparse.claim_id = "claim:sparse-fill";
    sparse.default_holder = "rectilinear-infill";
    sparse.candidates = {"crosshatch-infill", "gyroid-infill", "lightning-infill", "rectilinear-infill"};
    catalog[sparse.claim_id] = sparse;
    return catalog;
}

struct Fixture
{
    Fixture()
    {
        PnpConfigTranslator::set_pnp_key_universe(fixture_universe());
        PnpConfigTranslator::set_pnp_claim_catalog(fixture_claims());
    }
    ~Fixture()
    {
        PnpConfigTranslator::reset_pnp_key_universe();
        PnpConfigTranslator::reset_pnp_claim_catalog();
    }
};

DynamicPrintConfig base_config()
{
    DynamicPrintConfig cfg;
    cfg.set_deserialize_strict("nozzle_diameter", "0.4");
    cfg.set_deserialize_strict("travel_speed", "100");
    return cfg;
}

const json schema_doc()
{
    return json::parse(R"({
        "schema_version": "1.6.0",
        "schema": [
            {"module": "com.core.m", "fields": [
                {"key": "line_width", "type": "float", "min": 0.0, "max": 10.0},
                {"key": "wave_overhang_line_spacing", "type": "float", "min": 0.01, "max": 5.0},
                {"key": "retract_mode", "type": "enum", "values": ["gcode", "firmware"]}
            ]}
        ],
        "host": []
    })");
}

std::string read_member(const boost::filesystem::path& path, const char* member)
{
    mz_zip_archive reader;
    memset(&reader, 0, sizeof(reader));
    REQUIRE(mz_zip_reader_init_file(&reader, path.string().c_str(), 0));
    const mz_uint num = mz_zip_reader_get_num_files(&reader);
    for (mz_uint i = 0; i < num; ++ i) {
        mz_zip_archive_file_stat stat;
        REQUIRE(mz_zip_reader_file_stat(&reader, i, &stat));
        if (stat.m_filename != nullptr && boost::iequals(stat.m_filename, member)) {
            std::string text(stat.m_uncomp_size, '\0');
            REQUIRE(mz_zip_reader_extract_to_mem(&reader, i, text.data(), text.size(), 0));
            mz_zip_reader_end(&reader);
            return text;
        }
    }
    mz_zip_reader_end(&reader);
    return {};
}

} // namespace

TEST_CASE("override fields translate and schema-guard through the Orca translator", "[pnp][model_override][ticket10]")
{
    Fixture fx;
    const DynamicPrintConfig base = base_config();
    const json schema = schema_doc();

    const std::map<std::string, std::string> authored = {
        {"line_width", "105%"},
        {"sparse_infill_density", "25"},
        {"enable_support", "1"},
        {"wave_overhang_line_spacing", "0.35"},
        {"wall_loops", "4"},
        {"retract_mode", "bogus"},
    };
    std::vector<PnpConfigWarning> warnings;
    const auto translated = translate_pnp_override_fields(authored, &base, &schema, &warnings);

    SECTION("percent widths resolve against the global nozzle diameter") {
        REQUIRE(translated.count("line_width") == 1);
        CHECK(translated.at("line_width") == "0.42");
    }

    SECTION("fan-out, identity and rename transforms all apply") {
        CHECK(translated.at("sparse_infill_density") == "25");
        CHECK(translated.at("infill_density") == "0.25");
        CHECK(translated.at("enable_support") == "1");
        CHECK(translated.at("wave_overhang_line_spacing") == "0.35");
        CHECK(translated.at("wall_count") == "4");
        CHECK(translated.count("wall_loops") == 0);
    }

    SECTION("schema guard drops an invalid enum override with a warning") {
        CHECK(translated.count("retract_mode") == 0);
        bool warned = false;
        for (const auto& w : warnings)
            if (w.key == "retract_mode")
                warned = true;
        CHECK(warned);
    }

    SECTION("dynamic PnP keys with no schema entry are left alone") {
        const auto passthrough = translate_pnp_override_fields({{"custom_unknown_key", "abc"}}, &base, &schema);
        CHECK(passthrough.at("custom_unknown_key") == "abc");
    }
}

TEST_CASE("model_settings.config object and part metadata are translated", "[pnp][model_override][ticket10]")
{
    Fixture fx;
    const DynamicPrintConfig base = base_config();
    const json schema = schema_doc();

    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<config>\n"
        "  <object id=\"1\">\n"
        "    <metadata key=\"name\" value=\"Box &amp; Lid\"/>\n"
        "    <metadata key=\"line_width\" value=\"105%\"/>\n"
        "    <metadata key=\"wave_overhang_line_spacing\" value=\"0.35\"/>\n"
        "    <metadata key=\"retract_mode\" value=\"bogus\"/>\n"
        "    <part id=\"1\" subtype=\"normal_part\">\n"
        "      <metadata key=\"name\" value=\"body\"/>\n"
        "      <metadata key=\"wall_loops\" value=\"4\"/>\n"
        "      <metadata key=\"sparse_infill_density\" value=\"25\"/>\n"
        "    </part>\n"
        "    <part id=\"2\" subtype=\"modifier_part\">\n"
        "      <metadata key=\"sparse_infill_pattern\" value=\"gyroid\"/>\n"
        "    </part>\n"
        "  </object>\n"
        "</config>\n";

    std::vector<PnpConfigWarning> warnings;
    const std::string out = rewrite_pnp_model_settings_xml(xml, &base, &schema, &warnings);

    // Object-level: translated values, dropped invalid override, special name kept escaped.
    CHECK(out.find("key=\"name\" value=\"Box &amp; Lid\"") != std::string::npos);
    CHECK(out.find("key=\"line_width\" value=\"0.42\"") != std::string::npos);
    CHECK(out.find("value=\"105%\"") == std::string::npos);
    CHECK(out.find("key=\"wave_overhang_line_spacing\" value=\"0.35\"") != std::string::npos);
    CHECK(out.find("retract_mode") == std::string::npos);

    // Part-level: rename/fan-out and claim-derived pattern holder.
    CHECK(out.find("key=\"name\" value=\"body\"") != std::string::npos);
    CHECK(out.find("key=\"wall_count\" value=\"4\"") != std::string::npos);
    CHECK(out.find("key=\"wall_loops\"") == std::string::npos);
    CHECK(out.find("key=\"sparse_infill_density\" value=\"25\"") != std::string::npos);
    CHECK(out.find("key=\"infill_density\" value=\"0.25\"") != std::string::npos);
    CHECK(out.find("key=\"sparse_fill_holder\" value=\"gyroid-infill\"") != std::string::npos);
    CHECK(out.find("key=\"sparse_infill_pattern\"") == std::string::npos);
}

TEST_CASE("layer_config_ranges.xml range options are translated and guarded", "[pnp][model_override][ticket10]")
{
    Fixture fx;
    const DynamicPrintConfig base = base_config();
    const json schema = schema_doc();

    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<objects>\n"
        " <object id=\"1\">\n"
        "  <range min_z=\"0.2\" max_z=\"0.8\">\n"
        "   <option opt_key=\"line_width\">105%</option>\n"
        "   <option opt_key=\"wall_loops\">3</option>\n"
        "   <option opt_key=\"retract_mode\">bogus</option>\n"
        "  </range>\n"
        " </object>\n"
        "</objects>\n";

    std::vector<PnpConfigWarning> warnings;
    const std::string out = rewrite_pnp_layer_ranges_xml(xml, &base, &schema, &warnings);
    CHECK(out.find("min_z=\"0.2\" max_z=\"0.8\"") != std::string::npos);
    CHECK(out.find("<option opt_key=\"line_width\">0.42</option>") != std::string::npos);
    CHECK(out.find("105%") == std::string::npos);
    CHECK(out.find("<option opt_key=\"wall_count\">3</option>") != std::string::npos);
    CHECK(out.find("opt_key=\"wall_loops\"") == std::string::npos);
    CHECK(out.find("retract_mode") == std::string::npos);
}

TEST_CASE("3MF export rewrite translates both override members in place", "[pnp][model_override][ticket10]")
{
    Fixture fx;
    const boost::filesystem::path path =
        boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("pnp-override-%%.3mf");
    const std::string model = "<model unit=\"mm\" xml:lang=\"en-US\"/>";
    const std::string settings =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<config>\n"
        "  <object id=\"1\">\n"
        "    <metadata key=\"line_width\" value=\"105%\"/>\n"
        "  </object>\n"
        "</config>\n";
    const std::string ranges =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<objects>\n"
        " <object id=\"1\">\n"
        "  <range min_z=\"0\" max_z=\"1\">\n"
        "   <option opt_key=\"wall_loops\">5</option>\n"
        "  </range>\n"
        " </object>\n"
        "</objects>\n";

    mz_zip_archive writer;
    memset(&writer, 0, sizeof(writer));
    REQUIRE(mz_zip_writer_init_file(&writer, path.string().c_str(), 0));
    REQUIRE(mz_zip_writer_add_mem(&writer, "3D/3dmodel.model", model.data(), model.size(), MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_add_mem(&writer, "Metadata/model_settings.config", settings.data(), settings.size(), MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_add_mem(&writer, "Metadata/layer_config_ranges.xml", ranges.data(), ranges.size(), MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_finalize_archive(&writer));
    mz_zip_writer_end(&writer);

    const DynamicPrintConfig base = base_config();
    const json schema = schema_doc();
    REQUIRE(rewrite_pnp_3mf_model_overrides(path, &base, &schema));

    const std::string rewritten_settings = read_member(path, "Metadata/model_settings.config");
    const std::string rewritten_ranges = read_member(path, "Metadata/layer_config_ranges.xml");
    CHECK(rewritten_settings.find("key=\"line_width\" value=\"0.42\"") != std::string::npos);
    CHECK(rewritten_ranges.find("<option opt_key=\"wall_count\">5</option>") != std::string::npos);
    CHECK(read_member(path, "3D/3dmodel.model") == model);

    boost::filesystem::remove(path);
}
