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
 * custom_shaders.c:
 * Implementation for custom shaders feature
 */

#define _GNU_SOURCE
#include <string.h>
#include "programs.h"
#include "shader_package.h"
#define XXH_STATIC_LINKING_ONLY
#define XXH_IMPLEMENTATION
#define XXH_NAMESPACE VITAGL_
#define XXH_memcpy vgl_fast_memcpy
#define XXH_memset sceClibMemset
#include "utils/xxhash_utils.h"
#ifdef HAVE_SHADER_CACHE
char vgl_shader_cache_path[256];
#endif
#ifdef HAVE_TEX_CACHE
char vgl_file_cache_path[256];
#endif

#define MAX_ATTRIB_REQUESTS 32 // Maximum number of different names per program usable with glBindAttribLocation

#define set_default_attrib_binding() \
	uint32_t cnt = backend_program_parameter_count(p->vshader->prog); \
	uint32_t *ptr = vglProgramGetParameterBase(p->vshader->prog); \
	for (int i = 0; i < cnt; i++) { \
		SceGxmProgramParameter *param = (SceGxmProgramParameter *)ptr; \
		SceGxmParameterCategory cat = backend_param_category(param); \
		if (cat == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) { \
			p->attr[p->attr_highest_idx++].regIndex = backend_param_resource_index(param); \
		} \
		ptr += 4; \
	}

#ifdef HAVE_FFP_SHADER_SUPPORT
// The names that shader_compiler.cpp gives the matrices of OpenGL
const char *ffp_bind_names[FFP_BINDS_NUM] = {
	"vgl_ModelViewProjectionMatrix",
	"vgl_ModelViewMatrix",
	"vgl_NormalMatrix",
};
#endif

// Internal stuffs
vbo *vgl_ubo_buf[UBOS_NUM];
uint32_t vgl_ubo_offset[UBOS_NUM];
uint8_t vgl_tex2d_override = 0;
GLboolean dirty_shader_frag_unifs = GL_TRUE;
GLboolean dirty_shader_vert_unifs = GL_TRUE;

#ifdef STRICT_UNIFORMS_COMPLIANCE
typedef union {
	struct {
		uint32_t offset : 12;
		uint32_t program_idx : 10;
		uint32_t uniform_idx : 8;
		uint32_t is_vertex : 1;
		uint32_t zero : 1;
	};
	int raw;
} uniform_location;
#endif

GLuint cur_program = 0; // Current in use custom program (0 = No custom program)

// Internal shaders and array
static shader **shaders; // By name - 1, NULL for free names. Gets longer when all are in use
static GLuint shaders_num;
static shader *variants = NULL; // What glLinkProgram has compiled
program **vgl_progs; // By name - 1, also free ones, which are PROG_INVALID. Gets longer when all are in use
static GLuint vgl_progs_num;

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
static uint32_t vertex_program_layout_current_ver = 0;
#endif

#ifdef STRICT_UNIFORMS_COMPLIANCE
static inline __attribute__((always_inline)) uniform *get_uniform_from_ptr(GLint ptr, uint32_t *offset) {
	uniform_location u;
	u.raw = ptr;
	uniform *ret = u.is_vertex ? &vgl_progs[u.program_idx]->vert_uniforms[u.uniform_idx] : &vgl_progs[u.program_idx]->frag_uniforms[u.uniform_idx];
	*offset = u.offset;
	return ret;
}
#else
#define get_uniform_from_ptr(ptr, offs) (-ptr)
#endif

static inline __attribute__((always_inline)) shader *find_shader(GLuint handle) {
	return handle > 0 && handle <= shaders_num ? shaders[handle - 1] : NULL;
}

static inline __attribute__((always_inline)) program *find_program(GLuint handle) {
	return handle > 0 && handle <= vgl_progs_num && vgl_progs[handle - 1]->status != PROG_INVALID ? vgl_progs[handle - 1] : NULL;
}

// Looks up an object and leaves the function with GL_INVALID_VALUE if there is none
#ifndef SKIP_ERROR_HANDLING
#define GRAB_SHADER(s, handle) \
	shader *s = find_shader(handle); \
	if (!s) { \
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, handle) \
	}
#define GRAB_PROGRAM(p, handle) \
	program *p = find_program(handle); \
	if (!p) { \
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, handle) \
	}
#else
#define GRAB_SHADER(s, handle) shader *s = shaders[handle - 1];
#define GRAB_PROGRAM(p, handle) program *p = vgl_progs[handle - 1];
#endif

void forget_uniform_buffer(uint32_t buffer) {
	for (int i = 0; i < UBOS_NUM; i++) {
		if (vgl_ubo_buf[i] == (vbo *)buffer) {
			vgl_ubo_buf[i] = NULL;
		}
	}
}

// Frees what belongs to the GXP of a shader
static void release_shader_program(shader *s) {
	if (s->prog) {
		retire_program(s->id, s->prog);
		s->prog = NULL;
	}
	while (s->unif_blk) {
		block_uniform *b = (block_uniform *)s->unif_blk->chain;
		vgl_free(s->unif_blk);
		s->unif_blk = b;
	}
	if (s->types) {
		vgl_free(s->types);
		s->types = NULL;
	}
}

static void set_shader_log(shader *s, const char *text) {
	if (s->log) {
		vgl_free(s->log);
		s->log = NULL;
	}
	if (text && (s->log = (char *)vglMalloc(strlen(text) + 1))) {
		strcpy(s->log, text);
	}
}

void release_shader(shader *s) {
	// Deallocating shader and unregistering it from sceGxmShaderPatcher
	release_shader_program(s);
	if (s->log) {
		vgl_free(s->log);
	}
	if (s->source) {
		vgl_free(s->source);
	}
	if (s->is_variant) {
		shader **v = &variants;
		while (*v != s) {
			v = &(*v)->next;
		}
		*v = s->next;
		for (GLuint i = 0; i < shaders_num; i++) {
			if (shaders[i] && shaders[i]->variant == s) {
				shaders[i]->variant = NULL;
			}
		}
	} else {
		shaders[s->slot] = NULL;
	}
	vgl_free(s);
}

// Shaders are kept as long as a program is attached to them or has been linked with them
static void unref_shader(shader *s) {
	if (s && --s->ref_counter == 0 && s->dirty) {
		release_shader(s);
	}
}

// Frees everything glLinkProgram has made
static void release_link_data(program *p) {
	vgl_free(p->vert_uniforms);
	vgl_free(p->frag_uniforms);
	vgl_free(p->unif_vbuffer);
	vgl_free(p->unif_fbuffer);
	p->vert_uniforms = p->frag_uniforms = NULL;
	p->unif_vbuffer = p->unif_fbuffer = NULL;
	ubo *lists[2] = {p->vert_ubos, p->frag_ubos};
	for (int i = 0; i < 2; i++) {
		while (lists[i]) {
			ubo *next = (ubo *)lists[i]->chain;
			vgl_free(lists[i]);
			lists[i] = next;
		}
	}
	p->vert_ubos = p->frag_ubos = NULL;
	p->vert_uniforms_num = p->frag_uniforms_num = 0;
	p->max_vert_texunit_idx = p->max_frag_texunit_idx = 0;
	p->attr_num = 0;
	p->frag_coord_flip = NULL;
	p->is_fbo_float = 0xFF; // Forces the fragment program to be patched again
	p->linked[0] = p->linked[1] = NULL;
#ifdef HAVE_FFP_SHADER_SUPPORT
	for (int i = 0; i < FFP_BINDS_NUM; i++) {
		p->ffp_binds[i] = NULL;
	}
#endif
}

// Assigns a location to an attribute of the vertex shader
static void bind_attrib(program *p, GLuint index, const GLchar *name) {
	const SceGxmProgramParameter *param = backend_program_find_parameter_by_name(p->vshader->prog, name);
	if (param == NULL || backend_param_category(param) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) {
		return;
	}
	uint32_t attr_index = backend_param_resource_index(param);

	// Swapping any previously made bind to the requested attribute
	for (int i = 0; i < p->attr_highest_idx; i++) {
		if (p->attr[i].regIndex == attr_index) {
			p->attr[i].regIndex = p->attr[index].regIndex;
			break;
		}
	}

	// Set new binding to the requested attribute
	p->attr[index].regIndex = attr_index;
	if (p->attr_highest_idx <= index) {
		p->attr_highest_idx = index + 1;
	}
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	p->vertex_layout_version = ++vertex_program_layout_current_ver;
#endif
}

// Gives every attribute a location: first in the order of the shader, then as the application asked for
static void setup_attribs(program *p) {
	for (int i = 0; i < VERTEX_ATTRIBS_NUM; i++) {
		p->attr[i].regIndex = 0xDEAD;
	}
	p->attr_highest_idx = 0;
	set_default_attrib_binding();
	for (int i = 0; i < p->num_glsl_attr; i++) {
		bind_attrib(p, p->glsl_attr_map[i].idx, p->glsl_attr_map[i].name);
	}
}

// Finds out if the attributes have the locations 0, 1, 2... or need a map
static void setup_attrib_map(program *p) {
	// Checking if bound attributes are aligned
	p->has_unaligned_attrs = GL_FALSE;

	for (int i = 0; i < p->attr_num; i++) {
		p->attr_map[i] = i;
		if (p->attr[i].regIndex == 0xDEAD) {
			p->has_unaligned_attrs = GL_TRUE;
			break;
		}
	}

	// Fixing attributes mapping cache if in presence of unaligned attributes
	if (p->has_unaligned_attrs) {
		int j = 0;
		for (int i = 0; i < p->attr_highest_idx; i++) {
			if (p->attr[i].regIndex != 0xDEAD) {
				p->attr_map[j] = i;
				j++;
			}
		}
	}
}

float *reserve_attrib_pool(uint8_t count) {
	float *res = cur_vao->vertex_attrib_pool_ptr;
	cur_vao->vertex_attrib_pool_ptr += count;
	if (cur_vao->vertex_attrib_pool_ptr > cur_vao->vertex_attrib_pool_limit) {
		cur_vao->vertex_attrib_pool_ptr = cur_vao->vertex_attrib_pool + count;
		return cur_vao->vertex_attrib_pool;
	}
	return res;
}

static inline __attribute__((always_inline)) GLenum gxm_vd_fmt_to_gl(SceGxmAttributeFormat fmt) {
	switch (fmt) {
	case SCE_GXM_ATTRIBUTE_FORMAT_F16:
		return GL_HALF_FLOAT;
	case SCE_GXM_ATTRIBUTE_FORMAT_F32:
		return GL_FLOAT;
	case SCE_GXM_ATTRIBUTE_FORMAT_S16:
	case SCE_GXM_ATTRIBUTE_FORMAT_S16N:
		return GL_SHORT;
	case SCE_GXM_ATTRIBUTE_FORMAT_U16:
	case SCE_GXM_ATTRIBUTE_FORMAT_U16N:
		return GL_UNSIGNED_SHORT;
	case SCE_GXM_ATTRIBUTE_FORMAT_S8:
	case SCE_GXM_ATTRIBUTE_FORMAT_S8N:
		return GL_BYTE;
	case SCE_GXM_ATTRIBUTE_FORMAT_U8:
	case SCE_GXM_ATTRIBUTE_FORMAT_U8N:
		return GL_UNSIGNED_BYTE;
	default:
		return GL_FLOAT;
	}
}

static inline __attribute__((always_inline)) GLenum gxm_attr_type_to_gl(uint8_t size, uint8_t num) {
	switch (size * num) {
	case 1:
		return GL_FLOAT;
	case 2:
		return GL_FLOAT_VEC2;
	case 3:
		return GL_FLOAT_VEC3;
	case 4:
		return GL_FLOAT_VEC4;
	case 9:
		return GL_FLOAT_MAT3;
	case 16:
		return GL_FLOAT_MAT4;
	default:
		return GL_FLOAT;
	}
}

static inline __attribute__((always_inline)) GLenum gxm_unif_type_to_gl(SceGxmParameterType type, uint8_t count, int *size) {
	switch (type) {
	case SCE_GXM_PARAMETER_TYPE_F32:
	case SCE_GXM_PARAMETER_TYPE_F16:
	case SCE_GXM_PARAMETER_TYPE_C10:
		switch (count) {
		case 1:
			return GL_FLOAT;
		case 2:
			return GL_FLOAT_VEC2;
		case 3:
			return GL_FLOAT_VEC3;
		case 4:
			return GL_FLOAT_VEC4;
		default:
			return GL_FLOAT;
		}
	case SCE_GXM_PARAMETER_TYPE_U32:
	case SCE_GXM_PARAMETER_TYPE_S32:
		switch (count) {
		case 1:
			return GL_INT;
		case 2:
			return GL_INT_VEC2;
		case 3:
			return GL_INT_VEC3;
		case 4:
			return GL_INT_VEC4;
		default:
			return GL_INT;
		}
	default:
		return GL_FLOAT;
	}
}

