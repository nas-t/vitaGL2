/* When memory is freed or overwritten, and what the library waits for before it does. Each test runs in a fresh machine. */
#include <string.h>
#include "vitaGL.h"
#include "test.h"
#include "test_shaders.h"

#define FRAMES 4 /* swaps after which the GPU has surely finished a frame */

static void start(void) {
	vglInitWithCustomSizes(0x10000, 960, 544, 32 << 20, 16 << 20, 8 << 20, 0, SCE_GXM_MULTISAMPLE_NONE);
	ERROR(GL_NO_ERROR);
}
static void swap(int n) { while (n--) vglSwapBuffers(GL_FALSE); }
static size_t space(void) { return vglMemFree(VGL_MEM_ALL); }
static void forget(void) { test_gxm.events = 0, test_gxm.log[0] = 0; }

static GLuint program(void) {
	GLuint s[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)}, p = glCreateProgram();
	vglShaderGxpBinary(1, &s[0], basic_vert, sizeof(basic_vert));
	vglShaderGxpBinary(1, &s[1], basic_frag, sizeof(basic_frag));
	for (int i = 0; i < 2; i++) glAttachShader(p, s[i]), glDeleteShader(s[i]);
	glBindAttribLocation(p, 0, "aPos");
	glBindAttribLocation(p, 1, "aUv");
	glLinkProgram(p);
	ERROR(GL_NO_ERROR);
	return p;
}
static GLuint buffer(int size) {
	GLuint b;
	glGenBuffers(1, &b);
	glBindBuffer(GL_ARRAY_BUFFER, b);
	glBufferData(GL_ARRAY_BUFFER, size, NULL, GL_STATIC_DRAW);
	return b;
}
static void point_to(GLuint b) {
	glBindBuffer(GL_ARRAY_BUFFER, b);
	for (int i = 0; i < 2; i++) {
		glEnableVertexAttribArray(i);
		glVertexAttribPointer(i, i ? 2 : 4, GL_FLOAT, GL_FALSE, 24, (void *)(i * 16));
	}
}
static void draw(void) {
	int before = test_gxm.draws;
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	ERROR(GL_NO_ERROR);
	EQUAL(test_gxm.draws, before + 1);
}
static GLuint texture(int size) {
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	return t;
}
static GLuint target(GLuint t) {
	GLuint f;
	glGenFramebuffers(1, &f);
	glBindFramebuffer(GL_FRAMEBUFFER, f);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
	return f;
}

static size_t largest_block(void) {
	size_t size = vglMemFree(VGL_MEM_VRAM);
	void *p;
	while (!(p = vglAlloc(size, VGL_MEM_VRAM))) size -= 256;
	vglFree(p);
	return size;
}

/* Growing by less than 4 bytes must not touch what lies behind the block */
static void heap_realloc(void) {
	start();
	size_t before = space(), largest = largest_block();
	for (int size = 32; size < 40; size++) {
		for (int more = 1; more < 8; more++) {
			uint8_t *p[4];
			for (int i = 0; i < 4; i++) memset(p[i] = vglAlloc(size, VGL_MEM_VRAM), i + 1, size);
			p[1] = vglRealloc(p[1], size + more);
			for (int i = 0; i < size; i++) EQUAL(p[1][i], 2);
			memset(p[1], 2, size + more);
			for (int i = 0; i < size; i++) CHECK(p[0][i] == 1 && p[2][i] == 3 && p[3][i] == 4);
			vglFree(p[2]);
			vglFree(p[1]);
			vglFree(p[0]);
			vglFree(p[3]);
			EQUAL(space(), before);
		}
	}
	EQUAL(largest_block(), largest);
}

/* More blocks than the list of a frame holds */
static void many_deletions(void) {
	start();
	swap(1);
	int blocks = test_live_blocks;
	for (int frame = 0; frame < 6; frame++) {
		for (int i = 0; i < 17000; i++) vglLazyFree(vglMalloc(4));
		swap(1);
	}
	swap(FRAMES);
	EQUAL(test_live_blocks, blocks);
}

