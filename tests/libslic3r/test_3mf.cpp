
#include "libslic3r/Model.hpp"
#include "libslic3r/Exception.hpp"
#include "libslic3r/Format/3mf.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/Format/ProjectStrategy.hpp"
#include "libslic3r/GCode/ThumbnailData.hpp"
#include "libslic3r/Format/STL.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Semver.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Utils.hpp"
#include "libslic3r/MultiNozzleUtils.hpp"
#include "libslic3r/ProjectTask.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/nowide/fstream.hpp>

#include "test_utils.hpp"
#include "libslic3r/miniz_extension.hpp"
#include "libslic3r/Zipper.hpp"
#include "libslic3r/TriangleSelector.hpp"

#include <catch2/catch_tostring.hpp>
#include <Eigen/Core>
#include <Eigen/Geometry>
#include <boost/algorithm/string/predicate.hpp>
#include <functional>
#include <regex>
#include <type_traits> // for std::enable_if_t
#include <typeinfo>    // for typeid

namespace Catch {
    template <typename T>
    struct is_eigen_matrix : std::is_base_of<Eigen::MatrixBase<T>, T> {};

    template <typename T>
    struct StringMaker<T, std::enable_if_t<is_eigen_matrix<T>::value>> {
        static std::string convert(const T& eigen_obj) {
            // Newline at end of rows
            Eigen::IOFormat fmt(4, 0, ", ", "\n", "[", "]");
            std::stringstream ss;
            ss << "Matrix<" << typeid(eigen_obj).name() << "> = \n";
            ss << eigen_obj.format(fmt);
            return ss.str();
        }
    };
    
    // We must manually specialize for Eigen::Transform as it doesn't derive from MatrixBase.
    // It's defined as: Eigen::Transform<Scalar, Dim, Mode, Options>
    template <typename Scalar, int Dim, int Mode, int Options>
    struct StringMaker<Eigen::Transform<Scalar, Dim, Mode, Options>> {
        static std::string convert(const Eigen::Transform<Scalar, Dim, Mode, Options>& trafo) {
            // We print the underlying matrix 
            const auto& matrix = trafo.matrix();

            // Newline at end of rows
            Eigen::IOFormat fmt(4, 0, ", ", "\n", "[", "]");
            std::stringstream ss;
            
            ss << "Transform<Mode=" << Mode << ", Dim=" << Dim << "> = \n"; 
            ss << matrix.format(fmt);
            return ss.str();
        }
    };
    
    // Quaternions also need an explicit specialization
    template <typename Scalar, int Options>
    struct StringMaker<Eigen::Quaternion<Scalar, Options>> {
        static std::string convert(const Eigen::Quaternion<Scalar, Options>& quat) {
            std::stringstream ss;
            ss << "Quaternion(w=" << quat.w() << ", x=" << quat.x() << ", y=" << quat.y() << ", z=" << quat.z() << ")";
            return ss.str();
        }
    };
} // end namespace Catch

#include <catch2/catch_all.hpp>

using namespace Slic3r;

namespace {

// A plain CAD archive exercises core object names without exporter-generated part metadata.
void write_named_cad_3mf(const std::string &path, bool project_part_names, bool leaf_names = true)
{
    std::string model = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<model unit="millimeter" xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">
<resources>
<object id="1" name="Leaf2" type="model"><mesh><vertices>
<vertex x="0" y="0" z="0"/><vertex x="1" y="0" z="0"/>
<vertex x="0" y="1" z="0"/><vertex x="0" y="0" z="1"/>
</vertices><triangles><triangle v1="0" v2="2" v3="1"/><triangle v1="0" v2="1" v3="3"/>
<triangle v1="0" v2="3" v3="2"/><triangle v1="1" v2="2" v3="3"/></triangles></mesh></object>
<object id="2" name="Leaf10" type="model"><mesh><vertices>
<vertex x="0" y="0" z="0"/><vertex x="2" y="0" z="0"/>
<vertex x="0" y="2" z="0"/><vertex x="0" y="0" z="2"/>
</vertices><triangles><triangle v1="0" v2="2" v3="1"/><triangle v1="0" v2="1" v3="3"/>
<triangle v1="0" v2="3" v3="2"/><triangle v1="1" v2="2" v3="3"/></triangles></mesh></object>
<object id="3" name="Assembly" type="model"><components>
<component objectid="1"/><component objectid="2" transform="1 0 0 0 1 0 0 0 1 10 0 5"/>
</components></object>
</resources><build><item objectid="3"/></build></model>)xml";
    if (!leaf_names)
        for (const std::string label : {" name=\"Leaf2\"", " name=\"Leaf10\""})
            model.erase(model.find(label), label.size());
    Zipper archive(path);
    archive.add_entry("[Content_Types].xml");
    archive << R"xml(<?xml version="1.0"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types"><Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/><Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/></Types>)xml";
    archive.add_entry("_rels/.rels");
    archive << R"xml(<?xml version="1.0"?><Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Target="/3D/3dmodel.model" Id="rel0" Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/></Relationships>)xml";
    archive.add_entry("3D/3dmodel.model", model.data(), model.size());
    if (project_part_names) {
        // Conflicting names prove that project metadata takes priority over core mesh labels.
        archive.add_entry("Metadata/model_settings.config");
        archive << R"xml(<?xml version="1.0"?><config><object id="3">
<metadata key="name" value="ProjectAssembly"/>
<part id="1" subtype="normal_part"><metadata key="name" value="UserPartA"/></part>
<part id="2" subtype="normal_part"><metadata key="name" value="UserPartB"/></part>
</object></config>)xml";
    }
    archive.finalize();
}

bool load_named_cad_3mf(const std::string &path, Model &model, LoadStrategy options)
{
    DynamicPrintConfig config;
    ConfigSubstitutionContext substitutions(ForwardCompatibilitySubstitutionRule::Enable);
    PlateDataPtrs plates;
    std::vector<Preset *> presets;
    bool is_bambu = false;
    bool is_orca = false;
    Semver version;
    const bool loaded = load_bbs_3mf(path.c_str(), &config, &substitutions, &model, &plates,
        &presets, &is_bambu, &is_orca, &version, nullptr, options);
    release_PlateData_list(plates);
    for (Preset *preset : presets)
        delete preset;
    return loaded;
}

} // namespace

TEST_CASE("CAD 3MF imports leaf names only when original names are enabled", "[3mf][OriginalNames]")
{
    const bool keep_names = GENERATE(false, true);
    ScopedSlic3rTemporaryDir temporary_dir("orca_cad_names");
    ScopedTemporaryFile file(".3mf");
    write_named_cad_3mf(file.string(), false);
    LoadStrategy options = LoadStrategy::LoadModel | LoadStrategy::AssembleParts;
    if (keep_names)
        options = options | LoadStrategy::KeepOriginalNames;
    Model model;
    REQUIRE(load_named_cad_3mf(file.string(), model, options));
    REQUIRE(model.objects.size() == 1);
    CHECK(model.objects.front()->name == "Assembly");
    const auto &parts = model.objects.front()->volumes;
    REQUIRE(parts.size() == 2);
    CHECK(parts[0]->name == (keep_names ? "Leaf2" : "Assembly"));
    CHECK(parts[1]->name == (keep_names ? "Leaf10" : "Assembly_2"));
    // Different shapes and offsets prove name-to-geometry correspondence, not just a name set.
    TriangleMesh first(parts[0]->mesh());
    TriangleMesh second(parts[1]->mesh());
    first.transform(parts[0]->get_matrix());
    second.transform(parts[1]->get_matrix());
    CHECK_THAT(first.bounding_box().size().x(), Catch::Matchers::WithinAbs(1.0, 1e-6));
    CHECK_THAT(second.bounding_box().size().x(), Catch::Matchers::WithinAbs(2.0, 1e-6));
    CHECK_THAT(second.bounding_box().min.x() - first.bounding_box().min.x(), Catch::Matchers::WithinAbs(10.0, 1e-6));
    CHECK_THAT(second.bounding_box().min.z() - first.bounding_box().min.z(), Catch::Matchers::WithinAbs(5.0, 1e-6));
}

TEST_CASE("A CAD 3MF without part labels keeps Orca's part names", "[3mf][OriginalNames]")
{
    ScopedSlic3rTemporaryDir temporary_dir("orca_cad_unnamed");
    ScopedTemporaryFile file(".3mf");
    write_named_cad_3mf(file.string(), false, false);
    Model model;
    REQUIRE(load_named_cad_3mf(file.string(), model,
        LoadStrategy::LoadModel | LoadStrategy::AssembleParts | LoadStrategy::KeepOriginalNames));
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 2);
    CHECK(model.objects.front()->volumes[0]->name == "Assembly");
    CHECK(model.objects.front()->volumes[1]->name == "Assembly_2");
}

TEST_CASE("3MF project part names take priority over CAD mesh names", "[3mf][OriginalNames]")
{
    const bool keep_names = GENERATE(false, true);
    ScopedSlic3rTemporaryDir temporary_dir("orca_project_names");
    ScopedTemporaryFile file(".3mf");
    write_named_cad_3mf(file.string(), true);
    LoadStrategy options = LoadStrategy::LoadModel;
    if (keep_names)
        options = options | LoadStrategy::KeepOriginalNames;
    Model model;
    REQUIRE(load_named_cad_3mf(file.string(), model, options));
    REQUIRE(model.objects.size() == 1);
    CHECK(model.objects.front()->name == "ProjectAssembly");
    REQUIRE(model.objects.front()->volumes.size() == 2);
    CHECK(model.objects.front()->volumes[0]->name == "UserPartA");
    CHECK(model.objects.front()->volumes[1]->name == "UserPartB");
}


SCENARIO("Reading 3mf file", "[3mf]") {
    GIVEN("umlauts in the path of the file") {
        Model model;
        WHEN("3mf model is read") {
            std::string path = std::string(TEST_DATA_DIR) + "/test_3mf/Geräte/Büchse.3mf";
            DynamicPrintConfig config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Disable };
            bool ret = load_3mf(path.c_str(), config, ctxt, &model, false);
            THEN("load should succeed") {
                REQUIRE(ret);
            }
        }
    }
}

