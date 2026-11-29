// Portions derived from OrcaSlicer's BeltTransform.cpp and
// GCode/MachineFrameTransform.cpp (AGPLv3). See BeltTransform.hpp.

#include "BeltTransform.hpp"

#include "BoundingBox.hpp"
#include "Geometry.hpp"

#include <cmath>

namespace Slic3r {

bool MachineFrameTransform::init_from_config(const PrintConfig &config)
{
    m_active            = false;
    m_transform         = Transform3d::Identity();
    m_transform_inverse = Transform3d::Identity();
    if (!config.belt_printer.value)
        return false;
    const BeltRotationAxis axis = config.belt_slice_rotation.value;
    if (axis == BeltRotationAxis::None || axis == BeltRotationAxis::Z)
        return false; // Z is an in-plane spin: no machine-frame tilt.
    const double angle_deg = config.belt_frame_tilt_decouple.value ? config.belt_frame_tilt_angle.value :
                                                                    config.belt_slice_rotation_angle.value;
    if (std::abs(angle_deg) <= EPSILON)
        return false;
    const double angle_rad = Geometry::deg2rad(angle_deg);
    const double sin_a     = std::sin(angle_rad);
    if (std::abs(sin_a) <= EPSILON)
        return false;
    const double cot_a   = std::cos(angle_rad) / sin_a;
    const double inv_sin = 1.0 / std::abs(sin_a);
    // Shear first, then scale: result = scale * shear * p.
    Matrix3d shear = Matrix3d::Identity();
    Matrix3d scale = Matrix3d::Identity();
    if (axis == BeltRotationAxis::X) {
        shear(2, 1) = cot_a;   // Z from Y
        scale(1, 1) = inv_sin; // Y
    } else {
        shear(2, 0) = -cot_a;  // Z from X
        scale(0, 0) = inv_sin; // X
    }
    m_transform.linear() = scale * shear;
    m_transform_inverse  = m_transform.inverse();
    m_active             = true;
    return true;
}

bool BeltTransformPipeline::has_rotation(const PrintConfig &config)
{
    return config.belt_slice_rotation.value != BeltRotationAxis::None && std::abs(config.belt_slice_rotation_angle.value) > EPSILON;
}

Matrix3d BeltTransformPipeline::build_rotation_matrix(const PrintConfig &config)
{
    if (!has_rotation(config))
        return Matrix3d::Identity();
    Vec3d unit_axis;
    switch (config.belt_slice_rotation.value) {
    case BeltRotationAxis::X: unit_axis = Vec3d::UnitX(); break;
    case BeltRotationAxis::Y: unit_axis = Vec3d::UnitY(); break;
    case BeltRotationAxis::Z: unit_axis = Vec3d::UnitZ(); break;
    default: return Matrix3d::Identity();
    }
    return Eigen::AngleAxisd(Geometry::deg2rad(config.belt_slice_rotation_angle.value), unit_axis).toRotationMatrix();
}

Transform3d BeltTransformPipeline::build_axis_remap(const PrintConfig &config)
{
    Transform3d ar = Transform3d::Identity();
    if (!config.belt_printer.value)
        return ar;
    const int rr[3] = {int(config.gcode_remap_x.value), int(config.gcode_remap_y.value), int(config.gcode_remap_z.value)};
    if (rr[0] == 0 && rr[1] == 1 && rr[2] == 2)
        return ar;
    const BoundingBoxf bbox_bed(config.printable_area.values);
    const Vec3d        vmax(bbox_bed.max.x(), bbox_bed.max.y(), config.printable_height.value);
    Matrix3d           M = Matrix3d::Zero();
    Vec3d              t = Vec3d::Zero();
    for (int i = 0; i < 3; ++i) {
        const int axis = rr[i] % 3;
        if (rr[i] < 3)
            M(i, axis) = 1.0;
        else if (rr[i] < 6)
            M(i, axis) = -1.0;
        else {
            M(i, axis) = -1.0;
            t[i]       = vmax[axis];
        }
    }
    ar.linear()      = M;
    ar.translation() = t;
    return ar;
}

Transform3d BeltTransformPipeline::build_gcode_back_transform(const PrintConfig &config)
{
    if (!config.belt_printer.value)
        return Transform3d::Identity();
    MachineFrameTransform mft;
    mft.init_from_config(config);
    const Transform3d mf_inv = mft.is_active() ? Transform3d(mft.transform().inverse()) : Transform3d::Identity();
    return Transform3d(build_axis_remap(config).inverse()) * mf_inv;
}

} // namespace Slic3r
