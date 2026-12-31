#pragma once

#include "wm/core/types.hpp"
#include "wm/core/workspace.hpp"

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

} // namespace wm
