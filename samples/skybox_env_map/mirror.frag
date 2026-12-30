precision highp float;

// Cube sampler for our skybox
uniform samplerCube skybox;

// Camera position
uniform vec3 camera_pos;

varying vec3 wNormal;
varying vec3 wPosition;

void main() {
	gl_FragColor = textureCube(skybox, reflect(normalize(wPosition - camera_pos), normalize(wNormal)));
}
