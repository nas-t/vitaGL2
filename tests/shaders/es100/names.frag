precision mediump float;

struct lamp { vec3 color; float power; };

uniform lamp lamps[2];
uniform mat2 small;
uniform float weights[3];
uniform bool on;
uniform ivec2 grid;
uniform sampler2D texture; // the name of a type in Cg
uniform samplerCube sky;
varying vec4 color;

void main() {
	vec2 p = small * gl_FragCoord.xy / vec2(grid);
	gl_FragColor = color * texture2D(texture, p) + textureCube(sky, lamps[1].color) * lamps[0].power;
	gl_FragColor *= on ? weights[2] : weights[1];
}
