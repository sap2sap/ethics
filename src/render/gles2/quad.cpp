#include "wm/render/quad.hpp"

#include "wm/util/log.hpp"

namespace wm::render {
namespace {

constexpr GLfloat kUnitQuadVertices[] = {
    0.0f, 0.0f,
    1.0f, 0.0f,
    0.0f, 1.0f,
    1.0f, 1.0f,
};
constexpr GLsizei kUnitQuadVertexCount = 4;

} // namespace

UnitQuad::~UnitQuad() {
    destroy();
}

bool UnitQuad::init() {
    destroy();
    glGenBuffers(1, &vbo_);
    if (vbo_ == 0 || glGetError() != GL_NO_ERROR) {
        LOG_E("render", "unit quad: glGenBuffers failed");
        destroy();
        return false;
    }
    GLint previous_buffer = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous_buffer);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kUnitQuadVertices),
                 kUnitQuadVertices, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(previous_buffer));
    if (glGetError() != GL_NO_ERROR) {
        LOG_E("render", "unit quad: glBufferData failed");
        destroy();
        return false;
    }
    return true;
}

void UnitQuad::destroy() {
    if (vbo_ != 0) {
        glDeleteBuffers(1, &vbo_);
        vbo_ = 0;
    }
}

void UnitQuad::draw(GLuint program) const {
    if (vbo_ == 0 || program == 0) {
        return;
    }
    const GLint location = glGetAttribLocation(program, "a_pos");
    if (location < 0) {
        return;
    }
    const GLuint index = static_cast<GLuint>(location);

    GLint previous_buffer = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous_buffer);
    GLint previous_enabled = GL_FALSE;
    glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &previous_enabled);
    GLint previous_size = 4;
    glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_SIZE, &previous_size);
    GLint previous_type = GL_FLOAT;
    glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_TYPE, &previous_type);
    GLint previous_normalized = GL_FALSE;
    glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED,
                        &previous_normalized);
    GLint previous_stride = 0;
    glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &previous_stride);
    GLint previous_attrib_buffer = 0;
    glGetVertexAttribiv(index, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,
                        &previous_attrib_buffer);
    void* previous_pointer = nullptr;
    glGetVertexAttribPointerv(index, GL_VERTEX_ATTRIB_ARRAY_POINTER,
                              &previous_pointer);

    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(index);
    glVertexAttribPointer(index, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, kUnitQuadVertexCount);

    glBindBuffer(GL_ARRAY_BUFFER,
                 static_cast<GLuint>(previous_attrib_buffer));
    glVertexAttribPointer(index, previous_size,
                          static_cast<GLenum>(previous_type),
                          static_cast<GLboolean>(previous_normalized),
                          previous_stride, previous_pointer);
    if (previous_enabled == GL_FALSE) {
        glDisableVertexAttribArray(index);
    }
    glBindBuffer(GL_ARRAY_BUFFER, static_cast<GLuint>(previous_buffer));
}

} // namespace wm::render
