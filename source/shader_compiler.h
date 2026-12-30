/*
 * This file is part of vitaGL2
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation, version 3 of the License, or (at your option) any later version.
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
 * shader_compiler.h:
 * GLSL to GXP at run time with vita-shaderc. The library is C++, this is the only door to it
 */

#ifndef _SHADER_COMPILER_H_
#define _SHADER_COMPILER_H_

#include "vitaGL.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_SIZED_SAMPLERS 16

// Type of a shader parameter as OpenGL names it
typedef struct {
	GLenum type; // 0 if not known
	GLint size;
} param_type;

typedef struct {
	char name[64];
} glsl_samplers_info;

// A shader in the form that the backend of vita-shaderc takes
typedef struct {
	char *text; // GLSL 4.50. To be freed with vgl_free
	GLboolean es100; // The source was GLSL ES 1.00
	GLboolean full_precision; // Colors of textures keep 32 bits
	uint8_t sized_samplers_num; // Samplers whose size textureSize asks for, see HAVE_GLSL_TEXTURE_SIZE
	glsl_samplers_info sized_samplers[MAX_SIZED_SAMPLERS];
} translated_shader;

typedef struct {
	void *gxp; // To be freed with vgl_free, as types
	uint32_t size;
	param_type *types; // One for every parameter, only if asked for
} compiled_shader;

// All of these return GL_FALSE on errors. The messages of the compiler, also warnings, are added to log (NULL or a text to be freed with vgl_free)

// other is the source of the other stage or NULL: both number the varyings alike
GLboolean translate_glsl(const char *source, const char *other, GLboolean is_fragment, translated_shader *out, char **log);
GLboolean compile_glsl(const translated_shader *in, GLboolean is_fragment, GLboolean want_types, compiled_shader *out, char **log);
GLboolean check_glsl_pair(const void *vertex, uint32_t vertex_size, const void *fragment, uint32_t fragment_size, char **log);

// Ends the thread of the compiler. The next shader starts it again
void stop_shader_compiler(void);

#ifdef __cplusplus
}
#endif

#endif
