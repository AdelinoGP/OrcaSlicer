#pragma once

// Belt-printer transform math the fork needs on the GUI side (UpstreamSyncMap
// ticket 10): the G-code preview has to map pnp's machine-frame G-code back to
// the bed frame the plate shows.
//
// This is the dependency-free subset of upstream's BeltTransform.hpp and
// GCode/MachineFrameTransform.hpp. The slicing side (forward rotation, lift,
// remap, machine frame at emit) lives in pnp, `slicer-ir/src/belt.rs`; the two
// implement the same frames and must stay in agreement:
//
//   machine = MachineFrame( AxisRemap( bed ) )
//
// where `bed` is the plate frame (belt surface at z = 0, Y along the belt).
// pnp removes its plate-wide slicing lift before the remap, so the inverse
// below recovers bed coordinates exactly, with no per-object anchoring.

#include "libslic3r.h"
#include "Point.hpp"
#include "PrintConfig.hpp"

namespace Slic3r {

// Post-remap machine-frame shear (cot) + scale (1/|sin|) derived from the belt
// tilt, or from belt_frame_tilt_angle when decoupled (upstream
// MachineFrameTransform::init_from_config). For an X tilt:
//   (x, y, z) -> (x, y / |sin a|, z + y * cot a).
class MachineFrameTransform
{
public:
    bool init_from_config(const PrintConfig &config);
    bool is_active() const { return m_active; }
    const Transform3d &transform() const { return m_transform; }
    Vec3d apply(const Vec3d &pos) const { return m_active ? Vec3d(m_transform * pos) : pos; }
    Vec3d apply_inverse(const Vec3d &pos) const { return m_active ? Vec3d(m_transform_inverse * pos) : pos; }

private:
    bool        m_active{false};
    Transform3d m_transform{Transform3d::Identity()};
    Transform3d m_transform_inverse{Transform3d::Identity()};
};

class BeltTransformPipeline
{
public:
    // Whether the config selects a non-trivial slicing rotation.
    static bool has_rotation(const PrintConfig &config);
    // The pre-slice rotation (identity for None or a ~0 angle).
    static Matrix3d build_rotation_matrix(const PrintConfig &config);
    // The G-code axis remap as an affine map (out_i = sign * in[axis_i], plus the
    // bed max for rev_* axes), identity unless belt_printer is on.
    static Transform3d build_axis_remap(const PrintConfig &config);
    // Machine (G-code) -> bed frame: AxisRemap^-1 * MachineFrame^-1. Identity
    // unless belt_printer is on.
    static Transform3d build_gcode_back_transform(const PrintConfig &config);
};

} // namespace Slic3r
