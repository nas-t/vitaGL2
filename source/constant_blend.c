/*
 * This file is part of vitaGL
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
 * constant_blend.c:
 * Blending with the color of glBlendColor
 *
 * sceGxm knows no such factor. But its blending is only one or two instructions behind the shader, which read the color of the
 * shader and the one in the framebuffer. So the shader is patched here with "one, one", and these instructions are replaced by
 * a jump to instructions of our own behind the program. That works with every shader, also a finished GXP, and with
 * multisampling, where sceGxm runs this part once for each sample.
 *
 * The color is part of the instructions, so each new color needs a new copy of the shader. All of this has a shader patcher of
 * its own, which exists as soon as an application blends with a constant for the first time.
 */

#include "shared.h"

#define USSE_POOL_SIZE (256 * 1024)
#define USSE_POOLS 8
#define KEPT_STATES 32 // That nobody uses at the moment
#define MAX_CODE 48 // Instructions behind a program
#define REGISTERS 8 // Temporary ones that these need

/*
 * Instructions. Bit 55 leaves out pixels outside of the triangle
 */
typedef struct {
	uint8_t bank; // See below
	uint8_t n;
} reg;
enum { TEMPORARY, OUTPUT, PRIMARY }; // The output is the color in the framebuffer
enum { OP_MUL = 0, OP_ADD = 1, OP_MIN = 5, OP_MAX = 6 };
#define XYZW 0x688 // Three bits for each lane
#define WWWW 0x6DB
#define XXXX 0

static uint64_t *code; // The next instruction

static void emit(uint32_t high, uint32_t low) {
	*code++ = (uint64_t)(high | 0x00800000) << 32 | low;
}

// Four numbers with 16 bits in two registers: d = a.lanes op b, only for the lanes in the mask
static void emit_vector(int op, reg d, int mask, reg a, int lanes, GLboolean negative, reg b) {
	emit(0x10004000 | (lanes >> 10) << 21 | (lanes >> 9 & 1) << 18 | mask << 7 | negative << 5 | (lanes >> 7 & 3) << 2 | d.bank,
		a.bank << 30 | b.bank << 28 | (d.n / 2) << 22 | (lanes & 127) << 15 | op << 12 | (a.n / 2) << 6 | b.n / 2);
}

// Four bytes from 0 to 255 become numbers from 0 to 1
static void emit_unpack(reg d, reg a) {
	emit(0x4001017C | d.bank, a.bank << 30 | 0x201D8000 | d.n << 21 | (a.n / 2) << 8 | (a.n & 1) << 7);
}

// And back, limited to this range
static void emit_pack(reg d, int mask, reg a) {
	emit(0x40200A00 | mask << 2 | d.bank, a.bank << 30 | a.bank << 28 | 0x1D8000 | d.n << 21 | (a.n / 2) << 8);
}

static void emit_constant(int n, uint32_t value) {
	const uint32_t zero = 0x40000000, self = n << 7;
	const int upper = value >> 16, lower = value & 0xFFFF;
#define IMMEDIATE(x) ((x) & 127) | ((x) >> 7 & 127) << 14 | 0x20000000 | n << 21
	emit(0x50030008 | (upper ? upper : lower) >> 14 << 4, zero | IMMEDIATE(upper ? upper : lower)); // or
	if (upper) {
		emit(0x60010000, self | IMMEDIATE(16)); // shl
		if (lower) {
			emit(0x50010008 | lower >> 14 << 4, self | IMMEDIATE(lower));
		}
	}
}

static uint16_t to_half(float x) { // From 0 to 1
	union { float f; uint32_t u; } v = {x};
	v.u += 0x1000; // Nearest number
	const int e = (int)(v.u >> 23) - 127 + 15;
	return e <= 0 ? 0 : e << 10 | (v.u >> 13 & 0x3FF);
}

/*
 * What a state of blending needs
 */
