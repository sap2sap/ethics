#include "wm/camera/transform.hpp"

#include <cmath>
#include <limits>

namespace wm {

Mat3 Mat3::identity() {
    Mat3 r{{1.0, 0.0, 0.0,
            0.0, 1.0, 0.0,
            0.0, 0.0, 1.0}};
    return r;
}

Mat3 Mat3::multiply(const Mat3& rhs) const {
    Mat3 r{};
    for (int col = 0; col < 3; ++col) {
        for (int row = 0; row < 3; ++row) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += m[k * 3 + row] * rhs.m[col * 3 + k];
            }
            r.m[col * 3 + row] = sum;
        }
    }
    return r;
}

Vec2 Mat3::apply(Vec2 p) const {
    return {
        m[0] * p.x + m[3] * p.y + m[6],
        m[1] * p.x + m[4] * p.y + m[7],
    };
}

bool Mat3::invert(Mat3& out) const {
    const double c0x = m[0], c0y = m[1], c0z = m[2];
    const double c1x = m[3], c1y = m[4], c1z = m[5];
    const double c2x = m[6], c2y = m[7], c2z = m[8];

    const double r0x = c1y * c2z - c1z * c2y;
    const double r0y = c1z * c2x - c1x * c2z;
    const double r0z = c1x * c2y - c1y * c2x;

    const double r1x = c2y * c0z - c2z * c0y;
    const double r1y = c2z * c0x - c2x * c0z;
    const double r1z = c2x * c0y - c2y * c0x;

    const double r2x = c0y * c1z - c0z * c1y;
    const double r2y = c0z * c1x - c0x * c1z;
    const double r2z = c0x * c1y - c0y * c1x;

    const double det = c0x * r0x + c0y * r0y + c0z * r0z;
    const double n0 = std::sqrt(c0x * c0x + c0y * c0y + c0z * c0z);
    const double n1 = std::sqrt(c1x * c1x + c1y * c1y + c1z * c1z);
    const double n2 = std::sqrt(c2x * c2x + c2y * c2y + c2z * c2z);
    const double scale = n0 * n1 * n2;
    if (!std::isfinite(det) || std::fabs(det) <= 1e-15 * scale) {
        return false;
    }
    const double inv_det = 1.0 / det;

    out.m[0] = r0x * inv_det;
    out.m[1] = r1x * inv_det;
    out.m[2] = r2x * inv_det;
    out.m[3] = r0y * inv_det;
    out.m[4] = r1y * inv_det;
    out.m[5] = r2y * inv_det;
    out.m[6] = r0z * inv_det;
    out.m[7] = r1z * inv_det;
    out.m[8] = r2z * inv_det;
    return true;
}

MOutput m_output_build(uint32_t width, uint32_t height, float scale, uint32_t transform) {
    MOutput m{};
    if (width == 0 || height == 0 || !(scale > 0.0f) || !std::isfinite(scale) || transform > 7) {
        m.width = 0;
        m.height = 0;
        m.scale = 0.0f;
        m.transform = 0;
        m.logical_width = 0;
        m.logical_height = 0;
        m.screen_to_physical = Mat3::identity();
        m.physical_to_screen = Mat3::identity();
        return m;
    }

    m.width = width;
    m.height = height;
    m.scale = scale;
    m.transform = transform;

    const bool swap_dims = (transform & 1u) != 0;
    const uint32_t trans_w = swap_dims ? height : width;
    const uint32_t trans_h = swap_dims ? width : height;
    const double qw = static_cast<double>(trans_w) / static_cast<double>(scale);
    const double qh = static_cast<double>(trans_h) / static_cast<double>(scale);
    constexpr double kMaxU32 = 4294967295.0;
    if (!std::isfinite(qw) || !std::isfinite(qh) || qw < 1.0 || qh < 1.0 ||
        qw > kMaxU32 || qh > kMaxU32) {
        m.width = 0;
        m.height = 0;
        m.scale = 0.0f;
        m.transform = 0;
        m.logical_width = 0;
        m.logical_height = 0;
        m.screen_to_physical = Mat3::identity();
        m.physical_to_screen = Mat3::identity();
        return m;
    }
    m.logical_width = static_cast<uint32_t>(qw);
    m.logical_height = static_cast<uint32_t>(qh);

    const double s = static_cast<double>(scale);
    const double w = static_cast<double>(trans_w);
    const double h = static_cast<double>(trans_h);

    Mat3 mat{};
    mat.m[8] = 1.0;
    switch (transform) {
    case 0:
        mat.m[0] = s;
        mat.m[4] = s;
        break;
    case 1:
        mat.m[3] = s;
        mat.m[6] = 0.0;
        mat.m[1] = -s;
        mat.m[7] = w;
        break;
    case 2:
        mat.m[0] = -s;
        mat.m[6] = w;
        mat.m[4] = -s;
        mat.m[7] = h;
        break;
    case 3:
        mat.m[3] = -s;
        mat.m[6] = h;
        mat.m[1] = s;
        mat.m[7] = 0.0;
        break;
    case 4:
        mat.m[0] = -s;
        mat.m[6] = w;
        mat.m[4] = s;
        mat.m[7] = 0.0;
        break;
    case 5:
        mat.m[3] = s;
        mat.m[6] = 0.0;
        mat.m[1] = s;
        mat.m[7] = 0.0;
        break;
    case 6:
        mat.m[0] = s;
        mat.m[6] = 0.0;
        mat.m[4] = -s;
        mat.m[7] = h;
        break;
    case 7:
        mat.m[3] = -s;
        mat.m[6] = h;
        mat.m[1] = -s;
        mat.m[7] = w;
        break;
    default:
        break;
    }

    m.screen_to_physical = mat;
    if (!mat.invert(m.physical_to_screen)) {
        m.screen_to_physical = Mat3::identity();
        m.physical_to_screen = Mat3::identity();
        m.logical_width = 0;
        m.logical_height = 0;
    }
    return m;
}

