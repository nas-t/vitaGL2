// Useful for when rendering an indoor environment
uniform float invertedNormals;

uniform mat4 modelMatrix;
uniform mat4 viewMatrix;
uniform mat4 projectionMatrix;
uniform mat3 normalMatrix;

attribute vec3 position;
attribute vec3 normal;
varying vec3 vNormal;

void main() {
    gl_Position = projectionMatrix * viewMatrix * modelMatrix * vec4(position, 1.0);
    
	if (invertedNormals == 1.0) {
		vNormal = normalMatrix * -normal;
	} else {
		vNormal = normalMatrix * normal;
	}
}
