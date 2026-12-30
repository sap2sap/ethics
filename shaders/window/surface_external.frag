#extension GL_OES_EGL_image_external : require

precision mediump float;

uniform samplerExternalOES u_texture;
uniform float u_opacity;

varying vec2 v_uv;

void main() {
    vec4 texel = texture2D(u_texture, v_uv);
    gl_FragColor = vec4(texel.rgb, texel.a * u_opacity);
}
