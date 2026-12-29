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
 * lifetime.c:
 * Frees memory, rendertargets and shaders when the GPU has finished with them
 */

#ifdef HAVE_PTHREAD
#define _GNU_SOURCE
#include <pthread.h>
#endif
#include "shared.h"

void *frame_purge_list[FRAME_PURGE_SLOTS][FRAME_PURGE_LIST_SIZE]; // Purge list for internal elements
void *frame_rt_purge_list[FRAME_PURGE_SLOTS][FRAME_PURGE_RENDERTARGETS_LIST_SIZE]; // Purge list for rendertargets
int frame_purge_idx = 0; // Index for currently populatable purge list
int frame_elem_purge_idx = 0; // Index for currently populatable purge list element
int frame_rt_purge_idx = 0; // Index for currently populatable purge list rendertarget
static int frame_purge_clean_idx; // Index for next purge list to free
typedef struct purge_chunk {
	struct purge_chunk *next;
	int num;
	void *elem[1022];
} purge_chunk;
static purge_chunk *purge_overflow[FRAME_PURGE_SLOTS][2]; // Elements and rendertargets that did not fit in the purge lists
SceUID gc_mutex[2];
static int gc_thread_priority = 0x10000100;
static int gc_thread_affinity = 0;
#ifdef HAVE_PTHREAD
static pthread_t gc_thread;
#else
static SceUID gc_thread;
#endif

void purge_list_overflow(void *x, GLboolean is_rt) {
	purge_chunk **list = &purge_overflow[frame_purge_idx][is_rt];
	if (!*list || (*list)->num == sizeof((*list)->elem) / sizeof(void *)) {
#ifdef DEBUG_GC
		vgl_log("%s:%d Garbage collector overflow. Consider increasing %s.\n", __FILE__, __LINE__, is_rt ? "FRAME_PURGE_RENDERTARGETS_LIST_SIZE" : "FRAME_PURGE_LIST_SIZE");
#endif
		purge_chunk *c = (purge_chunk *)vgl_malloc(sizeof(purge_chunk), VGL_MEM_EXTERNAL);
		if (!c) {
			vgl_log("%s:%d Out of memory: 0x%08X will never be freed.\n", __FILE__, __LINE__, x);
			return;
		}
		c->next = *list;
		c->num = 0;
		*list = c;
	}
	(*list)->elem[(*list)->num++] = x;
}

static void garbage_collect(int slot) {
	int i;
	for (i = 0; i < FRAME_PURGE_LIST_SIZE; i++) {
		if (!frame_purge_list[slot][i]) {
			break;
		}
		vgl_free(frame_purge_list[slot][i]);
	}
	vgl_memset(frame_purge_list[slot], 0, i * sizeof(void *));
	for (i = 0; i < FRAME_PURGE_RENDERTARGETS_LIST_SIZE; i++) {
		if (!frame_rt_purge_list[slot][i]) {
			break;
		}
		backend_destroy_render_target(frame_rt_purge_list[slot][i]);
	}
	vgl_memset(frame_rt_purge_list[slot], 0, i * sizeof (void *));
	for (int is_rt = 0; is_rt < 2; is_rt++) {
		while (purge_overflow[slot][is_rt]) {
			purge_chunk *c = purge_overflow[slot][is_rt];
			purge_overflow[slot][is_rt] = c->next;
			for (i = 0; i < c->num; i++) {
				if (is_rt) {
					backend_destroy_render_target(c->elem[i]);
				} else {
					vgl_free(c->elem[i]);
				}
			}
			vgl_free(c);
		}
	}
}

void drain_garbage_collector(void) {
#ifndef HAVE_SINGLE_THREADED_GC
	sceKernelWaitSema(gc_mutex[1], FRAME_PURGE_MAX_PENDING, NULL);
#endif
	for (int i = 0; i < FRAME_PURGE_SLOTS; i++) {
		garbage_collect(i);
	}

	frame_elem_purge_idx = 0;
	frame_rt_purge_idx = 0;
#ifndef HAVE_SINGLE_THREADED_GC
	sceKernelSignalSema(gc_mutex[1], FRAME_PURGE_MAX_PENDING);
#endif
}

