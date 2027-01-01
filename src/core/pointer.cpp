#include "wm/core/pointer.hpp"

#include <cmath>

namespace wm {

FollowMouse parse_follow_mouse(std::string_view value) {
    if (value == "strict") {
        return FollowMouse::Strict;
    }
    if (value == "none") {
        return FollowMouse::None;
    }
    return FollowMouse::Normal;
}

bool pointer_focus_on_hover(FollowMouse policy) {
    return policy == FollowMouse::Normal;
}

bool pointer_focus_on_click(FollowMouse policy) {
    return policy != FollowMouse::None;
}

double pointer_sensitivity(double configured) {
    if (!std::isfinite(configured) || configured <= 0.0) {
        return 1.0;
    }
    return configured;
}

Vec2 pointer_scale_delta(Vec2 delta, double configured) {
    if (!std::isfinite(delta.x) || !std::isfinite(delta.y)) {
        return {};
    }
    const double scale = pointer_sensitivity(configured);
    return {delta.x * scale, delta.y * scale};
}

Vec2 pointer_apply_sensitivity(Vec2 raw_position, Vec2 raw_delta, double configured) {
    if (!std::isfinite(raw_position.x) || !std::isfinite(raw_position.y) ||
        !std::isfinite(raw_delta.x) || !std::isfinite(raw_delta.y)) {
        return raw_position;
    }
    const Vec2 scaled = pointer_scale_delta(raw_delta, configured);
    return {raw_position.x - raw_delta.x + scaled.x,
            raw_position.y - raw_delta.y + scaled.y};
}

PointerTransition pointer_update_hover(const PointerFocus& current,
                                       const HitTestResult& hit) {
    PointerTransition transition{};
    if (!hit.hit) {
        if (current.valid()) {
            transition.kind = PointerTransitionKind::Leave;
        }
        return transition;
    }
    transition.focus = PointerFocus{hit.view_id, hit.surface_id, hit.local};
    if (current.view == hit.view_id && current.surface_id == hit.surface_id) {
        transition.kind = PointerTransitionKind::Motion;
    } else {
        transition.kind = PointerTransitionKind::Enter;
    }
    return transition;
}

} // namespace wm
