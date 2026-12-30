/*
 * The parts of the PS Vita that the library needs in the tests: memory, sceGxm
 * without a GPU, and console output. Everything that is not here becomes a stub
 * that returns 0 (see run.py).
 */
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/appmgr.h>
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>

#include "test.h"

static int call(int number, const void *text) {
	register int r0 asm("r0") = (int)text;
	register int r7 asm("r7") = number;
	asm volatile("svc #0" : "+r"(r0) : "r"(r7) : "memory");
	return r0;
}
void test_print(const char *text) { call(1, text); }
void test_exit(int code) { for (;;) call(2, (void *)code); }

int sceClibPrintf(const char *format, ...) {
	static char line[2048];
	va_list args;
	va_start(args, format);
	int r = vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	test_print(line);
	return r;
}

/* Memory: every block has a head and a tail, so that overruns and double frees are found. */
#define LIVE 0x4C495645
#define DEAD 0x44454144
#define TAIL 0x5441494C
typedef struct { uint32_t state, size; void *start; uint32_t pad; } head;
static uint8_t arena[160 * 1024 * 1024] __attribute__((aligned(4096)));
static uint8_t *arena_end = arena;
int test_live_blocks = 0;

static void *take(size_t size, size_t align) {
	uint8_t *p = (uint8_t *)(((uintptr_t)arena_end + align - 1) & ~(align - 1));
	if (p + size > arena + sizeof(arena)) {
		test_fail("mock.c", 0, "the memory of the test is used up");
	}
	arena_end = p + size;
	return p;
}
void *memalign(size_t align, size_t size) {
	if (align < 16) align = 16;
	if (size > sizeof(arena) / 2) return NULL;
	uint8_t *p = take(sizeof(head) + align + size + 4, align);
	p = (uint8_t *)(((uintptr_t)p + sizeof(head) + align - 1) & ~(align - 1));
	head *h = (head *)p - 1;
	h->state = LIVE;
	h->size = size;
	uint32_t tail = TAIL;
	memcpy(p + size, &tail, 4);
	memset(p, 0xCD, size); /* new memory is never zero */
	test_live_blocks++;
	return p;
}
static head *check(void *p) {
	head *h = (head *)p - 1;
	uint32_t tail;
	if (h->state == DEAD) test_fail("mock.c", 0, "memory is freed twice or used after free");
	if (h->state != LIVE) test_fail("mock.c", 0, "free or realloc of something that malloc did not return");
	memcpy(&tail, (uint8_t *)p + h->size, 4);
	if (tail != TAIL) test_fail("mock.c", 0, "something wrote behind the end of a block");
	return h;
}
void *malloc(size_t size) { return memalign(16, size); }
void free(void *p) {
	if (!p) return;
	head *h = check(p);
	h->state = DEAD;
	memset(p, 0xDD, h->size); /* never reused: use after free reads 0xDD */
	test_live_blocks--;
}
void *calloc(size_t n, size_t size) { if (n * size > sizeof(arena) / 2) return NULL; return memset(malloc(n * size), 0, n * size); }
void *realloc(void *p, size_t size) {
	void *r = malloc(size);
	if (p && r) {
		size_t old = check(p)->size;
		memcpy(r, p, old < size ? old : size);
		free(p);
	}
	return r;
}
size_t malloc_usable_size(void *p) { return check(p)->size; }
void *_malloc_r(struct _reent *r, size_t size) { return malloc(size); }
void _free_r(struct _reent *r, void *p) { free(p); }
void *_calloc_r(struct _reent *r, size_t n, size_t size) { return calloc(n, size); }
void *_realloc_r(struct _reent *r, void *p, size_t size) { return realloc(p, size); }
void *_memalign_r(struct _reent *r, size_t align, size_t size) { return memalign(align, size); }

static struct { void *base; size_t size; } blocks[32];
SceUID sceKernelAllocMemBlock(const char *name, SceKernelMemBlockType type, SceSize size, SceKernelAllocMemBlockOpt *opt) {
	for (int i = 0; i < 32; i++) {
		if (!blocks[i].base) {
			blocks[i].base = take(size, 1024 * 1024);
			blocks[i].size = size;
			return i + 1;
		}
	}
	return -1;
}
int sceKernelGetMemBlockBase(SceUID id, void **base) {
	*base = blocks[id - 1].base;
	return 0;
}
int sceKernelGetMemBlockInfoByAddr(void *p, SceKernelMemBlockInfo *info) {
	info->mappedBase = arena;
	info->mappedSize = sizeof(arena);
	return 0;
}
int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo *info) {
	info->size_user = 32 << 20;
	info->size_cdram = 16 << 20;
	info->size_phycont = 8 << 20;
	return 0;
}
void *sceKernelGetTLSAddr(int key) {
	static uint32_t tls[256][4];
	return tls[key & 255];
}
int sceAppMgrGetBudgetInfo(SceAppMgrBudgetInfo *info) { return -1; } /* a game, not a system app */
int sceDisplayGetMaximumFrameBufResolution(int *w, int *h) { *w = 1920; *h = 1088; return 0; }

