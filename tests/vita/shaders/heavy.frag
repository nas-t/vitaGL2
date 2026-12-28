precision highp float;
varying vec4 v_color;
void main() {
	vec4 c = v_color;
	for (int i = 0; i < 12; i++) c = fract(c * c.yzwx * 1.7 + vec4(0.13, 0.37, 0.71, 0.93));
	gl_FragColor = c;
}
