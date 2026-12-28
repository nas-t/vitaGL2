precision highp float;
varying vec4 v_color;
uniform float weights[3];
uniform vec2 offsets[3];
uniform mat2 turn;
uniform mat3 mix3;
uniform vec3 tint;
uniform int count;
void main() {
	vec2 p = turn * (offsets[0] * weights[0] + offsets[1] * weights[1] + offsets[2] * weights[2]);
	gl_FragColor = vec4(mix3 * vec3(p, float(count) * 0.125) * tint, 1.0) + v_color * 0.0;
}
