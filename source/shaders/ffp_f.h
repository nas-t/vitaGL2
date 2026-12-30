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

const char *ffp_frag_src =
R"(#version 450
#define alpha_test_mode %d
#define num_textures %d
#define has_colors %d
#define fog_mode %d
#define pass0_func texenv%d
#define pass1_func texenv%d
#define pass2_func texenv%d
#define lights_num %d
#define lighting %d
#define shading_mode %d
#define point_sprite %d
#define interp %d
#define srgb_mode %d

precision highp float;
precision highp int;

#if interp == 1
#define VARYING mediump
#else
#define VARYING
#endif

// 16 bits are enough for colors, but not for comparing alpha with a value exactly
#if alpha_test_mode < 6
#define COLOR highp
#else
#define COLOR mediump
#endif

layout(location = 0) out COLOR vec4 result;
#if num_textures > 0
layout(location = 0) in VARYING vec2 vTexcoord;
layout(binding = 0) uniform COLOR sampler2D tex0;
uniform vec4 ItexEnvColor[num_textures];
uniform vec2 Opass0_scale;
#endif
#if num_textures > 1
layout(location = 1) in VARYING vec2 vTexcoord2;
layout(binding = 1) uniform COLOR sampler2D tex1;
uniform vec2 Ppass1_scale;
#endif
#if num_textures > 2
layout(location = 2) in VARYING vec2 vTexcoord3;
layout(binding = 2) uniform COLOR sampler2D tex2;
uniform vec2 Qpass2_scale;
#endif
#if has_colors == 1 || lighting == 1
layout(location = 8) in COLOR vec4 vColor;
#endif
#if lighting == 1 && shading_mode == 1 // GL_PHONG_WIN
layout(location = 5) in mediump vec4 vDiffuse;
layout(location = 7) in mediump vec4 vEmission;
#if lights_num > 0
layout(location = 3) in VARYING vec3 vNormal;
layout(location = 4) in VARYING vec3 vEcPosition;
layout(location = 6) in mediump vec4 vSpecular;
#endif
#endif
uniform float JalphaCut;
uniform vec4 KfogColor;
uniform vec4 LtintColor;
uniform float Mfog_range;
uniform float Nfog_far;
uniform float Hfog_density;

%s
%s

void main() {
#if alpha_test_mode == 6
	discard;
#endif
#if lighting == 1 && shading_mode == 1 // GL_PHONG_WIN
	vec3 lit = vEmission.rgb + vColor.rgb * Flight_global_ambient.rgb;
#if lights_num > 0
	vec4 Ambient = vec4(0.0);
	vec4 Diffuse = vec4(0.0);
	vec4 Specular = vec4(0.0);
	for (int i = 0; i < lights_num; i++) {
		calculate_light(i, vEcPosition, vNormal, Ambient, Diffuse, Specular);
	}
	lit += Ambient.rgb * vColor.rgb + Diffuse.rgb * vDiffuse.rgb + Specular.rgb * vSpecular.rgb;
#endif
	COLOR vec4 color = clamp(vec4(lit, vDiffuse.a), 0.0, 1.0);
#elif has_colors == 1 || lighting == 1
	COLOR vec4 color = vColor;
#else
	COLOR vec4 color = LtintColor;
#endif

	// Texture Environment
	COLOR vec4 texColor = color;
#if num_textures > 0
#if point_sprite > 0
	texColor = pass0_func(texture(tex0, gl_PointCoord), texColor, color, ItexEnvColor[0]);
#else
	texColor = pass0_func(texture(tex0, vTexcoord), texColor, color, ItexEnvColor[0]);
#endif
#endif
#if num_textures > 1
	texColor = pass1_func(texture(tex1, vTexcoord2), texColor, color, ItexEnvColor[1]);
#endif
#if num_textures > 2
	texColor = pass2_func(texture(tex2, vTexcoord3), texColor, color, ItexEnvColor[2]);
#endif

	// Alpha Test
#if alpha_test_mode == 0
	if (texColor.a < JalphaCut) discard;
#endif
#if alpha_test_mode == 1
	if (texColor.a <= JalphaCut) discard;
#endif
#if alpha_test_mode == 2
	if (texColor.a == JalphaCut) discard;
#endif
#if alpha_test_mode == 3
	if (texColor.a != JalphaCut) discard;
#endif
#if alpha_test_mode == 4
	if (texColor.a > JalphaCut) discard;
#endif
#if alpha_test_mode == 5
	if (texColor.a >= JalphaCut) discard;
#endif

	// Fogging
#if fog_mode < 3
	float fog_dist = gl_FragCoord.z / gl_FragCoord.w;
#if fog_mode == 0 // GL_LINEAR
	float vFog = (Nfog_far - fog_dist) / Mfog_range;
#else
	const float LOG2E = 1.442695;
#if fog_mode == 1 // GL_EXP
	float vFog = exp(-Hfog_density * fog_dist * LOG2E);
#endif
#if fog_mode == 2 // GL_EXP2
	float vFog = exp(-Hfog_density * Hfog_density * fog_dist * fog_dist * LOG2E);
#endif
#endif
	texColor.rgb = mix(KfogColor.rgb, texColor.rgb, clamp(vFog, 0.0, 1.0));
#endif

#if srgb_mode == 1
	vec3 higher = 1.055 * pow(texColor.rgb, vec3(1.0 / 2.4)) - 0.055;
	vec3 lower = texColor.rgb * 12.92;
	texColor.rgb = mix(higher, lower, lessThan(texColor.rgb, vec3(0.0031308)));
#endif
	result = texColor;
}
)";
