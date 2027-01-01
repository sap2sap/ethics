#include "wm/core/hit_test.hpp"

namespace wm {

namespace {

bool find_surface_hit(std::span<const SurfaceNode> surfaces, uint64_t parent_id, Vec2 parent_local,
                      uint64_t& surface_id, Vec2& local) {
    for (std::size_t i = surfaces.size(); i > 0; --i) {
        const SurfaceNode& node = surfaces[i - 1];
        if (node.parent_id != parent_id || node.surface_id == 0 || node.width == 0 ||
            node.height == 0) {
            continue;
        }
        const Vec2 child_local{parent_local.x - static_cast<double>(node.x),
                               parent_local.y - static_cast<double>(node.y)};
        if (child_local.x < 0.0 || child_local.y < 0.0 ||
            child_local.x >= static_cast<double>(node.width) ||
            child_local.y >= static_cast<double>(node.height)) {
            continue;
        }
        uint64_t child_hit_id = 0;
        Vec2 child_hit_local;
        if (find_surface_hit(surfaces, node.surface_id, child_local, child_hit_id,
                             child_hit_local)) {
            surface_id = child_hit_id;
            local = child_hit_local;
        } else {
            surface_id = node.surface_id;
            local = child_local;
        }
        return true;
    }
    return false;
}

} // namespace

HitTestResult hit_test(const HitTestInput& input) {
    HitTestResult result{};
    const Vec2 world = screen_to_world(input.camera, input.screen);
    result.world = world;
    if (input.registry == nullptr || input.zorder == nullptr) {
        return result;
    }

    const std::span<const SurfaceNode> surfaces(input.surfaces, input.surface_count);
    for (std::size_t i = input.zorder->entries.size(); i > 0; --i) {
        const ViewId id = input.zorder->entries[i - 1].id;
        const View* view = view_registry_find(*input.registry, id);
        if (view == nullptr || !view->mapped || !view->visible || view->world_box.empty()) {
            continue;
        }
        if (!view->world_box.contains(world)) {
            continue;
        }
        const Vec2 root_local{world.x - view->world_box.x, world.y - view->world_box.y};
        result.hit = true;
        result.view_id = view->id;
        result.surface_id = view->surface_id;
        result.local = root_local;
        uint64_t surface_id = 0;
        Vec2 local;
        if (find_surface_hit(surfaces, view->surface_id, root_local, surface_id, local)) {
            result.surface_id = surface_id;
            result.local = local;
        }
        return result;
    }
    return result;
}

HitTestResult hit_test(const ViewRegistry& registry, const ZOrder& zorder,
                       const CameraState& camera, Vec2 screen,
                       std::span<const SurfaceNode> surfaces) {
    HitTestInput input{};
    input.registry = &registry;
    input.zorder = &zorder;
    input.camera = camera;
    input.screen = screen;
    input.surfaces = surfaces.data();
    input.surface_count = surfaces.size();
    return hit_test(input);
}

} // namespace wm
