/*
 * Tests for a real Vita: pictures, stress and speed.
 *
 * The same program is linked once with the original vitaGL and once with vitaGL2 (see run.py), so it uses only
 * functions that both have. Every scene consists of small cells. Where OpenGL ES 2.0 defines the result, the color in
 * the middle of the cell is checked here; the whole picture is written to a file for the comparison on the PC.
 */
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>

#define FOLDER "ux0:data/vgl2test"
__attribute__((used)) static const char padding[PADDING + 1] = "";  // See build.py
#define WIDTH 480
#define HEIGHT 272
#define CELL_W 40
#define CELL_H 34
#define COLUMNS (WIDTH / CELL_W)

typedef struct { float x, y, z, w; float c[4]; } vertex;
typedef struct { GLuint id; GLint mvp, image, tint; } prog;

static prog color, tex, depths, cube, uniforms, heavy, discarding;
static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
int _newlib_heap_size_user = 160 * 1024 * 1024; // The compiler for shaders needs up to 31 MB
static uint8_t pixels[WIDTH * HEIGHT * 4];
static int cell, checks, wrong;
static int samples; // Of multisampling: 0, 2 or 4
static struct { const char *name; int cell, r, g, b, tolerance; } expected[COLUMNS * 8];
static int expected_num;
static char only[256]; // Scenes to run, empty: everything
static unsigned seed = 1;

static unsigned chance(unsigned n) { return (seed = seed * 1103515245 + 12345) / 65536 % n; }

static void say(const char *format, ...) {
	char text[256];
	va_list a;
	va_start(a, format);
	int n = vsnprintf(text, sizeof(text), format, a);
	va_end(a);
	SceUID f = sceIoOpen(FOLDER "/log.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (f < 0) return;
	sceIoWrite(f, text, n < (int)sizeof(text) ? n : (int)sizeof(text) - 1);
	sceIoClose(f);
}

static void say_line(const char *line) { say("%s\n", line); }

static void *load(const char *name, int *size) {
	char path[128];
	snprintf(path, sizeof(path), "app0:shaders/%s", name);
	SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (f < 0) {
		say("ERROR: %s is missing\n", path);
		sceKernelExitProcess(1);
	}
	*size = sceIoLseek32(f, 0, SCE_SEEK_END);
	sceIoLseek32(f, 0, SCE_SEEK_SET);
	void *data = malloc(*size);
	sceIoRead(f, data, *size);
	sceIoClose(f);
	return data;
}

static GLuint link_program(const char *name) {
	GLuint p = glCreateProgram();
	for (int i = 0; i < 2; i++) {
		char file[64];
		int size;
		snprintf(file, sizeof(file), "%s.%s.gxp", name, i ? "frag" : "vert");
		void *data = load(file, &size);
		GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
		vglShaderGxpBinary(1, &s, data, size);
		free(data);
		glAttachShader(p, s);
		glDeleteShader(s);
	}
	glBindAttribLocation(p, 0, "position");
	glBindAttribLocation(p, 1, "color");
	glLinkProgram(p);
	return p;
}

static prog program(const char *name) {
	prog p = {link_program(name)};
	p.mvp = glGetUniformLocation(p.id, "mvp");
	p.image = glGetUniformLocation(p.id, "image");
	p.tint = glGetUniformLocation(p.id, "tint");
	glUseProgram(p.id);
	glUniformMatrix4fv(p.mvp, 1, GL_FALSE, identity);
	if (p.image != -1) glUniform1i(p.image, 0);
	return p;
}

/* ---- drawing ---- */

static void next_cell(void) {
	cell++;
	if (only[0]) say("cell %d, %u ms\n", cell, (unsigned)sceKernelGetProcessTimeLow() / 1000);
	glViewport(cell % COLUMNS * CELL_W + 2, cell / COLUMNS * CELL_H + 2, CELL_W - 4, CELL_H - 4);
}

// The color that the middle of the current cell must have
static void expect(const char *name, int r, int g, int b, int tolerance) {
	expected[expected_num].name = name;
	expected[expected_num].cell = cell;
	expected[expected_num].r = r;
	expected[expected_num].g = g;
	expected[expected_num].b = b;
	expected[expected_num++].tolerance = tolerance;
}

static void attributes(const vertex *v) {
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), v);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), v->c);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
}

static void rect(float x0, float y0, float x1, float y1, float z, float r, float g, float b, float a) {
	vertex v[4];
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? x1 : x0, i & 2 ? y1 : y0, z, 1, {r, g, b, a}};
	attributes(v);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void full(float r, float g, float b, float a) { rect(-1, -1, 1, 1, 0, r, g, b, a); }

// Texture coordinates from s0, t0 to s1, t1
static void textured(float s0, float t0, float s1, float t1) {
	vertex v[4];
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {i & 1 ? s1 : s0, i & 2 ? t1 : t0, 0, 1}};
	attributes(v);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void use_tex(void) {
	glUseProgram(tex.id);
	glUniform4f(tex.tint, 1, 1, 1, 1);
}

static GLuint texture(GLenum filter, GLenum wrap) {
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter == GL_NEAREST ? GL_NEAREST : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
	return t;
}

static void fill(uint8_t *p, int n, int r, int g, int b, int a) {
	for (int i = 0; i < n; i++, p += 4) p[0] = r, p[1] = g, p[2] = b, p[3] = a;
}

/* ---- scenes ---- */

static void scene_clear(void) {
	static const float c[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}};
	glEnable(GL_SCISSOR_TEST);
	for (int i = 0; i < 4; i++) {
		next_cell();
		glScissor(cell % COLUMNS * CELL_W + 4, 4, CELL_W - 8, CELL_H - 8);
		glClearColor(c[i][0], c[i][1], c[i][2], 1);
		glClear(GL_COLOR_BUFFER_BIT);
		expect("scissored clear", 255 * c[i][0], 255 * c[i][1], 255 * c[i][2], 2);
	}
	next_cell(); // The scissor rectangle also cuts draws
	glScissor(cell % COLUMNS * CELL_W + 4, 4, 10, CELL_H - 8);
	full(1, 1, 1, 1);
	expect("scissored draw", 0, 0, 0, 2);
	glDisable(GL_SCISSOR_TEST);
	next_cell();
	full(1, 0, 0, 1);
	glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_TRUE);
	full(0, 1, 1, 1);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	expect("color mask", 255, 255, 0, 2);
}

static void scene_primitives(void) {
	static const GLenum modes[] = {GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_LINE_LOOP, GL_TRIANGLES, GL_TRIANGLE_STRIP, GL_TRIANGLE_FAN};
	vertex v[6];
	static const float at[6][2] = {{-.7f, -.7f}, {.7f, -.7f}, {.7f, .7f}, {-.7f, .7f}, {-.9f, 0}, {-.7f, -.7f}};
	for (int i = 0; i < 6; i++) v[i] = (vertex){at[i][0], at[i][1], 0, 1, {i & 1, i >> 1 & 1, 1, 1}};
	for (int m = 0; m < 7; m++) {
		next_cell();
		attributes(v);
		glDrawArrays(modes[m], 0, 6);
	}
	next_cell();
	vertex p = {0, 0, 0, 1, {1, 0, 1, 1}};
	attributes(&p);
	glDrawArrays(GL_POINTS, 0, 1);
	expect("point", 255, 0, 255, 2);
	next_cell();
	vertex t[3] = {{-1, -1, 0, 1, {1, 0, 0, 1}}, {1, -1, 0, 1, {0, 1, 0, 1}}, {0, 1, 0, 1, {0, 0, 1, 1}}};
	attributes(t);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	expect("interpolation", 64, 64, 128, 12);
	next_cell(); // Perspective: w differs
	vertex w[4] = {{-1, -1, 0, 1, {1, 0, 0, 1}}, {4, -4, 0, 4, {0, 1, 0, 1}}, {-1, 1, 0, 1, {1, 0, 0, 1}}, {4, 4, 0, 4, {0, 1, 0, 1}}};
	attributes(w);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	expect("perspective", 204, 51, 0, 10);
}

static void scene_indices(void) {
	vertex v[8];
	for (int i = 0; i < 4; i++) {
		v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {1, 0, 0, 1}};
		v[i + 4] = v[i];
		v[i + 4].c[0] = 0, v[i + 4].c[1] = 1;
	}
	uint8_t i8[] = {4, 5, 6, 6, 5, 7};
	uint16_t i16[] = {0, 1, 2, 4, 5, 6, 6, 5, 7};
	uint32_t i32[] = {4, 5, 6, 6, 5, 7};
	next_cell(), attributes(v), glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_BYTE, i8), expect("8-bit indices", 0, 255, 0, 2);
	next_cell(), attributes(v), glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, i16 + 3), expect("16-bit indices", 0, 255, 0, 2);
	next_cell(), attributes(v), glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, i32), expect("32-bit indices", 0, 255, 0, 2);
	GLuint b[2];
	glGenBuffers(2, b);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[1]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(i16), i16, GL_STATIC_DRAW);
	next_cell(), attributes(v);
	glBindBuffer(GL_ARRAY_BUFFER, b[0]);
	glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), 0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)16);
	glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (void *)6);
	expect("index buffer with offset", 0, 255, 0, 2);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	next_cell(), attributes(v), glDrawArrays(GL_TRIANGLE_STRIP, 4, 4), expect("first vertex", 0, 255, 0, 2);
	glDeleteBuffers(2, b);
}

static void scene_attributes(void) {
	static const float corners[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
	static const uint8_t u8[16] = {255, 128, 0, 255, 255, 128, 0, 255, 255, 128, 0, 255, 255, 128, 0, 255};
	static const uint16_t u16[16] = {0, 32768, 65535, 65535, 0, 32768, 65535, 65535, 0, 32768, 65535, 65535, 0, 32768, 65535, 65535};
	static const int16_t s16[16] = {32767, 0, 16384, 32767, 32767, 0, 16384, 32767, 32767, 0, 16384, 32767, 32767, 0, 16384, 32767};
	static const int8_t s8[16] = {127, 64, 0, 127, 127, 64, 0, 127, 127, 64, 0, 127, 127, 64, 0, 127};
	static const int8_t raw[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
	next_cell(), glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, u8), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("normalized ubyte", 255, 128, 0, 2);
	next_cell(), glVertexAttribPointer(1, 4, GL_UNSIGNED_SHORT, GL_TRUE, 0, u16), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("normalized ushort", 0, 128, 255, 2);
	next_cell(), glVertexAttribPointer(1, 4, GL_SHORT, GL_TRUE, 0, s16), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("normalized short", 255, 0, 128, 2);
	next_cell(), glVertexAttribPointer(1, 4, GL_BYTE, GL_TRUE, 0, s8), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("normalized byte", 255, 128, 0, 3);
	next_cell(), glVertexAttribPointer(0, 2, GL_BYTE, GL_FALSE, 0, raw), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("byte positions", 255, 128, 0, 3);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
	next_cell(), glDisableVertexAttribArray(1), glVertexAttrib4f(1, 0, 1, 1, 1), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("constant attribute", 0, 255, 255, 2);
	static const float rgb[12] = {1, 0, 1, 1, 0, 1, 1, 0, 1, 1, 0, 1};
	glEnableVertexAttribArray(1);
	next_cell(), glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, rgb), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("three components", 255, 0, 255, 2);
}

static void scene_depth(void) {
	static const GLenum funcs[] = {GL_NEVER, GL_LESS, GL_EQUAL, GL_LEQUAL, GL_GREATER, GL_NOTEQUAL, GL_GEQUAL, GL_ALWAYS};
	static const uint8_t nearer[] = {0, 1, 0, 1, 0, 1, 0, 1}, same[] = {0, 0, 1, 1, 0, 0, 1, 1};
	glEnable(GL_DEPTH_TEST);
	for (int i = 0; i < 16; i++) { // The second rectangle is nearer, then at the same depth
		next_cell();
		glDepthFunc(GL_ALWAYS);
		rect(-1, -1, 1, 1, 0.5f, 1, 0, 0, 1);
		glDepthFunc(funcs[i & 7]);
		rect(-1, -1, 1, 1, i < 8 ? 0 : 0.5f, 0, 1, 0, 1);
		int passes = i < 8 ? nearer[i] : same[i - 8];
		expect(i < 8 ? "depth function, nearer" : "depth function, same", passes ? 0 : 255, passes ? 255 : 0, 0, 2);
	}
	next_cell();
	glDepthFunc(GL_LESS);
	glDepthMask(GL_FALSE);
	rect(-1, -1, 1, 1, -0.5f, 1, 0, 0, 1);
	glDepthMask(GL_TRUE);
	rect(-1, -1, 1, 1, 0, 0, 1, 0, 1);
	expect("depth mask", 0, 255, 0, 2);
	next_cell();
	rect(-1, -1, 1, 1, 0, 1, 0, 0, 1);
	glEnable(GL_POLYGON_OFFSET_FILL);
	glPolygonOffset(-1, -8);
	rect(-1, -1, 1, 1, 0, 0, 1, 0, 1);
	glDisable(GL_POLYGON_OFFSET_FILL);
	expect("polygon offset", 0, 255, 0, 2);
	next_cell();
	glDepthRangef(0.5f, 1);
	rect(-1, -1, 1, 1, -1, 1, 0, 0, 1);
	glDepthRangef(0, 0.5f);
	rect(-1, -1, 1, 1, 0.5f, 0, 1, 0, 1);
	glDepthRangef(0, 1);
	expect("depth range", 0, 255, 0, 2);
	next_cell();
	rect(-1, -1, 1, 1, -0.9f, 1, 0, 0, 1);
	glClear(GL_DEPTH_BUFFER_BIT);
	rect(-1, -1, 1, 1, 0.9f, 0, 1, 0, 1);
	expect("depth clear in the middle", 0, 255, 0, 2);
	glDisable(GL_DEPTH_TEST);
}

