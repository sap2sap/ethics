#include "wm/render/shader_library.hpp"

#include <cstddef>
#include <string>

#include "wm/util/log.hpp"
#include "shaders.hpp"

namespace wm::render {
namespace {

const char* path_for_source(const char* source) {
    for (std::size_t i = 0; i < wm::shaders::kShaderCount; ++i) {
        if (wm::shaders::kShaderSources[i].source == source) {
            return wm::shaders::kShaderSources[i].name;
        }
    }
    return "<embedded shader>";
}

std::string read_info_log(GLuint object, bool is_program) {
    GLint length = 0;
    if (is_program) {
        glGetProgramiv(object, GL_INFO_LOG_LENGTH, &length);
    } else {
        glGetShaderiv(object, GL_INFO_LOG_LENGTH, &length);
    }
    if (length <= 0) {
        return {};
    }
    std::string log(static_cast<std::size_t>(length), '\0');
    GLsizei written = 0;
    if (is_program) {
        glGetProgramInfoLog(object, length, &written, log.data());
    } else {
        glGetShaderInfoLog(object, length, &written, log.data());
    }
    if (written > 0 && static_cast<std::size_t>(written) <= log.size()) {
        log.resize(static_cast<std::size_t>(written));
    }
    while (!log.empty() && (log.back() == '\n' || log.back() == '\r')) {
        log.pop_back();
    }
    return log;
}

GLuint compile_shader(GLenum type, const char* source, const char* path) {
    GLuint shader = glCreateShader(type);
    if (shader == 0) {
        LOG_E("render", "shader %s: glCreateShader failed", path);
        return 0;
    }
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    std::string log = read_info_log(shader, false);
    if (ok != GL_TRUE) {
        LOG_E("render", "shader %s compile failed: %s", path,
              log.empty() ? "(no info log)" : log.c_str());
        glDeleteShader(shader);
        return 0;
    }
    if (!log.empty()) {
        LOG_D("render", "shader %s info log: %s", path, log.c_str());
    }
    return shader;
}

bool link_program(GLuint vertex_shader, GLuint fragment_shader,
                  const char* vertex_path, const char* fragment_path,
                  GLuint& out_program) {
    GLuint program = glCreateProgram();
    if (program == 0) {
        LOG_E("render", "program %s + %s: glCreateProgram failed", vertex_path,
              fragment_path);
        return false;
    }
    glAttachShader(program, vertex_shader);
    glAttachShader(program, fragment_shader);
    glLinkProgram(program);
    GLint ok = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &ok);
    std::string log = read_info_log(program, true);
    if (ok != GL_TRUE) {
        LOG_E("render", "program %s + %s link failed: %s", vertex_path,
              fragment_path, log.empty() ? "(no info log)" : log.c_str());
        glDeleteProgram(program);
        return false;
    }
    if (!log.empty()) {
        LOG_D("render", "program %s + %s info log: %s", vertex_path,
              fragment_path, log.c_str());
    }
    out_program = program;
    return true;
}

} // namespace

ShaderProgram::~ShaderProgram() {
    destroy();
}

bool ShaderProgram::build(const char* vertex_source, const char* fragment_source) {
    destroy();
    if (vertex_source == nullptr || fragment_source == nullptr) {
        LOG_E("render", "shader program: missing embedded source");
        return false;
    }
    const char* vertex_path = path_for_source(vertex_source);
    const char* fragment_path = path_for_source(fragment_source);
    GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_source, vertex_path);
    if (vertex == 0) {
        return false;
    }
    GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_source, fragment_path);
    if (fragment == 0) {
        glDeleteShader(vertex);
        return false;
    }
    GLuint program = 0;
    bool ok = link_program(vertex, fragment, vertex_path, fragment_path, program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    if (!ok) {
        return false;
    }
    program_ = program;
    uniforms_.clear();
    return true;
}

void ShaderProgram::destroy() {
    if (program_ != 0) {
        glDeleteProgram(program_);
        program_ = 0;
    }
    uniforms_.clear();
}

GLint ShaderProgram::uniform(const char* name) {
    if (program_ == 0 || name == nullptr) {
        return -1;
    }
    auto it = uniforms_.find(name);
    if (it != uniforms_.end()) {
        return it->second;
    }
    GLint location = glGetUniformLocation(program_, name);
    uniforms_.emplace(name, location);
    return location;
}

ShaderLibrary::~ShaderLibrary() {
    destroy();
}

bool ShaderLibrary::init() {
    destroy();
    if (!base_.build(wm::shaders::kCommonQuadVert, wm::shaders::kWindowSurfaceFrag)) {
        LOG_E("render", "fatal: base shader program failed to build");
        destroy();
        return false;
    }
    if (!external_.build(wm::shaders::kCommonQuadVert,
                         wm::shaders::kWindowSurfaceExternalFrag)) {
        LOG_W("render", "external surface shader failed to build; external textures disabled");
        external_.destroy();
    }
    return true;
}

void ShaderLibrary::destroy() {
    external_.destroy();
    base_.destroy();
}

} // namespace wm::render
