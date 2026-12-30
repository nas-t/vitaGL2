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
 * shader_draw.c:
 * Draws with shader programs: vertex data, textures and uniforms go from the state of the application to sceGxm
 */

#include "programs.h"

#define disable_draw_attrib(i) \
	orig_stride[i] = streams[i].stride; \
	orig_fmt[i] = attributes[i].format; \
	orig_size[i] = attributes[i].componentCount; \
	streams[i].stride = 0; \
	attributes[i].offset = 0; \
	attributes[i].componentCount = cur_vao->vertex_attrib_size[attr_idx]; \
	attributes[i].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;

#ifdef SAFER_DRAW_SPEEDHACK
#define handle_unpacked_attrib(first, count) \
	if (cur_vao->vertex_attrib_state & (1 << attr_idx)) { \
		if (cur_vao->vertex_attrib_vbo[attr_idx]) { \
			vbo *gpu_buf = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx]; \
			ptrs[i] = (uint8_t *)gpu_buf->ptr + cur_vao->vertex_attrib_offsets[attr_idx] + first * streams[i].stride; \
			gpu_buf->last_frame = vgl_framecount; \
			attributes[i].offset = 0; \
		} else { \
			if (count * streams[i].stride > SAFE_DRAW_SIZE_THRESHOLD) { \
				ptrs[i] = (void *)cur_vao->vertex_attrib_offsets[attr_idx] + first * streams[i].stride; \
			} else { \
				ptrs[i] = gpu_alloc_mapped_temp(count * streams[i].stride); \
				vgl_fast_memcpy(ptrs[i], (void *)cur_vao->vertex_attrib_offsets[attr_idx] + first * streams[i].stride, count * streams[i].stride); \
				attributes[i].offset = 0; \
			} \
		} \
	} else { \
		disable_draw_attrib(i) \
	}
#else
#define handle_unpacked_attrib(first, count) \
	if (cur_vao->vertex_attrib_state & (1 << attr_idx)) { \
		if (cur_vao->vertex_attrib_vbo[attr_idx]) { \
			vbo *gpu_buf = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx]; \
			ptrs[i] = (uint8_t *)gpu_buf->ptr + cur_vao->vertex_attrib_offsets[attr_idx] + first * streams[i].stride; \
			gpu_buf->last_frame = vgl_framecount; \
			attributes[i].offset = 0; \
		} else { \
			ptrs[i] = gpu_alloc_mapped_temp(count * streams[i].stride); \
			vgl_fast_memcpy(ptrs[i], (void *)cur_vao->vertex_attrib_offsets[attr_idx] + first * streams[i].stride, count * streams[i].stride); \
			attributes[i].offset = 0; \
		} \
	} else { \
		disable_draw_attrib(i) \
	}
#endif

#define handle_speedhack_attrib() \
	for (int i = 0; i < p->attr_num; i++) { \
		uint8_t attr_idx = p->attr_map[i]; \
		attributes[i].regIndex = p->attr[attr_idx].regIndex; \
		if (cur_vao->vertex_attrib_state & (1 << attr_idx)) { \
			if (cur_vao->vertex_attrib_vbo[attr_idx]) { \
				vbo *gpu_buf = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx]; \
				ptrs[i] = (uint8_t *)gpu_buf->ptr + cur_vao->vertex_attrib_offsets[attr_idx]; \
				gpu_buf->last_frame = vgl_framecount; \
				attributes[i].offset = 0; \
			} else { \
				ptrs[i] = (void *)cur_vao->vertex_attrib_offsets[attr_idx]; \
				attributes[i].offset = 0; \
			} \
		} else { \
			disable_draw_attrib(i) \
		} \
	}

#define handle_packed_vbo_attrib() \
	if (cur_vao->vertex_attrib_state & (1 << attr_idx)) { \
		attributes[i].offset = cur_vao->vertex_attrib_offsets[attr_idx]; \
	} else { \
		disable_draw_attrib(i) \
	}	

#define handle_packed_attrib() \
	if (cur_vao->vertex_attrib_state & (1 << attr_idx)) { \
		attributes[i].offset = cur_vao->vertex_attrib_offsets[attr_idx] - cur_vao->vertex_attrib_offsets[p->attr_map[0]]; \
	} else { \
		disable_draw_attrib(i) \
	}

// WPOS has its origin at the top left of the render target: gl_FragCoord.y = WPOS.y * flip.x + flip.y
#ifdef HAVE_UNFLIPPED_FBOS
#define FRAG_COORD_FLIPPED GL_TRUE
#else
#define FRAG_COORD_FLIPPED is_rendering_display
#endif
#define update_frag_coord_flip() \
	if (p->frag_coord_flip) { \
		float flip_scale = FRAG_COORD_FLIPPED ? -1.0f : 1.0f; \
		float flip_offset = FRAG_COORD_FLIPPED ? (float)(is_rendering_display ? DISPLAY_HEIGHT : in_use_framebuffer->height) : 0.0f; \
		if (p->frag_coord_flip[0] != flip_scale || p->frag_coord_flip[1] != flip_offset) { \
			p->frag_coord_flip[0] = flip_scale; \
			p->frag_coord_flip[1] = flip_offset; \
			dirty_shader_frag_unifs = GL_TRUE; \
		} \
	}

#ifndef HAVE_FFP_SHADER_SUPPORT
#define upload_uniforms() \
	if (p->vert_uniforms && dirty_shader_vert_unifs) { \
		void *buffer = vglReserveVertexUniformBuffer(p->vshader->unif_buf_size); \
		vgl_fast_memcpy(buffer, p->unif_vbuffer, p->vshader->unif_buf_size); \
		dirty_shader_vert_unifs = GL_FALSE; \
	} \
	update_frag_coord_flip() \
	if (p->frag_uniforms && dirty_shader_frag_unifs) { \
		void *buffer = vglReserveFragmentUniformBuffer(p->fshader->unif_buf_size); \
		vgl_fast_memcpy(buffer, p->unif_fbuffer, p->fshader->unif_buf_size); \
		dirty_shader_frag_unifs = GL_FALSE; \
	} \
	if (p->vert_ubos) { \
		ubo *u = p->vert_ubos; \
		while (u) { \
			ubo *b = u->alias ? u->alias : u; \
			if (vgl_ubo_buf[b->bind]) { \
				backend_set_vertex_uniform_buffer(u->idx, (uint8_t *)vgl_ubo_buf[b->bind]->ptr + vgl_ubo_offset[b->bind]); \
				vgl_ubo_buf[b->bind]->last_frame = vgl_framecount; \
			} \
			u = (ubo *)u->chain; \
		} \
	} \
	if (p->frag_ubos) { \
		ubo *u = p->frag_ubos; \
		while (u) { \
			if (vgl_ubo_buf[u->bind]) { \
				backend_set_fragment_uniform_buffer(u->idx, (uint8_t *)vgl_ubo_buf[u->bind]->ptr + vgl_ubo_offset[u->bind]); \
				vgl_ubo_buf[u->bind]->last_frame = vgl_framecount; \
			} \
			u = (ubo *)u->chain; \
		} \
	}