Vec2 screen_to_physical(const MOutput& m, Vec2 screen) {
    return m.screen_to_physical.apply(screen);
}

Vec2 physical_to_screen(const MOutput& m, Vec2 physical) {
    return m.physical_to_screen.apply(physical);
}

Vec2 screen_to_physical_unrounded(const MOutput& m, Vec2 screen) {
    return m.screen_to_physical.apply(screen);
}

Vec2 physical_to_screen_unrounded(const MOutput& m, Vec2 physical) {
    return m.physical_to_screen.apply(physical);
}

static bool valid_output(const MOutput& m) {
    return m.width != 0 && m.height != 0 && m.logical_width != 0 && m.logical_height != 0;
}

static bool clamp_point(Vec2 p, double w, double h, Vec2& out) {
    if (std::isnan(p.x) || std::isnan(p.y)) {
        return false;
    }
    out.x = std::fmin(std::fmax(p.x, 0.0), w);
    out.y = std::fmin(std::fmax(p.y, 0.0), h);
    return true;
}

static Vec2 clamp_result(Vec2 p, double w, double h) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
        return {0.0, 0.0};
    }
    return {std::fmin(std::fmax(p.x, 0.0), w),
            std::fmin(std::fmax(p.y, 0.0), h)};
}

bool screen_in_logical_bounds(const MOutput& m, Vec2 screen) {
    if (!valid_output(m)) {
        return false;
    }
    if (std::isnan(screen.x) || std::isnan(screen.y)) {
        return false;
    }
    return screen.x >= 0.0 && screen.y >= 0.0 &&
           screen.x <= static_cast<double>(m.logical_width) &&
           screen.y <= static_cast<double>(m.logical_height);
}

Vec2 screen_to_physical_clamped(const MOutput& m, Vec2 screen) {
    Vec2 c{};
    if (!valid_output(m) ||
        !clamp_point(screen, static_cast<double>(m.logical_width),
                     static_cast<double>(m.logical_height), c)) {
        return {0.0, 0.0};
    }
    Vec2 out = screen_to_physical(m, c);
    return clamp_result(out, static_cast<double>(m.width),
                        static_cast<double>(m.height));
}

Vec2 physical_to_screen_clamped(const MOutput& m, Vec2 physical) {
    Vec2 c{};
    if (!valid_output(m) ||
        !clamp_point(physical, static_cast<double>(m.width),
                     static_cast<double>(m.height), c)) {
        return {0.0, 0.0};
    }
    Vec2 out = physical_to_screen(m, c);
    return clamp_result(out, static_cast<double>(m.logical_width),
                        static_cast<double>(m.logical_height));
}

Rect world_rect_to_screen(const CameraState& camera, Rect world) {
    if (world.empty()) {
        return {};
    }
    return {
        world.x * camera.zoom + camera.offset.x,
        world.y * camera.zoom + camera.offset.y,
        world.w * camera.zoom,
        world.h * camera.zoom,
    };
}

Rect screen_rect_to_world(const CameraState& camera, Rect screen) {
    if (screen.empty() || camera.zoom == 0.0) {
        return {};
    }
    return {
        (screen.x - camera.offset.x) / camera.zoom,
        (screen.y - camera.offset.y) / camera.zoom,
        screen.w / camera.zoom,
        screen.h / camera.zoom,
    };
}

Rect screen_rect_to_physical_aabb(const MOutput& m, Rect screen) {
    if (screen.empty() || !valid_output(m)) {
        return {};
    }
    const Vec2 corners[4] = {
        {screen.x, screen.y},
        {screen.x + screen.w, screen.y},
        {screen.x, screen.y + screen.h},
        {screen.x + screen.w, screen.y + screen.h},
    };
    double min_x = std::numeric_limits<double>::infinity();
    double min_y = std::numeric_limits<double>::infinity();
    double max_x = -std::numeric_limits<double>::infinity();
    double max_y = -std::numeric_limits<double>::infinity();
    for (Vec2 c : corners) {
        const Vec2 p = screen_to_physical_unrounded(m, c);
        if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
            return {};
        }
        min_x = std::fmin(min_x, p.x);
        min_y = std::fmin(min_y, p.y);
        max_x = std::fmax(max_x, p.x);
        max_y = std::fmax(max_y, p.y);
    }
    const double x0 = std::floor(min_x);
    const double y0 = std::floor(min_y);
    const double x1 = std::ceil(max_x);
    const double y1 = std::ceil(max_y);
    return {x0, y0, x1 - x0, y1 - y0};
}

Rect world_rect_to_physical_aabb(const CameraState& camera, const MOutput& m, Rect world) {
    const Rect screen = world_rect_to_screen(camera, world);
    if (screen.empty()) {
        return {};
    }
    return screen_rect_to_physical_aabb(m, screen);
}

} // namespace wm
