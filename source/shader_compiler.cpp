/*
 * This file is part of vitaGL2
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation, version 3 of the License, or (at your option) any later version.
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
 * shader_compiler.cpp:
 * GLSL to GXP at run time with vita-shaderc. tools/vglpack.py does the same on the PC
 */

#include "shader_compiler.h"

#include <stdlib.h>
#include <string.h>

extern "C" void vgl_free(void *ptr);

// Adds a line to a log
static void add_message(char **log, const char *text) {
	const size_t old = *log ? strlen(*log) : 0;
	char *all = (char *)vglMalloc(old + strlen(text) + 2);
	if (!all) {
		return;
	}
	if (old) {
		memcpy(all, *log, old);
		all[old] = '\n';
	}
	strcpy(all + old + (old ? 1 : 0), text);
	if (*log) {
		vgl_free(*log);
	}
	*log = all;
}

#ifdef NO_RUNTIME_COMPILER

static GLboolean refuse(char **log) {
	add_message(log, "error: vitaGL was built with NO_RUNTIME_COMPILER=1. Shaders have to be compiled on the PC, see docs/shader-package.md");
	return GL_FALSE;
}

GLboolean translate_glsl(const char *source, const char *other, GLboolean is_fragment, translated_shader *out, char **log) {
	return refuse(log);
}

GLboolean compile_glsl(const translated_shader *in, GLboolean is_fragment, GLboolean want_types, compiled_shader *out, char **log) {
	return refuse(log);
}

GLboolean check_glsl_pair(const void *vertex, uint32_t vertex_size, const void *fragment, uint32_t fragment_size, char **log) {
	return GL_TRUE;
}

void stop_shader_compiler(void) {
}

#else

#include <exception>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <psp2/kernel/threadmgr.h>

#include <vita_shaderc/compiler.hpp>
#include <vita_shaderc/spirv/es100.hpp>

#define COMPILER_STACK (1024 * 1024) // Much more than most threads of applications have

static const std::string renamed = "vsc_es_"; // vita-shaderc puts this in front of names that are keywords of GLSL 4.50

// ---- Thread: started with the first shader ----

static SceUID thread = -1, start_sema = -1, end_sema = -1;
static const std::function<GLboolean()> *job; // NULL ends the thread
static GLboolean job_result;
static std::string job_error;

static int compiler_thread(SceSize, void *) {
	for (;;) {
		sceKernelWaitSema(start_sema, 1, NULL);
		if (!job) {
			return 0;
		}
		job_result = GL_FALSE;
		try {
			job_result = (*job)();
		} catch (const std::bad_alloc &) {
			job_error = "error: there is not enough memory for the shader compiler";
		} catch (const std::exception &e) {
			job_error = std::string("error: ") + e.what();
		} catch (...) {
			job_error = "error: the shader compiler failed";
		}
		sceKernelSignalSema(end_sema, 1);
	}
}

static GLboolean run(const std::function<GLboolean()> &f, char **log) {
	if (thread < 0) {
		start_sema = sceKernelCreateSema("vitaGL compiler start", 0, 0, 1, NULL);
		end_sema = sceKernelCreateSema("vitaGL compiler end", 0, 0, 1, NULL);
		thread = sceKernelCreateThread("vitaGL Shader Compiler", compiler_thread, sceKernelGetThreadCurrentPriority(), COMPILER_STACK, 0, 0, NULL);
		if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
			if (thread >= 0) {
				sceKernelDeleteThread(thread);
			}
			sceKernelDeleteSema(start_sema);
			sceKernelDeleteSema(end_sema);
			thread = -1;
			add_message(log, "error: the thread of the shader compiler does not start");
			return GL_FALSE;
		}
	}
	job = &f;
	job_error.clear();
	sceKernelSignalSema(start_sema, 1);
	sceKernelWaitSema(end_sema, 1, NULL);
	if (!job_error.empty()) {
		add_message(log, job_error.c_str());
	}
	return job_result;
}

void stop_shader_compiler(void) {
	if (thread < 0) {
		return;
	}
	job = NULL;
	sceKernelSignalSema(start_sema, 1);
	sceKernelWaitThreadEnd(thread, NULL, NULL);
	sceKernelDeleteThread(thread);
	sceKernelDeleteSema(start_sema);
	sceKernelDeleteSema(end_sema);
	thread = -1;
}

// ---- Text ----

static char *copy_text(const std::string &text) {
	char *out = (char *)vglMalloc(text.size() + 1);
	if (!out) {
		throw std::bad_alloc();
	}
	memcpy(out, text.c_str(), text.size() + 1);
	return out;
}

