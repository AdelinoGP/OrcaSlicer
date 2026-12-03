// STEP import against the OCCT 8.0.1 build (UpstreamSyncMap ticket 19).
//
// The bump from 7.6.0 to 8.0.1 is invisible until a file goes through OCCT's
// tessellator, and two of the fixes travelling with it (#16290 chamfers, #17720
// the cone seam pcurve) change exactly that. These cases import a chamfered
// plate and a truncated cone and assert the meshes are closed, because a seam
// pcurve chosen wrongly shows up as a hole, not as a missing triangle count.
#include <catch2/catch_all.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/Model.hpp"
#include "libslic3r/Format/STEP.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include <boost/nowide/fstream.hpp>
#include <array>
#include <cmath>
#include <iterator>
#include <BRep_Builder.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <STEPControl_Reader.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDataStd_Name.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Document.hxx>
#include <TopoDS_Compound.hxx>
#include <TopLoc_Location.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include "libslic3r/Format/ProjectStrategy.hpp"
#include "test_utils.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinRel;

namespace {

// The GUI asks the user for these through StepMeshDialog; headless, take the
// dialog defaults the app ships with.
Model import_step(const char *fixture)
{
    auto mesh_fn = [](Slic3r::Step &, double &linear, double &angle, bool &split) -> int {
        linear = 0.003;
        angle  = 0.5;
        split  = false;
        return 1;
    };
    return Model::read_from_step(std::string(TEST_DATA_DIR) + "/" + fixture,
                                 LoadStrategy::AddDefaultInstances | LoadStrategy::LoadModel,
                                 nullptr, nullptr, mesh_fn, 0.003, 0.5, false);
}

TriangleMesh only_mesh(Model &model)
{
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 1);
    return model.objects.front()->volumes.front()->mesh();
}

} // namespace

TEST_CASE("A chamfered STEP plate imports as a closed solid", "[Step]")
{
    Model               model = import_step("chamfered_plate.step");
    TriangleMesh       mesh   = only_mesh(model);

    REQUIRE_FALSE(mesh.empty());
    // A chamfer that OCCT 8.0.1 tessellates wrongly leaves the chamfer faces
    // stitched to nothing; that is an open edge, and a non-zero volume below.
    CHECK(its_num_open_edges(mesh.its) == 0);

    const BoundingBoxf3 bbox = mesh.bounding_box();
    REQUIRE_THAT(bbox.size().x(), WithinRel(30.0, 0.01));
    REQUIRE_THAT(bbox.size().y(), WithinRel(20.0, 0.01));
    REQUIRE_THAT(bbox.size().z(), WithinRel(8.0, 0.01));
    // 30 x 20 x 8 box (4,800 mm^3) with chamfered edges (4,773.33 mm^3).
    // Tolerance (0.2%, ~9.5 mm^3) is tight enough that an unchamfered 4,800 mm^3 box fails.
    CHECK_THAT(mesh.volume(), WithinRel(4773.33, 0.002));
}

TEST_CASE("A truncated cone STEP imports as a closed solid through its seam", "[Step]")
{
    Model               model = import_step("cone.step");
    TriangleMesh       mesh   = only_mesh(model);

    REQUIRE_FALSE(mesh.empty());
    // Before #17720 the seam pcurve could be picked from the wrong side of the
    // cone, and the seam edge ended up with no neighbour.
    CHECK(its_num_open_edges(mesh.its) == 0);

    const BoundingBoxf3 bbox = mesh.bounding_box();
    REQUIRE_THAT(bbox.size().x(), WithinRel(24.0, 0.01));
    REQUIRE_THAT(bbox.size().y(), WithinRel(24.0, 0.01));
    REQUIRE_THAT(bbox.size().z(), WithinRel(18.0, 0.01));
    // Truncated cone, R = 12, r = 5, h = 18: pi*h/3 * (R^2 + Rr + r^2).
    CHECK_THAT(mesh.volume(), WithinRel(4316.4, 0.02));
}

