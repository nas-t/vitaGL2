#ifndef TEST_H
#define TEST_H
#include <stdint.h>

typedef struct { const char *name; void (*run)(void); } test_case;
extern const test_case test_cases[], memory_cases[], diagnostic_cases[], compressed_cases[];
extern int test_live_blocks; /* memory blocks from malloc that are in use */

/* What the library last told sceGxm */
typedef struct {
	int registered, draws, indices;
	int wrap; /* indices per copy of the last instanced draw */
	int scenes_per_frame; /* of the last render target */
	int depth_store, depth_load; /* of the last scene */
	int refuse; /* the registration that fails, counted from now */
	int render_targets; /* that exist */
	int blended; /* fragment programs that exist in a shader patcher with memory from the library */
	const uint64_t *code; /* of the last one */
	int events; /* number of letters in log */
	char log[256]; /* Begin and End of scenes, Finish, display queue: Swap and Q for finish, transfers: Copy, Downscale and t for finish */
	const void *vertex_uniforms, *fragment_uniforms, *vertex_stream[16], *vertex_buffer[16], *fragment_buffer[16];
} test_gxm_state;
extern test_gxm_state test_gxm;

void test_print(const char *text);
void test_exit(int code) __attribute__((noreturn));
void test_fail(const char *file, int line, const char *what) __attribute__((noreturn));
int sceClibPrintf(const char *format, ...);

#define CHECK(x) do { if (!(x)) test_fail(__FILE__, __LINE__, #x); } while (0)
#define EQUAL(a, b) do { \
	int a_ = (int)(a), b_ = (int)(b); \
	if (a_ != b_) { sceClibPrintf("  got %d (0x%X), expected %d (0x%X)\n", a_, a_, b_, b_); test_fail(__FILE__, __LINE__, #a " == " #b); } \
} while (0)
#define ERROR(x) EQUAL(glGetError(), x)
#endif