/*
 * Form of a compiled shader for vglGetShaderBinary, glGetProgramBinary and the shader cache: this header, the types of
 * all parameters, the names of the sized samplers and the GXP
 */
#define SERIALIZED_MAGIC 0x534C4756 // VGLS
typedef struct {
	uint32_t magic;
	uint16_t version;
	uint16_t sized_samplers_num;
	uint32_t types_num;
	uint32_t gxp_size;
} serialized_header;

static size_t serialized_shader_size(const shader *s) {
	size_t size = sizeof(serialized_header) + s->size;
	if (s->types) {
		size += backend_program_parameter_count(s->prog) * sizeof(param_type);
	}
#ifdef HAVE_GLSL_TEXTURE_SIZE
	size += s->sized_samplers_num * sizeof(glsl_samplers_info);
#endif
	return size;
}

static size_t serialize_shader(void *out, const shader *s) {
	serialized_header h = {SERIALIZED_MAGIC, 1, 0, s->types ? backend_program_parameter_count(s->prog) : 0, s->size};
#ifdef HAVE_GLSL_TEXTURE_SIZE
	h.sized_samplers_num = s->sized_samplers_num;
#endif
	uint8_t *buf = (uint8_t *)out;
	vgl_fast_memcpy(buf, &h, sizeof(h));
	buf += sizeof(h);
	if (h.types_num) {
		vgl_fast_memcpy(buf, s->types, h.types_num * sizeof(param_type));
		buf += h.types_num * sizeof(param_type);
	}
#ifdef HAVE_GLSL_TEXTURE_SIZE
	vgl_fast_memcpy(buf, s->sized_samplers, h.sized_samplers_num * sizeof(glsl_samplers_info));
	buf += h.sized_samplers_num * sizeof(glsl_samplers_info);
#endif
	vgl_fast_memcpy(buf, s->prog, s->size);
	return serialized_shader_size(s);
}

// Gives a shader its own copy of a GXP. Returns GL_FALSE if sceGxm refuses it
static GLboolean set_shader_gxp(shader *s, const void *gxp, uint32_t size) {
	SceGxmProgram *prog = size > 4 ? (SceGxmProgram *)vglMalloc(size) : NULL;
	if (!prog) {
		return GL_FALSE;
	}
	vgl_fast_memcpy(prog, gxp, size);
	SceGxmShaderPatcherId id;
	if (backend_program_check(prog) < 0 || backend_register_program(prog, &id) < 0) {
		vgl_free(prog);
		return GL_FALSE;
	}
	if (s->ref_counter == 0) {
		release_shader_program(s);
	} else { // Programs that use the old GXP until they are linked again point into it
		s->types = NULL;
		s->unif_blk = NULL;
	}
	s->id = id;
	s->prog = prog;
	s->size = size;
	s->unif_buf_size = vglProgramUniformsSize(prog);
	return GL_TRUE;
}

static GLboolean unserialize_shader(const void *in, size_t size, shader *s) {
	const uint8_t *buf = (const uint8_t *)in;
	serialized_header h;
	if (size < sizeof(h)) {
		return GL_FALSE;
	}
	vgl_fast_memcpy(&h, buf, sizeof(h));
	if (h.magic != SERIALIZED_MAGIC) {
		// A plain GXP, also as vitaGL writes it: with five zeros in front if there are no matrices and no blocks
		static const uint8_t old_start[] = {0, 0, 0, 0, 0, 'G', 'X', 'P', 0};
		const int skip = memcmp(buf, old_start, sizeof(old_start)) ? 0 : 5;
		return !memcmp(buf + skip, old_start + 5, 4) && set_shader_gxp(s, buf + skip, size - skip);
	}
	const size_t rest = size - sizeof(h);
	const size_t samplers_size = h.sized_samplers_num * sizeof(glsl_samplers_info);
	if (h.version != 1 || h.sized_samplers_num > MAX_SIZED_SAMPLERS || h.types_num > rest / sizeof(param_type) || h.gxp_size > rest || h.types_num * sizeof(param_type) + samplers_size + h.gxp_size != rest) {
		return GL_FALSE;
	}
	buf += sizeof(h);
	const uint8_t *types = buf;
	const uint8_t *samplers = types + h.types_num * sizeof(param_type);
	if (!set_shader_gxp(s, samplers + samplers_size, h.gxp_size)) {
		return GL_FALSE;
	}
	if (h.types_num && h.types_num == backend_program_parameter_count(s->prog) && (s->types = (param_type *)vglMalloc(h.types_num * sizeof(param_type)))) {
		vgl_fast_memcpy(s->types, types, h.types_num * sizeof(param_type));
	}
#ifdef HAVE_GLSL_TEXTURE_SIZE
	s->sized_samplers_num = h.sized_samplers_num;
	vgl_fast_memcpy(s->sized_samplers, samplers, samplers_size);
#endif
	return GL_TRUE;
}

#ifdef HAVE_SHADER_CACHE
static void get_cache_name(char *name, GLenum type, uint64_t hash) {
	sprintf(name, "%s/%s/%02X/%016llX.gxp", vgl_shader_cache_path, type == GL_VERTEX_SHADER ? "v" : "f", (uint8_t)(hash >> 56), hash);
}

static GLboolean load_cached_shader(shader *s) {
	char name[320];
	get_cache_name(name, s->type, s->source_hash);
	SceUID f = sceIoOpen(name, SCE_O_RDONLY, 0777);
	if (f < 0) {
		return GL_FALSE;
	}
	int size = sceIoLseek(f, 0, SCE_SEEK_END);
	sceIoLseek(f, 0, SCE_SEEK_SET);
	void *buf = size > 0 ? vglMalloc(size) : NULL;
	GLboolean ok = buf && sceIoRead(f, buf, size) == size && unserialize_shader(buf, size, s);
	sceIoClose(f);
	if (buf) {
		vgl_free(buf);
	}
	return ok;
}

static void save_cached_shader(const shader *s) {
	char name[320];
	get_cache_name(name, s->type, s->source_hash);
	char *folder_end = strrchr(name, '/');
	*folder_end = 0;
	sceIoMkdir(name, 0777);
	*folder_end = '/';
	void *buf = vglMalloc(serialized_shader_size(s));
	SceUID f = buf ? sceIoOpen(name, SCE_O_CREAT | SCE_O_WRONLY | SCE_O_TRUNC, 0777) : -1;
	if (f >= 0) {
		sceIoWrite(f, buf, serialize_shader(buf, s));
		sceIoClose(f);
	}
	if (buf) {
		vgl_free(buf);
	}
}
#endif

/*
 * GLSL sources are compiled when a program is linked, because both stages have to agree about the places of the
 * varyings. So the same source can give different GXPs. Each of them is a variant: a shader without a name for the
 * application, which lives as long as programs use it
 */
static shader *find_variant(GLenum type, uint64_t source_hash, uint64_t text_hash) {
	for (shader *v = variants; v; v = v->next) {
		if (v->type == type && (v->source_hash == source_hash || (text_hash && v->text_hash == text_hash))) {
			return v;
		}
	}
	return NULL;
}

static shader *create_variant(const shader *s, uint64_t source_hash) {
	shader *v = (shader *)vglCalloc(1, sizeof(shader));
	if (v) {
		v->type = s->type;
		v->is_variant = GL_TRUE;
		v->dirty = GL_TRUE;
		v->source_hash = source_hash;
		v->next = variants;
		variants = v;
	}
	return v;
}

// Returns NULL on errors. The caller has to give the variant a reference
static shader *compile_variant(shader *s, const char *other, uint64_t source_hash, GLboolean *is_new, char **log) {
	const GLboolean is_fragment = s->type == GL_FRAGMENT_SHADER;
	shader *v = find_variant(s->type, source_hash, 0);
	if (v) {
		return v;
	}
#ifdef HAVE_SHADER_CACHE
	if (!(v = create_variant(s, source_hash))) {
		return NULL;
	}
	if (load_cached_shader(v)) {
		return v;
	}
	release_shader(v);
#endif
	translated_shader text;
	if (!translate_glsl(s->source, other, is_fragment, &text, log)) {
		return NULL;
	}
	const uint64_t text_hash = XXH3_64bits_withSeed(text.text, strlen(text.text), text.full_precision);
	v = find_variant(s->type, source_hash, text_hash);
	if (!v) {
		compiled_shader result = {0};
		if (compile_glsl(&text, is_fragment, GL_TRUE, &result, log) && (v = create_variant(s, source_hash))) {
			v->text_hash = text_hash;
			if (set_shader_gxp(v, result.gxp, result.size)) {
				v->types = result.types;
				result.types = NULL;
#ifdef HAVE_GLSL_TEXTURE_SIZE
				v->sized_samplers_num = text.sized_samplers_num;
				vgl_fast_memcpy(v->sized_samplers, text.sized_samplers, sizeof(v->sized_samplers));
#endif
				*is_new = GL_TRUE;
			} else {
				release_shader(v);
				v = NULL;
			}
		}
		if (result.gxp) {
			vgl_free(result.gxp);
		}
		if (result.types) {
			vgl_free(result.types);
		}
	}
	vgl_free(text.text);
	return v;
}

// Appends a text to the log of a program
static void add_program_log(program *p, const char *text) {
	const size_t old = p->log_text ? strlen(p->log_text) : 0;
	char *all = (char *)vglMalloc(old + strlen(text) + 2);
	if (!all) {
		return;
	}
	all[0] = 0;
	if (old) {
		strcpy(all, p->log_text);
		strcat(all, "\n");
	}
	strcat(all, text);
	if (p->log_text) {
		vgl_free(p->log_text);
	}
	p->log_text = all;
}

// Finds the shaders with a GXP for the attached ones and gives them a reference. Returns GL_FALSE on errors, with the reason in the log
static GLboolean get_linkable_shaders(program *p, shader *const attached[2], shader *out[2]) {
	const char *sources[2] = {attached[0]->source, attached[1]->source};
	uint64_t hashes[2] = {0, 0};
	for (int i = 0; i < 2; i++) {
		if (sources[i]) {
			hashes[i] = XXH3_64bits(sources[i], strlen(sources[i]));
		}
	}
	GLboolean is_new[2] = {GL_FALSE, GL_FALSE};
	GLboolean ok = GL_TRUE;
	for (int i = 0; i < 2; i++) {
		shader *s = attached[i];
		out[i] = s;
		if (sources[i]) {
			char *log = NULL;
			const uint64_t pair[2] = {hashes[i], hashes[1 - i]};
			out[i] = compile_variant(s, sources[1 - i], XXH3_64bits(pair, sizeof(pair)), &is_new[i], &log);
			s->variant = out[i];
			s->has_failed = !out[i];
			set_shader_log(s, log);
			if (log) {
				vgl_log("%s:%d: %s: %s shader:\n%s\n", __FILE__, __LINE__, __func__, i ? "Fragment" : "Vertex", log);
				if (!out[i]) {
					add_program_log(p, log);
				}
				vgl_free(log);
			}
			if (!out[i]) {
				add_program_log(p, i ? "The fragment shader failed to compile." : "The vertex shader failed to compile.");
				ok = GL_FALSE;
			}
		}
		if (out[i]) {
			out[i]->ref_counter++;
		}
	}
	if (ok && sources[0] && sources[1] && (is_new[0] || is_new[1])) {
		char *log = NULL;
		ok = check_glsl_pair(out[0]->prog, out[0]->size, out[1]->prog, out[1]->size, &log);
		if (!ok) {
			add_program_log(p, log ? log : "The two shaders do not fit together.");
		}
		if (log) {
			vgl_free(log);
		}
	}
#ifdef HAVE_SHADER_CACHE
	for (int i = 0; ok && i < 2; i++) {
		if (is_new[i]) {
			save_cached_shader(out[i]);
		}
	}
#endif
	if (!ok) {
		unref_shader(out[0]);
		unref_shader(out[1]);
	}
	return ok;
}

// Makes a table of pointers longer. GL_FALSE if there is no memory, the table then stays as it is
static GLboolean grow_table(void ***table, GLuint num, GLuint new_num) {
	void **bigger = (void **)vglCalloc(new_num, sizeof(void *));
	if (!bigger) {
		return GL_FALSE;
	}
	if (num) {
		vgl_fast_memcpy(bigger, *table, num * sizeof(void *));
		vgl_free(*table);
	}
	*table = bigger;
	return GL_TRUE;
}

