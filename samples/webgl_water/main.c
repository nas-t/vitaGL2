/*
 * WebGL Water for the PS Vita, drawn with vitaGL2.
 *
 * Original: http://madebyevan.com/webgl-water/, Copyright 2011 Evan Wallace, released under the MIT license.
 * All shaders are compiled on the PC with vita-shaderc, so the program contains no compiler.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/kernel/clib.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <vitaGL.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#include "../skybox_env_map/stb_image.h"

#define FOLDER "ux0:data/vglwater"
#define WIDTH 720 // the display enlarges the picture to 960 x 544
#define HEIGHT 408
#define SCREEN_WIDTH 960.0f
#define SCREEN_HEIGHT 544.0f
#define WATER_SIZE 256
#define CAUSTICS_SIZE 256
#define CAUSTICS_DETAIL 100 // squares per side of the mesh that bends the light
#define SURFACE_DETAIL 56 // and of the visible surface: pixels are expensive there, and tiny triangles draw many twice
#define RADIUS 0.25f

typedef struct { float x, y, z; } vec3;
typedef struct { GLuint program; GLint mvp, light, center, radius, eye, delta, strength, old_center, new_center; } shader;
typedef struct { GLuint vertices, indices; int count; } mesh;

static shader drop, update, normal, displace, caustics, pool, ball, above, below;
static mesh quad, light_plane, surface, cube, sphere;
static GLuint water[2], water_fb[2], caustics_tex, caustics_fb, tiles, sky;
static const vec3 light = {2 / 3.0f, 2 / 3.0f, -1 / 3.0f};
static vec3 center = {-0.4f, -0.75f, 0.2f}, old_center = {-0.4f, -0.75f, 0.2f}, velocity, eye;
static float angle_x = -25, angle_y = -200.5f, mvp[16], rotation[9];

static void say(const char *format, ...) {
	char text[256];
	va_list a;
	va_start(a, format);
	int n = vsnprintf(text, sizeof(text), format, a);
	va_end(a);
	SceUID f = sceIoOpen(FOLDER "/log.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
	if (f >= 0) {
		sceIoWrite(f, text, n < (int)sizeof(text) ? n : (int)sizeof(text) - 1);
		sceIoClose(f);
	}
}

static void fail(const char *what) {
	say("ERROR: %s\n", what);
	sceKernelExitProcess(1);
}

/* ---- loading ---- */

static GLuint load_shader(GLenum type, const char *name) {
	char path[128];
	snprintf(path, sizeof(path), "app0:shaders/%s.%s.gxp", name, type == GL_VERTEX_SHADER ? "vert" : "frag");
	SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
	if (f < 0) fail(path);
	int size = sceIoLseek32(f, 0, SCE_SEEK_END);
	sceIoLseek32(f, 0, SCE_SEEK_SET);
	void *data = malloc(size);
	sceIoRead(f, data, size);
	sceIoClose(f);
	GLuint s = glCreateShader(type);
	vglShaderGxpBinary(1, &s, data, size);
	free(data);
	return s;
}

static shader load_program(const char *name) {
	shader s;
	GLuint v = load_shader(GL_VERTEX_SHADER, name), f = load_shader(GL_FRAGMENT_SHADER, name);
	GLint ok = 0;
	s.program = glCreateProgram();
	glAttachShader(s.program, v);
	glAttachShader(s.program, f);
	glBindAttribLocation(s.program, 0, "vertex");
	glLinkProgram(s.program);
	glDeleteShader(v);
	glDeleteShader(f);
	glGetProgramiv(s.program, GL_LINK_STATUS, &ok);
	if (!ok) {
		char text[200];
		glGetProgramInfoLog(s.program, sizeof(text), NULL, text);
		say("%s: %s\n", name, text);
		fail("link");
	}
	s.mvp = glGetUniformLocation(s.program, "mvp");
	s.light = glGetUniformLocation(s.program, "light");
	s.center = glGetUniformLocation(s.program, "center");
	if (s.center == -1) s.center = glGetUniformLocation(s.program, "sphereCenter");
	s.radius = glGetUniformLocation(s.program, "radius");
	if (s.radius == -1) s.radius = glGetUniformLocation(s.program, "sphereRadius");
	s.eye = glGetUniformLocation(s.program, "eye");
	s.delta = glGetUniformLocation(s.program, "delta");
	s.strength = glGetUniformLocation(s.program, "strength");
	s.old_center = glGetUniformLocation(s.program, "oldCenter");
	s.new_center = glGetUniformLocation(s.program, "newCenter");
	glUseProgram(s.program);
	// The same texture units everywhere
	static const char *const samplers[] = {"water", "tiles", "sky", "causticTex"};
	for (int i = 0; i < 4; i++) {
		GLint at = glGetUniformLocation(s.program, samplers[i]);
		if (at != -1) glUniform1i(at, i);
	}
	GLint state = glGetUniformLocation(s.program, "state");
	if (state != -1) glUniform1i(state, 0);
	say("%s: ok\n", name);
	return s;
}