static void stencil_case(const char *name, GLenum op, int start, int result) {
	next_cell();
	glClearStencil(start);
	glClear(GL_STENCIL_BUFFER_BIT);
	glStencilFunc(GL_ALWAYS, 5, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, op);
	full(1, 0, 0, 1);
	glStencilFunc(GL_EQUAL, result, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	full(0, 1, 0, 1);
	expect(name, 0, 255, 0, 2);
}

static void scene_stencil(void) {
	glEnable(GL_STENCIL_TEST);
	stencil_case("stencil keep", GL_KEEP, 3, 3);
	stencil_case("stencil zero", GL_ZERO, 3, 0);
	stencil_case("stencil replace", GL_REPLACE, 3, 5);
	stencil_case("stencil incr", GL_INCR, 3, 4);
	stencil_case("stencil decr", GL_DECR, 3, 2);
	stencil_case("stencil incr at the top", GL_INCR, 255, 255);
	stencil_case("stencil decr at the bottom", GL_DECR, 0, 0);
	stencil_case("stencil incr wrap", GL_INCR_WRAP, 255, 0);
	stencil_case("stencil decr wrap", GL_DECR_WRAP, 0, 255);
	stencil_case("stencil invert", GL_INVERT, 0xF0, 0x0F);
	next_cell(); // Only the masked bits are written
	glClearStencil(0);
	glClear(GL_STENCIL_BUFFER_BIT);
	glStencilMask(0x0F);
	glStencilFunc(GL_ALWAYS, 0xFF, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
	full(1, 0, 0, 1);
	glStencilMask(0xFF);
	glStencilFunc(GL_EQUAL, 0x0F, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	full(0, 1, 0, 1);
	expect("stencil write mask", 0, 255, 0, 2);
	next_cell(); // ref < stencil: 1 < 2
	glClearStencil(2);
	glClear(GL_STENCIL_BUFFER_BIT);
	glStencilFunc(GL_LESS, 1, 0xFF);
	full(0, 1, 0, 1);
	expect("stencil less", 0, 255, 0, 2);
	glDisable(GL_STENCIL_TEST);
	glClearStencil(0);
}

static void scene_blend(void) {
	static const struct { const char *name; GLenum s, d, eq; int r, g, b; } c[] = {
		{"alpha", GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD, 143, 41, 51},
		{"add", GL_ONE, GL_ONE, GL_FUNC_ADD, 255, 102, 102},
		{"multiply", GL_DST_COLOR, GL_ZERO, GL_FUNC_ADD, 41, 0, 10},
		{"screen", GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_FUNC_ADD, 214, 102, 92},
		{"zero, one", GL_ZERO, GL_ONE, GL_FUNC_ADD, 51, 102, 51},
		{"destination alpha", GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_FUNC_ADD, 204, 0, 51},
		{"subtract", GL_ONE, GL_ONE, GL_FUNC_SUBTRACT, 153, 0, 0},
		{"reverse subtract", GL_ONE, GL_ONE, GL_FUNC_REVERSE_SUBTRACT, 0, 102, 0},
		{"one, one minus alpha", GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD, 224, 41, 71},
	};
	for (unsigned i = 0; i < sizeof(c) / sizeof(*c); i++) {
		next_cell();
		full(0.2f, 0.4f, 0.2f, 1);
		glEnable(GL_BLEND);
		glBlendFunc(c[i].s, c[i].d);
		glBlendEquation(c[i].eq);
		full(0.8f, 0, 0.2f, 0.6f);
		glDisable(GL_BLEND);
		expect(c[i].name, c[i].r, c[i].g, c[i].b, 3);
	}
	glBlendEquation(GL_FUNC_ADD);
	next_cell(); // Separate functions for color and alpha, alpha becomes visible with a second draw
	full(0, 0, 0, 1);
	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ZERO);
	full(1, 0, 0, 1);
	glBlendFunc(GL_ONE_MINUS_DST_ALPHA, GL_ZERO);
	full(0, 1, 0, 1);
	glDisable(GL_BLEND);
	expect("separate functions", 0, 255, 0, 2);
}

static void scene_cull(void) {
	static const GLenum faces[] = {GL_BACK, GL_FRONT, GL_FRONT_AND_BACK}, fronts[] = {GL_CCW, GL_CW};
	glEnable(GL_CULL_FACE);
	for (int i = 0; i < 6; i++) { // The strip is counter-clockwise
		next_cell();
		glCullFace(faces[i % 3]);
		glFrontFace(fronts[i / 3]);
		full(0, 1, 0, 1);
		int visible = i == 0 || i == 4;
		expect("culling", 0, visible ? 255 : 0, 0, 2);
	}
	glCullFace(GL_BACK);
	glFrontFace(GL_CCW);
	glDisable(GL_CULL_FACE);
}

static void scene_formats(void) {
	static const uint8_t rgba[4] = {255, 128, 0, 255}, rgb[4] = {0, 128, 255, 0}, la[2] = {200, 255};
	static const uint16_t p565 = 31 << 11 | 32 << 5, p4444 = 15 << 12 | 8 << 4 | 15, p5551 = 16 << 6 | 31 << 1 | 1;
	static const struct { const char *name; GLenum format, type; const void *data; int r, g, b; } c[] = {
		{"RGBA8", GL_RGBA, GL_UNSIGNED_BYTE, rgba, 255, 128, 0},
		{"RGB8", GL_RGB, GL_UNSIGNED_BYTE, rgb, 0, 128, 255},
		{"RGB565", GL_RGB, GL_UNSIGNED_SHORT_5_6_5, &p565, 255, 130, 0},
		{"RGBA4444", GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, &p4444, 255, 0, 136},
		{"RGBA5551", GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, &p5551, 0, 132, 255},
		{"LUMINANCE", GL_LUMINANCE, GL_UNSIGNED_BYTE, la, 200, 200, 200},
		{"LUMINANCE_ALPHA", GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, la, 200, 200, 200},
		{"ALPHA", GL_ALPHA, GL_UNSIGNED_BYTE, la, 0, 0, 0},
	};
	use_tex();
	GLuint t[9];
	for (int i = 0; i < 8; i++) {
		uint8_t data[8 * 8 * 4];
		int size = c[i].type != GL_UNSIGNED_BYTE ? 2 : c[i].format == GL_RGBA ? 4 : c[i].format == GL_RGB ? 3 : c[i].format == GL_LUMINANCE_ALPHA ? 2 : 1;
		for (int k = 0; k < 64; k++) memcpy(data + k * size, c[i].data, size);
		next_cell();
		t[i] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, c[i].format, 8, 8, 0, c[i].format, c[i].type, data);
		textured(0, 0, 1, 1);
		expect(c[i].name, c[i].r, c[i].g, c[i].b, 3);
	}
	next_cell(); // DXT1: all texels have the first color, green
	uint8_t dxt[8] = {0xE0, 0x07, 0, 0, 0, 0, 0, 0}, blocks[32];
	for (int i = 0; i < 4; i++) memcpy(blocks + i * 8, dxt, 8);
	t[8] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glCompressedTexImage2D(GL_TEXTURE_2D, 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, 8, 8, 0, 32, blocks);
	textured(0, 0, 1, 1);
	expect("DXT1", 0, 255, 0, 3);
	next_cell(); // Its alpha darkens a white cell
	glUseProgram(color.id), full(1, 1, 1, 1), use_tex();
	glBindTexture(GL_TEXTURE_2D, t[7]);
	glEnable(GL_BLEND), glBlendFunc(GL_ZERO, GL_SRC_ALPHA), textured(0, 0, 1, 1), glDisable(GL_BLEND);
	expect("alpha of ALPHA", 200, 200, 200, 3);
	glDeleteTextures(9, t);
}

static void scene_sampling(void) {
	uint8_t data[64 * 64 * 4];
	GLuint t[11];
	use_tex();
	static const GLenum wraps[] = {GL_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT};
	for (int i = 0; i < 3; i++) { // Left half red, right half green; the middle shows s = 1.25
		for (int k = 0; k < 64; k++) fill(data + k * 4, 1, k % 8 < 4 ? 255 : 0, k % 8 < 4 ? 0 : 255, 0, 255);
		next_cell();
		t[i] = texture(GL_NEAREST, wraps[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
		textured(0.25f, 0, 2.25f, 1);
		expect("wrap mode", i == 0 ? 255 : 0, i == 0 ? 0 : 255, 0, 2);
	}
	next_cell(); // Between a black and a white texel
	fill(data, 4, 0, 0, 0, 255);
	fill(data + 4, 1, 255, 255, 255, 255);
	fill(data + 12, 1, 255, 255, 255, 255);
	t[3] = texture(GL_LINEAR, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	textured(0, 0, 1, 1);
	expect("linear filter", 128, 128, 128, 12);
	next_cell(); // Every level has another color; 64 texels on 9 pixels: level 3
	t[4] = texture(GL_NEAREST_MIPMAP_NEAREST, GL_REPEAT);
	for (int level = 0, size = 64; size; level++, size /= 2) {
		fill(data, size * size, level == 3 ? 0 : 255, level == 3 ? 255 : 0, 0, 255);
		glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	}
	textured(0, 0, 4, 4);
	expect("own mipmap levels", 0, 255, 0, 2);
	next_cell(); // A fine pattern becomes gray
	for (int k = 0; k < 64 * 64; k++) fill(data + k * 4, 1, (k + k / 64) & 1 ? 255 : 0, (k + k / 64) & 1 ? 255 : 0, 0, 255);
	t[5] = texture(GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	glGenerateMipmap(GL_TEXTURE_2D);
	textured(0, 0, 4, 4);
	expect("glGenerateMipmap", 128, 128, 0, 12);
	next_cell(); // Size that is no power of two, the middle replaced
	fill(data, 23 * 13, 255, 0, 0, 255);
	t[6] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 23, 13, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	fill(data, 7 * 5, 0, 0, 255, 255);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 8, 4, 7, 5, GL_RGBA, GL_UNSIGNED_BYTE, data);
	textured(0, 0, 1, 1);
	expect("glTexSubImage2D", 0, 0, 255, 2);
	next_cell(); // Rows of 3 bytes per texel are padded to 4 bytes: 5 * 3 = 15 -> 16
	for (int y = 0; y < 5; y++) for (int x = 0; x < 16; x++) data[y * 16 + x] = x == 15 ? 255 : x % 3 == 1 ? 255 : 0;
	t[7] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 5, 5, 0, GL_RGB, GL_UNSIGNED_BYTE, data);
	textured(0, 0, 1, 1);
	expect("unpack alignment", 0, 255, 0, 2);
	next_cell(); // The same without padding
	for (int k = 0; k < 75; k++) data[k] = k % 3 == 1 ? 255 : 0;
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	t[8] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 5, 5, 0, GL_RGB, GL_UNSIGNED_BYTE, data);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	textured(0, 0, 1, 1);
	expect("unpack alignment 1", 0, 255, 0, 2);
	for (int k = 0; k < 2; k++) { // 64 x 16 texels: the levels 5 and 3
		next_cell();
		t[9 + k] = texture(GL_NEAREST_MIPMAP_NEAREST, GL_REPEAT);
		for (int level = 0, w = 64, h = 16; level < 7; level++, w = w > 1 ? w / 2 : 1, h = h > 1 ? h / 2 : 1) {
			fill(data, w * h, level == 5 - 2 * k ? 0 : 255, level == 5 - 2 * k ? 255 : 0, 0, 255);
			glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
		}
		textured(0, 0, k ? 4 : 18, k ? 4 : 18);
		expect("levels of a flat texture", 0, 255, 0, 2);
	}
	next_cell(); // Changing one level while the GPU still needs the old one
	fill(data, 8 * 2, 0, 0, 255, 255);
	glTexSubImage2D(GL_TEXTURE_2D, 3, 0, 0, 8, 2, GL_RGBA, GL_UNSIGNED_BYTE, data);
	textured(0, 0, 4, 4);
	expect("changed level", 0, 0, 255, 2);
	glDeleteTextures(11, t);
}

static void scene_cube(void) {
	static const uint8_t c[6][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}, {0, 255, 255}, {255, 0, 255}};
	uint8_t data[16 * 16 * 4];
	GLuint t;
	glUseProgram(cube.id);
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_CUBE_MAP, t);
	for (int i = 0; i < 6; i++) {
		fill(data, 256, c[i][0], c[i][1], c[i][2], 255);
		glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	}
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	for (int i = 0; i < 6; i++) {
		float d[3] = {0.1f, 0.1f, 0.1f};
		d[i / 2] = i & 1 ? -1 : 1;
		next_cell();
		full(d[0], d[1], d[2], 1);
		expect("cube map side", c[i][0], c[i][1], c[i][2], 2);
	}
	glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
	glDeleteTextures(1, &t);
}

static GLuint target(GLuint *t, int size, GLenum type) {
	GLuint f;
	*t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, type, NULL);
	glGenFramebuffers(1, &f);
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *t, 0);
	return f;
}

static void scene_framebuffer(void) {
	GLuint t[2], f[2], depth;
	f[0] = target(&t[0], 64, GL_UNSIGNED_BYTE);
	glGenRenderbuffers(1, &depth);
	glBindRenderbuffer(GL_RENDERBUFFER, depth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 64, 64);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) say("WRONG framebuffer: not complete\n"), wrong++;
	glViewport(0, 0, 64, 64);
	glClearColor(0, 0, 1, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glUseProgram(color.id);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	rect(-1, -1, 0, 0, 0, 0, 1, 0, 1); // Green in the lower left quarter, the red one is hidden
	rect(-1, -1, 0, 0, 0.5f, 1, 0, 0, 1);
	glDisable(GL_DEPTH_TEST);
	f[1] = target(&t[1], 32, GL_UNSIGNED_BYTE); // From one target into the other
	glViewport(0, 0, 32, 32);
	use_tex();
	glUniform4f(tex.tint, 1, 0.5f, 1, 1);
	glBindTexture(GL_TEXTURE_2D, t[0]);
	textured(0, 0, 1, 1);
	uint8_t p[4] = {0};
	glReadPixels(4, 4, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
	checks++;
	if (p[0] > 2 || abs(p[1] - 128) > 2 || p[2] > 2) say("WRONG glReadPixels of a framebuffer: %d %d %d\n", p[0], p[1], p[2]), wrong++;
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glUniform4f(tex.tint, 1, 1, 1, 1);
	next_cell(), glBindTexture(GL_TEXTURE_2D, t[0]), textured(0, 0, 0.5f, 0.5f), expect("lower left quarter", 0, 255, 0, 2);
	next_cell(), textured(0.5f, 0.5f, 1, 1), expect("upper right quarter", 0, 0, 255, 2);
	next_cell(), textured(0, 0.5f, 0.5f, 1), expect("upper left quarter", 0, 0, 255, 2);
	next_cell(), glBindTexture(GL_TEXTURE_2D, t[1]), textured(0, 0, 0.5f, 0.5f), expect("second target", 0, 128, 0, 3);
	next_cell(), textured(0, 0, 1, 1);
	glDeleteFramebuffers(2, f);
	glDeleteRenderbuffers(1, &depth);
	glDeleteTextures(2, t);
}

static void scene_half_float(void) {
	GLuint t[2], f;
	f = target(&t[0], 32, GL_HALF_FLOAT_OES);
	glViewport(0, 0, 32, 32);
	glUseProgram(color.id);
	full(4, -2, 0.5f, 1); // Cannot be stored in 8 bits
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	use_tex();
	glUniform4f(tex.tint, 0.125f, -0.25f, 1, 1);
	next_cell(), textured(0, 0, 1, 1), expect("half float target", 128, 128, 128, 3);
	static const uint16_t texel[4] = {0x4400, 0xC000, 0x3800, 0x3C00}; // 4, -2, 0.5, 1
	uint16_t data[8 * 8 * 4];
	for (int i = 0; i < 64; i++) memcpy(data + i * 4, texel, 8);
	t[1] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_HALF_FLOAT_OES, data);
	next_cell(), textured(0, 0, 1, 1), expect("half float texture", 128, 128, 128, 3);
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(2, t);
}