static void deletion_of_nothing(void) {
	start();
	int blocks = test_live_blocks;
	vglLazyFree(NULL);
	vglLazyFree(vglMalloc(4));
	swap(FRAMES + 1);
	EQUAL(test_live_blocks, blocks);
}

static void many_render_targets(void) {
	start();
	int targets = test_gxm.render_targets;
	for (int frame = 0; frame < 5; frame++) {
		for (int i = 0; i < 140; i++) {
			GLuint t = texture(8), f = target(t);
			glClear(GL_COLOR_BUFFER_BIT);
			glDeleteFramebuffers(1, &f);
			glDeleteTextures(1, &t);
		}
		swap(1);
	}
	swap(FRAMES);
	EQUAL(test_gxm.render_targets, targets);
}

static void framebuffer_deleted_twice(void) {
	start();
	GLuint t = texture(8), f = target(t);
	glClear(GL_COLOR_BUFFER_BIT);
	glDeleteFramebuffers(1, &f);
	glDeleteFramebuffers(1, &f);
	swap(FRAMES + 1);
}

/* With n display buffers, n - 1 finished frames can wait for the GPU */
static void waits_for_display_buffers(void) {
	vglSetDisplayBufferCount(5);
	start();
	int blocks = test_live_blocks;
	vglLazyFree(vglMalloc(4));
	swap(4);
	EQUAL(test_live_blocks, blocks + 1);
	swap(1);
	EQUAL(test_live_blocks, blocks);
	for (int i = 0; i < 20; i++) vglLazyFree(vglMalloc(4)), swap(1);
	EQUAL(test_live_blocks, blocks + 4);
}

static void display_buffer_count(void) {
	vglSetDisplayBufferCount(6);
	ERROR(GL_INVALID_VALUE);
	vglSetDisplayBufferCount(0);
	ERROR(GL_INVALID_VALUE);
	start();
}

/* The GPU still reads what was drawn, also after the buffer was mapped */
static void unmapped_buffer_stays_in_use(void) {
	start();
	glUseProgram(program());
	GLuint b = buffer(96);
	uint8_t data[96];
	memset(data, 1, 96);
	glBufferSubData(GL_ARRAY_BUFFER, 0, 96, data);
	point_to(b);
	draw();
	uint8_t *p = glMapBuffer(GL_ARRAY_BUFFER, GL_READ_ONLY);
	EQUAL(p[8], 1);
	EQUAL(glUnmapBuffer(GL_ARRAY_BUFFER), GL_TRUE);
	memset(data, 2, 96);
	glBufferSubData(GL_ARRAY_BUFFER, 0, 96, data);
	EQUAL(p[8], 1);
	draw();
	size_t before = space();
	glDeleteBuffers(1, &b);
	EQUAL(space(), before);
	swap(FRAMES + 1);
	CHECK(space() > before);
}

/* Writing into a mapped buffer changes neither earlier draws nor what is not written */
static void mapped_for_writing(void) {
	start();
	glUseProgram(program());
	GLuint b = buffer(96);
	uint8_t data[96], *old, *p;
	memset(data, 1, 96);
	glBufferSubData(GL_ARRAY_BUFFER, 0, 96, data);
	point_to(b);
	for (int i = 0; i < 5; i++) {
		draw();
		old = glMapBuffer(GL_ARRAY_BUFFER, GL_READ_ONLY);
		glUnmapBuffer(GL_ARRAY_BUFFER);
		p = i < 2 ? glMapBuffer(GL_ARRAY_BUFFER, i ? GL_WRITE_ONLY : GL_READ_WRITE) :
			(uint8_t *)glMapBufferRange(GL_ARRAY_BUFFER, 8, 8, GL_MAP_WRITE_BIT | (i == 2 ? 0 : i == 3 ? GL_MAP_INVALIDATE_RANGE_BIT : GL_MAP_UNSYNCHRONIZED_BIT)) - 8;
		EQUAL(p != old, i != 4);
		EQUAL(p[7], 1);
		EQUAL(p[16], 1);
		p[8] = 2;
		glUnmapBuffer(GL_ARRAY_BUFFER);
		ERROR(GL_NO_ERROR);
	}
}

