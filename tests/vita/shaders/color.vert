attribute vec4 position;
attribute vec4 color;
uniform mat4 mvp;
varying vec4 v_color;
void main() {
	gl_Position = mvp * position;
	gl_PointSize = 12.0;
	v_color = color;
}