static void load_image(GLenum target, const char *name) {
	char path[128];
	int w, h, n;
	snprintf(path, sizeof(path), "app0:textures/%s.jpg", name);
	stbi_set_flip_vertically_on_load(1);
	unsigned char *p = stbi_load(path, &w, &h, &n, 4);
	if (!p) fail(path);
	glTexImage2D(target, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p);
	stbi_image_free(p);
}

static void filter(GLenum target, GLenum min, GLenum wrap) {
	glTexParameteri(target, GL_TEXTURE_MIN_FILTER, min);
	glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(target, GL_TEXTURE_WRAP_S, wrap);
	glTexParameteri(target, GL_TEXTURE_WRAP_T, wrap);
}

static void make_target(GLuint *tex, GLuint *fb, int size, GLenum type) {
	void *zero = calloc(size * size, type == GL_HALF_FLOAT_OES ? 8 : 4);
	glGenTextures(1, tex);
	glBindTexture(GL_TEXTURE_2D, *tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, size, size, 0, GL_RGBA, type, zero);
	free(zero);
	filter(GL_TEXTURE_2D, GL_LINEAR, GL_CLAMP_TO_EDGE);
	glGenFramebuffers(1, fb);
	glBindFramebuffer(GL_FRAMEBUFFER, *fb);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) fail("framebuffer");
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static mesh make_mesh(const float *v, int vertices, const uint16_t *idx, int indices) {
	mesh m = {.count = indices};
	glGenBuffers(1, &m.vertices);
	glBindBuffer(GL_ARRAY_BUFFER, m.vertices);
	glBufferData(GL_ARRAY_BUFFER, vertices * 12, v, GL_STATIC_DRAW);
	glGenBuffers(1, &m.indices);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.indices);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices * 2, idx, GL_STATIC_DRAW);
	return m;
}

static mesh make_plane(int detail) {
	int row = detail + 1, n = 0, k = 0;
	float *v = malloc(row * row * 12);
	uint16_t *idx = malloc(detail * detail * 12);
	for (int y = 0; y < row; y++)
		for (int x = 0; x < row; x++) {
			v[n++] = 2.0f * x / detail - 1;
			v[n++] = 2.0f * y / detail - 1;
			v[n++] = 0;
			if (x < detail && y < detail) {
				int i = x + y * row;
				const int t[6] = {i, i + 1, i + row, i + row, i + 1, i + row + 1};
				for (int j = 0; j < 6; j++) idx[k++] = t[j];
			}
		}
	mesh m = make_mesh(v, row * row, idx, k);
	free(v);
	free(idx);
	return m;
}

/* A cube without its top, which the shader makes from y = -1 */
static mesh make_cube(void) {
	static const uint8_t sides[5][4] = {{0, 4, 2, 6}, {1, 3, 5, 7}, {2, 6, 3, 7}, {0, 2, 1, 3}, {4, 5, 6, 7}};
	float v[20 * 3];
	uint16_t idx[30];
	int n = 0, k = 0;
	for (int s = 0; s < 5; s++) {
		static const uint8_t t[6] = {0, 1, 2, 2, 1, 3};
		for (int j = 0; j < 6; j++) idx[k++] = s * 4 + t[j];
		for (int j = 0; j < 4; j++) {
			int c = sides[s][j];
			v[n++] = c & 1 ? 1 : -1;
			v[n++] = c & 2 ? 1 : -1;
			v[n++] = c & 4 ? 1 : -1;
		}
	}
	return make_mesh(v, 20, idx, 30);
}

