/* Parts of compressed textures: many small ones must leave the same memory as one upload */
#include <stdlib.h>
#include <string.h>
#include "vitaGL.h"
#include "test.h"
#include "test_shaders.h"

static void start(void) {
	vglInitWithCustomSizes(0x10000, 960, 544, 32 << 20, 16 << 20, 8 << 20, 0, SCE_GXM_MULTISAMPLE_NONE);
	ERROR(GL_NO_ERROR);
}
static unsigned seed = 1;
static unsigned chance(unsigned n) { return (seed = seed * 1103515245 + 12345) / 65536 % n; }
static int most(int a, int b) { return a > b ? a : b; }

typedef struct { GLenum format; int block_w, block_size; } kind;
static const kind dxt1 = {GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 8}, dxt5 = {GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 16},
	pvr2 = {GL_COMPRESSED_RGBA_PVRTC_2BPPV2_IMG, 8, 8}, pvr4 = {GL_COMPRESSED_RGBA_PVRTC_4BPPV2_IMG, 4, 8},
	etc1 = {GL_ETC1_RGB8_OES, 4, 8}, etc2 = {GL_COMPRESSED_RGBA8_ETC2_EAC, 4, 16},
	atc = {GL_ATC_RGB_AMD, 4, 8}, atc_alpha = {GL_ATC_RGBA_INTERPOLATED_ALPHA_AMD, 4, 16};

static GLuint new_texture(GLenum target) {
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(target, t);
	return t;
}
static int columns(const kind *k, int w) { return (w + k->block_w - 1) / k->block_w; }
static int bytes(const kind *k, int w, int h) { return columns(k, w) * ((h + 3) / 4) * k->block_size; }
static void whole(const kind *k, GLenum target, int level, int w, int h, const void *data) {
	glCompressedTexImage2D(target, level, k->format, w, h, 0, bytes(k, w, h), data);
	ERROR(GL_NO_ERROR);
}
/* Replaces everything with pieces of random size */
static void pieces(const kind *k, GLenum target, int level, int w, int h, const uint8_t *data) {
	int bw = columns(k, w), bh = (h + 3) / 4;
	for (int y = 0, ph; y < bh; y += ph) {
		ph = 1 + chance(bh - y);
		for (int x = 0, pw; x < bw; x += pw) {
			pw = 1 + chance(bw - x);
			uint8_t *part = malloc(pw * ph * k->block_size);
			for (int i = 0; i < ph; i++) memcpy(part + i * pw * k->block_size, data + ((y + i) * bw + x) * k->block_size, pw * k->block_size);
			int px = x * k->block_w, right = (x + pw) * k->block_w, bottom = (y + ph) * 4;
			glCompressedTexSubImage2D(target, level, px, y * 4, (right > w ? w : right) - px, (bottom > h ? h : bottom) - y * 4, k->format, pw * ph * k->block_size, part);
			ERROR(GL_NO_ERROR);
			free(part);
		}
	}
}
static uint8_t *random_data(int size) {
	uint8_t *p = malloc(size);
	for (int i = 0; i < size; i++) p[i] = chance(256);
	return p;
}

