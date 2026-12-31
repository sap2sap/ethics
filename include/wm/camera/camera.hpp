#pragma once

#include "wm/core/types.hpp"
#include "wm/core/workspace.hpp"

#include <cmath>

namespace wm {

inline Vec2 world_to_screen(const CameraState& camera, Vec2 world) {
    return {world.x * camera.zoom + camera.offset.x,
            world.y * camera.zoom + camera.offset.y};
}

inline Vec2 screen_to_world(const CameraState& camera, Vec2 screen) {
    if (camera.zoom == 0.0) {
        return {};
    }
    return {(screen.x - camera.offset.x) / camera.zoom,
            (screen.y - camera.offset.y) / camera.zoom};
}

inline CameraState zoom_to_cursor(const CameraState& camera, Vec2 screen_point, double new_zoom) {
    if (!std::isfinite(new_zoom) || new_zoom <= 0.0) {
        return camera;
    }
    if (!std::isfinite(camera.zoom) || camera.zoom <= 0.0 ||
        !std::isfinite(camera.offset.x) || !std::isfinite(camera.offset.y)) {
        return camera;
    }
    const Vec2 anchor_world = screen_to_world(camera, screen_point);
    return CameraState{{screen_point.x - anchor_world.x * new_zoom,
                        screen_point.y - anchor_world.y * new_zoom},
                       new_zoom};
}

} // namespace wm