static void scene_uniforms(void) {
	static const float weights[3] = {0.5f, 0.25f, 1}, offsets[6] = {0.5f, 0, 0, 1, 0.25f, 0.25f};
	static const float turn[4] = {0, 1, 1, 0}, mix3[9] = {1, 0, 0, 0, 0, 1, 0, 1, 0};
	glUseProgram(uniforms.id); // p = (0.5, 0.5) -> (0.5, 0.5); (0.5, 0.5, 0.75) -> (0.5, 0.75, 0.5)
	glUniform1fv(glGetUniformLocation(uniforms.id, "weights"), 3, weights);
	glUniform2fv(glGetUniformLocation(uniforms.id, "offsets"), 3, offsets);
	glUniformMatrix2fv(glGetUniformLocation(uniforms.id, "turn"), 1, GL_FALSE, turn);
	glUniformMatrix3fv(glGetUniformLocation(uniforms.id, "mix3"), 1, GL_FALSE, mix3);
	glUniform1i(glGetUniformLocation(uniforms.id, "count"), 6);
	glUniform3f(uniforms.tint, 1, 1, 1);
	next_cell(), full(0, 0, 0, 1), expect("uniform arrays and matrices", 128, 191, 128, 3);
	glUniform3f(uniforms.tint, 1, 0, 0.5f);
	next_cell(), full(0, 0, 0, 1), expect("changed uniform", 128, 0, 64, 3);
	glUseProgram(color.id); // Every program keeps its values
	next_cell(), full(1, 1, 0, 1), expect("other program", 255, 255, 0, 2);
	glUseProgram(uniforms.id);
	next_cell(), full(0, 0, 0, 1), expect("back to the first program", 128, 0, 64, 3);
	glUseProgram(color.id);
	float m[16];
	memcpy(m, identity, sizeof(m));
	m[0] = 0.5f, m[12] = -0.75f; // Smaller and to the left: the middle stays black
	glUniformMatrix4fv(color.mvp, 1, GL_FALSE, m);
	next_cell(), full(1, 1, 1, 1), expect("matrix", 0, 0, 0, 2);
	glUniformMatrix4fv(color.mvp, 1, GL_FALSE, identity);
}

#ifdef GL_PROGRAM_PACKAGE_VGL
static GLuint load_package(const char *file, char *log, int log_size) {
	int size;
	GLint ok;
	void *data = load(file, &size);
	GLuint p = glCreateProgram();
	glBindAttribLocation(p, 0, "position");
	glBindAttribLocation(p, 1, "sample");
	glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, data, size);
	free(data);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	glGetProgramInfoLog(p, log_size, NULL, log);
	if (ok) return p;
	glDeleteProgram(p);
	return 0;
}

static void scene_package(void) {
	static const float turn[9] = {0, 1, 0, 1, 0, 0, 0, 0, 1}, same[4] = {1, 0, 0, 1}, swapped[4] = {0, 1, 1, 0};
	char text[256];
	GLuint t[2], f, p = load_package("names.vglp", text, sizeof(text));
	next_cell(), full(0, p != 0, 0, 1), expect("package loads", 0, 255, 0, 2);
	if (!p) {
		say("package: %s\n", text);
		return;
	}
	t[0] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	fill(pixels, 64, 255, 255, 255, 255);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	glUseProgram(p);
	glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
	glUniformMatrix3fv(glGetUniformLocation(p, "turn"), 1, GL_FALSE, turn);
	glUniformMatrix2fv(glGetUniformLocation(p, "small"), 1, GL_FALSE, same);
	glUniform2f(glGetUniformLocation(p, "window"), WIDTH, HEIGHT);
	glUniform3f(glGetUniformLocation(p, "lamps[1].color"), 0, 0, 1);
	glUniform1f(glGetUniformLocation(p, "lamps[1].power"), 0.5f);
	glUniform1i(glGetUniformLocation(p, "texture"), 0);
	next_cell(); // gl_FragCoord counts from the bottom left
	int x = (cell % COLUMNS * CELL_W + CELL_W / 2) * 255 / WIDTH, y = (cell / COLUMNS * CELL_H + CELL_H / 2) * 255 / HEIGHT;
	full(1, 1, 0.5f, 1), expect("gl_FragCoord in the window", x, y, 128, 3);
	next_cell(), full(0, 1, 0.5f, 1), expect("mat3 and attribute sample", x + CELL_W * 255 / WIDTH, 0, 128, 3);
	glUniformMatrix2fv(glGetUniformLocation(p, "small"), 1, GL_FALSE, swapped);
	next_cell(), full(1, 1, 0.5f, 1), expect("mat2 swaps x and y", y, x + 2 * CELL_W * 255 / WIDTH, 128, 3);
	// The same in a framebuffer, seen at a quarter of its height
	f = target(&t[1], 64, GL_UNSIGNED_BYTE);
	glViewport(0, 0, 64, 64);
	glBindTexture(GL_TEXTURE_2D, t[0]);
	glUniformMatrix2fv(glGetUniformLocation(p, "small"), 1, GL_FALSE, same);
	glUniform2f(glGetUniformLocation(p, "window"), 64, 64);
	full(1, 1, 0.5f, 1);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glBindTexture(GL_TEXTURE_2D, t[1]);
	use_tex();
	next_cell(), textured(0.75f, 0.25f, 0.75f, 0.25f), expect("gl_FragCoord in a framebuffer", 191, 64, 128, 5);
	glUseProgram(color.id);
	GLuint bad = load_package("broken.vglp", text, sizeof(text)); // The checksum is right, but sceGxm cannot use the shader
	next_cell(), full(0, !bad && strstr(text, "vertex"), 0, 1), expect("broken shader is refused", 0, 255, 0, 2);
	say("package: %s\n", text);
	if (bad) glDeleteProgram(bad);
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(2, t);
	glDeleteProgram(p);
}
#endif

#ifdef GL_PROGRAM_PACKAGE_VGL
// What the GPU still needs stays, and what the CPU reads is finished. The original vitaGL frees or reads some of it too early
static void scene_lifetime(void) {
	GLuint t, f, b, a[2], p[4];
	uint8_t c[4] = {0};
	f = target(&t, 64, GL_UNSIGNED_BYTE);
	glViewport(0, 0, 64, 64);
	for (int i = 0; i < 40; i++) full(1, 0, 0, 1); // Some work for the GPU
	full(0, 1, 0, 1);
	glGenerateMipmap(GL_TEXTURE_2D);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	use_tex();
	next_cell(), textured(0, 0, 8, 8), expect("mipmaps of a rendered texture", 0, 255, 0, 2);

	glUseProgram(color.id);
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glViewport(0, 0, 64, 64);
	for (int i = 0; i < 40; i++) full(1, 0, 0, 1);
	full(0, 0, 1, 1);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	next_cell(), full(1, 1, 1, 1);
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, c);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	full(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1), expect("glReadPixels after another scene", 0, 0, 255, 2);
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(1, &t);

	vertex v[4], *m;
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {1, 0, 0, 1}};
	glGenVertexArrays(2, a);
	glGenBuffers(1, &b);
	glBindBuffer(GL_ARRAY_BUFFER, b);
	glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
	for (int i = 0; i < 2; i++) {
		glBindVertexArray(a[i]);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), 0);
		glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)16);
	}
	next_cell(), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("before glMapBuffer", 255, 0, 0, 2);
	m = glMapBuffer(GL_ARRAY_BUFFER, GL_READ_ONLY);
	float red = m ? m[3].c[0] : 0;
	glUnmapBuffer(GL_ARRAY_BUFFER);
	m = glMapBuffer(GL_ARRAY_BUFFER, GL_WRITE_ONLY);
	for (int i = 0; m && i < 4; i++) m[i].c[1] = 1; // Red stays
	glUnmapBuffer(GL_ARRAY_BUFFER);
	next_cell(), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("after glMapBuffer", 255, 255, 0, 2);
	glDeleteBuffers(1, &b);
	glBindVertexArray(a[0]);
	next_cell(), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("deleted buffer in a vertex array", 255, 255, 0, 2);
	glBindVertexArray(0);
	glDeleteVertexArrays(2, a);
	next_cell(), full(red, 0, 1, 1), expect("reading a mapped buffer", 255, 0, 255, 2);

	uint8_t data[8 * 8 * 4]; // Other shaders take the place of deleted ones before the GPU has run them
	fill(data, 64, 0, 255, 255, 255);
	t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	for (int i = 0; i < 4; i++) {
		p[i] = link_program(i & 1 ? "tex" : "color");
		glUseProgram(p[i]);
		glUniformMatrix4fv(glGetUniformLocation(p[i], "mvp"), 1, GL_FALSE, identity);
		next_cell();
		if (i & 1) {
			glUniform1i(glGetUniformLocation(p[i], "image"), 0);
			glUniform4f(glGetUniformLocation(p[i], "tint"), 1, 1, 1, 1);
			textured(0, 0, 1, 1), expect("deleted texture program", 0, 255, 255, 2);
		} else {
			full(1, 0.5f, 0, 1), expect("deleted color program", 255, 128, 0, 2);
		}
		glUseProgram(color.id);
		glDeleteProgram(p[i]);
	}
	glDeleteTextures(1, &t);
}
#endif

#ifdef GL_PROGRAM_PACKAGE_VGL
static void direct_viewport(void) { // The current cell
	vglDirectViewport(cell % COLUMNS * CELL_W + CELL_W / 2, CELL_W / 2 - 2, HEIGHT - (cell / COLUMNS * CELL_H + CELL_H / 2), -(CELL_H / 2 - 2), 0.5f, 0.5f);
}

static void direct(prog *p, float x0, float x1, float z, float r, float g, float b, const float *tint) {
	vertex *v = vglAllocFromScratch(4 * sizeof(vertex));
	uint16_t *n = vglAllocFromScratch(6 * sizeof(uint16_t));
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? x1 : x0, i & 2 ? 1 : -1, z, 1, {r, g, b, 1}};
	for (int i = 0; i < 6; i++) n[i] = (uint8_t[]){0, 1, 2, 2, 1, 3}[i];
	vglDrawProgramDirect(p->id, v, n, 6, identity, sizeof(identity), tint, tint ? 16 : 0);
}

// vglDrawProgramDirect between ordinary draws
static void scene_direct(void) {
	static const vglVertexField fields[] = {{"position", SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, 0}, {"color", SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, 16}};
	static const float half[4] = {0.5f, 1, 1, 1};
	prog p = program("color"), q = program("tex");
	int ok = vglProgramVertexLayout(p.id, fields, 2, sizeof(vertex)) && vglProgramVertexLayout(q.id, fields, 2, sizeof(vertex));
	glUseProgram(color.id);
	next_cell(), full(0, ok, 0, 1), expect("vertex layouts", 0, 255, 0, 2);
	if (!ok) return;
	next_cell(), direct_viewport(), direct(&p, -1, 1, 0, 1, 0.5f, 0, NULL), expect("direct draw", 255, 128, 0, 2);
	next_cell(), full(0, 0, 1, 1), expect("ordinary draw behind it", 0, 0, 255, 2);
	next_cell(), direct_viewport(), full(1, 0, 0, 1);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	direct(&p, -1, 1, 0, 0, 1, 0, NULL), expect("blending", 255, 255, 0, 2);
	glDisable(GL_BLEND);
	next_cell(), direct_viewport(), direct(&p, -1, 1, 0, 0, 1, 1, NULL), expect("without blending again", 0, 255, 255, 2);
	glEnable(GL_DEPTH_TEST);
	next_cell(), direct_viewport(), rect(-1, -1, 1, 1, -0.5f, 0, 1, 0, 1), direct(&p, -1, 1, 0.5f, 1, 0, 0, NULL), expect("depth test", 0, 255, 0, 2);
	glDisable(GL_DEPTH_TEST);
	next_cell(), direct_viewport(), full(0, 1, 0, 1);
	glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_TRUE);
	direct(&p, -1, 1, 0, 1, 0, 1, NULL), expect("color mask", 255, 255, 255, 2);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	GLuint t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	uint8_t data[8 * 8 * 4];
	fill(data, 64, 255, 128, 255, 255);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	next_cell(), direct_viewport(), direct(&q, -1, 1, 0, 0, 0, 0, half), expect("texture and uniform", 128, 128, 255, 3);
	glDeleteTextures(1, &t);
	// Copies: each brings its color, so the last one wins
	static const vglVertexField copy_fields[] = {{"color", SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, 0}};
	ok = vglProgramVertexLayoutInstanced(p.id, fields, 1, sizeof(vertex), copy_fields, 1, 16);
	next_cell(), direct_viewport();
	if (ok) {
		vertex *v = vglAllocFromScratch(4 * sizeof(vertex));
		uint16_t *n = vglAllocFromScratch(6 * sizeof(uint16_t));
		float *colors = vglAllocFromScratch(3 * 16);
		for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {1, 1, 1, 1}};
		for (int i = 0; i < 6; i++) n[i] = (uint8_t[]){0, 1, 2, 2, 1, 3}[i];
		for (int i = 0; i < 12; i++) colors[i] = (float[]){0.5f, 0, 0, 1, 0, 0.5f, 0, 1, 0, 0, 1, 1}[i];
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE);
		vglDrawProgramDirectInstanced(p.id, v, n, 6, colors, 3, identity, sizeof(identity), NULL, 0);
		glDisable(GL_BLEND);
	}
	expect("three copies", 128, 128, 255, 3);
	glDeleteProgram(p.id);
	glDeleteProgram(q.id);
	glUseProgram(color.id);
}

