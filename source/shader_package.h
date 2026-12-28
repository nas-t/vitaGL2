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
 * shader_package.h:
 * Reader for the packages of tools/vglpack.py. The format is described in docs/shader-package.md
 */

#ifndef _SHADER_PACKAGE_H_
#define _SHADER_PACKAGE_H_

#define PACKAGE_MAGIC 0x504C4756 // VGLP
#define PACKAGE_VERSION 1 // Another number means that old programs cannot read the format
#define PACKAGE_NO_PARAMETER 0xFFFF

enum {
	PACKAGE_ATTRIBUTE = 1,
	PACKAGE_UNIFORM,
	PACKAGE_VARYING,
	PACKAGE_BLOCK
};

typedef struct {
	uint32_t magic;
	uint16_t major;
	uint16_t minor;
	uint32_t size; // Of the whole package
	uint32_t crc; // CRC-32 of everything that follows this field
	uint32_t target; // Version of the GXP format
	uint32_t compiler; // Positions of texts
	uint32_t options;
	uint32_t name;
	uint8_t key[32]; // SHA-256 of everything the package was made from
} package_header;

typedef struct {
	uint32_t type; // GL_VERTEX_SHADER, then GL_FRAGMENT_SHADER
	uint32_t gxp;
	uint32_t gxp_size;
	uint32_t symbols;
	uint32_t symbols_num;
} package_stage;

typedef struct {
	uint32_t name;
	uint16_t kind;
	uint16_t parameter; // Index of the parameter in the GXP
	uint32_t type; // As from glGetActiveUniform
	uint32_t size;
	uint32_t place; // Location of attributes and varyings, binding of samplers and blocks
} package_symbol;

typedef struct {
	const uint8_t *data;
	package_header header;
	package_stage stages[2];
} shader_package;

GLboolean is_shader_package(const void *data, GLsizei size);

// Checks everything the loader relies on. If the package is refused, the reason is written to error
GLboolean open_shader_package(shader_package *p, const void *data, GLsizei size, char *error, size_t error_size);

// GL types and sizes of the parameters of a program, in the order of the GXP. To be freed with vgl_free
param_type *get_package_types(const shader_package *p, int stage, uint32_t parameters_num);

#endif
