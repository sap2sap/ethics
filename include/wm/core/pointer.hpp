#pragma once

#include <string_view>

#include "wm/core/hit_test.hpp"
#include "wm/core/seat.hpp"
#include "wm/core/types.hpp"

namespace wm {

enum class FollowMouse : uint8_t {
    Normal = 0,
    Strict,
    None,
};

FollowMouse parse_follow_mouse(std::string_view value);
bool pointer_focus_on_hover(FollowMouse policy);
bool pointer_focus_on_click(FollowMouse policy);

double pointer_sensitivity(double configured);
Vec2 pointer_scale_delta(Vec2 delta, double configured);
Vec2 pointer_apply_sensitivity(Vec2 raw_position, Vec2 raw_delta, double configured);

enum class PointerTransitionKind : uint8_t {
    None = 0,
    Enter,
    Motion,
    Leave,
};

struct PointerTransition {
    PointerTransitionKind kind = PointerTransitionKind::None;
    PointerFocus focus;

    constexpr bool operator==(const PointerTransition&) const = default;
};

PointerTransition pointer_update_hover(const PointerFocus& current, const HitTestResult& hit);

} // namespace wm