// Which scenes of a framebuffer keep the depths of the one before
static void scene_depths(void) {
	GLuint t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE), f;
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glGenFramebuffers(1, &f);
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
	vglSetFramebufferScenesNum(f, 4);
	vglSetFramebufferStoreLoadMode(f, GL_TRUE, GL_TRUE); // Before the first draw
	glViewport(0, 0, 64, 64);
	glEnable(GL_DEPTH_TEST);
	uint8_t kept[4], lost[4];
	for (int i = 0; i < 2; i++) {
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		rect(-1, -1, 1, 1, -0.5f, 0, 1, 0, 1);
		if (i) vglSetNextStoreLoadMode(f, GL_TRUE, GL_FALSE);
		glFlush();
		rect(-1, -1, 1, 1, 0.5f, 1, 0, 0, 1); // Behind it
		glReadPixels(32, 32, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, i ? lost : kept);
	}
	glDisable(GL_DEPTH_TEST);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(1, &t);
	next_cell(), full(kept[0] / 255.0f, kept[1] / 255.0f, 0, 1), expect("depths of the last scene", 0, 255, 0, 2);
	next_cell(), full(lost[0] / 255.0f, lost[1] / 255.0f, 0, 1), expect("without them", 255, 0, 0, 2);
}

static int red_or_green(int size) { // 1 red, 2 green, 0 anything else
	uint8_t c[4] = {0};
	glReadPixels(size / 2, size / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, c);
	return c[0] > 250 && c[1] < 5 ? 1 : c[0] < 5 && c[1] > 250 ? 2 : 0;
}

// Needs the full resolution, so it comes last
static void check_display_buffer(void) {
	GLuint t, f, small, fs;
	fs = target(&small, 64, GL_UNSIGNED_BYTE);
	int refused = !vglUseDisplayBuffer(fs);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	vglSwapResolution(960, 544);
	vglSwapBuffers(GL_FALSE);
	t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 960, 544, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glGenFramebuffers(1, &f);
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
	glClearColor(1, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT); // Into the texture's own memory
	if (samples) { // The display buffer would need one surface with samples and one without
		int right = refused && !vglUseDisplayBuffer(f) && red_or_green(500) == 1 && glGetError() == GL_NO_ERROR;
		checks++, wrong += !right;
		say("display buffer: %s with multisampling\n", right ? "right" : "WRONG");
		return;
	}
	int own = red_or_green(500), shown = 1, back = 1;
	glClearColor(0, 1, 0, 1);
	for (int i = 0; i < 120; i++) {
		glBindFramebuffer(GL_FRAMEBUFFER, f);
		shown = vglUseDisplayBuffer(f) && shown;
		glClear(GL_COLOR_BUFFER_BIT);
		if (i % 40 == 0) shown = red_or_green(500) == 2 && shown;
		vglSwapBuffers(GL_FALSE);
		if (i % 40 == 0) back = red_or_green(500) == 1 && back;
	}
	vglUseDisplayBuffer(f);
	glClear(GL_COLOR_BUFFER_BIT);
	glDeleteTextures(1, &t); // While it lies in the display buffer
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(1, &small);
	glDeleteFramebuffers(1, &fs);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	for (int i = 0; i < 10; i++) vglSwapBuffers(GL_FALSE);
	int right = refused && own == 1 && shown && back && glGetError() == GL_NO_ERROR;
	checks++, wrong += !right;
	say("display buffer: %s (refused %d, own %d, shown %d, back %d)\n", right ? "right" : "WRONG", refused, own, shown, back);
}
#endif

// Changes between two draws of one frame must not reach the first draw
// One block of 4 x 4 texels in one color: 0 red, 1 green, 2 blue, 3 yellow. Returns its size
static int solid_block(GLenum format, int c, uint8_t *p) {
	int r = c == 0 || c == 3, g = c == 1 || c == 3, b = c == 2, size = 8;
	memset(p, 0, 16);
	if (format == GL_COMPRESSED_RGBA_S3TC_DXT5_EXT) p[0] = p[1] = 255, p += 8, size = 16;
	if (format == GL_COMPRESSED_RGBA8_ETC2_EAC) p[0] = 255, p[1] = 13, p += 8, size = 16; // Factor 0
	if (format == GL_ETC1_RGB8_OES || format == GL_COMPRESSED_RGBA8_ETC2_EAC) {
		p[0] = r * 248, p[1] = g * 248, p[2] = b * 248, p[3] = 2;
	} else {
		uint16_t c565 = r * 31 << 11 | g * 63 << 5 | b * 31, c555 = r * 31 << 10 | g * 31 << 5 | b * 31;
		memcpy(p, format == GL_ATC_RGB_AMD ? &c555 : &c565, 2);
		memcpy(p + 2, &c565, 2);
	}
	return size;
}

static void solid_level(GLenum format, int level, int w, int h, int c, int special, int special_c) {
	static uint8_t data[32 * 1024];
	int n = ((w + 3) / 4) * ((h + 3) / 4), size = 0;
	for (int i = 0; i < n; i++) size += solid_block(format, i == special ? special_c : c, data + size);
	glCompressedTexImage2D(GL_TEXTURE_2D, level, format, w, h, 0, size, data);
}

static void scene_compressed(void) {
	const float w = CELL_W - 4, h = CELL_H - 4;
	use_tex();
	GLuint t[16];
	int n = 0;

	// Levels of 8 x 8 texels down to 1 x 1, each in its own color
	t[n++] = texture(GL_NEAREST_MIPMAP_NEAREST, GL_REPEAT);
	for (int l = 0; l < 4; l++) solid_level(GL_COMPRESSED_RGB_S3TC_DXT1_EXT, l, 8 >> l, 8 >> l, l, -1, 0);
	for (int l = 0; l < 4; l++) {
		static const uint8_t c[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}};
		next_cell();
		textured(0, 0, (1 << l) * w / 8, (1 << l) * h / 8);
		expect("small DXT1 levels", c[l][0], c[l][1], c[l][2], 3);
	}

	// 33 x 130 texels: the block at 1, 9 of level 1 (16 x 65) is red
	t[n++] = texture(GL_NEAREST_MIPMAP_NEAREST, GL_CLAMP_TO_EDGE);
	for (int l = 0; l < 8; l++) solid_level(GL_COMPRESSED_RGB_S3TC_DXT1_EXT, l, 33 >> l ? 33 >> l : 1, 130 >> l, 2, l == 1 ? 9 * 4 + 1 : -1, 0);
	next_cell();
	const float s = 6.f / 16, r = 38.f / 65, ds = w / 33, dr = h / 130;
	textured(s - ds, r - dr, s + ds, r + dr);
	expect("level 1 of 33 x 130", 255, 0, 0, 3);

#ifdef GL_PROGRAM_PACKAGE_VGL
	// A green texture is drawn, then two blocks become red and blue
	static const struct { const char *name; GLenum format, hint; } c[] = {
		{"part of DXT1", GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_FASTEST}, {"part of DXT5", GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_FASTEST},
		{"part of ETC1", GL_ETC1_RGB8_OES, GL_FASTEST}, {"part of ETC2", GL_COMPRESSED_RGBA8_ETC2_EAC, GL_FASTEST},
		{"part of ETC2 as DXT5", GL_COMPRESSED_RGBA8_ETC2_EAC, GL_NICEST}, {"part of ATC", GL_ATC_RGB_AMD, GL_FASTEST}};
	for (int i = 0; i < 6; i++) {
		uint8_t data[32];
		int size = solid_block(c[i].format, 0, data);
		size += solid_block(c[i].format, 2, data + size);
		glHint(GL_TEXTURE_COMPRESSION_HINT, c[i].hint);
		t[n++] = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
		solid_level(c[i].format, 0, 64, 16, 1, -1, 0);
		next_cell();
		textured(0, 0, 1, 1);
		expect(c[i].name, 0, 255, 0, 10); // The GPU draws this later, but with the old blocks
		glCompressedTexSubImage2D(GL_TEXTURE_2D, 0, 36, 8, 8, 4, c[i].format, size, data);
		for (int k = 0; k < 2; k++) {
			next_cell();
			float x = (38 + 4 * k) / 64.f, y = 10 / 16.f;
			textured(x - 4 / 64.f, y - 4 / 16.f, x + 4 / 64.f, y + 4 / 16.f);
			expect(c[i].name, k ? 0 : 255, 0, k ? 255 : 0, 10);
		}
	}
	glHint(GL_TEXTURE_COMPRESSION_HINT, GL_FASTEST);
#endif
	glDeleteTextures(n, t);
}

static void scene_updates(void) {
	GLuint b, t;
	vertex v[4];
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {1, 0, 0, 1}};
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glGenBuffers(1, &b);
	glBindBuffer(GL_ARRAY_BUFFER, b);
	glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), 0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)16);
	next_cell(), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("before glBufferSubData", 255, 0, 0, 2);
	for (int i = 0; i < 4; i++) v[i].c[0] = 0, v[i].c[1] = 1;
	glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(v), v);
	next_cell(), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("after glBufferSubData", 0, 255, 0, 2);
	for (int i = 0; i < 4; i++) v[i].c[1] = 0, v[i].c[2] = 1;
	glBufferData(GL_ARRAY_BUFFER, sizeof(v), v, GL_DYNAMIC_DRAW);
	next_cell(), glDrawArrays(GL_TRIANGLE_STRIP, 0, 4), expect("after glBufferData", 0, 0, 255, 2);
	glDeleteBuffers(1, &b); // The GPU has not drawn yet

	uint8_t data[8 * 8 * 4];
	use_tex();
	fill(data, 64, 255, 0, 0, 255);
	t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	next_cell(), textured(0, 0, 1, 1), expect("before glTexSubImage2D", 255, 0, 0, 2);
	fill(data, 64, 0, 255, 0, 255);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 8, 8, GL_RGBA, GL_UNSIGNED_BYTE, data);
	next_cell(), textured(0, 0, 1, 1), expect("after glTexSubImage2D", 0, 255, 0, 2);
	fill(data, 64, 0, 0, 255, 255);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	next_cell(), textured(0, 0, 1, 1), expect("after glTexImage2D", 0, 0, 255, 2);
	glDeleteTextures(1, &t);
}

static void scene_copy(void) {
	next_cell();
	full(0, 1, 1, 1);
	expect("source of the copy", 0, 255, 255, 2);
	GLuint t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 16, 16, 0);
	use_tex();
	next_cell(), textured(0, 0, 1, 1), expect("glCopyTexImage2D", 0, 255, 255, 2);
	uint8_t data[16 * 16 * 4];
	fill(data, 256, 255, 0, 0, 255);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 4, 4, 12, 12, 8, 8);
	next_cell(), textured(0, 0, 1, 1), expect("glCopyTexSubImage2D", 0, 255, 255, 2);
	glDeleteTextures(1, &t);
}

#ifdef GL_PROGRAM_PACKAGE_VGL
// The right part of the pixel in the middle of a cell of the given size, from 0.45 on
static void half_pixel(int w, int h, float z, float r, float g, float b, float a) {
	rect(((w / 2 + 0.45f) / w) * 2 - 1, -1, ((w / 2 + 1) / (float)w) * 2 - 1, 1, z, r, g, b, a);
}

static void covered(const char *name, float value, int inverted, int part) {
	next_cell();
	glSampleCoverage(value, inverted);
	full(1, 1, 1, 1);
	part = samples ? part * 255 / 4 : 255;
	expect(name, part, part, part, 2);
}