typedef struct {
	uint8_t func[2], src[2], dst[2]; // For color and alpha
	uint8_t color_mask;
	uint8_t unused;
	float color[4];
} blend_key;

typedef struct blend_program {
	struct blend_program *next;
	SceGxmShaderPatcherId id; // In the shader patcher of the library
	const SceGxmProgram *vertex;
	uint8_t format, msaa;
	SceGxmShaderPatcherId copy_id;
	void *copy;
	SceGxmFragmentProgram *program;
} blend_program;

typedef struct blend_state_entry {
	struct blend_state_entry *next;
	blend_key key;
	uint32_t raw; // Takes the place of a SceGxmBlendInfo. Never used again for another state
	uint32_t last_frame;
	blend_program *programs;
} blend_state_entry;

vector4f blend_color_value; // Color of glBlendColor
static blend_state_entry *states, *current;
static uint32_t next_serial;
static SceGxmShaderPatcher *patcher;

// Multiplies a color with a factor. Returns where the result is, the registers to and to + 1 are free for it
static reg build_product(int to, const uint8_t factor[2], const float *c, reg src, reg dst, reg color) {
	const reg f = {TEMPORARY, to};
	uint16_t base[4];
	GLboolean is_steady = GL_TRUE; // Does the factor not depend on the colors?
	for (int i = 0; i < 4; i++) {
		const float value[2] = {c[i], c[3]};
		switch (factor[i == 3]) {
		case SCE_GXM_BLEND_FACTOR_ONE:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:
		case SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE:
			base[i] = 0x3C00;
			break;
		case BLEND_FACTOR_CONSTANT_COLOR:
		case BLEND_FACTOR_CONSTANT_ALPHA:
			base[i] = to_half(value[factor[i == 3] == BLEND_FACTOR_CONSTANT_ALPHA]);
			break;
		case BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR:
		case BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA:
			base[i] = to_half(1.0f - value[factor[i == 3] == BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA]);
			break;
		default:
			base[i] = 0;
			break;
		}
		is_steady = is_steady && (factor[i == 3] < SCE_GXM_BLEND_FACTOR_SRC_COLOR || factor[i == 3] >= BLEND_FACTOR_CONSTANT_COLOR);
	}

	// The usual cases need fewer instructions
	if (is_steady && base[0] == base[1] && base[0] == base[2] && base[0] == base[3]) {
		if (base[0] == 0x3C00) {
			return color;
		}
		if (base[0]) {
			emit_constant(to, base[0]);
			emit_vector(OP_MUL, f, 15, f, XXXX, GL_FALSE, color);
			return f;
		}
	} else if (factor[0] == factor[1]) {
		switch (factor[0]) {
		case SCE_GXM_BLEND_FACTOR_SRC_COLOR:
			emit_vector(OP_MUL, f, 15, src, XYZW, GL_FALSE, color);
			return f;
		case SCE_GXM_BLEND_FACTOR_SRC_ALPHA:
			emit_vector(OP_MUL, f, 15, src, WWWW, GL_FALSE, color);
			return f;
		case SCE_GXM_BLEND_FACTOR_DST_COLOR:
			emit_vector(OP_MUL, f, 15, dst, XYZW, GL_FALSE, color);
			return f;
		case SCE_GXM_BLEND_FACTOR_DST_ALPHA:
			emit_vector(OP_MUL, f, 15, dst, WWWW, GL_FALSE, color);
			return f;
		default:
			break;
		}
	}

	emit_constant(to, base[0] | base[1] << 16);
	emit_constant(to + 1, base[2] | base[3] << 16);

	for (int part = 0; part < 2; part++) {
		const int mask = part ? 8 : 7;
		switch (factor[part]) {
		case SCE_GXM_BLEND_FACTOR_SRC_COLOR:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR:
			emit_vector(OP_ADD, f, mask, src, XYZW, factor[part] == SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, f);
			break;
		case SCE_GXM_BLEND_FACTOR_SRC_ALPHA:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA:
			emit_vector(OP_ADD, f, mask, src, WWWW, factor[part] == SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, f);
			break;
		case SCE_GXM_BLEND_FACTOR_DST_COLOR:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR:
			emit_vector(OP_ADD, f, mask, dst, XYZW, factor[part] == SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR, f);
			break;
		case SCE_GXM_BLEND_FACTOR_DST_ALPHA:
		case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA:
			emit_vector(OP_ADD, f, mask, dst, WWWW, factor[part] == SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, f);
			break;
		case SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE:
			if (!part) {
				emit_vector(OP_ADD, f, mask, dst, WWWW, GL_TRUE, f);
				emit_vector(OP_MIN, f, mask, src, WWWW, GL_FALSE, f);
			}
			break;
		default:
			break;
		}
	}
	emit_vector(OP_MUL, f, 15, color, XYZW, GL_FALSE, f);
	return f;
}

