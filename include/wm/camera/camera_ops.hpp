#pragma once

#include "wm/camera/camera.hpp"
#include "wm/config/config.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wm {

namespace camera_ops_detail {

inline constexpr double kDefaultZoomMin = 0.25;
inline constexpr double kDefaultZoomMax = 2.0;
inline constexpr double kDefaultZoomStep = 0.20;
inline constexpr double kPanKeyStep = 100.0;

inline double sanitized_zoom_min(const CameraConfig& cfg) {
    if (!std::isfinite(cfg.zoom_min) || cfg.zoom_min <= 0.0) {
        return kDefaultZoomMin;
    }
    return cfg.zoom_min;
}

inline double sanitized_zoom_max(const CameraConfig& cfg, double zoom_min) {
    if (!std::isfinite(cfg.zoom_max) || cfg.zoom_max < zoom_min) {
        return std::max(zoom_min, kDefaultZoomMax);
    }
    return cfg.zoom_max;
}

inline double sanitized_zoom_step(const CameraConfig& cfg) {
    if (!std::isfinite(cfg.zoom_step) || cfg.zoom_step <= 0.0) {
        return kDefaultZoomStep;
    }
    return cfg.zoom_step;
}

inline double base_zoom(const CameraState& cam) {
    if (!std::isfinite(cam.zoom) || cam.zoom <= 0.0) {
        return 1.0;
    }
    return cam.zoom;
}

inline CameraState sanitized_camera(const CameraState& cam) {
    CameraState out;
    if (std::isfinite(cam.offset.x) && std::isfinite(cam.offset.y)) {
        out.offset = cam.offset;
    }
    out.zoom = 1.0;
    return out;
}

inline double zoom_target(const CameraState& cam, const CameraConfig& cfg, double factor) {
    const double zoom_min = sanitized_zoom_min(cfg);
    const double zoom_max = sanitized_zoom_max(cfg, zoom_min);
    const double base = base_zoom(cam);
    if (!std::isfinite(factor) || factor <= 0.0) {
        return zoom_min;
    }
    const double target = base * factor;
    if (!std::isfinite(target) || target <= 0.0) {
        return zoom_min;
    }
    return std::clamp(target, zoom_min, zoom_max);
}

} // namespace camera_ops_detail

inline double camera_clamp_zoom(const CameraConfig& cfg, double zoom) {
    const double zoom_min = camera_ops_detail::sanitized_zoom_min(cfg);
    const double zoom_max = camera_ops_detail::sanitized_zoom_max(cfg, zoom_min);
    if (!std::isfinite(zoom) || zoom <= 0.0) {
        return zoom_min;
    }
    return std::clamp(zoom, zoom_min, zoom_max);
}

inline CameraState camera_zoom_in(const CameraState& cam, const CameraConfig& cfg) {
    const double step = camera_ops_detail::sanitized_zoom_step(cfg);
    const double target = camera_ops_detail::zoom_target(cam, cfg, 1.0 + step);
    return CameraState{cam.offset, target};
}

inline CameraState camera_zoom_out(const CameraState& cam, const CameraConfig& cfg) {
    const double step = camera_ops_detail::sanitized_zoom_step(cfg);
    const double target = camera_ops_detail::zoom_target(cam, cfg, 1.0 - step);
    return CameraState{cam.offset, target};
}

inline CameraState camera_zoom_anchor(const CameraState& cam, const CameraConfig& cfg, bool zoom_in,
                                      Vec2 anchor_screen) {
    const double step = camera_ops_detail::sanitized_zoom_step(cfg);
    const double factor = zoom_in ? 1.0 + step : 1.0 - step;
    const double target = camera_ops_detail::zoom_target(cam, cfg, factor);
    CameraState base = cam;
    if (!std::isfinite(cam.zoom) || cam.zoom <= 0.0 || !std::isfinite(cam.offset.x) ||
        !std::isfinite(cam.offset.y)) {
        base = camera_ops_detail::sanitized_camera(cam);
    }
    if (!std::isfinite(anchor_screen.x) || !std::isfinite(anchor_screen.y)) {
        anchor_screen = {};
    }
    return zoom_to_cursor(base, anchor_screen, target);
}

inline CameraState camera_zoom_reset(const CameraState&) {
    return CameraState{};
}

inline CameraState camera_pan_delta(const CameraState& cam, Vec2 screen_delta) {
    if (!std::isfinite(screen_delta.x) || !std::isfinite(screen_delta.y)) {
        return cam;
    }
    return CameraState{{cam.offset.x + screen_delta.x, cam.offset.y + screen_delta.y}, cam.zoom};
}

inline CameraState camera_pan_key(const CameraState& cam, int dx, int dy) {
    const int clamped_dx = std::clamp(dx, -1, 1);
    const int clamped_dy = std::clamp(dy, -1, 1);
    return CameraState{{cam.offset.x - static_cast<double>(clamped_dx) * camera_ops_detail::kPanKeyStep,
                        cam.offset.y - static_cast<double>(clamped_dy) * camera_ops_detail::kPanKeyStep},
                       cam.zoom};
}

inline CameraState& workspace_camera(WorkspacePool& pool, uint32_t workspace) {
    Workspace* slot = workspace_pool_get(pool, workspace);
    if (slot == nullptr) {
        return pool.workspaces[0].camera;
    }
    return slot->camera;
}

inline const CameraState& workspace_camera(const WorkspacePool& pool, uint32_t workspace) {
    const Workspace* slot = workspace_pool_get(pool, workspace);
    if (slot == nullptr) {
        return pool.workspaces[0].camera;
    }
    return slot->camera;
}

} // namespace wm
