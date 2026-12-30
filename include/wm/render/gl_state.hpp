#pragma once

#include <GLES2/gl2.h>

namespace wm::render {

struct GlStateSnapshot {
    GLint viewport[4] = {0, 0, 0, 0};
    GLint scissor_box[4] = {0, 0, 0, 0};
    GLboolean scissor_test = GL_FALSE;
    GLboolean blend = GL_FALSE;
    GLint blend_src_rgb = GL_ONE;
    GLint blend_dst_rgb = GL_ZERO;
    GLint blend_src_alpha = GL_ONE;
    GLint blend_dst_alpha = GL_ZERO;
    GLint blend_equation_rgb = GL_FUNC_ADD;
    GLint blend_equation_alpha = GL_FUNC_ADD;
    GLboolean depth_test = GL_FALSE;
    GLboolean stencil_test = GL_FALSE;
    GLboolean cull_face = GL_FALSE;
    GLint program = 0;
    GLint array_buffer = 0;
    GLint element_array_buffer = 0;
};

void gl_save_state(GlStateSnapshot& state);
void gl_restore_state(const GlStateSnapshot& state);
void gl_setup_baseline_state();

class GlStateGuard {
public:
    GlStateGuard();
    ~GlStateGuard();
    GlStateGuard(const GlStateGuard&) = delete;
    GlStateGuard& operator=(const GlStateGuard&) = delete;
    GlStateGuard(GlStateGuard&&) = delete;
    GlStateGuard& operator=(GlStateGuard&&) = delete;

private:
    GlStateSnapshot saved_;
};

namespace detail {

bool gl_check_impl(const char* file, int line, const char* tag);

} // namespace detail

} // namespace wm::render

#define GL_CHECK(tag) ::wm::render::detail::gl_check_impl(__FILE__, __LINE__, tag)