/* sceGxm */
int sceGxmVshInitialize(const SceGxmInitializeParams *p) { return 0; }
int sceGxmCreateContext(const SceGxmContextParams *p, SceGxmContext **c) { *c = p->hostMem; return 0; }
static SceGxmShaderPatcherParams own_memory; /* of the shader patcher that asks the library for it */
int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams *p, SceGxmShaderPatcher **out) {
	*out = (SceGxmShaderPatcher *)blocks;
	if (p->fragmentUsseAllocCallback) {
		own_memory = *p;
		*out = (SceGxmShaderPatcher *)&own_memory;
	}
	return 0;
}
volatile unsigned int *sceGxmGetNotificationRegion(void) { static unsigned int region[512]; return region; }

test_gxm_state test_gxm;
static void event(char c) {
	if (test_gxm.events < sizeof(test_gxm.log) - 1) test_gxm.log[test_gxm.events++] = c;
	test_gxm.log[test_gxm.events] = 0;
}
int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams *p, SceGxmRenderTarget **out) {
	uint32_t *t = take(16, 16);
	*t = LIVE;
	*out = (SceGxmRenderTarget *)t;
	test_gxm.render_targets++;
	test_gxm.scenes_per_frame = p->scenesPerFrame;
	return 0;
}
int sceGxmDestroyRenderTarget(SceGxmRenderTarget *t) {
	if (*(uint32_t *)t != LIVE) test_fail("mock.c", 0, "a render target is destroyed twice");
	*(uint32_t *)t = DEAD;
	test_gxm.render_targets--;
	return 0;
}
/* The GPU of the tests is done with a scene as soon as it ends */
int sceGxmBeginScene(SceGxmContext *c, unsigned int flags, const SceGxmRenderTarget *t, const SceGxmValidRegion *r, SceGxmSyncObject *v, SceGxmSyncObject *f, const SceGxmColorSurface *s, const SceGxmDepthStencilSurface *d) {
	event('B');
	test_gxm.depth_store = d && *(const uint32_t *)d & 4;
	test_gxm.depth_load = d && *(const uint32_t *)d & 2;
	return 0;
}
int sceGxmEndScene(SceGxmContext *c, const SceGxmNotification *v, const SceGxmNotification *f) {
	event('E');
	if (f) *f->address = f->value;
	return 0;
}
void sceGxmFinish(SceGxmContext *c) { event('F'); }
int sceGxmDisplayQueueAddEntry(SceGxmSyncObject *o, SceGxmSyncObject *n, const void *data) { event('S'); return 0; }
int sceGxmDisplayQueueFinish(void) { event('Q'); return 0; }
int sceGxmTransferFinish(void) { event('t'); return 0; }
int sceGxmTransferCopy(uint32_t w, uint32_t h, uint32_t key, uint32_t mask, SceGxmTransferColorKeyMode mode, SceGxmTransferFormat sf, SceGxmTransferType st, const void *s, uint32_t sx, uint32_t sy, int32_t ss, SceGxmTransferFormat df, SceGxmTransferType dt, void *d, uint32_t dx, uint32_t dy, int32_t ds, SceGxmSyncObject *o, uint32_t flags, const SceGxmNotification *n) {
	event('C');
	int size = sf == SCE_GXM_TRANSFER_FORMAT_RAW64 ? 8 : sf == SCE_GXM_TRANSFER_FORMAT_RAW128 ? 16 : 0;
	if (size && (((uintptr_t)s | (uintptr_t)d) & (size - 1))) return SCE_GXM_ERROR_INVALID_ALIGNMENT; /* as on the Vita */
	if (size && sf == df && st == SCE_GXM_TRANSFER_LINEAR && dt == SCE_GXM_TRANSFER_SWIZZLED) {
		uint32_t tile = w < h ? w : h;
		for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) {
			uint32_t to = (x / tile + y / tile) * tile * tile;
			for (uint32_t bit = 1; bit < tile; bit *= 2) to += (y & bit ? bit * bit : 0) + (x & bit ? 2 * bit * bit : 0);
			memcpy((char *)d + to * size, (const char *)s + y * ss + x * size, size);
		}
	}
	return 0;
}
int sceGxmTransferDownscale(SceGxmTransferFormat sf, const void *s, unsigned int sx, unsigned int sy, unsigned int sw, unsigned int sh, int ss, SceGxmTransferFormat df, void *d, unsigned int dx, unsigned int dy, int ds, SceGxmSyncObject *o, unsigned int flags, const SceGxmNotification *n) { event('D'); return 0; }
int sceGxmColorSurfaceInit(SceGxmColorSurface *s, SceGxmColorFormat f, SceGxmColorSurfaceType t, SceGxmColorSurfaceScaleMode m, SceGxmOutputRegisterSize r, unsigned int w, unsigned int h, unsigned int stride, void *data) { *(void **)s = data; return 0; }
void *sceGxmColorSurfaceGetData(const SceGxmColorSurface *s) { return *(void **)s; }
int sceGxmColorSurfaceSetData(SceGxmColorSurface *s, void *data) { *(void **)s = data; return 0; }
SceGxmTextureType sceGxmTextureGetType(const SceGxmTexture *t) { return SCE_GXM_TEXTURE_LINEAR; }
SceGxmColorFormat sceGxmColorSurfaceGetFormat(const SceGxmColorSurface *s) { return SCE_GXM_COLOR_FORMAT_A8B8G8R8; }
unsigned int sceGxmColorSurfaceGetStrideInPixels(const SceGxmColorSurface *s) { return 960; }

