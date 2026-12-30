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
 * diagnostics.c:
 * Tells an application, and whoever debugs it, what the library can do, what its state is and what has been called
 */

#include <stdarg.h>
#include "shared.h"

// Everything here must be true for the configuration it is compiled in. tests/test_diagnostics.c compares the functions
// with vglGetProcAddress
#define YES VGL_NATIVE
#define EMULATED VGL_EMULATED
#define PARTIAL VGL_PARTIAL
#define NO VGL_UNSUPPORTED
static const vglCapability capabilities[] = {
	// Shaders
	{"GXP shaders", YES, "vglShaderGxpBinary, or a shader package for glProgramBinary (docs/shader-package.md)"},
#ifdef NO_RUNTIME_COMPILER
	{"GLSL source", NO, "Built with NO_RUNTIME_COMPILER=1"},
#else
	{"GLSL source", YES, "GLSL ES 1.00 or 4.50, compiled in glLinkProgram by vita-shaderc"},
#endif
	{"glShaderBinary", PARTIAL, "Takes what vglGetShaderBinary returned, or a GXP"},
#ifdef NO_RUNTIME_COMPILER
	{"fixed function", PARTIAL, "Built with NO_RUNTIME_COMPILER=1: only shaders that are already in ux0:data/shader_cache"},
#else
	{"fixed function", EMULATED, "Generates shaders at run time"},
#endif
	{"alpha test", EMULATED, "Part of the fixed function shaders, own shaders have to discard"},
	{"glClipPlane", EMULATED, "Part of the fixed function shaders"},
	{"uniform blocks", YES, "With shaders that contain them"},
	{"vertex textures", YES, "No waiting for textures that were just rendered"},
	// Vertices
	{"GL_UNSIGNED_INT indices", YES, NULL},
	{"GL_UNSIGNED_BYTE indices", EMULATED, "Copied to 16 bit indices for every draw"},
#ifdef HAVE_FIXED_ATTRIBUTES
	{"GL_FIXED attributes", EMULATED, "Converted by the vertex shader, not for GXPs"},
#else
	{"GL_FIXED attributes", NO, "Needs HAVE_FIXED_ATTRIBUTES=1"},
#endif
	{"GL_QUADS", EMULATED, "Drawn as triangles with an index buffer"},
	{"GL_LINE_STRIP and GL_LINE_LOOP", EMULATED, "Drawn as lines with an index buffer"},
	{"glLineWidth", PARTIAL, "Whole numbers from 1 to 16"},
	{"glDrawArraysInstanced", YES, NULL},
	{"glVertexAttribDivisor", PARTIAL, "Every divisor above 1 counts as 1"},
	{"glMultiDrawElements", EMULATED, "A loop of draws"},
	{"glGenVertexArrays", YES, NULL},
	{"glMapBufferRange", YES, "Copies the buffer if the GPU still reads it"},
	// Fragments
	{"glBlendEquationSeparate", YES, "A new combination of blending, shader and target makes the driver patch the shader once"},
	{"glBlendColor", EMULATED, "A new color makes the shaders be patched once more"},
	{"glScissor", EMULATED, "Tiles are clipped by the GPU, the rest with an invisible draw for every change"},
	{"glStencilFuncSeparate", YES, NULL},
	{"glSampleCoverage", EMULATED, "An invisible draw for every change. Counts only with multisampling, as in OpenGL"},
	{"GL_SAMPLE_ALPHA_TO_COVERAGE", NO, NULL},
	{"multisampling of the display", YES, "Chosen with vglInitExtended"},
#ifdef HAVE_ACCURATE_MSAA
	{"glFramebufferTexture2DMultisample", YES, NULL},
#else
	{"glFramebufferTexture2DMultisample", NO, "Does nothing without HAVE_ACCURATE_MSAA=1"},
#endif
	{"glBeginQuery", YES, NULL},
	// Textures
	{"textures of any size", YES, "Up to 4096 x 4096"},
	{"cube maps", PARTIAL, "Without mipmaps, clamped to the edge"},
	{"3D textures", NO, NULL},
	{"half float textures", YES, NULL},
	{"DXT, RGTC", YES, NULL},
	{"PVRTC", YES, NULL},
#ifdef DISABLE_HW_ETC1
	{"ETC1", EMULATED, "Decompressed by the CPU because of SAFE_ETC1=1"},
#else
	{"ETC1", YES, "Cube maps are decompressed by the CPU"},
#endif
	{"ETC2 with alpha", EMULATED, "Decompressed by the CPU, or converted to DXT5 with glHint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST)"},
	{"ATC", EMULATED, "Decompressed by the CPU, or converted to DXT with glHint(GL_TEXTURE_COMPRESSION_HINT, GL_NICEST)"},
	{"anisotropic filtering", NO, NULL},
	{"glCompressedTexSubImage2D", YES, "Not for cube maps in ETC1, ETC2 or ATC, which are stored decompressed"},
	{"glGenerateMipmap", PARTIAL, "Only 2D textures that are not compressed. Waits if the texture was just rendered"},
	{"glCopyTexSubImage2D", EMULATED, "Read back and uploaded again by the CPU"},
	{"glBindSampler", EMULATED, "Written into the textures"},
	// Framebuffers
	{"glFramebufferTexture2D", PARTIAL, "One color attachment, level 0"},
	{"color renderbuffers", NO, "Renderbuffers hold only depth and stencil"},
	{"several color attachments", NO, "The GPU writes one color surface per scene"},
	{"glReadPixels", YES, "Waits for the GPU"},
	{"glBlitFramebuffer", EMULATED, "A draw with a texture"},
};