static void scene_multisample(void) {
	enum { W = CELL_W - 4, H = CELL_H - 4 };
	const int half = samples ? 128 : 255;
	GLint buffers = -1, n = -1;
	glGetIntegerv(GL_SAMPLE_BUFFERS, &buffers);
	glGetIntegerv(GL_SAMPLES, &n);
	checks++;
	if (n != samples || buffers != !!samples) say("WRONG multisample: %d buffers with %d samples\n", buffers, n), wrong++;
	next_cell(), half_pixel(W, H, 0, 1, 1, 1, 1), expect("edge", half, half, half, 2);
	// A slanted edge has as many steps as there are samples, and half of the cell stays dark
	next_cell();
	vertex t[3] = {{-1, -1, 0, 1, {1, 1, 1, 1}}, {1, -1, 0, 1, {1, 1, 1, 1}}, {1, 1, 0, 1, {1, 1, 1, 1}}};
	attributes(t);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	glReadPixels(cell % COLUMNS * CELL_W + 2, cell / COLUMNS * CELL_H + 2, W, H, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	int level[5] = {0}, other = 0, sum = 0;
	for (int i = 0; i < W * H; i++) {
		int v = pixels[i * 4], k = (v + 32) / 64;
		sum += v;
		if (abs(v - k * 255 / 4) > 2) other++;
		else level[k]++;
	}
	checks++;
	if (other || !level[0] || !level[4] || !level[2] != !samples || !level[1] != (samples != 4) || !level[3] != (samples != 4) || abs(sum / (W * H) - 127) > 4)
		say("WRONG multisample: slanted edge %d %d %d %d %d, others %d, mean %d\n", level[0], level[1], level[2], level[3], level[4], other, sum / (W * H)), wrong++;
	// Every sample has its own depth and stencil
	next_cell();
	glEnable(GL_DEPTH_TEST);
	rect(-1, -1, 1, 1, 0.5f, 1, 0, 0, 1);
	half_pixel(W, H, -0.5f, 0, 1, 0, 1);
	rect(-1, -1, 1, 1, 0, 0, 0, 1, 1);
	glDisable(GL_DEPTH_TEST);
	expect("depth", 0, half, samples ? 128 : 0, 2);
	next_cell();
	glEnable(GL_STENCIL_TEST);
	glStencilFunc(GL_ALWAYS, 1, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
	half_pixel(W, H, 0, 0, 1, 0, 1);
	glStencilFunc(GL_NOTEQUAL, 1, 0xFF);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	full(0, 0, 1, 1);
	glDisable(GL_STENCIL_TEST);
	expect("stencil", 0, half, samples ? 128 : 0, 2);
	// Blending
	next_cell();
	half_pixel(W, H, 0, 1, 0, 0, 1);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	full(0, 1, 0, 1);
	expect("blending over an edge", half, 255, 0, 2);
	next_cell();
	full(0, 0, 1, 1);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	half_pixel(W, H, 0, 1, 0, 0, 0.5f);
	expect("blended edge", half / 2, 0, 255 - half / 2, 3);
	glDisable(GL_BLEND);
	// Framebuffers
	const int own = vglGetCapability("glFramebufferTexture2DMultisample")->support == VGL_NATIVE; // Otherwise as many samples as the display
	for (int i = 0; i < (own ? 6 : 2); i++) {
		GLuint image, f = target(&image, 16, i & 1 ? GL_HALF_FLOAT_OES : GL_UNSIGNED_BYTE);
		if (own) glFramebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, 0, i / 2 * 2);
		glGetIntegerv(GL_SAMPLES, &n);
		checks++;
		if (n != (own ? i / 2 * 2 : samples)) say("WRONG multisample: %d samples in framebuffer %d\n", n, i), wrong++;
		const int half = n ? 128 : 255;
		glViewport(0, 0, 16, 16);
		glClear(GL_COLOR_BUFFER_BIT);
		glUseProgram(color.id);
		half_pixel(16, 16, 0, 1, 1, 0, 1);
		glEnable(GL_SAMPLE_COVERAGE);
		glSampleCoverage(0.5f, GL_FALSE);
		rect(-1, -1, 0, 1, 0, 0, 1, 0, 1);
		glDisable(GL_SAMPLE_COVERAGE);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		use_tex();
		next_cell(), textured(8.5f / 16, 0.5f, 8.5f / 16, 0.5f), expect(i & 1 ? "edge in a half float framebuffer" : "edge in a framebuffer", half, half, 0, 2);
		next_cell(), textured(4.5f / 16, 0.5f, 4.5f / 16, 0.5f), expect(i & 1 ? "coverage in a half float framebuffer" : "coverage in a framebuffer", 0, half, 0, 2);
		glUseProgram(color.id);
		glDeleteFramebuffers(1, &f);
		glDeleteTextures(1, &image);
	}
	// Depths as a texture: the left half, the lower right quarter, and what was cleared
	for (int i = 0; i < (own ? 3 : 1); i++) {
		GLuint image, depth, f = target(&image, 64, GL_UNSIGNED_BYTE);
		if (own) glFramebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, image, 0, i * 2);
		vglSetFramebufferStoreLoadMode(f, GL_TRUE, GL_TRUE);
		glViewport(0, 0, 64, 64);
		glEnable(GL_DEPTH_TEST);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		glUseProgram(color.id);
		rect(-1, -1, 0, 1, -0.5f, 1, 1, 1, 1);
		rect(0, -1, 1, 0, 0, 1, 1, 1, 1);
		glDisable(GL_DEPTH_TEST);
		depth = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
		vglTexImageDepthBuffer(GL_TEXTURE_2D);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glUseProgram(depths.id);
		glUniform4f(depths.tint, 1, 1, 1, 1);
		next_cell(), textured(0.02f, 0.02f, 0.48f, 0.98f), expect("depths, left", 64, 0, 0, 2);
		next_cell(), textured(0.52f, 0.02f, 0.98f, 0.48f), expect("depths, lower right", 128, 0, 0, 2);
		next_cell(), textured(0.52f, 0.52f, 0.98f, 0.98f), expect("depths, upper right", 255, 0, 0, 2);
		glUseProgram(color.id);
		glDeleteFramebuffers(1, &f);
		glDeleteTextures(1, &image);
		glDeleteTextures(1, &depth);
	}
	// glSampleCoverage
	glEnable(GL_SAMPLE_COVERAGE);
	covered("coverage 0", 0, 0, 0);
	covered("coverage 0.5", 0.5f, 0, 2);
	covered("coverage 1", 1, 0, 4);
	covered("coverage above 1", 7, 0, 4);
	covered("coverage 0 inverted", 0, 1, 4);
	covered("coverage 0.5 inverted", 0.5f, 1, 2);
	covered("coverage 1 inverted", 1, 1, 0);
	covered("coverage 0.25", 0.25f, 0, samples == 4 ? 1 : 2);
	covered("coverage 0.75 inverted", 0.75f, 1, samples == 4 ? 1 : 0);
	covered("coverage and the rest", 0.5f, 0, 2); // Together both draws reach every sample once
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	glSampleCoverage(0.5f, GL_TRUE);
	full(1, 1, 1, 1);
	glDisable(GL_BLEND);
	expected[expected_num - 1].r = expected[expected_num - 1].g = expected[expected_num - 1].b = 255;
	next_cell();
	glSampleCoverage(0.5f, GL_FALSE);
	glEnable(GL_SCISSOR_TEST);
	glScissor(cell % COLUMNS * CELL_W + 2, cell / COLUMNS * CELL_H + 2, W, H);
	full(1, 0, 0, 1);
	expect("scissored coverage", half, 0, 0, 2);
	next_cell(); // Outside of the scissor region
	full(1, 0, 0, 1);
	expect("outside of the scissor region", 0, 0, 0, 2);
	next_cell(); // Clearing reaches every sample
	glScissor(cell % COLUMNS * CELL_W + 2, cell / COLUMNS * CELL_H + 2, W, H);
	glClearColor(0, 1, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT);
	full(1, 0, 0, 1);
	expect("clear with coverage", half, 255 - half, 0, 2);
	glClearColor(0, 0, 0, 1);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_SAMPLE_COVERAGE);
	next_cell(), full(1, 0, 0, 1), expect("coverage switched off", 255, 0, 0, 2);
}

/* Blending with glBlendColor, compared with the formulas of OpenGL */
typedef struct {
	GLenum eq[2], src[2], dst[2];
	int mask;
	float s[4], d[4], c[4], want[4];
} blending;

static float blend_factor(GLenum f, const blending *b, int i) {
	switch (f) {
	case GL_ONE: return 1;
	case GL_SRC_COLOR: return b->s[i];
	case GL_ONE_MINUS_SRC_COLOR: return 1 - b->s[i];
	case GL_SRC_ALPHA: return b->s[3];
	case GL_ONE_MINUS_SRC_ALPHA: return 1 - b->s[3];
	case GL_DST_COLOR: return b->d[i];
	case GL_ONE_MINUS_DST_COLOR: return 1 - b->d[i];
	case GL_DST_ALPHA: return b->d[3];
	case GL_ONE_MINUS_DST_ALPHA: return 1 - b->d[3];
	case GL_SRC_ALPHA_SATURATE: return i == 3 ? 1 : fminf(b->s[3], 1 - b->d[3]);
	case GL_CONSTANT_COLOR: return b->c[i];
	case GL_ONE_MINUS_CONSTANT_COLOR: return 1 - b->c[i];
	case GL_CONSTANT_ALPHA: return b->c[3];
	case GL_ONE_MINUS_CONSTANT_ALPHA: return 1 - b->c[3];
	default: return 0;
	}
}

static void draw_blending(blending *b) {
	static const GLenum factors[] = {GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_COLOR, GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ZERO, GL_ONE,
		GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_DST_ALPHA, GL_ONE_MINUS_DST_ALPHA, GL_SRC_ALPHA_SATURATE};
	static const GLenum equations[] = {GL_FUNC_ADD, GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX};
	for (int i = 0; i < 2; i++) {
		b->eq[i] = equations[chance(i ? 6 : 4)];
		b->src[i] = factors[chance(i ? 15 : 4)]; // The color always needs the constant
		b->dst[i] = factors[chance(14)];
	}
	b->mask = chance(3) ? 15 : chance(16);
	for (int i = 0; i < 4; i++) b->s[i] = chance(256) / 255.0f, b->d[i] = chance(256) / 255.0f, b->c[i] = chance(256) / 255.0f;
	full(b->d[0], b->d[1], b->d[2], b->d[3]);
	glEnable(GL_BLEND);
	glBlendColor(b->c[0], b->c[1], b->c[2], b->c[3]);
	glBlendEquationSeparate(b->eq[0], b->eq[1]);
	glBlendFuncSeparate(b->src[0], b->dst[0], b->src[1], b->dst[1]);
	glColorMask(b->mask & 1, b->mask >> 1 & 1, b->mask >> 2 & 1, b->mask >> 3 & 1);
	full(b->s[0], b->s[1], b->s[2], b->s[3]);
	glColorMask(1, 1, 1, 1);
	glDisable(GL_BLEND);
	for (int i = 0; i < 4; i++) {
		float s = b->s[i] * blend_factor(b->src[i == 3], b, i), d = b->d[i] * blend_factor(b->dst[i == 3], b, i);
		GLenum eq = b->eq[i == 3];
		b->want[i] = eq == GL_FUNC_ADD ? s + d : eq == GL_FUNC_SUBTRACT ? s - d : eq == GL_FUNC_REVERSE_SUBTRACT ? d - s : eq == GL_MIN ? fminf(b->s[i], b->d[i]) : fmaxf(b->s[i], b->d[i]);
		if (!(b->mask >> i & 1)) b->want[i] = b->d[i];
	}
}

static void check_blending(const char *name, int n, const blending *b, const uint8_t *p, int alpha) {
	int bad = 0;
	checks++;
	for (int i = alpha ? 3 : 0; i < (alpha ? 4 : 3); i++) bad |= abs(p[alpha ? 0 : i] - (int)(fminf(fmaxf(b->want[i], 0), 1) * 255 + 0.5f)) > 2;
	if (!bad) return;
	wrong++;
	say("WRONG constant %s %d: %d %d %d, not %d %d %d %d; equation %x %x source %x %x destination %x %x mask %d\n", name, n, p[0], p[1], p[2],
		(int)(b->want[0] * 255), (int)(b->want[1] * 255), (int)(b->want[2] * 255), (int)(b->want[3] * 255), b->eq[0], b->eq[1], b->src[0], b->src[1], b->dst[0], b->dst[1], b->mask);
}

