// GLSL ES 1.00 as applications for OpenGL ES 2.0 write it. The fragment shader does not use vUnused
attribute vec3 aPos;
attribute vec2 aUv;
uniform mat4 uMvp;
uniform mat2 uTurn;
varying lowp vec4 vColour;
varying vec3 vUnused;
varying vec2 vUv;

void main() {
	vUnused = aPos;
	vUv = uTurn * aUv;
	vColour = vec4(aPos, 1.0);
	gl_Position = uMvp * vec4(aPos, 1.0);
}
