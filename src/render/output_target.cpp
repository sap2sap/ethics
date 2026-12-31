#include "wm/render/output_target.hpp"

namespace wm::render {

void output_target_invalidate(OutputTarget& target) {
    target.valid = false;
    target.width = 0;
    target.height = 0;
}

bool output_target_ensure(OutputTarget& target, WmOutputId output, uint32_t width, uint32_t height, float scale, uint32_t transform) {
    const bool matches = target.valid && target.output == output && target.width == width &&
                         target.height == height && target.scale == scale && target.transform == transform;
    if (matches && width != 0 && height != 0) {
        return true;
    }
    target.output = output;
    target.width = width;
    target.height = height;
    target.scale = scale;
    target.transform = transform;
    target.valid = width != 0 && height != 0;
    return false;
}

bool output_target_matches(const OutputTarget& target, WmOutputId output, uint32_t width, uint32_t height, float scale, uint32_t transform) {
    return target.valid && target.output == output && target.width == width &&
           target.height == height && target.scale == scale && target.transform == transform;
}

} // namespace wm::render
