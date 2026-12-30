/* What the library says about itself: capabilities, state and the last calls */
#include <string.h>
#include <vitaGL.h>
#include "test.h"

static char text[32768];
static int lines;

static void keep(const char *line) {
	CHECK(strlen(text) + strlen(line) + 2 < sizeof(text));
	strcat(strcat(text, line), "\n");
	lines++;
}

static void capabilities(void) {
	vglInit(0x800000);
	GLint n = 0;
	const vglCapability *c = vglGetCapabilities(&n);
	CHECK(n > 40);
	for (int i = 0; i < n; i++) {
		CHECK(vglGetCapability(c[i].name) == &c[i]); /* no name twice */
		CHECK(c[i].support == VGL_NATIVE || c[i].support == VGL_UNSUPPORTED || c[i].note); /* the limits are explained */
		if (!strncmp(c[i].name, "gl", 2)) { /* a function: there, or honestly not */
			int there = vglGetProcAddress(c[i].name) != NULL;
			if (c[i].support != VGL_UNSUPPORTED ? !there : there && !c[i].note) sceClibPrintf("  %s\n", c[i].name);
			CHECK(c[i].support != VGL_UNSUPPORTED ? there : !there || c[i].note); /* one that does nothing says so */
		}
	}
	CHECK(!vglGetCapability("glNothing"));
	vglPrintCapabilities(keep);
	EQUAL(lines, n + 2);
	CHECK(strstr(text, "unsupported GL_SAMPLE_ALPHA_TO_COVERAGE"));
	ERROR(GL_NO_ERROR);
}

static void state(void) {
	vglInit(0x800000);
	GLuint t, b;
	static const float p[12];
	glGenTextures(1, &t);
	glBindTexture(GL_TEXTURE_2D, t);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glGenBuffers(1, &b);
	glBindBuffer(GL_ARRAY_BUFFER, b);
	glBufferData(GL_ARRAY_BUFFER, sizeof(p), p, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, NULL);
	glEnableVertexAttribArray(0);
	glViewport(1, 2, 30, 40);
	glEnable(0x12345);
	vglPrintState(keep);
	CHECK(strstr(text, "Viewport 1 2 30 40"));
	CHECK(strstr(text, "32 x 16"));
	CHECK(strstr(text, "Attribute 0: 3 components, stride 12, buffer"));
	CHECK(strstr(text, "GL_INVALID_ENUM"));
	ERROR(GL_INVALID_ENUM); /* printing does not take the error away */
}

static void calls(void) {
	vglInit(0x800000);
	for (int i = 0; i < 3; i++) glDepthMask(GL_TRUE);
	glEnable(0x12345);
	glDisable(GL_BLEND);
	vglPrintCalls(keep);
	if (strstr(text, "HAVE_CALL_LOG")) return; /* built without */
	CHECK(strstr(text, "vglInit\n"));
	CHECK(strstr(text, "frame 0: glDepthMask x3\nframe 0: glEnable set GL_INVALID_ENUM\nframe 0: glDisable\n"));
	CHECK(!strstr(text, "vglPrintCalls"));
	for (int i = 0; i < 1000; i++) i & 1 ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
	text[0] = lines = 0;
	vglPrintCalls(keep);
	EQUAL(lines, 255);
}

static void log_callback(void) {
	vglInit(0x800000);
	vglSetLogCallback(keep);
	glEnable(0x12345);
	EQUAL(lines, 1);
	CHECK(strstr(text, "glEnable") && !strstr(text, "\n\n"));
	vglSetLogCallback(NULL);
	glEnable(0x12345);
	EQUAL(lines, 1);
}

#define T(x) {#x, x}
const test_case diagnostic_cases[] = {T(capabilities), T(state), T(calls), T(log_callback), {0}};