static void buffer_without_memory(void) {
	start();
	GLuint b = buffer(96);
	GLint size;
	uint8_t data[4] = {0};
	glBufferData(GL_ARRAY_BUFFER, 200 << 20, NULL, GL_STATIC_DRAW);
	ERROR(GL_OUT_OF_MEMORY);
	glGetBufferParameteriv(GL_ARRAY_BUFFER, GL_BUFFER_SIZE, &size);
	EQUAL(size, 0);
	glBufferSubData(GL_ARRAY_BUFFER, 0, 4, data);
	ERROR(GL_INVALID_VALUE);
	glBufferData(GL_ARRAY_BUFFER, 4, data, GL_STATIC_DRAW);
	ERROR(GL_NO_ERROR);
	glDeleteBuffers(1, &b);
}

/* A deleted buffer lives on in vertex arrays that are not bound */
static void deleted_buffer_in_vertex_array(void) {
	start();
	glUseProgram(program());
	int blocks = test_live_blocks;
	size_t before = space();
	GLuint a[2], x;
	glGenVertexArrays(2, a);
	int with_arrays = test_live_blocks;
	GLuint b = buffer(96);
	glBindVertexArray(a[0]);
	point_to(b);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b);
	glBindVertexArray(a[1]);
	point_to(b);
	glDeleteBuffers(1, &b);
	EQUAL(glIsBuffer(b), GL_FALSE);
	glGetVertexAttribiv(0, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, (GLint *)&x);
	EQUAL(x, 0); /* the bound one lets go */
	glBindVertexArray(a[0]);
	draw();
	GLuint c = buffer(96);
	point_to(c); /* the index buffer is still there */
	EQUAL(test_live_blocks, with_arrays + 2);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	EQUAL(test_live_blocks, with_arrays + 1);
	glDeleteBuffers(1, &c);
	glBindVertexArray(0);
	glDeleteVertexArrays(2, a);
	swap(FRAMES + 1);
	EQUAL(test_live_blocks, blocks);
	EQUAL(space(), before);
}

static void buffer_deleted_twice(void) {
	start();
	int blocks = test_live_blocks;
	GLuint b = buffer(96);
	glBindBufferBase(GL_UNIFORM_BUFFER, 2, b);
	glDeleteBuffers(1, &b);
	glDeleteBuffers(1, &b);
	ERROR(GL_NO_ERROR);
	EQUAL(test_live_blocks, blocks);
	GLuint s[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)}, p = glCreateProgram();
	vglShaderGxpBinary(1, &s[0], block_vert, sizeof(block_vert));
	vglShaderGxpBinary(1, &s[1], arrays_frag, sizeof(arrays_frag));
	for (int i = 0; i < 2; i++) glAttachShader(p, s[i]);
	glLinkProgram(p);
	glUniformBlockBinding(p, glGetUniformBlockIndex(p, "Camera"), 2);
	glUseProgram(p);
	point_to(buffer(96));
	draw(); /* without the block */
}

static void deleted_vertex_array_lets_go(void) {
	start();
	int blocks = test_live_blocks;
	GLuint a, b = buffer(96);
	glGenVertexArrays(1, &a);
	glBindVertexArray(a);
	point_to(b);
	glBindVertexArray(0);
	glDeleteBuffers(1, &b);
	glDeleteVertexArrays(1, &a);
	swap(FRAMES + 1);
	EQUAL(test_live_blocks, blocks);
}

/* Pixels of a framebuffer whose scene has ended, but which the GPU may not have drawn yet */
static void read_after_other_scene(void) {
	start();
	uint8_t p[4];
	GLuint f = target(texture(8));
	glClear(GL_COLOR_BUFFER_BIT);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glClear(GL_COLOR_BUFFER_BIT);
	forget();
	glBindFramebuffer(GL_READ_FRAMEBUFFER, f);
	glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
	CHECK(strchr(test_gxm.log, 'F'));
	swap(FRAMES + 2);
	forget();
	glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); /* long finished */
	CHECK(!strchr(test_gxm.log, 'F'));
}

