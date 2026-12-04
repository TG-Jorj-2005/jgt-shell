#version 300 es
precision highp float;

layout(location = 0) in vec2 pixel;
layout(location = 1) in vec2 local;
layout(location = 2) in vec2 uv;
layout(location = 3) in vec4 color;

uniform vec2 viewport;
out vec2 vPixel;
out vec2 vLocal;
out vec2 vUv;
out vec4 vColor;

void main() {
    gl_Position = vec4(pixel / viewport * vec2(2.0, -2.0) + vec2(-1.0, 1.0), 0.0, 1.0);
    vPixel = pixel;
    vLocal = local;
    vUv = uv;
    vColor = color;
}
