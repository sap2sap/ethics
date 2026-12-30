#include "wm/render/capabilities.hpp"

#include <GLES2/gl2.h>

#include <cstddef>
#include <cstring>

#include "wm/util/log.hpp"

namespace wm::render {
namespace {

bool has_extension(const char* extensions, const char* name) {
    if (extensions == nullptr || name == nullptr) {
        return false;
    }
    const std::size_t name_len = std::strlen(name);
    const char* cursor = extensions;
    while (*cursor != '\0') {
        while (*cursor == ' ') {
            ++cursor;
        }
        const char* token = cursor;
        while (*cursor != '\0' && *cursor != ' ') {
            ++cursor;
        }
        const std::size_t token_len = static_cast<std::size_t>(cursor - token);
        if (token_len == name_len && std::strncmp(token, name, name_len) == 0) {
            return true;
        }
    }
    return false;
}

const char* gl_string(GLenum name) {
    const GLubyte* value = glGetString(name);
    return value == nullptr ? "" : reinterpret_cast<const char*>(value);
}

} // namespace

GlCapabilities probe_gl_capabilities() {
    GlCapabilities caps;
    const char* extensions = gl_string(GL_EXTENSIONS);
    if (extensions[0] == '\0') {
        LOG_W("render", "GL extension query failed; assuming no optional GLES2 extensions");
    }

    caps.standard_derivatives =
        has_extension(extensions, "GL_OES_standard_derivatives");
    caps.external_image =
        has_extension(extensions, "GL_OES_EGL_image_external");
    caps.external_image_essl3 =
        has_extension(extensions, "GL_OES_EGL_image_external_essl3");
    caps.external_texture = caps.external_image || caps.external_image_essl3;

    GLint max_texture_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    caps.max_texture_size = static_cast<int>(max_texture_size);

    LOG_D("render", "GL vendor=%s renderer=%s version=%s", gl_string(GL_VENDOR),
          gl_string(GL_RENDERER), gl_string(GL_VERSION));
    LOG_I("render",
          "GL capabilities: OES_standard_derivatives=%s EGL_image_external=%s "
          "EGL_image_external_essl3=%s external_texture=%s max_texture_size=%d",
          caps.standard_derivatives ? "yes" : "no",
          caps.external_image ? "yes" : "no",
          caps.external_image_essl3 ? "yes" : "no",
          caps.external_texture ? "yes" : "no", caps.max_texture_size);
    return caps;
}

} // namespace wm::render
