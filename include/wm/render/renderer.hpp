#pragma once

#include <unordered_map>

#include "wm/platform/wlroots_bridge.h"
#include "wm/render/capabilities.hpp"
#include "wm/render/quad.hpp"
#include "wm/render/render_scene.hpp"
#include "wm/render/shader_library.hpp"

namespace wm::render {

struct Renderer {
    ShaderLibrary shaders;
    UnitQuad quad;
    GlCapabilities caps{};
    bool ready = false;
    std::unordered_map<WmOutputId, RenderScene> scenes;
};

bool renderer_init(Renderer& r);
void renderer_shutdown(Renderer& r);
void renderer_set_scene(Renderer& r, WmOutputId output, const RenderScene& scene);
void renderer_clear_scene(Renderer& r, WmOutputId output);
bool renderer_draw_callback(void* user, const WmFrameTarget* target,
                            const WmTextureView* views, size_t view_count);

} // namespace wm::render
