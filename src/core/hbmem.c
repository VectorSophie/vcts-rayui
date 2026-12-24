/* Counting allocator hooks for HarfBuzz (process-wide, thread-safe counters). Each block carries its size in a
 * 16-byte header so frees can be subtracted. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void *rui__hb_malloc(size_t size);
void *rui__hb_calloc(size_t n, size_t size);
void *rui__hb_realloc(void *p, size_t size);
void  rui__hb_free(void *p);
size_t rui__hb_heap_bytes(void);
size_t rui__hb_heap_allocs(void);

/* counters shared by every thread that shapes text; MSVC's C mode has no <stdatomic.h> without a flag */
#if defined(_MSC_VER)
#include <intrin.h>
typedef volatile __int64 counter;
#define ADD(c, n) _InterlockedExchangeAdd64(&(c), (__int64)(n))
#define GET(c) ((size_t)_InterlockedOr64(&(c), 0))
#else
typedef size_t counter;
#define ADD(c, n) __atomic_fetch_add(&(c), (size_t)(n), __ATOMIC_RELAXED)
#define GET(c) __atomic_load_n(&(c), __ATOMIC_RELAXED)
#endif
static counter g_bytes, g_allocs;
#define HDR 16

void *rui__hb_malloc(size_t size) {
    if (size > SIZE_MAX - HDR) return NULL;
    unsigned char *p = malloc(size + HDR);
    if (!p) return NULL;
    memcpy(p, &size, sizeof size);
    ADD(g_bytes, size);
    ADD(g_allocs, 1);
    return p + HDR;
}
void *rui__hb_calloc(size_t n, size_t size) {
    if (size && n > (SIZE_MAX - HDR) / size) return NULL;
    void *p = rui__hb_malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}
void rui__hb_free(void *q) {
    if (!q) return;
    unsigned char *p = (unsigned char *)q - HDR;
    size_t size;
    memcpy(&size, p, sizeof size);
    ADD(g_bytes, -(intptr_t)size);
    free(p);
}
void *rui__hb_realloc(void *q, size_t size) {
    if (!q) return rui__hb_malloc(size);
    if (!size) { rui__hb_free(q); return NULL; }
    unsigned char *p = (unsigned char *)q - HDR;
    size_t old;
    memcpy(&old, p, sizeof old);
    if (size > SIZE_MAX - HDR) return NULL;
    unsigned char *n = realloc(p, size + HDR);
    if (!n) return NULL;
    memcpy(n, &size, sizeof size);
    ADD(g_bytes, size);
    ADD(g_bytes, -(intptr_t)old);
    ADD(g_allocs, 1);
    return n + HDR;
}
size_t rui__hb_heap_bytes(void) { return GET(g_bytes); }
size_t rui__hb_heap_allocs(void) { return GET(g_allocs); }
