#ifdef GL_ES
precision mediump float;
#endif
#define GAMMA(x) ((x) * (x))
varying vec2 vUv;
varying lowp vec4 vColour;
uniform sampler2D uBase;
uniform sampler2D uLight;
uniform float uWeights[3];

void main() {
	if (vColour.a < 0.1) discard;
	gl_FragColor = GAMMA(texture2D(uBase, vUv)) * uWeights[1] + texture2D(uLight, vUv) * uWeights[2] * vColour;
}
