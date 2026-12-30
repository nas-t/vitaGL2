uniform mat4 projectionMatrix;
uniform mat4 viewMatrix;

attribute vec3 position;
varying vec3 texcoords;

void main() {
	texcoords = position;
	gl_Position = (projectionMatrix * viewMatrix * vec4(position, 1.0)).xyww;
}
