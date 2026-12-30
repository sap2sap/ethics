#pragma once

#include <cstdint>
#include <type_traits>

#include "wm/platform/wlroots_bridge.h"

namespace wm::render {

enum class RenderTransform : uint32_t {
    normal = 0,
    rotate_90 = 1,
    rotate_180 = 2,
    rotate_270 = 3,
    flipped = 4,
    flipped_90 = 5,
    flipped_180 = 6,
    flipped_270 = 7,
};

struct RenderRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct RenderItem {
    uint64_t surface_id = 0;
    WmTextureView texture{};
    RenderRect src{};
    RenderRect dst{};
    float opacity = 1.0f;
    bool clip_enabled = false;
    RenderRect clip{};
    RenderTransform transform = RenderTransform::normal;
    int z = 0;
};

static_assert(std::is_trivially_copyable_v<RenderItem>);
static_assert(std::is_standard_layout_v<RenderItem>);

} // namespace wm::render