struct SceGxmRegisteredProgram { const SceGxmProgram *program; };
int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher *s, const SceGxmProgram *program, SceGxmShaderPatcherId *id) {
	if (*(const uint32_t *)program != 0x00505847) return SCE_GXM_ERROR_INVALID_VALUE;
	if (test_gxm.refuse && !--test_gxm.refuse) return SCE_GXM_ERROR_INVALID_VALUE;
	SceGxmRegisteredProgram *r = take(sizeof(*r), 16);
	r->program = program;
	*id = r;
	test_gxm.registered++;
	return 0;
}
const SceGxmProgram *sceGxmShaderPatcherGetProgramFromId(SceGxmShaderPatcherId id) { return id->program; }
int sceGxmShaderPatcherForceUnregisterProgram(SceGxmShaderPatcher *s, SceGxmShaderPatcherId id) { test_gxm.registered--; return 0; }
int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher *s, SceGxmShaderPatcherId id, const SceGxmVertexAttribute *a, unsigned int na, const SceGxmVertexStream *st, unsigned int ns, SceGxmVertexProgram **out) {
	*out = take(16, 16);
	return 0;
}
int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher *s, SceGxmShaderPatcherId id, SceGxmOutputRegisterFormat f, SceGxmMultisampleMode m, const SceGxmBlendInfo *b, const SceGxmProgram *v, SceGxmFragmentProgram **out) {
	*out = take(16, 16);
	*(void **)*out = NULL;
	if (s == (SceGxmShaderPatcher *)&own_memory) {
		unsigned int offset;
		uint64_t *code = own_memory.fragmentUsseAllocCallback(own_memory.userData, 7 * 8, &offset);
		if (!code) return SCE_GXM_ERROR_OUT_OF_MEMORY;
		memset(code, 0, 7 * 8);
		code[4] = f == SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4 ? 0x10a4478590041000ull : 0x9184f80190000000ull; /* as on the Vita */
		*(void **)*out = (void *)(test_gxm.code = code);
		test_gxm.blended++;
	}
	return 0;
}
int sceGxmShaderPatcherReleaseFragmentProgram(SceGxmShaderPatcher *s, SceGxmFragmentProgram *p) {
	if (s == (SceGxmShaderPatcher *)&own_memory) {
		if (!*(void **)p) test_fail("mock.c", 0, "a fragment program is released twice");
		own_memory.fragmentUsseFreeCallback(own_memory.userData, *(void **)p);
		*(void **)p = NULL;
		test_gxm.blended--;
	}
	return 0;
}
int sceGxmShaderPatcherCreateMaskUpdateFragmentProgram(SceGxmShaderPatcher *s, SceGxmFragmentProgram **out) { *out = take(16, 16); return 0; }
unsigned int sceGxmGetPrecomputedVertexStateSize(const SceGxmVertexProgram *p) { return 256; }
unsigned int sceGxmGetPrecomputedDrawSize(const SceGxmVertexProgram *p) { return 256; }
int sceGxmSetVertexDefaultUniformBuffer(SceGxmContext *c, const void *p) { test_gxm.vertex_uniforms = p; return 0; }
int sceGxmSetFragmentDefaultUniformBuffer(SceGxmContext *c, const void *p) { test_gxm.fragment_uniforms = p; return 0; }
int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *c, void **p) { *p = take(1024, 16); test_gxm.vertex_uniforms = *p; return 0; }
int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *c, void **p) { *p = take(1024, 16); test_gxm.fragment_uniforms = *p; return 0; }
int sceGxmSetVertexStream(SceGxmContext *c, unsigned int i, const void *p) { test_gxm.vertex_stream[i] = p; return 0; }
int sceGxmSetVertexUniformBuffer(SceGxmContext *c, unsigned int i, const void *p) { test_gxm.vertex_buffer[i] = p; return 0; }
int sceGxmSetFragmentUniformBuffer(SceGxmContext *c, unsigned int i, const void *p) { test_gxm.fragment_buffer[i] = p; return 0; }
int sceGxmDraw(SceGxmContext *c, SceGxmPrimitiveType p, SceGxmIndexFormat f, const void *i, unsigned int n) { test_gxm.draws++; test_gxm.indices = n; return 0; }
int sceGxmDrawInstanced(SceGxmContext *c, SceGxmPrimitiveType p, SceGxmIndexFormat f, const void *i, unsigned int n, unsigned int wrap) { test_gxm.draws++; test_gxm.indices = n; test_gxm.wrap = wrap; return 0; }

