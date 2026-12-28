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
 * shader_package.c:
 * Reader for the packages of tools/vglpack.py. Nothing here touches sceGxm or the state of OpenGL
 */

#include "shared.h"
#include "shader_package.h"

// Packages may lie at any address, so nothing is read through pointers to structs
#define READ(dst, p, at) vgl_fast_memcpy(&(dst), (p)->data + (at), sizeof(dst))

static uint32_t crc32(const uint8_t *data, uint32_t size) {
	static const uint32_t table[16] = {
		0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
		0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C
	};
	uint32_t crc = 0xFFFFFFFF;
	while (size--) {
		crc ^= *data++;
		crc = crc >> 4 ^ table[crc & 15];
		crc = crc >> 4 ^ table[crc & 15];
	}
	return ~crc;
}

static GLboolean inside(uint32_t size, uint32_t at, uint32_t num, uint32_t item_size) {
	return at <= size && num <= (size - at) / item_size;
}

GLboolean is_shader_package(const void *data, GLsizei size) {
	uint32_t magic;
	if (!data || size < (GLsizei)sizeof(magic)) {
		return GL_FALSE;
	}
	vgl_fast_memcpy(&magic, data, sizeof(magic));
	return magic == PACKAGE_MAGIC;
}

GLboolean open_shader_package(shader_package *p, const void *data, GLsizei size, char *error, size_t error_size) {
	static const char *names[2] = {"vertex", "fragment"};
	static const GLenum types[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
	p->data = (const uint8_t *)data;
	if (!is_shader_package(data, size)) {
		snprintf(error, error_size, "This is no shader package.");
		return GL_FALSE;
	}
	if (size < (GLsizei)(sizeof(package_header) + sizeof(p->stages))) {
		snprintf(error, error_size, "The shader package is cut off: it has only %d bytes.", (int)size);
		return GL_FALSE;
	}
	READ(p->header, p, 0);
	if (p->header.major != PACKAGE_VERSION) {
		snprintf(error, error_size, "The shader package has format %u.%u, this vitaGL2 reads format %u. Please make it again with tools/vglpack.py.",
			p->header.major, p->header.minor, PACKAGE_VERSION);
		return GL_FALSE;
	}
	if (p->header.size != (uint32_t)size) {
		snprintf(error, error_size, "The shader package should have %u bytes, but %d were given.", (unsigned)p->header.size, (int)size);
		return GL_FALSE;
	}
	const uint32_t skip = offsetof(package_header, target);
	if (crc32(p->data + skip, size - skip) != p->header.crc) {
		snprintf(error, error_size, "The shader package is damaged: its content does not fit the checksum.");
		return GL_FALSE;
	}
	READ(p->stages, p, sizeof(package_header));
	for (int i = 0; i < 2; i++) {
		const package_stage *s = &p->stages[i];
		uint32_t magic = 0;
		if (s->type == types[i] && s->gxp_size > 0x30 && inside(size, s->gxp, s->gxp_size, 1) && inside(size, s->symbols, s->symbols_num, sizeof(package_symbol))) {
			READ(magic, p, s->gxp);
		}
		if (magic != 0x00505847) { // GXP
			snprintf(error, error_size, "The shader package has no valid %s shader.", names[i]);
			return GL_FALSE;
		}
	}
	return GL_TRUE;
}

param_type *get_package_types(const shader_package *p, int stage, uint32_t parameters_num) {
	const package_stage *s = &p->stages[stage];
	param_type *types = (param_type *)vglCalloc(parameters_num + 1, sizeof(param_type));
	for (uint32_t i = 0; types && i < s->symbols_num; i++) {
		package_symbol symbol;
		READ(symbol, p, s->symbols + i * sizeof(symbol));
		if ((symbol.kind == PACKAGE_ATTRIBUTE || symbol.kind == PACKAGE_UNIFORM) && symbol.parameter < parameters_num) {
			types[symbol.parameter].type = symbol.type;
			types[symbol.parameter].size = symbol.size;
		}
	}
	return types;
}