static void mipmaps_of_rendered_texture(void) {
	start();
	GLuint t = texture(16);
	target(t);
	glClear(GL_COLOR_BUFFER_BIT);
	forget();
	glGenerateMipmap(GL_TEXTURE_2D);
	const char *end = strchr(test_gxm.log, 'E'), *finish = strchr(test_gxm.log, 'F'), *scale = strchr(test_gxm.log, 'D');
	CHECK(end && finish && scale && end < finish && finish < scale);
	ERROR(GL_NO_ERROR);
}

static void mipmaps_of_drawn_texture(void) {
	start();
	GLuint p = program();
	glUseProgram(p);
	glUniform1i(glGetUniformLocation(p, "uTex"), 0);
	point_to(buffer(96));
	GLuint t = texture(64);
	texture(64); /* no room to grow */
	glBindTexture(GL_TEXTURE_2D, t);
	draw();
	size_t before = space();
	glGenerateMipmap(GL_TEXTURE_2D);
	CHECK(before - space() >= 64 * 64 * 4 * 4 / 3 - 64); /* the old one is still there */
	ERROR(GL_NO_ERROR);
	swap(FRAMES + 1);
	CHECK(before - space() < 64 * 64 * 4);
}

static void deletion_waits_for_transfer(void) {
	start();
	static const uint8_t data[16 * 16 * 4];
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_CUBE_MAP, t);
	for (int i = 0; i < 6; i++) glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
	CHECK(strchr(test_gxm.log, 'C'));
	forget();
	glDeleteTextures(1, &t);
	CHECK(strchr(test_gxm.log, 't'));
}

/* The GPU runs the code of a program until the scene is drawn */
static void program_deleted_in_scene(void) {
	start();
	int blocks = test_live_blocks, programs = test_gxm.registered;
	GLuint p = program();
	glUseProgram(p);
	point_to(buffer(96));
	int with_buffer = test_live_blocks;
	draw();
	glUseProgram(0);
	glDeleteProgram(p);
	EQUAL(test_gxm.registered, programs + 2);
	swap(FRAMES + 1);
	EQUAL(test_gxm.registered, programs);
	CHECK(test_live_blocks < with_buffer);
	p = program(); /* nothing drawn: at once */
	glDeleteProgram(p);
	EQUAL(test_gxm.registered, programs);
	EQUAL(test_live_blocks, blocks + 1);
}

static void program_replaced_in_scene(void) {
	start();
	int programs = test_gxm.registered;
	GLuint p = glCreateProgram();
	glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, names_package, sizeof(names_package));
	glClear(GL_COLOR_BUFFER_BIT);
	glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, names_package, sizeof(names_package));
	ERROR(GL_NO_ERROR);
	EQUAL(test_gxm.registered, programs + 4);
	swap(FRAMES + 1);
	EQUAL(test_gxm.registered, programs + 2);
}

static void queries(void) {
	start();
	GLuint q, r = 7;
	glEndQuery(GL_ANY_SAMPLES_PASSED);
	ERROR(GL_INVALID_OPERATION);
	glGenQueries(1, &q);
	glClear(GL_COLOR_BUFFER_BIT);
	glBeginQuery(GL_ANY_SAMPLES_PASSED, q);
	glEndQuery(GL_ANY_SAMPLES_PASSED);
	/* a loop that waits for the result must end */
	glGetQueryObjectuiv(q, GL_QUERY_RESULT_AVAILABLE, &r);
	glGetQueryObjectuiv(q, GL_QUERY_RESULT_AVAILABLE, &r);
	EQUAL(r, GL_TRUE);
	ERROR(GL_NO_ERROR);
}

static void new_resolution(void) {
	start();
	glClear(GL_COLOR_BUFFER_BIT);
	CHECK(vglSwapResolution(640, 368));
	forget();
	swap(1);
	CHECK(strchr(test_gxm.log, 'Q'));
	swap(FRAMES);
}