/* The parameter table of a GXP file */
typedef struct { int32_t name; uint16_t category : 4, type : 4, components : 4, container : 4; uint8_t semantic, semantic_index; uint32_t elements; int32_t resource; } parameter;
#define P(x) ((const parameter *)(x))
static const uint8_t *bytes(const SceGxmProgram *p) { return (const uint8_t *)p; }
static uint32_t word(const SceGxmProgram *p, int at) { return *(const uint32_t *)(bytes(p) + at); }
unsigned int sceGxmProgramGetParameterCount(const SceGxmProgram *p) { return word(p, 0x24); }
unsigned int sceGxmProgramGetDefaultUniformBufferSize(const SceGxmProgram *p) { return word(p, 0x64) * 4; }
const SceGxmProgramParameter *sceGxmProgramGetParameter(const SceGxmProgram *p, unsigned int i) {
	return (const SceGxmProgramParameter *)((const parameter *)(bytes(p) + 0x28 + word(p, 0x28)) + i);
}
const char *sceGxmProgramParameterGetName(const SceGxmProgramParameter *p) { return (const char *)p + P(p)->name; }
const SceGxmProgramParameter *sceGxmProgramFindParameterByName(const SceGxmProgram *p, const char *name) {
	for (unsigned int i = 0; i < sceGxmProgramGetParameterCount(p); i++) {
		const SceGxmProgramParameter *x = sceGxmProgramGetParameter(p, i);
		if (!strcmp(sceGxmProgramParameterGetName(x), name)) return x;
	}
	return NULL;
}
unsigned int sceGxmProgramParameterGetIndex(const SceGxmProgram *p, const SceGxmProgramParameter *x) { return P(x) - P(sceGxmProgramGetParameter(p, 0)); }
SceGxmParameterCategory sceGxmProgramParameterGetCategory(const SceGxmProgramParameter *p) { return P(p)->category; }
SceGxmParameterType sceGxmProgramParameterGetType(const SceGxmProgramParameter *p) { return P(p)->type; }
unsigned int sceGxmProgramParameterGetComponentCount(const SceGxmProgramParameter *p) { return P(p)->components; }
unsigned int sceGxmProgramParameterGetContainerIndex(const SceGxmProgramParameter *p) { return P(p)->container; }
unsigned int sceGxmProgramParameterGetArraySize(const SceGxmProgramParameter *p) { return P(p)->elements; }
unsigned int sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter *p) { return P(p)->resource; }
SceBool sceGxmProgramParameterIsSamplerCube(const SceGxmProgramParameter *p) { return P(p)->category == SCE_GXM_PARAMETER_CATEGORY_SAMPLER && (P(p)->semantic_index & 16); }

/* Start */
void test_fail(const char *file, int line, const char *what) {
	sceClibPrintf("FAILED %s:%d: %s\n", file, line, what);
	test_exit(1);
}
int sceClibMemcmp(const void *a, const void *b, SceSize size) { return memcmp(a, b, size); }
int sceClibVsnprintf(char *to, unsigned size, const char *format, va_list args) { return vsnprintf(to, size, format, args); }
int sceClibSnprintf(char *to, unsigned size, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int r = vsnprintf(to, size, format, args);
	va_end(args);
	return r;
}
extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
void test_start(const char *name) {
	for (void (**f)(void) = __init_array_start; f < __init_array_end; f++) (*f)();
	static const test_case *const all[] = {test_cases, memory_cases, diagnostic_cases, compressed_cases};
	for (int i = 0; i < sizeof(all) / sizeof(*all); i++) {
		for (const test_case *t = all[i]; t->name; t++) {
			if (!name) {
				sceClibPrintf("%s\n", t->name);
			} else if (!strcmp(t->name, name)) {
				t->run();
				test_exit(0);
			}
		}
	}
	test_exit(name ? 3 : 0);
}
