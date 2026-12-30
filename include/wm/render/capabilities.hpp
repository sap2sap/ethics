#pragma once

namespace wm::render {

struct GlCapabilities {
    bool standard_derivatives = false;
    bool external_image = false;
    bool external_image_essl3 = false;
    bool external_texture = false;
    int max_texture_size = 0;
};

GlCapabilities probe_gl_capabilities();

} // namespace wm::render
