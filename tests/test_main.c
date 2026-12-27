/* Tests of shader and program objects. Each runs in a fresh machine. */
#include <string.h>
#include "vitaGL.h"
#include "test.h"
#include "test_shaders.h"

static void start(void) {
	vglInitWithCustomSizes(0x10000, 960, 544, 32 << 20, 16 << 20, 8 << 20, 0, SCE_GXM_MULTISAMPLE_NONE);
	ERROR(GL_NO_ERROR);
}
static GLuint load(GLenum type, const void *gxp, int size) {
	GLuint s = glCreateShader(type);
	CHECK(s);
	vglShaderGxpBinary(1, &s, gxp, size);
	return s;
}
#define LOAD_VERTEX(x) load(GL_VERTEX_SHADER, x, sizeof(x))
#define LOAD_FRAGMENT(x) load(GL_FRAGMENT_SHADER, x, sizeof(x))
static GLuint link(GLuint v, GLuint f) {
	GLuint p = glCreateProgram();
	glAttachShader(p, v);
	glAttachShader(p, f);
	glLinkProgram(p);
	GLint ok = 0;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	EQUAL(ok, GL_TRUE);
	ERROR(GL_NO_ERROR);
	return p;
}

static void init(void) { start(); }

static void link_basic(void) {
	start();
	GLuint p = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag));
	GLint n;
	glGetProgramiv(p, GL_ACTIVE_ATTRIBUTES, &n);
	EQUAL(n, 2);
	CHECK(glGetAttribLocation(p, "aPos") >= 0);
	CHECK(glGetAttribLocation(p, "aUv") >= 0);
	EQUAL(glGetAttribLocation(p, "nothing"), -1);
	CHECK(glGetUniformLocation(p, "uMvp") != -1);
	CHECK(glGetUniformLocation(p, "uColour") != -1);
	CHECK(glGetUniformLocation(p, "uTex") != -1);
	EQUAL(glGetUniformLocation(p, "nothing"), -1);
}

static void uniforms_reach_gxm(void) {
	start();
	GLuint p = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag));
	glUseProgram(p);
	float m[16], c[4] = {1, 2, 3, 4};
	for (int i = 0; i < 16; i++) m[i] = i + 1;
	glUniformMatrix4fv(glGetUniformLocation(p, "uMvp"), 1, GL_FALSE, m);
	glUniform4fv(glGetUniformLocation(p, "uColour"), 1, c);
	glUniform1f(glGetUniformLocation(p, "uScale"), 0.5f);
	static const float quad[4 * 6];
	for (int i = 0; i < 2; i++) {
		glEnableVertexAttribArray(i);
	}
	glVertexAttribPointer(glGetAttribLocation(p, "aPos"), 4, GL_FLOAT, GL_FALSE, 24, quad);
	glVertexAttribPointer(glGetAttribLocation(p, "aUv"), 2, GL_FLOAT, GL_FALSE, 24, quad + 4);
	int before = test_gxm.draws;
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	ERROR(GL_NO_ERROR);
	EQUAL(test_gxm.draws, before + 1);
	const float *v = test_gxm.vertex_uniforms, *f = test_gxm.fragment_uniforms;
	CHECK(!memcmp(v, m, sizeof(m)));
	CHECK(v[16] == 0.5f);
	CHECK(!memcmp(f, c, sizeof(c)));
	CHECK(f[4] == 0.5f);
}

/* vita-shaderc places plain uniforms as std140: elements and columns are 16 bytes apart */
static void uniform_arrays(void) {
	start();
	GLuint p = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(arrays_frag));
	glUseProgram(p);
	const float w[3] = {1, 2, 3}, o[6] = {4, 5, 6, 7, 8, 9}, t[4] = {10, 11, 12, 13}, x[9] = {14, 15, 16, 17, 18, 19, 20, 21, 22};
	glUniform1fv(glGetUniformLocation(p, "uWeights"), 3, w);
	glUniform2fv(glGetUniformLocation(p, "uOffsets"), 3, o);
	glUniformMatrix2fv(glGetUniformLocation(p, "uTurn"), 1, GL_FALSE, t);
	glUniformMatrix3fv(glGetUniformLocation(p, "uMix"), 1, GL_FALSE, x);
	glUniform3f(glGetUniformLocation(p, "uTint"), 23, 24, 25);
	glUniform1i(glGetUniformLocation(p, "uCount"), 26);
	static const float corner[4 * 4];
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, corner);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	const float *f = test_gxm.fragment_uniforms;
	for (int i = 0; i < 3; i++) {
		EQUAL(f[i * 4], w[i]);
		EQUAL(f[12 + i * 4], o[i * 2]);
		EQUAL(f[13 + i * 4], o[i * 2 + 1]);
	}
	for (int i = 0; i < 2; i++) {
		EQUAL(f[24 + i * 4], t[i * 2]);
		EQUAL(f[25 + i * 4], t[i * 2 + 1]);
	}
	for (int i = 0; i < 9; i++) EQUAL(f[32 + i / 3 * 4 + i % 3], x[i]);
	EQUAL(f[44], 23);
	EQUAL(f[46], 25);
	EQUAL(((const int *)f)[47], 26);
}

