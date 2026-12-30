precision mediump float;

uniform sampler2D u_texture;
uniform float u_opacity;

varying vec2 v_uv;

void main() {
    vec4 texel = texture2D(u_texture, v_uv);
    gl_FragColor = vec4(texel.rgb, texel.a * u_opacity);
}
