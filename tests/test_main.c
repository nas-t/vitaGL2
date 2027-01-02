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

static void program_binary(void) {
	start();
	static char data[4096];
	GLuint p = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag));
	glBindAttribLocation(p, 7, "aPos");
	glLinkProgram(p);
	GLint size = 0;
	GLsizei written = 0;
	GLenum format;
	glGetProgramiv(p, GL_PROGRAM_BINARY_LENGTH, &size);
	CHECK(size > 0 && size <= sizeof(data));
	glGetProgramBinary(p, sizeof(data), &written, &format, data);
	EQUAL(written, size);
	int blocks = test_live_blocks;
	GLuint q = glCreateProgram();
	glProgramBinary(q, format, data, written);
	glProgramBinary(q, format, data, written);
	ERROR(GL_NO_ERROR);
	EQUAL(glGetAttribLocation(q, "aPos"), 7);
	CHECK(glGetUniformLocation(q, "uMvp") != -1);
	glDeleteProgram(q);
	EQUAL(test_live_blocks, blocks);
}

static int linked(GLuint p) {
	GLint x;
	glGetProgramiv(p, GL_LINK_STATUS, &x);
	return x;
}

/* names have no fixed number, and programs stay usable while the tables get longer */
static void many_programs(void) {
	start();
	static GLuint p[1000], s[3000];
	GLuint first = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag));
	GLint location = glGetUniformLocation(first, "uMvp");
	for (int i = 0; i < 1000; i++) p[i] = glCreateProgram();
	for (int i = 0; i < 3000; i++) s[i] = glCreateShader(GL_VERTEX_SHADER);
	ERROR(GL_NO_ERROR);
	CHECK(p[999] && p[999] != p[998] && glIsProgram(p[0]) && glIsProgram(p[999]));
	CHECK(s[2999] && s[2999] != s[2998] && glIsShader(s[0]) && glIsShader(s[2999]));
	EQUAL(linked(first), GL_TRUE);
	EQUAL(glGetUniformLocation(first, "uMvp"), location);
	EQUAL(glIsProgram(1000000), GL_FALSE);
	EQUAL(glIsShader(1000000), GL_FALSE);
	/* a free name gets used again */
	glDeleteProgram(p[500]);
	glDeleteShader(s[500]);
	EQUAL(glIsProgram(p[500]), GL_FALSE);
	EQUAL(glCreateProgram(), p[500]);
	EQUAL(glCreateShader(GL_VERTEX_SHADER), s[500]);
	ERROR(GL_NO_ERROR);
}

