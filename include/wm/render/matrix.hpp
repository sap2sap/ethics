#pragma once

#include <type_traits>

namespace wm::render {

// Column-major 4x4 matrix, directly uploadable as a GLSL mat4.
struct Mat4 {
    float m[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };

    float& at(int col, int row) { return m[col * 4 + row]; }
    float at(int col, int row) const { return m[col * 4 + row]; }
    const float* data() const { return m; }

    static Mat4 identity();
    Mat4 multiply(const Mat4& rhs) const;
};

static_assert(std::is_trivially_copyable_v<Mat4>);
static_assert(std::is_standard_layout_v<Mat4>);

// Physical-space orthographic projection for an output of width x height
// physical pixels. Input coordinates use the Wayland top-left origin (y-down).
// flip_y = true (default) maps top-left to NDC (-1, +1) and bottom-right to
// (+1, -1), which is the correct orientation for GL FBO / viewport rendering.
// flip_y = false emits the unwrapped GL bottom-up Y mapping.
Mat4 ortho_physical(float width, float height, bool flip_y = true);

} // namespace wm::render
