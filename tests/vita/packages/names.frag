precision highp float;

struct lamp { vec3 color; float power; };

uniform lamp lamps[2];
uniform vec2 window;
uniform mat2 small;
uniform sampler2D texture;
varying vec4 v;

void main() {
	vec2 p = small * (gl_FragCoord.xy / window);
	gl_FragColor = vec4(p * v.xy, lamps[1].color.b * lamps[1].power, 1.0) * texture2D(texture, v.zz);
}
