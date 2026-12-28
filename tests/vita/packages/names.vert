attribute vec4 position;
attribute vec4 sample; // a keyword of GLSL 4.50, the GXP gets the old name back
uniform mat4 mvp;
uniform mat3 turn;
varying vec4 v;

void main() {
	v = vec4(turn * sample.xyz, 1.0);
	gl_Position = mvp * position;
}
