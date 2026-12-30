#pragma once

#include <GLES2/gl2.h>

#include <string>
#include <unordered_map>

namespace wm::render {

class ShaderProgram {
public:
    ShaderProgram() = default;
    ~ShaderProgram();
    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;
    ShaderProgram(ShaderProgram&&) = delete;
    ShaderProgram& operator=(ShaderProgram&&) = delete;

    bool build(const char* vertex_source, const char* fragment_source);
    void destroy();
    bool valid() const { return program_ != 0; }
    GLuint id() const { return program_; }
    GLint uniform(const char* name);

private:
    GLuint program_ = 0;
    std::unordered_map<std::string, GLint> uniforms_;
};

class ShaderLibrary {
public:
    ShaderLibrary() = default;
    ~ShaderLibrary();
    ShaderLibrary(const ShaderLibrary&) = delete;
    ShaderLibrary& operator=(const ShaderLibrary&) = delete;
    ShaderLibrary(ShaderLibrary&&) = delete;
    ShaderLibrary& operator=(ShaderLibrary&&) = delete;

    bool init();
    void destroy();
    bool ready() const { return base_.valid(); }
    bool has_external() const { return external_.valid(); }
    ShaderProgram& base() { return base_; }
    ShaderProgram& external() { return external_; }

private:
    ShaderProgram base_;
    ShaderProgram external_;
};

} // namespace wm::render
