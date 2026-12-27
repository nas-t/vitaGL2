#version 450
layout(location = 0) in vec4 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 0) out vec2 vUv;
uniform mat4 uMvp;
uniform float uScale;
void main() { gl_Position = uMvp * aPos; vUv = aUv * uScale; }
