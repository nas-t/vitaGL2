#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 colour;
layout(binding = 0) uniform sampler2D uTex;
uniform vec4 uColour;
uniform float uScale;
void main() { colour = texture(uTex, vUv) * uColour * uScale; }
