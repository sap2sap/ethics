#pragma once

#include "wm/camera/camera_ops.hpp"
#include "wm/core/action.hpp"

namespace wm {

inline CameraState camera_command_zoom(const CameraState& cam, const CameraConfig& cfg, ZoomDir zoom,
                                       Vec2 anchor_screen) {
    switch (zoom) {
    case ZoomDir::In:
        return camera_zoom_anchor(cam, cfg, true, anchor_screen);
    case ZoomDir::Out:
        return camera_zoom_anchor(cam, cfg, false, anchor_screen);
    case ZoomDir::Reset:
        return camera_zoom_reset(cam);
    case ZoomDir::None:
        break;
    }
    return cam;
}

inline CameraState camera_command_pan(const CameraState& cam, Direction dir) {
    switch (dir) {
    case Direction::Left:
        return camera_pan_key(cam, -1, 0);
    case Direction::Right:
        return camera_pan_key(cam, 1, 0);
    case Direction::Up:
        return camera_pan_key(cam, 0, -1);
    case Direction::Down:
        return camera_pan_key(cam, 0, 1);
    case Direction::None:
        break;
    }
    return cam;
}

} // namespace wm