SCENARIO("Export+Import geometry to/from 3mf file cycle", "[3mf]") {
    GIVEN("world vertices coordinates before save") {
        // load a model from stl file
        Model src_model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        load_stl(src_file.c_str(), &src_model);
        src_model.add_default_instances();

        ModelObject* src_object = src_model.objects.front();

        // apply generic transformation to the 1st volume
        Geometry::Transformation src_volume_transform;
        src_volume_transform.set_offset({ 10.0, 20.0, 0.0 });
        src_volume_transform.set_rotation({ Geometry::deg2rad(25.0), Geometry::deg2rad(35.0), Geometry::deg2rad(45.0) });
        src_volume_transform.set_scaling_factor({ 1.1, 1.2, 1.3 });
        src_volume_transform.set_mirror({ -1.0, 1.0, -1.0 });
        src_object->volumes.front()->set_transformation(src_volume_transform);

        // apply generic transformation to the 1st instance
        Geometry::Transformation src_instance_transform;
        src_instance_transform.set_offset({ 5.0, 10.0, 0.0 });
        src_instance_transform.set_rotation({ Geometry::deg2rad(12.0), Geometry::deg2rad(13.0), Geometry::deg2rad(14.0) });
        src_instance_transform.set_scaling_factor({ 0.9, 0.8, 0.7 });
        src_instance_transform.set_mirror({ 1.0, -1.0, -1.0 });
        src_object->instances.front()->set_transformation(src_instance_transform);

        WHEN("model is saved+loaded to/from 3mf file") {
            // save the model to 3mf file
            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/prusa.3mf";
            store_3mf(test_file.c_str(), &src_model, nullptr, false);

            // load back the model from the 3mf file
            Model dst_model;
            DynamicPrintConfig dst_config;
            {
                ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Disable };
                load_3mf(test_file.c_str(), dst_config, ctxt, &dst_model, false);
            }
            boost::filesystem::remove(test_file);

            // compare meshes
            TriangleMesh src_mesh = src_model.mesh();
            TriangleMesh dst_mesh = dst_model.mesh();

            bool res = src_mesh.its.vertices.size() == dst_mesh.its.vertices.size();
            if (res) {
                for (size_t i = 0; i < dst_mesh.its.vertices.size(); ++i) {
                    res &= dst_mesh.its.vertices[i].isApprox(src_mesh.its.vertices[i]);
                }
            }
            THEN("world vertices coordinates after load match") {
                REQUIRE(res);
            }
        }
    }
}