static mesh make_sphere(void) {
	enum { A = 48, B = 24 };
	static float v[(A + 1) * (B + 1) * 3];
	static uint16_t idx[A * B * 6];
	int n = 0, k = 0;
	for (int b = 0; b <= B; b++)
		for (int a = 0; a <= A; a++) {
			float s = sinf(b * M_PI / B), t = a * 2 * M_PI / A;
			v[n++] = s * cosf(t);
			v[n++] = cosf(b * M_PI / B);
			v[n++] = s * sinf(t);
			if (a < A && b < B) {
				int i = a + b * (A + 1);
				const int q[6] = {i, i + 1, i + A + 1, i + A + 1, i + 1, i + A + 2};
				for (int j = 0; j < 6; j++) idx[k++] = q[j];
			}
		}
	return make_mesh(v, (A + 1) * (B + 1), idx, k);
}

/* ---- drawing ---- */

static void draw(const mesh *m) {
	glBindBuffer(GL_ARRAY_BUFFER, m->vertices);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->indices);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, 0);
	glDrawElements(GL_TRIANGLES, m->count, GL_UNSIGNED_SHORT, 0);
}

static void bind(int unit, GLenum target, GLuint tex) {
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(target, tex);
}

/* Draws from the first water texture into the second and swaps them */
static void water_pass(void) {
	bind(0, GL_TEXTURE_2D, water[0]);
	glBindFramebuffer(GL_FRAMEBUFFER, water_fb[1]);
	glViewport(0, 0, WATER_SIZE, WATER_SIZE);
	draw(&quad);
	GLuint t = water[0], f = water_fb[0];
	water[0] = water[1];
	water_fb[0] = water_fb[1];
	water[1] = t;
	water_fb[1] = f;
}

static void add_drop(float x, float z, float radius, float strength) {
	glUseProgram(drop.program);
	glUniform2f(drop.center, x, z);
	glUniform1f(drop.radius, radius);
	glUniform1f(drop.strength, strength);
	water_pass();
}

static void set_scene(const shader *s) {
	glUseProgram(s->program);
	if (s->mvp != -1) glUniformMatrix4fv(s->mvp, 1, GL_FALSE, mvp);
	if (s->light != -1) glUniform3f(s->light, light.x, light.y, light.z);
	if (s->center != -1) glUniform3f(s->center, center.x, center.y, center.z);
	if (s->radius != -1) glUniform1f(s->radius, RADIUS);
	if (s->eye != -1) glUniform3f(s->eye, eye.x, eye.y, eye.z);
}

static uint32_t stage_time[4]; // of the last measured frame, in microseconds
static int measure;

static void stage(int n) {
	static uint64_t begin;
	if (!measure) return;
	glFinish();
	uint64_t now = sceKernelGetProcessTimeWide();
	if (n >= 0) stage_time[n] = now - begin;
	begin = sceKernelGetProcessTimeWide();
}

static void simulate(int steps) {
	stage(-1);
	glUseProgram(displace.program);
	glUniform3f(displace.old_center, old_center.x, old_center.y, old_center.z);
	glUniform3f(displace.new_center, center.x, center.y, center.z);
	glUniform1f(displace.radius, RADIUS);
	water_pass();
	old_center = center;
	glUseProgram(update.program);
	glUniform2f(update.delta, 1.0f / WATER_SIZE, 1.0f / WATER_SIZE);
	for (int i = 0; i < steps; i++) water_pass();
	glUseProgram(normal.program);
	glUniform2f(normal.delta, 1.0f / WATER_SIZE, 1.0f / WATER_SIZE);
	water_pass();

	// The next vertex shaders read what the pixel shaders above write, and sceGxm does not wait for that on its own
	glFinish();
	stage(0);

	bind(0, GL_TEXTURE_2D, water[0]);
	glBindFramebuffer(GL_FRAMEBUFFER, caustics_fb);
	glViewport(0, 0, CAUSTICS_SIZE, CAUSTICS_SIZE);
	glClear(GL_COLOR_BUFFER_BIT);
	set_scene(&caustics);
	draw(&light_plane);
	stage(1);
}