static void parts_like_whole(void) {
	start();
	static const kind *kinds[] = {&dxt1, &dxt5, &pvr2, &pvr4, &etc1, &etc2, &atc, &atc_alpha};
	static const int sizes[][2] = {{64, 64}, {64, 16}, {16, 128}, {8, 8}, {4, 32}, {256, 8}};
	for (int nicest = 0; nicest < 2; nicest++) {
		glHint(GL_TEXTURE_COMPRESSION_HINT, nicest ? GL_NICEST : GL_FASTEST);
		for (int i = 0; i < 8; i++) for (int s = 0; s < 6; s++) {
			const kind *k = kinds[i];
			int w = sizes[s][0], h = sizes[s][1], size = bytes(k, w, h);
			if (i >= 5 && w < 8) continue; /* rows of decompressed textures have undefined padding */
			uint8_t *a = random_data(size), *b = random_data(size);
			/* what the GPU reads: decompressed, or with 4 or 8 bits per texel */
			int used = i >= 5 && !nicest ? w * h * 4 : size;
			GLuint t[2] = {new_texture(GL_TEXTURE_2D)};
			whole(k, GL_TEXTURE_2D, 0, w, h, b);
			const void *one = vglGetTexDataPointer(GL_TEXTURE_2D);
			t[1] = new_texture(GL_TEXTURE_2D);
			whole(k, GL_TEXTURE_2D, 0, w, h, a);
			CHECK(memcmp(one, vglGetTexDataPointer(GL_TEXTURE_2D), used));
			pieces(k, GL_TEXTURE_2D, 0, w, h, b);
			CHECK(!memcmp(one, vglGetTexDataPointer(GL_TEXTURE_2D), used));
			glDeleteTextures(2, t);
			free(a), free(b);
		}
	}
}

/* Sizes that are no power of two, with levels. The padding is undefined, so each block has a number */
static void parts_with_levels(void) {
	start();
	static const kind *kinds[] = {&dxt1, &dxt5, &pvr2, &pvr4};
	static const int sizes[][2] = {{33, 65}, {65, 33}, {100, 40}, {24, 200}, {64, 64}, {5, 3}, {128, 4}, {33, 130}};
	for (int i = 0; i < 4; i++) for (int s = 0; s < 8; s++) {
		const kind *k = kinds[i];
		int w = sizes[s][0], h = sizes[s][1], levels = 1;
		while (most(w, h) >> levels) levels++;
		GLuint t[2];
		const uint32_t *memory[2];
		uint32_t numbers = 0, mark = 0xAB00 + i * 8 + s; /* memory of deleted textures comes back */
		int end = 0;
		for (int part = 0; part < 2; part++) {
			t[part] = new_texture(GL_TEXTURE_2D);
			numbers = 0;
			for (int pass = 0; pass <= part; pass++) for (int l = 0; l < levels; l++) {
				int lw = most(w >> l, 1), lh = most(h >> l, 1), size = bytes(k, lw, lh);
				uint32_t *data = calloc(1, size);
				if (pass == part) for (int b = 0; b < size; b += k->block_size) data[b / 4] = mark << 16 | ++numbers, data[b / 4 + 1] = l;
				if (!pass) whole(k, GL_TEXTURE_2D, l, lw, lh, data);
				else pieces(k, GL_TEXTURE_2D, l, lw, lh, (uint8_t *)data);
				free(data);
			}
			memory[part] = vglGetTexDataPointer(GL_TEXTURE_2D);
		}
		int pw = 1, ph = 1;
		while (pw < w) pw *= 2;
		while (ph < h) ph *= 2;
		for (int l = 0; l < levels; l++) end += bytes(k, most(pw >> l, 1), most(ph >> l, 1));
		uint32_t found = 0;
		for (int b = 0; b < end / 4; b += k->block_size / 4) {
			if (memory[0][b] >> 16 != mark) continue;
			EQUAL(memory[1][b], memory[0][b]);
			EQUAL(memory[1][b + 1], memory[0][b + 1]);
			found++;
		}
		EQUAL(found, numbers);
		glDeleteTextures(2, t);
	}
}

static void parts_of_cube(void) {
	start();
	uint8_t *a = random_data(32 * 32 * 6 / 2), *b = random_data(32 * 32 * 6 / 2);
	const uint8_t *memory[2];
	for (int part = 0; part < 2; part++) {
		new_texture(GL_TEXTURE_CUBE_MAP);
		for (int f = 0; f < 6; f++) whole(&dxt1, GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 32, 32, (part ? a : b) + f * 512);
		for (int f = 0; f < 6 * part; f++) pieces(&dxt1, GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, 32, 32, b + f * 512);
		memory[part] = vglGetTexDataPointer(GL_TEXTURE_CUBE_MAP);
	}
	CHECK(!memcmp(memory[0], memory[1], 6 * 512));
}