#else
#define upload_uniforms() \
	if (p->vert_uniforms && (dirty_vert_unifs || dirty_shader_vert_unifs)) { \
		void *buffer = vglReserveVertexUniformBuffer(p->vshader->unif_buf_size); \
		if (dirty_vert_unifs) { \
			dirty_vert_unifs = GL_FALSE; \
			if (p->ffp_binds[FFP_MVP_MATRIX]) { \
				if (mvp_modified) { \
					matrix4x4_multiply(vgl_mvp_matrix, projection_matrix, modelview_matrix); \
					recalculate_normal_matrix(); \
					mvp_modified = GL_FALSE; \
				} \
				matrix4x4 columns; \
				matrix4x4_transpose(columns, vgl_mvp_matrix); \
				vglSetUniformData(p->ffp_binds[FFP_MVP_MATRIX]->vptr, SCE_GXM_PARAMETER_TYPE_F32, 0, 4, 4, (const float *)columns, SCE_GXM_PARAMETER_TYPE_F32); \
			} \
			if (p->ffp_binds[FFP_MV_MATRIX]) { \
				matrix4x4 columns; \
				matrix4x4_transpose(columns, modelview_matrix); \
				vglSetUniformData(p->ffp_binds[FFP_MV_MATRIX]->vptr, SCE_GXM_PARAMETER_TYPE_F32, 0, 4, 4, (const float *)columns, SCE_GXM_PARAMETER_TYPE_F32); \
			} \
			if (p->ffp_binds[FFP_NORMAL_MATRIX]) { \
				if (mvp_modified) { \
					matrix4x4_multiply(vgl_mvp_matrix, projection_matrix, modelview_matrix); \
					recalculate_normal_matrix(); \
					mvp_modified = GL_FALSE; \
				} \
				matrix3x3 columns; \
				matrix3x3_transpose(columns, normal_matrix); \
				vglSetUniformData(p->ffp_binds[FFP_NORMAL_MATRIX]->vptr, SCE_GXM_PARAMETER_TYPE_F32, 0, 3, 3, (const float *)columns, SCE_GXM_PARAMETER_TYPE_F32); \
			} \
		} \
		vgl_fast_memcpy(buffer, p->unif_vbuffer, p->vshader->unif_buf_size); \
		dirty_shader_vert_unifs = GL_FALSE; \
	} \
	update_frag_coord_flip() \
	if (p->frag_uniforms && dirty_shader_frag_unifs) { \
		void *buffer = vglReserveFragmentUniformBuffer(p->fshader->unif_buf_size); \
		vgl_fast_memcpy(buffer, p->unif_fbuffer, p->fshader->unif_buf_size); \
		dirty_shader_frag_unifs = GL_FALSE; \
	} \
	if (p->vert_ubos) { \
		ubo *u = p->vert_ubos; \
		while (u) { \
			ubo *b = u->alias ? u->alias : u; \
			if (vgl_ubo_buf[b->bind]) { \
				backend_set_vertex_uniform_buffer(u->idx, (uint8_t *)vgl_ubo_buf[b->bind]->ptr + vgl_ubo_offset[b->bind]); \
				vgl_ubo_buf[b->bind]->last_frame = vgl_framecount; \
			} \
			u = (ubo *)u->chain; \
		} \
	} \
	if (p->frag_ubos) { \
		ubo *u = p->frag_ubos; \
		while (u) { \
			if (vgl_ubo_buf[u->bind]) { \
				backend_set_fragment_uniform_buffer(u->idx, (uint8_t *)vgl_ubo_buf[u->bind]->ptr + vgl_ubo_offset[u->bind]); \
				vgl_ubo_buf[u->bind]->last_frame = vgl_framecount; \
			} \
			u = (ubo *)u->chain; \
		} \
	}
#endif
	
#ifdef HAVE_ACCURATE_MSAA
#define setup_frag_program() \
	if ((p->blend_info.raw != blend_info.raw) || (is_fbo_float != p->is_fbo_float) || p->msaa_mode != VGL_ACTIVE_MSAA_MODE) { \
		p->is_fbo_float = is_fbo_float; \
		p->blend_info.raw = blend_info.raw; \
		p->msaa_mode = VGL_ACTIVE_MSAA_MODE; \
		rebuild_frag_shader(p->fshader->id, &p->fprog, (SceGxmProgram *)p->vshader->prog, is_fbo_float ? SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4 : SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4); \
	} \
	backend_set_fragment_program(p->fprog);
#else
#define setup_frag_program() \
	if ((p->blend_info.raw != blend_info.raw) || (is_fbo_float != p->is_fbo_float)) { \
		p->is_fbo_float = is_fbo_float; \
		p->blend_info.raw = blend_info.raw; \
		rebuild_frag_shader(p->fshader->id, &p->fprog, (SceGxmProgram *)p->vshader->prog, is_fbo_float ? SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4 : SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4); \
	} \
	backend_set_fragment_program(p->fprog);
#endif
	
#define align_attributes(attributes, streams) \
	if (p->has_unaligned_attrs) { \
		attributes = temp_attributes; \
		streams = temp_streams; \
		for (int i = 0; i < p->attr_num; i++) { \
			uint8_t attr_idx = p->attr_map[i]; \
			temp_attributes[i] = cur_vao->vertex_attrib_config[attr_idx]; \
			temp_streams[i] = cur_vao->vertex_stream_config[attr_idx]; \
			attributes[i].streamIndex = i; \
		} \
	} else { \
		attributes = cur_vao->vertex_attrib_config; \
		streams = cur_vao->vertex_stream_config; \
	}
	
static SceGxmVertexAttribute temp_attributes[VERTEX_ATTRIBS_NUM];
static SceGxmVertexStream temp_streams[VERTEX_ATTRIBS_NUM];
static unsigned short orig_stride[VERTEX_ATTRIBS_NUM];
static SceGxmAttributeFormat orig_fmt[VERTEX_ATTRIBS_NUM];
static unsigned char orig_size[VERTEX_ATTRIBS_NUM];

#ifdef HAVE_GLSL_TEXTURE_SIZE
static inline __attribute__((always_inline)) void update_texture_size_uniform(uniform *u, texture *tex) {
	if (u->sampler) {
		uint32_t width, height;
		vglGetTexSizes(&tex->gxm_tex, &width, &height);
		float *sizes = (float *)u->fptr;
		float w = width, h = height;
		if (sizes[0] != w || sizes[1] != h) {
			sizes[0] = w;
			sizes[1] = h;
			dirty_shader_frag_unifs = GL_TRUE;
		}
	}
}
#endif

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
enum {
	VERTEX_LAYOUT_MULTI_DRAW,
	VERTEX_LAYOUT_ARRAYS,
	VERTEX_LAYOUT_ELEMENTS
};

typedef struct {
	program *prog;
	vao *vao;
	uint32_t prog_version;
	uint32_t vao_version;
	uint8_t type;
	uint8_t variant;
	GLboolean is_packed;
	GLboolean is_full_vbo;
	SceGxmVertexAttribute attr[VERTEX_ATTRIBS_NUM];
	SceGxmVertexStream stream[VERTEX_ATTRIBS_NUM];
	SceGxmVertexProgram *vprog;
} vertex_layout_cache_entry;

#define VERTEX_LAYOUT_CACHE_ENTRIES 4
static vertex_layout_cache_entry vertex_layout_cache[VERTEX_LAYOUT_CACHE_ENTRIES] = {};
static uint8_t vertex_layout_cache_id = 0;

static inline __attribute__((always_inline)) vertex_layout_cache_entry *vertex_layout_lookup(program *p, uint8_t type, uint8_t variant) {
	for (uint32_t i = 0; i < VERTEX_LAYOUT_CACHE_ENTRIES; i++) {
		vertex_layout_cache_entry *entry = &vertex_layout_cache[i];
		if (entry->prog == p && entry->vao == cur_vao && entry->type == type && entry->prog_version == p->vertex_layout_version && entry->vao_version == cur_vao->vertex_layout_version && entry->variant == variant) {
			return entry;
		}
	}
	return NULL;
}

