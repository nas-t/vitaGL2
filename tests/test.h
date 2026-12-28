#ifndef TEST_H
#define TEST_H
#include <stdint.h>

typedef struct { const char *name; void (*run)(void); } test_case;
extern const test_case test_cases[];
extern int test_live_blocks; /* memory blocks from malloc that are in use */

/* What the library last told sceGxm */
typedef struct {
	int registered, draws, indices;
	int refuse; /* the registration that fails, counted from now */
	const void *vertex_uniforms, *fragment_uniforms, *vertex_buffer[16], *fragment_buffer[16];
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