static void uniform_block(void) {
	start();
	GLuint p = link(LOAD_VERTEX(block_vert), LOAD_FRAGMENT(arrays_frag));
	EQUAL(glGetUniformBlockIndex(p, "Other"), GL_INVALID_INDEX);
	GLuint block = glGetUniformBlockIndex(p, "Camera");
	CHECK(block != GL_INVALID_INDEX);
	glUniformBlockBinding(p, block, 2);
	GLuint b;
	float data[20] = {1};
	glGenBuffers(1, &b);
	glBindBuffer(GL_UNIFORM_BUFFER, b);
	glBufferData(GL_UNIFORM_BUFFER, sizeof(data), data, GL_STATIC_DRAW);
	glBindBufferBase(GL_UNIFORM_BUFFER, 2, b);
	glUseProgram(p);
	static const float corner[4 * 4];
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, corner);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	ERROR(GL_NO_ERROR);
	CHECK(test_gxm.vertex_buffer[1] && *(const float *)test_gxm.vertex_buffer[1] == 1);
}

static void first_error_stays(void) {
	start();
	glEnable(0xFFFF);
	glGenTextures(-1, NULL);
	ERROR(GL_INVALID_ENUM);
	ERROR(GL_NO_ERROR);
}

static void link_without_shaders(void) {
	start();
	GLint ok = 1;
	GLuint p = glCreateProgram();
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	EQUAL(ok, GL_FALSE);
	glAttachShader(p, LOAD_VERTEX(basic_vert));
	glLinkProgram(p);
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	EQUAL(ok, GL_FALSE);
	char log[64] = "x";
	GLint size = 0;
	glGetProgramiv(p, GL_INFO_LOG_LENGTH, &size);
	CHECK(size > 1);
	glGetProgramInfoLog(p, sizeof(log), NULL, log);
	CHECK(strstr(log, "fragment"));
}

static void info_log_is_terminated(void) {
	start();
	char log[8] = "garbage";
	GLuint p = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag));
	glGetProgramInfoLog(p, sizeof(log), NULL, log);
	EQUAL(log[0], 0);
	strcpy(log, "garbage");
	glGetShaderInfoLog(LOAD_VERTEX(basic_vert), sizeof(log), NULL, log);
	EQUAL(log[0], 0);
}

static void link_again(void) {
	start();
	GLuint v = LOAD_VERTEX(basic_vert), p = link(v, LOAD_FRAGMENT(basic_frag));
	glUseProgram(p);
	int blocks = test_live_blocks;
	for (int i = 0; i < 3; i++) glLinkProgram(p);
	EQUAL(test_live_blocks, blocks);
	GLint n;
	glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &n);
	EQUAL(n, 5);
	glGetProgramiv(p, GL_ACTIVE_ATTRIBUTES, &n);
	EQUAL(n, 2);
	glBindAttribLocation(p, 5, "aUv");
	glLinkProgram(p);
	EQUAL(glGetAttribLocation(p, "aUv"), 5);
	CHECK(glGetAttribLocation(p, "aPos") >= 0);
}

static void source_can_be_replaced(void) {
	start();
	GLuint s = glCreateShader(GL_VERTEX_SHADER);
	const char *one = "one", *two = "second";
	glShaderSource(s, 1, &one, NULL);
	int blocks = test_live_blocks;
	glShaderSource(s, 1, &two, NULL);
	EQUAL(test_live_blocks, blocks);
	char text[16];
	glGetShaderSource(s, sizeof(text), NULL, text);
	CHECK(!strcmp(text, two));
	glDeleteShader(s);
	EQUAL(test_live_blocks, blocks - 2);
}

static void delete_program_frees_all(void) {
	start();
	int blocks = test_live_blocks, programs = test_gxm.registered;
	for (int i = 0; i < 3; i++) {
		GLuint v = LOAD_VERTEX(block_vert), f = LOAD_FRAGMENT(basic_frag), p = link(v, f);
		glDeleteShader(v);
		glDeleteShader(f);
		glDeleteProgram(p);
	}
	EQUAL(test_live_blocks, blocks);
	EQUAL(test_gxm.registered, programs);
}

static void bad_names(void) {
	start();
	GLint x = 7;
	glDeleteShader(0);
	glDeleteProgram(0);
	ERROR(GL_NO_ERROR);
	glGetShaderiv(99, GL_COMPILE_STATUS, &x);
	ERROR(GL_INVALID_VALUE);
	glGetProgramiv(0, GL_LINK_STATUS, &x);
	ERROR(GL_INVALID_VALUE);
	glAttachShader(1000000, 1);
	ERROR(GL_INVALID_VALUE);
	EQUAL(x, 7);
	EQUAL(glIsProgram(0), GL_FALSE);
	EQUAL(glIsProgram(5), GL_FALSE);
	EQUAL(glIsShader(0), GL_FALSE);
}

#define T(x) {#x, x}
const test_case test_cases[] = {
	T(init), T(link_basic), T(uniforms_reach_gxm), T(uniform_arrays), T(uniform_block), T(first_error_stays),
	T(link_without_shaders), T(info_log_is_terminated), T(link_again), T(source_can_be_replaced),
	T(delete_program_frees_all), T(bad_names), {0}};