static void render(void) {
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, WIDTH, HEIGHT);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	bind(0, GL_TEXTURE_2D, water[0]);
	bind(1, GL_TEXTURE_2D, tiles);
	bind(2, GL_TEXTURE_CUBE_MAP, sky);
	bind(3, GL_TEXTURE_2D, caustics_tex);
	glEnable(GL_DEPTH_TEST);
	set_scene(&ball);
	draw(&sphere);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_BACK);
	set_scene(&pool);
	draw(&cube);
	stage(2);
	glCullFace(GL_FRONT);
	set_scene(&above);
	draw(&surface);
	glCullFace(GL_BACK);
	set_scene(&below);
	draw(&surface);
	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	stage(3);
}

static void multiply(float *r, const float *a, const float *b) {
	for (int c = 0; c < 4; c++)
		for (int l = 0; l < 4; l++) r[c * 4 + l] = a[l] * b[c * 4] + a[4 + l] * b[c * 4 + 1] + a[8 + l] * b[c * 4 + 2] + a[12 + l] * b[c * 4 + 3];
}

/* Perspective of 45 degrees, move (0, 0, -4), turn by -angle_x and -angle_y, move (0, 0.5, 0) */
static void set_camera(void) {
	float ax = -angle_x * M_PI / 180, ay = -angle_y * M_PI / 180;
	float cx = cosf(ax), sx = sinf(ax), cy = cosf(ay), sy = sinf(ay);
	const float r[9] = {cy, sx * sy, -cx * sy, 0, cx, sx, sy, -sx * cy, cx * cy}; // columns
	memcpy(rotation, r, sizeof(r));
	float view[16] = {r[0], r[1], r[2], 0, r[3], r[4], r[5], 0, r[6], r[7], r[8], 0, 0.5f * r[3], 0.5f * r[4], 0.5f * r[5] - 4, 1};
	const float near = 0.1f, far = 100, f = 1 / tanf(M_PI / 8);
	float projection[16] = {f * SCREEN_HEIGHT / SCREEN_WIDTH, 0, 0, 0, 0, f, 0, 0, 0, 0, (far + near) / (near - far), -1, 0, 0, 2 * far * near / (near - far), 0};
	multiply(mvp, projection, view);
	eye = (vec3){4 * r[2], 4 * r[5] - 0.5f, 4 * r[8]};
}

/* Direction from the eye through a point of the screen */
static vec3 ray_at(float x, float y) {
	float t = tanf(M_PI / 8), a = (2 * x / SCREEN_WIDTH - 1) * t * SCREEN_WIDTH / SCREEN_HEIGHT, b = (1 - 2 * y / SCREEN_HEIGHT) * t;
	const float *r = rotation;
	return (vec3){a * r[0] + b * r[1] - r[2], a * r[3] + b * r[4] - r[5], a * r[6] + b * r[7] - r[8]};
}

