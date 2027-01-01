#pragma once

#include <cstdint>
#include <vector>

#include "wm/camera/camera.hpp"
#include "wm/core/types.hpp"
#include "wm/render/render_item.hpp"

namespace wm::render {

struct RenderWindow {
    uint64_t surface_id = 0;
    wm::Rect world_box{};
    int z = 0;
    float opacity = 1.0f;
};

struct RenderScene {
    wm::CameraState camera{};
    uint32_t width = 0;
    uint32_t height = 0;
    float scale = 1.0f;
    uint32_t transform = 0;
    std::vector<RenderWindow> windows;
};

bool render_scene_window_rect(const RenderScene& scene, wm::Rect world_box, RenderRect& out);

} // namespace wm::render