// Writes the instructions that blend. The color of the shader is in src, the registers from first on are free
static void build_code(const blend_key *k, GLboolean is_float, reg src, int first) {
	const reg out = {OUTPUT, 0};
	reg dst = out;
	if (!is_float) {
		const reg s = {TEMPORARY, first + 4}, d = {TEMPORARY, first + 6};
		emit_unpack(s, src);
		emit_unpack(d, out);
		src = s;
		dst = d;
	}
	const reg a = build_product(first, k->src, k->color, src, dst, src);
	const reg b = build_product(first + 2, k->dst, k->color, src, dst, dst);

	const int written = (k->color_mask >> 1 & 7) | (k->color_mask & 1) << 3; // sceGxm starts with alpha
	const reg work = {TEMPORARY, first};
	const reg result = is_float ? out : work;
	for (int part = 0; part < 2; part++) {
		const int mask = (part ? 8 : 7) & (is_float ? written : 15);
		if (!mask) {
			continue;
		}
		switch (k->func[part]) {
		case SCE_GXM_BLEND_FUNC_SUBTRACT:
			emit_vector(OP_ADD, result, mask, b, XYZW, GL_TRUE, a);
			break;
		case SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT:
			emit_vector(OP_ADD, result, mask, a, XYZW, GL_TRUE, b);
			break;
		case SCE_GXM_BLEND_FUNC_MIN:
			emit_vector(OP_MIN, result, mask, src, XYZW, GL_FALSE, dst);
			break;
		case SCE_GXM_BLEND_FUNC_MAX:
			emit_vector(OP_MAX, result, mask, src, XYZW, GL_FALSE, dst);
			break;
		default:
			emit_vector(OP_ADD, result, mask, a, XYZW, GL_FALSE, b);
			break;
		}
	}
	if (!is_float && written) {
		emit_pack(out, written, result);
	}
	emit(0xF8040140, 0); // End
}

/*
 * Memory for the programs. Blocks of a pool follow each other in the list
 */
typedef struct usse_block {
	struct usse_block *next;
	uint32_t offset, size;
	GLboolean used;
} usse_block;

static struct {
	uint8_t *base;
	unsigned int usse_offset;
	usse_block *blocks;
} pools[USSE_POOLS];
static uint8_t *last_program; // The latest allocation, and its size without our instructions
static uint32_t last_size;