static inline __attribute__((always_inline)) vertex_layout_cache_entry *vertex_layout_lookup_simple(program *p, uint8_t type) {
	for (uint32_t i = 0; i < VERTEX_LAYOUT_CACHE_ENTRIES; i++) {
		vertex_layout_cache_entry *entry = &vertex_layout_cache[i];
		if (entry->prog == p && entry->vao == cur_vao && entry->type == type && entry->prog_version == p->vertex_layout_version && entry->vao_version == cur_vao->vertex_layout_version) {
			return entry;
		}
	}
	return NULL;
}

static inline __attribute__((always_inline)) void vertex_layout_cache_insert(program *p, uint8_t type, uint8_t variant,
	GLboolean is_packed, GLboolean is_full_vbo, const SceGxmVertexAttribute *attributes, const SceGxmVertexStream *streams) {
	vertex_layout_cache_entry *entry = &vertex_layout_cache[vertex_layout_cache_id];
	vertex_layout_cache_id = (vertex_layout_cache_id + 1) & (VERTEX_LAYOUT_CACHE_ENTRIES - 1);
	entry->prog = p;
	entry->vao = cur_vao;
	entry->prog_version = p->vertex_layout_version;
	entry->vao_version = cur_vao->vertex_layout_version;
	entry->type = type;
	entry->variant = variant;
	entry->is_packed = is_packed;
	entry->is_full_vbo = is_full_vbo;
	vgl_fast_memcpy(entry->attr, attributes, p->attr_num * sizeof(SceGxmVertexAttribute));
	vgl_fast_memcpy(entry->stream, streams, p->attr_num * sizeof(SceGxmVertexStream));
	entry->vprog = p->vprog;
}

static inline __attribute__((always_inline)) void vertex_layout_setup_ptrs(program *p, GLboolean is_packed,
	uint32_t first, uint32_t packed_count, uint32_t unpacked_count, void **ptrs) {
	uint8_t first_attr_idx = p->attr_map[0];
	vbo *target_vbo = (vbo *)cur_vao->vertex_attrib_vbo[first_attr_idx];

	if (is_packed) {
		uint32_t stride = cur_vao->vertex_stream_config[first_attr_idx].stride;
		if (target_vbo) {
			ptrs[0] = (uint8_t *)target_vbo->ptr + first * stride;
			target_vbo->last_frame = vgl_framecount;
		} else {
			uint32_t size = packed_count * stride;
#ifdef SAFER_DRAW_SPEEDHACK
			if (size > SAFE_DRAW_SIZE_THRESHOLD) {
				ptrs[0] = (void *)cur_vao->vertex_attrib_offsets[first_attr_idx] + first * stride;
			} else
#endif
			{
				ptrs[0] = gpu_alloc_mapped_temp(size);
				vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[first_attr_idx] + first * stride, size);
			}
		}
	} else {
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			if (cur_vao->vertex_attrib_state & (1 << attr_idx)) {
				uint32_t stride = cur_vao->vertex_stream_config[attr_idx].stride;
				vbo *attr_vbo = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx];
				if (attr_vbo) {
					ptrs[i] = (uint8_t *)attr_vbo->ptr + cur_vao->vertex_attrib_offsets[attr_idx] + first * stride;
					attr_vbo->last_frame = vgl_framecount;
				} else {
					uint32_t size = unpacked_count * stride;
#ifdef SAFER_DRAW_SPEEDHACK
					if (size > SAFE_DRAW_SIZE_THRESHOLD) {
						ptrs[i] = (void *)cur_vao->vertex_attrib_offsets[attr_idx] + first * stride;
					} else
#endif
					{
						ptrs[i] = gpu_alloc_mapped_temp(size);
						vgl_fast_memcpy(ptrs[i], (void *)cur_vao->vertex_attrib_offsets[attr_idx] + first * stride, size);
					}
				}
			}
		}
	}
}
#endif

void reset_shader_draw(void) {
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	vgl_memset(&vertex_layout_cache, 0, sizeof(vertex_layout_cache));
	vertex_layout_cache_id = 0;
#endif
}

