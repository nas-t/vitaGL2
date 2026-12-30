precision highp float;

uniform samplerCube skybox;

varying vec3 texcoords;

void main() {
	gl_FragColor = textureCube(skybox, texcoords);
}
