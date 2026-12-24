/* Counting allocator hooks for HarfBuzz (process-wide, thread-safe counters). Each block carries its size in a
 * 16-byte header so frees can be subtracted. */
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void *rui__hb_malloc(size_t size);
void *rui__hb_calloc(size_t n, size_t size);
void *rui__hb_realloc(void *p, size_t size);
void  rui__hb_free(void *p);
size_t rui__hb_heap_bytes(void);
size_t rui__hb_heap_allocs(void);

static atomic_size_t g_bytes, g_allocs;
#define HDR 16

void *rui__hb_malloc(size_t size) {
    if (size > SIZE_MAX - HDR) return NULL;
    unsigned char *p = malloc(size + HDR);
    if (!p) return NULL;
    memcpy(p, &size, sizeof size);
    atomic_fetch_add(&g_bytes, size);
    atomic_fetch_add(&g_allocs, 1);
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
    atomic_fetch_sub(&g_bytes, size);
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
    atomic_fetch_add(&g_bytes, size);
    atomic_fetch_sub(&g_bytes, old);
    atomic_fetch_add(&g_allocs, 1);
    return n + HDR;
}
size_t rui__hb_heap_bytes(void) { return atomic_load(&g_bytes); }
size_t rui__hb_heap_allocs(void) { return atomic_load(&g_allocs); }