void _glMultiDrawArrays_CustomShadersIMPL(SceGxmPrimitiveType gxm_p, uint16_t *idx_ptr, const GLint *first, const GLsizei *count, GLint lowest, GLsizei highest, GLsizei drawcount) {
#ifdef HAVE_PROFILING
	uint32_t draw_start = sceKernelGetProcessTimeLow();
#endif
	program *p = &vgl_progs[cur_program - 1];

	// Check if a blend info rebuild is required and upload fragment program
	setup_frag_program();

	// Uploading fragment textures on relative texture units
	for (int i = 0; i < p->max_frag_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->frag_texunits[i]) {
#endif
			texture_unit *tex_unit = &texture_units[(int)p->frag_texunits[i]->sampler_index];
			uint8_t tex_type = p->frag_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[tex_unit->tex_id[tex_type]];
#ifdef HAVE_TEX_CACHE
			restore_tex_cache(tex);
#endif
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			sampler *smp = samplers[(int)p->frag_texunits[i]->sampler_index];
			if (smp) {
				vglSetTexMinFilter(&tex->gxm_tex, smp->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, smp->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, smp->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, smp->u_mode);
				vglSetTexVMode(&tex->gxm_tex, smp->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, smp->use_mips ? tex->mip_count : 0);
				vglSetTexLodBias(&tex->gxm_tex, smp->lod_bias);
				tex->overridden = GL_TRUE;
			} else if (tex->overridden) {
				vglSetTexMinFilter(&tex->gxm_tex, tex->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, tex->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, tex->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, tex->u_mode);
				vglSetTexVMode(&tex->gxm_tex, tex->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? tex->mip_count : 0);
				vglSetTexLodBias(&tex->gxm_tex, tex->lod_bias);
				tex->overridden = GL_FALSE;
			}
			SceGxmTexture tmp_tex;
			backend_set_fragment_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifdef HAVE_GLSL_TEXTURE_SIZE
			update_texture_size_uniform(p->frag_texunits[i], tex);
#endif
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

	// Uploading vertex textures on relative texture units
	for (int i = 0; i < p->max_vert_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->vert_texunits[i]) {
#endif
			texture_unit *tex_unit = &texture_units[(int)p->vert_texunits[i]->sampler_index];
			uint8_t tex_type = p->vert_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[tex_unit->tex_id[tex_type]];
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			sampler *smp = samplers[(int)p->vert_texunits[i]->sampler_index];
			if (smp) {
				vglSetTexMinFilter(&tex->gxm_tex, smp->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, smp->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, smp->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, smp->u_mode);
				vglSetTexVMode(&tex->gxm_tex, smp->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, smp->use_mips ? tex->mip_count : 0);
				tex->overridden = GL_TRUE;
			} else if (tex->overridden) {
				vglSetTexMinFilter(&tex->gxm_tex, tex->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, tex->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, tex->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, tex->u_mode);
				vglSetTexVMode(&tex->gxm_tex, tex->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? tex->mip_count : 0);
				tex->overridden = GL_FALSE;
			}
			SceGxmTexture tmp_tex;
			backend_set_vertex_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	vertex_layout_cache_entry *layout_entry = vertex_layout_lookup(p, VERTEX_LAYOUT_MULTI_DRAW, 0);
	if (layout_entry) {
#ifdef HAVE_PROFILING
		vgl_vcache_stats.layout_hits++;
#endif
		void *ptrs[VERTEX_ATTRIBS_NUM];
		SceGxmVertexStream *streams = layout_entry->stream;
		vertex_layout_setup_ptrs(p, layout_entry->is_packed, lowest, highest - lowest, highest - lowest, ptrs);
		p->vprog = layout_entry->vprog;
		backend_set_vertex_program(p->vprog);
		upload_uniforms();
		for (int j = 0; j < drawcount; j++) {
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				if (cur_vao->vertex_attrib_state & (1 << attr_idx)) {
					if (layout_entry->is_packed) {
						backend_set_vertex_stream(i, ptrs[0] + (first[j] - lowest) * streams[0].stride);
					} else {
						backend_set_vertex_stream(i, ptrs[i] + (first[j] - lowest) * streams[i].stride);
					}
				} else if (!j) {
					backend_set_vertex_stream(i, cur_vao->vertex_attrib_value[attr_idx]);
				}
			}
			backend_draw(gxm_p, SCE_GXM_INDEX_FORMAT_U16, idx_ptr, count[j]);
		}
#ifdef HAVE_PROFILING
		shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
		shaders_draw_cnt++;
#endif
		return;
	}
#ifdef HAVE_PROFILING
	vgl_vcache_stats.layout_misses++;
#endif
#endif

	// Aligning attributes
	SceGxmVertexAttribute *attributes;
	SceGxmVertexStream *streams;
	align_attributes(attributes, streams);

	void *ptrs[VERTEX_ATTRIBS_NUM];
	vbo *target_vbo = (vbo *)cur_vao->vertex_attrib_vbo[p->attr_map[0]];
#ifdef STRICT_DRAW_COMPLIANCE
	GLboolean is_packed[VERTEX_ATTRIBS_NUM];
	GLboolean packed_compatible = cur_vao->vertex_attrib_state & (1 << p->attr_map[0]) ? GL_TRUE : GL_FALSE;
	if (packed_compatible) {
		__builtin_memset(is_packed, GL_TRUE, VERTEX_ATTRIBS_NUM);
	} else {
		__builtin_memset(is_packed, GL_FALSE, VERTEX_ATTRIBS_NUM);
	}
#else
	GLboolean is_packed = p->attr_num > 1 && (cur_vao->vertex_attrib_state & (1 << p->attr_map[0]));
	if (is_packed) {
#endif
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
#ifdef STRICT_DRAW_COMPLIANCE
			if (!(cur_vao->vertex_attrib_state & (1 << attr_idx))) {
				continue;
			}
#endif
			vbo *attr_vbo = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx];
			if (attr_vbo) {
#ifdef STRICT_DRAW_COMPLIANCE
				__builtin_memset(is_packed, GL_FALSE, VERTEX_ATTRIBS_NUM);
				break;
#else
				if (attr_vbo != target_vbo) {
					is_packed = GL_FALSE;
					break;
				}
#endif
#ifdef STRICT_DRAW_COMPLIANCE
			} else {
				if (packed_compatible && (!(cur_vao->vertex_attrib_offsets[p->attr_map[0]] + streams[0].stride > cur_vao->vertex_attrib_offsets[attr_idx] && cur_vao->vertex_attrib_offsets[attr_idx] >= cur_vao->vertex_attrib_offsets[p->attr_map[0]]))) {
					is_packed[i] = GL_FALSE;
				}
#endif
			}
		}
#ifndef STRICT_DRAW_COMPLIANCE
		if (is_packed && (!(cur_vao->vertex_attrib_offsets[p->attr_map[0]] + streams[0].stride > cur_vao->vertex_attrib_offsets[p->attr_map[1]] && cur_vao->vertex_attrib_offsets[p->attr_map[1]] > cur_vao->vertex_attrib_offsets[p->attr_map[0]]))) {
			is_packed = GL_FALSE;
		}
	}
#endif
#ifdef STRICT_DRAW_COMPLIANCE
	// Gathering real attribute data pointers
	if (is_packed[0]) {
		ptrs[0] = gpu_alloc_mapped_temp((highest - lowest) * streams[0].stride);
		vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]] + lowest * streams[0].stride, (highest - lowest) * streams[0].stride);
	}
	for (int i = 0; i < p->attr_num; i++) {
		uint8_t attr_idx = p->attr_map[i];
		attributes[i].regIndex = p->attr[attr_idx].regIndex;
		if (is_packed[i]) {
			handle_packed_attrib();
		} else {
			handle_unpacked_attrib(lowest, highest - lowest);
		}
	}
#else
	// Gathering real attribute data pointers
	if (is_packed) {
		if (target_vbo) {
			ptrs[0] = (void *)target_vbo->ptr + lowest * streams[0].stride;
			target_vbo->last_frame = vgl_framecount;
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				attributes[i].regIndex = p->attr[attr_idx].regIndex;
				handle_packed_vbo_attrib();
			}
		} else {
			ptrs[0] = gpu_alloc_mapped_temp((highest - lowest) * streams[0].stride);
			vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]] + lowest * streams[0].stride, (highest - lowest) * streams[0].stride);		
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				attributes[i].regIndex = p->attr[attr_idx].regIndex;
				handle_packed_attrib();
			}
		}
	} else {
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			attributes[i].regIndex = p->attr[attr_idx].regIndex;
			handle_unpacked_attrib(lowest, highest - lowest);
		}
	}
#endif

#ifndef INDICES_SPEEDHACK
	for (int i = 0; i < p->attr_num; i++) {
		streams[i].indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
	}
#endif

	// Uploading new vertex program
	patch_vertex_program(p->vshader->id, attributes, p->attr_num, streams, p->attr_num, &p->vprog);
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	vertex_layout_cache_insert(p, VERTEX_LAYOUT_MULTI_DRAW, 0, is_packed, GL_FALSE, attributes, streams);
#endif
	backend_set_vertex_program(p->vprog);

	// Uploading both fragment and vertex uniforms data
	upload_uniforms();
	
	for (int j = 0; j < drawcount; j++) {
		// Uploading vertex streams
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			GLboolean is_active = (cur_vao->vertex_attrib_state & (1 << attr_idx)) ? GL_TRUE : GL_FALSE;
			if (is_active) {
#ifdef STRICT_DRAW_COMPLIANCE
				if (is_packed[i]) {
					backend_set_vertex_stream(i, ptrs[0] + (first[j] - lowest) * streams[0].stride);
				} else {
					backend_set_vertex_stream(i, ptrs[i] + (first[j] - lowest) * streams[i].stride);
				}
#else
				if (is_packed) {
					backend_set_vertex_stream(i, ptrs[0] + (first[j] - lowest) * streams[0].stride);
				} else {
					backend_set_vertex_stream(i, ptrs[i] + (first[j] - lowest) * streams[i].stride);
				}
#endif
			} else if (!j) {
				backend_set_vertex_stream(i, cur_vao->vertex_attrib_value[attr_idx]);
			}
		}
		
		backend_draw(gxm_p, SCE_GXM_INDEX_FORMAT_U16, idx_ptr, count[j]);
	}
	if (!p->has_unaligned_attrs) {
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			attributes[i].regIndex = i;
			if (!(cur_vao->vertex_attrib_state & (1 << attr_idx))) {
				streams[i].stride = orig_stride[i];
				attributes[i].componentCount = orig_size[i];
				attributes[i].format = orig_fmt[i];
			}
		}
	}
#ifdef HAVE_PROFILING
	shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
	shaders_draw_cnt++;
#endif
}

