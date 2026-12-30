#include "wm/render/gl_state.hpp"

#include "wm/util/log.hpp"

namespace wm::render {

void gl_save_state(GlStateSnapshot& state) {
    glGetIntegerv(GL_VIEWPORT, state.viewport);
    glGetIntegerv(GL_SCISSOR_BOX, state.scissor_box);
    state.scissor_test = glIsEnabled(GL_SCISSOR_TEST);
    state.blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_BLEND_SRC_RGB, &state.blend_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &state.blend_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &state.blend_src_alpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &state.blend_dst_alpha);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &state.blend_equation_rgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &state.blend_equation_alpha);
    state.depth_test = glIsEnabled(GL_DEPTH_TEST);
    state.stencil_test = glIsEnabled(GL_STENCIL_TEST);
    state.cull_face = glIsEnabled(GL_CULL_FACE);
    glGetIntegerv(GL_CURRENT_PROGRAM, &state.program);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &state.array_buffer);
    glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,
                  &state.element_array_buffer);
}

void gl_restore_state(const GlStateSnapshot& state) {
    glViewport(state.viewport[0], state.viewport[1], state.viewport[2],
               state.viewport[3]);
    glScissor(state.scissor_box[0], state.scissor_box[1], state.scissor_box[2],
              state.scissor_box[3]);
    if (state.scissor_test != GL_FALSE) {
        glEnable(GL_SCISSOR_TEST);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    if (state.blend != GL_FALSE) {
        glEnable(GL_BLEND);
    } else {
        glDisable(GL_BLEND);
    }
    glBlendFuncSeparate(static_cast<GLenum>(state.blend_src_rgb),
                        static_cast<GLenum>(state.blend_dst_rgb),
                        static_cast<GLenum>(state.blend_src_alpha),
                        static_cast<GLenum>(state.blend_dst_alpha));
    glBlendEquationSeparate(static_cast<GLenum>(state.blend_equation_rgb),
                            static_cast<GLenum>(state.blend_equation_alpha));
    if (state.depth_test != GL_FALSE) {
        glEnable(GL_DEPTH_TEST);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    if (state.stencil_test != GL_FALSE) {
        glEnable(GL_STENCIL_TEST);
    } else {
        glDisable(GL_STENCIL_TEST);
    }
    if (state.cull_face != GL_FALSE) {
        glEnable(GL_CULL_FACE);
    } else {
        glDisable(GL_CULL_FACE);
    }
    glUseProgram(static_cast<GLuint>(state.program));
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(state.array_buffer));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLuint>(state.element_array_buffer));
}

void gl_setup_baseline_state() {
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                        GL_ONE_MINUS_SRC_ALPHA);
}

GlStateGuard::GlStateGuard() {
    gl_save_state(saved_);
    gl_setup_baseline_state();
}

GlStateGuard::~GlStateGuard() {
    gl_restore_state(saved_);
}

namespace detail {

bool gl_check_impl(const char* file, int line, const char* tag) {
    bool ok = true;
    for (;;) {
        const GLenum err = glGetError();
        if (err == GL_NO_ERROR) {
            break;
        }
        ok = false;
        LOG_E(tag != nullptr ? tag : "gl", "%s:%d gl error 0x%04x", file, line,
              static_cast<unsigned int>(err));
    }
    return ok;
}

} // namespace detail

} // namespace wm::render
