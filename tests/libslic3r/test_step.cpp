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