GLboolean _glDrawArrays_CustomShadersIMPL(GLint first, GLsizei count, GLboolean instanced) {
#ifdef HAVE_PROFILING
	uint32_t draw_start = sceKernelGetProcessTimeLow();
#endif
	program *p = &vgl_progs[cur_program - 1];

	// Check if a blend info rebuild is required and upload fragment program
	setup_frag_program();

	// Uploading fragment textures on relative texture units
	for (int i = 0; i < p->max_frag_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->frag_texunits[i]) {
#endif
			texture_unit *tex_unit = &texture_units[(int)p->frag_texunits[i]->sampler_index];
			uint8_t tex_type = p->frag_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[tex_unit->tex_id[tex_type]];
#ifdef HAVE_TEX_CACHE
			restore_tex_cache(tex);
#endif
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			sampler *smp = samplers[(int)p->frag_texunits[i]->sampler_index];
			if (smp) {
				vglSetTexMinFilter(&tex->gxm_tex, smp->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, smp->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, smp->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, smp->u_mode);
				vglSetTexVMode(&tex->gxm_tex, smp->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, smp->use_mips ? tex->mip_count : 0);
				vglSetTexLodBias(&tex->gxm_tex, smp->lod_bias);
				tex->overridden = GL_TRUE;
			} else if (tex->overridden) {
				vglSetTexMinFilter(&tex->gxm_tex, tex->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, tex->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, tex->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, tex->u_mode);
				vglSetTexVMode(&tex->gxm_tex, tex->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? tex->mip_count : 0);
				vglSetTexLodBias(&tex->gxm_tex, tex->lod_bias);
				tex->overridden = GL_FALSE;
			}
			SceGxmTexture tmp_tex;
			backend_set_fragment_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifdef HAVE_GLSL_TEXTURE_SIZE
			update_texture_size_uniform(p->frag_texunits[i], tex);
#endif
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

	// Uploading vertex textures on relative texture units
	for (int i = 0; i < p->max_vert_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->vert_texunits[i]) {
#endif
			texture_unit *tex_unit = &texture_units[(int)p->vert_texunits[i]->sampler_index];
			uint8_t tex_type = p->vert_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[tex_unit->tex_id[tex_type]];
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			sampler *smp = samplers[(int)p->vert_texunits[i]->sampler_index];
			if (smp) {
				vglSetTexMinFilter(&tex->gxm_tex, smp->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, smp->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, smp->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, smp->u_mode);
				vglSetTexVMode(&tex->gxm_tex, smp->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, smp->use_mips ? tex->mip_count : 0);
				tex->overridden = GL_TRUE;
			} else if (tex->overridden) {
				vglSetTexMinFilter(&tex->gxm_tex, tex->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, tex->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, tex->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, tex->u_mode);
				vglSetTexVMode(&tex->gxm_tex, tex->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? tex->mip_count : 0);
				tex->overridden = GL_FALSE;
			}
			SceGxmTexture tmp_tex;
			backend_set_vertex_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	uint8_t layout_variant = instanced ? 1 : 0;
	vertex_layout_cache_entry *layout_entry = vertex_layout_lookup(p, VERTEX_LAYOUT_ARRAYS, layout_variant);
	if (layout_entry) {
#ifdef HAVE_PROFILING
		vgl_vcache_stats.layout_hits++;
#endif
		void *ptrs[VERTEX_ATTRIBS_NUM];
		vertex_layout_setup_ptrs(p, layout_entry->is_packed, first, count, count, ptrs);
		p->vprog = layout_entry->vprog;
		backend_set_vertex_program(p->vprog);
		upload_uniforms();
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			if (cur_vao->vertex_attrib_state & (1 << attr_idx)) {
				if (layout_entry->is_packed) {
					backend_set_vertex_stream(i, ptrs[0]);
				} else {
					backend_set_vertex_stream(i, ptrs[i]);
				}
			} else {
				backend_set_vertex_stream(i, cur_vao->vertex_attrib_value[attr_idx]);
			}
		}
#ifdef HAVE_PROFILING
		shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
		shaders_draw_cnt++;
#endif
		return GL_TRUE;
	}
#ifdef HAVE_PROFILING
	vgl_vcache_stats.layout_misses++;
#endif
#endif

	// Aligning attributes
	SceGxmVertexAttribute *attributes;
	SceGxmVertexStream *streams;
	align_attributes(attributes, streams);

	void *ptrs[VERTEX_ATTRIBS_NUM];
#ifndef DRAW_SPEEDHACK
	vbo *target_vbo = (vbo *)cur_vao->vertex_attrib_vbo[p->attr_map[0]];
#ifdef STRICT_DRAW_COMPLIANCE
	GLboolean is_packed[VERTEX_ATTRIBS_NUM];
	__builtin_memset(is_packed, GL_TRUE, VERTEX_ATTRIBS_NUM);
#else
	GLboolean is_packed = p->attr_num > 1;
	if (is_packed) {
#endif
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			vbo *attr_vbo = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx];
			if (attr_vbo) {
#ifdef STRICT_DRAW_COMPLIANCE
				__builtin_memset(is_packed, GL_FALSE, VERTEX_ATTRIBS_NUM);
				break;
#else
				if (attr_vbo != target_vbo) {
					is_packed = GL_FALSE;
					break;
				}
#endif
#ifdef STRICT_DRAW_COMPLIANCE
			} else {
				if (!(cur_vao->vertex_attrib_offsets[p->attr_map[0]] + streams[0].stride > cur_vao->vertex_attrib_offsets[attr_idx] && cur_vao->vertex_attrib_offsets[attr_idx] >= cur_vao->vertex_attrib_offsets[p->attr_map[0]])) {
					is_packed[attr_idx] = GL_FALSE;
				}
#endif
			}
		}
#ifndef STRICT_DRAW_COMPLIANCE
		if (is_packed && (!(cur_vao->vertex_attrib_offsets[p->attr_map[0]] + streams[0].stride > cur_vao->vertex_attrib_offsets[p->attr_map[1]] && cur_vao->vertex_attrib_offsets[p->attr_map[1]] > cur_vao->vertex_attrib_offsets[p->attr_map[0]]))) {
			is_packed = GL_FALSE;
		}
	}
#endif
#ifdef STRICT_DRAW_COMPLIANCE
	// Gathering real attribute data pointers
	if (is_packed[0]) {
#ifdef SAFER_DRAW_SPEEDHACK
		if (count * streams[0].stride > SAFE_DRAW_SIZE_THRESHOLD) {
			ptrs[0] = (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]] + first * streams[0].stride;
		} else
#endif
		{
			ptrs[0] = gpu_alloc_mapped_temp(count * streams[0].stride);
			vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]] + first * streams[0].stride, count * streams[0].stride);
		}
	}
	for (int i = 0; i < p->attr_num; i++) {
		uint8_t attr_idx = p->attr_map[i];
		attributes[i].regIndex = p->attr[attr_idx].regIndex;
		if (is_packed[i]) {
			handle_packed_attrib();
		} else {
			handle_unpacked_attrib(first, count);
		}
	}
#else
	// Gathering real attribute data pointers
	if (is_packed) {
		if (target_vbo) {
			ptrs[0] = (void *)target_vbo->ptr + first * streams[0].stride;
			target_vbo->last_frame = vgl_framecount;
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				attributes[i].regIndex = p->attr[attr_idx].regIndex;
				handle_packed_vbo_attrib();
			}
		} else {
#ifdef SAFER_DRAW_SPEEDHACK
			if (count * streams[0].stride > SAFE_DRAW_SIZE_THRESHOLD) {
				ptrs[0] = (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]] + first * streams[0].stride;
			} else