static bool is_letter(char c) {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static bool is_space(char c) {
	return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

static size_t skip_spaces(const std::string &s, size_t at) {
	while (at < s.size() && is_space(s[at])) {
		at++;
	}
	return at;
}

static std::string read_word(const std::string &s, size_t at) {
	size_t end = at;
	while (end < s.size() && is_letter(s[end])) {
		end++;
	}
	return s.substr(at, end - at);
}

// Position of a whole word, or npos
static size_t find_word(const std::string &s, const std::string &word, size_t from = 0) {
	for (size_t at = s.find(word, from); at != std::string::npos; at = s.find(word, at + 1)) {
		if ((at == 0 || !is_letter(s[at - 1])) && (at + word.size() == s.size() || !is_letter(s[at + word.size()]))) {
			return at;
		}
	}
	return std::string::npos;
}

// Comments become spaces, so that nothing in them is taken for code
static std::string without_comments(const char *source) {
	std::string s;
	for (const char *c = source; *c; c++) {
		if (c[0] == '\r' && c[1] == '\n') {
			continue;
		}
		if (c[0] == '/' && c[1] == '/') {
			while (*c && *c != '\n') {
				c++;
			}
		} else if (c[0] == '/' && c[1] == '*') {
			for (c += 2; *c && !(c[0] == '*' && c[1] == '/'); c++) {
				if (*c == '\n') {
					s += '\n';
				}
			}
			if (*c) {
				c++;
				s += ' ';
				continue;
			}
		}
		if (!*c) {
			break;
		}
		s += *c;
	}
	return s;
}

struct source_text {
	std::string text;
	bool es100;
	bool full_precision;
	std::vector<std::string> sized;
};

#ifdef HAVE_GLSL_TEXTURE_SIZE
// The size of a texture comes as a uniform, always the one of level 0
static void replace_texture_size(source_text &s) {
	for (size_t at = 0; (at = find_word(s.text, "textureSize", at)) != std::string::npos;) {
		size_t k = skip_spaces(s.text, at + 11);
		if (k >= s.text.size() || s.text[k] != '(') {
			at = k;
			continue;
		}
		const std::string name = read_word(s.text, skip_spaces(s.text, k + 1));
		int depth = 0;
		int lines = 0;
		for (; k < s.text.size(); k++) {
			lines += s.text[k] == '\n';
			depth += s.text[k] == '(' ? 1 : s.text[k] == ')' ? -1 : 0;
			if (!depth) {
				break;
			}
		}
		size_t index = 0;
		while (index < s.sized.size() && s.sized[index] != name) {
			index++;
		}
		if (index == s.sized.size()) {
			if (index == MAX_SIZED_SAMPLERS || name.size() >= sizeof(glsl_samplers_info::name)) {
				throw vsc::Error("textureSize is used with too many samplers");
			}
			s.sized.push_back(name);
		}
		const std::string replacement = "ivec2(vgl_smp" + std::to_string(index) + ")" + std::string(lines, '\n');
		s.text.replace(at, k + 1 - at, replacement);
		at += replacement.size();
	}
}
#endif

#ifdef HAVE_FIXED_ATTRIBUTES
// GL_FIXED arrives as the bits of a float. As a float they would be tiny or no number, which tells both apart
static const char unpack_functions[] =
	"float vgl_unpack(float v) { int b = floatBitsToInt(v); int e = (b >> 23) & 255; return e == 0 || e == 255 ? float(b) * (1.0 / 65536.0) : v; } "
	"vec2 vgl_unpack(vec2 v) { return vec2(vgl_unpack(v.x), vgl_unpack(v.y)); } "
	"vec3 vgl_unpack(vec3 v) { return vec3(vgl_unpack(v.x), vgl_unpack(v.y), vgl_unpack(v.z)); } "
	"vec4 vgl_unpack(vec4 v) { return vec4(vgl_unpack(v.x), vgl_unpack(v.y), vgl_unpack(v.z), vgl_unpack(v.w)); }\n";

// Behind its declaration, the name of an attribute stands for the converted value. The text is GLSL 4.50
static std::string unpack_attributes(const std::string &text) {
	std::string out;
	int line = 0; // Counts from the last #line
	int depth = 0;
	for (size_t at = 0; at < text.size();) {
		size_t end = text.find('\n', at);
		end = end == std::string::npos ? text.size() : end + 1;
		const std::string row = text.substr(at, end - at);
		out += row;
		line++;
		if (row.compare(0, 6, "#line ") == 0) {
			line = atoi(row.c_str() + 6) - 1;
		}
		std::string defines;
		if (depth == 0) {
			for (size_t k = 0; (k = find_word(row, "in", k)) != std::string::npos; k++) {
				const size_t t = skip_spaces(row, k + 2);
				const std::string type = read_word(row, t);
				const size_t n = skip_spaces(row, t + type.size());
				const std::string name = read_word(row, n);
				const size_t last = skip_spaces(row, n + name.size());
				if ((type == "float" || type == "vec2" || type == "vec3" || type == "vec4") && !name.empty() && last < row.size() && row[last] == ';') {
					defines += "#define " + name + " vgl_unpack(" + name + ")\n";
				}
			}
		}
		for (char c : row) {
			depth += c == '{' || c == '(' ? 1 : c == '}' || c == ')' ? -1 : 0;
		}
		if (row.compare(0, 9, "#version ") == 0) {
			defines = unpack_functions;
		}
		if (!defines.empty()) {
			out += defines + "#line " + std::to_string(line + 1) + "\n";
		}
		at = end;
	}
	return out;
}
#endif

// Brings a source of an application into the form that vita-shaderc takes. Line numbers stay
static source_text prepare(const char *source, bool is_fragment) {
	source_text s = {without_comments(source), true, false, {}};

	// Where declarations can start: behind #version and all #extension lines, which may stand inside of an #ifdef
	size_t place = 0;
	int place_line = 0;
	int depth = 0;
	bool open = false;
	int line = 0;
	for (size_t at = 0; at < s.text.size(); line++) {
		size_t end = s.text.find('\n', at);
		if (end == std::string::npos) {
			s.text += '\n';
			end = s.text.size() - 1;
		}
		const size_t hash = s.text.find_first_not_of(" \t", at);
		if (hash < end && s.text[hash] == '#') {
			const size_t w = s.text.find_first_not_of(" \t", hash + 1);
			const std::string word = w < end ? read_word(s.text, w) : "";
			bool counts = false;
			if (word.compare(0, 2, "if") == 0) {
				depth++;
			} else if (word == "endif") {
				depth--;
				counts = open && depth == 0;
			} else if (word == "extension") {
				counts = depth == 0;
				open = depth != 0;
			} else if (word == "version") {
				const int version = atoi(s.text.c_str() + w + 7);
				if (version >= 300 && version < 400) {
					throw vsc::Error("#version " + std::to_string(version) + " is not supported. Shaders have to be GLSL ES 1.00 or start with #version 450");
				}
				s.es100 = version < 400;
				if (s.es100) {
					s.text.replace(at, end - at, end - at, ' ');
				}
				counts = true;
			}
			if (counts) {
				open = false;
				place = end + 1;
				place_line = line + 1;
			}
		}
		at = end + 1;
	}

	// Depths and other exact values. The hint is lost in the translation
	for (size_t at = 0; !s.full_precision && (at = find_word(s.text, "highp", at)) != std::string::npos; at++) {
		s.full_precision = read_word(s.text, skip_spaces(s.text, at + 5)).compare(0, 7, "sampler") == 0;
	}

#ifdef HAVE_GLSL_TEXTURE_SIZE
	if (is_fragment) {
		replace_texture_size(s);
	}
#endif
	std::string added;
	if (is_fragment && s.es100) {
		added += "precision highp float;\n"; // Many sources forget it
		if (find_word(s.text, "gl_FragCoord") != std::string::npos) {
			// In OpenGL gl_FragCoord.y counts from the bottom, in GXPs from the top
			added += "uniform highp vec2 vgl_FragCoordFlip;\n"
				"#define gl_FragCoord vec4(gl_FragCoord.x, gl_FragCoord.y * vgl_FragCoordFlip.x + vgl_FragCoordFlip.y, gl_FragCoord.zw)\n";
		}
	}
#ifdef HAVE_FFP_SHADER_SUPPORT
	static const struct {
		const char *name, *type;
	} matrices[] = {{"ModelViewProjectionMatrix", "mat4"}, {"ModelViewMatrix", "mat4"}, {"NormalMatrix", "mat3"}};
	for (const auto &m : matrices) {
		if (find_word(s.text, std::string("gl_") + m.name) != std::string::npos) {
			added += std::string("uniform highp ") + m.type + " vgl_" + m.name + ";\n#define gl_" + m.name + " vgl_" + m.name + "\n";
		}
	}
#endif
	for (size_t i = 0; i < s.sized.size(); i++) {
		added += "uniform highp vec2 vgl_smp" + std::to_string(i) + ";\n";
	}
	if (!added.empty()) {
		s.text.insert(place, added + "#line " + std::to_string(place_line + 1) + "\n");
	}
	return s;
}

static bool contains(const std::string &s, const char *part) {
	return s.find(part) != std::string::npos;
}

// Leaves out what is taken care of here. Returns false if there is a message that must stop the shader
static bool add_messages(const std::vector<std::string> &messages, bool es100, char **log) {
	bool ok = true;
	for (const std::string &m : messages) {
		if (es100 && (contains(m, ("'" + renamed).c_str()) || contains(m, "gl_FragCoord.y counts") || contains(m, "places by name"))) {
			continue;
		}
		add_message(log, m.c_str());
		if (contains(m, "this has stopped the GPU")) {
			add_message(log, "error: the shader is refused because of the warning above");
			ok = false;
		}
	}
	return ok;
}

// ---- SPIR-V: the types, which a GXP does not have. The same as class Module in tools/vglpack.py ----

class module_types {
public:
	module_types(const std::vector<uint32_t> &words, bool es100) : es100(es100) {
		for (size_t i = 5; i < words.size() && words[i] >> 16; i += words[i] >> 16) {
			const uint32_t num = words[i] >> 16, op = words[i] & 0xFFFF;
			const uint32_t *a = &words[i + 1];
			if (op == 5) {
				names[a[0]] = (const char *)&a[1];
			} else if (op == 6) {
				members[{a[0], a[1]}] = (const char *)&a[2];
			} else if (op >= 19 && op <= 32) {
				types[a[0]] = {op, std::vector<uint32_t>(a + 1, a + num - 1)};
			} else if (op == 43) {
				constants[a[1]] = a[2];
			} else if (op == 59) {
				variables.push_back({a[1], a[0], a[2]});
			}
		}
		for (const variable &v : variables) {
			const uint32_t type = types[v.pointer].args[1];
			if (v.storage == 2) { // A uniform block
				for (size_t k = 0; k < types[type].args.size(); k++) {
					add(members[{type, (uint32_t)k}], types[type].args[k]);
				}
			} else if (v.storage <= 1 && types[type].op != 30) {
				add(names[v.id], type);
			}
		}
	}

	std::map<std::string, param_type> found;

private:
	struct type_info {
		uint32_t op;
		std::vector<uint32_t> args;
	};
	struct variable {
		uint32_t id, pointer, storage;
	};
	bool es100;
	std::map<uint32_t, std::string> names;
	std::map<std::pair<uint32_t, uint32_t>, std::string> members;
	std::map<uint32_t, type_info> types;
	std::map<uint32_t, uint32_t> constants;
	std::vector<variable> variables;

	// Structures are taken apart as in OpenGL
	void add(const std::string &name, uint32_t id) {
		const type_info *t = &types[id];
		if (t->op == 28 && types[t->args[0]].op == 30) {
			for (uint32_t k = 0; k < constants[t->args[1]]; k++) {
				add(name + "[" + std::to_string(k) + "]", t->args[0]);
			}
			return;
		} else if (t->op == 30) {
			for (size_t k = 0; k < t->args.size(); k++) {
				add(name + "." + members[{id, (uint32_t)k}], t->args[k]);
			}
			return;
		}
		param_type out = {0, 1};
		if (t->op == 28) {
			out.size = constants[t->args[1]];
			t = &types[t->args[0]];
		}
		uint32_t columns = 1, rows = 1;
		if (t->op == 24) {
			columns = t->args[1];
			t = &types[t->args[0]];
		}
		if (t->op == 23) {
			rows = t->args[1];
			t = &types[t->args[0]];
		}
		if (t->op == 27) {
			out.type = types[t->args[0]].args[1] == 3 ? GL_SAMPLER_CUBE : GL_SAMPLER_2D;
		} else if (columns > 1) {
			out.type = columns != rows ? 0 : columns == 2 ? GL_FLOAT_MAT2 : columns == 3 ? GL_FLOAT_MAT3 : GL_FLOAT_MAT4;
		} else {
			static const GLenum floats[] = {GL_FLOAT, GL_FLOAT_VEC2, GL_FLOAT_VEC3, GL_FLOAT_VEC4};
			static const GLenum ints[] = {GL_INT, GL_INT_VEC2, GL_INT_VEC3, GL_INT_VEC4};
			static const GLenum bools[] = {GL_BOOL, GL_BOOL_VEC2, GL_BOOL_VEC3, GL_BOOL_VEC4};
			if (t->op == 20 || (t->op == 21 && !t->args[1] && es100)) { // GLSL ES 1.00 has no uint, bool is stored that way
				out.type = bools[rows - 1];
			} else if (t->op == 21) {
				out.type = ints[rows - 1];
			} else if (t->op == 22) {
				out.type = floats[rows - 1];
			}
		}
		found[name.compare(0, renamed.size(), renamed) ? name : name.substr(renamed.size())] = out;
	}
};

// Gives parameters the names of the source again and tells them all. They become shorter, so there is room for them
static std::vector<std::string> restore_names(std::vector<uint8_t> &gxp) {
	const auto number = [&](size_t at) {
		uint32_t v;
		memcpy(&v, &gxp.at(at + 3) - 3, 4);
		return v;
	};
	std::vector<std::string> names;
	const uint32_t count = number(0x24), base = 0x28 + number(0x28);
	for (uint32_t i = 0; i < count; i++) {
		char *name = (char *)&gxp.at(base + 16 * i + number(base + 16 * i));
		const size_t length = strlen(name);
		if (!strncmp(name, renamed.c_str(), renamed.size())) {
			memmove(name, name + renamed.size(), length - renamed.size());
			memset(name + length - renamed.size(), 0, renamed.size());
		}
		names.push_back(name);
	}
	return names;
}

// ---- Interface ----

GLboolean translate_glsl(const char *source, const char *other, GLboolean is_fragment, translated_shader *out, char **log) {
	return run([&]() -> GLboolean {
		memset(out, 0, sizeof(*out));
		source_text mine = prepare(source, is_fragment);
		if (mine.es100) {
			vsc::Options o;
			o.name = is_fragment ? "fragment shader" : "vertex shader";
			o.stage = is_fragment ? vsc::Stage::Fragment : vsc::Stage::Vertex;
			o.es100 = true;
			if (other) {
				const source_text pair = prepare(other, !is_fragment);
				if (!pair.es100) {
					throw vsc::Error("both shaders of a program have to be written in the same version of GLSL");
				}
				o.es100_pair = pair.text;
			}
			std::vector<std::string> messages;
			try {
				mine.text = vsc::spirv::translate_es100(mine.text, o, messages);
			} catch (...) {
				add_messages(messages, true, log);
				throw;
			}
			add_messages(messages, true, log);
		}
#ifdef HAVE_FIXED_ATTRIBUTES
		if (!is_fragment) {
			mine.text = unpack_attributes(mine.text);
		}
#endif
		out->text = copy_text(mine.text);
		out->es100 = mine.es100;
		out->full_precision = mine.full_precision;
		for (const std::string &name : mine.sized) {
			strcpy(out->sized_samplers[out->sized_samplers_num++].name, name.c_str());
		}
		return GL_TRUE;
	}, log);
}

GLboolean compile_glsl(const translated_shader *in, GLboolean is_fragment, GLboolean want_types, compiled_shader *out, char **log) {
	return run([&]() -> GLboolean {
		memset(out, 0, sizeof(*out));
		vsc::Options o;
		o.name = is_fragment ? "fragment shader" : "vertex shader";
		o.stage = is_fragment ? vsc::Stage::Fragment : vsc::Stage::Vertex;
		o.relaxed = true;
		o.half = !in->full_precision;
		o.quick = true;
		vsc::Result r = vsc::compile_glsl(in->text, o);
		if (!add_messages(r.messages, in->es100, log) || !r.ok) {
			return GL_FALSE;
		}
		const std::vector<std::string> names = restore_names(r.gxp);
		void *gxp = vglMalloc(r.gxp.size());
		if (!gxp) {
			throw std::bad_alloc();
		}
		memcpy(gxp, r.gxp.data(), r.gxp.size());
		out->gxp = gxp;
		out->size = r.gxp.size();
		if (want_types) {
			module_types module(r.spirv, in->es100);
			out->types = (param_type *)vglCalloc(names.size() + 1, sizeof(param_type));
			for (size_t i = 0; out->types && i < names.size(); i++) {
				const auto t = module.found.find(names[i]);
				if (t != module.found.end()) {
					out->types[i] = t->second;
				}
			}
		}
		return GL_TRUE;
	}, log);
}

GLboolean check_glsl_pair(const void *vertex, uint32_t vertex_size, const void *fragment, uint32_t fragment_size, char **log) {
	return run([&]() -> GLboolean {
		const uint8_t *v = (const uint8_t *)vertex, *f = (const uint8_t *)fragment;
		const std::vector<std::string> problems = vsc::check_pair(std::vector<uint8_t>(v, v + vertex_size), std::vector<uint8_t>(f, f + fragment_size));
		for (const std::string &p : problems) {
			add_message(log, p.c_str());
		}
		return problems.empty();
	}, log);
}

#endif