static void *usse_alloc(void *arg, SceSize size, unsigned int *usse_offset) {
	last_size = VGL_ALIGN(size, 16);
	const uint32_t full = last_size + MAX_CODE * sizeof(uint64_t);
	for (int i = 0; i < USSE_POOLS; i++) {
		if (!pools[i].base) {
			usse_block *all = (usse_block *)vglMalloc(sizeof(usse_block));
			if (!all) {
				return NULL;
			}
			pools[i].base = (uint8_t *)gpu_fragment_usse_alloc_mapped(USSE_POOL_SIZE, &pools[i].usse_offset);
			if (!pools[i].base) {
				vgl_free(all);
				return NULL;
			}
			all->next = NULL;
			all->offset = 0;
			all->size = USSE_POOL_SIZE;
			all->used = GL_FALSE;
			pools[i].blocks = all;
		}
		for (usse_block *b = pools[i].blocks; b; b = b->next) {
			if (b->used || b->size < full) {
				continue;
			}
			usse_block *rest = b->size > full ? (usse_block *)vglMalloc(sizeof(usse_block)) : NULL;
			if (rest) {
				rest->next = b->next;
				rest->offset = b->offset + full;
				rest->size = b->size - full;
				rest->used = GL_FALSE;
				b->next = rest;
				b->size = full;
			}
			b->used = GL_TRUE;
			last_program = pools[i].base + b->offset;
			*usse_offset = pools[i].usse_offset + b->offset;
			return last_program;
		}
	}
	return NULL;
}

static void usse_free(void *arg, void *mem) {
	for (int i = 0; i < USSE_POOLS && pools[i].base; i++) {
		const uint32_t offset = (uint8_t *)mem - pools[i].base;
		if (offset >= USSE_POOL_SIZE) {
			continue;
		}
		for (usse_block *b = pools[i].blocks, *before = NULL; b; before = b, b = b->next) {
			if (b->offset != offset) {
				continue;
			}
			b->used = GL_FALSE;
			if (b->next && !b->next->used) {
				usse_block *rest = b->next;
				b->size += rest->size;
				b->next = rest->next;
				vgl_free(rest);
			}
			if (before && !before->used) {
				before->size += b->size;
				before->next = b->next;
				vgl_free(b);
			}
			return;
		}
	}
}

static void *no_usse_alloc(void *arg, SceSize size, unsigned int *usse_offset) {
	return NULL;
}

static void *buffer_alloc(void *arg, SceSize size) {
	return gpu_alloc_mapped_aligned_for_cpu(16, size);
}

static void *host_alloc(void *arg, SceSize size) {
	return vglMalloc(size);
}

static void host_free(void *arg, void *mem) {
	vgl_free(mem);
}

static GLboolean start_patcher(void) {
	SceGxmShaderPatcherParams params;
	vgl_memset(&params, 0, sizeof(params));
	params.hostAllocCallback = host_alloc;
	params.hostFreeCallback = host_free;
	params.bufferAllocCallback = buffer_alloc;
	params.bufferFreeCallback = host_free;
	params.vertexUsseAllocCallback = no_usse_alloc;
	params.vertexUsseFreeCallback = host_free;
	params.fragmentUsseAllocCallback = usse_alloc;
	params.fragmentUsseFreeCallback = usse_free;
	int r = sceGxmShaderPatcherCreate(&params, &patcher);
	if (r) {
		vgl_log("%s:%d Blending with a constant is not possible, there is no shader patcher (0x%08X).\n", __FILE__, __LINE__, r);
		patcher = NULL;
	}
	return patcher != NULL;
}

// Lets the program that was created last jump to our own instructions instead of blending with "one, one"
static GLboolean replace_blending(const blend_key *k, GLboolean is_float, int first) {
	uint64_t *start = (uint64_t *)last_program;
	for (int i = last_size / sizeof(uint64_t) - 1; i >= 0; i--) {
		const uint32_t high = start[i] >> 32, low = start[i];
		reg src = {low >> 30, 0};
		if (is_float) {
			if (high != 0x10A44785 || (low & 0x3FFFF03F) != 0x10041000) {
				continue;
			}
			src.n = (low >> 6 & 63) * 2;
		} else {
			if (high != 0x9184F801 || (low & 0x3FFFC07F) != 0x10000000) {
				continue;
			}
			src.n = low >> 7 & 127;
		}
		if (src.bank == TEMPORARY && src.n + 2 > first) {
			return GL_FALSE;
		}
		// The instruction that starts the last phase says how many registers that has. With multisampling sceGxm expects none
		for (int k = i - 1, is_last = GL_TRUE; k >= 0; k--) {
			if (start[k] >> 52 == 0xFA4) {
				if (!is_last) {
					start[k] = (start[k] & ~(0xFFull << 32)) | (uint64_t)(first + REGISTERS) << 32;
					break;
				}
				is_last = GL_FALSE;
			}
		}
		code = (uint64_t *)(last_program + last_size);
		start[i] = 0xF800004000000000ull | (uint32_t)(code - &start[i]);
		build_code(k, is_float, src, first);
		return GL_TRUE;
	}
	return GL_FALSE;
}