#endif
			{
				ptrs[0] = gpu_alloc_mapped_temp(count * streams[0].stride);
				vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]] + first * streams[0].stride, count * streams[0].stride);
			}
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				attributes[i].regIndex = p->attr[attr_idx].regIndex;
				handle_packed_attrib();
			}
		}
	} else {
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			attributes[i].regIndex = p->attr[attr_idx].regIndex;
			handle_unpacked_attrib(first, count);
		}
	}
#endif
#else // DRAW_SPEEDHACK
	handle_speedhack_attrib();
#endif

#ifndef INDICES_SPEEDHACK
	if (instanced) { // Instanced draw
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			streams[i].indexSource = (cur_vao->vertex_attrib_divisor & (1 << attr_idx)) ? SCE_GXM_INDEX_SOURCE_INSTANCE_16BIT : SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
		}		
	} else {
		for (int i = 0; i < p->attr_num; i++) {
			streams[i].indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
		}
	}
#endif

	// Uploading new vertex program
	patch_vertex_program(p->vshader->id, attributes, p->attr_num, streams, p->attr_num, &p->vprog);
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	vertex_layout_cache_insert(p, VERTEX_LAYOUT_ARRAYS, layout_variant, is_packed, GL_FALSE, attributes, streams);
#endif
	backend_set_vertex_program(p->vprog);

	// Uploading both fragment and vertex uniforms data
	upload_uniforms();

	// Uploading vertex streams
	for (int i = 0; i < p->attr_num; i++) {
		uint8_t attr_idx = p->attr_map[i];
		GLboolean is_active = (cur_vao->vertex_attrib_state & (1 << attr_idx)) ? GL_TRUE : GL_FALSE;
		if (is_active) {
#ifdef DRAW_SPEEDHACK
			backend_set_vertex_stream(i, ptrs[i]);
#else
#ifdef STRICT_DRAW_COMPLIANCE
			backend_set_vertex_stream(i, is_packed[i] ? ptrs[0] : ptrs[i]);
#else
			backend_set_vertex_stream(i, is_packed ? ptrs[0] : ptrs[i]);
#endif
#endif
		} else {
			backend_set_vertex_stream(i, cur_vao->vertex_attrib_value[attr_idx]);
		}
		if (!p->has_unaligned_attrs) {
			attributes[i].regIndex = i;
			if (!is_active) {
				streams[i].stride = orig_stride[i];
				attributes[i].componentCount = orig_size[i];
				attributes[i].format = orig_fmt[i];
			}
		}
	}
#ifdef HAVE_PROFILING
	shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
	shaders_draw_cnt++;
#endif
	return GL_TRUE;
}

GLboolean _glDrawElements_CustomShadersIMPL(uint16_t *idx_buf, GLsizei count, uint32_t top_idx, uint32_t base_idx, SceGxmIndexSource index_type) {
#ifdef HAVE_PROFILING
	uint32_t draw_start = sceKernelGetProcessTimeLow();
#endif
	program *p = &vgl_progs[cur_program - 1];

	// Check if a blend info rebuild is required and upload fragment program
	setup_frag_program();

	// Uploading fragment textures on relative texture units
	for (int i = 0; i < p->max_frag_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->frag_texunits[i]) {
#endif
			texture_unit *tex_unit = &texture_units[(int)p->frag_texunits[i]->sampler_index];
			uint8_t tex_type = p->frag_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[tex_unit->tex_id[tex_type]];
#ifdef HAVE_TEX_CACHE
			restore_tex_cache(tex);
#endif
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			sampler *smp = samplers[(int)p->frag_texunits[i]->sampler_index];
			if (smp) {
				vglSetTexMinFilter(&tex->gxm_tex, smp->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, smp->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, smp->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, smp->u_mode);
				vglSetTexVMode(&tex->gxm_tex, smp->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, smp->use_mips ? tex->mip_count : 0);
				vglSetTexLodBias(&tex->gxm_tex, smp->lod_bias);
				tex->overridden = GL_TRUE;
			} else if (tex->overridden) {
				vglSetTexMinFilter(&tex->gxm_tex, tex->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, tex->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, tex->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, tex->u_mode);
				vglSetTexVMode(&tex->gxm_tex, tex->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? tex->mip_count : 0);
				vglSetTexLodBias(&tex->gxm_tex, tex->lod_bias);
				tex->overridden = GL_FALSE;
			}
			SceGxmTexture tmp_tex;
			backend_set_fragment_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifdef HAVE_GLSL_TEXTURE_SIZE
			update_texture_size_uniform(p->frag_texunits[i], tex);
#endif
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

	// Uploading vertex textures on relative texture units
	for (int i = 0; i < p->max_vert_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->vert_texunits[i]) {
#endif
			texture_unit *tex_unit = &texture_units[(int)p->vert_texunits[i]->sampler_index];
			uint8_t tex_type = p->vert_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[tex_unit->tex_id[tex_type]];
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			sampler *smp = samplers[(int)p->vert_texunits[i]->sampler_index];
			if (smp) {
				vglSetTexMinFilter(&tex->gxm_tex, smp->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, smp->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, smp->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, smp->u_mode);
				vglSetTexVMode(&tex->gxm_tex, smp->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, smp->use_mips ? tex->mip_count : 0);
				tex->overridden = GL_TRUE;
			} else if (tex->overridden) {
				vglSetTexMinFilter(&tex->gxm_tex, tex->min_filter);
				vglSetTexMipFilter(&tex->gxm_tex, tex->mip_filter);
				vglSetTexMagFilter(&tex->gxm_tex, tex->mag_filter);
				vglSetTexUMode(&tex->gxm_tex, tex->u_mode);
				vglSetTexVMode(&tex->gxm_tex, tex->v_mode);
				vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? tex->mip_count : 0);
				tex->overridden = GL_FALSE;
			}
			SceGxmTexture tmp_tex;
			backend_set_vertex_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	vertex_layout_cache_entry *layout_entry = vertex_layout_lookup_simple(p, VERTEX_LAYOUT_ELEMENTS);
	if (layout_entry) {
		if (!layout_entry->is_full_vbo && !top_idx) {
			if ((index_type & 1) == 0) {
				for (int i = 0; i < count; i++) {
					if (idx_buf[i] > top_idx) {
						top_idx = idx_buf[i];
					}
				}
			} else {
				uint32_t *_idx_buf = (uint32_t *)idx_buf;
				for (int i = 0; i < count; i++) {
					if (_idx_buf[i] > top_idx) {
						top_idx = _idx_buf[i];
					}
				}
			}
			top_idx += base_idx + 1;
		}
#ifndef INDICES_SPEEDHACK
		if (top_idx && top_idx < 0xFFFF) {
			index_type &= ~1;
		}
#endif
		if (layout_entry->variant == (uint8_t)index_type) {
#ifdef HAVE_PROFILING
			vgl_vcache_stats.layout_hits++;
#endif
			void *ptrs[VERTEX_ATTRIBS_NUM];
			vertex_layout_setup_ptrs(p, layout_entry->is_packed, 0, top_idx, top_idx, ptrs);
			p->vprog = layout_entry->vprog;
			backend_set_vertex_program(p->vprog);
			upload_uniforms();
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				if (cur_vao->vertex_attrib_state & (1 << attr_idx)) {
					if (layout_entry->is_packed) {
						backend_set_vertex_stream(i, ptrs[0]);
					} else {
						backend_set_vertex_stream(i, ptrs[i]);
					}
				} else {
					backend_set_vertex_stream(i, cur_vao->vertex_attrib_value[attr_idx]);
				}
			}
#ifdef HAVE_PROFILING
			shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
			shaders_draw_cnt++;
#endif
			return GL_TRUE;
		}
	}
#ifdef HAVE_PROFILING
	vgl_vcache_stats.layout_misses++;
#endif
#endif

	// Aligning attributes
	SceGxmVertexAttribute *attributes;
	SceGxmVertexStream *streams;
	align_attributes(attributes, streams);

	void *ptrs[VERTEX_ATTRIBS_NUM];
#ifndef DRAW_SPEEDHACK
	vbo *target_vbo = (vbo *)cur_vao->vertex_attrib_vbo[p->attr_map[0]];
	GLboolean is_full_vbo = GL_TRUE;
#ifdef STRICT_DRAW_COMPLIANCE
	GLboolean is_packed[VERTEX_ATTRIBS_NUM];
	GLboolean packed_compatible = cur_vao->vertex_attrib_state & (1 << p->attr_map[0]) ? GL_TRUE : GL_FALSE;
	// Doing a memset with packed_compatible as value makes GCC emit a memset call for some reason...
	if (packed_compatible) {
		__builtin_memset(is_packed, GL_TRUE, VERTEX_ATTRIBS_NUM);
	} else {
		__builtin_memset(is_packed, GL_FALSE, VERTEX_ATTRIBS_NUM);
	}
#else
	GLboolean is_packed = p->attr_num > 1 && (cur_vao->vertex_attrib_state & (1 << p->attr_map[0]));
#endif
	for (int i = 0; i < p->attr_num; i++) {
		uint8_t attr_idx = p->attr_map[i];
		if (!(cur_vao->vertex_attrib_state & (1 << attr_idx))) {
			continue;
		}
		vbo *attr_vbo = (vbo *)cur_vao->vertex_attrib_vbo[attr_idx];
		if (attr_vbo) {
#ifdef STRICT_DRAW_COMPLIANCE
			if (packed_compatible) {
				__builtin_memset(is_packed, GL_FALSE, VERTEX_ATTRIBS_NUM);
				packed_compatible = GL_FALSE;
			}
#else
			if (attr_vbo != target_vbo) {
				is_packed = GL_FALSE;
			}
#endif
		} else {
#ifdef STRICT_DRAW_COMPLIANCE
			if (packed_compatible && (!(cur_vao->vertex_attrib_offsets[p->attr_map[0]] + streams[0].stride > cur_vao->vertex_attrib_offsets[attr_idx] && cur_vao->vertex_attrib_offsets[attr_idx] >= cur_vao->vertex_attrib_offsets[p->attr_map[0]]))) {
				is_packed[i] = GL_FALSE;
			}
#else
			if (target_vbo) {
				is_packed = GL_FALSE;
			}
#endif
			is_full_vbo = GL_FALSE;
		}
#ifndef STRICT_DRAW_COMPLIANCE
		if (!is_packed && !is_full_vbo) {
			break;
		}
#endif
	}
#ifndef STRICT_DRAW_COMPLIANCE
	if (is_packed && (!(cur_vao->vertex_attrib_offsets[p->attr_map[0]] + streams[0].stride > cur_vao->vertex_attrib_offsets[p->attr_map[1]] && cur_vao->vertex_attrib_offsets[p->attr_map[1]] > cur_vao->vertex_attrib_offsets[p->attr_map[0]]))) {
		is_packed = GL_FALSE;
	}
#endif

	// Detecting highest index value
	if (!is_full_vbo && !top_idx) {
		if ((index_type & 1) == 0) {
			for (int i = 0; i < count; i++) {
				if (idx_buf[i] > top_idx) {
					top_idx = idx_buf[i];
				}
			}
		} else {
			uint32_t *_idx_buf = (uint32_t *)idx_buf;
			for (int i = 0; i < count; i++) {
				if (_idx_buf[i] > top_idx) {
					top_idx = _idx_buf[i];
				}
			}
		}
		top_idx += base_idx + 1;
	}

#ifdef STRICT_DRAW_COMPLIANCE
	// Gathering real attribute data pointers
	if (is_packed[0]) {
#ifdef SAFER_DRAW_SPEEDHACK
		if (top_idx * streams[0].stride > SAFE_DRAW_SIZE_THRESHOLD) {
			ptrs[0] = (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]];
		} else
#endif
		{
			ptrs[0] = gpu_alloc_mapped_temp(top_idx * streams[0].stride);
			vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]], top_idx * streams[0].stride);
		}
	}
	for (int i = 0; i < p->attr_num; i++) {
		uint8_t attr_idx = p->attr_map[i];
		attributes[i].regIndex = p->attr[attr_idx].regIndex;
		if (is_packed[i]) {
			handle_packed_attrib();
		} else {
			handle_unpacked_attrib(0, top_idx);
		}
	}
