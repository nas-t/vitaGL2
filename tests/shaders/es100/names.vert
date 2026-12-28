attribute vec2 place;
attribute vec4 sample; // a keyword of GLSL 4.50
uniform mat4 mvp;
uniform mat3 turn;
varying vec4 color;

void main() {
	color = sample;
	gl_Position = mvp * vec4(turn * vec3(place, 1.0), 1.0);
}
