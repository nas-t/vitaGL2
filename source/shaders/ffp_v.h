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
	Fixed Masks:
	0x01 = Normal
	0x02 = Tex0
	0x04 = Tex1
	0x08 = Tex2
*/

const char *ffp_vert_src =
R"(#version 450
#define clip_planes_num %d
#define num_textures %d
#define has_colors %d
#define lights_num %d
#define lighting %d
#define shading_mode %d
#define normalization %d
#define fixed_mode_mask %d
#define fixed_mode_pos %d
#define calculate_wvp %d
#define interp %d

#if interp == 1
#define VARYING mediump
#else
#define VARYING
#endif

// Attributes in GL_FIXED arrive as they are and get their value here
float GLFixedToFloat(float v) {
	int bits = floatBitsToInt(v);
	return float(bits >> 16) + float(bits & 0xFFFF) * (1.0 / 65536.0);
}
vec2 GLFixed2ToFloat2(vec2 v) { return vec2(GLFixedToFloat(v.x), GLFixedToFloat(v.y)); }
vec3 GLFixed3ToFloat3(vec3 v) { return vec3(GLFixedToFloat(v.x), GLFixedToFloat(v.y), GLFixedToFloat(v.z)); }
vec4 GLFixed4ToFloat4(vec4 v) { return vec4(GLFixedToFloat(v.x), GLFixedToFloat(v.y), GLFixedToFloat(v.z), GLFixedToFloat(v.w)); }

layout(location = 0) in vec4 Nposition;
#if num_textures > 0
layout(location = 1) in vec2 Otexcoord0;
layout(location = 0) out VARYING vec2 vTexcoord;
#endif
#if num_textures > 1
layout(location = 7) in vec2 Utexcoord1;
layout(location = 1) out VARYING vec2 vTexcoord2;
#endif
#if num_textures > 2
layout(location = 8) in vec2 Vtexcoord2;
layout(location = 2) out VARYING vec2 vTexcoord3;
#endif
#if has_colors == 1 || lighting == 1
layout(location = 2) in vec4 Pcolor; // We re-use this for ambient values when lighting is on
layout(location = 8) out mediump vec4 vColor;
#endif
#if lighting == 1
layout(location = 3) in vec4 Qdiff;
layout(location = 5) in vec4 Semission;
#if lights_num > 0
layout(location = 4) in vec4 Rspec;
layout(location = 6) in vec3 Tnormals;
#endif
#if shading_mode == 1 // GL_PHONG_WIN
layout(location = 5) out mediump vec4 vDiffuse;
layout(location = 7) out mediump vec4 vEmission;
#if lights_num > 0
layout(location = 3) out VARYING vec3 vNormal;
layout(location = 4) out VARYING vec3 vEcPosition;
layout(location = 6) out mediump vec4 vSpecular;
#endif
#endif
#endif
#if clip_planes_num > 0
out float gl_ClipDistance[clip_planes_num];
uniform vec4 Hclip_planes_eq[clip_planes_num];
#endif
#if clip_planes_num > 0 || (lighting == 1 && lights_num > 0) || calculate_wvp == 1
uniform mat4 Imodelview;
#endif
uniform mat4 Jwvp; // The projection matrix if calculate_wvp is 1
#if num_textures > 0
uniform mat4 Ktexmat[num_textures];
#endif
uniform float Mpoint_size;
#if lighting == 1 && lights_num > 0
uniform mat3 Lnormal_mat;
#endif

%s

void main() {
	vec4 position = Nposition;
#if fixed_mode_pos == 1
	position.xy = GLFixed2ToFloat2(position.xy);
#endif
#if fixed_mode_pos == 2
	position.xyz = GLFixed3ToFloat3(position.xyz);
#endif
#if fixed_mode_pos == 3
	position = GLFixed4ToFloat4(position);
#endif
#if clip_planes_num > 0 || (lighting == 1 && lights_num > 0) || calculate_wvp == 1
	vec4 modelpos = position * Imodelview;
#endif
#if calculate_wvp == 1
	gl_Position = modelpos * Jwvp;
#else
	gl_Position = position * Jwvp;
#endif
#if clip_planes_num > 0
	for (int i = 0; i < clip_planes_num; i++) {
		gl_ClipDistance[i] = dot(modelpos, Hclip_planes_eq[i]);
	}
#endif
	gl_PointSize = Mpoint_size;

#if num_textures > 0
	vec2 uv0 = Otexcoord0;
#if (fixed_mode_mask & 0x02) != 0
	uv0 = GLFixed2ToFloat2(uv0);
#endif
	vTexcoord = (vec4(uv0, 0.0, 1.0) * Ktexmat[0]).xy;
#endif
#if num_textures > 1
	vec2 uv1 = Utexcoord1;
#if (fixed_mode_mask & 0x04) != 0
	uv1 = GLFixed2ToFloat2(uv1);
#endif
	vTexcoord2 = (vec4(uv1, 0.0, 1.0) * Ktexmat[1]).xy;
#endif
#if num_textures > 2
	vec2 uv2 = Vtexcoord2;
#if (fixed_mode_mask & 0x08) != 0
	uv2 = GLFixed2ToFloat2(uv2);
#endif
	vTexcoord3 = (vec4(uv2, 0.0, 1.0) * Ktexmat[2]).xy;
#endif

#if lighting == 1
#if lights_num > 0
	vec3 normal = Tnormals;
#if (fixed_mode_mask & 0x01) != 0
	normal = GLFixed3ToFloat3(normal);
#endif
	normal = normal * Lnormal_mat;
#if normalization == 1
	normal = normalize(normal);
#endif
	vec3 ecPosition = modelpos.xyz / modelpos.w;
#endif
#if shading_mode == 1 // GL_PHONG_WIN
	vColor = clamp(Pcolor, 0.0, 1.0);
	vDiffuse = Qdiff;
	vEmission = Semission;
#if lights_num > 0
	vNormal = normal;
	vEcPosition = ecPosition;
	vSpecular = Rspec;
#endif
#else // GL_SMOOTH
	vec3 color = Semission.rgb + Pcolor.rgb * Flight_global_ambient.rgb;
#if lights_num > 0
	vec4 Ambient = vec4(0.0);
	vec4 Diffuse = vec4(0.0);
	vec4 Specular = vec4(0.0);
	for (int i = 0; i < lights_num; i++) {
		calculate_light(i, ecPosition, normal, Ambient, Diffuse, Specular);
	}
	color += Ambient.rgb * Pcolor.rgb + Diffuse.rgb * Qdiff.rgb + Specular.rgb * Rspec.rgb;
#endif
	vColor = clamp(vec4(color, Qdiff.a), 0.0, 1.0);
#endif
#elif has_colors == 1
	vColor = clamp(Pcolor, 0.0, 1.0);
#endif
}
)";
