/*
 * This file is part of vitaGL
 * Copyright 2017, 2018, 2019, 2020 Rinnegatamante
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
 * lifetime.h:
 * When memory, rendertargets and shaders may be freed or overwritten. The rules are explained in docs/architecture.md
 */

#ifndef _LIFETIME_H_
#define _LIFETIME_H_

extern uint32_t vgl_framecount; // Current frame number since application started

// Can the GPU still work on something that was last used in the given frame?
static inline __attribute__((always_inline)) GLboolean gpu_may_use(uint32_t last_frame) {
	return last_frame != OBJ_NOT_USED && vgl_framecount - last_frame <= FRAME_PURGE_FREQ;
}

// Lists of what is freed when the GPU has finished a frame
extern void *frame_purge_list[FRAME_PURGE_SLOTS][FRAME_PURGE_LIST_SIZE]; // Purge list for internal elements
extern void *frame_rt_purge_list[FRAME_PURGE_SLOTS][FRAME_PURGE_RENDERTARGETS_LIST_SIZE]; // Purge list for rendertargets
extern int frame_purge_idx; // Index for currently populatable purge list
extern int frame_elem_purge_idx; // Index for currently populatable purge list element
extern int frame_rt_purge_idx; // Index for currently populatable purge list rendertarget

// Stores what does not fit in the list of the current frame anymore
void purge_list_overflow(void *x, GLboolean is_rt);

// Marks a pointer for deletion as soon as the GPU has finished the current frame
static inline __attribute__((always_inline)) void mark_as_dirty(void *x) {
	if (!x) { // Would end the list
		return;
	}
	if (frame_elem_purge_idx < FRAME_PURGE_LIST_SIZE) {
		frame_purge_list[frame_purge_idx][frame_elem_purge_idx++] = x;
	} else {
		purge_list_overflow(x, GL_FALSE);
	}
}

// The same for a rendertarget
static inline __attribute__((always_inline)) void purge_render_target(void *x) {
	if (!x) {
		return;
	}
	if (frame_rt_purge_idx < FRAME_PURGE_RENDERTARGETS_LIST_SIZE) {
		frame_rt_purge_list[frame_purge_idx][frame_rt_purge_idx++] = x;
	} else {
		purge_list_overflow(x, GL_TRUE);
	}
}

#ifdef HAVE_SHARED_RENDERTARGETS
typedef struct {
	SceGxmRenderTarget *rt;
	int w;
	int h;
	int ref_count;
	int max_refs;
#ifdef HAVE_ACCURATE_MSAA
	SceGxmMultisampleMode msaa_mode;
#endif
#ifdef RECYCLE_RENDERTARGETS
	uint32_t last_frame;
#endif
} render_target;
void __mark_rt_as_dirty(render_target *rt);
#define mark_rt_as_dirty(x) __mark_rt_as_dirty((render_target *)x)
#else
#define mark_rt_as_dirty(x) purge_render_target(x)
#endif

void init_garbage_collector(void);
void garbage_collect_frame(void); // Ends the lists of the current frame and frees those the GPU has finished
void drain_garbage_collector(void); // Frees everything at once. Only after wait_for_gpu without an open scene

// Frees a shader as soon as the GPU does not run it anymore
void retire_program(SceGxmShaderPatcherId id, const SceGxmProgram *prog);

// Waiting for the GPU, see gxm.c
GLboolean is_scene_open(void); // Is there a scene the GPU has not got yet?
void wait_for_gpu(void); // Waits for all scenes that have ended, not for the open one
void wait_for_transfers(void); // Waits for sceGxmTransfer operations

#endif