static void scene_constant(void) {
	static blending b[64];
	seed = 7;
	for (int i = 0; i < 24; i++) {
		next_cell();
		draw_blending(&b[i]);
	}
	glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	for (int i = 0; i < 24; i++) check_blending("display", i, &b[i], pixels + ((i / COLUMNS * CELL_H + CELL_H / 2) * WIDTH + i % COLUMNS * CELL_W + CELL_W / 2) * 4, 0);

	// 64 states in a framebuffer, its color and its alpha are shown in one cell each
	for (int k = 0; k < 2; k++) {
		GLuint image, f = target(&image, 32, k ? GL_HALF_FLOAT_OES : GL_UNSIGNED_BYTE);
		glUseProgram(color.id);
		for (int i = 0; i < 64; i++) {
			glViewport(i % 8 * 4, i / 8 * 4, 4, 4);
			draw_blending(&b[i]);
		}
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		use_tex();
		for (int alpha = 0; alpha < 2; alpha++) {
			next_cell();
			int x0 = cell % COLUMNS * CELL_W + 2, y0 = cell / COLUMNS * CELL_H + 1;
			glViewport(x0, y0, 32, 32);
			if (alpha) { // White times alpha
				glUseProgram(color.id);
				full(1, 1, 1, 1);
				use_tex();
				glEnable(GL_BLEND);
				glBlendEquation(GL_FUNC_ADD);
				glBlendFunc(GL_ZERO, GL_SRC_ALPHA);
			}
			textured(0, 0, 1, 1);
			glDisable(GL_BLEND);
			glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
			for (int i = 0; i < 64; i++) check_blending(k ? alpha ? "half float alpha" : "half float" : alpha ? "framebuffer alpha" : "framebuffer", i, &b[i], pixels + ((y0 + i / 8 * 4 + 1) * WIDTH + x0 + i % 8 * 4 + 1) * 4, alpha);
		}
		glUseProgram(color.id);
		glDeleteFramebuffers(1, &f);
		glDeleteTextures(1, &image);
	}

	// Each sample of an edge is blended on its own
	const int half = samples ? 128 : 255;
	glBlendEquation(GL_FUNC_ADD);
	glBlendColor(0, 0.5f, 0, 0.25f);
	next_cell();
	half_pixel(CELL_W - 4, CELL_H - 4, 0, 1, 0, 0, 1);
	glEnable(GL_BLEND);
	glBlendFunc(GL_CONSTANT_COLOR, GL_ONE);
	full(1, 1, 1, 1);
	expect("over an edge", half, 128, 0, 3);
	glDisable(GL_BLEND);
	next_cell();
	full(0, 0, 1, 1);
	glEnable(GL_BLEND);
	glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
	half_pixel(CELL_W - 4, CELL_H - 4, 0, 1, 0, 0, 1);
	expect("an edge", half / 4, 0, 255 - half / 4, 3);
	// Other shaders
	static const uint8_t white[4] = {255, 255, 255, 255};
	GLuint t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
	use_tex();
	next_cell(), textured(0, 0, 1, 1), expect("texture", 64, 64, 64, 2);
	glDeleteTextures(1, &t);
	glDisable(GL_BLEND);
	glUseProgram(color.id);
	next_cell(), full(0, 1, 0, 1);
	glUseProgram(discarding.id);
	glEnable(GL_BLEND);
	full(1, 0, 0, 1);
	expect("discarded", 0, 255, 0, 2);
	next_cell(), full(1, 0, 0, 0.5f), expect("not discarded", 64, 0, 0, 2);
	glUseProgram(heavy.id); // Uses many registers
	glBlendColor(0, 0, 0, 1);
	next_cell(), full(0.3f, 0.6f, 0.2f, 0.9f), expect("long shader", 0, 0, 0, 2);
	glDisable(GL_BLEND);
	next_cell(), full(0.3f, 0.6f, 0.2f, 0.9f);
	uint8_t p[4];
	glReadPixels(cell % COLUMNS * CELL_W + CELL_W / 2, cell / COLUMNS * CELL_H + CELL_H / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
	expected[expected_num - 1].r = p[0], expected[expected_num - 1].g = p[1], expected[expected_num - 1].b = p[2];
	glUseProgram(color.id);
	glBlendFunc(GL_ONE, GL_ZERO);
}

static void stress_constant(int n) { // A color for every draw that was never there
	if (n < 0) return;
	GLuint p = n % 20 ? 0 : link_program("color");
	if (p) {
		glUseProgram(p);
		glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
	} else {
		glUseProgram(color.id);
	}
	glEnable(GL_BLEND);
	glBlendFunc(GL_CONSTANT_COLOR, GL_ZERO);
	glBlendColor(chance(100000) / 1e5f, 1, chance(100000) / 1e5f, 1);
	full(0, 1, 0, 1);
	glDisable(GL_BLEND);
	glUseProgram(color.id);
	if (p) glDeleteProgram(p);
}
#endif

/* ---- shaders made at run time ---- */

// One quad with glBegin.
static void quad(float r, float g, float b, float a, float z) {
	glBegin(GL_QUADS);
	for (int i = 0; i < 4; i++) {
		int right = i == 1 || i == 2, top = i >= 2;
		glNormal3f(0, 0, 1);
		glColor4f(r, g, b, a);
		glTexCoord2f(right, top);
		glVertex3f(right ? 1 : -1, top ? 1 : -1, z);
	}
	glEnd();
}

static void plain_matrices(void) {
	glMatrixMode(GL_TEXTURE);
	glLoadIdentity();
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
}

// The fixed function pipeline without lights
static void scene_fixed(void) {
	static const struct { const char *name; GLenum mode; int r, g, b; } modes[] = { // Texture (1, 0.5, 0, 0.5), color (0.5, 1, 1, 1), constant (0, 0, 1, 1)
		{"GL_MODULATE", GL_MODULATE, 128, 128, 0}, {"GL_DECAL", GL_DECAL, 191, 191, 128}, {"GL_BLEND", GL_BLEND, 0, 128, 255},
		{"GL_ADD", GL_ADD, 255, 255, 255}, {"GL_REPLACE", GL_REPLACE, 255, 128, 0}};
	static const struct { const char *name; GLenum func; int r, g, b; } combiners[] = { // Texture and color as above
		{"combine replace", GL_REPLACE, 255, 128, 0}, {"combine modulate", GL_MODULATE, 128, 128, 0}, {"combine add", GL_ADD, 255, 255, 255},
		{"combine add signed", GL_ADD_SIGNED, 255, 255, 128}, {"combine subtract", GL_SUBTRACT, 128, 0, 0}, {"combine interpolate", GL_INTERPOLATE, 191, 191, 128}};
	static const struct { const char *name; GLenum func; int seen; } alphas[] = {{"GL_NEVER", GL_NEVER, 0}, {"GL_LESS", GL_LESS, 1}, {"GL_EQUAL", GL_EQUAL, 0},
		{"GL_LEQUAL", GL_LEQUAL, 1}, {"GL_GREATER", GL_GREATER, 0}, {"GL_NOTEQUAL", GL_NOTEQUAL, 1}, {"GL_GEQUAL", GL_GEQUAL, 0}, {"GL_ALWAYS", GL_ALWAYS, 1}};
	glUseProgram(0);
	glDisableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	plain_matrices();
	next_cell(), quad(1, 0.5f, 0.25f, 1, 0), expect("glBegin", 255, 128, 64, 2);
	next_cell();
	glRotatef(90, 0, 0, 1);
	glScalef(0.5f, 1, 1); // Wide, not high
	glTranslatef(0.5f, 0, 0);
	quad(0, 1, 0, 1, 0), expect("matrices of the fixed function pipeline", 0, 255, 0, 2);
	glLoadIdentity();
	next_cell();
	glMatrixMode(GL_PROJECTION);
	glFrustum(-1, 1, -1, 1, 1, 10);
	glMatrixMode(GL_MODELVIEW);
	glTranslatef(0, 0, -2);
	glRotatef(30, 1, 1, 0);
	quad(0.5f, 0.5f, 1, 1, 0), expect("glFrustum", 128, 128, 255, 2);
	plain_matrices();

	GLuint t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	fill(pixels, 64, 255, 128, 0, 128);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	static float blue[4] = {0, 0, 1, 1};
	glEnable(GL_TEXTURE_2D);
	glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, blue);
	for (int i = 0; i < 5; i++) {
		glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, modes[i].mode);
		next_cell(), quad(0.5f, 1, 1, 1, 0), expect(modes[i].name, modes[i].r, modes[i].g, modes[i].b, 3);
	}
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
	glTexEnvi(GL_TEXTURE_ENV, GL_SRC0_RGB, GL_TEXTURE);
	glTexEnvi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_PRIMARY_COLOR);
	glTexEnvi(GL_TEXTURE_ENV, GL_SRC2_RGB, GL_TEXTURE);
	glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
	for (int i = 0; i < 6; i++) {
		glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, combiners[i].func);
		next_cell(), quad(0.5f, 1, 1, 1, 0), expect(combiners[i].name, combiners[i].r, combiners[i].g, combiners[i].b, 3);
	}
	glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
	glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_ONE_MINUS_SRC_COLOR);
	next_cell(), quad(0.5f, 1, 1, 1, 0), expect("one minus texture", 0, 127, 255, 3);
	glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
	glTexEnvi(GL_TEXTURE_ENV, GL_SRC1_RGB, GL_CONSTANT);
	next_cell(), quad(0.5f, 1, 1, 1, 0), expect("constant color", 0, 0, 0, 3);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

	// Left half red, right half green: the texture matrix moves it
	for (int i = 0; i < 64; i++) fill(pixels + i * 4, 1, i % 8 < 4 ? 255 : 0, i % 8 < 4 ? 0 : 255, 0, 255);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	glMatrixMode(GL_TEXTURE);
	glTranslatef(-0.25f, 0, 0);
	next_cell(), quad(1, 1, 1, 1, 0), expect("texture matrix", 255, 0, 0, 2);
	glTranslatef(0.5f, 0, 0);
	next_cell(), quad(1, 1, 1, 1, 0), expect("texture matrix", 0, 255, 0, 2);
	plain_matrices();
	// Two textures
	GLuint second = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
	fill(pixels, 64, 128, 128, 255, 255);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	glBindTexture(GL_TEXTURE_2D, t);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, second);
	glEnable(GL_TEXTURE_2D);
	static const float corners[4][3] = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}}, coords[4][2] = {{0.7f, 0}, {1, 0}, {1, 1}, {0.7f, 1}};
	glClientActiveTexture(GL_TEXTURE0);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glTexCoordPointer(2, GL_FLOAT, 0, coords);
	glClientActiveTexture(GL_TEXTURE1);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glTexCoordPointer(2, GL_FLOAT, 0, coords);
	glEnableClientState(GL_VERTEX_ARRAY);
	glVertexPointer(3, GL_FLOAT, 0, corners);
	glColor4f(1, 1, 1, 1);
	next_cell(), glDrawArrays(GL_TRIANGLE_FAN, 0, 4), expect("two textures", 0, 128, 0, 3);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_ADD);
	next_cell(), glDrawArrays(GL_TRIANGLE_FAN, 0, 4), expect("two textures, GL_ADD", 128, 255, 255, 3);
	glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	glDisable(GL_TEXTURE_2D);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glActiveTexture(GL_TEXTURE0);
	glClientActiveTexture(GL_TEXTURE0);
	glDisable(GL_TEXTURE_2D);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	static const uint8_t colors[4][4] = {{255, 0, 0, 255}, {255, 0, 0, 255}, {0, 0, 255, 255}, {0, 0, 255, 255}};
	glEnableClientState(GL_COLOR_ARRAY);
	glColorPointer(4, GL_UNSIGNED_BYTE, 0, colors);
	next_cell(), glDrawArrays(GL_TRIANGLE_FAN, 0, 4), expect("color array", 128, 0, 128, 8);
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);

	glEnable(GL_ALPHA_TEST);
	for (int i = 0; i < 8; i++) {
		glAlphaFunc(alphas[i].func, 0.5f);
		next_cell(), quad(1, 1, 0, 0.25f, 0), expect(alphas[i].name, 255 * alphas[i].seen, 255 * alphas[i].seen, 0, 2);
	}
	glDisable(GL_ALPHA_TEST);

	glMatrixMode(GL_PROJECTION);
	glFrustum(-1, 1, -1, 1, 1, 10);
	glMatrixMode(GL_MODELVIEW);
	static const float fog[4] = {0, 0, 1, 1};
	glEnable(GL_FOG);
	glFogfv(GL_FOG_COLOR, fog);
	glFogf(GL_FOG_START, 1);
	glFogf(GL_FOG_END, 5);
	glFogf(GL_FOG_DENSITY, 0.25f);
	static const GLint fogs[] = {GL_LINEAR, GL_EXP, GL_EXP2};
	// vitaGL has always taken (z + w) / 2 in clip coordinates for the distance: 2.22 instead of 3
	static const float seen[] = {0.694f, 0.447f, 0.639f};
	glPushMatrix();
	glTranslatef(0, 0, -3);
	glScalef(4, 4, 1);
	for (int i = 0; i < 3; i++) {
		glFogi(GL_FOG_MODE, fogs[i]);
		next_cell(), quad(1, 1, 0, 1, 0), expect("fog", 255 * seen[i], 255 * seen[i], 255 * (1 - seen[i]), 5);
	}
	glDisable(GL_FOG);
	glPopMatrix();
	plain_matrices();

	static const double plane[4] = {1, 0, 0, -0.5}, other[4] = {1, 0, 0, 0.5};
	glClipPlane(GL_CLIP_PLANE0, plane);
	glEnable(GL_CLIP_PLANE0);
	next_cell(), quad(1, 1, 1, 1, 0), expect("glClipPlane cuts", 0, 0, 0, 2);
	glClipPlane(GL_CLIP_PLANE0, other);
	next_cell(), quad(1, 1, 1, 1, 0), expect("glClipPlane keeps", 255, 255, 255, 2);
	glDisable(GL_CLIP_PLANE0);
	glPointSize(16);
	next_cell();
	glBegin(GL_POINTS);
	glColor4f(0, 1, 1, 1);
	glVertex3f(0, 0, 0);
	glEnd();
	expect("glPointSize", 0, 255, 255, 2);
	glPointSize(1);
	glDeleteTextures(1, &t);
	glDeleteTextures(1, &second);
	glUseProgram(color.id);
}

static void light(int n, float x, float y, float z, float w, float r, float g, float b) {
	const float place[4] = {x, y, z, w}, strength[4] = {r, g, b, 1}, none[4] = {0, 0, 0, 1};
	glLightfv(GL_LIGHT0 + n, GL_POSITION, place);
	glLightfv(GL_LIGHT0 + n, GL_DIFFUSE, strength);
	glLightfv(GL_LIGHT0 + n, GL_AMBIENT, none);
	glLightfv(GL_LIGHT0 + n, GL_SPECULAR, none);
	glEnable(GL_LIGHT0 + n);
}

// A part of a ball, so that every pixel has another normal
static void ball(void) {
	enum { N = 12 };
	for (int j = 0; j < N; j++) {
		glBegin(GL_TRIANGLE_STRIP);
		for (int i = 0; i <= N; i++) {
			for (int k = 0; k < 2; k++) {
				float x = i * 1.4f / N - 0.7f, y = (j + 1 - k) * 1.4f / N - 0.7f, z = sqrtf(1.001f - x * x - y * y);
				glNormal3f(x, y, z);
				glColor4f(0.8f, 0.6f, 0.4f, 1);
				glVertex3f(x * 1.3f, y * 1.3f, 0);
			}
		}
		glEnd();
	}
}

static void scene_lights(void) {
	static const float none[4] = {0, 0, 0, 1}, half[4] = {0.5f, 0.5f, 0.5f, 1}, white[4] = {1, 1, 1, 1}, red[4] = {1, 0, 0, 1};
	glUseProgram(0);
	glDisableVertexAttribArray(0);
	glDisableVertexAttribArray(1);
	plain_matrices();
	glEnable(GL_LIGHTING);
	glMaterialfv(GL_FRONT_AND_BACK, GL_AMBIENT, white);
	glMaterialfv(GL_FRONT_AND_BACK, GL_DIFFUSE, white);
	glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, none);
	glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, none);
	glLightModelfv(GL_LIGHT_MODEL_AMBIENT, half);
	next_cell(), quad(1, 1, 1, 1, 0), expect("only the global ambient light", 128, 128, 128, 3);
	glLightModelfv(GL_LIGHT_MODEL_AMBIENT, none);
	glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, red);
	next_cell(), quad(1, 1, 1, 1, 0), expect("emission", 255, 0, 0, 3);
	glMaterialfv(GL_FRONT_AND_BACK, GL_EMISSION, none);
	light(0, 0, 0, 1, 0, 0, 1, 0);
	next_cell(), quad(1, 1, 1, 1, 0), expect("light from the front", 0, 255, 0, 3);
	light(0, 0.8660254f, 0, 0.5f, 0, 1, 1, 0);
	next_cell(), quad(1, 1, 1, 1, 0), expect("light at 60 degrees", 128, 128, 0, 3);
	light(0, 0, 0, -1, 0, 1, 1, 0);
	next_cell(), quad(1, 1, 1, 1, 0), expect("light from behind", 0, 0, 0, 3);
	light(0, 0, 0, 2, 1, 1, 1, 1);
	static const float quarter = 0.25f, zero = 0;
	glLightfv(GL_LIGHT0, GL_QUADRATIC_ATTENUATION, &quarter);
	next_cell(), ball();
	glLightfv(GL_LIGHT0, GL_QUADRATIC_ATTENUATION, &zero);
	static const float strong[4] = {1, 1, 1, 1};
	for (int phong = 0; phong < 2; phong++) {
		glShadeModel(phong ? GL_PHONG_WIN : GL_SMOOTH);
		glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, white);
		glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 20);
		light(0, 0.5f, 0.5f, 0.7f, 0, 0.5f, 0.5f, 0);
		glLightfv(GL_LIGHT0, GL_SPECULAR, strong);
		next_cell(), ball();
		light(1, -1, 0, 1, 1, 0, 0, 1);
		next_cell(), ball();
		light(3, 0, -2, 1, 1, 0, 0.5f, 0); // Leaves a gap
		next_cell(), ball();
		glPushMatrix();
		glRotatef(70, 0, 1, 0);
		glScalef(2, 1, 0.5f);
		next_cell(), ball();
		glEnable(GL_NORMALIZE);
		next_cell(), ball();
		glDisable(GL_NORMALIZE);
		glPopMatrix();
		glEnable(GL_COLOR_MATERIAL);
		next_cell(), ball();
		glDisable(GL_COLOR_MATERIAL);
		glDisable(GL_LIGHT1);
		glDisable(GL_LIGHT3);
	}
	glShadeModel(GL_SMOOTH);
	glDisable(GL_LIGHT0);
	glDisable(GL_LIGHTING);
	glUseProgram(color.id);
}