// The slot of a shader has 16 bits
static GLboolean grow_shaders(void) {
	if (shaders_num + SHADERS_STEP > 1 << 16 || !grow_table((void ***)&shaders, shaders_num, shaders_num + SHADERS_STEP)) {
		return GL_FALSE;
	}
	shaders_num += SHADERS_STEP;
	return GL_TRUE;
}

// More programs. Those there are stay where they are, since the draw functions keep their addresses
static GLboolean grow_programs(void) {
#ifdef STRICT_UNIFORMS_COMPLIANCE
	// A uniform location has no room for more
	if (vgl_progs_num + PROGRAMS_STEP > 1 << 10) {
		return GL_FALSE;
	}
#endif
	program *block = (program *)vglCalloc(PROGRAMS_STEP, sizeof(program));
	if (!block) {
		return GL_FALSE;
	}
	if (!grow_table((void ***)&vgl_progs, vgl_progs_num, vgl_progs_num + PROGRAMS_STEP)) {
		vgl_free(block);
		return GL_FALSE;
	}
	for (int i = 0; i < PROGRAMS_STEP; i++) {
		vgl_progs[vgl_progs_num++] = &block[i];
	}
	return GL_TRUE;
}

void reset_custom_shaders(void) {
	reset_shader_draw();

	// The memory of an earlier run of the library is gone
	shaders = NULL;
	vgl_progs = NULL;
	shaders_num = vgl_progs_num = 0;

	// Most applications never need more than this
	grow_shaders();
	grow_programs();
}

static inline __attribute__((always_inline)) float *get_uniform_alias_data_ptr(uniform *src, uint32_t cnt, const char *name) {
	for (int i = 0; i < cnt; i++) {
		uniform *u = &src[i];
		if (!strcmp(name, backend_param_name(u->ptr))) {
			return u->fptr;
		}
	}
	return NULL;
}

static inline __attribute__((always_inline)) ubo *has_block_alias(ubo *u, const char *name) {
	while (u) {
		if (!strcmp(name, ((block_uniform*)u->ptr)->name)) {
			return u;
		}
		u = u->chain;
	}
	return NULL;
}

static block_uniform *get_block_details(shader *s, const SceGxmProgramParameter *param) {
	uint8_t idx = backend_param_resource_index(param);
	for (block_uniform *b = s->unif_blk; b; b = (block_uniform *)b->chain) {
		if (b->idx == idx) {
			return b;
		}
	}

	// Programs from vglShaderGxpBinary come without details: there the name of the parameter is the name of the block
	block_uniform *b = (block_uniform *)vglCalloc(1, sizeof(block_uniform));
	b->idx = idx;
	const char *name = backend_param_name(param);
	strncpy(b->name, name, sizeof(b->name) - 1);
	strncpy(b->block_name, name, sizeof(b->block_name) - 1);
	b->chain = s->unif_blk;
	s->unif_blk = b;
	return b;
}

/*
 * ------------------------------
 * - IMPLEMENTATION STARTS HERE -
 * ------------------------------
 */
void vglSetupRuntimeShaderCompiler(int32_t opt_level, int32_t use_fastmath, int32_t use_fastprecision, int32_t use_fastint) {
	// vita-shaderc has no such settings
}

GLuint glCreateShader(GLenum shaderType) {
#ifndef SKIP_ERROR_HANDLING
	if (shaderType != GL_FRAGMENT_SHADER && shaderType != GL_VERTEX_SHADER && shaderType != GL_CG_FRAGMENT_SHADER_EXT && shaderType != GL_CG_VERTEX_SHADER_EXT) {
		SET_GL_ERROR_WITH_RET_AND_VALUE(GL_INVALID_ENUM, 0, shaderType)
	}
#endif

	// Looking for a free shader slot
	GLuint res = 0;
	while (res < shaders_num && shaders[res]) {
		res++;
	}
	if (res == shaders_num && !grow_shaders()) {
		vgl_log("%s:%d %s: No room for more than %d shaders.\n", __FILE__, __LINE__, __func__, shaders_num);
		SET_GL_ERROR_WITH_RET(GL_OUT_OF_MEMORY, 0)
	}

	shaders[res] = vglCalloc(1, sizeof(shader));
	shader *s = shaders[res];
	s->slot = res;

	// Reserving and initializing shader slot
	switch (shaderType) {
	case GL_CG_VERTEX_SHADER_EXT:
		s->type = GL_VERTEX_SHADER;
		break;
	case GL_CG_FRAGMENT_SHADER_EXT:
		s->type = GL_FRAGMENT_SHADER;
		break;
	default:
		s->type = shaderType;
		s->is_glsl = GL_TRUE;
		break;
	}

	return res + 1;
}

void glGetShaderiv(GLuint handle, GLenum pname, GLint *params) {
	THREAD_SAFE()

	// Grabbing passed shader
	GRAB_SHADER(s, handle)
	switch (pname) {
	case GL_SHADER_TYPE:
		*params = s->type;
		break;
	case GL_COMPILE_STATUS:
		// GLSL is compiled in glLinkProgram. If that has failed, the shader tells it from then on
		*params = (s->source ? s->is_glsl && !s->has_failed : s->prog != NULL) ? GL_TRUE : GL_FALSE;
		break;
	case GL_DELETE_STATUS:
		*params = s->dirty ? GL_TRUE : GL_FALSE;
		break;
	case GL_INFO_LOG_LENGTH:
		*params = s->log ? (strlen(s->log) + 1) : 0;
		break;
	case GL_SHADER_SOURCE_LENGTH:
		*params = s->source ? (strlen(s->source) + 1) : 0;
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, pname)
	}
}

void glGetShaderInfoLog(GLuint handle, GLsizei maxLength, GLsizei *length, GLchar *infoLog) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (maxLength < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	GLsizei len = 0;
	GRAB_SHADER(s, handle)
	if (s->log && maxLength > 0) {
		len = min(strlen(s->log), maxLength - 1);
		vgl_fast_memcpy(infoLog, s->log, len);
	}
	if (maxLength > 0) {
		infoLog[len] = 0;
	}
	if (length) {
		*length = len;
	}
}

void glGetShaderSource(GLuint handle, GLsizei bufSize, GLsizei *length, GLchar *source) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (bufSize < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	// Grabbing passed shader
	GRAB_SHADER(s, handle)

	GLsizei size = 0;
	if (s->source && bufSize > 0) {
		GLsizei src_len = strlen(s->source);
		if (bufSize <= src_len) {
			src_len = bufSize - 1;
		}
		vgl_fast_memcpy(source, s->source, src_len);
		source[src_len] = 0;
		size = src_len;
	}
	if (length) {
		*length = size;
	}
}

void glShaderSource(GLuint handle, GLsizei count, const GLchar *const *string, const GLint *length) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (count < 0 || count > 512) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif
	// Grabbing passed shader
	GRAB_SHADER(s, handle)
	
	uint32_t size = 1;
	size_t lengths[512];

	for (int i = 0; i < count; i++) {
		if (length && length[i] >= 0) {
			lengths[i] = length[i];
		} else {
			lengths[i] = strlen(string[i]);
			
		}
		size += lengths[i];
	}

	if (s->source) {
		vgl_free(s->source);
	}
	s->source = (char *)vglMalloc(size);
	size = 0;
	for (int i = 0; i < count; i++) {
		vgl_fast_memcpy(&s->source[size], string[i], lengths[i]);
		size += lengths[i];
	}

	s->source[size] = 0;
	s->variant = NULL;
	s->has_failed = GL_FALSE;
	set_shader_log(s, NULL);
}

// The binary takes the place of the source
static void load_shader_binary(shader *s, const void *binary, GLsizei length) {
	if (!unserialize_shader(binary, length, s)) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
	if (s->source) {
		vgl_free(s->source);
		s->source = NULL;
	}
	s->variant = NULL;
	s->has_failed = GL_FALSE;
	set_shader_log(s, NULL);
}

void glShaderBinary(GLsizei count, const GLuint *handles, GLenum binaryFormat, const void *binary, GLsizei length) {
	THREAD_SAFE()

	// Grabbing passed shader
	GRAB_SHADER(s, handles[0])

	load_shader_binary(s, binary, length);
}

void glCompileShader(GLuint handle) {
	THREAD_SAFE()

	// Grabbing passed shader
	GRAB_SHADER(s, handle)

	s->has_failed = GL_FALSE;
	set_shader_log(s, NULL);
	if (s->source && !s->is_glsl) {
		set_shader_log(s, "error: Cg sources cannot be compiled. Shaders have to be written in GLSL, see docs/vita-shaderc.md");
		vgl_log("%s:%d: %s: %s\n", __FILE__, __LINE__, __func__, s->log);
	}
	// GLSL is compiled in glLinkProgram, when both shaders of the program are known
}

void glDeleteShader(GLuint shad) {
	THREAD_SAFE()

	if (!shad) {
		return;
	}

	// Grabbing passed shader
	GRAB_SHADER(s, shad)

	// If the shader is attached to any program, we only mark it for deletion
	if (s->ref_counter > 0) {
		s->dirty = GL_TRUE;
	} else {
		release_shader(s);
	}
}

void glAttachShader(GLuint prog, GLuint shad) {
	THREAD_SAFE()

	// Grabbing passed shader and program
	GRAB_SHADER(s, shad)
	GRAB_PROGRAM(p, prog)
	
	// Attaching shader to desired program. One shader per type is supported: a second one takes the place of the first
	int slot = s->type == GL_VERTEX_SHADER ? 0 : 1;
	s->ref_counter++;
	unref_shader(p->attached[slot]);
	p->attached[slot] = s;

	// A linked program keeps running with its old shaders until glLinkProgram is called
	if (p->status == PROG_UNLINKED) {
		shader **used = slot ? &p->fshader : &p->vshader;
		s->ref_counter++;
		unref_shader(*used);
		*used = s;
		// For a source, attributes are bound in glLinkProgram
		if (!slot && s->prog && !s->source) {
			setup_attribs(p);
		}
	}
}

void glDetachShader(GLuint prog, GLuint shad) {
	THREAD_SAFE()

	// Grabbing passed shader and program
	GRAB_SHADER(s, shad)
	GRAB_PROGRAM(p, prog)

	int slot = s->type == GL_VERTEX_SHADER ? 0 : 1;
#ifndef SKIP_ERROR_HANDLING
	if (p->attached[slot] != s) {
		SET_GL_ERROR(GL_INVALID_OPERATION)
	}
#endif
	p->attached[slot] = NULL;
	if (p->status == PROG_UNLINKED) {
		shader **used = slot ? &p->fshader : &p->vshader;
		*used = NULL;
		unref_shader(s);
	}
	unref_shader(s);
}

void glGetAttachedShaders(GLuint prog, GLsizei maxCount, GLsizei *count, GLuint *shads) {
	THREAD_SAFE()

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)

#ifndef SKIP_ERROR_HANDLING
	if (maxCount < 0) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, maxCount)
	} else if (maxCount == 0) {
		return;
	}
#endif

	// Returning attached shaders
	GLsizei num = 0;
	for (int i = 0; i < 2; i++) {
		if (p->attached[i] && num < maxCount) {
			shads[num++] = p->attached[i]->slot + 1;
		}
	}
	if (count) {
		*count = num;
	}
}

GLuint glCreateProgram(void) {
	// Looking for a free program slot
	GLuint res = 0;
	while (res < vgl_progs_num && vgl_progs[res]->status != PROG_INVALID) {
		res++;
	}
	if (res == vgl_progs_num && !grow_programs()) {
		vgl_log("%s:%d %s: No room for more than %d programs.\n", __FILE__, __LINE__, __func__, vgl_progs_num);
		SET_GL_ERROR_WITH_RET(GL_OUT_OF_MEMORY, 0)
	}

	// Reserving and initializing it
	program *p = vgl_progs[res];
	vgl_memset(p, 0, sizeof(program));
	p->status = PROG_UNLINKED;
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	p->vertex_layout_version = ++vertex_program_layout_current_ver;
#endif
#ifdef ENABLE_LEGACY_PIPELINE
	p->attr_mode = VGL_ATTRIB_REGULAR;
#endif
	p->is_fbo_float = 0xFF;
#ifdef HAVE_ACCURATE_MSAA
	p->msaa_mode = VGL_ACTIVE_MSAA_MODE;
#endif
	for (int i = 0; i < VERTEX_ATTRIBS_NUM; i++) {
		p->attr[i].regIndex = 0xDEAD;
	}
	return res + 1;
}

GLboolean glIsProgram(GLuint i) {
	return find_program(i) ? GL_TRUE : GL_FALSE;
}

