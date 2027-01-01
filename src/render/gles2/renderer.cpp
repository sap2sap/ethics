#include "wm/render/renderer.hpp"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "wm/render/gl_state.hpp"
#include "wm/render/matrix.hpp"
#include "wm/render/render_item.hpp"
#include "wm/util/log.hpp"

namespace wm::render {
namespace {

const RenderWindow* find_window(const RenderScene* scene,
                                uint64_t surface_id) {
    if (scene == nullptr || surface_id == 0) {
        return nullptr;
    }
    for (const RenderWindow& window : scene->windows) {
        if (window.surface_id == surface_id) {
            return &window;
        }
    }
    return nullptr;
}

bool view_to_item(const WmTextureView& view, const WmFrameTarget& target,
                  const RenderScene* scene, RenderItem& item,
                  bool& scene_window) {
    item = {};
    scene_window = false;
    item.surface_id = view.surface_id;
    item.texture = view;
    item.src = {view.src_x, view.src_y, view.src_w, view.src_h};

    const float scale = view.scale > 0 ? static_cast<float>(view.scale) : 1.0f;
    const float width = view.width > 0 ? static_cast<float>(view.width) * scale
                                       : view.src_w;
    const float height = view.height > 0 ? static_cast<float>(view.height) * scale
                                         : view.src_h;
    item.dst = {0.0f, 0.0f, width, height};
    item.opacity = 1.0f;
    item.clip_enabled = false;
    item.clip = {0.0f, 0.0f, static_cast<float>(target.width),
                 static_cast<float>(target.height)};
    item.transform = view.transform <= 7
                         ? static_cast<RenderTransform>(view.transform)
                         : RenderTransform::normal;
    item.z = 0;

    if (const RenderWindow* window = find_window(scene, view.surface_id)) {
        RenderRect dst{};
        if (!render_scene_window_rect(*scene, window->world_box, dst)) {
            return false;
        }
        item.dst = dst;
        item.opacity = window->opacity;
        item.z = window->z;
        scene_window = true;
        item.clip_enabled = true;
        item.clip.x = std::max(0.0f, item.clip.x);
        item.clip.y = std::max(0.0f, item.clip.y);
        item.clip.w = std::min(item.clip.w, static_cast<float>(target.width) -
                                                item.clip.x);
        item.clip.h = std::min(item.clip.h, static_cast<float>(target.height) -
                                                item.clip.y);
    }
    return true;
}

struct SortedItem {
    RenderItem item;
    bool scene_window = false;
};

std::vector<RenderItem> build_items(const WmFrameTarget& target,
                                    const WmTextureView* views,
                                    std::size_t view_count,
                                    const RenderScene* scene) {
    std::vector<RenderItem> items;
    if (views == nullptr || view_count == 0) {
        return items;
    }
    std::vector<SortedItem> sorted;
    sorted.reserve(view_count);
    for (std::size_t i = 0; i < view_count; ++i) {
        if (views[i].name == 0) {
            continue;
        }
        SortedItem entry;
        if (!view_to_item(views[i], target, scene, entry.item, entry.scene_window)) {
            continue;
        }
        sorted.push_back(entry);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const SortedItem& a, const SortedItem& b) {
                         if (a.scene_window != b.scene_window) {
                             return a.scene_window;
                         }
                         if (!a.scene_window) {
                             return false;
                         }
                         return a.item.z < b.item.z;
                     });
    items.reserve(sorted.size());
    for (const SortedItem& entry : sorted) {
        items.push_back(entry.item);
    }
    return items;
}

bool is_external_target(GLuint target) {
    return target == static_cast<GLuint>(GL_TEXTURE_EXTERNAL_OES);
}

struct Uniforms {
    GLint matrix = -1;
    GLint box = -1;
    GLint opacity = -1;
    GLint texture = -1;
};

Uniforms query_uniforms(ShaderProgram& program) {
    Uniforms u;
    u.matrix = program.uniform("u_matrix");
    u.box = program.uniform("u_box");
    u.opacity = program.uniform("u_opacity");
    u.texture = program.uniform("u_texture");
    return u;
}

struct Affine2 {
    float a0;
    float a1;
    float a2;
    float b0;
    float b1;
    float b2;
};

Affine2 surface_affine(RenderTransform transform) {
    switch (transform) {
    case RenderTransform::rotate_90:
        return {0.0f, 1.0f, 0.0f, -1.0f, 0.0f, 1.0f};
    case RenderTransform::rotate_180:
        return {-1.0f, 0.0f, 1.0f, 0.0f, -1.0f, 1.0f};
    case RenderTransform::rotate_270:
        return {0.0f, -1.0f, 1.0f, 1.0f, 0.0f, 0.0f};
    case RenderTransform::flipped:
        return {-1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f};
    case RenderTransform::flipped_90:
        return {0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    case RenderTransform::flipped_180:
        return {1.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f};
    case RenderTransform::flipped_270:
        return {0.0f, -1.0f, 1.0f, -1.0f, 0.0f, 1.0f};
    case RenderTransform::normal:
    default:
        return {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    }
}

bool source_uv_rect(const RenderItem& item, float& u0, float& v0, float& u1,
                    float& v1) {
    const float scale = item.texture.scale > 0
                            ? static_cast<float>(item.texture.scale)
                            : 1.0f;
    const float surface_w =
        item.texture.width > 0 ? static_cast<float>(item.texture.width) * scale
                               : item.dst.w;
    const float surface_h =
        item.texture.height > 0 ? static_cast<float>(item.texture.height) * scale
                                : item.dst.h;
    const bool swapped =
        (static_cast<uint32_t>(item.transform) & 1u) != 0;
    float buffer_w = swapped ? surface_h : surface_w;
    float buffer_h = swapped ? surface_w : surface_h;
    if (buffer_w <= 0.0f) {
        buffer_w = item.src.w > 0.0f ? item.src.w : 1.0f;
    }
    if (buffer_h <= 0.0f) {
        buffer_h = item.src.h > 0.0f ? item.src.h : 1.0f;
    }
    if (item.src.w <= 0.0f || item.src.h <= 0.0f) {
        u0 = 0.0f;
        v0 = 0.0f;
        u1 = 1.0f;
        v1 = 1.0f;
        return true;
    }
    u0 = std::clamp(item.src.x / buffer_w, 0.0f, 1.0f);
    v0 = std::clamp(item.src.y / buffer_h, 0.0f, 1.0f);
    u1 = std::clamp((item.src.x + item.src.w) / buffer_w, 0.0f, 1.0f);
    v1 = std::clamp((item.src.y + item.src.h) / buffer_h, 0.0f, 1.0f);
    return u1 > u0 && v1 > v0;
}

Mat4 build_model(const RenderItem& item, float u0, float v0, float u1,
                 float v1) {
    const float inv_u = 1.0f / (u1 - u0);
    const float inv_v = 1.0f / (v1 - v0);
    const Affine2 s = surface_affine(item.transform);
    const float tx_c = -u0 * inv_u;
    const float ty_c = -v0 * inv_v;

    const float sx_u = s.a0 * inv_u;
    const float sx_v = s.a1 * inv_v;
    const float sx_c = s.a2 + s.a0 * tx_c + s.a1 * ty_c;
    const float sy_u = s.b0 * inv_u;
    const float sy_v = s.b1 * inv_v;
    const float sy_c = s.b2 + s.b0 * tx_c + s.b1 * ty_c;

    Mat4 model{};
    model.m[0] = item.dst.w * sx_u;
    model.m[1] = item.dst.h * sy_u;
    model.m[4] = item.dst.w * sx_v;
    model.m[5] = item.dst.h * sy_v;
    model.m[10] = 1.0f;
    model.m[12] = item.dst.x + item.dst.w * sx_c;
    model.m[13] = item.dst.y + item.dst.h * sy_c;
    model.m[15] = 1.0f;
    return model;
}

bool apply_scissor(const RenderItem& item, const WmFrameTarget& target) {
    float x0 = item.dst.x;
    float y0 = item.dst.y;
    float x1 = item.dst.x + item.dst.w;
    float y1 = item.dst.y + item.dst.h;
    if (item.clip_enabled) {
        x0 = std::max(x0, item.clip.x);
        y0 = std::max(y0, item.clip.y);
        x1 = std::min(x1, item.clip.x + item.clip.w);
        y1 = std::min(y1, item.clip.y + item.clip.h);
    }
    int ix0 = static_cast<int>(std::floor(x0));
    int iy0 = static_cast<int>(std::floor(y0));
    int ix1 = static_cast<int>(std::ceil(x1));
    int iy1 = static_cast<int>(std::ceil(y1));
    const int width = static_cast<int>(target.width);
    const int height = static_cast<int>(target.height);
    ix0 = std::clamp(ix0, 0, width);
    iy0 = std::clamp(iy0, 0, height);
    ix1 = std::clamp(ix1, 0, width);
    iy1 = std::clamp(iy1, 0, height);
    if (ix1 <= ix0 || iy1 <= iy0) {
        return false;
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(ix0, height - iy1, ix1 - ix0, iy1 - iy0);
    return true;
}

struct DrawStateGuard {
    GLint fbo = 0;
    GLint active_texture = 0;
    GLint tex2d = 0;
    GLint external = 0;
    bool restore_external = false;

    explicit DrawStateGuard(bool restore_ext) : restore_external(restore_ext) {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &active_texture);
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &tex2d);
        if (restore_external) {
            glGetIntegerv(GL_TEXTURE_BINDING_EXTERNAL_OES, &external);
        }
    }

    ~DrawStateGuard() {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(tex2d));
        if (restore_external) {
            glBindTexture(GL_TEXTURE_EXTERNAL_OES,
                          static_cast<GLuint>(external));
        }
        glActiveTexture(static_cast<GLenum>(active_texture));
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(fbo));
    }

