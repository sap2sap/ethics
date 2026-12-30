#include "wm/render/matrix.hpp"

namespace wm::render {

Mat4 Mat4::identity() {
    return Mat4{};
}

Mat4 Mat4::multiply(const Mat4& rhs) const {
    Mat4 out{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += m[k * 4 + row] * rhs.m[col * 4 + k];
            }
            out.m[col * 4 + row] = sum;
        }
    }
    return out;
}

Mat4 ortho_physical(float width, float height, bool flip_y) {
    if (width <= 0.0f || height <= 0.0f) {
        return Mat4::identity();
    }
    Mat4 out{};
    out.m[0] = 2.0f / width;
    out.m[5] = flip_y ? -2.0f / height : 2.0f / height;
    out.m[10] = 1.0f;
    out.m[12] = -1.0f;
    out.m[13] = flip_y ? 1.0f : -1.0f;
    out.m[15] = 1.0f;
    return out;
}

} // namespace wm::render