GLboolean glIsShader(GLuint shad) {
	return find_shader(shad) ? GL_TRUE : GL_FALSE;
}

void glGetProgramBinary(GLuint prog, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (bufSize < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)
#ifndef SKIP_ERROR_HANDLING
	if (p->status != PROG_LINKED) {
		SET_GL_ERROR(GL_INVALID_OPERATION)
	}
#endif

	// Saving info related to bound attributes locations
	GLuint *b = (GLuint *)binary;
	b[0] = p->attr_highest_idx;
	vgl_fast_memcpy(&b[1], p->attr, sizeof(SceGxmVertexAttribute) * VERTEX_ATTRIBS_NUM);
	GLsizei size = sizeof(GLuint) + sizeof(SceGxmVertexAttribute) * VERTEX_ATTRIBS_NUM;
	// Dumping both shaders, each behind its size
	uint8_t *buf = (uint8_t *)binary + size;
	const shader *const stages[2] = {p->vshader, p->fshader};
	for (int i = 0; i < 2; i++) {
		uint32_t stage_size = serialize_shader(&buf[sizeof(uint32_t)], stages[i]);
		vgl_fast_memcpy(buf, &stage_size, sizeof(uint32_t));
		buf += sizeof(uint32_t) + stage_size;
	}

	if (length) {
		*length = (uintptr_t)buf - (uintptr_t)binary;
	}
}

// Makes a shader object from one half of a package, 0 on errors
static GLuint load_package_shader(const shader_package *package, int stage, char *error, size_t error_size) {
	const char *name = stage ? "fragment" : "vertex";
	const package_stage *info = &package->stages[stage];
	GLuint handle = glCreateShader(stage ? GL_CG_FRAGMENT_SHADER_EXT : GL_CG_VERTEX_SHADER_EXT);
	if (!handle) {
		snprintf(error, error_size, "There is no free shader object left.");
		return 0;
	}
	shader *s = shaders[handle - 1];
	SceGxmProgram *gxp = (SceGxmProgram *)vglMalloc(info->gxp_size);
	int res = SCE_GXM_ERROR_OUT_OF_MEMORY;
	if (gxp) {
		vgl_fast_memcpy(gxp, package->data + info->gxp, info->gxp_size);
		res = backend_program_check(gxp);
		if (res >= 0) {
			res = backend_register_program(gxp, &s->id);
		}
	}
	if (res < 0) {
		snprintf(error, error_size, "sceGxm refuses the %s shader of the package (0x%08X).", name, res);
		if (gxp) {
			vgl_free(gxp);
		}
		glDeleteShader(handle);
		return 0;
	}
	s->prog = gxp;
	s->size = info->gxp_size;
	s->unif_buf_size = vglProgramUniformsSize(gxp);
	s->types = get_package_types(package, stage, backend_program_parameter_count(gxp));
	return handle;
}

// If the package is refused, the program keeps what it had, as after a failed glLinkProgram
static void load_package(GLuint prog, program *p, const void *binary, GLsizei length) {
	char error[192];
	shader_package package;
	GLuint vs = 0, fs = 0;
	if (open_shader_package(&package, binary, length, error, sizeof(error)) && (vs = load_package_shader(&package, 0, error, sizeof(error)))) {
		fs = load_package_shader(&package, 1, error, sizeof(error));
	}
	if (!fs) {
		if (vs) {
			glDeleteShader(vs);
		}
		if (!p->log_text) {
			p->log_text = (char *)vglMalloc(sizeof(error));
		}
		if (p->log_text) {
			strcpy(p->log_text, error);
		}
		p->log = p->log_text ? p->log_text : "The shader package cannot be loaded.";
		vgl_log("%s:%d: %s: %s\n", __FILE__, __LINE__, __func__, p->log);
		return;
	}
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
}

void glProgramBinary(GLuint prog, GLenum binaryFormat, const void *binary, GLsizei length) {
	THREAD_SAFE()

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)

	// Data of glGetProgramBinary cannot start like a package
	if (binaryFormat == GL_PROGRAM_PACKAGE_VGL || is_shader_package(binary, length)) {
		load_package(prog, p, binary, length);
		return;
	}

	// The binary takes the place of everything the program had before
	if (p->status == PROG_LINKED) {
		release_link_data(p);
		p->status = PROG_UNLINKED;
	}

	GLuint *b = (GLuint *)binary;
	GLsizei size = sizeof(GLuint) + sizeof(SceGxmVertexAttribute) * VERTEX_ATTRIBS_NUM;

	// Restoring shaders
	GLuint vs = glCreateShader(GL_CG_VERTEX_SHADER_EXT);
	GLuint fs = glCreateShader(GL_CG_FRAGMENT_SHADER_EXT);
	uint32_t *sizeptr = (uint32_t *)((uint8_t *)binary + size);
	glShaderBinary(1, &vs, 0, &sizeptr[1], sizeptr[0]);
	sizeptr = (uint32_t *)((uint8_t *)binary + size + sizeptr[0] + sizeof(uint32_t));
	glShaderBinary(1, &fs, 0, &sizeptr[1], sizeptr[0]);
	glAttachShader(prog, vs);
	glAttachShader(prog, fs);

	// Restoring bound attributes info, attaching the vertex shader has set the default one
	p->attr_highest_idx = b[0];
	vgl_fast_memcpy(p->attr, &b[1], sizeof(SceGxmVertexAttribute) * VERTEX_ATTRIBS_NUM);

	// Linking program and marking for deletion temporary shaders
	glLinkProgram(prog);
	glDeleteShader(vs);
	glDeleteShader(fs);
}

void glDeleteProgram(GLuint prog) {
	THREAD_SAFE()

	if (!prog) {
		return;
	}

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)

	// Everything but the shaders themselves is only used by the CPU
	release_link_data(p);
	if (p->glsl_attr_map) {
		vgl_free(p->glsl_attr_map);
		p->glsl_attr_map = NULL;
	}
	if (p->log_text) {
		vgl_free(p->log_text);
		p->log_text = NULL;
	}
	unref_shader(p->vshader);
	unref_shader(p->fshader);
	unref_shader(p->attached[0]);
	unref_shader(p->attached[1]);
	p->status = PROG_INVALID;
	if (cur_program == prog) { // The next program may get the same name
		dirty_shader_frag_unifs = GL_TRUE;
		dirty_shader_vert_unifs = GL_TRUE;
	}
}

void glGetProgramInfoLog(GLuint program_id, GLsizei maxLength, GLsizei *length, GLchar *infoLog) {
	THREAD_SAFE()

	GRAB_PROGRAM(p, program_id)
#ifndef SKIP_ERROR_HANDLING
	if (maxLength < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif
	GLsizei len = 0;
	if (maxLength > 0) {
		if (p->log) {
			len = min(strlen(p->log), maxLength - 1);
			vgl_fast_memcpy(infoLog, p->log, len);
		}
		infoLog[len] = 0;
	}
	if (length) {
		*length = len;
	}
}

void glValidateProgram(GLuint prog) {
	THREAD_SAFE()

	// A linked program can always be used, so the result is the one of glLinkProgram
	GRAB_PROGRAM(p, prog)
	(void)p;
}

void glGetProgramiv(GLuint progr, GLenum pname, GLint *params) {
	THREAD_SAFE()

	// Grabbing passed program
	GRAB_PROGRAM(p, progr)
	int i, cnt;
	uint32_t *ptr;

	switch (pname) {
	case GL_LINK_STATUS:
	case GL_VALIDATE_STATUS:
		*params = p->status == PROG_LINKED && !p->log;
		break;
	case GL_INFO_LOG_LENGTH:
		*params = p->log ? strlen(p->log) + 1 : 0;
		break;
	case GL_PROGRAM_BINARY_LENGTH:
		if (p->status != PROG_LINKED) {
			*params = 0;
			break;
		}
		*params = serialized_shader_size(p->vshader) + serialized_shader_size(p->fshader) + sizeof(GLuint) * 3 + sizeof(SceGxmVertexAttribute) * VERTEX_ATTRIBS_NUM;
		break;
	case GL_ATTACHED_SHADERS:
		*params = (p->attached[0] ? 1 : 0) + (p->attached[1] ? 1 : 0);
		break;
	case GL_ACTIVE_ATTRIBUTES:
		*params = p->attr_num;
		break;
	case GL_ACTIVE_UNIFORM_MAX_LENGTH:
		i = 0;
		for (int j = 0; j < p->vert_uniforms_num; j++) {
			int len = strlen(backend_param_name(p->vert_uniforms[j].ptr)) + 1;
			if (len > i) {
				i = len;
			}
		}
		for (int j = 0; j < p->frag_uniforms_num; j++) {
			int len = strlen(backend_param_name(p->frag_uniforms[j].ptr)) + 1;
			if (len > i) {
				i = len;
			}
		}
		*params = i;
		break;
	case GL_ACTIVE_ATTRIBUTE_MAX_LENGTH:
		i = 0;
		if (p->status != PROG_LINKED) {
			*params = 0;
			break;
		}
		cnt = backend_program_parameter_count(p->vshader->prog);
		uint32_t *ptr = vglProgramGetParameterBase(p->vshader->prog);
		while (cnt--) {
			SceGxmProgramParameter *param = (SceGxmProgramParameter *)ptr;
			if (backend_param_category(param) == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) {
				int len = strlen(backend_param_name(param)) + 1;
				if (len > i) {
					i = len;
				}
			}
			ptr += 4;
		}
		*params = i;
		break;
	case GL_ACTIVE_UNIFORMS:
		*params = p->vert_uniforms_num + p->frag_uniforms_num;
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, pname)
	}
}