// Three tetrahedra share one product, while each BREP carries its own independent name.
TEST_CASE("Original STEP body names stay attached to their own compound geometry", "[Step][OriginalNames]")
{
    const bool keep_names = GENERATE(false, true);
    const std::string path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_compound_bodies.step";
    LoadStrategy strategy = LoadStrategy::LoadModel | LoadStrategy::AddDefaultInstances;
    if (keep_names)
        strategy = strategy | LoadStrategy::KeepOriginalNames;

    Model model = Model::read_from_step(path, strategy, nullptr, nullptr, nullptr, 0.003, 0.5, true);
    REQUIRE(model.objects.size() == 1);
    const ModelObject *object = model.objects.front();
    REQUIRE(object->volumes.size() == 3);
    REQUIRE(object->instances.size() == 1);

    const std::array<std::string, 3> names = {"Part10", "Part2", "\xD0\xA2\xD0\xB5\xD0\xBB\xD0\xBE & shell"};
    for (size_t i = 0; i < names.size(); ++i) {
        CAPTURE(i, keep_names);
        const ModelVolume *volume = object->volumes[i];
        CHECK(volume->name == (keep_names ? names[i] : "Body collection-SOLID-" + std::to_string(i + 1)));
        const BoundingBoxf3 bounds = volume->mesh().transformed_bounding_box(volume->get_matrix());
        // Distinct X positions verify identity, rather than only comparing the list of names.
        CHECK_THAT(bounds.min.x(), Catch::Matchers::WithinAbs(25.0 * i, 1e-5));
        CHECK_THAT(bounds.max.x(), Catch::Matchers::WithinAbs(25.0 * i + 10.0, 1e-5));
        CHECK_THAT(bounds.size().y(), Catch::Matchers::WithinAbs(10.0, 1e-5));
        CHECK_THAT(bounds.size().z(), Catch::Matchers::WithinAbs(10.0, 1e-5));
        CHECK(volume->mesh().facets_count() == 4);
    }
}

TEST_CASE("A STEP body name takes precedence over its enclosing product name only when requested", "[Step][OriginalNames]")
{
    const bool keep_names = GENERATE(false, true);
    const bool split = GENERATE(false, true);
    CAPTURE(keep_names, split);
    LoadStrategy strategy = LoadStrategy::LoadModel;
    if (keep_names)
        strategy = strategy | LoadStrategy::KeepOriginalNames;

    const std::string path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_single_body.step";
    Model model = Model::read_from_step(path, strategy, nullptr, nullptr, nullptr, 0.003, 0.5, split);
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 1);
    CHECK(model.objects.front()->volumes.front()->name == (keep_names ? "Body name" : "Body collection"));
    CHECK(model.objects.front()->volumes.front()->mesh().facets_count() == 4);
    // A single part is not listed, so the object carries the body name; otherwise the file name stays.
    CHECK(model.objects.front()->name == (keep_names ? std::string("Body name") : std::string("named_single_body.step")));
}

TEST_CASE("The STEP import dialog can change original names after loading the CAD document", "[Step][OriginalNames]")
{
    const bool initial_keep = GENERATE(false, true);
    LoadStrategy strategy = LoadStrategy::LoadModel | LoadStrategy::AssembleParts;
    if (initial_keep)
        strategy = strategy | LoadStrategy::KeepOriginalNames;
    const std::string path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_single_body.step";
    auto callback = [initial_keep](Step& step, double&, double&, bool&) {
        CHECK(step.keep_original_names() == initial_keep);
        step.set_keep_original_names(!initial_keep);
        return 1;
    };
    Model model = Model::read_from_step(path, strategy, nullptr, nullptr, callback, 0.003, 0.5, true);
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 1);
    CHECK(model.objects.front()->volumes.front()->name == (initial_keep ? "Body collection" : "Body name"));
}

TEST_CASE("STEP geometry import honours Split compound like the legacy import", "[Step][OriginalNames]")
{
    const bool split = GENERATE(false, true);
    CAPTURE(split);
    const std::string path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_compound_bodies.step";
    Model model = Model::read_from_step(path, LoadStrategy::LoadModel | LoadStrategy::AssembleParts,
                                       nullptr, nullptr, nullptr, 0.003, 0.5, split);
    REQUIRE(model.objects.size() == 1);
    if (split) {
        REQUIRE(model.objects.front()->volumes.size() == 3);
        CHECK(model.objects.front()->volumes[0]->name == "Body collection-SOLID-1");
        CHECK(model.objects.front()->volumes[1]->name == "Body collection-SOLID-2");
    } else {
        // An unsplit compound stays one part, as before this feature.
        REQUIRE(model.objects.front()->volumes.size() == 1);
        CHECK(model.objects.front()->volumes.front()->name == "Body collection");
    }
}

