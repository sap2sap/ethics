#pragma once

#include "wm/camera/camera.hpp"
#include "wm/core/types.hpp"

namespace wm {

struct Mat3 {
    double m[9]; // column-major: m[col*3+row]

    static Mat3 identity();
    Mat3 multiply(const Mat3& rhs) const;
    Vec2 apply(Vec2 p) const;
    bool invert(Mat3& out) const;
};

struct MOutput {
    uint32_t width = 0;
    uint32_t height = 0;
    float scale = 1.0f;
    uint32_t transform = 0;
    uint32_t logical_width = 0;
    uint32_t logical_height = 0;
    Mat3 screen_to_physical;
    Mat3 physical_to_screen;
};

MOutput m_output_build(uint32_t width, uint32_t height, float scale, uint32_t transform);
Vec2 screen_to_physical(const MOutput& m, Vec2 screen);
Vec2 physical_to_screen(const MOutput& m, Vec2 physical);
Vec2 screen_to_physical_unrounded(const MOutput& m, Vec2 screen);
Vec2 physical_to_screen_unrounded(const MOutput& m, Vec2 physical);
bool screen_in_logical_bounds(const MOutput& m, Vec2 screen);
Vec2 screen_to_physical_clamped(const MOutput& m, Vec2 screen);
Vec2 physical_to_screen_clamped(const MOutput& m, Vec2 physical);

Rect world_rect_to_screen(const CameraState& camera, Rect world);
Rect screen_rect_to_world(const CameraState& camera, Rect screen);
Rect screen_rect_to_physical_aabb(const MOutput& m, Rect screen);
Rect world_rect_to_physical_aabb(const CameraState& camera, const MOutput& m, Rect world);

} // namespace wm