typedef void (*print_line)(const char *line);

static void print_to_console(const char *line) {
	sceClibPrintf("%s\n", line);
}

static void print(print_line out, const char *format, ...) {
	char line[256];
	va_list a;
	va_start(a, format);
	sceClibVsnprintf(line, sizeof(line), format, a);
	va_end(a);
	(out ? out : print_to_console)(line);
}

static const char *support_name(vglSupport support) {
	static const char *const names[] = {"unsupported", "partial", "emulated", "native"};
	return names[support];
}

static const char *error_name(GLenum error) {
	switch (error) {
	case GL_NO_ERROR:
		return "GL_NO_ERROR";
	case GL_INVALID_ENUM:
		return "GL_INVALID_ENUM";
	case GL_INVALID_VALUE:
		return "GL_INVALID_VALUE";
	case GL_INVALID_OPERATION:
		return "GL_INVALID_OPERATION";
	case GL_OUT_OF_MEMORY:
		return "GL_OUT_OF_MEMORY";
	case GL_STACK_OVERFLOW:
		return "GL_STACK_OVERFLOW";
	case GL_STACK_UNDERFLOW:
		return "GL_STACK_UNDERFLOW";
	default:
		return "another error";
	}
}

#ifdef HAVE_CALL_LOG
/*
 * gcc calls the two functions below when any function of the library starts and ends. Only the outermost function is a
 * call of the application. Other threads, such as the garbage collector, are left out.
 */
#define NO_LOG __attribute__((no_instrument_function))
#define CALL_LOG_SIZE 256 // Has to be a power of two

typedef struct {
	void *function;
	uint32_t frame;
	uint32_t repeated; // Same function again and without an error
	GLenum error;
} logged_call;
static logged_call call_log[CALL_LOG_SIZE];
static uint32_t calls_num = 0;
static int call_depth = 0;
static SceUID call_thread = 0;

// vglGetFuncName knows the functions of OpenGL. Other ones are printed as an address
#define F(x) {x, #x}
static const struct {
	void *function;
	const char *name;
} vgl_functions[] = {
	F(vglInit), F(vglInitExtended), F(vglInitWithCustomSizes), F(vglInitWithCustomThreshold), F(vglSwapBuffers),
	F(vglShaderGxpBinary), F(vglBindAttribLocation), F(vglVertexAttribPointer), F(vglVertexAttribPointerMapped),
	F(vglDrawObjects), F(vglMalloc), F(vglMemalign), F(vglAlloc), F(vglFree), F(vglMemFree), F(vglMemTotal),
	F(vglGetProcAddress), F(vglGetGxmTexture), F(vglWaitVblankStart), F(vglPrintCapabilities), F(vglPrintState), F(vglPrintCalls)};