static void package(void) {
	start();
	int blocks = test_live_blocks, programs = test_gxm.registered;
	GLuint p = glCreateProgram();
	glBindAttribLocation(p, 5, "sample");
	/* packages may lie at any address */
	static char moved[sizeof(names_package) + 1];
	memcpy(moved + 1, names_package, sizeof(names_package));
	glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, moved + 1, sizeof(names_package));
	ERROR(GL_NO_ERROR);
	EQUAL(linked(p), GL_TRUE);
	EQUAL(glGetAttribLocation(p, "sample"), 5);
	static const struct { const char *name; GLenum type; GLint size; } uniforms[] = {
		{"mvp", GL_FLOAT_MAT4, 1}, {"turn", GL_FLOAT_MAT3, 1}, {"vgl_FragCoordFlip", GL_FLOAT_VEC2, 1},
		{"lamps[0].color", GL_FLOAT_VEC3, 1}, {"lamps[0].power", GL_FLOAT, 1}, {"lamps[1].color", GL_FLOAT_VEC3, 1}, {"lamps[1].power", GL_FLOAT, 1},
		{"small", GL_FLOAT_MAT2, 1}, {"weights", GL_FLOAT, 3}, {"on", GL_BOOL, 1}, {"grid", GL_INT_VEC2, 1},
		{"texture", GL_SAMPLER_2D, 1}, {"sky", GL_SAMPLER_CUBE, 1}}, attributes[] = {{"place", GL_FLOAT_VEC2, 1}, {"sample", GL_FLOAT_VEC4, 1}};
	GLint n, size;
	GLenum type;
	char name[64];
	glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &n);
	EQUAL(n, 13);
	for (int i = 0; i < n; i++) {
		glGetActiveUniform(p, i, sizeof(name), NULL, &size, &type, name);
		CHECK(!strcmp(name, uniforms[i].name));
		EQUAL(type, uniforms[i].type);
		EQUAL(size, uniforms[i].size);
		CHECK(glGetUniformLocation(p, name) != -1);
	}
	glGetProgramiv(p, GL_ACTIVE_ATTRIBUTES, &n);
	EQUAL(n, 2);
	for (int i = 0; i < n; i++) {
		glGetActiveAttrib(p, i, sizeof(name), NULL, &size, &type, name);
		CHECK(!strcmp(name, attributes[i].name));
		EQUAL(type, attributes[i].type);
	}
	/* only as many values as the type has */
	glUseProgram(p);
	float in[4] = {1, 2, 3, 4}, out[5] = {0, 0, 0, 0, 9};
	glUniformMatrix2fv(glGetUniformLocation(p, "small"), 1, GL_FALSE, in);
	glGetUniformfv(p, glGetUniformLocation(p, "small"), out);
	CHECK(!memcmp(in, out, sizeof(in)));
	CHECK(out[4] == 9);
	glUniform1fv(glGetUniformLocation(p, "weights"), 3, in);
	out[1] = 9;
	glGetUniformfv(p, glGetUniformLocation(p, "weights"), out);
	CHECK(out[0] == 1 && out[1] == 9);
	ERROR(GL_NO_ERROR);
	glUseProgram(0);
	glDeleteProgram(p);
	EQUAL(test_live_blocks, blocks);
	EQUAL(test_gxm.registered, programs);
}

static void refused(GLuint p, const void *data, int size, const char *reason) {
	char text[256];
	GLint n;
	glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, data, size);
	ERROR(GL_NO_ERROR);
	EQUAL(linked(p), GL_FALSE);
	glGetProgramInfoLog(p, sizeof(text), NULL, text);
	if (!strstr(text, reason)) {
		test_print(text);
	}
	CHECK(strstr(text, reason));
	glGetProgramiv(p, GL_INFO_LOG_LENGTH, &n);
	EQUAL(n, strlen(text) + 1);
}

static void bad_packages(void) {
	start();
	int blocks = test_live_blocks, programs = test_gxm.registered;
	static unsigned char data[sizeof(names_package)];
	const int size = sizeof(data);
	GLuint p = glCreateProgram();
#define FRESH() memcpy(data, names_package, size)
	refused(p, basic_vert, sizeof(basic_vert), "no shader package");
	refused(p, NULL, 0, "no shader package");
	refused(p, names_package, 3, "no shader package");
	refused(p, names_package, 50, "cut off");
	refused(p, names_package, size - 1, "bytes, but");
	FRESH(), data[4] = 2;
	refused(p, data, size, "format 2.0, this vitaGL2 reads format 1");
	/* a changed bit is found wherever it is */
	for (int i = 16; i < size; i += 97) {
		FRESH(), data[i] ^= 4;
		refused(p, data, size, "damaged");
	}
	test_gxm.refuse = 1;
	refused(p, names_package, size, "sceGxm refuses the vertex shader");
	test_gxm.refuse = 2;
	refused(p, names_package, size, "sceGxm refuses the fragment shader");
	test_gxm.refuse = 0;
	EQUAL(test_gxm.registered, programs);
	/* a good one repairs the program, and a bad one after it does not take away what is in use */
	glProgramBinary(p, GL_PROGRAM_PACKAGE_VGL, names_package, size);
	EQUAL(linked(p), GL_TRUE);
	refused(p, names_package, 50, "cut off");
	CHECK(glGetUniformLocation(p, "mvp") != -1);
	glProgramBinary(p, 0, names_package, size); /* known by its content */
	EQUAL(linked(p), GL_TRUE);
	glDeleteProgram(p);
	EQUAL(test_live_blocks, blocks);
	EQUAL(test_gxm.registered, programs);
}