TEST_CASE("One body beside helper geometry keeps its name without Split compound", "[Step][OriginalNames]")
{
    const std::string source_path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_single_body.step";
    boost::nowide::ifstream input(source_path, std::ios::binary);
    REQUIRE(input.good());
    std::string data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    // A curve set next to the body makes OCCT return a compound that holds a single solid.
    const std::string representation = "#20=FACETED_BREP_SHAPE_REPRESENTATION('',(#21,#22),#17);";
    const size_t representation_pos = data.find(representation);
    REQUIRE(representation_pos != std::string::npos);
    data.replace(representation_pos, representation.size(),
                 "#20=SHAPE_REPRESENTATION('',(#21,#22,#24),#17);\n#24=GEOMETRIC_CURVE_SET('',(#25));\n#25=POLYLINE('',(#30,#31));");
    ScopedTemporaryFile file(".step");
    {
        boost::nowide::ofstream output(file.string(), std::ios::binary);
        REQUIRE(output.good());
        output << data;
    }
    // Prove the fixture reaches the compound branch rather than the plain solid one.
    STEPControl_Reader reader;
    REQUIRE(reader.ReadFile(file.string().c_str()) == IFSelect_RetDone);
    REQUIRE(reader.TransferRoots() > 0);
    REQUIRE(reader.OneShape().ShapeType() == TopAbs_COMPOUND);

    Step step(file.string());
    REQUIRE(step.load(true) == Step::Step_Status::LOAD_SUCCESS);
    CHECK_FALSE(step.has_multi_body_compound());

    Model model = Model::read_from_step(file.string(), LoadStrategy::LoadModel | LoadStrategy::KeepOriginalNames,
                                       nullptr, nullptr, nullptr, 0.003, 0.5, false);
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 1);
    CHECK(model.objects.front()->volumes.front()->name == "Body name");
    CHECK(model.objects.front()->name == "Body name");
    CHECK(model.objects.front()->volumes.front()->mesh().facets_count() == 4);
}

TEST_CASE("A loaded STEP document reports its body labels and multi-body compounds", "[Step][OriginalNames]")
{
    const bool compound = GENERATE(false, true);
    CAPTURE(compound);
    const std::string path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR +
        (compound ? "named_compound_bodies.step" : "named_single_body.step");
    Step step(path);
    REQUIRE(step.load(true) == Step::Step_Status::LOAD_SUCCESS);
    CHECK(step.has_original_names());
    // Only a compound of several bodies needs Split compound for its names.
    CHECK(step.has_multi_body_compound() == compound);
}

TEST_CASE("Empty STEP body names retain the product fallback and raw Unicode names survive", "[Step][OriginalNames]")
{
    const std::string body_name = GENERATE(std::string(), std::string("\xD0\xA2\xD0\xB5\xD0\xBB\xD0\xBE"));
    const std::string source_path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_single_body.step";
    boost::nowide::ifstream input(source_path, std::ios::binary);
    REQUIRE(input.good());
    std::string data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    const size_t name_pos = data.find("'Body name'");
    REQUIRE(name_pos != std::string::npos);
    // Change only the body metadata; the product label and geometry remain independent controls.
    data.replace(name_pos, std::string("'Body name'").size(), "'" + body_name + "'");
    ScopedTemporaryFile file(".STEP");
    {
        boost::nowide::ofstream output(file.string(), std::ios::binary);
        REQUIRE(output.good());
        output << data;
    }
    Model model = Model::read_from_step(file.string(), LoadStrategy::LoadModel | LoadStrategy::KeepOriginalNames,
                                       nullptr, nullptr, nullptr, 0.003, 0.5, true);
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 1);
    CHECK(model.objects.front()->volumes.front()->name == (body_name.empty() ? "Body collection" : body_name));
}

