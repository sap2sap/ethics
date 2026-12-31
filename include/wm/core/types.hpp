#pragma once

#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <type_traits>

namespace wm {

struct Vec2 {
    double x = 0.0;
    double y = 0.0;

    constexpr Vec2 operator+(Vec2 rhs) const { return {x + rhs.x, y + rhs.y}; }
    constexpr Vec2 operator-(Vec2 rhs) const { return {x - rhs.x, y - rhs.y}; }
    constexpr Vec2 operator*(double s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(double s) const { return {x / s, y / s}; }
    Vec2& operator+=(Vec2 rhs) { x += rhs.x; y += rhs.y; return *this; }
    Vec2& operator-=(Vec2 rhs) { x -= rhs.x; y -= rhs.y; return *this; }
    constexpr bool operator==(const Vec2&) const = default;
};

constexpr double dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }

struct Rect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;

    constexpr bool empty() const { return w <= 0.0 || h <= 0.0; }
    constexpr double right() const { return x + w; }
    constexpr double bottom() const { return y + h; }
    constexpr Vec2 center() const { return {x + w * 0.5, y + h * 0.5}; }

    constexpr bool contains(Vec2 p) const {
        return !empty() && p.x >= x && p.x < right() && p.y >= y && p.y < bottom();
    }
    constexpr bool intersects(const Rect& o) const {
        return !empty() && !o.empty() &&
               x < o.right() && o.x < right() && y < o.bottom() && o.y < bottom();
    }
    constexpr bool operator==(const Rect&) const = default;
};

inline Rect round_physical(const Rect& r) {
    if (r.empty()) {
        return {};
    }
    const double x0 = std::floor(r.x);
    const double y0 = std::floor(r.y);
    const double x1 = std::ceil(r.right());
    const double y1 = std::ceil(r.bottom());
    return {x0, y0, x1 - x0, y1 - y0};
}

struct ViewId {
    uint64_t value = 0;

    constexpr explicit operator bool() const { return value != 0; }
    constexpr bool valid() const { return value != 0; }
    constexpr auto operator<=>(const ViewId&) const = default;
};

static_assert(std::is_trivially_copyable_v<Vec2>);
static_assert(std::is_trivially_copyable_v<Rect>);
static_assert(std::is_trivially_copyable_v<ViewId>);
static_assert(std::is_standard_layout_v<ViewId>);

} // namespace wm

template <>
struct std::hash<wm::ViewId> {
    size_t operator()(wm::ViewId id) const noexcept {
        return std::hash<uint64_t>{}(id.value);
    }
};