static void free_blend_program(blend_program *p) {
	if (p->program) {
		sceGxmShaderPatcherReleaseFragmentProgram(patcher, p->program);
	}
	if (p->copy_id) {
		sceGxmShaderPatcherForceUnregisterProgram(patcher, p->copy_id);
	}
	vgl_free(p->copy);
	vgl_free(p);
}

static void free_unused_states(int keep) {
	int kept = 0;
	for (blend_state_entry **at = &states; *at;) { // The latest ones come first
		blend_state_entry *s = *at;
		if (s == current || (s->programs && (kept++ < keep || gpu_may_use(s->last_frame)))) {
			at = &s->next;
			continue;
		}
		while (s->programs) {
			blend_program *p = s->programs;
			s->programs = p->next;
			free_blend_program(p);
		}
		*at = s->next;
		vgl_free(s);
	}
}

static GLboolean uses_constant(SceGxmBlendFunc func, SceGxmBlendFactor src, SceGxmBlendFactor dst) {
	return func != SCE_GXM_BLEND_FUNC_MIN && func != SCE_GXM_BLEND_FUNC_MAX && (src >= BLEND_FACTOR_CONSTANT_COLOR || dst >= BLEND_FACTOR_CONSTANT_COLOR);
}

GLboolean blend_needs_constant(void) {
	return uses_constant(blend_func_rgb, blend_sfactor_rgb, blend_dfactor_rgb) || uses_constant(blend_func_a, blend_sfactor_a, blend_dfactor_a);
}

void leave_constant_blend(void) {
	if (current) {
		current->last_frame = vgl_framecount;
		current = NULL;
	}
}

uint32_t enter_constant_blend(void) {
	blend_key key;
	vgl_memset(&key, 0, sizeof(key));
	key.func[0] = blend_func_rgb;
	key.func[1] = blend_func_a;
	key.src[0] = blend_sfactor_rgb;
	key.src[1] = blend_sfactor_a;
	key.dst[0] = blend_dfactor_rgb;
	key.dst[1] = blend_dfactor_a;
	key.color_mask = blend_color_mask;
#define IS_COLOR(x) ((x) == BLEND_FACTOR_CONSTANT_COLOR || (x) == BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR)
	if (IS_COLOR(blend_sfactor_rgb) || IS_COLOR(blend_dfactor_rgb)) { // Colors that look the same share their programs
		key.color[0] = blend_color_value.x;
		key.color[1] = blend_color_value.y;
		key.color[2] = blend_color_value.z;
	}
	if (uses_constant(blend_func_a, blend_sfactor_a, blend_dfactor_a) || blend_sfactor_rgb >= BLEND_FACTOR_CONSTANT_ALPHA || blend_dfactor_rgb >= BLEND_FACTOR_CONSTANT_ALPHA) {
		key.color[3] = blend_color_value.w;
	}
	leave_constant_blend();
	for (blend_state_entry **at = &states; *at; at = &(*at)->next) {
		if (!sceClibMemcmp(&(*at)->key, &key, sizeof(key))) {
			current = *at;
			*at = current->next;
			break;
		}
	}
	if (!current) {
		free_unused_states(KEPT_STATES);
		current = (blend_state_entry *)vglMalloc(sizeof(blend_state_entry));
		if (!current) {
			vgl_log("%s:%d Out of memory for blending with a constant.\n", __FILE__, __LINE__);
			return 0;
		}
		current->key = key;
		const uint32_t serial = next_serial++;
		current->raw = CONSTANT_BLEND_MARK | (serial & 0xFF) | (serial & 0xFFFF00) << 8;
		current->programs = NULL;
	}
	current->next = states;
	states = current;
	return current->raw;
}