/* The display buffer is only borrowed: the texture gets its own memory back, also if it is deleted before the swap */
static void framebuffer_in_display_buffer(void) {
	start();
	int blocks = test_live_blocks;
	size_t before = space();
	GLuint small = texture(64), t;
	GLuint fs = target(small), f;
	EQUAL(vglUseDisplayBuffer(fs), GL_FALSE);
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 960, 544, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	f = target(t);
	void *own = vglGetTexDataPointer(GL_TEXTURE_2D), *shown[2];
	for (int i = 0; i < 2; i++) {
		EQUAL(vglUseDisplayBuffer(f), GL_TRUE);
		shown[i] = vglGetTexDataPointer(GL_TEXTURE_2D);
		CHECK(shown[i] != own);
		glClear(GL_COLOR_BUFFER_BIT);
		swap(1);
		CHECK(vglGetTexDataPointer(GL_TEXTURE_2D) == own);
	}
	CHECK(shown[0] != shown[1]);
	EQUAL(vglUseDisplayBuffer(f), GL_TRUE);
	glClear(GL_COLOR_BUFFER_BIT);
	glDeleteTextures(1, &t);
	glDeleteFramebuffers(1, &f);
	glDeleteTextures(1, &small);
	glDeleteFramebuffers(1, &fs);
	swap(FRAMES + 1);
	EQUAL(test_live_blocks, blocks);
	EQUAL(space(), before);
	ERROR(GL_NO_ERROR);
}

static void direct_drawing(void) {
	start();
	GLuint p = program(), b = buffer(96);
	static const vglVertexField fields[] = {{"aPos", SCE_GXM_ATTRIBUTE_FORMAT_F32, 4, 0}, {"aUv", SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, 16}, {"not there", SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, 16}};
	EQUAL(vglProgramVertexLayout(p, fields, 3, 24), GL_TRUE);
	GLuint t = texture(8);
	float *v = vglAlloc(96, VGL_MEM_RAM), uniforms[2][32];
	uint16_t *i = vglAlloc(12, VGL_MEM_RAM);
	for (int k = 0; k < 32; k++) uniforms[0][k] = k, uniforms[1][k] = 100 + k;
	vglDirectViewport(480, 480, 272, -272, 0.5f, 0.5f);
	int draws = test_gxm.draws;
	vglDrawProgramDirect(p, v, i, 7, uniforms[0], sizeof(uniforms[0]), uniforms[1], sizeof(uniforms[1]));
	EQUAL(test_gxm.draws, draws + 1);
	EQUAL(test_gxm.indices, 6);
	CHECK(test_gxm.vertex_stream[0] == v);
	EQUAL(((const float *)test_gxm.vertex_uniforms)[3], 3);
	vglDrawProgramDirect(p, v, i, 2, uniforms[0], sizeof(uniforms[0]), uniforms[1], sizeof(uniforms[1]));
	EQUAL(test_gxm.draws, draws + 1);
	/* copies, with a stream of their own */
	EQUAL(vglProgramVertexLayoutInstanced(p, fields, 1, 24, fields + 1, 1, 8), GL_TRUE);
	vglDrawProgramDirectInstanced(p, v, i, 7, v + 12, 5, uniforms[0], sizeof(uniforms[0]), uniforms[1], sizeof(uniforms[1]));
	EQUAL(test_gxm.draws, draws + 2);
	EQUAL(test_gxm.indices, 30);
	EQUAL(test_gxm.wrap, 6);
	CHECK(test_gxm.vertex_stream[0] == v && test_gxm.vertex_stream[1] == v + 12);
	vglDrawProgramDirectInstanced(p, v, i, 6, v + 12, 0, uniforms[0], sizeof(uniforms[0]), uniforms[1], sizeof(uniforms[1]));
	EQUAL(test_gxm.draws, draws + 2);
	/* an ordinary draw brings its own data again */
	glUseProgram(p);
	glUniform1f(glGetUniformLocation(p, "uScale"), 7);
	point_to(b);
	draw();
	CHECK(test_gxm.vertex_stream[0] != v);
	CHECK(((const float *)test_gxm.vertex_uniforms)[3] != 3);
	glDeleteTextures(1, &t);
}