static void detach(void) {
	start();
	GLuint v = LOAD_VERTEX(basic_vert), f = LOAD_FRAGMENT(basic_frag), p = link(v, f);
	int blocks = test_live_blocks;
	GLuint list[4];
	GLsizei n;
	GLint x;
	glDetachShader(p, v);
	glDetachShader(p, f);
	glDeleteShader(v);
	glDeleteShader(f);
	ERROR(GL_NO_ERROR);
	/* the program keeps running */
	EQUAL(test_live_blocks, blocks);
	CHECK(glGetUniformLocation(p, "uMvp") != -1);
	glUseProgram(p);
	ERROR(GL_NO_ERROR);
	glGetAttachedShaders(p, 4, &n, list);
	EQUAL(n, 0);
	glGetProgramiv(p, GL_ATTACHED_SHADERS, &x);
	EQUAL(x, 0);
	glDetachShader(p, v);
	ERROR(GL_INVALID_OPERATION);
	glDeleteProgram(p);
	EQUAL(glIsShader(v), GL_FALSE);
	EQUAL(glIsShader(f), GL_FALSE);
}

static void link_with_other_shader(void) {
	start();
	GLuint v = LOAD_VERTEX(basic_vert), f = LOAD_FRAGMENT(basic_frag), g = LOAD_FRAGMENT(arrays_frag), p = link(v, f);
	int blocks = test_live_blocks;
	glDetachShader(p, f);
	glAttachShader(p, g);
	CHECK(glGetUniformLocation(p, "uColour") != -1);
	glLinkProgram(p);
	EQUAL(glGetUniformLocation(p, "uColour"), -1);
	CHECK(glGetUniformLocation(p, "uTint") != -1);
	glDetachShader(p, g);
	glAttachShader(p, f);
	glLinkProgram(p);
	CHECK(glGetUniformLocation(p, "uColour") != -1);
	EQUAL(test_live_blocks, blocks);
	/* a failed link leaves the program as it was */
	glDetachShader(p, f);
	glLinkProgram(p);
	GLint ok = 1;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	EQUAL(ok, GL_FALSE);
	CHECK(glGetUniformLocation(p, "uColour") != -1);
	ERROR(GL_NO_ERROR);
}

static void read_uniforms(void) {
	start();
	GLuint p = link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag));
	glUseProgram(p);
	GLfloat c[4];
	GLint n[4];
	glUniform4f(glGetUniformLocation(p, "uColour"), 1.25f, -2.75f, 3, 4);
	glGetUniformfv(p, glGetUniformLocation(p, "uColour"), c);
	CHECK(c[0] == 1.25f && c[1] == -2.75f && c[2] == 3 && c[3] == 4);
	glGetUniformiv(p, glGetUniformLocation(p, "uColour"), n);
	EQUAL(n[0], 1);
	EQUAL(n[1], -3);
	glUniform1i(glGetUniformLocation(p, "uTex"), 3);
	glGetUniformiv(p, glGetUniformLocation(p, "uTex"), n);
	EQUAL(n[0], 3);
	ERROR(GL_NO_ERROR);
	glGetUniformfv(p, -1, c);
	ERROR(GL_INVALID_OPERATION);
}

static void buffer_names(void) {
	start();
	GLuint b[3];
	GLint bound;
	EQUAL(glIsBuffer(0), GL_FALSE);
	EQUAL(glIsBuffer(12345), GL_FALSE);
	int blocks = test_live_blocks;
	glGenBuffers(3, b);
	for (int i = 0; i < 3; i++) EQUAL(glIsBuffer(b[i]), GL_TRUE);
	glBindBuffer(GL_ARRAY_BUFFER, b[1]);
	glDeleteBuffers(1, &b[1]);
	EQUAL(glIsBuffer(b[1]), GL_FALSE);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &bound);
	EQUAL(bound, 0);
	EQUAL(glIsBuffer(b[0]), GL_TRUE);
	EQUAL(glIsBuffer(b[2]), GL_TRUE);
	glDeleteBuffers(1, &b[0]);
	glDeleteBuffers(1, &b[2]);
	EQUAL(test_live_blocks, blocks);
}

