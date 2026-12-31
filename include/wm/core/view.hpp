#pragma once

#include <cstdint>
#include <string>

#include "wm/core/types.hpp"

namespace wm {

struct View {
    ViewId id;
    uint64_t surface_id = 0;
    uint64_t toplevel_id = 0;

    std::string title;
    std::string app_id;

    bool floating = false;
    bool maximized = false;
    bool mapped = false;
    bool visible = false;
    bool configured = false;

    Vec2 preferred_size;
    Rect world_box;
    Rect visual_box;
    Rect target_box;
    Rect saved_target_box;
};

} // namespace wm