TEST_CASE("Equal STEP body names remain equal without losing their individual geometry", "[Step][OriginalNames]")
{
    const std::string source_path = std::string(TEST_DATA_DIR) + PATH_SEPARATOR "named_compound_bodies.step";
    boost::nowide::ifstream input(source_path, std::ios::binary);
    REQUIRE(input.good());
    std::string data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    const size_t name_pos = data.find("'Part2'");
    REQUIRE(name_pos != std::string::npos);
    // Duplicate only the label, so matching by name would assign the wrong geometry to a sibling.
    data.replace(name_pos, std::string("'Part2'").size(), "'Part10'");
    ScopedTemporaryFile file(".stp");
    {
        boost::nowide::ofstream output(file.string(), std::ios::binary);
        REQUIRE(output.good());
        output << data;
    }
    Model model = Model::read_from_step(file.string(), LoadStrategy::LoadModel | LoadStrategy::KeepOriginalNames,
                                       nullptr, nullptr, nullptr, 0.003, 0.5, true);
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 3);
    for (size_t i = 0; i < 2; ++i) {
        const ModelVolume *volume = model.objects.front()->volumes[i];
        CHECK(volume->name == "Part10");
        CHECK_THAT(volume->mesh().transformed_bounding_box(volume->get_matrix()).min.x(),
                   Catch::Matchers::WithinAbs(25.0 * i, 1e-5));
    }
}

TEST_CASE("Repeated STEP assembly prototypes keep each instance placement", "[Step][OriginalNames]")
{
    ScopedTemporaryFile file(".step");
    Handle(TDocStd_Document) document;
    const auto application = XCAFApp_Application::GetApplication();
    application->NewDocument(TCollection_ExtendedString("BinXCAF"), document);
    const auto shape_tool = XCAFDoc_DocumentTool::ShapeTool(document->Main());
    const TDF_Label prototype = shape_tool->AddShape(BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape(), false);
    TDataStd_Name::Set(prototype, "Repeated prototype");

    TopoDS_Compound compound;
    BRep_Builder builder;
    builder.MakeCompound(compound);
    const TDF_Label assembly = shape_tool->AddShape(compound, true);
    TDataStd_Name::Set(assembly, "Assembly");
    gp_Trsf first_location;
    first_location.SetTranslation(gp_Vec(25.0, 0.0, 5.0));
    shape_tool->AddComponent(assembly, prototype, TopLoc_Location(first_location));
    gp_Trsf second_location;
    second_location.SetRotation(gp_Ax1(gp_Pnt(0.0, 0.0, 0.0), gp_Dir(0.0, 0.0, 1.0)), 0.5 * std::acos(-1.0));
    second_location.SetTranslationPart(gp_Vec(100.0, 40.0, 0.0));
    shape_tool->AddComponent(assembly, prototype, TopLoc_Location(second_location));
    shape_tool->UpdateAssemblies();

    STEPCAFControl_Writer writer;
    REQUIRE(writer.Transfer(document));
    REQUIRE(writer.Write(file.string().c_str()) == IFSelect_RetDone);
    application->Close(document);

    Model model = Model::read_from_step(file.string(), LoadStrategy::LoadModel | LoadStrategy::KeepOriginalNames,
                                       nullptr, nullptr, nullptr, 0.003, 0.5, true);
    REQUIRE(model.objects.size() == 1);
    REQUIRE(model.objects.front()->volumes.size() == 2);
    // Both volumes use the shared prototype name; their independent transforms must not be merged.
    for (const ModelVolume *volume : model.objects.front()->volumes)
        CHECK(volume->name == "Repeated prototype");
    const auto first = model.objects.front()->volumes[0];
    const auto second = model.objects.front()->volumes[1];
    const auto first_bounds = first->mesh().transformed_bounding_box(first->get_matrix());
    const auto second_bounds = second->mesh().transformed_bounding_box(second->get_matrix());
    CHECK_THAT(first_bounds.min.x(), Catch::Matchers::WithinAbs(25.0, 1e-5));
    CHECK_THAT(first_bounds.min.z(), Catch::Matchers::WithinAbs(5.0, 1e-5));
    CHECK_THAT(first_bounds.size().x(), Catch::Matchers::WithinAbs(10.0, 1e-5));
    CHECK_THAT(second_bounds.min.x(), Catch::Matchers::WithinAbs(80.0, 1e-5));
    CHECK_THAT(second_bounds.min.y(), Catch::Matchers::WithinAbs(40.0, 1e-5));
    CHECK_THAT(second_bounds.size().x(), Catch::Matchers::WithinAbs(20.0, 1e-5));
    CHECK_THAT(second_bounds.size().y(), Catch::Matchers::WithinAbs(10.0, 1e-5));
}