void glLinkProgram(GLuint progr) {
	THREAD_SAFE()

	// Grabbing passed program
	GRAB_PROGRAM(p, progr)
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	p->vertex_layout_version = ++vertex_program_layout_current_ver;
#endif
	p->log = NULL;
	shader *next[2] = {p->attached[0], p->attached[1]};
#ifndef SKIP_ERROR_HANDLING
	for (int i = 0; i < 2; i++) {
		if (!next[i]) {
			p->log = i ? "No fragment shader is attached." : "No vertex shader is attached.";
		} else if (next[i]->source ? !next[i]->is_glsl : !next[i]->prog) {
			p->log = i ? "The fragment shader has not been compiled." : "The vertex shader has not been compiled.";
		}
		if (p->log) {
			vgl_log("%s:%d: %s: %s\n", __FILE__, __LINE__, __func__, p->log);
			return;
		}
	}
#endif

	// GLSL is compiled now. If that fails, the program keeps what it had
	shader *used[2];
	if (p->log_text) {
		vgl_free(p->log_text);
		p->log_text = NULL;
	}
	if (!get_linkable_shaders(p, next, used)) {
		p->log = p->log_text ? p->log_text : "The shaders cannot be compiled.";
		vgl_log("%s:%d: %s: %s\n", __FILE__, __LINE__, __func__, p->log);
		return;
	}

	// From here on, the program uses these shaders
	if (p->vshader != used[0] || p->fshader != used[1]) {
		release_link_data(p);
		p->status = PROG_UNLINKED;
		unref_shader(p->vshader);
		unref_shader(p->fshader);
		p->vshader = used[0];
		p->fshader = used[1];
		setup_attribs(p);
	} else {
		unref_shader(used[0]);
		unref_shader(used[1]);
		if (next[0]->source) {
			setup_attribs(p);
		}
	}

	// Linking the same shaders again keeps all locations and only resets the uniforms
	if (p->status == PROG_LINKED && p->linked[0] == p->vshader->prog && p->linked[1] == p->fshader->prog) {
		if (p->unif_vbuffer) {
			vgl_memset(p->unif_vbuffer, 0, p->vshader->unif_buf_size);
		}
		if (p->unif_fbuffer) {
			vgl_memset(p->unif_fbuffer, 0, p->fshader->unif_buf_size);
		}
		for (int i = 0; i < p->vert_uniforms_num; i++) {
			p->vert_uniforms[i].sampler_index = 0;
		}
		for (int i = 0; i < p->frag_uniforms_num; i++) {
			p->frag_uniforms[i].sampler_index = 0;
		}
		dirty_shader_vert_unifs = dirty_shader_frag_unifs = GL_TRUE;
		dirty_vert_unifs = 0xFFFF;
		setup_attrib_map(p);
		return;
	}
	release_link_data(p);
	p->status = PROG_LINKED;
	if (cur_program == progr) {
		dirty_shader_vert_unifs = dirty_shader_frag_unifs = GL_TRUE;
		dirty_vert_unifs = 0xFFFF;
		dirty_frag_unifs = 0xFFFFFFFF;
	}
	p->linked[0] = p->vshader->prog;
	p->linked[1] = p->fshader->prog;

	// Set up uniform buffers
	if (p->vshader->unif_buf_size) {
		p->unif_vbuffer = vglCalloc(1, p->vshader->unif_buf_size);
	}
	if (p->fshader->unif_buf_size) {
		p->unif_fbuffer = vglCalloc(1, p->fshader->unif_buf_size);
	}

	// Analyzing fragment shader
	uint32_t i, cnt, j;
	for (i = 0; i < TEXTURE_IMAGE_UNITS_NUM; i++) {
		p->frag_texunits[i] = GL_FALSE;
		p->vert_texunits[i] = GL_FALSE;
	}
	cnt = backend_program_parameter_count(p->fshader->prog);
	uint32_t *_ptr = vglProgramGetParameterBase(p->fshader->prog);
	uint32_t *ptr = _ptr;
	for (i = 0; i < cnt; i++) {
		SceGxmProgramParameter *param = (SceGxmProgramParameter *)ptr;
		SceGxmParameterCategory cat = backend_param_category(param);
		if (cat == SCE_GXM_PARAMETER_CATEGORY_SAMPLER || (cat == SCE_GXM_PARAMETER_CATEGORY_UNIFORM && backend_param_container_index(param) == UBOS_NUM)) {
			p->frag_uniforms_num++;
		} else if (cat == SCE_GXM_PARAMETER_CATEGORY_UNIFORM_BUFFER) {
			ubo *u = (ubo *)vglMalloc(sizeof(ubo));
			u->chain = p->frag_ubos;
			u->idx = backend_param_resource_index(param);
			u->ptr = (const SceGxmProgramParameter *)get_block_details(p->fshader, param);
			u->bind = 0;
			u->alias = NULL;
			p->frag_ubos = u;
		}
		ptr += 4;
	}
	if (p->frag_uniforms_num) {
		p->frag_uniforms = (uniform *)vglMalloc(sizeof(uniform) * p->frag_uniforms_num);
		ptr = _ptr;
		j = 0;
		for (i = 0; i < cnt; i++) {
			SceGxmProgramParameter *param = (SceGxmProgramParameter *)ptr;
			SceGxmParameterCategory cat = backend_param_category(param);
			if (cat == SCE_GXM_PARAMETER_CATEGORY_SAMPLER) {
				uint8_t texunit_idx = backend_param_resource_index(param) + 1;
				if (p->max_frag_texunit_idx < texunit_idx) {
					p->max_frag_texunit_idx = texunit_idx;
				}
				uniform *u = &p->frag_uniforms[j++];
				u->ptr = param;
				u->type = backend_param_is_sampler_cube(param) ? UNIFORM_CUBE_SAMPLER : UNIFORM_SAMPLER;
				u->sampler_index = 0;
				p->frag_texunits[texunit_idx - 1] = u;
#ifdef HAVE_GLSL_TEXTURE_SIZE
				u->sampler = NULL;
				const char *pname = backend_param_name(param);
				for (uint8_t i = 0; i < p->fshader->sized_samplers_num; i++) {
					if (!strcmp(pname, p->fshader->sized_samplers[i].name)) {
						char smp[16];
						sprintf(smp, "vgl_smp%u", i);
						// If the linked uniform is missing, textureSize usage has been stripped out
						if (backend_program_find_parameter_by_name(p->fshader->prog, smp)) {
							u->sampler = &p->fshader->sized_samplers[i];
						}
						break;
					}
				}
#endif
			} else if (cat == SCE_GXM_PARAMETER_CATEGORY_UNIFORM && backend_param_container_index(param) == UBOS_NUM) {
				uniform *u = &p->frag_uniforms[j++];
				u->ptr = param;
				u->vptr = NULL;
				u->fptr = (uint8_t *)p->unif_fbuffer + backend_param_resource_index(param) * 4;
				u->type = UNIFORM_DATA;
#ifdef HAVE_GLSL_TEXTURE_SIZE
				u->sampler = NULL;
				const char *pname = backend_param_name(param);
				for (uint8_t i = 0; i < p->fshader->sized_samplers_num; i++) {
					char smp[16];
					sprintf(smp, "vgl_smp%u", i);
					if (!strcmp(pname, smp)) {
						u->sampler = &p->fshader->sized_samplers[i];
						break;
					}
				}
#endif
			}
			ptr += 4;
		}
#ifdef HAVE_GLSL_TEXTURE_SIZE
		// Assign to every sampler uniform the uniform buffer ptr of the equivalent data uniform
		for (int i = 0; i < p->frag_uniforms_num; i++) {
			uniform *u1 = &p->frag_uniforms[i];
			if (u1->sampler && u1->type != UNIFORM_DATA) {
				for (int j = 0; j < p->frag_uniforms_num; j++) {
					uniform *u2 = &p->frag_uniforms[j];
					if (u2->sampler == u1->sampler && u2->type == UNIFORM_DATA) {
						u1->fptr = u2->fptr;
						break;
					}
				}
			}
		}
#endif
		const SceGxmProgramParameter *flip = backend_program_find_parameter_by_name(p->fshader->prog, "vgl_FragCoordFlip");
		p->frag_coord_flip = flip ? (float *)((uint8_t *)p->unif_fbuffer + backend_param_resource_index(flip) * 4) : NULL;
	}

	// Analyzing vertex shader
	cnt = backend_program_parameter_count(p->vshader->prog);
	_ptr = vglProgramGetParameterBase(p->vshader->prog);
	ptr = _ptr;
	for (i = 0; i < cnt; i++) {
		SceGxmProgramParameter *param = (SceGxmProgramParameter *)ptr;
		SceGxmParameterCategory cat = backend_param_category(param);
		if (cat == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) {
			p->attr_num++;
		} else if (cat == SCE_GXM_PARAMETER_CATEGORY_SAMPLER || (cat == SCE_GXM_PARAMETER_CATEGORY_UNIFORM && backend_param_container_index(param) == UBOS_NUM)) {
			p->vert_uniforms_num++;
		} else if (cat == SCE_GXM_PARAMETER_CATEGORY_UNIFORM_BUFFER) {
			ubo *u = (ubo *)vglMalloc(sizeof(ubo));
			u->chain = p->vert_ubos;
			u->idx = backend_param_resource_index(param);
			u->ptr = (const SceGxmProgramParameter *)get_block_details(p->vshader, param);
			u->bind = 0;
			u->alias = has_block_alias(p->frag_ubos, ((block_uniform *)u->ptr)->name);
			p->vert_ubos = u;
		}
		ptr += 4;
	}
	if (p->vert_uniforms_num) {
		p->vert_uniforms = (uniform *)vglMalloc(sizeof(uniform) * p->vert_uniforms_num);
		j = 0;
		ptr = _ptr;
		for (i = 0; i < cnt; i++) {
			SceGxmProgramParameter *param = (SceGxmProgramParameter *)ptr;
			SceGxmParameterCategory cat = backend_param_category(param);
			if (cat == SCE_GXM_PARAMETER_CATEGORY_SAMPLER) {
				uint8_t texunit_idx = backend_param_resource_index(param) + 1;
				if (p->max_vert_texunit_idx < texunit_idx) {
					p->max_vert_texunit_idx = texunit_idx;
				}
				uniform *u = &p->vert_uniforms[j++];
				u->ptr = param;
				u->type = backend_param_is_sampler_cube(param) ? UNIFORM_CUBE_SAMPLER : UNIFORM_SAMPLER;
				u->sampler_index = 0;
				p->vert_texunits[texunit_idx - 1] = u;
			} else if (cat == SCE_GXM_PARAMETER_CATEGORY_UNIFORM && backend_param_container_index(param) == UBOS_NUM) {
				uniform *u = &p->vert_uniforms[j++];
				u->ptr = param;
				u->type = UNIFORM_DATA;
				u->vptr = (uint8_t *)p->unif_vbuffer + backend_param_resource_index(param) * 4;
				u->fptr = get_uniform_alias_data_ptr(p->frag_uniforms, p->frag_uniforms_num, backend_param_name(param));
			}
			ptr += 4;
		}
#ifdef HAVE_FFP_SHADER_SUPPORT
		for (int i = 0; i < FFP_BINDS_NUM; i++) {
			SceGxmProgramParameter *param = backend_program_find_parameter_by_name(p->vshader->prog, ffp_bind_names[i]);
			if (param) {
				for (int j = 0; j < p->vert_uniforms_num; j++) {
					if (p->vert_uniforms[j].ptr == param) {
						p->ffp_binds[i] = &p->vert_uniforms[j];
						break;
					}
				}
			}
		}
#endif
	}

#ifdef ENABLE_LEGACY_PIPELINE
	// Creating fragment and vertex program via sceGxmShaderPatcher if using vgl* draw pipeline
	if (p->attr_mode != VGL_ATTRIB_REGULAR) {
		patch_vertex_program(p->vshader->id, p->attr, p->attr_num,
			p->stream, p->attr_mode == VGL_ATTRIB_UNPACKED ? p->attr_num : 1, &p->vprog);
		rebuild_frag_shader(p->fshader->id, &p->fprog, (SceGxmProgram *)p->vshader->prog, is_fbo_float ? SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4 : SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4);
		p->is_fbo_float = is_fbo_float;
#ifdef HAVE_ACCURATE_MSAA
		p->msaa_mode = VGL_ACTIVE_MSAA_MODE;
#endif

		// Populating current blend settings
		p->blend_info.raw = blend_info.raw;
	} else
#endif
	{
		setup_attrib_map(p);
	}
}

void glUseProgram(GLuint prog) {
	THREAD_SAFE()

	if (cur_program == prog) {
		return;
	}

#ifndef SKIP_ERROR_HANDLING
	if (prog) {
		GRAB_PROGRAM(p, prog)
		if (p->status != PROG_LINKED) {
			SET_GL_ERROR(GL_INVALID_OPERATION)
		}
	}
#endif

	// Setting current custom program to passed program
	cur_program = prog;
	dirty_shader_frag_unifs = GL_TRUE;
	dirty_shader_vert_unifs = GL_TRUE;
	dirty_vert_unifs = 0xFFFF;
	dirty_frag_unifs = 0xFFFFFFFF;
}

GLuint glGetUniformBlockIndex(GLuint prog, const GLchar *uniformBlockName) {
	// Grabbing passed program
	program *p = vgl_progs[prog - 1];

	// Getting the desired location, by instance name first and then by block name
	for (int by_block_name = 0; by_block_name < 2; by_block_name++) {
		ubo *j = p->vert_ubos;
		while (j) {
			block_uniform *b = (block_uniform *)j->ptr;
			if (!strcmp(by_block_name ? b->block_name : b->name, uniformBlockName)) {
				return j->alias ? (GLuint)j->alias : (GLuint)j;
			}
			j = j->chain;
		}
		j = p->frag_ubos;
		while (j) {
			block_uniform *b = (block_uniform *)j->ptr;
			if (!strcmp(by_block_name ? b->block_name : b->name, uniformBlockName)) {
				return (GLuint)j;
			}
			j = j->chain;
		}
	}

	return GL_INVALID_INDEX;
}

void glUniformBlockBinding(GLuint prog, GLuint uniformBlockIndex, GLuint uniformBlockBinding) {
	THREAD_SAFE()

	ubo *u = (ubo *)uniformBlockIndex;
	u->bind = uniformBlockBinding;
}

GLint glGetUniformLocation(GLuint prog, const GLchar *name) {
#ifndef SKIP_ERROR_HANDLING
	if (!find_program(prog) || vgl_progs[prog - 1]->status != PROG_LINKED) {
		SET_GL_ERROR_WITH_RET(GL_INVALID_OPERATION, -1)
	}
#endif
	// Grabbing passed program
	program *p = vgl_progs[prog - 1];

#ifdef STRICT_UNIFORMS_COMPLIANCE
	int index = 0;
	char tmp[64];
	char *start = strstr(name, "[");
	// Members of structs have names like lights[0].color
	if (start && !backend_program_find_parameter_by_name(p->vshader->prog, name) && !backend_program_find_parameter_by_name(p->fshader->prog, name)) {
		strcpy(tmp, name);
		start = tmp + (start - name);
		name = tmp;
		char *end = strstr(start + 1, "]");
		start[0] = end[0] = 0;
		index = atoi(start + 1);
	}

	uniform_location ret;
#endif

	// Checking if parameter is a vertex or fragment related one
	uniform *j;
	uint32_t cnt;
	const SceGxmProgramParameter *u = backend_program_find_parameter_by_name(p->vshader->prog, name);
	if (u == NULL) {
		u = backend_program_find_parameter_by_name(p->fshader->prog, name);
		if (u == NULL) {
			return -1;
		} else {
			j = p->frag_uniforms;
			cnt = p->frag_uniforms_num;
#ifdef STRICT_UNIFORMS_COMPLIANCE
			ret.is_vertex = GL_FALSE;
#endif
		}
	} else {
		j = p->vert_uniforms;
		cnt = p->vert_uniforms_num;
#ifdef STRICT_UNIFORMS_COMPLIANCE
		ret.is_vertex = GL_TRUE;
#endif
	}

	// Getting the desired location
	for (uint32_t i = 0; i < cnt; i++) {
		if (j[i].ptr == u) {
#ifdef STRICT_UNIFORMS_COMPLIANCE			
			ret.offset = index;
			ret.zero = 0;
			ret.program_idx = prog - 1;
			ret.uniform_idx = i;
			return ret.raw;
#else
			return -((GLint)&j[i]);
#endif
		}
	}

	return -1;
}