static void depths_of_framebuffers(void) {
	start();
	GLuint p = program(), b = buffer(96), t[2], f[2];
	glUseProgram(p);
	point_to(b);
	glGenFramebuffers(2, f);
	for (int i = 0; i < 2; i++) {
		t[i] = texture(64);
		glBindFramebuffer(GL_FRAMEBUFFER, f[i]);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t[i], 0);
	}
	vglSetupRenderTargetScenesNum(1, 4);
	vglSetFramebufferScenesNum(f[1], 2);
	vglSetFramebufferStoreLoadMode(f[1], GL_TRUE, GL_FALSE); /* before there is a depth buffer */
	draw();
	EQUAL(test_gxm.scenes_per_frame, 2);
	EQUAL(test_gxm.depth_store, 1);
	EQUAL(test_gxm.depth_load, 0);
	int events = test_gxm.events;
	vglSetNextStoreLoadMode(f[1], GL_FALSE, GL_TRUE); /* the open scene goes on */
	draw();
	EQUAL(test_gxm.events, events);
	glFlush();
	EQUAL(test_gxm.depth_store, 0);
	EQUAL(test_gxm.depth_load, 1);
	events = test_gxm.events;
	vglSetFramebufferStoreLoadMode(f[1], GL_TRUE, GL_TRUE); /* ends it */
	draw();
	CHECK(test_gxm.events > events);
	EQUAL(test_gxm.depth_store, 1);
	glBindFramebuffer(GL_FRAMEBUFFER, f[0]);
	draw();
	EQUAL(test_gxm.scenes_per_frame, 4);
	ERROR(GL_NO_ERROR);
	vglSetFramebufferScenesNum(f[0], 9);
	ERROR(GL_INVALID_VALUE);
	vglSetFramebufferScenesNum(0, 2);
	ERROR(GL_INVALID_OPERATION);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glDeleteFramebuffers(2, f);
	glDeleteTextures(2, t);
}

static void times_of_scenes(void) {
	start();
	GLuint p = program(), b = buffer(96);
	glUseProgram(p);
	point_to(b);
	vglCallTime times[VGL_TIME_NUM];
	vglGetCallTimes(times);
	draw(); /* begins the scene, which draws the scissor test too */
	vglGetCallTimes(times);
	EQUAL(times[VGL_TIME_BEGIN_SCENE].calls, 1);
	draw(), draw(), draw();
	vglGetCallTimes(times);
	EQUAL(times[VGL_TIME_DRAW].calls, 3);
	vglGetCallTimes(times); /* only what is new */
	EQUAL(times[VGL_TIME_DRAW].calls, 0);
	glFlush();
	vglTraceScenes(GL_TRUE);
	vglTagScene(1), draw();
	vglTagScene(0x200000003ull), draw();
	glFlush();
	vglTagScene(4), draw();
	glFinish();
	GLint n;
	const vglSceneTime *s = vglGetSceneTimes(&n);
	EQUAL(n, 2);
	CHECK(s[0].tag == 0x200000003ull && s[1].tag == 4);
	EQUAL(s[0].draws, s[1].draws + 1);
	EQUAL(s[0].width, 960);
	EQUAL(s[0].height, 544);
	vglTraceScenes(GL_FALSE);
	draw(), glFinish();
	vglGetSceneTimes(&n);
	EQUAL(n, 0);
}

#define T(x) {#x, x}
const test_case memory_cases[] = {
	T(heap_realloc), T(many_deletions), T(deletion_of_nothing), T(many_render_targets), T(framebuffer_deleted_twice),
	T(waits_for_display_buffers), T(display_buffer_count), T(unmapped_buffer_stays_in_use), T(mapped_for_writing), T(buffer_without_memory),
	T(deleted_buffer_in_vertex_array), T(deleted_vertex_array_lets_go), T(buffer_deleted_twice), T(read_after_other_scene), T(mipmaps_of_rendered_texture),
	T(mipmaps_of_drawn_texture), T(deletion_waits_for_transfer), T(program_deleted_in_scene), T(program_replaced_in_scene),
	T(queries), T(new_resolution), T(framebuffer_in_display_buffer), T(direct_drawing), T(depths_of_framebuffers), T(times_of_scenes), {0}};
