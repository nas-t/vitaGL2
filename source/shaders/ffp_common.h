#ifndef _FFP_COMMON_H_
#define _FFP_COMMON_H_

/*
 * This file is part of vitaGL2
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation, version 3 of the License, or (at your
 * option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * ffp_common.h:
 * What the vertex and the fragment shader of the fixed function pipeline share. GLSL 450 for vita-shaderc, with plain
 * uniforms. The first letter of a uniform or attribute is its number, see the enums in shared.h and FFP_ATTRIB_POSITION
 */

// Lighting, in the vertex shader (GL_SMOOTH) or in the fragment shader (GL_PHONG_WIN)
const char *ffp_lights_src =
R"(
uniform vec4 Flight_global_ambient;
#if lights_num > 0
uniform vec4 Alights_ambients[lights_num];
uniform vec4 Blights_diffuses[lights_num];
uniform vec4 Clights_speculars[lights_num];
uniform vec4 Dlights_positions[lights_num];
uniform vec3 Elights_attenuations[lights_num];
uniform float Gshininess;

void calculate_light(int i, vec3 position, vec3 normal, inout vec4 Ambient, inout vec4 Diffuse, inout vec4 Specular) {
	vec3 VP;
	float attenuation = 1.0;
	if (Dlights_positions[i].w != 0.0) { // Point light
		VP = Dlights_positions[i].xyz / Dlights_positions[i].w - position;
		float d = length(VP);
		attenuation = 1.0 / (Elights_attenuations[i].x + Elights_attenuations[i].y * d + Elights_attenuations[i].z * d * d);
	} else { // Directional light
		VP = Dlights_positions[i].xyz;
	}
	VP = normalize(VP);
	float nDotVP = max(0.0, dot(normal, VP));
	Ambient += Alights_ambients[i] * attenuation;
	Diffuse += Blights_diffuses[i] * nDotVP * attenuation;
	if (nDotVP != 0.0) {
		float nDotHV = max(0.0, dot(normal, normalize(VP + vec3(0.0, 0.0, 1.0))));
		Specular += Clights_speculars[i] * pow(nDotHV, Gshininess) * attenuation;
	}
}
#endif
)";

#endif