/*
 * vita-shaderc places plain uniforms as std140 does: the elements of float and vec2 arrays and the columns of
 * mat2 are 16 bytes apart. Such a parameter has four components, although the call gives only one or two.
 */
#define UNIFORM_HAS_GAPS(u, size) ((size) < 3 && backend_param_component_count((u)->ptr) == 4)
static void set_uniform_data(const uniform *u, uint8_t *dst, int offs, uint32_t count, uint32_t size, const void *data, SceGxmParameterType type) {
	const SceGxmParameterType dst_type = backend_param_type(u->ptr);
	if (UNIFORM_HAS_GAPS(u, size)) {
		dst += 16 * offs;
		for (uint32_t i = 0; i < count; i++) {
			vglSetUniformData(dst + 16 * i, dst_type, 0, 1, size, (const uint32_t *)data + size * i, type);
		}
	} else {
		vglSetUniformData(dst, dst_type, offs, count, size, data, type);
	}
}

#define vgl_fill_uniform_data(p, type, size, count) { \
	if (count == 1 && size >= 1 && size <= 4 && offs == 0 && (type == SCE_GXM_PARAMETER_TYPE_F32 || type == SCE_GXM_PARAMETER_TYPE_S32)) { \
		const SceGxmParameterType dst_type = backend_param_type(u->ptr); \
		if (dst_type == type) { \
			if (u->vptr) { \
				__builtin_memcpy(u->vptr, p, size * sizeof(uint32_t)); \
				dirty_shader_vert_unifs = GL_TRUE; \
			} \
			if (u->fptr) { \
				__builtin_memcpy(u->fptr, p, size * sizeof(uint32_t)); \
				dirty_shader_frag_unifs = GL_TRUE; \
			} \
		} else { \
			if (u->vptr) { \
				vglSetUniformData(u->vptr, dst_type, offs, count, size, p, type); \
				dirty_shader_vert_unifs = GL_TRUE; \
			} \
			if (u->fptr) { \
				vglSetUniformData(u->fptr, dst_type, offs, count, size, p, type); \
				dirty_shader_frag_unifs = GL_TRUE; \
			} \
		} \
	} else { \
		if (u->vptr) { \
			set_uniform_data(u, u->vptr, offs, count, size, p, type); \
			dirty_shader_vert_unifs = GL_TRUE; \
		} \
		if (u->fptr) { \
			set_uniform_data(u, u->fptr, offs, count, size, p, type); \
			dirty_shader_frag_unifs = GL_TRUE; \
		} \
	} \
}

// Type of a parameter as the source of the shader has it, NULL if that is not known
static const param_type *get_param_type(const shader *s, const SceGxmProgramParameter *param) {
	if (!s->types) {
		return NULL;
	}
	const param_type *t = &s->types[((const uint32_t *)param - vglProgramGetParameterBase(s->prog)) / 4];
	return t->type ? t : NULL;
}

static void get_type_dimensions(GLenum type, int *rows, int *columns) {
	*rows = *columns = 1;
	switch (type) {
	case GL_FLOAT_VEC2:
	case GL_INT_VEC2:
	case GL_BOOL_VEC2:
		*rows = 2;
		break;
	case GL_FLOAT_VEC3:
	case GL_INT_VEC3:
	case GL_BOOL_VEC3:
		*rows = 3;
		break;
	case GL_FLOAT_VEC4:
	case GL_INT_VEC4:
	case GL_BOOL_VEC4:
		*rows = 4;
		break;
	case GL_FLOAT_MAT2:
		*rows = *columns = 2;
		break;
	case GL_FLOAT_MAT3:
		*rows = *columns = 3;
		break;
	case GL_FLOAT_MAT4:
		*rows = *columns = 4;
		break;
	default:
		break;
	}
}

// Returns the number of values, 0 on errors
static int read_uniform(GLuint prog, GLint location, double *values) {
	program *p = find_program(prog);
	if (!p) {
		SET_GL_ERROR_WITH_RET(GL_INVALID_VALUE, 0)
	} else if (p->status != PROG_LINKED || location == -1 || location == 0) {
		SET_GL_ERROR_WITH_RET(GL_INVALID_OPERATION, 0)
	}
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);
	if (u->type != UNIFORM_DATA) {
		values[0] = u->sampler_index;
		return 1;
	}

	// Matrices are arrays of columns
	const uint8_t *src = (const uint8_t *)(u->vptr ? u->vptr : u->fptr);
	const SceGxmParameterType type = backend_param_type(u->ptr);
	int size = backend_param_component_count(u->ptr), columns = 1;
	const shader *owner = u->vptr ? p->vshader : p->fshader;
	int width = type == SCE_GXM_PARAMETER_TYPE_F32 || type == SCE_GXM_PARAMETER_TYPE_S32 || type == SCE_GXM_PARAMETER_TYPE_U32 ? 4 : (type == SCE_GXM_PARAMETER_TYPE_U8 || type == SCE_GXM_PARAMETER_TYPE_S8 ? 1 : 2);
	int stride = size < 3 ? (type == SCE_GXM_PARAMETER_TYPE_F16 ? 8 : 2 * width) : 4 * width;
	const param_type *known = get_param_type(owner, u->ptr);
	if (known) {
		get_type_dimensions(known->type, &size, &columns);
	}
	src += offs * stride;
	for (int i = 0; i < columns * size; i++) {
		const uint8_t *v = src + i / size * stride + i % size * width;
		switch (type) {
		case SCE_GXM_PARAMETER_TYPE_F32:
			values[i] = *(const float *)v;
			break;
		case SCE_GXM_PARAMETER_TYPE_F16:
			values[i] = *(const __fp16 *)v;
			break;
		case SCE_GXM_PARAMETER_TYPE_S32:
			values[i] = *(const int32_t *)v;
			break;
		case SCE_GXM_PARAMETER_TYPE_U32:
			values[i] = *(const uint32_t *)v;
			break;
		case SCE_GXM_PARAMETER_TYPE_S16:
			values[i] = *(const int16_t *)v;
			break;
		case SCE_GXM_PARAMETER_TYPE_U16:
			values[i] = *(const uint16_t *)v;
			break;
		case SCE_GXM_PARAMETER_TYPE_S8:
			values[i] = *(const int8_t *)v;
			break;
		default:
			values[i] = *v;
			break;
		}
	}
	return columns * size;
}

void glGetUniformfv(GLuint prog, GLint location, GLfloat *params) {
	THREAD_SAFE()

	double values[16];
	int num = read_uniform(prog, location, values);
	for (int i = 0; i < num; i++) {
		params[i] = values[i];
	}
}

void glGetUniformiv(GLuint prog, GLint location, GLint *params) {
	THREAD_SAFE()

	double values[16];
	int num = read_uniform(prog, location, values);
	for (int i = 0; i < num; i++) {
		params[i] = values[i] < 0 ? values[i] - 0.5 : values[i] + 0.5;
	}
}

inline void glUniform1i(GLint location, GLint v0) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	if (u->type != UNIFORM_DATA) { // Sampler
		u->sampler_index = v0;
	} else { // Regular Uniform
		vgl_fill_uniform_data(&v0, SCE_GXM_PARAMETER_TYPE_S32, 1, 1)
	}
}

void glProgramUniform1i(GLuint prog, GLint location, GLint v0) {
	glUniform1i(location, v0);
}

inline void glUniform1iv(GLint location, GLsizei count, const GLint *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);
	
	// Setting passed value to desired uniform
	if (u->type != UNIFORM_DATA) { // Sampler
		u->sampler_index = value[0];
	} else { // Regular Uniform
		vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_S32, 1, count)
	}
}

void glProgramUniform1iv(GLuint prog, GLint location, GLsizei count, const GLint *value) {
	glUniform1iv(location, count, value);
}

inline void glUniform1f(GLint location, GLfloat v0) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);
	
	// Setting passed value to desired uniform
	vgl_fill_uniform_data(&v0, SCE_GXM_PARAMETER_TYPE_F32, 1, 1)
}

void glProgramUniform1f(GLuint prog, GLint location, GLfloat v0) {
	glUniform1f(location, v0);
}

inline void glUniform1fv(GLint location, GLsizei count, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 1, count)
}

void glProgramUniform1fv(GLuint prog, GLint location, GLsizei count, const GLfloat *value) {
	glUniform1fv(location, count, value);
}

inline void glUniform2i(GLint location, GLint v0, GLint v1) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	GLint src[2] = {v0, v1};
	vgl_fill_uniform_data(src, SCE_GXM_PARAMETER_TYPE_S32, 2, 1)
}

void glProgramUniform2i(GLuint prog, GLint location, GLint v0, GLint v1) {
	glUniform2i(location, v0, v1);
}

inline void glUniform2iv(GLint location, GLsizei count, const GLint *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_S32, 2, count)
}

void glProgramUniform2iv(GLuint prog, GLint location, GLsizei count, const GLint *value) {
	glUniform2iv(location, count, value);
}

inline void glUniform2f(GLint location, GLfloat v0, GLfloat v1) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	GLfloat src[2] = {v0, v1};
	vgl_fill_uniform_data(src, SCE_GXM_PARAMETER_TYPE_F32, 2, 1)
}

void glProgramUniform2f(GLuint prog, GLint location, GLfloat v0, GLfloat v1) {
	glUniform2f(location, v0, v1);
}

inline void glUniform2fv(GLint location, GLsizei count, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 2, count)
}

void glProgramUniform2fv(GLuint prog, GLint location, GLsizei count, const GLfloat *value) {
	glUniform2fv(location, count, value);
}

inline void glUniform3i(GLint location, GLint v0, GLint v1, GLint v2) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	GLint src[3] = {v0, v1, v2};
	vgl_fill_uniform_data(src, SCE_GXM_PARAMETER_TYPE_S32, 3, 1)
}

void glProgramUniform3i(GLuint prog, GLint location, GLint v0, GLint v1, GLint v2) {
	glUniform3i(location, v0, v1, v2);
}

inline void glUniform3iv(GLint location, GLsizei count, const GLint *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_S32, 3, count)
}

void glProgramUniform3iv(GLuint prog, GLint location, GLsizei count, const GLint *value) {
	glUniform3iv(location, count, value);
}

inline void glUniform3f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	GLfloat src[3] = {v0, v1, v2};
	vgl_fill_uniform_data(src, SCE_GXM_PARAMETER_TYPE_F32, 3, 1)
}

void glProgramUniform3f(GLuint prog, GLint location, GLfloat v0, GLfloat v1, GLfloat v2) {
	glUniform3f(location, v0, v1, v2);
}

inline void glUniform3fv(GLint location, GLsizei count, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 3, count)
}

void glProgramUniform3fv(GLuint prog, GLint location, GLsizei count, const GLfloat *value) {
	glUniform3fv(location, count, value);
}

inline void glUniform4i(GLint location, GLint v0, GLint v1, GLint v2, GLint v3) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	GLint src[4] = {v0, v1, v2, v3};
	vgl_fill_uniform_data(src, SCE_GXM_PARAMETER_TYPE_S32, 4, 1)
}

void glProgramUniform4i(GLuint prog, GLint location, GLint v0, GLint v1, GLint v2, GLint v3) {
	glUniform4i(location, v0, v1, v2, v3);
}

inline void glUniform4iv(GLint location, GLsizei count, const GLint *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_S32, 4, count)
}

void glProgramUniform4iv(GLuint prog, GLint location, GLsizei count, const GLint *value) {
	glUniform4iv(location, count, value);
}

inline void glUniform4f(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	GLfloat src[4] = {v0, v1, v2, v3};
	vgl_fill_uniform_data(src, SCE_GXM_PARAMETER_TYPE_F32, 4, 1)
}

