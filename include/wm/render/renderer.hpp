#pragma once

#include "wm/platform/wlroots_bridge.h"
#include "wm/render/capabilities.hpp"
#include "wm/render/quad.hpp"
#include "wm/render/shader_library.hpp"

namespace wm::render {

struct Renderer {
    ShaderLibrary shaders;
    UnitQuad quad;
    GlCapabilities caps{};
    bool ready = false;
};

bool renderer_init(Renderer& r);
void renderer_shutdown(Renderer& r);
bool renderer_draw_callback(void* user, const WmFrameTarget* target,
                            const WmTextureView* views, size_t view_count);

} // namespace wm::render