static GLuint compile(GLenum type, const char *text) {
	GLuint s = glCreateShader(type);
	glShaderSource(s, 1, &text, NULL);
	glCompileShader(s);
	return s;
}

static GLuint link_shaders(GLuint v, GLuint f) {
	GLuint p = glCreateProgram();
	glAttachShader(p, v);
	glAttachShader(p, f);
	glBindAttribLocation(p, 0, "position");
	glBindAttribLocation(p, 1, "color");
	int start = sceKernelGetProcessTimeLow();
	glLinkProgram(p);
	GLint ok;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	char text[200];
	glGetProgramInfoLog(p, sizeof(text), NULL, text);
	say("link: %d ms, %s %s\n", ((int)sceKernelGetProcessTimeLow() - start) / 1000, ok ? "ok" : "failed:", text);
	if (ok) return p;
	glDeleteProgram(p);
	return 0;
}

static GLuint link_sources(const char *v, const char *f) {
	GLuint shaders[2] = {compile(GL_VERTEX_SHADER, v), compile(GL_FRAGMENT_SHADER, f)};
	GLuint p = link_shaders(shaders[0], shaders[1]);
	glDeleteShader(shaders[0]);
	glDeleteShader(shaders[1]);
	return p;
}

static const char vertex_source[] =
	"attribute vec4 position;\nattribute vec4 color;\nuniform mat4 mvp;\nvarying vec4 tone;\nvarying vec2 place;\n"
	"void main() {\n\ttone = color;\n\tplace = position.xy;\n\tgl_Position = mvp * position;\n}\n";

// GLSL that is compiled on the console
static void scene_sources(void) {
	GLuint v = compile(GL_VERTEX_SHADER, vertex_source);
	GLuint f[2] = {compile(GL_FRAGMENT_SHADER, "precision mediump float;\nvarying vec4 tone;\nvoid main() { gl_FragColor = tone; }"),
		compile(GL_FRAGMENT_SHADER, "precision mediump float;\nvarying vec2 place;\nuniform vec3 tint;\nvoid main() { gl_FragColor = vec4(abs(place) + 0.5, 0.0, 1.0) * vec4(tint, 1.0); }")};
	// One vertex shader for two fragment shaders, which read different varyings
	for (int i = 0; i < 2; i++) {
		GLuint p = link_shaders(v, f[i]);
		next_cell();
		if (p) {
			glUseProgram(p);
			glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
			glUniform3f(glGetUniformLocation(p, "tint"), 1, 0.5f, 1);
			full(0.25f, 0.5f, 1, 1);
			glDeleteProgram(p);
		}
		if (i) expect("the same vertex shader with another one", 128, 64, 0, 9);
		else expect("program from sources", 64, 128, 255, 3);
	}
	glDeleteShader(v), glDeleteShader(f[0]), glDeleteShader(f[1]);
	glUseProgram(color.id);
}

#ifdef GL_PROGRAM_PACKAGE_VGL
static void check(const char *name, int good) {
	checks++;
	if (!good) wrong++, say("WRONG sources: %s\n", name);
}

static int failed_link(const char *v, const char *f, const char *reason) {
	GLuint s[2] = {compile(GL_VERTEX_SHADER, v), compile(GL_FRAGMENT_SHADER, f)}, p = glCreateProgram();
	GLint ok = 1, compiled[2];
	char text[512];
	for (int i = 0; i < 2; i++) glAttachShader(p, s[i]);
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	glGetProgramInfoLog(p, sizeof(text), NULL, text);
	for (int i = 0; i < 2; i++) glGetShaderiv(s[i], GL_COMPILE_STATUS, &compiled[i]), glDeleteShader(s[i]);
	glDeleteProgram(p);
	int good = !ok && strstr(text, reason) && !(compiled[0] && compiled[1]);
	if (!good) say("linked %d, compiled %d %d, looking for '%s' in: %.150s\n", ok, compiled[0], compiled[1], reason, text);
	return good;
}

// What only vitaGL2 does with sources
static void scene_sources2(void) {
	static const char plain[] = "varying vec4 tone;\nvoid main() { gl_FragColor = tone; }"; // Without precision
	GLint size, length;
	GLenum type;
	char name[64];
	check("syntax error", failed_link(vertex_source, "precision highp float;\nvarying vec4 tone;\nvoid main() {\n\tgl_FragColor = tones;\n}", ":4:"));
	check("Cg is refused", failed_link("void main(float4 position, float4 out p : POSITION) { p = position; }", plain, "vertex shader"));
	check("version 300", failed_link("#version 300 es\nin vec4 position;\nvoid main() { gl_Position = position; }", plain, "#version 300"));
	check("different varyings", failed_link(vertex_source, "varying vec3 tone;\nvoid main() { gl_FragColor = tone.xyzz; }", "tone"));

	GLuint p = link_sources(vertex_source, plain);
	next_cell();
	if (p) {
		glUseProgram(p);
		glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
		full(1, 0.5f, 0, 1);
		glGetActiveUniform(p, 0, sizeof(name), &length, &size, &type, name);
		check("type of a uniform", type == GL_FLOAT_MAT4 && size == 1 && !strcmp(name, "mvp"));
		// Its binary makes the same program
		glGetProgramiv(p, GL_PROGRAM_BINARY_LENGTH, &size);
		void *data = malloc(size);
		GLenum format;
		glGetProgramBinary(p, size, &length, &format, data);
		check("length of the binary", size == length);
		GLuint q = glCreateProgram();
		glProgramBinary(q, format, data, length);
		free(data);
		next_cell();
		glUseProgram(q);
		glUniformMatrix4fv(glGetUniformLocation(q, "mvp"), 1, GL_FALSE, identity);
		full(0, 0.5f, 1, 1), expect("program from its binary", 0, 128, 255, 3);
		cell--, expect("shader without precision", 255, 128, 0, 3), cell++;
		glDeleteProgram(q);
		glDeleteProgram(p);
	}

	p = link_sources(vertex_source, "precision mediump float;\nuniform vec2 sample;\nvarying vec4 tone;\nvoid main() { gl_FragColor = vec4(gl_FragCoord.xy / sample, tone.b, 1.0); }");
	next_cell();
	int x = (cell % COLUMNS * CELL_W + CELL_W / 2) * 255 / WIDTH, y = (cell / COLUMNS * CELL_H + CELL_H / 2) * 255 / HEIGHT;
	if (p) {
		glUseProgram(p);
		glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
		glUniform2f(glGetUniformLocation(p, "sample"), WIDTH, HEIGHT);
		full(0, 0, 0.5f, 1);
		glDeleteProgram(p);
	}
	expect("gl_FragCoord and the name sample", x, y, 128, 3);

	// The original vitaGL hangs the GPU with this one
	p = link_sources("attribute vec4 position;\nattribute vec4 color;\nvarying vec4 tone[2];\nuniform mat4 mvp;\nvoid main() {\n"
		"\ttone[0] = vec4(0.0);\n\tfor (int i = 0; i < 4; i++) tone[0][i] = color[3 - i];\n\ttone[1] = color * 0.5;\n\tgl_Position = mvp * position;\n}",
		"#ifdef GL_ES\nprecision highp float;\n#endif\n#define HALF 0.5\nstruct lamp { vec3 color; float power; };\nuniform lamp lamps[2];\nuniform float weights[3];\n"
		"varying vec4 tone[2];\nvec3 lit(lamp l) { return l.color * l.power; }\nvoid main() {\n\tvec3 sum = vec3(0.0);\n\tfor (int i = 0; i < 2; i++) sum += lit(lamps[i]);\n"
		"\tif (tone[0].x < HALF) discard;\n\tgl_FragColor = vec4(sum * weights[2] + tone[1].rgb * weights[0], 1.0);\n}");
	next_cell();
	if (p) {
		static const float weights[3] = {1, 0, 0.5f};
		glUseProgram(p);
		glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
		glUniform1fv(glGetUniformLocation(p, "weights"), 3, weights);
		glUniform3f(glGetUniformLocation(p, "lamps[0].color"), 1, 0, 0);
		glUniform1f(glGetUniformLocation(p, "lamps[0].power"), 1);
		glUniform3f(glGetUniformLocation(p, "lamps[1].color"), 0, 0, 1);
		glUniform1f(glGetUniformLocation(p, "lamps[1].power"), 2);
		full(0, 0.5f, 0, 1);
		glDeleteProgram(p);
	}
	expect("structures, arrays and loops", 128, 64, 255, 3);

	// GLSL 4.50 with a uniform block
	p = link_sources("#version 450\nlayout(location = 0) in vec4 position;\nlayout(location = 0) out vec2 uv;\nvoid main() { uv = position.xy * 0.5 + 0.5; gl_Position = position; }",
		"#version 450\nlayout(location = 0) in vec2 uv;\nlayout(location = 0) out vec4 result;\nlayout(std140) uniform Colors { vec4 first; vec4 second; } colors;\n"
		"uniform sampler2D image;\nvoid main() { result = mix(colors.first, colors.second, uv.x) * texture(image, uv); }");
	next_cell();
	if (p) {
		static const float colors[8] = {1, 0, 0, 1, 0, 1, 0, 1};
		GLuint b, t = texture(GL_NEAREST, GL_CLAMP_TO_EDGE);
		fill(pixels, 64, 255, 128, 255, 255);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
		glGenBuffers(1, &b);
		glBindBuffer(GL_UNIFORM_BUFFER, b);
		glBufferData(GL_UNIFORM_BUFFER, sizeof(colors), colors, GL_STATIC_DRAW);
		glBindBufferBase(GL_UNIFORM_BUFFER, 1, b);
		glUseProgram(p);
		glUniformBlockBinding(p, glGetUniformBlockIndex(p, "Colors"), 1);
		glUniform1i(glGetUniformLocation(p, "image"), 0);
		full(1, 1, 1, 1);
		glDeleteBuffers(1, &b);
		glDeleteTextures(1, &t);
		glDeleteProgram(p);
	}
	expect("GLSL 4.50 with a uniform block", 128, 64, 0, 6);

	// A new source counts from the next glLinkProgram on, and a failed one changes nothing
	GLuint s[2] = {compile(GL_VERTEX_SHADER, vertex_source), compile(GL_FRAGMENT_SHADER, plain)};
	p = link_shaders(s[0], s[1]);
	static const char *const sources[2] = {"void main() { gl_FragColor = vec4(no); }", "varying vec4 tone;\nvoid main() { gl_FragColor = tone.bgra; }"};
	for (int i = 0; p && i < 2; i++) {
		glShaderSource(s[1], 1, &sources[i], NULL);
		glCompileShader(s[1]);
		glLinkProgram(p);
		glUseProgram(p);
		glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
		next_cell(), full(1, 0.5f, 0, 1);
		expect(i ? "new source" : "failed link keeps the program", i ? 0 : 255, 128, i ? 255 : 0, 3);
	}
	glDeleteShader(s[0]), glDeleteShader(s[1]);
	glDeleteProgram(p);
	glUseProgram(color.id);
}

static void stress_sources(int n) {
	if (n < 0) return;
	char text[160];
	snprintf(text, sizeof(text), "varying vec4 tone;\nvoid main() { gl_FragColor = tone * vec4(0.%d, 1.0, 0.0, 1.0); }", n + 1);
	GLuint s[2] = {compile(GL_VERTEX_SHADER, vertex_source), compile(GL_FRAGMENT_SHADER, text)}, p = glCreateProgram();
	for (int i = 0; i < 2; i++) glAttachShader(p, s[i]), glDeleteShader(s[i]);
	glBindAttribLocation(p, 0, "position");
	glBindAttribLocation(p, 1, "color");
	glLinkProgram(p);
	glUseProgram(p);
	glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
	full(0, 1, 0, 1);
	glUseProgram(color.id);
	glDeleteProgram(p);
}
#endif

static void run_scene(const char *name, void (*scene)(void)) {
	if (only[0]) { // " name name ", the scenes that the PC asked for
		char word[64];
		snprintf(word, sizeof(word), " %s ", name);
		if (!strstr(only, word)) return;
	}
	say("scene %s\n", name);
	unsigned start = sceKernelGetProcessTimeLow();
	cell = -1;
	expected_num = 0;
	while (glGetError()) {}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, WIDTH, HEIGHT);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	glUseProgram(color.id);
	scene();
	GLenum error = glGetError();
	memset(pixels, 0x55, sizeof(pixels));
	glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	for (int i = 0; i < expected_num; i++) {
		int x = expected[i].cell % COLUMNS * CELL_W + CELL_W / 2, y = expected[i].cell / COLUMNS * CELL_H + CELL_H / 2;
		const uint8_t *p = pixels + (y * WIDTH + x) * 4;
		checks++;
		if (abs(p[0] - expected[i].r) > expected[i].tolerance || abs(p[1] - expected[i].g) > expected[i].tolerance || abs(p[2] - expected[i].b) > expected[i].tolerance) {
			wrong++;
			say("WRONG %s, cell %d (%s): %d %d %d instead of %d %d %d\n", name, expected[i].cell, expected[i].name, p[0], p[1], p[2], expected[i].r, expected[i].g, expected[i].b);
		}
	}
	if (error) wrong++, say("WRONG %s: GL error 0x%x\n", name, error);
	unsigned time = (sceKernelGetProcessTimeLow() - start) / 1000;
	if (time > 1000) say("%u ms\n", time);
	char path[128];
	snprintf(path, sizeof(path), FOLDER "/%s.raw", name);
	SceUID f = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
	sceIoWrite(f, pixels, sizeof(pixels));
	sceIoClose(f);
	vglSwapBuffers(GL_FALSE);
}

/* ---- stress ---- */

// Pools of the library and the heap of the program. The original vitaGL always answers 0 for VGL_MEM_ALL
static size_t free_now(void) {
	size_t size = 0;
	for (int i = 0; i < VGL_MEM_EXTERNAL; i++) size += vglMemFree(i);
	return size - mallinfo().uordblks;
}

