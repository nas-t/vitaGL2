#version 450
layout(location = 0) in vec4 aPos;
layout(location = 0) out vec2 vUv;
layout(std140, binding = 1) uniform Camera { mat4 view; vec4 eye; } camera;
void main() { gl_Position = camera.view * aPos + camera.eye; vUv = aPos.xy; }