GLboolean create_constant_blend_program(SceGxmShaderPatcherId id, SceGxmOutputRegisterFormat format, SceGxmMultisampleMode msaa, const SceGxmProgram *vertex, SceGxmFragmentProgram **program) {
	if (!current) {
		return GL_FALSE;
	}
	for (blend_program *p = current->programs; p; p = p->next) {
		if (p->id == id && p->vertex == vertex && p->format == format && p->msaa == msaa) {
			*program = p->program;
			return GL_TRUE;
		}
	}
	if (!patcher && !start_patcher()) {
		return GL_FALSE;
	}

	// A copy of the shader with room for more registers
	const uint8_t *gxp = (const uint8_t *)sceGxmShaderPatcherGetProgramFromId(id);
	const uint32_t size = *(const uint32_t *)(gxp + 0x08);
	const int registers = VGL_ALIGN(*(const uint16_t *)(gxp + 0x34), 2);
	// With multisampling the instructions run in a phase of their own, in which nothing is left in the registers of the shader.
	// All samples of a pixel are in work at the same time and share the registers that the shader asks for
	const int samples = msaa == SCE_GXM_MULTISAMPLE_4X ? 4 : msaa == SCE_GXM_MULTISAMPLE_2X ? 2 : 1;
	const int first = samples > 1 ? 0 : registers;
	const int needed = (first + REGISTERS) * samples;
	blend_program *p = (blend_program *)vglMalloc(sizeof(blend_program));
	if (!p) {
		return GL_FALSE;
	}
	p->copy_id = NULL;
	p->program = NULL;
	p->copy = vglMemalign(16, size);
	int r = -1;
	if (p->copy) {
		vgl_fast_memcpy(p->copy, gxp, size);
		*(uint16_t *)((uint8_t *)p->copy + 0x34) = needed > registers ? needed : registers;
		r = sceGxmShaderPatcherRegisterProgram(patcher, (const SceGxmProgram *)p->copy, &p->copy_id);
	}
	if (!r) {
		SceGxmBlendInfo info;
		vgl_memset(&info, 0, sizeof(info));
		info.colorMask = SCE_GXM_COLOR_MASK_ALL;
		info.colorFunc = info.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
		info.colorSrc = info.colorDst = info.alphaSrc = info.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
		r = sceGxmShaderPatcherCreateFragmentProgram(patcher, p->copy_id, format, msaa, &info, vertex, &p->program);
		if (r) { // Maybe there is no more memory
			free_unused_states(0);
			r = sceGxmShaderPatcherCreateFragmentProgram(patcher, p->copy_id, format, msaa, &info, vertex, &p->program);
		}
		if (r) {
			p->program = NULL;
		}
	}
	if (r || !replace_blending(&current->key, format == SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4, first)) {
		vgl_log("%s:%d Shader 0x%X cannot blend with a constant (0x%08X).\n", __FILE__, __LINE__, id, r);
		free_blend_program(p);
		return GL_FALSE;
	}
	p->id = id;
	p->vertex = vertex;
	p->format = format;
	p->msaa = msaa;
	p->next = current->programs;
	current->programs = p;
	*program = p->program;
	return GL_TRUE;
}

void forget_constant_blend_programs(SceGxmShaderPatcherId id, const SceGxmProgram *prog) {
	for (blend_state_entry *s = states; s; s = s->next) {
		for (blend_program **at = &s->programs; *at;) {
			blend_program *p = *at;
			if (p->id == id || p->vertex == prog) {
				*at = p->next;
				free_blend_program(p);
			} else {
				at = &p->next;
			}
		}
	}
}
