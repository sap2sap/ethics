#pragma once

#include <cstdint>

#include "wm/platform/wlroots_bridge.h"

namespace wm::render {

struct OutputTarget {
    WmOutputId output = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    float scale = 1.0f;
    uint32_t transform = 0;
    bool valid = false;
};

void output_target_invalidate(OutputTarget& target);
bool output_target_ensure(OutputTarget& target, WmOutputId output, uint32_t width, uint32_t height, float scale, uint32_t transform);
bool output_target_matches(const OutputTarget& target, WmOutputId output, uint32_t width, uint32_t height, float scale, uint32_t transform);

} // namespace wm::render