// Garbage collector
#if defined(HAVE_PTHREAD) && !defined(HAVE_SINGLE_THREADED_GC)
void garbage_collector(void *arg) {
#else
int garbage_collector(unsigned int args, void *arg) {
#endif
#ifndef HAVE_SINGLE_THREADED_GC
	for (;;) {
		// Waiting for garbage collection request
		sceKernelWaitSema(gc_mutex[0], 1, NULL);
#endif
		// Purging all elements marked for deletion
		garbage_collect(frame_purge_clean_idx);
		frame_purge_clean_idx = (frame_purge_clean_idx + 1) % FRAME_PURGE_SLOTS;
#ifndef HAVE_SINGLE_THREADED_GC
		sceKernelSignalSema(gc_mutex[1], 1);
	}
#ifndef HAVE_PTHREAD
	return sceKernelExitDeleteThread(0);
#endif
#endif
}

void init_garbage_collector(void) {
	for (int i = 0; i < FRAME_PURGE_SLOTS; i++) {
		frame_purge_list[i][0] = NULL;
		frame_rt_purge_list[i][0] = NULL;
	}

	// The GPU may still be busy with as many frames as there are buffers waiting in the display queue
	frame_purge_clean_idx = FRAME_PURGE_SLOTS - FRAME_PURGE_FREQ + (gxm_display_buffer_count > FRAME_PURGE_FREQ ? 0 : 1);

#ifndef HAVE_SINGLE_THREADED_GC
	// Initializing garbage collector
	gc_mutex[0] = sceKernelCreateSema("vitaGL GC Sema Push", 0, 0, FRAME_PURGE_MAX_PENDING, NULL);
	gc_mutex[1] = sceKernelCreateSema("vitaGL GC Sema Pull", 0, FRAME_PURGE_MAX_PENDING, FRAME_PURGE_MAX_PENDING, NULL);
#ifdef HAVE_PTHREAD
	pthread_create(&gc_thread, NULL, garbage_collector, NULL);
	pthread_setaffinity_np(gc_thread, 4, &gc_thread_affinity);
#else
	gc_thread = sceKernelCreateThread("vitaGL Garbage Collector", &garbage_collector, gc_thread_priority, 0x10000, 0, gc_thread_affinity, NULL);
	sceKernelStartThread(gc_thread, 0, NULL);
#endif
#endif
}

// Shaders of deleted programs. sceGxmShaderPatcher is not thread safe, so they cannot go to the garbage collector
typedef struct retired_program {
	struct retired_program *next;
	SceGxmShaderPatcherId id;
	const SceGxmProgram *prog;
	uint32_t frame;
} retired_program;
static retired_program *retired_first = NULL, *retired_last = NULL;

static void free_program(SceGxmShaderPatcherId id, const SceGxmProgram *prog) {
	forget_constant_blend_programs(id, prog);
	vglVertexProgramCacheInvalidate(id);
	vgl_free((void *)prog);
}

void retire_program(SceGxmShaderPatcherId id, const SceGxmProgram *prog) {
	// The open scene may use the shader, and wait_for_gpu does not wait for that one
	retired_program *r = is_scene_open() ? (retired_program *)vglMalloc(sizeof(retired_program)) : NULL;
	if (!r) {
		wait_for_gpu();
		free_program(id, prog);
		return;
	}
	r->next = NULL;
	r->id = id;
	r->prog = prog;
	r->frame = vgl_framecount;
	if (retired_last) {
		retired_last->next = r;
	} else {
		retired_first = r;
	}
	retired_last = r;
}

static void free_retired_programs(void) {
	while (retired_first && vgl_framecount - retired_first->frame > FRAME_PURGE_FREQ) {
		retired_program *r = retired_first;
		retired_first = r->next;
		if (!retired_first) {
			retired_last = NULL;
		}
		free_program(r->id, r->prog);
		vgl_free(r);
	}
}

void garbage_collect_frame(void) {
	free_retired_programs();

	// Starting garbage collector job
#ifdef HAVE_SINGLE_THREADED_GC
	garbage_collector(0, NULL);
#else
	sceKernelWaitSema(gc_mutex[1], 1, NULL);
#endif
	frame_purge_idx = (frame_purge_idx + 1) % FRAME_PURGE_SLOTS;
	frame_elem_purge_idx = 0;
	frame_rt_purge_idx = 0;
#ifndef HAVE_SINGLE_THREADED_GC
	sceKernelSignalSema(gc_mutex[0], 1);
#endif
}

/*
 * ------------------------------
 * - IMPLEMENTATION STARTS HERE -
 * ------------------------------
 */

void vglSetupGarbageCollector(int priority, int affinity) {
	gc_thread_priority = priority;
	gc_thread_affinity = affinity;
}
