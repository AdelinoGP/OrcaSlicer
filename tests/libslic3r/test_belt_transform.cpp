// UpstreamSyncMap ticket 10: the GUI-side belt back-transform the G-code preview
// uses to map pnp's machine-frame G-code onto the plate.
//
// Expected values come from the physical belt model, not from inverting the code
// under test: a bed point (x, y, z) - belt surface at z = 0, Y along the belt -
// is printed at machine X = bed_max_x - x (rev_x), machine Y = z / sin(a) (up the
// tilted gantry) and machine Z = y + z * cot(a) (along the belt), the same frame
// pnp's slicer-ir/src/belt.rs emits. 30 degrees is used so a swapped sin/cos
// cannot hide behind the 45-degree symmetry.

#include <catch2/catch_all.hpp>

#include "libslic3r/BeltTransform.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <cmath>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

PrintConfig belt_config(double angle_deg)
{
    PrintConfig cfg;
    cfg.belt_printer.value              = true;
    cfg.belt_slice_rotation.value       = BeltRotationAxis::X;
    cfg.belt_slice_rotation_angle.value = angle_deg;
    cfg.gcode_remap_x.value             = RemapAxis::RevX;
    cfg.gcode_remap_y.value             = RemapAxis::PosZ;
    cfg.gcode_remap_z.value             = RemapAxis::PosY;
    cfg.printable_area.values           = {Vec2d(0, 0), Vec2d(256, 0), Vec2d(256, 256), Vec2d(0, 256)};
    cfg.printable_height.value          = 260.;
    return cfg;
}

Vec3d physical_machine(const Vec3d &bed, double angle_deg, double bed_max_x)
{
    const double a = angle_deg * M_PI / 180.;
    return {bed_max_x - bed.x(), bed.z() / std::sin(a), bed.y() + bed.z() * std::cos(a) / std::sin(a)};
}

} // namespace

TEST_CASE("Belt G-code back-transform maps machine coordinates onto the bed", "[Belt]")
{
    for (const double angle : {30., 45., 60.}) {
        const PrintConfig cfg  = belt_config(angle);
        const Transform3d back = BeltTransformPipeline::build_gcode_back_transform(cfg);
        for (const Vec3d &bed : {Vec3d(10, 20, 30), Vec3d(128, 0, 0), Vec3d(5, 250, 12.5)}) {
            const Vec3d got = back * physical_machine(bed, angle, 256.);
            CAPTURE(angle, bed.x(), bed.y(), bed.z());
            CHECK_THAT(got.x(), WithinAbs(bed.x(), 1e-9));
            CHECK_THAT(got.y(), WithinAbs(bed.y(), 1e-9));
            CHECK_THAT(got.z(), WithinAbs(bed.z(), 1e-9));
        }
    }
}

TEST_CASE("Belt machine frame follows the decoupled tilt when enabled", "[Belt]")
{
    PrintConfig cfg                      = belt_config(45.);
    cfg.belt_frame_tilt_decouple.value   = true;
    cfg.belt_frame_tilt_angle.value      = 30.;
    MachineFrameTransform mft;
    REQUIRE(mft.init_from_config(cfg));
    const Vec3d p = mft.apply(Vec3d(5, 20, 30));
    const double a = 30. * M_PI / 180.;
    CHECK_THAT(p.y(), WithinAbs(20. / std::sin(a), 1e-9));
    CHECK_THAT(p.z(), WithinAbs(30. + 20. * std::cos(a) / std::sin(a), 1e-9));
}

TEST_CASE("Belt transforms are the identity on a non-belt printer", "[Belt]")
{
    PrintConfig cfg = belt_config(45.);
    cfg.belt_printer.value = false;
    CHECK(BeltTransformPipeline::build_gcode_back_transform(cfg).matrix().isApprox(Transform3d::Identity().matrix()));
    MachineFrameTransform mft;
    CHECK_FALSE(mft.init_from_config(cfg));
}

TEST_CASE("Belt physical tilt and brim window", "[Belt]")
{
    CHECK_THAT(belt_physical_tilt(BeltRotationAxis::X, -45.).tilt_x_deg, WithinAbs(45., 1e-12));
    CHECK_THAT(belt_physical_tilt(BeltRotationAxis::X, -45.).tilt_y_deg, WithinAbs(0., 1e-12));
    CHECK_THAT(belt_physical_tilt(BeltRotationAxis::Y, 30.).tilt_y_deg, WithinAbs(30., 1e-12));
    CHECK_THAT(belt_physical_tilt(BeltRotationAxis::Z, 30.).tilt_x_deg, WithinAbs(0., 1e-12));
    CHECK(belt_brim_tilted(BeltRotationAxis::X, 45.));
    CHECK_FALSE(belt_brim_tilted(BeltRotationAxis::X, 0.5));
    CHECK_FALSE(belt_brim_tilted(BeltRotationAxis::Z, 45.));
}
