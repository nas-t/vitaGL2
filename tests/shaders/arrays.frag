#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 colour;
uniform float uWeights[3];
uniform vec2 uOffsets[3];
uniform mat2 uTurn;
uniform mat3 uMix;
uniform vec3 uTint;
uniform int uCount;
void main() {
	vec2 p = uTurn * (vUv + uOffsets[0] * uWeights[0] + uOffsets[1] * uWeights[1] + uOffsets[2] * uWeights[2]);
	colour = vec4(uMix * (uTint * p.xyx), float(uCount));
}