    DrawStateGuard(const DrawStateGuard&) = delete;
    DrawStateGuard& operator=(const DrawStateGuard&) = delete;
};

void bind_uniforms(ShaderProgram& program, const Uniforms& u,
                   const Mat4& matrix, const RenderItem& item) {
    glUseProgram(program.id());
    if (u.matrix >= 0) {
        glUniformMatrix4fv(u.matrix, 1, GL_FALSE, matrix.data());
    }
    if (u.box >= 0) {
        glUniform4f(u.box, 0.0f, 0.0f, 1.0f, 1.0f);
    }
    if (u.opacity >= 0) {
        glUniform1f(u.opacity, item.opacity);
    }
    if (u.texture >= 0) {
        glUniform1i(u.texture, 0);
    }
}

bool draw_items(Renderer& r, const WmFrameTarget& target,
                const std::vector<RenderItem>& items, const Uniforms& base_u,
                const Uniforms& external_u, const Mat4& ortho) {
    DrawStateGuard state(r.caps.external_texture);

    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, static_cast<GLsizei>(target.width),
               static_cast<GLsizei>(target.height));
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    bool ok = GL_CHECK("render");
    for (const RenderItem& item : items) {
        if (!ok) {
            break;
        }
        if (item.texture.name == 0 || item.dst.w <= 0.0f ||
            item.dst.h <= 0.0f) {
            continue;
        }
        const GLuint tex_target = item.texture.target;
        const bool external = is_external_target(tex_target);
        if (!external && tex_target != static_cast<GLuint>(GL_TEXTURE_2D)) {
            LOG_T("render", "skip surface %llu: unsupported texture target 0x%x",
                  static_cast<unsigned long long>(item.surface_id),
                  static_cast<unsigned int>(tex_target));
            continue;
        }
        if (external &&
            (!r.caps.external_texture || !r.shaders.has_external())) {
            LOG_T("render", "skip surface %llu: external texture unsupported",
                  static_cast<unsigned long long>(item.surface_id));
            continue;
        }
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 1.0f;
        float v1 = 1.0f;
        if (!source_uv_rect(item, u0, v0, u1, v1)) {
            continue;
        }
        if (!apply_scissor(item, target)) {
            continue;
        }

        const Mat4 model = build_model(item, u0, v0, u1, v1);
        const Mat4 matrix = ortho.multiply(model);
        ShaderProgram& program =
            external ? r.shaders.external() : r.shaders.base();
        const Uniforms& uniforms = external ? external_u : base_u;
        bind_uniforms(program, uniforms, matrix, item);

        if (item.texture.has_alpha) {
            glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                                GL_ONE_MINUS_SRC_ALPHA);
        } else {
            glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE,
                                GL_ONE_MINUS_SRC_ALPHA);
        }

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(tex_target, item.texture.name);
        GLint previous_min_filter = GL_LINEAR;
        GLint previous_mag_filter = GL_LINEAR;
        glGetTexParameteriv(tex_target, GL_TEXTURE_MIN_FILTER,
                            &previous_min_filter);
        glGetTexParameteriv(tex_target, GL_TEXTURE_MAG_FILTER,
                            &previous_mag_filter);
        glTexParameteri(tex_target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(tex_target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        r.quad.draw(program.id());
        glTexParameteri(tex_target, GL_TEXTURE_MIN_FILTER, previous_min_filter);
        glTexParameteri(tex_target, GL_TEXTURE_MAG_FILTER, previous_mag_filter);
        ok = GL_CHECK("render");
    }
    return ok;
}

