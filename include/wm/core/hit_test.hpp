#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "wm/camera/camera.hpp"
#include "wm/core/types.hpp"
#include "wm/core/view_registry.hpp"
#include "wm/core/zorder.hpp"

namespace wm {

struct SurfaceNode {
    uint64_t surface_id = 0;
    uint64_t parent_id = 0;
    int32_t x = 0;
    int32_t y = 0;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct HitTestResult {
    bool hit = false;
    ViewId view_id;
    uint64_t surface_id = 0;
    Vec2 world;
    Vec2 local;

    explicit operator bool() const { return hit; }
};

struct HitTestInput {
    const ViewRegistry* registry = nullptr;
    const ZOrder* zorder = nullptr;
    CameraState camera;
    Vec2 screen;
    const SurfaceNode* surfaces = nullptr;
    std::size_t surface_count = 0;
};

HitTestResult hit_test(const HitTestInput& input);

HitTestResult hit_test(const ViewRegistry& registry, const ZOrder& zorder,
                       const CameraState& camera, Vec2 screen,
                       std::span<const SurfaceNode> surfaces = {});

} // namespace wm