static float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static float clamp(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static float chance(void) { return rand() / (float)RAND_MAX; }

int main(void) {
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	sceIoMkdir("ux0:data", 0777);
	sceIoMkdir(FOLDER, 0777);
	sceIoRemove(FOLDER "/log.txt");
	say("ready\n");
	// For tests: nothing is drawn as long as this file exists, so that a debugger can attach first
	SceIoStat st;
	while (sceIoGetstat(FOLDER "/wait", &st) >= 0) sceKernelDelayThread(200 * 1000);

	vglInitExtended(0, WIDTH, HEIGHT, 8 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE);
	say("vitaGL: %s\n", glGetString(GL_VERSION));
	drop = load_program("drop");
	update = load_program("update");
	normal = load_program("normal");
	displace = load_program("displace");
	caustics = load_program("caustics");
	pool = load_program("pool");
	ball = load_program("ball");
	above = load_program("above");
	below = load_program("below");

	quad = make_plane(1);
	light_plane = make_plane(CAUSTICS_DETAIL);
	surface = make_plane(SURFACE_DETAIL);
	cube = make_cube();
	sphere = make_sphere();
	for (int i = 0; i < 2; i++) make_target(&water[i], &water_fb[i], WATER_SIZE, GL_HALF_FLOAT_OES);
	make_target(&caustics_tex, &caustics_fb, CAUSTICS_SIZE, GL_UNSIGNED_BYTE);
	glGenTextures(1, &tiles);
	glBindTexture(GL_TEXTURE_2D, tiles);
	load_image(GL_TEXTURE_2D, "tiles");
	glGenerateMipmap(GL_TEXTURE_2D);
	filter(GL_TEXTURE_2D, GL_LINEAR_MIPMAP_LINEAR, GL_REPEAT);
	glGenTextures(1, &sky);
	glBindTexture(GL_TEXTURE_CUBE_MAP, sky);
	static const char *const sides[] = {"xpos", "xneg", "ypos", "ypos", "zpos", "zneg"};
	for (int i = 0; i < 6; i++) load_image(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, sides[i]);
	filter(GL_TEXTURE_CUBE_MAP, GL_LINEAR, GL_CLAMP_TO_EDGE);
	glClearColor(0, 0, 0, 1);
	say("loaded, GL error 0x%x\n", glGetError());

	for (int i = 0; i < 20; i++) add_drop(chance() * 2 - 1, chance() * 2 - 1, 0.03f, i & 1 ? 0.01f : -0.01f);

	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
	enum { NONE, DROPS, BALL, CAMERA } drag = NONE;
	int gravity = 0, frames = 0;
	uint32_t old_buttons = 0;
	float idle = 100, show_time = 0, next_drop = 0, seconds = 0, touch_x = 0, touch_y = 0;
	vec3 hit = {0}, facing = {0};
	uint64_t last = sceKernelGetProcessTimeWide(), since = last;

	while (1) {
		uint64_t now = sceKernelGetProcessTimeWide();
		seconds = clamp((now - last) / 1e6f, 0.001f, 0.1f);
		last = now;
		idle += seconds;

		SceCtrlData pad;
		sceCtrlPeekBufferPositive(0, &pad, 1);
		uint32_t pressed = pad.buttons & ~old_buttons;
		old_buttons = pad.buttons;
		if (pressed & SCE_CTRL_START) break;
		if (pressed & SCE_CTRL_CROSS) { gravity = !gravity; velocity = (vec3){0}; idle = 0; }
		float sx = (pad.lx - 128) / 128.0f, sy = (pad.ly - 128) / 128.0f;
		if (fabsf(sx) > 0.2f || fabsf(sy) > 0.2f) {
			angle_y -= sx * 90 * seconds;
			angle_x = clamp(angle_x - sy * 60 * seconds, -89, 89);
			idle = 0;
		}
		set_camera();

		SceTouchData touch;
		sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1);
		if (touch.reportNum > 0) {
			float x = touch.report[0].x / 2.0f, y = touch.report[0].y / 2.0f;
			vec3 ray = ray_at(x, y);
			float t = -eye.y / ray.y;
			vec3 p = {eye.x + ray.x * t, 0, eye.z + ray.z * t};
			if (drag == NONE) {
				vec3 to = {eye.x - center.x, eye.y - center.y, eye.z - center.z};
				float a = dot(ray, ray), b = 2 * dot(to, ray), d = b * b - 4 * a * (dot(to, to) - RADIUS * RADIUS);
				if (d > 0) {
					float s = (-b - sqrtf(d)) / (2 * a);
					hit = (vec3){eye.x + ray.x * s, eye.y + ray.y * s, eye.z + ray.z * s};
					facing = ray_at(SCREEN_WIDTH / 2, SCREEN_HEIGHT / 2);
					drag = BALL;
				} else {
					drag = t > 0 && fabsf(p.x) < 1 && fabsf(p.z) < 1 ? DROPS : CAMERA;
				}
				touch_x = x;
				touch_y = y;
			}
			if (drag == DROPS && t > 0) {
				add_drop(p.x, p.z, 0.03f, 0.01f);
			} else if (drag == BALL) {
				vec3 d = {hit.x - eye.x, hit.y - eye.y, hit.z - eye.z};
				float s = dot(facing, d) / dot(facing, ray);
				vec3 to = {eye.x + ray.x * s, eye.y + ray.y * s, eye.z + ray.z * s};
				center.x = clamp(center.x + to.x - hit.x, RADIUS - 1, 1 - RADIUS);
				center.y = clamp(center.y + to.y - hit.y, RADIUS - 1, 10);
				center.z = clamp(center.z + to.z - hit.z, RADIUS - 1, 1 - RADIUS);
				hit = to;
				velocity = (vec3){0};
			} else if (drag == CAMERA) {
				angle_y -= (x - touch_x) * 0.4f;
				angle_x = clamp(angle_x - (y - touch_y) * 0.4f, -89, 89);
				touch_x = x;
				touch_y = y;
				set_camera();
			}
			idle = 0;
		} else {
			drag = NONE;
		}

		if (idle > 8) {
			// Nobody plays: the ball dives through the water, drops fall and the camera walks around
			show_time += seconds;
			gravity = 0;
			float to = 1 - expf(-3 * seconds);
			center.x += (0.5f * sinf(show_time * 0.45f) - center.x) * to;
			center.y += (0.45f * sinf(show_time * 0.7f) - 0.15f - center.y) * to;
			center.z += (0.5f * cosf(show_time * 0.35f) - center.z) * to;
			angle_y -= 8 * seconds;
			angle_x += (-27 + 7 * sinf(show_time * 0.2f) - angle_x) * to;
			set_camera();
			next_drop -= seconds;
			if (next_drop < 0) {
				add_drop(chance() * 1.8f - 0.9f, chance() * 1.8f - 0.9f, 0.03f + 0.03f * chance(), 0.02f);
				next_drop = 0.5f + chance();
			}
		} else if (gravity && drag != BALL) {
			// Falls, slower under water, and jumps from the ground
			float under = clamp((RADIUS - center.y) / (2 * RADIUS), 0, 1), v2 = dot(velocity, velocity), v = sqrtf(v2);
			velocity.y -= 4 * (seconds - 1.1f * seconds * under);
			if (v > 0) {
				float slower = under * seconds * v2 / v;
				velocity.x -= velocity.x * slower;
				velocity.y -= velocity.y * slower;
				velocity.z -= velocity.z * slower;
			}
			center.y += velocity.y * seconds;
			if (center.y < RADIUS - 1) {
				center.y = RADIUS - 1;
				velocity.y = fabsf(velocity.y) * 0.7f;
			}
		}

		measure = frames == 99;
		int steps = (int)(seconds * 120 + 0.5f); // 120 steps per second, whatever the frame rate is
		simulate(steps < 1 ? 1 : steps > 4 ? 4 : steps);
		render();
		vglSwapBuffers(GL_FALSE);

		if (++frames == 100) {
			now = sceKernelGetProcessTimeWide();
			GLenum error = glGetError();
			// The mean height of the water shows if the simulation is stable
			glFinish();
			bind(0, GL_TEXTURE_2D, water[0]);
			const __fp16 *texel = vglGetTexDataPointer(GL_TEXTURE_2D);
			float height = 0;
			for (int i = 0; i < WATER_SIZE * WATER_SIZE; i += 7) height += texel[i * 4];
			say("ms: simulation %.1f, caustics %.1f, pool %.1f, water %.1f, GPU clock %d\n", stage_time[0] / 1e3, stage_time[1] / 1e3,
				stage_time[2] / 1e3, stage_time[3] / 1e3, scePowerGetGpuClockFrequency());
			say("%.1f frames per second, water at %.4f, GL error 0x%x\n", frames * 1e6 / (now - since), height / (WATER_SIZE * WATER_SIZE / 7), error);
			frames = 0;
			since = last = sceKernelGetProcessTimeWide();
		}
	}
	say("end\n");
	glFinish();
	sceKernelExitProcess(0);
	return 0;
}