// Upstream 67a976e002. A valid mirrored instance has a negative determinant; decomposing its
// matrix into rotation/scale is not stable across Eigen versions, so the old guard saw a zero
// diagonal and dropped the instance silently. The loader now validates the affine matrix itself.
SCENARIO("Mirrored instance transforms survive 3mf round trips", "[3mf][Regression]") {
    const bool bbs_format = GENERATE(false, true);

    GIVEN("an instance with a valid mirrored transform") {
        Model model;
        const std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        Transform3d mirrored = Transform3d::Identity();
        mirrored.linear() <<
             4.4408921e-16,  0.819152044,  0.573576436,
             1.0,           -4.4408921e-16, -1.11022302e-16,
            -5.55111512e-17, -0.573576436,  0.819152044;
        mirrored.translation() = Vec3d(700.41477, -169.930939, 63.392571);
        REQUIRE_THAT(mirrored.linear().determinant(), Catch::Matchers::WithinAbs(-1.0, 1e-8));
        model.objects.front()->instances.front()->set_transformation(Geometry::Transformation(mirrored));
        const TriangleMesh expected_mesh = model.mesh();

        WHEN("the model is stored and loaded") {
            ScopedTemporaryDir backup_dir("orca_mirrored_transform");
            model.set_backup_path(backup_dir.string());
            ScopedTemporaryFile temp(".3mf");
            const std::string test_file = temp.string();

            DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
            if (bbs_format) {
                StoreParams store_params;
                store_params.path     = test_file.c_str();
                store_params.model    = &model;
                store_params.config   = &config;
                store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
                REQUIRE(store_bbs_3mf(store_params));
            } else {
                REQUIRE(store_3mf(test_file.c_str(), &model, &config, false));
            }

            Model dst_model;
            ScopedTemporaryDir loaded_backup_dir("orca_mirrored_transform_loaded");
            dst_model.set_backup_path(loaded_backup_dir.string());
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs dst_plates;
            std::vector<Preset*> project_presets;
            ScopeGuard cleanup([&dst_plates, &project_presets]() {
                release_PlateData_list(dst_plates);
                for (Preset *preset : project_presets)
                    delete preset;
            });
            if (bbs_format) {
                bool is_bbl_3mf = false, is_orca_3mf = false;
                Semver file_version;
                REQUIRE(load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                     &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                     LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
            } else {
                REQUIRE(load_3mf(test_file.c_str(), dst_config, ctxt, &dst_model, false));
            }

            THEN("the mirrored transform and world geometry are preserved") {
                REQUIRE(dst_model.objects.size() == 1);
                REQUIRE(dst_model.objects.front()->instances.size() == 1);
                const Transform3d &loaded = dst_model.objects.front()->instances.front()->get_matrix();
                REQUIRE(loaded.linear().determinant() < 0.0);

                const TriangleMesh loaded_mesh = dst_model.mesh();
                REQUIRE(loaded_mesh.its.vertices.size() == expected_mesh.its.vertices.size());
                for (size_t i = 0; i < loaded_mesh.its.vertices.size(); ++i)
                    REQUIRE(loaded_mesh.its.vertices[i].isApprox(expected_mesh.its.vertices[i], 1e-5f));
            }
        }
    }
}

// .3mf multi-nozzle round-trip.
// Locks the load/save handling for the H2C multi-nozzle plate metadata:
//   * filament_volume_maps  -> plate config "filament_volume_map" (with the >1 -> 0 clamp)
//   * nozzle_volume_type    -> PlateData::nozzle_volume_types (previously write-only)
// and pins the deliberately-lossy keys (enable_filament_dynamic_map) so a future change has to
// consciously unpin them. Uses a store_bbs_3mf -> load_bbs_3mf cycle (no external fixture needed).
SCENARIO("H2C multi-nozzle .3mf round-trip", "[3mf][MultiNozzle]") {
    GIVEN("a plate carrying multi-nozzle filament assignment metadata") {
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        // store_bbs_3mf stages Metadata/project_settings.config through the model's backup path;
        // point it at a writable temp dir (the default lives under a read-only root in CI).
        std::string backup_dir =
            (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca_mn_%%%%%%%%")).string();
        boost::filesystem::create_directories(backup_dir);
        model.set_backup_path(backup_dir);

        // Global (printer) config: give nozzle_volume_type a non-default value so the slice_info
        // read-back is a meaningful assertion (High Flow == 1).
        DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
        config.set_key_value("nozzle_volume_type",
                             new ConfigOptionEnumsGeneric({ (int) NozzleVolumeType::nvtHighFlow }));

        PlateData* plate = new PlateData();
        plate->plate_index      = 0;
        plate->is_sliced_valid  = true; // gate for the slice_info.config writer (nozzle_volume_type)
        plate->filament_maps    = { 1, 2, 1 }; // slice_info uses this; keep it == model_settings' value
        plate->config.set_key_value("filament_map_mode", new ConfigOptionEnum<FilamentMapMode>(fmmManual));
        plate->config.set_key_value("filament_map", new ConfigOptionInts({ 1, 2, 1 }));
        // Deliberately include out-of-range volume-type ids (2 == Hybrid, 3 == TPU High Flow):
        // the loader must clamp them back to Standard (0).
        plate->config.set_key_value("filament_volume_map", new ConfigOptionInts({ 0, 2, 1, 3 }));
        // Known-lossy: a true value must NOT survive the round-trip (slice_info hardcodes false,
        // model_settings never writes it).
        plate->config.set_key_value("enable_filament_dynamic_map", new ConfigOptionBool(true));

        WHEN("stored to and reloaded from a .3mf") {
            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/mn_roundtrip.3mf";

            StoreParams store_params;
            store_params.path    = test_file.c_str();
            store_params.model   = &model;
            store_params.config  = &config;
            store_params.plate_data_list.push_back(plate);
            store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
            REQUIRE(store_bbs_3mf(store_params));

            Model dst_model;
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs        dst_plates;
            std::vector<Preset*> project_presets;
            bool   is_bbl_3mf = false, is_orca_3mf = false;
            Semver file_version;
            // LoadConfig is required for slice_info.config (nozzle_volume_type) to be parsed —
            // matches how the app loads projects.
            bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                       &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                       LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
            boost::filesystem::remove(test_file);

            THEN("every multi-nozzle key round-trips as expected") {
                REQUIRE(loaded);
                REQUIRE(dst_plates.size() >= 1);
                PlateData* rt = dst_plates.front();

                // filament_map (model_settings + slice_info; already round-tripped)
                auto* fmap = rt->config.option<ConfigOptionInts>("filament_map");
                REQUIRE(fmap != nullptr);
                REQUIRE(fmap->values == std::vector<int>({ 1, 2, 1 }));

                // filament_volume_map (model_settings) with the >1 -> 0 clamp
                auto* fvmap = rt->config.option<ConfigOptionInts>("filament_volume_map");
                REQUIRE(fvmap != nullptr);
                REQUIRE(fvmap->values == std::vector<int>({ 0, 0, 1, 0 }));

                // nozzle_volume_type read-back into PlateData::nozzle_volume_types
                REQUIRE(rt->nozzle_volume_types == "1");

                // enable_filament_dynamic_map pinned lossy: model_settings never serializes it and
                // slice_info hardcodes false, so the `true` we set is dropped. Pinned here
                // (absent or false, never true) so a future change that persists it must update this.
                auto* dyn = rt->config.option<ConfigOptionBool>("enable_filament_dynamic_map");
                const bool persisted_true = (dyn != nullptr && dyn->value);
                REQUIRE_FALSE(persisted_true);
            }

            release_PlateData_list(dst_plates);
        }
        delete plate; // store_bbs_3mf does not take ownership of the source plate
        boost::filesystem::remove_all(backup_dir);
    }
}

// Saved nozzle diameter for a single-nozzle-per-extruder printer with a non-standard nozzle.
// The grouping result rounds every nozzle diameter to the nearest of {0.2,0.4,0.6,0.8} for its
// internal matching key. That rounded value must NOT reach the saved <filament>/<nozzle> metadata on
// a printer whose extruders each carry one nozzle: the exact per-extruder config diameter is written
// instead, so a 0.5 mm nozzle is preserved rather than saved as 0.4. (Only an extruder that carries a
// nozzle cluster, which the per-extruder config cannot express, keeps the grouping result's diameter.)
SCENARIO("Non-standard nozzle diameter survives .3mf save on a single-nozzle printer", "[3mf][MultiNozzle]") {
    GIVEN("a single-extruder plate whose nozzle is 0.5 mm and whose stamped diameter was rounded to 0.4") {
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        std::string backup_dir =
            (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca_nd_%%%%%%%%")).string();
        boost::filesystem::create_directories(backup_dir);
        model.set_backup_path(backup_dir);

        // Single extruder with a non-standard 0.5 mm nozzle; extruder_max_nozzle_count stays at its
        // default (no nozzle cluster), so the writer must emit the exact config diameter.
        DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
        config.set_key_value("nozzle_diameter", new ConfigOptionFloats({ 0.5 }));

        PlateData* plate = new PlateData();
        plate->plate_index     = 0;
        plate->is_sliced_valid = true;      // gate for the slice_info.config writer
        plate->filament_maps   = { 1 };

        // Seed the stamped diameter with the grouping result's rounded value (0.5 -> 0.4) so the
        // assertion proves the writer ignores it and emits the exact config diameter instead.
        FilamentInfo fi;
        fi.id              = 0;
        fi.type            = "PLA";
        fi.color           = "#FFFFFFFF";
        fi.group_id        = { 0 };
        fi.nozzle_diameter = 0.4; // rounded; must NOT be the value written
        plate->slice_filaments_info.push_back(fi);

        WHEN("stored to and reloaded from a .3mf") {
            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/nd_roundtrip.3mf";

            StoreParams store_params;
            store_params.path    = test_file.c_str();
            store_params.model   = &model;
            store_params.config  = &config;
            store_params.plate_data_list.push_back(plate);
            store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
            REQUIRE(store_bbs_3mf(store_params));

            Model dst_model;
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs        dst_plates;
            std::vector<Preset*> project_presets;
            bool   is_bbl_3mf = false, is_orca_3mf = false;
            Semver file_version;
            bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                       &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                       LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
            boost::filesystem::remove(test_file);

            THEN("the saved nozzle diameter is the exact 0.5, not the rounded 0.4") {
                REQUIRE(loaded);
                REQUIRE(dst_plates.size() >= 1);
                PlateData* rt = dst_plates.front();

                // <nozzle> tag: device-facing per-nozzle diameter string, written verbatim.
                REQUIRE(rt->nozzles_info.size() >= 1);
                REQUIRE(rt->nozzles_info.front().diameter == "0.5");

                // <filament> tag: per-filament nozzle_diameter parsed back as 0.5, not 0.4.
                REQUIRE(rt->slice_filaments_info.size() >= 1);
                REQUIRE_THAT(rt->slice_filaments_info.front().nozzle_diameter, Catch::Matchers::WithinAbs(0.5, 1e-6));
            }

            release_PlateData_list(dst_plates);
        }
        delete plate; // store_bbs_3mf does not take ownership of the source plate
        boost::filesystem::remove_all(backup_dir);
    }
}

// A legacy / foreign project (no multi-nozzle metadata) must load crash-safe through the BBS
// importer and must not fabricate a filament_volume_map.
SCENARIO("Legacy project loads crash-safe via load_bbs_3mf", "[3mf][MultiNozzle]") {
    GIVEN("a project without any multi-nozzle metadata") {
        std::string path = std::string(TEST_DATA_DIR) + "/test_3mf/Geräte/Büchse.3mf";
        Model                model;
        DynamicPrintConfig   config;
        ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
        PlateDataPtrs        plates;
        std::vector<Preset*> project_presets;
        bool   is_bbl_3mf = false, is_orca_3mf = false;
        Semver file_version;

        WHEN("loaded through the BBS importer") {
            bool loaded = false;
            REQUIRE_NOTHROW(loaded = load_bbs_3mf(path.c_str(), &config, &ctxt, &model, &plates,
                                                  &project_presets, &is_bbl_3mf, &is_orca_3mf,
                                                  &file_version, nullptr,
                                                  LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
            THEN("it does not crash and invents no per-filament volume map") {
                for (PlateData* p : plates) {
                    REQUIRE(p->config.option<ConfigOptionInts>("filament_volume_map") == nullptr);
                }
            }
            release_PlateData_list(plates);
        }
    }
}

// PNP fork (B8/F14): generalized 3MF plate-metadata ingestion. The historical plate-metadata parser
// in `bbs_3mf.cpp` only recognised a fixed allowlist of keys; a 3mf authored with an unrecognised
// (forward-compatible) key was dropped on import. This round-trip pins the generalized contract:
//   1) a non-structural recognised setting (e.g. layer_height) becomes a slicing override on
//      `PlateData::config`;
//   2) an unrecognised key (e.g. a forward-only PNP key) is retained in
//      `PlateData::raw_plate_metadata` and re-emitted on the next save;
//   3) a recognised key whose value is unparseable does NOT propagate as an override (the import
//      must remain lossless rather than fail or carry a typed partial value) and the raw value is
//      retained for round-trip.
//
// Uses the same store_bbs_3mf -> load_bbs_3mf cycle as the other plate-metadata tests so no binary
// fixture is required.
SCENARIO("Generalized plate-metadata ingestion survives a .3mf round-trip", "[3mf][MultiNozzle]") {
    GIVEN("a single-extruder plate whose metadata carries an unknown key, a recognised key, and an unparseable recognised key") {
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        std::string backup_dir =
            (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca_pnp_%%%%%%%%")).string();
        boost::filesystem::create_directories(backup_dir);
        model.set_backup_path(backup_dir);

        DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
        config.set_key_value("nozzle_diameter", new ConfigOptionFloats({ 0.4 }));

        PlateData* plate = new PlateData();
        plate->plate_index     = 0;
        plate->is_sliced_valid = true;
        plate->filament_maps   = { 1 };

        WHEN("stored to and reloaded from a .3mf with three kinds of plate metadata") {
            // Recognised but unparseable: must be retained in raw_plate_metadata rather than
            // throwing or being silently dropped.
            plate->raw_plate_metadata["layer_height"] = "not_a_number";
            // Forward-compatible / unrecognised key: must be retained verbatim.
            plate->raw_plate_metadata["pnp_future_setting"] = "enabled";
            // Recognised and parseable: should be applied as a typed plate override.
            plate->raw_plate_metadata["nozzle_diameter"] = "0.6";

            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/pnp_gen_ingest.3mf";

            StoreParams store_params;
            store_params.path    = test_file.c_str();
            store_params.model   = &model;
            store_params.config  = &config;
            store_params.plate_data_list.push_back(plate);
            store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
            REQUIRE(store_bbs_3mf(store_params));

            Model dst_model;
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs        dst_plates;
            std::vector<Preset*> project_presets;
            bool   is_bbl_3mf = false, is_orca_3mf = false;
            Semver file_version;
            bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                       &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                       LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
            boost::filesystem::remove(test_file);

            THEN("the unknown key is preserved, the unparseable recognised key is preserved, and the parseable recognised key is applied as a typed override") {
                REQUIRE(loaded);
                REQUIRE(dst_plates.size() >= 1);
                PlateData* rt = dst_plates.front();

                // Forward-compatible key round-trips through the raw map.
                REQUIRE(rt->raw_plate_metadata.count("pnp_future_setting") == 1);
                REQUIRE(rt->raw_plate_metadata.at("pnp_future_setting") == "enabled");

                // Unparseable recognised key: retained in raw metadata. The helper must NOT have
                // populated a typed `ConfigOptionFloat("layer_height")` from the bad string —
                // either the option is absent or it kept its default value. The contract is
                // lossless retention, not silent typed fallback.
                REQUIRE(rt->raw_plate_metadata.count("layer_height") == 1);
                REQUIRE(rt->raw_plate_metadata.at("layer_height") == "not_a_number");

                // Parseable recognised key: applied as a typed plate override. Successful
                // application does NOT need to retain the raw entry — the typed value carries
                // the intent forward. The raw entry is only kept when the typed apply failed.
                auto* nd = rt->config.option<ConfigOptionFloats>("nozzle_diameter");
                REQUIRE(nd != nullptr);
                REQUIRE(nd->values.size() == 1);
                REQUIRE_THAT(nd->values.front(), Catch::Matchers::WithinAbs(0.6, 1e-6));
            }

            release_PlateData_list(dst_plates);
        }
        delete plate;
        boost::filesystem::remove_all(backup_dir);
    }
}

// PNP fork (F12): SLA was fully removed. A .3mf saved under an SLA printer profile carries
// printer_technology=SLA in Metadata/project_settings.config. The importer MUST refuse it with a
// clear message BEFORE reaching load_from_json (which would abort the whole project config on the
// first unknown SLA key, order-dependently). The refusal is a THROWN version_error (a FileIOError):
// add_error alone is log-only — the extract loop never inspects it, so the load would otherwise
// proceed with an empty config and crash downstream. This test pins the refusal as a hard throw so a
// future change cannot silently regress it back to a log-only add_error.
SCENARIO("SLA .3mf project is refused with a clear error", "[3mf]") {
    GIVEN("a .3mf whose project_settings.config declares printer_technology=SLA") {
        std::string path = std::string(TEST_DATA_DIR) + "/test_3mf/sla_project.3mf";
        Model                model;
        DynamicPrintConfig   config;
        ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Disable };
        PlateDataPtrs        plates;
        std::vector<Preset*> project_presets;
        bool   is_bbl_3mf = false, is_orca_3mf = false;
        Semver file_version;

        WHEN("loaded through the BBS importer with LoadConfig") {
            THEN("it throws a FileIOError naming SLA, rather than loading a broken project") {
                REQUIRE_THROWS_MATCHES(
                    load_bbs_3mf(path.c_str(), &config, &ctxt, &model, &plates,
                                 &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                 LoadStrategy::LoadModel | LoadStrategy::LoadConfig),
                    Slic3r::FileIOError,
                    Catch::Matchers::MessageMatches(Catch::Matchers::ContainsSubstring("SLA")));
            }
            release_PlateData_list(plates);
        }
    }
}

// A .3mf can be recognised as a project (is_bbl_3mf) purely from its generator metadata tag, with an
// absent or empty embedded project config — both samples under resources/handy_models are exactly
// that. `CLI::run`'s project branch read that config with `opt_float("printable_height")`, which is
// `option<ConfigOptionFloat>(key)->value`: a missing key is a NULL DEREFERENCE, not a default. Every
// such file therefore killed the CLI with an ACCESS_VIOLATION before any action ran (fault address
// 0x8 — the `value` offset). The fix guards the read the way the extruder_clearance_* reads beside
// it already were.
//
// This pins the reachable state that made the unguarded read fatal. If a future importer change
// starts populating printable_height by default, this test will fail — that is deliberate: it means
// the hazard's shape moved and the CLI-side guard needs re-examining, not that the guard is stale.
SCENARIO("A project .3mf may carry no printable_height", "[3mf]") {
    GIVEN("a .3mf stored with an empty project config") {
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        std::string backup_dir =
            (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca_ph_%%%%%%%%")).string();
        boost::filesystem::create_directories(backup_dir);
        model.set_backup_path(backup_dir);

        DynamicPrintConfig config; // deliberately empty — no printable_height
        REQUIRE(config.option<ConfigOptionFloat>("printable_height") == nullptr);

        WHEN("stored and reloaded through the BBS importer") {
            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/no_printable_height.3mf";

            StoreParams store_params;
            store_params.path     = test_file.c_str();
            store_params.model    = &model;
            store_params.config   = &config;
            store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
            REQUIRE(store_bbs_3mf(store_params));

            Model dst_model;
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs        dst_plates;
            std::vector<Preset*> project_presets;
            bool   is_bbl_3mf = false, is_orca_3mf = false;
            Semver file_version;
            bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                       &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                       LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
            boost::filesystem::remove(test_file);

            THEN("it loads as a project whose config has no printable_height option") {
                REQUIRE(loaded);
                // is_bbl_3mf is what sends CLI::run down the project branch holding the read.
                REQUIRE(is_bbl_3mf);
                REQUIRE(dst_config.option<ConfigOptionFloat>("printable_height") == nullptr);
            }
            release_PlateData_list(dst_plates);
        }

        boost::filesystem::remove_all(backup_dir);
    }
}

// PNP fork (SchemaBridgeMap ticket 03). load_from_json fails the *whole* project config on
// the first key it cannot resolve -- unlike the .ini and G-code paths, which ignore unknown
// keys per key. A project carrying settings for a pnp module the current install does not
// have therefore lost every setting it had, not just the unresolvable ones. The importer now
// opts into tolerate-and-preserve: unknown keys are kept verbatim on the Model and written
// back on save, and the rest of the config loads normally.
SCENARIO("Unresolvable project config keys survive a .3mf round-trip", "[3mf][PNP]") {
    GIVEN("a project .3mf carrying a config key no build of this fork defines") {
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        std::string backup_dir =
            (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca_pnpunk_%%%%%%%%")).string();
        boost::filesystem::create_directories(backup_dir);
        model.set_backup_path(backup_dir);

        // A scalar and a list, so both branches of load_from_json's parse loop are covered.
        // Neither is defined by print_config_def, in this build or any other.
        const std::string scalar_key = "pnp_ticket03_absent_module_scalar";
        const std::string list_key   = "pnp_ticket03_absent_module_list";
        REQUIRE(print_config_def.get(scalar_key) == nullptr);
        REQUIRE(print_config_def.get(list_key) == nullptr);

        // A real key written alongside them: this is what a pre-fix load lost entirely.
        DynamicPrintConfig config;
        config.set_key_value("layer_height", new ConfigOptionFloat(0.28));

        model.pnp_unknown_config[scalar_key] = "\"smart\"";
        model.pnp_unknown_config[list_key]   = "[\"1\",\"2\"]";

        WHEN("stored and reloaded through the BBS importer") {
            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/pnp_unknown_keys.3mf";

            StoreParams store_params;
            store_params.path     = test_file.c_str();
            store_params.model    = &model;
            store_params.config   = &config;
            store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
            REQUIRE(store_bbs_3mf(store_params));

            Model dst_model;
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs        dst_plates;
            std::vector<Preset*> project_presets;
            bool   is_bbl_3mf = false, is_orca_3mf = false;
            Semver file_version;
            bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                       &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                       LoadStrategy::LoadModel | LoadStrategy::LoadConfig);

            THEN("the project loads, the known key survives, and the unresolvable keys are kept verbatim") {
                REQUIRE(loaded);
                // The regression this ticket exists to prevent: before the fix the whole
                // config was discarded, so layer_height came back absent.
                REQUIRE(dst_config.option<ConfigOptionFloat>("layer_height") != nullptr);
                REQUIRE_THAT(dst_config.option<ConfigOptionFloat>("layer_height")->value,
                             Catch::Matchers::WithinAbs(0.28, 1e-9));

                // Held on the document, never in the config -- so they cannot reach diff()
                // or the dirty-state colouring.
                REQUIRE(dst_config.option(scalar_key) == nullptr);
                REQUIRE(dst_config.option(list_key) == nullptr);
                REQUIRE(dst_model.pnp_unknown_config.count(scalar_key) == 1);
                REQUIRE(dst_model.pnp_unknown_config.count(list_key) == 1);
                REQUIRE(dst_model.pnp_unknown_config.at(scalar_key) == "\"smart\"");
                REQUIRE(dst_model.pnp_unknown_config.at(list_key) == "[\"1\",\"2\"]");
            }

            THEN("re-saving the reloaded project writes them out again, unchanged") {
                REQUIRE(loaded);
                std::string second_file = std::string(TEST_DATA_DIR) + "/test_3mf/pnp_unknown_keys_2.3mf";
                dst_model.set_backup_path(backup_dir);

                StoreParams again;
                again.path     = second_file.c_str();
                again.model    = &dst_model;
                again.config   = &dst_config;
                again.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
                REQUIRE(store_bbs_3mf(again));

                Model third_model;
                DynamicPrintConfig third_config;
                ConfigSubstitutionContext ctxt2{ ForwardCompatibilitySubstitutionRule::Enable };
                PlateDataPtrs        third_plates;
                std::vector<Preset*> third_presets;
                bool   is_bbl = false, is_orca = false;
                Semver ver;
                REQUIRE(load_bbs_3mf(second_file.c_str(), &third_config, &ctxt2, &third_model, &third_plates,
                                     &third_presets, &is_bbl, &is_orca, &ver, nullptr,
                                     LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
                boost::filesystem::remove(second_file);

                REQUIRE(third_model.pnp_unknown_config.at(scalar_key) == "\"smart\"");
                REQUIRE(third_model.pnp_unknown_config.at(list_key) == "[\"1\",\"2\"]");
                release_PlateData_list(third_plates);
            }

            boost::filesystem::remove(test_file);
            release_PlateData_list(dst_plates);
        }

        boost::filesystem::remove_all(backup_dir);
    }
}

// Device-side nozzle-grouping serialization surface.
// Direct unit coverage for the pure serialize/deserialize + StaticNozzleGroupResult helpers that the
// gcode.3mf writer/reader lean on.
SCENARIO("MultiNozzle serialization helpers", "[3mf][MultiNozzle]") {
    using namespace Slic3r::MultiNozzleUtils;

    GIVEN("NozzleInfo / NozzleGroupInfo") {
        NozzleInfo n0; n0.group_id = 0; n0.extruder_id = 0; n0.diameter = "0.4"; n0.volume_type = nvtStandard;
        NozzleInfo n1; n1.group_id = 1; n1.extruder_id = 1; n1.diameter = "0.4"; n1.volume_type = nvtHighFlow;

        THEN("NozzleInfo::serialize matches the <nozzle> tag attributes (extruder_id 1-based)") {
            REQUIRE(n0.serialize() == "id=\"0\" extruder_id=\"1\" nozzle_diameter=\"0.4\" volume_type=\"Standard\"");
            REQUIRE(n1.serialize() == "id=\"1\" extruder_id=\"2\" nozzle_diameter=\"0.4\" volume_type=\"High Flow\"");
        }
        THEN("NozzleGroupInfo serialize/deserialize round-trips and rejects malformed input") {
            NozzleGroupInfo g("0.4", nvtHighFlow, 1, 3);
            REQUIRE(g.serialize() == "1-0.4-High Flow-3");
            auto rt = NozzleGroupInfo::deserialize(g.serialize());
            REQUIRE(rt.has_value());
            REQUIRE(*rt == g);
            REQUIRE_FALSE(NozzleGroupInfo::deserialize("1-0.4-Standard").has_value()); // too few tokens
            REQUIRE_FALSE(NozzleGroupInfo::deserialize("x-0.4-Standard-3").has_value()); // non-numeric extruder
        }
    }

    GIVEN("a StaticNozzleGroupResult built from filament + nozzle infos") {
        std::vector<NozzleInfo> nozzles;
        { NozzleInfo n; n.group_id = 0; n.extruder_id = 0; n.diameter = "0.4"; n.volume_type = nvtStandard; nozzles.push_back(n); }
        { NozzleInfo n; n.group_id = 1; n.extruder_id = 1; n.diameter = "0.4"; n.volume_type = nvtHighFlow; nozzles.push_back(n); }

        std::vector<FilamentInfo> filaments(3);
        filaments[0].id = 0; filaments[0].group_id = { 0 };
        filaments[1].id = 1; filaments[1].group_id = { 1 };
        filaments[2].id = 2; filaments[2].group_id = { 0, 1 };

        auto result = StaticNozzleGroupResult::create(filaments, nozzles, { 0, 1, 2 }, { 0, 1, 0 }, false);
        REQUIRE(result.has_value());

        THEN("filament->nozzle queries resolve to the stored mapping") {
            REQUIRE(result->get_extruder_count() == 2);
            REQUIRE(result->get_used_extruders() == std::vector<int>({ 0, 1 }));
            REQUIRE(result->get_used_filaments() == std::vector<unsigned int>({ 0, 1, 2 }));
            REQUIRE(result->get_nozzles_for_filament(0).size() == 1);
            REQUIRE(result->get_nozzles_for_filament(2).size() == 2);
            // first-use resolves through the (filament,nozzle) change sequences.
            auto first = result->get_first_nozzle_for_filament(1);
            REQUIRE(first.has_value());
            REQUIRE(first->group_id == 1);
        }
        THEN("empty inputs yield nullopt") {
            REQUIRE_FALSE(StaticNozzleGroupResult::create({}, nozzles, {}, {}, false).has_value());
            REQUIRE_FALSE(StaticNozzleGroupResult::create(filaments, {}, {}, {}, false).has_value());
        }
    }

    GIVEN("load_nozzle_infos_with_compatibility fallbacks") {
        std::vector<NozzleInfo> new_format;
        { NozzleInfo n; n.group_id = 1; n.extruder_id = 1; n.diameter = "0.4"; n.volume_type = nvtHighFlow; new_format.push_back(n); }
        { NozzleInfo n; n.group_id = 0; n.extruder_id = 0; n.diameter = "0.4"; n.volume_type = nvtStandard; new_format.push_back(n); }

        THEN("new-format <nozzle> tags are returned sorted by logical id") {
            auto out = load_nozzle_infos_with_compatibility(new_format, {}, {}, {}, {});
            REQUIRE(out.size() == 2);
            REQUIRE(out[0].group_id == 0);
            REQUIRE(out[1].group_id == 1);
        }
        THEN("oldest single-nozzle 3mf (no tags, no filament group_id) rebuilds from diameters/volume types") {
            std::vector<NozzleVolumeType> vt = { nvtStandard, nvtHighFlow };
            std::vector<double>           dia = { 0.4, 0.4 };
            auto out = load_nozzle_infos_with_compatibility({}, {}, {}, vt, dia);
            REQUIRE(out.size() == 2);
            REQUIRE(out[0].extruder_id == 0);
            REQUIRE(out[0].volume_type == nvtStandard);
            REQUIRE(out[1].volume_type == nvtHighFlow);
        }
    }
}

// The layer-aware grouping result must survive the gcode.3mf write/read as
// <nozzle> tags and the enable_filament_dynamic_map flag. Proves the parse_filament_info stamping,
// the NOZZLE_TAG writer, the _handle_config_nozzle reader, and the nozzles_info plate copy.
SCENARIO("Nozzle-group metadata .3mf round-trip", "[3mf][MultiNozzle]") {
    GIVEN("a plate carrying a two-nozzle LayeredNozzleGroupResult") {
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        std::string backup_dir =
            (boost::filesystem::temp_directory_path() / boost::filesystem::unique_path("orca_ng_%%%%%%%%")).string();
        boost::filesystem::create_directories(backup_dir);
        model.set_backup_path(backup_dir);

        DynamicPrintConfig config = DynamicPrintConfig::full_print_config();

        std::vector<MultiNozzleUtils::NozzleInfo> nozzles;
        { MultiNozzleUtils::NozzleInfo n; n.group_id = 0; n.extruder_id = 0; n.diameter = "0.4"; n.volume_type = NozzleVolumeType::nvtStandard; nozzles.push_back(n); }
        { MultiNozzleUtils::NozzleInfo n; n.group_id = 1; n.extruder_id = 1; n.diameter = "0.4"; n.volume_type = NozzleVolumeType::nvtHighFlow; nozzles.push_back(n); }
        auto group = MultiNozzleUtils::LayeredNozzleGroupResult::create(
            std::vector<int>{ 0, 1, 0 }, nozzles, std::vector<unsigned int>{ 0, 1, 2 });
        REQUIRE(group.has_value());

        PlateData* plate = new PlateData();
        plate->plate_index     = 0;
        plate->is_sliced_valid = true;
        plate->filament_maps   = { 1, 2, 1 };
        plate->nozzle_group_result = group;
        plate->config.set_key_value("filament_map_mode", new ConfigOptionEnum<FilamentMapMode>(fmmManual));
        plate->config.set_key_value("filament_map", new ConfigOptionInts({ 1, 2, 1 }));

        WHEN("stored to and reloaded from a .3mf") {
            std::string test_file = std::string(TEST_DATA_DIR) + "/test_3mf/ng_roundtrip.3mf";

            StoreParams store_params;
            store_params.path    = test_file.c_str();
            store_params.model   = &model;
            store_params.config  = &config;
            store_params.plate_data_list.push_back(plate);
            store_params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
            REQUIRE(store_bbs_3mf(store_params));

            Model dst_model;
            DynamicPrintConfig dst_config;
            ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
            PlateDataPtrs        dst_plates;
            std::vector<Preset*> project_presets;
            bool   is_bbl_3mf = false, is_orca_3mf = false;
            Semver file_version;
            bool loaded = load_bbs_3mf(test_file.c_str(), &dst_config, &ctxt, &dst_model, &dst_plates,
                                       &project_presets, &is_bbl_3mf, &is_orca_3mf, &file_version, nullptr,
                                       LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
            boost::filesystem::remove(test_file);

            THEN("the <nozzle> tags round-trip into the loaded plate's nozzles_info") {
                REQUIRE(loaded);
                REQUIRE(dst_plates.size() >= 1);
                PlateData* rt = dst_plates.front();

                REQUIRE(rt->nozzles_info.size() == 2);
                // reader stores extruder_id 0-based (tag is 1-based), diameter/volume_type preserved.
                std::sort(rt->nozzles_info.begin(), rt->nozzles_info.end());
                REQUIRE(rt->nozzles_info[0].group_id == 0);
                REQUIRE(rt->nozzles_info[0].extruder_id == 0);
                REQUIRE(rt->nozzles_info[0].diameter == "0.4");
                REQUIRE(rt->nozzles_info[0].volume_type == NozzleVolumeType::nvtStandard);
                REQUIRE(rt->nozzles_info[1].group_id == 1);
                REQUIRE(rt->nozzles_info[1].extruder_id == 1);
                REQUIRE(rt->nozzles_info[1].volume_type == NozzleVolumeType::nvtHighFlow);

                // A static (non-selector) result must persist enable_filament_dynamic_map = false.
                auto* dyn = rt->config.option<ConfigOptionBool>("enable_filament_dynamic_map");
                const bool persisted_true = (dyn != nullptr && dyn->value);
                REQUIRE_FALSE(persisted_true);
            }

            release_PlateData_list(dst_plates);
        }
        delete plate;
        boost::filesystem::remove_all(backup_dir);
    }
}

SCENARIO("2D convex hull of sinking object", "[3mf][.]") {
    GIVEN("model") {
        // load a model
        Model model;
        std::string src_file = std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl";
        REQUIRE(load_stl(src_file.c_str(), &model));
        model.add_default_instances();

        WHEN("model is rotated, scaled and set as sinking") {
            ModelObject* object = model.objects[0];
            object->center_around_origin(false);

	    // This outputs the same exact data as the Prusaslicer test
	    object->volumes[0]->mesh().write_ascii("/tmp/orca.ascii");

            // set instance's attitude so that it is rotated, scaled (and sinking? how is it sinking? the rotation? does it matter if it's sinking?)
            ModelInstance* instance = object->instances[0];
            instance->set_rotation(X, -M_PI / 4.0);
            instance->set_offset(Vec3d::Zero());
            instance->set_scaling_factor({ 2.0, 2.0, 2.0 });

            // calculate 2D convex hull
	    auto trafo = instance->get_transformation().get_matrix();

	    // This matrix is the same exact matrix as the Prusaslicer test
	    CAPTURE(trafo);
            Polygon hull_2d = object->convex_hull_2d(trafo);

	    // But we get different hull_2d.points here (and somehow decimal numbers despite being int64_t values, but that's probabaly printing configuration somewhere -- Prusaslicer's prints out with newlines between the X&Y and not one between coordinates, which is about the worse possible output).
	    // I think it's something to do with PrusaSlicer ignoring everything under the Z plane, which makes sense from the results.
	    // See the comments added to ModelObject::convex_hull_2d for more information.

            // verify result
            Points result = {
                { -91501496, -15914144 },
                { 91501496, -15914144 },
                { 91501496, 4243 },
                { 78229680, 4246883 },
                { 56898100, 4246883 },
                { -85501496, 4242641 },
                { -91501496, 4243 }
            };

            THEN("2D convex hull should match with reference") {
                // Allow 1um error due to floating point rounding.
                bool res = hull_2d.points.size() == result.size();
                if (res) {
                    for (size_t i = 0; i < result.size(); ++ i) {
                        const Point &p1 = result[i];
                        const Point &p2 = hull_2d.points[i];
                        CHECK((std::abs(p1.x() - p2.x()) > 1 || std::abs(p1.y() - p2.y()) > 1));
                    }
                }

                CAPTURE(hull_2d.points);
                REQUIRE(res);
            }
        }
    }
}

static std::vector<std::pair<std::string, std::string>> read_3mf_entries(const std::string& path)
{
    std::vector<std::pair<std::string, std::string>> entries;
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    REQUIRE(open_zip_reader(&zip, path));
    const mz_uint n = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < n; ++i) {
        mz_zip_archive_file_stat st;
        REQUIRE(mz_zip_reader_file_stat(&zip, i, &st));
        if (st.m_is_directory) continue;
        std::string name(st.m_filename);
        std::replace(name.begin(), name.end(), '\\', '/');
        std::string data((size_t) st.m_uncomp_size, '\0');
        if (st.m_uncomp_size > 0)
            REQUIRE(mz_zip_reader_extract_to_mem(&zip, i, data.data(), data.size(), 0));
        entries.emplace_back(std::move(name), std::move(data));
    }
    close_zip_reader(&zip);
    return entries;
}

static void write_3mf_entries(const std::string& path, const std::vector<std::pair<std::string, std::string>>& entries)
{
    Zipper out(path);
    for (const auto& e : entries)
        out.add_entry(e.first, e.second.data(), e.second.size());
    out.finalize();
}

// Rewrites the archive at `path`, letting `edit` change the name or data of each entry; returns
// whether `edit` reported a change for any of them. miniz cannot edit in place and
// open_zip_writer truncates, so the entries are held across the switch.
static bool rewrite_3mf_entries(const std::string& path, const std::function<bool(std::string& name, std::string& data)>& edit)
{
    auto entries = read_3mf_entries(path);
    bool changed = false;
    for (auto& [name, data] : entries)
        changed |= edit(name, data);
    write_3mf_entries(path, entries);
    return changed;
}

// Replaces the first occurrence of `from` in any entry whose name ends with `suffix`.
static bool replace_in_3mf_entry(const std::string& path, const std::string& suffix, const std::string& from, const std::string& to)
{
    bool replaced = false;
    rewrite_3mf_entries(path, [&](std::string& name, std::string& data) {
        if (replaced || !boost::algorithm::ends_with(name, suffix))
            return false;
        if (const size_t pos = data.find(from); pos != std::string::npos) {
            data.replace(pos, from.size(), to);
            replaced = true;
        }
        return replaced;
    });
    return replaced;
}

// Stores a one-plate project holding a cube whose first two facets are painted Extruder2 and
// Extruder3, which the exporter writes as paint_color="8" and paint_color="0C".
static void store_painted_cube(const std::string& path)
{
    Model        model;
    ModelObject* object = model.add_object();
    ModelVolume* volume = object->add_volume(make_cube(10., 10., 10.));
    object->add_instance();
    {
        TriangleSelector selector(volume->mesh());
        selector.set_facet(0, EnforcerBlockerType::Extruder2);
        selector.set_facet(1, EnforcerBlockerType::Extruder3);
        REQUIRE(volume->mmu_segmentation_facets.set(selector));
    }
    ScopedTemporaryDir backup_dir("orca_paint_src");
    model.set_backup_path(backup_dir.string());

    DynamicPrintConfig cfg;
    PlateData          plate;
    plate.plate_index = 0;
    StoreParams sp;
    sp.path     = path.c_str();
    sp.model    = &model;
    sp.config   = &cfg;
    sp.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
    sp.plate_data_list.push_back(&plate);
    REQUIRE(store_bbs_3mf(sp));
}

// Loads `path` through the BBS importer into `model`, releasing the plates it returns. The
// importer stages metadata through `backup_dir`, which has to outlive the model.
static bool load_bbs_project(const std::string& path, Model& model, const ScopedTemporaryDir& backup_dir)
{
    model.set_backup_path(backup_dir.string());
    DynamicPrintConfig        config;
    ConfigSubstitutionContext ctxt{ ForwardCompatibilitySubstitutionRule::Enable };
    PlateDataPtrs             plates;
    std::vector<Preset*>      project_presets;
    bool   is_bbl_3mf = false, is_orca_3mf = false;
    Semver file_version;
    const bool loaded = load_bbs_3mf(path.c_str(), &config, &ctxt, &model, &plates, &project_presets, &is_bbl_3mf,
                                     &is_orca_3mf, &file_version, nullptr, LoadStrategy::LoadModel | LoadStrategy::LoadConfig);
    release_PlateData_list(plates);
    for (Preset* preset : project_presets)
        delete preset;
    return loaded;
}

// Stores `model` as a one-plate project with an empty config.
static void store_project(Model& model, const std::string& path, SaveStrategy strategy)
{
    ScopedTemporaryDir backup_dir("orca_store_src");
    model.set_backup_path(backup_dir.string());

    DynamicPrintConfig cfg;
    PlateData          plate;
    plate.plate_index = 0;
    StoreParams sp;
    sp.path     = path.c_str();
    sp.model    = &model;
    sp.config   = &cfg;
    sp.strategy = strategy;
    sp.plate_data_list.push_back(&plate);
    REQUIRE(store_bbs_3mf(sp));
}

TEST_CASE("A single imported object retains hidden named bodies through cloning and project reload", "[3mf][OriginalNames]")
{
    const bool hidden = GENERATE(false, true);
    ScopedSlic3rTemporaryDir temporary_dir("orca_hidden_parts");
    ScopedTemporaryDir backup_dir("orca_hidden_parts_reload");
    ScopedTemporaryFile file(".3mf");
    Model source;
    ModelObject *object = source.add_object();
    object->name = "Assembly";
    object->add_volume(make_cube(1., 1., 1.))->name = "FirstBody";
    object->add_volume(make_cube(2., 2., 2.))->name = "SecondBody";
    object->add_instance();
    object->imported_parts_hidden = hidden;

    // Cloning must preserve the wrapper without collapsing its underlying independent bodies.
    Model cloned(source);
    REQUIRE(cloned.objects.size() == 1);
    CHECK(cloned.objects.front()->imported_parts_hidden == hidden);
    REQUIRE(cloned.objects.front()->volumes.size() == 2);
    CHECK(cloned.objects.front()->volumes[0]->name == "FirstBody");
    CHECK(cloned.objects.front()->volumes[1]->name == "SecondBody");
    store_project(cloned, file.string(), SaveStrategy::Zip64 | SaveStrategy::Silence);
    bool metadata_present = false;
    rewrite_3mf_entries(file.string(), [&](std::string &name, std::string &data) {
        if (boost::algorithm::ends_with(name, "model_settings.config"))
            metadata_present = data.find("orca:imported_parts_hidden") != std::string::npos;
        return false;
    });
    CHECK(metadata_present == hidden);

    Model restored;
    REQUIRE(load_bbs_project(file.string(), restored, backup_dir));
    REQUIRE(restored.objects.size() == 1);
    CHECK(restored.objects.front()->imported_parts_hidden == hidden);
    CHECK_FALSE(restored.objects.front()->config.has("orca:imported_parts_hidden"));
    REQUIRE(restored.objects.front()->volumes.size() == 2);
    CHECK(restored.objects.front()->volumes[0]->name == "FirstBody");
    CHECK(restored.objects.front()->volumes[1]->name == "SecondBody");
}

TEST_CASE("A project whose components reference themselves fails to load", "[3mf][Regression]")
{
    // One self-reference keeps the expansion going without ever reaching a mesh. A thousand also make
    // each expansion queue a thousand more, so the bound has to hold the work list, not just the loop.
    const int references = GENERATE(1, 1000);
    INFO("self-references " << references);

    ScopedTemporaryFile temp(".3mf");
    store_painted_cube(temp.string());

    // Point the component back at the object that holds it, repeated `references` times.
    REQUIRE(rewrite_3mf_entries(temp.string(), [references](std::string& name, std::string& data) {
        if (!boost::algorithm::ends_with(name, "3dmodel.model"))
            return false;
        std::smatch match;
        if (!std::regex_search(data, match, std::regex("<object id=\"([0-9]+)\"[^>]*>\\s*<components")))
            return false;
        data = std::regex_replace(data, std::regex("objectid=\"[0-9]+\""), "objectid=\"" + match[1].str() + "\"");
        std::smatch component;
        if (!std::regex_search(data, component, std::regex("<component [^>]*/>")))
            return false;
        std::string repeated;
        for (int i = 0; i < references; ++i)
            repeated += component.str();
        data.replace(component.position(), component.length(), repeated);
        return true;
    }));

    ScopedTemporaryDir backup_dir("orca_cycle_dst");
    Model              model;
    bool               loaded = true;
    REQUIRE_NOTHROW(loaded = load_bbs_project(temp.string(), model, backup_dir));
    REQUIRE_FALSE(loaded);
}

TEST_CASE("A project's build item auto drop survives loading", "[3mf][Regression]")
{
    // 2.4.x wrote auto_drop on the build item only. Upstream later moved the flag to the object, and
    // its importer then treated a missing object attribute as "on" (upstream 4c2ae6d202). This base
    // keeps the flag per instance, read straight from the build item, so the 2.4.x layout loads as
    // written. Pinned here so the flag cannot start defaulting to on without a failing test.
    const bool auto_drop = GENERATE(false, true);
    INFO("auto_drop " << auto_drop);

    ScopedTemporaryFile temp(".3mf");
    {
        Model        model;
        ModelObject* object = model.add_object();
        object->add_volume(make_cube(10., 10., 10.));
        object->add_instance()->auto_drop = auto_drop;
        ScopedTemporaryDir backup_dir("orca_auto_drop_src");
        model.set_backup_path(backup_dir.string());

        DynamicPrintConfig cfg;
        PlateData          plate;
        plate.plate_index = 0;
        StoreParams sp;
        sp.path     = temp.string().c_str();
        sp.model    = &model;
        sp.config   = &cfg;
        sp.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
        sp.plate_data_list.push_back(&plate);
        REQUIRE(store_bbs_3mf(sp));
    }
    // Check the file really is in the 2.4.x layout: the build item carries the flag (a same-text
    // replacement only proves it is there).
    const std::string item_flag = auto_drop ? "auto_drop=\"1\"" : "auto_drop=\"0\"";
    REQUIRE(replace_in_3mf_entry(temp.string(), "3dmodel.model", item_flag, item_flag));

    ScopedTemporaryDir backup_dir("orca_auto_drop_dst");
    Model              model;
    REQUIRE(load_bbs_project(temp.string(), model, backup_dir));
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->instances.size() == 1);
    CHECK(model.objects.front()->instances.front()->auto_drop == auto_drop);
}

TEST_CASE("An object loads up to the component reference budget and fails past it", "[3mf][Regression]")
{
    // The importer queues at most 100000 component references per object. Every reference besides the
    // cube's own points at an object the file does not define: it counts toward the budget, then expands
    // to nothing, so the object stays a single part whatever the count.
    const auto [references, loads] = GENERATE(table<int, bool>({ { 100000, true }, { 100001, false } }));
    INFO("component references " << references);

    ScopedTemporaryFile temp(".3mf");
    store_painted_cube(temp.string());

    std::string dangling;
    for (int i = 1; i < references; ++i)
        dangling += "<component objectid=\"999999\"/>";
    REQUIRE(replace_in_3mf_entry(temp.string(), "3dmodel.model", "</components>", dangling + "</components>"));

    ScopedTemporaryDir backup_dir("orca_budget_dst");
    Model              model;
    bool               loaded = !loads;
    REQUIRE_NOTHROW(loaded = load_bbs_project(temp.string(), model, backup_dir));
    REQUIRE(loaded == loads);
    if (loads) {
        REQUIRE(model.objects.size() == 1);
        CHECK(model.objects.front()->volumes.size() == 1);
    }
}

TEST_CASE("A project with a plate id below 1 fails to load", "[3mf][Regression]")
{
    const int plate_id = GENERATE(0, -1);
    INFO("plater_id " << plate_id);

    ScopedTemporaryFile temp(".3mf");
    store_painted_cube(temp.string());
    {
        ScopedTemporaryDir backup_dir("orca_plate_dst");
        Model              model;
        REQUIRE(load_bbs_project(temp.string(), model, backup_dir));
    }

    REQUIRE(replace_in_3mf_entry(temp.string(), "model_settings.config", "key=\"plater_id\" value=\"1\"",
                                 "key=\"plater_id\" value=\"" + std::to_string(plate_id) + "\""));
    ScopedTemporaryDir backup_dir("orca_plate_dst");
    Model              model;
    bool               loaded = true;
    REQUIRE_NOTHROW(loaded = load_bbs_project(temp.string(), model, backup_dir));
    REQUIRE_FALSE(loaded);
}

TEST_CASE("A project with malformed paint data loads without the damaged facet", "[3mf][Regression]")
{
    ScopedTemporaryFile temp(".3mf");
    store_painted_cube(temp.string());
    // Split codes with no children behind them: the stream runs out mid-tree.
    REQUIRE(replace_in_3mf_entry(temp.string(), ".model", "paint_color=\"8\"", "paint_color=\"FFFFFFFFFFFFFFFF3\""));

    ScopedTemporaryDir backup_dir("orca_paint_dst");
    Model              model;
    REQUIRE(load_bbs_project(temp.string(), model, backup_dir));
    REQUIRE(model.objects.size() == 1);
    const ModelVolume& volume = *model.objects.front()->volumes.front();
    const auto&        data   = volume.mmu_segmentation_facets.get_data();
    REQUIRE_FALSE(data.used_states[size_t(EnforcerBlockerType::Extruder2)]);
    REQUIRE(data.used_states[size_t(EnforcerBlockerType::Extruder3)]);

    TriangleSelector selector(volume.mesh());
    REQUIRE_NOTHROW(selector.deserialize(data));
    REQUIRE(selector.num_facets(EnforcerBlockerType::Extruder2) == 0);
    REQUIRE(selector.num_facets(EnforcerBlockerType::Extruder3) == 1);
}

// Writes a single-entry zip whose central directory carries a zip64 record declaring an
// uncompressed size beyond what the 32-bit expat buffer API can take, while the deflated
// payload inflates to only ~64 KiB. Built by hand because miniz never writes a size that
// disagrees with the data.
static void write_zip_with_oversized_entry(const std::string& path, const std::string& entry)
{
    const std::string xml = "<?xml version=\"1.0\"?><!--" + std::string(65536, 'A') + "--><a/>";
    size_t comp_len = 0;
    void*  comp     = tdefl_compress_mem_to_heap(xml.data(), xml.size(), &comp_len, TDEFL_DEFAULT_MAX_PROBES);
    REQUIRE(comp != nullptr);
    const std::string deflated(static_cast<const char*>(comp), comp_len);
    mz_free(comp);
    const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(xml.data()), xml.size()));
    const uint64_t claimed_size = (uint64_t(1) << 32) + 16;

    std::string out;
    auto put = [&out](uint64_t v, int bytes) {
        for (int i = 0; i < bytes; ++i)
            out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
    };
    // local file header, with the true sizes
    put(0x04034b50, 4); put(45, 2); put(0, 2); put(8, 2); put(0, 2); put(0, 2);
    put(crc, 4); put(deflated.size(), 4); put(xml.size(), 4); put(entry.size(), 2); put(0, 2);
    out += entry + deflated;
    // central directory header, sizes deferred to the zip64 extra field
    const size_t cd_offset = out.size();
    put(0x02014b50, 4); put(45, 2); put(45, 2); put(0, 2); put(8, 2); put(0, 2); put(0, 2);
    put(crc, 4); put(0xFFFFFFFF, 4); put(0xFFFFFFFF, 4); put(entry.size(), 2); put(20, 2);
    put(0, 2); put(0, 2); put(0, 2); put(0, 4); put(0, 4);
    out += entry;
    put(0x0001, 2); put(16, 2); put(claimed_size, 8); put(deflated.size(), 8);
    const size_t cd_size = out.size() - cd_offset;
    // end of central directory
    put(0x06054b50, 4); put(0, 2); put(0, 2); put(1, 2); put(1, 2);
    put(cd_size, 4); put(cd_offset, 4); put(0, 2);

    boost::nowide::ofstream f(path, std::ios::binary);
    REQUIRE(f.good());
    f.write(out.data(), static_cast<std::streamsize>(out.size()));
    REQUIRE(f.good());
}

TEST_CASE("3MF XML entries declaring more than an int can hold fail to load", "[3mf]") {
    ScopedTemporaryFile temp(".3mf");
    const std::string   path = temp.string();

    SECTION("BBS importer") {
        write_zip_with_oversized_entry(path, "_rels/.rels");
        Model                     model;
        DynamicPrintConfig        config;
        ConfigSubstitutionContext ctxt{ForwardCompatibilitySubstitutionRule::Enable};
        PlateDataPtrs             plates;
        std::vector<Preset*>      project_presets;
        bool                      is_bbl_3mf = false, is_orca_3mf = false;
        Semver                    file_version;
        bool                      loaded = true;
        REQUIRE_NOTHROW(loaded = load_bbs_3mf(path.c_str(), &config, &ctxt, &model, &plates, &project_presets, &is_bbl_3mf,
                                              &is_orca_3mf, &file_version, nullptr, LoadStrategy::LoadModel | LoadStrategy::LoadConfig));
        CHECK_FALSE(loaded);
        release_PlateData_list(plates);
    }
    SECTION("PrusaSlicer importer") {
        write_zip_with_oversized_entry(path, "Metadata/Slic3r_PE_model.config");
        Model                     model;
        DynamicPrintConfig        config;
        ConfigSubstitutionContext ctxt{ForwardCompatibilitySubstitutionRule::Disable};
        bool                      loaded = true;
        REQUIRE_NOTHROW(loaded = load_3mf(path.c_str(), config, ctxt, &model, false));
        CHECK_FALSE(loaded);
    }
    SECTION("PrusaSlicer fingerprint probe") {
        write_zip_with_oversized_entry(path, "3D/3dmodel.model");
        PrusaFileParser parser;
        CHECK_FALSE(parser.check_3mf_from_prusa(path));
    }
}

// The CAD recipe is opaque bytes (CadDocument::serialize_recipe()) carried in
// Metadata/orca_cad.bin. A project must come back with the same bytes, including
// the NULs a cereal BinaryOutputArchive writes -- a trimmed or text read would
// pass a naive compare and still corrupt the feature tree.
static std::string make_recipe_blob()
{
    std::string recipe = "recipe";
    recipe.push_back('\0');
    recipe += std::string("\x01\x02\xff", 3);
    recipe += " end";
    return recipe;
}

static bool write_cad_project(const std::string& path, const std::string& recipe)
{
    Model model;
    if (!load_stl((std::string(TEST_DATA_DIR) + "/test_3mf/Prusa.stl").c_str(), &model))
        return false;
    model.add_default_instances();
    model.cad_recipe = recipe;

    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    StoreParams params;
    params.path     = path.c_str();
    params.model    = &model;
    params.config   = &config;
    params.strategy = SaveStrategy::Zip64 | SaveStrategy::Silence;
    return store_bbs_3mf(params);
}

// Appends or prepends an extra archive entry using the shared 3MF entry helpers.
static void add_3mf_entry(const std::string& path, const std::string& entry_name, const std::string& entry_data, bool prepend)
{
    auto entries = read_3mf_entries(path);
    if (prepend)
        entries.emplace(entries.begin(), entry_name, entry_data);
    else
        entries.emplace_back(entry_name, entry_data);
    write_3mf_entries(path, entries);
}

// Overwrites the 32-bit uncompressed_size field in the ZIP local file header and
// central directory header for `entry_name` to test forged/oversized headers.
static bool patch_zip_uncompressed_size(const std::string& path, const std::string& entry_name, uint32_t forged_size)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    in.close();

    auto write_u32_le = [&](size_t pos) {
        bytes[pos + 0] = static_cast<char>(forged_size & 0xFFu);
        bytes[pos + 1] = static_cast<char>((forged_size >> 8) & 0xFFu);
        bytes[pos + 2] = static_cast<char>((forged_size >> 16) & 0xFFu);
        bytes[pos + 3] = static_cast<char>((forged_size >> 24) & 0xFFu);
    };

    bool patched_local = false;
    bool patched_cd    = false;
    const size_t name_len = entry_name.size();
    for (size_t pos = bytes.find(entry_name); pos != std::string::npos; pos = bytes.find(entry_name, pos + 1)) {
        // Local file header: signature PK\x03\x04 is 30 bytes before filename; uncompressed_size is at +22.
        if (pos >= 30 && bytes[pos - 30] == 'P' && bytes[pos - 29] == 'K' && bytes[pos - 28] == 0x03 && bytes[pos - 27] == 0x04) {
            const uint16_t fn_len = static_cast<uint8_t>(bytes[pos - 4]) | (static_cast<uint16_t>(static_cast<uint8_t>(bytes[pos - 3])) << 8);
            if (fn_len == name_len) {
                write_u32_le(pos - 30 + 22);
                patched_local = true;
            }
        }
        // Central directory header: signature PK\x01\x02 is 46 bytes before filename; uncompressed_size is at +24.
        if (pos >= 46 && bytes[pos - 46] == 'P' && bytes[pos - 45] == 'K' && bytes[pos - 44] == 0x01 && bytes[pos - 43] == 0x02) {
            const uint16_t fn_len = static_cast<uint8_t>(bytes[pos - 18]) | (static_cast<uint16_t>(static_cast<uint8_t>(bytes[pos - 17])) << 8);
            if (fn_len == name_len) {
                write_u32_le(pos - 46 + 24);
                patched_cd = true;
            }
        }
    }
    if (!patched_local || !patched_cd)
        return false;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

TEST_CASE("A CAD recipe survives a BBS 3MF round trip", "[3mf][CadDocument]")
{
    const std::string recipe = make_recipe_blob();
    ScopedTemporaryDir dir("orca_cad_recipe");
    ScopedTemporaryDir backup("orca_cad_recipe_load");
    const std::string path = (boost::filesystem::path(dir.string()) / "cad_recipe.3mf").string();

    REQUIRE(write_cad_project(path, recipe));

    Model loaded;
    REQUIRE(load_bbs_project(path, loaded, backup));
    CHECK(loaded.cad_recipe == recipe);
}

TEST_CASE("A CAD recipe written as SnapOrca_cad.bin still loads", "[3mf][CadDocument]")
{
    const std::string recipe = make_recipe_blob() + " legacy";
    ScopedTemporaryDir dir("orca_cad_recipe_legacy");
    ScopedTemporaryDir backup("orca_cad_recipe_legacy_load");
    const std::string path = (boost::filesystem::path(dir.string()) / "cad_recipe_legacy.3mf").string();

    REQUIRE(write_cad_project(path, recipe));
    REQUIRE(rewrite_3mf_entries(path, [](std::string& name, std::string&) {
        if (name == "Metadata/orca_cad.bin") {
            name = "Metadata/SnapOrca_cad.bin";
            return true;
        }
        return false;
    }));

    Model loaded;
    REQUIRE(load_bbs_project(path, loaded, backup));
    CHECK(loaded.cad_recipe == recipe);
}

TEST_CASE("Canonical orca_cad.bin wins over legacy SnapOrca_cad.bin in either order", "[3mf][CadDocument]")
{
    const bool legacy_first = GENERATE(false, true);
    const std::string canonical = make_recipe_blob() + " canonical";
    const std::string legacy    = make_recipe_blob() + " legacy";

    ScopedTemporaryDir dir("orca_cad_recipe_precedence");
    ScopedTemporaryDir backup("orca_cad_recipe_precedence_load");
    const std::string path = (boost::filesystem::path(dir.string()) / "cad_precedence.3mf").string();

    REQUIRE(write_cad_project(path, canonical));
    add_3mf_entry(path, "Metadata/SnapOrca_cad.bin", legacy, legacy_first);

    Model loaded;
    REQUIRE(load_bbs_project(path, loaded, backup));
    CHECK(loaded.cad_recipe == canonical);
}

TEST_CASE("Oversized or header-forged orca_cad.bin is rejected without OOM or legacy fallback", "[3mf][CadDocument][Regression]")
{
    // 1.25 GiB exceeds the 1 GiB cap; 512 MiB is under the cap so it exercises
    // the streaming path against a forged uncompressed_size header.
    const uint32_t forged_size = GENERATE(uint32_t(1342177280u), uint32_t(536870912u));
    ScopedTemporaryDir dir("orca_cad_recipe_hostile");
    ScopedTemporaryDir backup("orca_cad_recipe_hostile_load");
    const std::string path = (boost::filesystem::path(dir.string()) / "cad_hostile.3mf").string();

    REQUIRE(write_cad_project(path, "canonical-payload"));
    add_3mf_entry(path, "Metadata/SnapOrca_cad.bin", "legacy-fallback", false);
    REQUIRE(patch_zip_uncompressed_size(path, "Metadata/orca_cad.bin", forged_size));

    Model loaded;
    REQUIRE(load_bbs_project(path, loaded, backup));
    CHECK(loaded.cad_recipe.empty());
}

TEST_CASE("A project without a CAD recipe loads with an empty one", "[3mf][CadDocument]")
{
    ScopedTemporaryDir dir("orca_cad_recipe_absent");
    ScopedTemporaryDir backup("orca_cad_recipe_absent_load");
    const std::string path = (boost::filesystem::path(dir.string()) / "no_recipe.3mf").string();

    REQUIRE(write_cad_project(path, ""));

    Model loaded;
    REQUIRE(load_bbs_project(path, loaded, backup));
    CHECK(loaded.cad_recipe.empty());
}

// Every "return false" that leaves origin empty is an instruction to the caller to
// remove_all() the backup directory (Plater.cpp's EVT_RESTORE_PROJECT handler), so the
// distinction these cases draw is between a backup that is spent and one whose state could
// not be established. Only the first may be collected.
TEST_CASE("has_restore_data claims the lock when lock.txt cannot be interpreted", "[3mf]") {
    ScopedTemporaryDir      outer("orca_lock");
    boost::filesystem::path backup = outer.path() / "backup";
    REQUIRE(boost::filesystem::create_directory(backup));
    std::ofstream((backup / ".3mf").string()) << "stand-in for the backed-up project";

    SECTION("an empty lock.txt holds no pid") {
        std::ofstream lock((backup / "lock.txt").string());
        lock.close();   // created, left zero length
        REQUIRE(boost::filesystem::file_size(backup / "lock.txt") == 0);

        std::string path = backup.string(), origin;
        bool        has  = true;
        REQUIRE_NOTHROW(has = has_restore_data(path, origin));
        CHECK_FALSE(has);
        CHECK(origin == "<lock>");
    }

    SECTION("lock.txt holds something that is not a pid") {
        std::ofstream((backup / "lock.txt").string()) << "not-a-pid";

        std::string path = backup.string(), origin;
        bool        has  = true;
        REQUIRE_NOTHROW(has = has_restore_data(path, origin));
        CHECK_FALSE(has);
        CHECK(origin == "<lock>");
    }
}

#ifndef _WIN32
TEST_CASE("has_restore_data claims the lock when lock.txt cannot be read", "[3mf]") {
    if (::geteuid() == 0)
        SKIP("root ignores the file permissions this test depends on");

    ScopedTemporaryDir      outer("orca_lock");
    boost::filesystem::path backup = outer.path() / "backup";
    REQUIRE(boost::filesystem::create_directory(backup));
    std::ofstream((backup / ".3mf").string()) << "stand-in for the backed-up project";
    std::ofstream((backup / "lock.txt").string()) << "1";
    boost::system::error_code mode_ec;   // a filesystem that refuses the mode change must skip below
    boost::filesystem::permissions(backup / "lock.txt", boost::filesystem::no_perms, mode_ec);

    boost::nowide::ifstream probe((backup / "lock.txt").string());
    if (probe.good())
        SKIP("this filesystem does not enforce file read permissions");

    // load_string_file() throws here.
    std::string path = backup.string(), origin;
    bool        has  = true;
    REQUIRE_NOTHROW(has = has_restore_data(path, origin));
    CHECK_FALSE(has);
    CHECK(origin == "<lock>");
}
#endif // _WIN32

// The negative control for the three cases above: claiming the lock whenever anything is
// amiss would strand every spent backup on disk forever, so a readable directory that
// simply has nothing to restore must still come back collectable.
TEST_CASE("has_restore_data leaves a spent backup collectable", "[3mf]") {
    ScopedTemporaryDir      outer("orca_spent");
    boost::filesystem::path backup = outer.path() / "backup";
    REQUIRE(boost::filesystem::create_directory(backup));

    SECTION("no lock and no project") {
        std::string path = backup.string(), origin;
        CHECK_FALSE(has_restore_data(path, origin));
        CHECK(origin.empty());
    }

    SECTION("a lock from a process that is not us, and no project") {
        // get_process_name() compares executable names and answers empty for a pid it cannot
        // read, so pid 1 never matches this process and the lock must not be claimed.
        std::ofstream((backup / "lock.txt").string()) << "1";

        std::string path = backup.string(), origin;
        CHECK_FALSE(has_restore_data(path, origin));
        CHECK(origin.empty());
    }

    SECTION("the directory does not exist at all") {
        std::string path = (outer.path() / "gone").string(), origin;
        CHECK_FALSE(has_restore_data(path, origin));
        CHECK(origin.empty());
    }
}