static void texture_parameters(void) {
	start();
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	static const GLint filters[] = {GL_NEAREST, GL_LINEAR, GL_NEAREST_MIPMAP_NEAREST, GL_LINEAR_MIPMAP_NEAREST, GL_NEAREST_MIPMAP_LINEAR, GL_LINEAR_MIPMAP_LINEAR};
	static const GLint wraps[] = {GL_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT};
	GLint x;
	GLfloat y;
	for (int i = 0; i < 6; i++) {
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filters[i]);
		glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &x);
		EQUAL(x, filters[i]);
	}
	for (int i = 0; i < 3; i++) {
		y = wraps[i];
		glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &y);
		glGetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &y);
		EQUAL(y, wraps[i]);
	}
	ERROR(GL_NO_ERROR);
	glGetTexParameteriv(GL_TEXTURE_2D, 0x1234, &x);
	ERROR(GL_INVALID_ENUM);
}

/* OES_texture_half_float: the internal format is GL_RGBA, only the type says how the numbers are stored */
static void half_float_texture(void) {
	start();
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	static unsigned short data[8 * 8 * 4];
	for (int i = 0; i < 8 * 8 * 4; i++) data[i] = 0xBC00 + i;
	static const GLint formats[] = {GL_RGBA, GL_RGBA16F};
	for (int i = 0; i < 2; i++) {
		glTexImage2D(GL_TEXTURE_2D, 0, formats[i], 8, 8, 0, GL_RGBA, GL_HALF_FLOAT_OES, data);
		ERROR(GL_NO_ERROR);
		CHECK(!memcmp(vglGetTexDataPointer(GL_TEXTURE_2D), data, sizeof(data)));
	}
}

static void own_mipmap_levels(void) {
	start();
	GLuint t;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	static unsigned char data[16 * 4 * 4];
	for (int level = 0, w = 16, h = 4; level < 5; level++) { // Down to 1x1 although the height is 1 already at level 2
		memset(data, level + 1, sizeof(data));
		glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
		ERROR(GL_NO_ERROR);
		w = w > 1 ? w / 2 : 1;
		h = h > 1 ? h / 2 : 1;
	}
	const unsigned char *p = vglGetTexDataPointer(GL_TEXTURE_2D);
	static const int sizes[5] = {16 * 4 * 4, 8 * 2 * 4, 8 * 4, 8 * 4, 8 * 4};
	for (int level = 0; level < 5; level++) {
		EQUAL(p[0], level + 1);
		p += sizes[level];
	}
}

static void unpack_alignment(void) {
	start();
	GLuint t;
	GLint x;
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	static const unsigned char data[8] = {1, 2, 3, 9, 4, 5, 6, 9};
	const unsigned char *p;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &x);
	EQUAL(x, 4);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 3, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
	p = vglGetTexDataPointer(GL_TEXTURE_2D);
	EQUAL(p[2], 3);
	EQUAL(p[8], 4);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 3, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
	p = vglGetTexDataPointer(GL_TEXTURE_2D);
	EQUAL(p[8], 9);
	EQUAL(p[9], 4);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 3, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE, data);
	EQUAL(((const unsigned char *)vglGetTexDataPointer(GL_TEXTURE_2D))[8], 4);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 3, 2, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, data); // With conversion
	p = vglGetTexDataPointer(GL_TEXTURE_2D);
	EQUAL(p[8 * 4], 4);
	ERROR(GL_NO_ERROR);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 3);
	ERROR(GL_INVALID_VALUE);
}

static void renderbuffer_parameters(void) {
	start();
	GLuint r;
	GLint x;
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 4, 4);
	ERROR(GL_INVALID_OPERATION);
	glGenRenderbuffers(1, &r);
	glBindRenderbuffer(GL_RENDERBUFFER, r);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, 320, 200);
	glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &x);
	EQUAL(x, 320);
	glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_INTERNAL_FORMAT, &x);
	EQUAL(x, GL_DEPTH24_STENCIL8);
	glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_STENCIL_SIZE, &x);
	EQUAL(x, 8);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 320, 200);
	glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_STENCIL_SIZE, &x);
	EQUAL(x, 0);
	ERROR(GL_NO_ERROR);
}

