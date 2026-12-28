/*
 * This file is part of vitaGL
 * Copyright 2017-2023 Rinnegatamante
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
 * programs.h:
 * Shader programs as the drawing code sees them. custom_shaders.c makes and changes them, shader_draw.c draws with them
 */

#ifndef _PROGRAMS_H_
#define _PROGRAMS_H_

#include "shared.h"

#define MAX_CUSTOM_SHADERS 2048 // Maximum number of linkable custom shaders
#define MAX_CUSTOM_PROGRAMS 1024 // Maximum number of linkable custom programs

typedef struct {
	GLuint idx;
	char name[64];
} attr_mapping;

typedef enum {
	UNIFORM_DATA,
	UNIFORM_SAMPLER,
	UNIFORM_CUBE_SAMPLER
} uniform_type;

// Uniform struct
typedef struct {
	const SceGxmProgramParameter *ptr;
#ifdef HAVE_GLSL_TEXTURE_SIZE
	glsl_samplers_info *sampler;
#endif
	void *fptr;
	void *vptr;
	uniform_type type;
	uint8_t sampler_index;
} uniform;

// Program status enum
typedef enum {
	PROG_INVALID,
	PROG_UNLINKED,
	PROG_LINKED
} prog_status;

// Uniform buffer object struct
typedef struct {
	const SceGxmProgramParameter *ptr;
	uint32_t bind;
	uint32_t idx;
	void *alias;
	void *chain;
} ubo;

#ifdef ENABLE_LEGACY_PIPELINE
typedef enum {
	VGL_ATTRIB_REGULAR,
	VGL_ATTRIB_PACKED,
	VGL_ATTRIB_UNPACKED
} attrib_mode;
#endif

// Program struct holding vertex/fragment shader info
typedef struct {
	shader *vshader; // Shaders the program has been linked with
	shader *fshader;
	shader *attached[2]; // Attached vertex and fragment shader, used by the next glLinkProgram
	const SceGxmProgram *linked[2]; // Programs the uniform tables have been made for
	const char *log; // Reason why the last glLinkProgram or glProgramBinary failed
	char *log_text; // Memory for reasons that are not constant
	uint8_t status;
	uint8_t max_frag_texunit_idx;
	uint8_t max_vert_texunit_idx;
	uniform *vert_texunits[TEXTURE_IMAGE_UNITS_NUM];
	uniform *frag_texunits[TEXTURE_IMAGE_UNITS_NUM];
	SceGxmVertexAttribute attr[VERTEX_ATTRIBS_NUM];
	SceGxmVertexStream stream[VERTEX_ATTRIBS_NUM];
	uint8_t attr_map[VERTEX_ATTRIBS_NUM];
	SceGxmVertexProgram *vprog;
	SceGxmFragmentProgram *fprog;
#ifdef HAVE_ACCURATE_MSAA
	SceGxmMultisampleMode msaa_mode;
#endif
	blend_config blend_info;
	GLuint attr_num;
	GLuint attr_idx;
#ifdef ENABLE_LEGACY_PIPELINE
	attrib_mode attr_mode;
#endif
#ifdef HAVE_FFP_SHADER_SUPPORT
	uniform *ffp_binds[FFP_BINDS_NUM];
#endif
#ifdef HAVE_GLSL_TEXTURE_SIZE
	float **samplers_ptr;
#endif
	float *frag_coord_flip; // Data of vgl_FragCoordFlip in unif_fbuffer if the fragment shader uses gl_FragCoord
	uniform *vert_uniforms;
	uniform *frag_uniforms;
	uint32_t vert_uniforms_num;
	uint32_t frag_uniforms_num;
	ubo *vert_ubos;
	ubo *frag_ubos;
	GLuint attr_highest_idx;
	GLboolean has_unaligned_attrs;
	GLboolean is_fbo_float;
	uint8_t num_glsl_attr;
	attr_mapping *glsl_attr_map;
	void *unif_fbuffer;
	void *unif_vbuffer;
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	uint32_t vertex_layout_version;
#endif
} program;

extern program vgl_progs[MAX_CUSTOM_PROGRAMS];
extern vbo *vgl_ubo_buf[UBOS_NUM]; // Buffers bound with glBindBufferBase and glBindBufferRange
extern uint32_t vgl_ubo_offset[UBOS_NUM];
extern uint8_t vgl_tex2d_override; // See vglOverrideTexFormat

void reset_shader_draw(void); // Forgets what has been prepared for earlier draws

#endif
