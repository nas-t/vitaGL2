precision highp float;
varying vec4 v_color;
void main() {
	if (v_color.a > 0.9) discard;
	gl_FragColor = v_color;
}