static void precision(void) {
	start();
	GLint range[2], bits;
	glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, range, &bits);
	EQUAL(range[0], 127);
	EQUAL(bits, 23);
	ERROR(GL_NO_ERROR);
	glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_FLOAT, range, &bits);
	ERROR(GL_INVALID_ENUM);
}

/* Shaders in GLSL ES 1.00, compiled with vita-shaderc --es100 --pair */
static void es100_shaders(void) {
	start();
	GLuint p = glCreateProgram();
	glAttachShader(p, LOAD_VERTEX(es_vert));
	glAttachShader(p, LOAD_FRAGMENT(es_frag));
	glBindAttribLocation(p, 0, "aUv");
	glBindAttribLocation(p, 1, "aPos");
	glLinkProgram(p);
	EQUAL(glGetAttribLocation(p, "aUv"), 0);
	EQUAL(glGetAttribLocation(p, "aPos"), 1);
	glUseProgram(p);
	float m[16], turn[4] = {1, 2, 3, 4}, w[3] = {5, 6, 7};
	for (int i = 0; i < 16; i++) m[i] = i + 1;
	glUniformMatrix4fv(glGetUniformLocation(p, "uMvp"), 1, GL_FALSE, m);
	glUniformMatrix2fv(glGetUniformLocation(p, "uTurn"), 1, GL_FALSE, turn);
	glUniform1fv(glGetUniformLocation(p, "uWeights"), 3, w);
	GLint base = glGetUniformLocation(p, "uBase"), light = glGetUniformLocation(p, "uLight"), unit;
	CHECK(base != -1 && light != -1 && base != light);
	glUniform1i(base, 0);
	glUniform1i(light, 1);
	glGetUniformiv(p, light, &unit);
	EQUAL(unit, 1);
	static const GLubyte texel[4];
	GLuint t[2];
	glGenTextures(2, t);
	for (int i = 0; i < 2; i++) {
		glActiveTexture(GL_TEXTURE0 + i);
		glBindTexture(GL_TEXTURE_2D, t[i]);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, texel);
	}
	static const float quad[4 * 5];
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 20, quad);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 20, quad + 3);
	int before = test_gxm.draws;
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	ERROR(GL_NO_ERROR);
	EQUAL(test_gxm.draws, before + 1);
	const float *v = test_gxm.vertex_uniforms, *f = test_gxm.fragment_uniforms;
	CHECK(!memcmp(v, m, sizeof(m)));
	CHECK(v[16] == 1 && v[17] == 2 && v[20] == 3 && v[21] == 4);
	CHECK(f[0] == 5 && f[4] == 6 && f[8] == 7);
}

/* Clears the mask of some samples with one strip for each column of pixels */
static void sample_coverage(void) {
	vglInitWithCustomSizes(0x10000, 960, 544, 32 << 20, 16 << 20, 8 << 20, 0, SCE_GXM_MULTISAMPLE_4X);
	glUseProgram(link(LOAD_VERTEX(basic_vert), LOAD_FRAGMENT(basic_frag)));
	static const float quad[4 * 6];
	for (int i = 0; i < 2; i++) {
		glEnableVertexAttribArray(i);
		glVertexAttribPointer(i, 2, GL_FLOAT, GL_FALSE, 24, quad);
	}
	GLint n;
	GLfloat v;
	glGetIntegerv(GL_SAMPLES, &n);
	EQUAL(n, 4);
	glSampleCoverage(0.5f, GL_TRUE);
	glClear(GL_COLOR_BUFFER_BIT);
	int before = test_gxm.draws;
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.draws, before + 1); /* not enabled */
	glEnable(GL_SAMPLE_COVERAGE);
	CHECK(glIsEnabled(GL_SAMPLE_COVERAGE));
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.draws, before + 3);
	glSampleCoverage(0.5f, GL_TRUE);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.draws, before + 4); /* nothing changed */
	glClear(GL_COLOR_BUFFER_BIT);
	EQUAL(test_gxm.draws, before + 4);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.draws, before + 6); /* the clear had switched it off */
	glSampleCoverage(7, GL_FALSE);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.draws, before + 7); /* all samples: no strips */
	glGetFloatv(GL_SAMPLE_COVERAGE_VALUE, &v);
	CHECK(v == 1);
	glGetIntegerv(GL_SAMPLE_COVERAGE_INVERT, &n);
	EQUAL(n, 0);
	ERROR(GL_NO_ERROR);
}