bool draw_frame(Renderer* r, const WmFrameTarget* target,
                const WmTextureView* views, size_t view_count) {
    if (r == nullptr || !r->ready || target == nullptr ||
        target->width == 0 || target->height == 0) {
        return false;
    }
    if (!r->quad.ready() || !r->shaders.ready()) {
        return false;
    }

    const RenderScene* scene = nullptr;
    if (auto it = r->scenes.find(target->output); it != r->scenes.end()) {
        scene = &it->second;
    }
    const std::vector<RenderItem> items =
        build_items(*target, views, view_count, scene);
    Uniforms base_u = query_uniforms(r->shaders.base());
    Uniforms external_u;
    if (r->shaders.has_external()) {
        external_u = query_uniforms(r->shaders.external());
    }
    const Mat4 ortho =
        ortho_physical(static_cast<float>(target->width),
                       static_cast<float>(target->height), true);

    GlStateGuard guard;
    const bool ok =
        draw_items(*r, *target, items, base_u, external_u, ortho);
    if (!GL_CHECK("render")) {
        return false;
    }
    return ok;
}

} // namespace

bool renderer_init(Renderer& r) {
    if (r.ready) {
        renderer_shutdown(r);
    }
    if (glGetString(GL_VERSION) == nullptr) {
        LOG_E("render", "renderer_init requires a current GLES2 context");
        return false;
    }
    r.caps = probe_gl_capabilities();
    if (!r.shaders.init()) {
        LOG_E("render", "renderer_init failed: base shaders unavailable");
        return false;
    }
    if (!r.quad.init()) {
        r.shaders.destroy();
        return false;
    }
    if (!GL_CHECK("render")) {
        LOG_E("render", "renderer_init failed: GL error");
        r.quad.destroy();
        r.shaders.destroy();
        return false;
    }
    r.ready = true;
    return true;
}

void renderer_shutdown(Renderer& r) {
    r.quad.destroy();
    r.shaders.destroy();
    r.caps = GlCapabilities{};
    r.scenes.clear();
    r.ready = false;
}

void renderer_set_scene(Renderer& r, WmOutputId output, const RenderScene& scene) {
    r.scenes[output] = scene;
}

void renderer_clear_scene(Renderer& r, WmOutputId output) {
    r.scenes.erase(output);
}

bool renderer_draw_callback(void* user, const WmFrameTarget* target,
                            const WmTextureView* views, size_t view_count) {
    try {
        return draw_frame(static_cast<Renderer*>(user), target, views,
                          view_count);
    } catch (...) {
        return false;
    }
}

} // namespace wm::render