#undef F

static NO_LOG const char *function_name(void *function) {
	for (int i = 0; i < sizeof(vgl_functions) / sizeof(*vgl_functions); i++) {
		if (vgl_functions[i].function == function) {
			return vgl_functions[i].name;
		}
	}
	return vglGetFuncName((uint32_t)function);
}

NO_LOG void __cyg_profile_func_enter(void *function, void *caller) {
	const SceUID thread = sceKernelGetThreadId();
	if (!call_thread) {
		call_thread = thread;
	}
	if (thread != call_thread || call_depth++) {
		return;
	}
	logged_call *last = &call_log[(calls_num - 1) & (CALL_LOG_SIZE - 1)];
	if (calls_num && last->function == function && last->frame == vgl_framecount && last->error == GL_NO_ERROR) {
		last->repeated++;
		return;
	}
	logged_call *call = &call_log[calls_num++ & (CALL_LOG_SIZE - 1)];
	call->function = function;
	call->frame = vgl_framecount;
	call->repeated = 0;
	call->error = GL_NO_ERROR;
}

NO_LOG void __cyg_profile_func_exit(void *function, void *caller) {
	if (sceKernelGetThreadId() == call_thread) {
		call_depth--;
	}
}

NO_LOG void log_call_error(GLenum error) {
	if (calls_num && sceKernelGetThreadId() == call_thread) {
		call_log[(calls_num - 1) & (CALL_LOG_SIZE - 1)].error = error;
	}
}
#endif

#ifdef LOG_ERRORS
void (*vgl_log_out)(const char *line) = NULL;

void vgl_log_to_callback(const char *format, ...) {
	char text[1024];
	va_list a;
	va_start(a, format);
	sceClibVsnprintf(text, sizeof(text), format, a);
	va_end(a);
	const size_t size = strlen(text);
	if (size && text[size - 1] == '\n') {
		text[size - 1] = 0;
	}
	vgl_log_out(text);
}
#endif

/*
 * ------------------------------
 * - IMPLEMENTATION STARTS HERE -
 * ------------------------------
 */

const vglCapability *vglGetCapabilities(GLint *count) {
	*count = sizeof(capabilities) / sizeof(*capabilities);
	return capabilities;
}

const vglCapability *vglGetCapability(const char *name) {
	for (int i = 0; i < sizeof(capabilities) / sizeof(*capabilities); i++) {
		if (!strcmp(capabilities[i].name, name)) {
			return &capabilities[i];
		}
	}
	return NULL;
}

void vglPrintCapabilities(void (*out)(const char *line)) {
	print(out, "vitaGL2 " VGL_GIT_HASH ", %s", glGetString(GL_VERSION));
	for (int i = 0; i < sizeof(capabilities) / sizeof(*capabilities); i++) {
		const vglCapability *c = &capabilities[i];
		print(out, "%-11s %s%s%s", support_name(c->support), c->name, c->note ? ": " : "", c->note ? c->note : "");
	}
	print(out, "Limits: textures %d, texture units %d, vertex attributes %d, color attachments 1", GXM_TEX_MAX_SIZE, TEXTURE_IMAGE_UNITS_NUM, VERTEX_ATTRIBS_NUM);
}