/* The instruction that blends jumps to instructions of our own. What these calculate is tested on the Vita */
static void constant_blend(void) {
	start();
	GLuint v = LOAD_VERTEX(basic_vert), f = LOAD_FRAGMENT(basic_frag), p = link(v, f);
	glUseProgram(p);
	static const float quad[4 * 6];
	for (int i = 0; i < 2; i++) {
		glEnableVertexAttribArray(i);
		glVertexAttribPointer(i, 2, GL_FLOAT, GL_FALSE, 24, quad);
	}
	glBlendColor(0.25f, 0.5f, 2, -1);
	GLfloat c[4];
	glGetFloatv(GL_BLEND_COLOR, c);
	CHECK(c[0] == 0.25f && c[1] == 0.5f && c[2] == 1 && c[3] == 0);
	glBlendFunc(GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA);
	GLint n;
	glGetIntegerv(GL_BLEND_SRC_RGB, &n);
	EQUAL(n, GL_CONSTANT_COLOR);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &n);
	EQUAL(n, GL_ONE_MINUS_CONSTANT_ALPHA);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.blended, 0); /* not enabled */
	glEnable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.blended, 1);
	const uint64_t *code = test_gxm.code;
	CHECK(code[4] == (0xF800004000000000ull | (8 - 4))); /* behind the program, which ends at a multiple of 16 bytes */
	int end = 8;
	while (code[end] != 0xF884014000000000ull) {
		CHECK(code[end] >> 55 & 1);
		CHECK(++end < 8 + 48);
	}
	CHECK(end > 12);

	/* Only what matters needs another program */
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glDisable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glEnable(GL_BLEND);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.blended, 1);
	glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBlendColor(1, 1, 1, 0);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.blended, 2);
	glBlendColor(1, 1, 1, 1);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.blended, 3);
	glBlendEquation(GL_MAX); /* does not use the factors */
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	EQUAL(test_gxm.blended, 3);
	glBlendEquation(GL_FUNC_ADD);

	/* Always new colors do not fill the memory */
	for (int i = 0; i < 1000; i++) {
		glBlendColor(0, 0, 0, i / 1000.0f);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		CHECK((test_gxm.code[4] >> 32) == 0xF8000040);
		vglSwapBuffers(GL_FALSE);
		CHECK(test_gxm.blended < 50);
	}
	CHECK(test_gxm.blended > 10);
	ERROR(GL_NO_ERROR);

	/* They go together with the shader */
	glUseProgram(0);
	glDeleteProgram(p);
	glDeleteShader(v);
	glDeleteShader(f);
	for (int i = 0; i < 10; i++) vglSwapBuffers(GL_FALSE);
	EQUAL(test_gxm.blended, 0);
	glBlendFunc(GL_CONSTANT_ALPHA, 0x8006);
	ERROR(GL_INVALID_ENUM);
}

#define T(x) {#x, x}
const test_case test_cases[] = {
	T(init), T(link_basic), T(uniforms_reach_gxm), T(uniform_arrays), T(uniform_block), T(first_error_stays),
	T(link_without_shaders), T(info_log_is_terminated), T(link_again), T(source_can_be_replaced),
	T(delete_program_frees_all), T(bad_names), T(program_binary), T(many_programs), T(package), T(bad_packages), T(detach), T(link_with_other_shader),
	T(read_uniforms), T(buffer_names), T(texture_parameters), T(renderbuffer_parameters), T(precision),
	T(es100_shaders), T(half_float_texture), T(own_mipmap_levels), T(unpack_alignment), T(sample_coverage), T(constant_blend), {0}};