void glProgramUniform4f(GLuint prog, GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) {
	glUniform4f(location, v0, v1, v2, v3);
}

inline void glUniform4fv(GLint location, GLsizei count, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 4, count)
}

void glProgramUniform4fv(GLuint prog, GLint location, GLsizei count, const GLfloat *value) {
	glUniform4fv(location, count, value);
}

inline void glUniformMatrix2fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	float stack_tmp[4 * 4];
	if (transpose) {
		float *tmp = count <= 4 ? stack_tmp : gpu_alloc_mapped_temp(count * 4 * sizeof(float));
		for (int i = 0; i < count; i++) {
			matrix2x2_transpose(&tmp[i * 4], &value[i * 4]);
		}
		value = tmp;
	}
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 2, 2 * count)
}

void glProgramUniformMatrix2fv(GLuint prog, GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
	glUniformMatrix2fv(location, count, transpose, value);
}

inline void glUniformMatrix3fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	float stack_tmp[4 * 9];
	if (transpose) {
		float *tmp = count <= 4 ? stack_tmp : gpu_alloc_mapped_temp(count * 9 * sizeof(float));
		for (int i = 0; i < count; i++) {
			matrix3x3_transpose(&tmp[i * 9], &value[i * 9]);
		}
		value = tmp;
	}
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 3, 3 * count)
}

void glProgramUniformMatrix3fv(GLuint prog, GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
	glUniformMatrix3fv(location, count, transpose, value);
}

inline void glUniformMatrix4fv(GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
	THREAD_SAFE()

	// Checking if the uniform does exist
	if (location == -1 || location == 0) {
		return;
	}

	// Grabbing passed uniform
	int offs = 0;
	uniform *u = (uniform *)get_uniform_from_ptr(location, &offs);

	// Setting passed value to desired uniform
	float stack_tmp[4 * 16];
	if (transpose) {
		float *tmp = count <= 4 ? stack_tmp : gpu_alloc_mapped_temp(count * 16 * sizeof(float));
		for (int i = 0; i < count; i++) {
			matrix4x4_transpose(&tmp[i * 16], &value[i * 16]);
		}
		value = tmp;
	}
	vgl_fill_uniform_data(value, SCE_GXM_PARAMETER_TYPE_F32, 4, 4 * count)
}

void glProgramUniformMatrix4fv(GLuint prog, GLint location, GLsizei count, GLboolean transpose, const GLfloat *value) {
	glUniformMatrix4fv(location, count, transpose, value);
}

void glEnableVertexAttribArray(GLuint index) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	uint32_t bit = 1 << index;
	if (!(cur_vao->vertex_attrib_state & bit)) {
		cur_vao->vertex_attrib_state |= bit;
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#else
	cur_vao->vertex_attrib_state |= (1 << index);
#endif
}

void glDisableVertexAttribArray(GLuint index) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	uint32_t bit = 1 << index;
	if (cur_vao->vertex_attrib_state & bit) {
		cur_vao->vertex_attrib_state &= ~bit;
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#else
	cur_vao->vertex_attrib_state &= ~(1 << index);
#endif
}

void glGetVertexAttribPointerv(GLuint index, GLenum pname, void **pointer) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (pname != GL_VERTEX_ATTRIB_ARRAY_POINTER) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, pname)
	} else if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE);
	}
#endif
	pointer[0] = (void *)cur_vao->vertex_attrib_offsets[index];
}

void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (size < 1 || size > 4 || stride < 0 || index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	uint32_t old_offset = cur_vao->vertex_attrib_offsets[index];
	uint32_t old_vbo = cur_vao->vertex_attrib_vbo[index];
	SceGxmAttributeFormat old_format = cur_vao->vertex_attrib_config[index].format;
	uint8_t old_component_count = cur_vao->vertex_attrib_config[index].componentCount;
	uint16_t old_stride = cur_vao->vertex_stream_config[index].stride;
#endif
	cur_vao->vertex_attrib_offsets[index] = (uint32_t)pointer;
	set_vao_buffer(&cur_vao->vertex_attrib_vbo[index], vertex_array_unit);

	SceGxmVertexAttribute *attributes = &cur_vao->vertex_attrib_config[index];
	SceGxmVertexStream *streams = &cur_vao->vertex_stream_config[index];

	// Detecting attribute format and size
	unsigned short bpe;
	switch (type) {
	case GL_HALF_FLOAT:
	case GL_HALF_FLOAT_OES:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_F16;
		bpe = 2;
		break;
	case GL_FLOAT:
#ifdef HAVE_FIXED_ATTRIBUTES
	case GL_FIXED:
#endif
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
		bpe = 4;
		break;
	case GL_SHORT:
		attributes->format = normalized ? SCE_GXM_ATTRIBUTE_FORMAT_S16N : SCE_GXM_ATTRIBUTE_FORMAT_S16;
		bpe = 2;
		break;
	case GL_UNSIGNED_SHORT:
		attributes->format = normalized ? SCE_GXM_ATTRIBUTE_FORMAT_U16N : SCE_GXM_ATTRIBUTE_FORMAT_U16;
		bpe = 2;
		break;
	case GL_BYTE:
		attributes->format = normalized ? SCE_GXM_ATTRIBUTE_FORMAT_S8N : SCE_GXM_ATTRIBUTE_FORMAT_S8;
		bpe = 1;
		break;
	case GL_UNSIGNED_BYTE:
		attributes->format = normalized ? SCE_GXM_ATTRIBUTE_FORMAT_U8N : SCE_GXM_ATTRIBUTE_FORMAT_U8;
		bpe = 1;
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, type)
	}
	attributes->componentCount = size;
	streams->stride = stride ? stride : bpe * size;
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (old_offset != cur_vao->vertex_attrib_offsets[index] || old_vbo != cur_vao->vertex_attrib_vbo[index] || old_format != attributes->format || old_component_count != attributes->componentCount || old_stride != streams->stride) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
}

void glVertexAttribDivisor(GLuint index, GLuint divisor) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE)		
	}
	if (divisor > 1) {
		vgl_log("%s:%d %s: Divisor value higher than 1 is not supported. Downgrading to 1.\n", __FILE__, __LINE__, __func__);
	}
#endif

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	uint32_t bit = 1 << index;
	if (divisor) {
		if (!(cur_vao->vertex_attrib_divisor & bit)) {
			cur_vao->vertex_attrib_divisor |= bit;
			cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
		}
	} else if (cur_vao->vertex_attrib_divisor & bit) {
		cur_vao->vertex_attrib_divisor &= ~bit;
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#else
	if (divisor) {
		cur_vao->vertex_attrib_divisor |= (1 << index);
	} else {
		cur_vao->vertex_attrib_divisor &= ~(1 << index);
	}
#endif
}

void glGetVertexAttribiv(GLuint index, GLenum pname, GLint *params) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif
	switch (pname) {
	case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? cur_vao->vertex_attrib_vbo[index] : 0;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_ENABLED:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? GL_TRUE : GL_FALSE;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_SIZE:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? cur_vao->vertex_attrib_config[index].componentCount : cur_vao->vertex_attrib_size[index];
		break;
	case GL_VERTEX_ATTRIB_ARRAY_STRIDE:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? cur_vao->vertex_stream_config[index].stride : 0;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_TYPE:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? gxm_vd_fmt_to_gl(cur_vao->vertex_attrib_config[index].format) : GL_FLOAT;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? (cur_vao->vertex_attrib_config[index].format >= SCE_GXM_ATTRIBUTE_FORMAT_U8N && cur_vao->vertex_attrib_config[index].format <= SCE_GXM_ATTRIBUTE_FORMAT_S16N) : GL_FALSE;
		break;
	case GL_CURRENT_VERTEX_ATTRIB:
#ifndef SKIP_ERROR_HANDLING
		if (index == 0) {
			SET_GL_ERROR(GL_INVALID_OPERATION)
		}
#endif
		params[0] = cur_vao->vertex_attrib_value[index][0];
		params[1] = cur_vao->vertex_attrib_size[index] > 1 ? cur_vao->vertex_attrib_value[index][1] : 0;
		params[2] = cur_vao->vertex_attrib_size[index] > 2 ? cur_vao->vertex_attrib_value[index][2] : 0;
		params[3] = cur_vao->vertex_attrib_size[index] > 3 ? cur_vao->vertex_attrib_value[index][3] : 1;
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, pname)
	}
}

void glGetVertexAttribfv(GLuint index, GLenum pname, GLfloat *params) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif
	switch (pname) {
	case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? cur_vao->vertex_attrib_vbo[index] : 0;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_ENABLED:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? GL_TRUE : GL_FALSE;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_SIZE:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? cur_vao->vertex_attrib_config[index].componentCount : cur_vao->vertex_attrib_size[index];
		break;
	case GL_VERTEX_ATTRIB_ARRAY_STRIDE:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? cur_vao->vertex_stream_config[index].stride : 0;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_TYPE:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? gxm_vd_fmt_to_gl(cur_vao->vertex_attrib_config[index].format) : GL_FLOAT;
		break;
	case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED:
		params[0] = (cur_vao->vertex_attrib_state & (1 << index)) ? (cur_vao->vertex_attrib_config[index].format >= SCE_GXM_ATTRIBUTE_FORMAT_U8N && cur_vao->vertex_attrib_config[index].format <= SCE_GXM_ATTRIBUTE_FORMAT_S16N) : GL_FALSE;
		break;
	case GL_CURRENT_VERTEX_ATTRIB:
#ifndef SKIP_ERROR_HANDLING
		if (index == 0) {
			SET_GL_ERROR(GL_INVALID_OPERATION)
		}
#endif
		params[0] = cur_vao->vertex_attrib_value[index][0];
		params[1] = cur_vao->vertex_attrib_size[index] > 1 ? cur_vao->vertex_attrib_value[index][1] : 0;
		params[2] = cur_vao->vertex_attrib_size[index] > 2 ? cur_vao->vertex_attrib_value[index][2] : 0;
		params[3] = cur_vao->vertex_attrib_size[index] > 3 ? cur_vao->vertex_attrib_value[index][3] : 1;
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, pname)
	}
}

void glVertexAttrib1f(GLuint index, GLfloat v0) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 1) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(1);
	cur_vao->vertex_attrib_size[index] = 1;
	cur_vao->vertex_attrib_value[index][0] = v0;
}

void glVertexAttrib2f(GLuint index, GLfloat v0, GLfloat v1) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 2) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(2);
	cur_vao->vertex_attrib_size[index] = 2;
	cur_vao->vertex_attrib_value[index][0] = v0;
	cur_vao->vertex_attrib_value[index][1] = v1;
}

void glVertexAttrib3f(GLuint index, GLfloat v0, GLfloat v1, GLfloat v2) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 3) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(3);
	cur_vao->vertex_attrib_size[index] = 3;
	cur_vao->vertex_attrib_value[index][0] = v0;
	cur_vao->vertex_attrib_value[index][1] = v1;
	cur_vao->vertex_attrib_value[index][2] = v2;
}

void glVertexAttrib4f(GLuint index, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 4) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(4);
	cur_vao->vertex_attrib_size[index] = 4;
	cur_vao->vertex_attrib_value[index][0] = v0;
	cur_vao->vertex_attrib_value[index][1] = v1;
	cur_vao->vertex_attrib_value[index][2] = v2;
	cur_vao->vertex_attrib_value[index][3] = v3;
}

void glVertexAttrib1fv(GLuint index, const GLfloat *v) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 1) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(1);
	cur_vao->vertex_attrib_size[index] = 1;
	cur_vao->vertex_attrib_value[index][0] = v[0];
}

void glVertexAttrib2fv(GLuint index, const GLfloat *v) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 2) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(2);
	cur_vao->vertex_attrib_size[index] = 2;
	cur_vao->vertex_attrib_value[index][0] = v[0];
	cur_vao->vertex_attrib_value[index][1] = v[1];
}

void glVertexAttrib3fv(GLuint index, const GLfloat *v) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 3) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(3);
	cur_vao->vertex_attrib_size[index] = 3;
	cur_vao->vertex_attrib_value[index][0] = v[0];
	cur_vao->vertex_attrib_value[index][1] = v[1];
	cur_vao->vertex_attrib_value[index][2] = v[2];
}

void glVertexAttrib4fv(GLuint index, const GLfloat *v) {
	THREAD_SAFE()

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	if (cur_vao->vertex_attrib_size[index] != 4) {
		cur_vao->vertex_layout_version = ++vertex_layout_cur_ver;
	}
#endif
	cur_vao->vertex_attrib_value[index] = reserve_attrib_pool(4);
	cur_vao->vertex_attrib_size[index] = 4;
	cur_vao->vertex_attrib_value[index][0] = v[0];
	cur_vao->vertex_attrib_value[index][1] = v[1];
	cur_vao->vertex_attrib_value[index][2] = v[2];
	cur_vao->vertex_attrib_value[index][3] = v[3];
}