static size_t free_memory(void) {
	for (int i = 0; i < 8; i++) { // Lets the library free what the GPU no longer needs
		glClear(GL_COLOR_BUFFER_BIT);
		vglSwapBuffers(GL_FALSE);
	}
	glFinish();
	sceKernelDelayThread(100 * 1000);
	return free_now();
}

static void stress_buffers(int n) {
	static GLuint b[64];
	static uint8_t data[65536];
	int k = chance(64);
	if (b[k]) glDeleteBuffers(1, &b[k]), b[k] = 0;
	if (n < 0) {
		glDeleteBuffers(64, b);
		memset(b, 0, sizeof(b));
		return;
	}
	int size = 128 + chance(sizeof(data) - 128);
	vertex v[4];
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {0, 1, 0, 1}};
	memcpy(data, v, sizeof(v));
	glGenBuffers(1, &b[k]);
	glBindBuffer(GL_ARRAY_BUFFER, b[k]);
	glBufferData(GL_ARRAY_BUFFER, size, data, GL_STATIC_DRAW);
	glUseProgram(color.id);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), 0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)16);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void stress_textures(int n) {
	static GLuint t[32];
	static uint8_t data[128 * 128 * 4];
	int k = chance(32);
	if (t[k]) glDeleteTextures(1, &t[k]), t[k] = 0;
	if (n < 0) {
		glDeleteTextures(32, t);
		memset(t, 0, sizeof(t));
		return;
	}
	int w = 1 + chance(128), h = 1 + chance(128);
	fill(data, w * h, 0, 255, 0, 255);
	use_tex();
	t[k] = texture(GL_LINEAR, GL_CLAMP_TO_EDGE);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	if (n & 1) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, 1, GL_RGBA, GL_UNSIGNED_BYTE, data);
	textured(0, 0, 1, 1);
}

static void stress_programs(int n) {
	if (n < 0) return;
	GLuint p = link_program("color");
	glUseProgram(p);
	glUniformMatrix4fv(glGetUniformLocation(p, "mvp"), 1, GL_FALSE, identity);
	full(0, 1, 0, 1);
	glUseProgram(color.id);
	glDeleteProgram(p);
}

static void stress_framebuffers(int n) {
	if (n < 0) return;
	GLuint t, f = target(&t, 16 << chance(4), GL_UNSIGNED_BYTE);
	glUseProgram(color.id);
	full(0, 1, 0, 1);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	use_tex();
	glBindTexture(GL_TEXTURE_2D, t);
	textured(0, 0, 1, 1);
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(1, &t);
}

static void run_stress(const char *name, void (*step)(int), int count, int per_frame) {
	say("stress %s\n", name);
	while (glGetError()) {}
	glViewport(0, 0, WIDTH, HEIGHT);
	size_t before[3], least = ~0u;
	int bad = 0;
	before[0] = free_memory();
	for (int round = 1; round < 3; round++) { // Two rounds: a leak shows in both, a cache only in the first
		for (int i = 0; i < count; i++) {
			step(i);
			if (i % per_frame == per_frame - 1) {
				if (i % (per_frame * 8) == per_frame - 1) {
					uint8_t p[4] = {0};
					glReadPixels(WIDTH / 2, HEIGHT / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
					bad += p[0] > 2 || p[1] < 253 || p[2] > 2;
				}
				vglSwapBuffers(GL_FALSE);
				size_t now = free_now();
				if (now < least) least = now;
			}
		}
		step(-1);
		before[round] = free_memory();
	}
	GLenum error = glGetError();
	int lost = (int)(before[1] - before[2]);
	checks++;
	if (bad || error || lost > 16384) wrong++, say("WRONG ");
	say("stress %s: %d steps, %d wrong pictures, GL error 0x%x, at most %d bytes in use, %d then %d bytes lost\n", name, 2 * count, bad, error, (int)(before[0] - least), (int)(before[0] - before[1]), lost);
}

/* ---- speed ---- */

static GLuint bench_buffer, bench_textures[2], bench_targets[2], bench_target_textures[2];
static uint8_t bench_data[256 * 256 * 4];
#define GRID 200

static void bench_small_draws(void) {
	for (int i = 0; i < 1000; i++) {
		float x = (i % 40) / 20.0f - 1, y = (i / 40) / 12.5f - 1;
		rect(x, y, x + 0.04f, y + 0.07f, 0, 0, 1, 0, 1);
	}
}

static void bench_uniforms(void) {
	vertex v[4];
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 0.02f : -0.02f, i & 2 ? 0.03f : -0.03f, 0, 1, {1, 1, 0, 1}};
	float m[16];
	memcpy(m, identity, sizeof(m));
	attributes(v);
	for (int i = 0; i < 1000; i++) {
		m[12] = (i % 40) / 20.0f - 1, m[13] = (i / 40) / 12.5f - 1;
		glUniformMatrix4fv(color.mvp, 1, GL_FALSE, m);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
	glUniformMatrix4fv(color.mvp, 1, GL_FALSE, identity);
}

static void bench_binds(void) {
	use_tex();
	for (int i = 0; i < 1000; i++) {
		glBindTexture(GL_TEXTURE_2D, bench_textures[i & 1]);
		if (i & 1) glEnable(GL_BLEND);
		else glDisable(GL_BLEND);
		glViewport(i % 40 * 12, i / 40 * 10, 10, 9);
		textured(0, 0, 1, 1);
	}
	glDisable(GL_BLEND);
}

static void bench_big_draw(void) {
	glBindBuffer(GL_ARRAY_BUFFER, bench_buffer);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), 0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)16);
	glDrawArrays(GL_TRIANGLES, 0, GRID * GRID * 3);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void bench_overdraw(void) {
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	for (int i = 0; i < 30; i++) full(i & 1, i >> 1 & 1, 1, 0.1f);
	glDisable(GL_BLEND);
}

static void bench_shader(void) {
	glUseProgram(heavy.id);
	vertex v[4];
	for (int i = 0; i < 4; i++) v[i] = (vertex){i & 1 ? 1 : -1, i & 2 ? 1 : -1, 0, 1, {i & 1, i >> 1, 0.3f, 0.7f}};
	attributes(v);
	for (int i = 0; i < 4; i++) glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void bench_framebuffers(void) {
	use_tex();
	for (int i = 0; i < 20; i++) {
		glBindFramebuffer(GL_FRAMEBUFFER, bench_targets[i & 1]);
		glViewport(0, 0, 256, 256);
		glBindTexture(GL_TEXTURE_2D, bench_target_textures[~i & 1]);
		textured(0, 0, 1, 1);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void bench_buffer_updates(void) {
	vertex v[4];
	static GLuint b;
	if (!b) glGenBuffers(1, &b);
	glBindBuffer(GL_ARRAY_BUFFER, b);
	glBufferData(GL_ARRAY_BUFFER, 16384, NULL, GL_DYNAMIC_DRAW);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), 0);
	glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)16);
	for (int k = 0; k < 200; k++) {
		for (int i = 0; i < 4; i++) v[i] = (vertex){(i & 1) * 0.1f + k * 0.009f - 1, i & 2 ? 1 : -1, 0, 1, {k & 1, 1, 0, 1}};
		glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(v), v);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
	glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void bench_texture_uploads(void) {
	use_tex();
	glBindTexture(GL_TEXTURE_2D, bench_textures[0]);
	for (int i = 0; i < 8; i++) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, bench_data);
		textured(0, 0, 1, 1);
	}
}

// The same amount of data without OpenGL: shows how much the speed of the memory differs between two starts
static void bench_copy(void) {
	static void *to;
	if (!to) to = vglAlloc(sizeof(bench_data), VGL_MEM_VRAM);
	for (int i = 0; i < 8; i++) sceClibMemcpy(to, bench_data, sizeof(bench_data));
}

#ifdef GL_PROGRAM_PACKAGE_VGL
static void bench_constant_same(void) { // One color
	glEnable(GL_BLEND);
	glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
	glBlendColor(0, 0, 0, 0.5f);
	for (int i = 0; i < 30; i++) full(1, 0, 0, 0.1f);
	glDisable(GL_BLEND);
}

static void bench_constant_new(void) { // 100 new colors
	glEnable(GL_BLEND);
	glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA);
	for (int i = 0; i < 100; i++) {
		glBlendColor(0, 0, 0, chance(1000000) / 1e6f);
		rect(0, 0, 0.1f, 0.1f, 0, 1, 0, 0, 1);
	}
	glDisable(GL_BLEND);
}
#endif

static int by_size(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static void run_bench(const char *name, void (*frame)(void)) {
	enum { FRAMES = 60 };
	int cpu[FRAMES], all[FRAMES];
	for (int i = -10; i < FRAMES; i++) {
		glFinish();
		SceUInt64 t0 = sceKernelGetProcessTimeWide();
		glViewport(0, 0, WIDTH, HEIGHT);
		glUseProgram(color.id);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		frame();
		SceUInt64 t1 = sceKernelGetProcessTimeWide();
		glFinish();
		SceUInt64 t2 = sceKernelGetProcessTimeWide();
		if (i >= 0) cpu[i] = t1 - t0, all[i] = t2 - t0;
		vglSwapBuffers(GL_FALSE);
	}
	qsort(cpu, FRAMES, sizeof(int), by_size);
	qsort(all, FRAMES, sizeof(int), by_size);
	say("bench %s: cpu %d all %d worst %d\n", name, cpu[FRAMES / 2], all[FRAMES / 2], all[FRAMES * 95 / 100]);
}

static void prepare_bench(void) {
	vertex *v = malloc(GRID * GRID * 3 * sizeof(vertex));
	for (int i = 0; i < GRID * GRID; i++) {
		float x = (i % GRID) * 2.0f / GRID - 1, y = (i / GRID) * 2.0f / GRID - 1, s = 2.0f / GRID;
		for (int k = 0; k < 3; k++) v[i * 3 + k] = (vertex){x + (k == 1) * s, y + (k == 2) * s, 0, 1, {(x + 1) / 2, (y + 1) / 2, 0.5f, 1}};
	}
	glGenBuffers(1, &bench_buffer);
	glBindBuffer(GL_ARRAY_BUFFER, bench_buffer);
	glBufferData(GL_ARRAY_BUFFER, GRID * GRID * 3 * sizeof(vertex), v, GL_STATIC_DRAW);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	free(v);
	for (int i = 0; i < 256 * 256; i++) fill(bench_data + i * 4, 1, i, i >> 8, 128, 255);
	for (int i = 0; i < 2; i++) {
		bench_textures[i] = texture(GL_LINEAR, GL_REPEAT);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, bench_data);
		bench_targets[i] = target(&bench_target_textures[i], 256, GL_UNSIGNED_BYTE);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

int main(void) {
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	sceIoMkdir("ux0:data", 0777);
	sceIoMkdir(FOLDER, 0777);
	sceIoRemove(FOLDER "/log.txt");
	say("ready\n");
	// Nothing is drawn as long as this file exists, so that a debugger can attach first
	SceIoStat st;
	while (sceIoGetstat(FOLDER "/wait", &st) >= 0) sceKernelDelayThread(200 * 1000);

	samples = sceIoGetstat(FOLDER "/msaa4", &st) >= 0 ? 4 : sceIoGetstat(FOLDER "/msaa2", &st) >= 0 ? 2 : 0;
	vglInitExtended(1024 * 1024, WIDTH, HEIGHT, 8 * 1024 * 1024, samples == 4 ? SCE_GXM_MULTISAMPLE_4X : samples ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE);
	vglWaitVblankStart(GL_FALSE);
	color = program("color");
	tex = program("tex");
	depths = program("depth");
	cube = program("cube");
	uniforms = program("uniforms");
	heavy = program("heavy");
	discarding = program("discard");
	say("loaded, GL error 0x%x\n", glGetError());
#ifdef GL_PROGRAM_PACKAGE_VGL
	vglPrintCapabilities(say_line);
	vglPrintState(say_line);
#endif

#define SCENE(name) run_scene(#name, scene_##name)
	SceUID list = sceIoOpen(FOLDER "/only", SCE_O_RDONLY, 0);
	if (list >= 0) {
		sceIoRead(list, only, sizeof(only) - 1);
		sceIoClose(list);
	}
	int only_bench = sceIoGetstat(FOLDER "/bench", &st) >= 0;
	if (only_bench) goto speed;
	SCENE(clear);
	SCENE(primitives);
	SCENE(indices);
	SCENE(attributes);
	SCENE(depth);
	SCENE(stencil);
	SCENE(blend);
	SCENE(cull);
	SCENE(formats);
	SCENE(sampling);
	SCENE(cube);
	SCENE(framebuffer);
	SCENE(half_float);
	SCENE(uniforms);
	SCENE(compressed);
	SCENE(updates);
	SCENE(copy);
	SCENE(fixed);
	SCENE(lights);
	SCENE(sources);
#ifdef GL_PROGRAM_PACKAGE_VGL
	SCENE(package);
	SCENE(lifetime);
	SCENE(direct);
	SCENE(depths);
	SCENE(multisample);
	SCENE(constant);
	SCENE(sources2);
#endif

	if (only[0]) goto end;

speed:
	prepare_bench();
#define BENCH(name) run_bench(#name, bench_##name)
	BENCH(small_draws);
	BENCH(uniforms);
	BENCH(binds);
	BENCH(big_draw);
	BENCH(overdraw);
	BENCH(shader);
	BENCH(framebuffers);
	BENCH(buffer_updates);
	BENCH(texture_uploads);
	BENCH(copy);
#ifdef GL_PROGRAM_PACKAGE_VGL
	BENCH(constant_same);
	BENCH(constant_new);
#endif

	if (only_bench) goto end;
	run_stress("buffers", stress_buffers, 2000, 20);
	run_stress("textures", stress_textures, 1000, 10);
	run_stress("framebuffers", stress_framebuffers, 200, 2);
	run_stress("programs", stress_programs, 200, 4);

#ifdef GL_PROGRAM_PACKAGE_VGL
	run_stress("constant", stress_constant, 2000, 20);
	run_stress("sources", stress_sources, 20, 1);
	check_display_buffer();
#endif
end:
	say("done: %d checks, %d wrong\n", checks, wrong);
	for (;;) { // The PC ends the app
		glClear(GL_COLOR_BUFFER_BIT);
		vglSwapBuffers(GL_FALSE);
		sceKernelDelayThread(16 * 1000);
	}
}
