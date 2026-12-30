#pragma once

#include <GLES2/gl2.h>

namespace wm::render {

class UnitQuad {
public:
    UnitQuad() = default;
    ~UnitQuad();
    UnitQuad(const UnitQuad&) = delete;
    UnitQuad& operator=(const UnitQuad&) = delete;
    UnitQuad(UnitQuad&&) = delete;
    UnitQuad& operator=(UnitQuad&&) = delete;

    bool init();
    void destroy();
    bool ready() const { return vbo_ != 0; }
    GLuint vbo() const { return vbo_; }
    void draw(GLuint program) const;

private:
    GLuint vbo_ = 0;
};

} // namespace wm::render