void glBindBufferRange(GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (target != GL_UNIFORM_BUFFER) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, target)
	} else if (index >= UBOS_NUM) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, index)
	} else if (size <= 0) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, size)
	}
#endif

	vgl_ubo_buf[index] = (vbo *)buffer;
	vgl_ubo_offset[index] = offset;
}

void glBindBufferBase(GLenum target, GLuint index, GLuint buffer) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (target != GL_UNIFORM_BUFFER) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, target)
	} else if (index >= UBOS_NUM) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, index)
	}
#endif

	vgl_ubo_buf[index] = (vbo *)buffer;
	vgl_ubo_offset[index] = 0;
}

void glBindAttribLocation(GLuint prog, GLuint index, const GLchar *name) {
	THREAD_SAFE()

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)
	
#ifndef SKIP_ERROR_HANDLING
	if (index >= VERTEX_ATTRIBS_NUM) {
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_VALUE, index)
	} else if (!strncmp(name, "gl_", 3)) {
		SET_GL_ERROR(GL_INVALID_OPERATION)
	}
#endif

	// Remembering the request: it also counts for shaders that are attached or compiled later
	if (strlen(name) < sizeof(p->glsl_attr_map[0].name)) {
		if (!p->glsl_attr_map) {
			p->glsl_attr_map = vglMalloc(sizeof(attr_mapping) * MAX_ATTRIB_REQUESTS);
		}
		int i = 0;
		while (i < p->num_glsl_attr && strcmp(p->glsl_attr_map[i].name, name)) {
			i++;
		}
		if (i < MAX_ATTRIB_REQUESTS) {
			p->glsl_attr_map[i].idx = index;
			strcpy(p->glsl_attr_map[i].name, name);
			if (i == p->num_glsl_attr) {
				p->num_glsl_attr++;
			}
		} else {
			vgl_log("%s:%d: %s: Too many attributes, %s is ignored by later links.\n", __FILE__, __LINE__, __func__, name);
		}
	}

	// If the vertex shader is known, the location is valid at once
	if (p->vshader && p->vshader->prog) {
		bind_attrib(p, index, name);
	}
}

GLint glGetAttribLocation(GLuint prog, const GLchar *name) {
#ifndef SKIP_ERROR_HANDLING
	if (!find_program(prog) || !vgl_progs[prog - 1]->vshader || !vgl_progs[prog - 1]->vshader->prog) {
		SET_GL_ERROR_WITH_RET(GL_INVALID_OPERATION, -1)
	}
#endif
	program *p = vgl_progs[prog - 1];
	const SceGxmProgramParameter *param = backend_program_find_parameter_by_name(p->vshader->prog, name);
	if (param == NULL || backend_param_category(param) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) {
		return -1;
	}
	uint32_t index = backend_param_resource_index(param);

	// Return requested attribute location
	for (int i = 0; i < p->attr_highest_idx; i++) {
		if (p->attr[i].regIndex == index) {
			return i;
		}
	}

	return -1;
}

void glGetActiveAttrib(GLuint prog, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (bufSize < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)
#ifndef SKIP_ERROR_HANDLING
	if (p->status != PROG_LINKED) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	int i, cnt = backend_program_parameter_count(p->vshader->prog);
	uint32_t *ptr = vglProgramGetParameterBase(p->vshader->prog);
	SceGxmProgramParameter *param;
	for (i = 0; i < cnt; i++) {
		param = (SceGxmProgramParameter *)ptr;
		if (backend_param_category(param) == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE && (backend_param_resource_index(param) / 4) == index) {
			break;
		}
		ptr += 4;
	}

	// Copying attribute name
	const char *pname = backend_param_name(param);
	const param_type *known = get_param_type(p->vshader, param);
	*type = known ? known->type : gxm_attr_type_to_gl(backend_param_component_count(param), backend_param_array_size(param));
	*size = 1;
	if (bufSize == 0) {
		if (length) {
			*length = 0;
		}
		return;
	}
	bufSize = min(strlen(pname), bufSize - 1);
	if (length) {
		*length = bufSize;
	}
	strncpy(name, pname, bufSize);
	name[bufSize] = 0;
}

void glGetActiveUniform(GLuint prog, GLuint index, GLsizei bufSize, GLsizei *length, GLint *size, GLenum *type, GLchar *name) {
	THREAD_SAFE()

	// Grabbing passed program
	GRAB_PROGRAM(p, prog)

#ifndef SKIP_ERROR_HANDLING
	if (bufSize < 0 || (index >= p->vert_uniforms_num + p->frag_uniforms_num)) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	// Grabbing desired uniform
	uniform *u;
	if (index >= p->vert_uniforms_num) {
		u = &p->frag_uniforms[index - p->vert_uniforms_num];
	} else {
		u = &p->vert_uniforms[index];
	}

	// Detecting uniform type
	const char *pname = backend_param_name(u->ptr);
	const param_type *known = get_param_type(index >= p->vert_uniforms_num ? p->fshader : p->vshader, u->ptr);
	if (known) {
		*size = known->size;
		*type = known->type;
	} else if (backend_param_category(u->ptr) == SCE_GXM_PARAMETER_CATEGORY_SAMPLER) {
		*type = backend_param_is_sampler_cube(u->ptr) ? GL_SAMPLER_CUBE : GL_SAMPLER_2D;
		*size = 1;
	} else {
		*size = backend_param_array_size(u->ptr);
		*type = gxm_unif_type_to_gl(backend_param_type(u->ptr), backend_param_component_count(u->ptr), size);
	}
	
	// Copying uniform name
	if (bufSize == 0) {
		if (length) {
			*length = 0;
		}
		return;
	}
	bufSize = min(strlen(pname), bufSize - 1);
	if (length) {
		*length = bufSize;
	}
	strncpy(name, pname, bufSize);
	name[bufSize] = 0;
}

/*
 * ------------------------------
 * -    VGL_EXT_gxp_shaders     -
 * ------------------------------
 */

// Equivalent of glBindAttribLocation but for sceGxm architecture
void vglBindAttribLocation(GLuint prog, GLuint index, const GLchar *name, const GLuint num, const GLenum type) {
	THREAD_SAFE()

#ifdef ENABLE_LEGACY_PIPELINE
	// Grabbing passed program
	GRAB_PROGRAM(p, prog)
	SceGxmVertexAttribute *attributes = &p->attr[index];
	SceGxmVertexStream *streams = &p->stream[index];

	// Looking for desired parameter in requested program
	const SceGxmProgramParameter *param = backend_program_find_parameter_by_name(p->vshader->prog, name);
	if (param == NULL) {
		return;
	}

	// Setting stream index and offset values
	attributes->streamIndex = index;
	attributes->offset = 0;

	// Detecting attribute format and size
	int bpe;
	switch (type) {
	case GL_FLOAT:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
		bpe = sizeof(float);
		break;
	case GL_SHORT:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_S16N;
		bpe = sizeof(int16_t);
		break;
	case GL_UNSIGNED_BYTE:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_U8N;
		bpe = sizeof(uint8_t);
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, type)
	}

	// Setting various info about the stream
	attributes->componentCount = num;
	attributes->regIndex = backend_param_resource_index(param);
	streams->stride = bpe * num;
	streams->indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
	p->attr_mode = VGL_ATTRIB_UNPACKED;
#endif
}

// Equivalent of glBindAttribLocation but for sceGxm architecture when packed attributes are used
GLint vglBindPackedAttribLocation(GLuint prog, const GLchar *name, const GLuint num, const GLenum type, GLuint offset, GLint stride) {
#ifdef ENABLE_LEGACY_PIPELINE
	// Grabbing passed program
	program *p = vgl_progs[prog - 1];
	SceGxmVertexAttribute *attributes = &p->attr[p->attr_idx];
	SceGxmVertexStream *streams = &p->stream[0];

	// Looking for desired parameter in requested program
	const SceGxmProgramParameter *param = backend_program_find_parameter_by_name(p->vshader->prog, name);
	if (param == NULL) {
		return GL_FALSE;
	}

	// Setting stream index and offset values
	attributes->streamIndex = 0;
	attributes->offset = offset;

	// Detecting attribute format and size
	int bpe;
	switch (type) {
	case GL_FLOAT:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
		bpe = sizeof(float);
		break;
	case GL_SHORT:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_S16N;
		bpe = sizeof(int16_t);
		break;
	case GL_UNSIGNED_BYTE:
		attributes->format = SCE_GXM_ATTRIBUTE_FORMAT_U8N;
		bpe = sizeof(uint8_t);
		break;
	default:
		SET_GL_ERROR_WITH_RET(GL_INVALID_ENUM, GL_FALSE)
	}

	// Setting various info about the stream
	attributes->componentCount = num;
	attributes->regIndex = backend_param_resource_index(param);
	streams->stride = stride ? stride : bpe * num;
	streams->indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
	p->attr_mode = VGL_ATTRIB_PACKED;
	p->attr_idx++;
#endif
	return GL_TRUE;
}

// Equivalent of glVertexAttribPointer but for sceGxm architecture
void vglVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, GLuint count, const GLvoid *pointer) {
	THREAD_SAFE()

#ifdef ENABLE_LEGACY_PIPELINE
#ifndef SKIP_ERROR_HANDLING
	// Error handling
	if (stride < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	// Detecting type size
	int bpe;
	switch (type) {
	case GL_FLOAT:
		bpe = sizeof(GLfloat);
		break;
	case GL_SHORT:
		bpe = sizeof(GLshort);
		break;
	default:
		SET_GL_ERROR_WITH_VALUE(GL_INVALID_ENUM, type)
	}

	// Allocating enough memory on vitaGL mempool
	void *ptr = gpu_alloc_mapped_temp(count * bpe * size);

	// Copying passed data to vitaGL mempool
	if (stride == 0) {
		vgl_fast_memcpy(ptr, pointer, count * bpe * size); // Faster if stride == 0
	} else {
		int i;
		uint8_t *dst = (uint8_t *)ptr;
		uint8_t *src = (uint8_t *)pointer;
		for (i = 0; i < count; i++) {
			vgl_fast_memcpy(dst, src, bpe * size);
			dst += (bpe * size);
			src += stride;
		}
	}

	// Setting vertex stream to passed index in sceGxm
	backend_set_vertex_stream(index, ptr);
#endif
}

void vglVertexAttribPointerMapped(GLuint index, const GLvoid *pointer) {
	THREAD_SAFE()

#ifdef ENABLE_LEGACY_PIPELINE
	// Setting vertex stream to passed index in sceGxm
	backend_set_vertex_stream(index, pointer);
#endif
}

void vglGetShaderBinary(GLuint handle, GLsizei bufSize, GLsizei *length, void *binary) {
	THREAD_SAFE()

#ifndef SKIP_ERROR_HANDLING
	if (bufSize < 0) {
		SET_GL_ERROR(GL_INVALID_VALUE)
	}
#endif

	// Grabbing passed shader
	GRAB_SHADER(s, handle)

	// A source gives what the last glLinkProgram has made of it
	const shader *compiled = s->source ? s->variant : s;
	if (!compiled || !compiled->prog) {
		SET_GL_ERROR(GL_INVALID_OPERATION)
	}
	GLsizei size = serialized_shader_size(compiled);
	if (size > bufSize) {
		SET_GL_ERROR(GL_INVALID_OPERATION)
	}
	serialize_shader(binary, compiled);
	if (length) {
		*length = size;
	}
}

// Both shaders of a program connect their varyings by name, so that these have nothing to do
void vglAddSemanticBinding(const GLchar *const *varying, GLint index, GLenum type) {
}

void vglAddSemanticBindingHint(const GLchar *const *varying, GLenum type) {
}

void vglSetSemanticBindingMode(GLenum mode) {
}

void vglUseLowPrecision(GLboolean val) {
}

void vglOverrideTexFormat(GLenum target) {
	THREAD_SAFE()

#ifdef HAVE_UNPURE_TEXFORMATS
	switch (target) {
	case GL_TEXTURE_1D:
		vgl_tex2d_override = 1;
		break;
	default:
		vgl_tex2d_override = 0;
		break;
	}
#endif
}

void vglShaderGxpBinary(GLsizei count, const GLuint *handles, const void *binary, GLsizei length) {
	THREAD_SAFE()

	// Grabbing passed shader
	GRAB_SHADER(s, handles[0])
	
	load_shader_binary(s, binary, length);
}
