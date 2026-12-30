precision highp float;

attribute vec2 a_pos;

uniform mat4 u_matrix;
uniform vec4 u_box;

varying vec2 v_uv;

void main() {
    vec2 world = u_box.xy + a_pos * u_box.zw;
    v_uv = a_pos;
    gl_Position = u_matrix * vec4(world, 0.0, 1.0);
}