/* The GPU still draws with the old picture */
static void part_of_used_texture(void) {
	start();
	GLuint s[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)}, p = glCreateProgram();
	vglShaderGxpBinary(1, &s[0], basic_vert, sizeof(basic_vert));
	vglShaderGxpBinary(1, &s[1], basic_frag, sizeof(basic_frag));
	for (int i = 0; i < 2; i++) glAttachShader(p, s[i]);
	glBindAttribLocation(p, 0, "aPos");
	glBindAttribLocation(p, 1, "aUv");
	glLinkProgram(p);
	glUseProgram(p);
	static const float quad[4 * 6];
	for (int i = 0; i < 2; i++) glEnableVertexAttribArray(i), glVertexAttribPointer(i, i ? 2 : 4, GL_FLOAT, GL_FALSE, 24, quad + i * 4);
	uint8_t *a = random_data(512), *b = random_data(8), *copy = malloc(512);
	new_texture(GL_TEXTURE_2D);
	whole(&dxt1, GL_TEXTURE_2D, 0, 32, 32, a);
	uint8_t *before = vglGetTexDataPointer(GL_TEXTURE_2D);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 4, 4, dxt1.format, 8, a + 8);
	CHECK(vglGetTexDataPointer(GL_TEXTURE_2D) == before);
	memcpy(copy, before, 512);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 4, 0, 4, 4, dxt1.format, 8, b);
	ERROR(GL_NO_ERROR);
	uint8_t *after = vglGetTexDataPointer(GL_TEXTURE_2D);
	CHECK(after != before && !memcmp(before, copy, 512));
	CHECK(!memcmp(after + 16, b, 8)); /* x counts twice as much as y */
	memcpy(copy + 16, b, 8);
	CHECK(!memcmp(after, copy, 512));
}

static void part_errors(void) {
	start();
	static const uint8_t data[4096];
	GLenum f = dxt1.format;
	new_texture(GL_TEXTURE_2D);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_OPERATION); /* no image yet */
	whole(&dxt1, GL_TEXTURE_2D, 0, 30, 32, data);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 28, 0, 2, 4, f, 8, data); ERROR(GL_NO_ERROR);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 24, 0, 2, 4, f, 8, data); ERROR(GL_INVALID_OPERATION);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 2, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_OPERATION);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 2, 4, 4, f, 8, data); ERROR(GL_INVALID_OPERATION);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 28, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_VALUE);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, -4, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_VALUE);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, f, 16, data); ERROR(GL_INVALID_VALUE);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, -1, 0, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_VALUE);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 1, 0, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_OPERATION); /* no such level */
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, dxt5.format, 16, data); ERROR(GL_INVALID_OPERATION);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 4, 4, GL_RGBA, 8, data); ERROR(GL_INVALID_ENUM);
	glCompressedTexSubImage2D(GL_TEXTURE_CUBE_MAP, 0, 0, 0, 4, 4, f, 8, data); ERROR(GL_INVALID_ENUM);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, f, 0, data); ERROR(GL_NO_ERROR);
	GLenum pvr = GL_COMPRESSED_RGBA_PVRTC_4BPPV1_IMG; /* only whole levels */
	glCompressedTexImage2D(GL_TEXTURE_2D, 0, pvr, 32, 32, 0, 512, data); ERROR(GL_NO_ERROR);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 16, 16, pvr, 128, data); ERROR(GL_INVALID_OPERATION);
	glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 32, 32, pvr, 512, data); ERROR(GL_NO_ERROR);
}

#define T(x) {#x, x}
const test_case compressed_cases[] = {T(parts_like_whole), T(parts_with_levels), T(parts_of_cube), T(part_of_used_texture), T(part_errors), {0}};