#else
	// Gathering real attribute data pointers
	if (is_packed) {
		if (target_vbo) {
			ptrs[0] = (void *)target_vbo->ptr;
			target_vbo->last_frame = vgl_framecount;
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				attributes[i].regIndex = p->attr[attr_idx].regIndex;
				handle_packed_vbo_attrib();
			}
		} else {
#ifdef SAFER_DRAW_SPEEDHACK
			if (top_idx * streams[0].stride > SAFE_DRAW_SIZE_THRESHOLD) {
				ptrs[0] = (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]];
			} else
#endif
			{
				ptrs[0] = gpu_alloc_mapped_temp(top_idx * streams[0].stride);
				vgl_fast_memcpy(ptrs[0], (void *)cur_vao->vertex_attrib_offsets[p->attr_map[0]], top_idx * streams[0].stride);
			}
			for (int i = 0; i < p->attr_num; i++) {
				uint8_t attr_idx = p->attr_map[i];
				attributes[i].regIndex = p->attr[attr_idx].regIndex;
				handle_packed_attrib();
			}
		}	
	} else {
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			attributes[i].regIndex = p->attr[attr_idx].regIndex;
			handle_unpacked_attrib(0, top_idx);
		}
	}
#endif
#else // DRAW_SPEEDHACK
	handle_speedhack_attrib();
#endif

#ifndef INDICES_SPEEDHACK
	// Check if highest index is small enough for 16 bit usage and if so, downgrade to 16 bit vertex sources for faster emitted code
	if (top_idx && top_idx < 0xFFFF) {
		index_type &= ~1;
	}

	if (index_type & 2) { // Instanced draw
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			streams[i].indexSource = (cur_vao->vertex_attrib_divisor & (1 << attr_idx)) ? index_type : (index_type & 1);
		}		
	} else {
		for (int i = 0; i < p->attr_num; i++) {
			streams[i].indexSource = index_type;
		}
	}
#endif

	// Uploading new vertex program
	patch_vertex_program(p->vshader->id, attributes, p->attr_num, streams, p->attr_num, &p->vprog);
#if defined(HAVE_VERTEX_LAYOUT_CACHE) && !defined(STRICT_DRAW_COMPLIANCE) && !defined(DRAW_SPEEDHACK)
	vertex_layout_cache_insert(p, VERTEX_LAYOUT_ELEMENTS, (uint8_t)index_type, is_packed, is_full_vbo, attributes, streams);
