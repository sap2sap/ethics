#include "wm/render/render_scene.hpp"

#include "wm/camera/transform.hpp"

namespace wm::render {

bool render_scene_window_rect(const RenderScene& scene, wm::Rect world_box, RenderRect& out) {
    out = {};
    if (world_box.empty()) {
        return false;
    }
    const wm::MOutput m = wm::m_output_build(scene.width, scene.height, scene.scale, scene.transform);
    if (m.width == 0 || m.height == 0 || m.logical_width == 0 || m.logical_height == 0) {
        return false;
    }
    const wm::Rect physical = wm::world_rect_to_physical_aabb(scene.camera, m, world_box);
    if (physical.empty()) {
        return false;
    }
    out.x = static_cast<float>(physical.x);
    out.y = static_cast<float>(physical.y);
    out.w = static_cast<float>(physical.w);
    out.h = static_cast<float>(physical.h);
    return true;
}

} // namespace wm::render