void vglPrintState(void (*out)(const char *line)) {
	static const char *const pools[] = {"VRAM", "RAM", "PHYCONT", "BUDGET"};
	GLint v[4];
	print(out, "Frame %u, first error since glGetError: %s", vgl_framecount, error_name(vgl_error));
	print(out, "Program %u, framebuffer 0x%X (read 0x%X), scene %s", cur_program, active_write_fb, active_read_fb, is_scene_open() ? "open" : "closed");
	print(out, "Viewport %d %d %d %d", gl_viewport.x, gl_viewport.y, gl_viewport.w, gl_viewport.h);
	print(out, "Scissor %s: %d %d %d %d", scissor_test_state ? "on" : "off", region.gl_x, region.gl_y, region.gl_w, region.gl_h);
	glGetIntegerv(GL_DEPTH_FUNC, v);
	print(out, "Depth test %s: function 0x%X, write %d", depth_test_state ? "on" : "off", v[0], depth_mask_state);
	glGetIntegerv(GL_STENCIL_FUNC, v);
	print(out, "Stencil test %s: function 0x%X, reference %d, mask 0x%X, write mask 0x%X (front)", stencil_test_state ? "on" : "off", v[0], stencil_ref_front, stencil_mask_front, stencil_mask_front_write);
	glGetIntegerv(GL_BLEND_SRC_RGB, &v[0]);
	glGetIntegerv(GL_BLEND_DST_RGB, &v[1]);
	glGetIntegerv(GL_BLEND_SRC_ALPHA, &v[2]);
	glGetIntegerv(GL_BLEND_DST_ALPHA, &v[3]);
	print(out, "Blending %s: 0x%X 0x%X, alpha 0x%X 0x%X", blend_state ? "on" : "off", v[0], v[1], v[2], v[3]);
	glGetIntegerv(GL_COLOR_WRITEMASK, v);
	print(out, "Color mask %d %d %d %d, culling %s: 0x%X, front 0x%X", v[0], v[1], v[2], v[3], cull_face_state ? "on" : "off", gl_cull_mode, gl_front_face);
	for (int i = 0; i < TEXTURE_IMAGE_UNITS_NUM; i++) {
		for (int j = 0; j < 3; j += 2) {
			const GLuint id = texture_units[i].tex_id[j];
			texture *tex = &texture_slots[id];
			if (id && tex->status == TEX_VALID) {
				uint32_t w, h;
				vglGetTexSizes(&tex->gxm_tex, &w, &h);
				print(out, "Texture unit %d, %s: name %u, %u x %u, %d mipmaps, sceGxm format 0x%X", i, j ? "cube map" : "2D", id, w, h, tex->mip_count, tex->format);
			} else if (id) {
				print(out, "Texture unit %d, %s: name %u, without an image", i, j ? "cube map" : "2D", id);
			}
		}
	}
	for (int i = 0; i < VERTEX_ATTRIBS_NUM; i++) {
		if (cur_vao->vertex_attrib_state & (1 << i)) {
			print(out, "Attribute %d: %d components, stride %d, %s 0x%X, offset or pointer 0x%X", i, cur_vao->vertex_attrib_config[i].componentCount, cur_vao->vertex_stream_config[i].stride, cur_vao->vertex_attrib_vbo[i] ? "buffer" : "memory of the application,", cur_vao->vertex_attrib_vbo[i], cur_vao->vertex_attrib_offsets[i]);
		}
	}
	for (int i = 0; i < VGL_MEM_EXTERNAL; i++) {
		print(out, "Memory %s: %u of %u KB free", pools[i], vgl_mem_get_free_space(i) / 1024, vgl_mem_get_total_space(i) / 1024);
	}
}

void vglSetLogCallback(void (*out)(const char *line)) {
#ifdef LOG_ERRORS
	vgl_log_out = out;
#endif
}

void vglPrintCalls(void (*out)(const char *line)) {
#ifdef HAVE_CALL_LOG
	const uint32_t end = calls_num - 1; // Without this call
	for (uint32_t i = end > CALL_LOG_SIZE - 1 ? end - (CALL_LOG_SIZE - 1) : 0; i != end; i++) {
		const logged_call *c = &call_log[i & (CALL_LOG_SIZE - 1)];
		const char *name = function_name(c->function);
		char address[16], times[24] = "";
		if (!name) {
			sceClibSnprintf(address, sizeof(address), "0x%08X", c->function);
		}
		if (c->repeated) {
			sceClibSnprintf(times, sizeof(times), " x%u", c->repeated + 1);
		}
		print(out, "frame %u: %s%s%s%s", c->frame, name ? name : address, times, c->error != GL_NO_ERROR ? " set " : "", c->error != GL_NO_ERROR ? error_name(c->error) : "");
	}
#else
	print(out, "The library has been built without HAVE_CALL_LOG=1, so calls are not recorded.");
#endif
}