#endif
	backend_set_vertex_program(p->vprog);

	// Uploading both fragment and vertex uniforms data
	upload_uniforms();

	// Uploading vertex streams
	for (int i = 0; i < p->attr_num; i++) {
		uint8_t attr_idx = p->attr_map[i];
		GLboolean is_active = (cur_vao->vertex_attrib_state & (1 << attr_idx)) ? GL_TRUE : GL_FALSE;
		if (is_active) {
#ifdef DRAW_SPEEDHACK
			backend_set_vertex_stream(i, ptrs[i]);
#else
#ifdef STRICT_DRAW_COMPLIANCE
			backend_set_vertex_stream(i, is_packed[i] ? ptrs[0] : ptrs[i]);
#else
			backend_set_vertex_stream(i, is_packed ? ptrs[0] : ptrs[i]);
#endif
#endif
		} else {
			backend_set_vertex_stream(i, cur_vao->vertex_attrib_value[attr_idx]);
		}
		if (!p->has_unaligned_attrs) {
			attributes[i].regIndex = i;
			if (!is_active) {
				streams[i].stride = orig_stride[i];
				attributes[i].componentCount = orig_size[i];
				attributes[i].format = orig_fmt[i];
			}
		}
	}
#ifdef HAVE_PROFILING
	shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
	shaders_draw_cnt++;
#endif
	return GL_TRUE;
}

#ifdef ENABLE_LEGACY_PIPELINE
void _vglDrawObjects_CustomShadersIMPL() {
#ifdef HAVE_PROFILING
	uint32_t draw_start = sceKernelGetProcessTimeLow();
#endif
	program *p = &vgl_progs[cur_program - 1];

	// Check if a blend info rebuild is required
	setup_frag_program();

	// Setting up required vertex shader
	backend_set_vertex_program(p->vprog);

	// Uploading textures on relative texture units
	for (int i = 0; i < p->max_frag_texunit_idx; i++) {
#ifndef SAMPLERS_SPEEDHACK
		if (p->frag_texunits[i]) {
#endif
			texture *tex = &texture_slots[texture_units[i].tex_id[0]];
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			SceGxmTexture tmp_tex;
			backend_set_fragment_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
#ifdef HAVE_GLSL_TEXTURE_SIZE
			update_texture_size_uniform(p->frag_texunits[i], tex);
#endif
#ifndef SAMPLERS_SPEEDHACK
		}
#endif
	}

	// Uploading both fragment and vertex uniforms data
	upload_uniforms();

#ifdef HAVE_PROFILING
	shaders_draw_profiler_cnt += sceKernelGetProcessTimeLow() - draw_start;
	shaders_draw_cnt++;
#endif
}
#endif

static int layout_attributes(program *p, SceGxmVertexAttribute *attributes, int n, int stream, const vglVertexField *fields, int count) {
	for (int i = 0; i < count; i++) {
		const SceGxmProgramParameter *param = backend_program_find_parameter_by_name(p->vshader->prog, fields[i].name);
		if (!param) {
			continue; // The compiler has removed it
		}
		if (n == VERTEX_ATTRIBS_NUM) {
			return -1;
		}
		attributes[n].streamIndex = stream;
		attributes[n].offset = fields[i].offset;
		attributes[n].format = fields[i].format;
		attributes[n].componentCount = fields[i].components;
		attributes[n].regIndex = backend_param_resource_index(param);
		n++;
	}
	return n;
}

GLboolean vglProgramVertexLayoutInstanced(GLuint prog, const vglVertexField *fields, int count, GLsizei stride, const vglVertexField *instance_fields, int instance_fields_count, GLsizei instance_stride) {
	program *p = &vgl_progs[prog - 1];
	SceGxmVertexAttribute attributes[VERTEX_ATTRIBS_NUM];
	SceGxmVertexStream streams[2] = {
		{(unsigned short)stride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT},
		{(unsigned short)instance_stride, SCE_GXM_INDEX_SOURCE_INSTANCE_16BIT}};
	int n = layout_attributes(p, attributes, 0, 0, fields, count);
	if (n >= 0 && instance_fields_count) {
		n = layout_attributes(p, attributes, n, 1, instance_fields, instance_fields_count);
	}
	if (n < 0) {
		return GL_FALSE;
	}
	p->vprog = NULL;
	patch_vertex_program(p->vshader->id, attributes, n, streams, instance_fields_count ? 2 : 1, &p->vprog);
	return p->vprog != NULL;
}

GLboolean vglProgramVertexLayout(GLuint prog, const vglVertexField *fields, int count, GLsizei stride) {
	return vglProgramVertexLayoutInstanced(prog, fields, count, stride, NULL, 0, 0);
}

static float direct_viewport[6];

void vglDirectViewport(float x_center, float x_half, float y_center, float y_half, float z_center, float z_half) {
	THREAD_SAFE()

	direct_viewport[0] = x_center;
	direct_viewport[1] = x_half;
	direct_viewport[2] = y_center;
	direct_viewport[3] = y_half;
	direct_viewport[4] = z_center;
	direct_viewport[5] = z_half;
}

void vglDrawProgramDirectInstanced(GLuint prog, const void *vertices, const uint16_t *indices, GLsizei count, const void *instances, GLsizei instance_count, const void *vert_uniforms, GLsizei vert_size, const void *frag_uniforms, GLsizei frag_size) {
	THREAD_SAFE()

	count -= count % 3;
	if (count <= 0 || instance_count <= 0 || no_polygons_mode) {
		return;
	}
	scene_reset();
	program *p = &vgl_progs[prog - 1];
	setup_frag_program();
	backend_set_vertex_program(p->vprog);

	for (int i = 0; i < p->max_frag_texunit_idx; i++) {
		if (p->frag_texunits[i]) {
			uint8_t tex_type = p->frag_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : vgl_tex2d_override;
			texture *tex = &texture_slots[texture_units[(int)p->frag_texunits[i]->sampler_index].tex_id[tex_type]];
#ifdef HAVE_TEX_CACHE
			restore_tex_cache(tex);
#endif
#ifndef TEXTURES_SPEEDHACK
			tex->last_frame = vgl_framecount;
#endif
			SceGxmTexture tmp_tex;
			backend_set_fragment_texture(i, vglGetShaderTexture(&tex->gxm_tex, &tmp_tex));
		}
	}

	if (p->vshader->unif_buf_size) {
		void *buffer = vglReserveVertexUniformBuffer(p->vshader->unif_buf_size);
		vgl_fast_memcpy(buffer, vert_uniforms, vert_size < p->vshader->unif_buf_size ? vert_size : p->vshader->unif_buf_size);
	}
	if (p->fshader->unif_buf_size) {
		void *buffer = vglReserveFragmentUniformBuffer(p->fshader->unif_buf_size);
		vgl_fast_memcpy(buffer, frag_uniforms, frag_size < p->fshader->unif_buf_size ? frag_size : p->fshader->unif_buf_size);
	}
	dirty_shader_vert_unifs = dirty_shader_frag_unifs = GL_TRUE; // For the next ordinary draw

	backend_set_viewport(direct_viewport[0], direct_viewport[1], direct_viewport[2], direct_viewport[3], direct_viewport[4], direct_viewport[5]);
	backend_set_vertex_stream(0, vertices);
	if (instances) {
		backend_set_vertex_stream(1, instances);
		backend_draw_instanced(SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, count * instance_count, count);
	} else {
		backend_draw(SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, indices, count);
	}
	backend_set_viewport(x_port, x_scale, y_port, y_scale, z_port, z_scale); // The one of glViewport
}

void vglDrawProgramDirect(GLuint prog, const void *vertices, const uint16_t *indices, GLsizei count, const void *vert_uniforms, GLsizei vert_size, const void *frag_uniforms, GLsizei frag_size) {
	vglDrawProgramDirectInstanced(prog, vertices, indices, count, NULL, 1, vert_uniforms, vert_size, frag_uniforms, frag_size);
}
