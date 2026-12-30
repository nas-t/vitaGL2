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
 * tex_env.h:
 * The texture environments in GLSL. texcol is the color of the texture, prepass the result of the unit before it
 */

const char *add_src =
R"(COLOR vec4 texenv3(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	return vec4(clamp(texcol.rgb + prepass.rgb, 0.0, 1.0), texcol.a * prepass.a);
}
)";

const char *blend_src =
R"(COLOR vec4 texenv2(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	return vec4(mix(prepass.rgb, texenvcol.rgb, texcol.rgb), texcol.a * prepass.a);
}
)";

const char *decal_src =
R"(COLOR vec4 texenv1(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	return vec4(mix(prepass.rgb, texcol.rgb, texcol.a), prepass.a);
}
)";

const char *modulate_src =
R"(COLOR vec4 texenv0(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	return texcol * prepass;
}
)";

const char *replace_src =
R"(COLOR vec4 texenv4(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	return texcol;
}
)";

#ifndef DISABLE_TEXTURE_COMBINER
const char *calc_funcs[] = {
	"%s * %s", // GL_MODULATE
	"%s + %s - 0.5", // GL_ADD_SIGNED
	"(%s * %s + %s * (1.0 - %s))", // GL_INTERPOLATE
	"%s + %s", // GL_ADD
	"%s", // GL_REPLACE
	"%s - %s", // GL_SUBTRACT
	"4.0 * dot(vec3(%s) - 0.5, vec3(%s) - 0.5)", // GL_DOT3_RGB
};

const char *operands[] = {
	"texcol", // GL_TEXTURE
	"texenvcol", // GL_CONSTANT
	"fragcol", // GL_PRIMARY_COLOR
	"prepass" // GL_PREVIOUS
};

const char *op_modes[] = {
	"%s.rgb", // GL_SRC_COLOR
	"(1.0 - %s.rgb)", // GL_ONE_MINUS_SRC_COLOR
	"%s.a", // GL_SRC_ALPHA
	"(1.0 - %s.a)" // GL_ONE_MINUS_SRC_ALPHA
};

const char *combine_src =
R"(COLOR vec4 texenv5%d(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	COLOR vec3 rgb = vec3(%s) * %cpass%d_scale.x;
	COLOR float a = (%s) * %cpass%d_scale.y;
	return clamp(vec4(rgb, a), 0.0, 1.0);
}
)";

const char *combine_dot3_rgba_src =
R"(COLOR vec4 texenv5%d(COLOR vec4 texcol, COLOR vec4 prepass, COLOR vec4 fragcol, COLOR vec4 texenvcol) {
	COLOR float v = %s;
	return clamp(vec4(vec3(v) * %cpass%d_scale.x, v * %cpass%d_scale.y), 0.0, 1.0);
}
)";
#endif
