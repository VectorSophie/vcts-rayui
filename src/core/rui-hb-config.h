/* Lean HarfBuzz for a UI (from the Phase II measurements): shaping, variations and outlines; no AAT, no subsetting,
 * no file I/O, no names, no colour. Compiled into vcts_rayui_core as HB_CONFIG_OVERRIDE_H. */
#define HB_MINI
#define HB_DISABLE_DEPRECATED
#define HB_NO_ATEXIT
#define HB_NO_BUFFER_MESSAGE
#define HB_NO_BUFFER_SERIALIZE
#define HB_NO_BUFFER_VERIFY
#define HB_NO_BITMAP
#define HB_NO_ERRNO
#define HB_NO_FACE_COLLECT_UNICODES
#define HB_NO_GETENV
#define HB_NO_HINTING
#define HB_NO_LAYOUT_FEATURE_PARAMS
#define HB_NO_LAYOUT_COLLECT_GLYPHS
#define HB_NO_LAYOUT_RARELY_USED
#define HB_NO_LAYOUT_UNUSED
#define HB_NO_MATH
#define HB_NO_META
#define HB_NO_MMAP
#define HB_NO_NAME
#define HB_NO_OPEN
#define HB_NO_OT_FETCH
#define HB_NO_OT_FONT_GLYPH_NAMES
#define HB_NO_SETLOCALE
#define HB_NO_STYLE
#define HB_NO_VERTICAL
#define HB_NO_COLOR
#define HB_NO_PAINT
#define HB_NO_SVG
#define HB_OPTIMIZE_SIZE
#define HB_NO_UCD_UNASSIGNED

/* HarfBuzz's heap goes through counting hooks (hbmem.c) so its use shows up in rui_stats. */
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void *rui__hb_malloc(size_t size);
void *rui__hb_calloc(size_t n, size_t size);
void *rui__hb_realloc(void *p, size_t size);
void  rui__hb_free(void *p);
#ifdef __cplusplus
}
#endif
#define hb_malloc_impl  rui__hb_malloc
#define hb_calloc_impl  rui__hb_calloc
#define hb_realloc_impl rui__hb_realloc
#define hb_free_impl    rui__hb_free
