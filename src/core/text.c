/* Fonts and text: HarfBuzz faces and instances, fallback itemization, shaping with a bounded cache, measurement, line
 * breaking and glyph outlines for the atlas.
 *
 * Pipeline: UTF-8 -> chunks (split at line breaks, and at spaces past 512 bytes) -> runs (one font and script each,
 * chosen per codepoint along the fallback chain) -> hb_shape -> glyph records in em units, cached per (chunk bytes,
 * font, generation) in a ring of fixed size. Shaping happens once per string and font regardless of size or DPI,
 * because unhinted positions scale linearly. Glyph outlines come from hb_font_draw_glyph (variations applied) and are
 * rasterized by raster.c, the same rasterizer as every other shape. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* O_CLOEXEC, mmap */
#endif
#include "internal.h"

#include <hb.h>
#include <hb-ot.h>
#include <stdio.h>
#include <stdlib.h>

#define MAX_AXES     8
#define MAX_FEATURES 8
#define CHUNK_BYTES  512

typedef struct {        /* who frees a face's bytes when HarfBuzz drops the last reference */
    rui_ctx *ctx;
    void    *ptr;
    size_t   size;
    int      kind;      /* 0: borrowed, 1: owned copy, 2: file mapping */
} blob_owner;

struct rui_font_slot {
    hb_face_t   *face;
    hb_font_t   *font;
    int          upem;
    float        ascent, descent, line_gap; /* em */
    int          fallback;
    hb_variation_t axes[MAX_AXES];
    int          naxes;
    hb_feature_t feats[MAX_FEATURES];
    int          nfeats;
    float        synth_bold, synth_slant;
};

static void unmap_file(void *p, size_t size);
size_t rui__hb_heap_bytes(void);

/* ---- UTF-8 ---------------------------------------------------------------------------------------------------- */
uint32_t rui__utf8_decode(const char *str, size_t len, size_t *i) {
    const unsigned char *s = (const unsigned char *)str;
    size_t k = *i;
    unsigned c = s[k];
    if (c < 0x80) { *i = k + 1; return c; }
    int n = c >= 0xF0 && c < 0xF5 ? 3 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : -1;
    if (n < 0 || k + (size_t)n >= len) { *i = k + 1; return 0xFFFD; } /* bad lead byte or truncated sequence */
    uint32_t cp = c & (0x3Fu >> n);
    for (int j = 1; j <= n; j++) {
        unsigned cc = s[k + (size_t)j];
        if ((cc & 0xC0) != 0x80) { *i = k + (size_t)j; return 0xFFFD; }
        cp = (cp << 6) | (cc & 0x3F);
    }
    *i = k + (size_t)n + 1;
    if ((n == 2 && cp < 0x800) || (n == 3 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF))
        return 0xFFFD;
    return cp;
}

size_t rui__utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* ---- engine state (allocated with the first font) ------------------------------------------------------------- */
static void flatten_move(hb_draw_funcs_t *, void *, hb_draw_state_t *, float, float, void *);
static void flatten_line(hb_draw_funcs_t *, void *, hb_draw_state_t *, float, float, void *);
static void flatten_quad(hb_draw_funcs_t *, void *, hb_draw_state_t *, float, float, float, float, void *);
static void flatten_cubic(hb_draw_funcs_t *, void *, hb_draw_state_t *, float, float, float, float, float, float, void *);

#define GLYPH_PTS   8192
#define GLYPH_POLYS 512

static bool engine_init(rui_ctx *ctx) {
    if (ctx->hb_buffer) return true;
    uint32_t cap = ctx->cfg.shape_glyphs ? ctx->cfg.shape_glyphs : 16384;
    if (cap < 4096) cap = 4096; /* a chunk may take up to 1032 records, at most half the ring */
    uint32_t tab = 256;
    while (tab < cap / 4) tab <<= 1;
    ctx->shape_glyphs = rui__alloc(ctx, sizeof(rui_sglyph) * cap);
    ctx->shape_tab = rui__alloc(ctx, sizeof(rui_shape_entry) * tab);
    ctx->glyph_pts = rui__alloc(ctx, sizeof(rui_pt) * GLYPH_PTS);
    ctx->glyph_counts = rui__alloc(ctx, sizeof(int) * GLYPH_POLYS);
    hb_buffer_t *buf = hb_buffer_create();
    hb_draw_funcs_t *df = hb_draw_funcs_create();
    if (!ctx->shape_glyphs || !ctx->shape_tab || !ctx->glyph_pts || !ctx->glyph_counts ||
        !hb_buffer_allocation_successful(buf) || !hb_buffer_pre_allocate(buf, CHUNK_BYTES * 2)) {
        hb_buffer_destroy(buf);
        hb_draw_funcs_destroy(df);
        rui__free(ctx, ctx->shape_glyphs); rui__free(ctx, ctx->shape_tab);
        rui__free(ctx, ctx->glyph_pts); rui__free(ctx, ctx->glyph_counts);
        ctx->shape_glyphs = NULL; ctx->shape_tab = NULL; ctx->glyph_pts = NULL; ctx->glyph_counts = NULL;
        return false;
    }
    hb_buffer_set_cluster_level(buf, HB_BUFFER_CLUSTER_LEVEL_MONOTONE_CHARACTERS);
    hb_draw_funcs_set_move_to_func(df, flatten_move, NULL, NULL);
    hb_draw_funcs_set_line_to_func(df, flatten_line, NULL, NULL);
    hb_draw_funcs_set_quadratic_to_func(df, flatten_quad, NULL, NULL);
    hb_draw_funcs_set_cubic_to_func(df, flatten_cubic, NULL, NULL);
    hb_draw_funcs_make_immutable(df);
    memset(ctx->shape_tab, 0, sizeof(rui_shape_entry) * tab);
    ctx->shape_cap = cap;
    ctx->shape_tab_mask = tab - 1;
    ctx->shape_head = 0;
    ctx->shape_gen = 1;
    ctx->hb_buffer = buf;
    ctx->hb_draw = df;
    return true;
}

static void caches_clear(rui_ctx *ctx) {
    for (uint32_t i = 0; i < RUI_GLYPH_LOOKUP; i++) ctx->glyph_lookup[i].codepoint = 0xFFFFFFFFu;
    ctx->glyph_lookup_used = 0;
    if (ctx->shape_tab) memset(ctx->shape_tab, 0, sizeof(rui_shape_entry) * (ctx->shape_tab_mask + 1));
    ctx->shape_tab_used = 0;
}

/* ---- fonts ---------------------------------------------------------------------------------------------------- */
static void blob_release(void *u) {
    blob_owner *o = u;
    if (o->kind == 1) rui__free(o->ctx, o->ptr);
    else if (o->kind == 2) unmap_file(o->ptr, o->size);
    rui__free(o->ctx, o);
}

/* A face over the bytes, or NULL (not a font). Takes ownership per `kind` only on success. */
static hb_face_t *face_create(rui_ctx *ctx, const void *data, size_t size, int index, int kind) {
    if (!data || size < 12 || size > 0x7FFFFFFF || index < 0) return NULL;
    blob_owner *o = rui__alloc(ctx, sizeof *o);
    if (!o) return NULL;
    o->ctx = ctx; o->ptr = (void *)(uintptr_t)data; o->size = size; o->kind = 0;
    hb_blob_t *blob = hb_blob_create((const char *)data, (unsigned)size, HB_MEMORY_MODE_READONLY, o, blob_release);
    hb_face_t *face = hb_face_create(blob, (unsigned)index);
    hb_blob_destroy(blob);
    if (hb_face_get_glyph_count(face) == 0 || hb_face_get_upem(face) == 0) {
        hb_face_destroy(face); /* releases the blob, which frees `o` but nothing it points at (kind 0) */
        return NULL;
    }
    o->kind = kind;
    return face;
}

static bool slot_build(rui_font_slot *f) {
    hb_font_t *font = hb_font_create(f->face);
    if (!font || font == hb_font_get_empty()) return false;
    f->upem = (int)hb_face_get_upem(f->face);
    hb_font_set_scale(font, f->upem, f->upem); /* positions in font units: shape once for every size */
    if (f->naxes) hb_font_set_variations(font, f->axes, (unsigned)f->naxes);
    if (f->synth_bold != 0 || f->synth_slant != 0) {
        hb_font_set_synthetic_bold(font, f->synth_bold, f->synth_bold, true);
        hb_font_set_synthetic_slant(font, f->synth_slant);
    }
    hb_font_make_immutable(font);
    hb_font_extents_t ext;
    memset(&ext, 0, sizeof ext);
    hb_font_get_h_extents(font, &ext);
    float u = (float)f->upem;
    f->ascent = (float)ext.ascender / u;
    f->descent = (float)ext.descender / u;
    f->line_gap = (float)ext.line_gap / u;
    if (f->ascent <= 0 && f->descent >= 0) { f->ascent = 0.8f; f->descent = -0.2f; }
    if (f->font) hb_font_destroy(f->font);
    f->font = font;
    return true;
}

static rui_font slot_add(rui_ctx *ctx, hb_face_t *face, const rui_font_slot *proto) {
    if (ctx->font_count >= RUI_MAX_FONTS) return RUI_NO_FONT;
    rui_font_slot *f = rui__alloc(ctx, sizeof *f);
    if (!f) return RUI_NO_FONT;
    if (proto) *f = *proto; else memset(f, 0, sizeof *f);
    f->font = NULL;
    f->face = hb_face_reference(face);
    if (!proto) f->fallback = -1;
    if (!slot_build(f)) { hb_face_destroy(f->face); rui__free(ctx, f); return RUI_NO_FONT; }
    ctx->fonts[ctx->font_count] = f;
    return ++ctx->font_count; /* public handles are 1-based: 0 is "none" so zeroed styles mean "default" */
}

/* kind 1 (an owned copy) is freed here on failure; kind 0 is the caller's */
static rui_font add_face(rui_ctx *ctx, void *data, size_t size, int index, int kind) {
    hb_face_t *face = NULL;
    if (ctx->font_count < RUI_MAX_FONTS && engine_init(ctx)) face = face_create(ctx, data, size, index, kind);
    if (!face) { if (kind == 1) rui__free(ctx, data); return RUI_NO_FONT; }
    rui_font h = slot_add(ctx, face, NULL);
    hb_face_destroy(face); /* the slot holds its own reference; on failure this releases the data per `kind` */
    return h;
}

static void *copy_bytes(rui_ctx *ctx, const void *data, size_t size) {
    if (!data || !size) return NULL;
    void *p = rui__alloc(ctx, size);
    if (p) memcpy(p, data, size);
    return p;
}

rui_font rui_font_add_memory(rui_ctx *ctx, const void *data, size_t size, int index, bool copy) {
    if (!ctx || !data) return RUI_NO_FONT;
    if (!copy) return add_face(ctx, (void *)(uintptr_t)data, size, index, 0);
    void *p = copy_bytes(ctx, data, size);
    return p ? add_face(ctx, p, size, index, 1) : RUI_NO_FONT;
}

/* ---- read-only file mappings ---------------------------------------------------------------------------------- */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void *map_file(const char *path, size_t *size) {
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    if (n <= 0 || n > 4096) return NULL;
    wchar_t wpath[4096];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, n);
    HANDLE f = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    void *p = NULL;
    if (GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < (64LL << 20)) {
        HANDLE m = CreateFileMappingW(f, NULL, PAGE_READONLY, 0, 0, NULL);
        if (m) { p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0); CloseHandle(m); }
        *size = (size_t)sz.QuadPart;
    }
    CloseHandle(f);
    return p;
}
static void unmap_file(void *p, size_t size) { (void)size; UnmapViewOfFile(p); }
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
static void *map_file(const char *path, size_t *size) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    void *p = NULL;
    if (fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size < (64LL << 20)) {
        p = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (p == MAP_FAILED) p = NULL;
        *size = (size_t)st.st_size;
    }
    close(fd);
    return p;
}
static void unmap_file(void *p, size_t size) { munmap(p, size); }
#endif

static hb_face_t *face_from_file(rui_ctx *ctx, const char *path, int index) {
    if (!path || !engine_init(ctx)) return NULL;
    size_t size = 0;
    void *map = map_file(path, &size);
    if (!map) return NULL;
    hb_face_t *face = face_create(ctx, map, size, index, 2);
    if (!face) unmap_file(map, size);
    return face;
}

rui_font rui_font_add_file(rui_ctx *ctx, const char *path, int index) {
    if (!ctx || ctx->font_count >= RUI_MAX_FONTS) return RUI_NO_FONT;
    hb_face_t *face = face_from_file(ctx, path, index);
    if (!face) return RUI_NO_FONT;
    rui_font h = slot_add(ctx, face, NULL);
    hb_face_destroy(face);
    return h;
}

/* System fonts for scripts the bundled faces lack, loaded as a chain: no single system font covers everything (on
 * Korean Windows, Malgun Gothic has Hangul and kana but not Japanese forms such as 済, nor ✕). The first entry is the
 * one for the user's language, so text shared between CJK languages takes that language's glyph shapes. */
#define RUI_SYSTEM_CHAIN 4
#if defined(_WIN32)
static const char *const win_ko[] = { "malgun.ttf", "YuGothM.ttc", "msyh.ttc", "seguisym.ttf", NULL };
static const char *const win_ja[] = { "YuGothM.ttc", "msgothic.ttc", "malgun.ttf", "msyh.ttc", "seguisym.ttf", NULL };
static const char *const win_hans[] = { "msyh.ttc", "YuGothM.ttc", "malgun.ttf", "seguisym.ttf", NULL };
static const char *const win_hant[] = { "msjh.ttc", "YuGothM.ttc", "malgun.ttf", "seguisym.ttf", NULL };
static const char *const *system_candidates(void) {
    LANGID lang = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(lang)) {
    case LANG_JAPANESE: return win_ja;
    case LANG_CHINESE: return SUBLANGID(lang) == SUBLANG_CHINESE_SIMPLIFIED || SUBLANGID(lang) == SUBLANG_CHINESE_SINGAPORE ? win_hans : win_hant;
    default: return win_ko;
    }
}
#elif defined(__APPLE__)
static const char *const *system_candidates(void) {
    static const char *const c[] = { "/System/Library/Fonts/AppleSDGothicNeo.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
                                     "/System/Library/Fonts/PingFang.ttc", "/System/Library/Fonts/Apple Symbols.ttf", NULL };
    return c;
}
#else
static const char *const *system_candidates(void) {
    static const char *const c[] = {
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/nanum/NanumGothic.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc", "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc", "/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        NULL,
    };
    return c;
}
#endif

rui_font rui_font_add_system_fallback(rui_ctx *ctx) {
    rui_font head = RUI_NO_FONT, prev = RUI_NO_FONT;
    int linked = 0;
    for (const char *const *c = system_candidates(); *c && linked < RUI_SYSTEM_CHAIN; c++) {
        const char *p = *c;
#if defined(_WIN32)
        char path[512];
        const char *win = getenv("WINDIR");
        snprintf(path, sizeof path, "%s\\Fonts\\%s", win ? win : "C:\\Windows", *c);
        p = path;
#endif
        rui_font f = rui_font_add_file(ctx, p, 0);
        if (f == RUI_NO_FONT) continue;
        if (head == RUI_NO_FONT) head = f;
        else rui_font_set_fallback(ctx, prev, f);
        prev = f;
        linked++;
    }
    return head;
}

static rui_font_slot *slot(rui_ctx *ctx, rui_font h) {
    return ctx && h > 0 && h <= ctx->font_count ? ctx->fonts[h - 1] : NULL;
}

bool rui_font_set_fallback(rui_ctx *ctx, rui_font font, rui_font fallback) {
    int fi = font - 1, fb = fallback - 1; /* internal indices; -1 = none */
    if (!ctx || fi < 0 || fi >= ctx->font_count || fb >= ctx->font_count || fi == fb) return false;
    ctx->fonts[fi]->fallback = fb < 0 ? -1 : fb;
    caches_clear(ctx);
    return true;
}

rui_font rui_font_variant(rui_ctx *ctx, rui_font base, const rui_font_axis *axes, int naxes, const char *features) {
    rui_font_slot *b = slot(ctx, base);
    if (!b || naxes < 0) return RUI_NO_FONT;
    rui_font_slot proto = *b;
    for (int i = 0; i < naxes && axes; i++) { /* replace or append */
        int k = 0;
        while (k < proto.naxes && proto.axes[k].tag != axes[i].tag) k++;
        if (k == proto.naxes) { if (proto.naxes >= MAX_AXES) continue; proto.naxes++; }
        proto.axes[k].tag = axes[i].tag;
        proto.axes[k].value = axes[i].value;
    }
    if (features) {
        proto.nfeats = 0;
        const char *p = features;
        while (*p && proto.nfeats < MAX_FEATURES) {
            const char *e = p;
            while (*e && *e != ',') e++;
            while (p < e && *p == ' ') p++;
            if (e > p && hb_feature_from_string(p, (int)(e - p), &proto.feats[proto.nfeats])) proto.nfeats++;
            p = *e ? e + 1 : e;
        }
    }
    return slot_add(ctx, b->face, &proto);
}

bool rui_font_set_synthetic(rui_ctx *ctx, rui_font font, float bold, float slant) {
    rui_font_slot *f = slot(ctx, font);
    if (!f) return false;
    f->synth_bold = RUI_CLAMP(bold, 0.0f, 0.2f);
    f->synth_slant = RUI_CLAMP(slant, -1.0f, 1.0f);
    if (!slot_build(f)) return false;
    caches_clear(ctx);
    rui__atlas_reset(ctx);
    return true;
}

static bool replace_face(rui_ctx *ctx, rui_font font, hb_face_t *face) {
    rui_font_slot *f = slot(ctx, font);
    if (!f || !face) { hb_face_destroy(face); return false; }
    hb_face_t *old = f->face;
    for (int i = 0; i < ctx->font_count; i++) {
        rui_font_slot *s = ctx->fonts[i];
        if (s->face != old) continue;
        s->face = hb_face_reference(face);
        slot_build(s);       /* a valid face always yields a font */
        hb_face_destroy(old); /* this slot's reference; the last one releases the old bytes */
    }
    hb_face_destroy(face);   /* ours */
    ctx->font_gen++;
    caches_clear(ctx);
    rui__atlas_reset(ctx);
    return true;
}

bool rui_font_replace_memory(rui_ctx *ctx, rui_font font, const void *data, size_t size, int index, bool copy) {
    if (!slot(ctx, font)) return false;
    void *p = copy ? copy_bytes(ctx, data, size) : (void *)(uintptr_t)data;
    if (!p) return false;
    hb_face_t *face = face_create(ctx, p, size, index, copy ? 1 : 0);
    if (!face) { if (copy) rui__free(ctx, p); return false; }
    return replace_face(ctx, font, face);
}

bool rui_font_replace_file(rui_ctx *ctx, rui_font font, const char *path, int index) {
    if (!slot(ctx, font)) return false;
    hb_face_t *face = face_from_file(ctx, path, index);
    if (!face) return false;
    return replace_face(ctx, font, face);
}

bool rui_font_get_metrics(rui_ctx *ctx, rui_font font, float size, rui_font_metrics *out) {
    rui_font_slot *f = slot(ctx, font);
    if (!f || !out) return false;
    out->ascent = f->ascent * size;
    out->descent = f->descent * size;
    out->line_gap = f->line_gap * size;
    out->units_per_em = (float)f->upem;
    out->axis_count = (int)hb_ot_var_get_axis_count(f->face);
    return true;
}

bool rui_font_has_glyph(rui_ctx *ctx, rui_font font, uint32_t cp) {
    rui_font_slot *f = slot(ctx, font);
    hb_codepoint_t g = 0;
    return f && hb_font_get_nominal_glyph(f->font, cp, &g) && g != 0;
}

bool rui_font_covers(rui_ctx *ctx, rui_font font, uint32_t cp) {
    rui_font_slot *f = slot(ctx, font);
    for (int steps = 0; f && steps < RUI_MAX_FONTS; steps++) { /* bounded: a cycle cannot loop forever */
        hb_codepoint_t g = 0;
        if (hb_font_get_nominal_glyph(f->font, cp, &g) && g != 0) return true;
        f = f->fallback >= 0 ? ctx->fonts[f->fallback] : NULL;
    }
    return false;
}

void rui__fonts_free(rui_ctx *ctx) {
    for (int i = 0; i < ctx->font_count; i++) {
        hb_font_destroy(ctx->fonts[i]->font);
        hb_face_destroy(ctx->fonts[i]->face); /* the last reference to a face releases its bytes */
        rui__free(ctx, ctx->fonts[i]);
        ctx->fonts[i] = NULL;
    }
    ctx->font_count = 0;
    hb_buffer_destroy(ctx->hb_buffer);
    hb_draw_funcs_destroy(ctx->hb_draw);
    ctx->hb_buffer = NULL; ctx->hb_draw = NULL;
    rui__free(ctx, ctx->shape_glyphs); rui__free(ctx, ctx->shape_tab);
    rui__free(ctx, ctx->glyph_pts); rui__free(ctx, ctx->glyph_counts);
    ctx->shape_glyphs = NULL; ctx->shape_tab = NULL; ctx->glyph_pts = NULL; ctx->glyph_counts = NULL;
}

size_t rui__text_heap_bytes(void) { return rui__hb_heap_bytes(); }

/* Internal font index (0-based, -1 none) for a public handle, falling back to the theme's role font, then body, then
 * the first font loaded. */
int rui__font_index(const rui_ctx *ctx, rui_font handle, int role) {
    int f = handle - 1;
    if (f < 0 || f >= ctx->font_count) f = ((role >= 0 && role < RUI_F_COUNT) ? ctx->theme.font[role] : 0) - 1;
    if (f < 0 || f >= ctx->font_count) f = ctx->theme.font[RUI_F_BODY] - 1;
    if (f < 0 || f >= ctx->font_count) f = ctx->font_count ? 0 : -1;
    return f;
}

rui_font rui__role_font(const rui_ctx *ctx, int role) { return rui__font_index(ctx, RUI_NO_FONT, role); }

void rui__font_vmetrics(rui_ctx *ctx, rui_font font, float size, float *ascent, float *descent) {
    if (font < 0) { *ascent = size * 0.8f; *descent = -size * 0.2f; return; }
    *ascent = ctx->fonts[font]->ascent * size;
    *descent = ctx->fonts[font]->descent * size;
}

/* Codepoint -> first font in the chain that has it (the primary when none does). Cached; cleared when full. */
const rui_glyph_lookup *rui__lookup_glyph(rui_ctx *ctx, rui_font font, uint32_t cp) {
    static const rui_glyph_lookup none = { 0, -1, 0, 0, -1 };
    if (font < 0) return &none;
    uint32_t key = cp * 2654435761u ^ (uint32_t)font * 40503u;
    uint32_t mask = RUI_GLYPH_LOOKUP - 1, i = key & mask;
    for (;;) {
        rui_glyph_lookup *e = &ctx->glyph_lookup[i];
        if (e->codepoint == 0xFFFFFFFFu) break;
        if (e->codepoint == cp && e->primary == font) return e;
        i = (i + 1) & mask;
    }
    if (ctx->glyph_lookup_used * 4 >= RUI_GLYPH_LOOKUP * 3) {
        for (uint32_t k = 0; k < RUI_GLYPH_LOOKUP; k++) ctx->glyph_lookup[k].codepoint = 0xFFFFFFFFu;
        ctx->glyph_lookup_used = 0;
        i = key & mask;
    }
    int f = font, found_font = font;
    hb_codepoint_t glyph = 0;
    for (int hops = 0; f >= 0 && hops < RUI_MAX_FONTS; hops++) {
        hb_codepoint_t g = 0;
        if (hb_font_get_nominal_glyph(ctx->fonts[f]->font, cp, &g) && g) { found_font = f; glyph = g; break; }
        f = ctx->fonts[f]->fallback;
    }
    rui_glyph_lookup *e = &ctx->glyph_lookup[i];
    e->codepoint = cp;
    e->primary = (int16_t)font;
    e->font = (int16_t)found_font;
    e->glyph = (int32_t)glyph;
    e->advance = 0;
    ctx->glyph_lookup_used++;
    return e;
}

/* ---- itemization and shaping ---------------------------------------------------------------------------------- */
/* Font choice follows CSS: each character takes the first font in the chain that has it, so spaces and punctuation
 * next to Hangul still come from the primary font. Only characters that belong to the previous character's cluster
 * (combining marks, joiners, variation selectors) stay in its font when it has them. */
static bool attaches(uint32_t cp) {
    return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
           (cp >= 0xFE20 && cp <= 0xFE2F) || (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0xE0100 && cp <= 0xE01EF) ||
           cp == 0x200C || cp == 0x200D || (cp >= 0x1160 && cp <= 0x11FF) || (cp >= 0x3099 && cp <= 0x309A);
}

/* Script-neutral characters (they never split a run on their own): ASCII non-letters, general punctuation. */
static bool neutral(uint32_t cp) {
    if (cp < 0x80) return !((cp | 0x20) >= 'a' && (cp | 0x20) <= 'z');
    return (cp >= 0x2000 && cp <= 0x206F) || (cp >= 0x3000 && cp <= 0x303F) || cp == 0x00A0 || cp == 0x00B7 || attaches(cp);
}

/* Coarse script classes that should not share a run: Latin and other alphabets (0), Hangul (1), Kana and Han (2). */
static int script_class(uint32_t cp) {
    if ((cp >= 0xAC00 && cp <= 0xD7AF) || (cp >= 0x1100 && cp <= 0x11FF) || (cp >= 0x3130 && cp <= 0x318F)) return 1;
    if ((cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) ||
        (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x20000 && cp <= 0x2FFFF)) return 2;
    return 0;
}

static uint64_t hash64(const char *s, size_t n, uint64_t seed) {
    uint64_t h = 0xcbf29ce484222325ull ^ seed;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 0x100000001b3ull; }
    h ^= h >> 29; h *= 0xbf58476d1ce4e5b9ull; h ^= h >> 32;
    return h ? h : 1;
}

static bool entry_valid(const rui_ctx *ctx, const rui_shape_entry *e) {
    if (e->gen == ctx->shape_gen) return true;
    return e->gen + 1 == ctx->shape_gen && e->first >= ctx->shape_head; /* not yet overwritten after the wrap */
}

/* Appends `n` records to the ring, wrapping (and so retiring the oldest entries) when needed. */
static rui_sglyph *ring_alloc(rui_ctx *ctx, uint32_t n, uint32_t *first) {
    if (n > ctx->shape_cap / 2) return NULL;
    if (ctx->shape_head + n > ctx->shape_cap) { ctx->shape_head = 0; ctx->shape_gen++; }
    *first = ctx->shape_head;
    ctx->shape_head += n;
    return ctx->shape_glyphs + *first;
}

static void shape_run(rui_ctx *ctx, int font, bool spaced, const char *s, size_t n, size_t a, size_t b, rui_sglyph *out,
                      uint32_t *count, uint32_t cap) {
    hb_buffer_t *buf = ctx->hb_buffer;
    rui_font_slot *f = ctx->fonts[font];
    hb_buffer_clear_contents(buf);
    hb_buffer_add_utf8(buf, s, (int)n, (unsigned)a, (int)(b - a));
    hb_buffer_guess_segment_properties(buf);
    bool rtl = hb_buffer_get_direction(buf) == HB_DIRECTION_RTL;
    if (spaced) { /* letter-spaced text drops optional ligatures, as CSS does */
        hb_feature_t fe[MAX_FEATURES + 3];
        int nf = f->nfeats;
        memcpy(fe, f->feats, sizeof(hb_feature_t) * (size_t)nf);
        static const char *const off[] = { "-liga", "-clig", "-dlig" };
        for (int k = 0; k < 3; k++) if (hb_feature_from_string(off[k], -1, &fe[nf])) nf++;
        hb_shape(f->font, buf, fe, (unsigned)nf);
    } else {
        hb_shape(f->font, buf, f->nfeats ? f->feats : NULL, (unsigned)f->nfeats);
    }
    if (rtl) hb_buffer_reverse(buf); /* logical order: bidirectional layout is not supported */
    unsigned gn = 0;
    hb_glyph_info_t *gi = hb_buffer_get_glyph_infos(buf, &gn);
    hb_glyph_position_t *gp = hb_buffer_get_glyph_positions(buf, NULL);
    float inv = 1.0f / (float)f->upem;
    for (unsigned i = 0; i < gn && *count < cap; i++) {
        rui_sglyph *g = &out[(*count)++];
        g->gid = (uint16_t)gi[i].codepoint;
        g->font = (uint8_t)font;
        g->cluster = (uint16_t)gi[i].cluster;
        g->adv = (float)gp[i].x_advance * inv;
        g->dx = (float)gp[i].x_offset * inv;
        g->dy = (float)gp[i].y_offset * inv;
    }
}

/* Shaped glyphs of one chunk (no line breaks inside), cached. */
static const rui_sglyph *shape_chunk(rui_ctx *ctx, int font, bool spaced, const char *s, size_t n, uint32_t *count) {
    *count = 0;
    if (!n || !ctx->shape_tab) return NULL;
    uint64_t key = hash64(s, n, ((uint64_t)(unsigned)font << 32) ^ ((uint64_t)ctx->font_gen << 40) ^ ((uint64_t)spaced << 62) ^ n);
    uint32_t mask = ctx->shape_tab_mask, i = (uint32_t)key & mask;
    for (uint32_t probe = 0; probe <= mask; probe++, i = (i + 1) & mask) {
        rui_shape_entry *e = &ctx->shape_tab[i];
        if (!e->key) break;
        if (e->key == key && entry_valid(ctx, e)) { ctx->shape_hits++; *count = e->count; return ctx->shape_glyphs + e->first; }
    }
    ctx->shape_misses++;
    /* shape into the ring: runs of one font and script along the fallback chain */
    uint32_t cap = (uint32_t)n * 2 + 8, first = 0, got = 0;
    rui_sglyph *out = ring_alloc(ctx, cap, &first);
    if (!out) return NULL;
    size_t run_start = 0;
    int run_font = -1, run_script = -1;
    for (size_t k = 0; k < n;) {
        size_t at = k;
        uint32_t cp = rui__utf8_decode(s, n, &k);
        int fnt, scr = -1;
        if (run_font >= 0 && attaches(cp) && rui__lookup_glyph(ctx, run_font, cp)->font == run_font) fnt = run_font;
        else fnt = rui__lookup_glyph(ctx, font, cp)->font;
        if (!neutral(cp)) scr = script_class(cp);
        if (run_font < 0) { run_font = fnt; run_script = scr; continue; }
        if (fnt == run_font && (scr < 0 || run_script < 0 || scr == run_script)) {
            if (run_script < 0) run_script = scr;
            continue;
        }
        shape_run(ctx, run_font, spaced, s, n, run_start, at, out, &got, cap);
        run_start = at; run_font = fnt; run_script = scr;
    }
    if (run_font >= 0 && n > run_start) shape_run(ctx, run_font, spaced, s, n, run_start, n, out, &got, cap);
    /* cluster extents and cluster advances (clusters are monotone and their glyphs consecutive) */
    for (uint32_t g = 0; g < got;) {
        uint32_t e = g;
        float adv = 0;
        while (e < got && out[e].cluster == out[g].cluster) { adv += out[e].adv; out[e].first = e == g; e++; }
        uint16_t end = e < got ? out[e].cluster : (uint16_t)n;
        for (uint32_t k = g; k < e; k++) out[k].cluster_end = end;
        out[g].cluster_adv = adv;
        g = e;
    }
    ctx->shape_head = first + got; /* give back what the estimate over-reserved */
    if (ctx->shape_tab_used * 4 >= (mask + 1) * 3) {
        memset(ctx->shape_tab, 0, sizeof(rui_shape_entry) * (mask + 1));
        ctx->shape_tab_used = 0;
    }
    for (i = (uint32_t)key & mask;; i = (i + 1) & mask) {
        rui_shape_entry *e = &ctx->shape_tab[i];
        if (!e->key || e->key == key || !entry_valid(ctx, e)) {
            if (!e->key) ctx->shape_tab_used++;
            e->key = key; e->first = first; e->count = got; e->gen = ctx->shape_gen;
            break;
        }
    }
    *count = got;
    return out;
}

static size_t chunk_end(const char *s, size_t len, size_t pos) {
    size_t lim = len - pos > CHUNK_BYTES ? pos + CHUNK_BYTES : len;
    const char *nl = memchr(s + pos, '\n', lim - pos);
    if (nl) return (size_t)(nl - s);
    if (lim == len) return len;
    for (size_t k = lim; k > pos + 64; k--) if (s[k - 1] == ' ') return k; /* split after a space */
    while (lim > pos + 1 && ((unsigned char)s[lim] & 0xC0) == 0x80) lim--;  /* or at a codepoint boundary */
    return lim;
}

void rui__gi_init(rui_gi *it, rui_ctx *ctx, int font, float track, const char *s, size_t len) {
    memset(it, 0, sizeof *it);
    it->ctx = ctx; it->font = font; it->s = s; it->len = font >= 0 ? len : 0;
    it->spaced = track != 0;
}

const rui_sglyph *rui__gi_next(rui_gi *it, size_t *at, size_t *end) {
    static const rui_sglyph newline = { 0, RUI_GLYPH_NEWLINE, 1, 0, 1, 0, 0, 0, 0 };
    for (;;) {
        if (it->i < it->n) {
            const rui_sglyph *g = &it->g[it->i++];
            *at = it->chunk + g->cluster;
            *end = it->chunk + g->cluster_end;
            return g;
        }
        if (it->pos > it->len) return NULL;
        if (it->have_chunk) { /* the chunk is done: a line break may have ended it */
            it->have_chunk = false;
            if (it->chunk_end < it->len && it->s[it->chunk_end] == '\n') {
                it->pos = it->chunk_end + 1;
                *at = it->chunk_end; *end = it->chunk_end + 1;
                return &newline;
            }
            it->pos = it->chunk_end;
            if (it->pos >= it->len) { it->pos = it->len + 1; return NULL; }
        }
        it->chunk = it->pos;
        it->chunk_end = chunk_end(it->s, it->len, it->pos);
        it->g = shape_chunk(it->ctx, it->font, it->spaced, it->s + it->pos, it->chunk_end - it->pos, &it->n);
        if (!it->g) it->n = 0;
        it->i = 0;
        it->have_chunk = true;
    }
}

/* ---- measurement and line breaking ---------------------------------------------------------------------------- */
float rui__measure(rui_ctx *ctx, rui_font font, float size, float track, const char *s, size_t len) {
    rui_gi it;
    rui__gi_init(&it, ctx, font, track, s, len);
    float w = 0;
    size_t at, end;
    const rui_sglyph *g;
    while ((g = rui__gi_next(&it, &at, &end)))
        if (g->first && g->font != RUI_GLYPH_NEWLINE) w += (g->cluster_adv + track) * size;
    return w;
}

float rui_measure_text(rui_ctx *ctx, const char *utf8, rui_font_role role, float size) {
    if (!utf8) return 0;
    if (size <= 0) size = ctx->theme.text_size;
    const char *hash = strstr(utf8, "##");
    size_t len = hash ? (size_t)(hash - utf8) : strlen(utf8);
    return rui__measure(ctx, rui__role_font(ctx, role), size, 0, utf8, len);
}

size_t rui__fit_bytes(rui_ctx *ctx, rui_font font, float size, float track, const char *s, size_t len, float max_w) {
    rui_gi it;
    rui__gi_init(&it, ctx, font, track, s, len);
    float w = 0;
    size_t at, end;
    const rui_sglyph *g;
    while ((g = rui__gi_next(&it, &at, &end))) {
        if (!g->first || g->font == RUI_GLYPH_NEWLINE) continue;
        float a = (g->cluster_adv + track) * size;
        if (w + a > max_w + 0.01f) return at;
        w += a;
    }
    return len;
}

static bool cjk_breakable(uint32_t cp) {
    return (cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFF60);
}

size_t rui__wrap_line(rui_ctx *ctx, rui_font font, float size, float track, const char *s, size_t len, size_t start,
                      float max_w, size_t *next) {
    rui_gi it;
    rui__gi_init(&it, ctx, font, track, s + start, len - start);
    float w = 0;
    size_t last_break = 0, last_break_next = 0, at, end;
    bool have_break = false;
    const rui_sglyph *g;
    while ((g = rui__gi_next(&it, &at, &end))) {
        if (!g->first) continue;
        at += start; end += start;
        if (g->font == RUI_GLYPH_NEWLINE) { *next = end; return at; }
        size_t k = at;
        uint32_t cp = rui__utf8_decode(s, len, &k);
        float a = (g->cluster_adv + track) * size;
        if (cp == ' ') { last_break = at; last_break_next = end; have_break = true; w += a; continue; }
        if (cjk_breakable(cp) && at > start) { last_break = at; last_break_next = at; have_break = true; }
        if (w + a > max_w + 0.01f && at > start) {
            if (have_break && last_break > start) { *next = last_break_next; return last_break; }
            *next = at; /* one word wider than the line: break inside it */
            return at;
        }
        w += a;
    }
    *next = len;
    return len;
}

/* ---- glyph outlines for the atlas ----------------------------------------------------------------------------- */
typedef struct {
    rui_pt *pts;
    int    *counts;
    int     npts, npolys, start;
    float   s, sx;          /* font units -> pixels, x shift */
    bool    overflow;
} outline;

static void put(outline *o, float x, float y) {
    if (o->npts >= GLYPH_PTS) { o->overflow = true; return; }
    o->pts[o->npts++] = (rui_pt){ x * o->s + o->sx, -y * o->s };
}
static void close_poly(outline *o) {
    int n = o->npts - o->start;
    if (n >= 3 && o->npolys < GLYPH_POLYS) o->counts[o->npolys++] = n;
    else if (n > 0) { o->npts = o->start; if (o->npolys >= GLYPH_POLYS) o->overflow = true; }
    o->start = o->npts;
}
static int segments(float dev_px) {
    int n = (int)ceilf(sqrtf(dev_px * 8.0f));
    return RUI_CLAMP(n, 1, 24);
}
static void flatten_move(hb_draw_funcs_t *df, void *d, hb_draw_state_t *st, float x, float y, void *u) {
    (void)df; (void)st; (void)u;
    outline *o = d;
    close_poly(o);
    put(o, x, y);
}
static void flatten_line(hb_draw_funcs_t *df, void *d, hb_draw_state_t *st, float x, float y, void *u) {
    (void)df; (void)st; (void)u;
    put(d, x, y);
}
static void flatten_quad(hb_draw_funcs_t *df, void *d, hb_draw_state_t *st, float cx, float cy, float x, float y, void *u) {
    (void)df; (void)u;
    outline *o = d;
    float x0 = st->current_x, y0 = st->current_y;
    float ex = (x0 - 2 * cx + x) * o->s, ey = (y0 - 2 * cy + y) * o->s;
    int n = segments(0.25f * sqrtf(ex * ex + ey * ey));
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, mt = 1 - t;
        put(o, mt * mt * x0 + 2 * mt * t * cx + t * t * x, mt * mt * y0 + 2 * mt * t * cy + t * t * y);
    }
}
static void flatten_cubic(hb_draw_funcs_t *df, void *d, hb_draw_state_t *st, float c1x, float c1y, float c2x, float c2y,
                          float x, float y, void *u) {
    (void)df; (void)u;
    outline *o = d;
    float x0 = st->current_x, y0 = st->current_y;
    float ax = (x0 - 2 * c1x + c2x) * o->s, ay = (y0 - 2 * c1y + c2y) * o->s;
    float bx = (c1x - 2 * c2x + x) * o->s, by = (c1y - 2 * c2y + y) * o->s;
    float dev = 0.75f * sqrtf(RUI_MAX(ax * ax + ay * ay, bx * bx + by * by));
    int n = segments(dev);
    for (int i = 1; i <= n; i++) {
        float t = (float)i / (float)n, mt = 1 - t;
        float a = mt * mt * mt, b = 3 * mt * mt * t, c = 3 * mt * t * t, e = t * t * t;
        put(o, a * x0 + b * c1x + c * c2x + e * x, a * y0 + b * c1y + c * c2y + e * y);
    }
}

bool rui__glyph_bitmap(rui_ctx *ctx, int font, int glyph, float size_px, float shift_x, uint8_t **out, int *w, int *h,
                       int *ox, int *oy);
bool rui__glyph_bitmap(rui_ctx *ctx, int font, int glyph, float size_px, float shift_x, uint8_t **out, int *w, int *h,
                       int *ox, int *oy) {
    rui_font_slot *f = ctx->fonts[font];
    outline o;
    memset(&o, 0, sizeof o);
    o.pts = ctx->glyph_pts; o.counts = ctx->glyph_counts;
    o.s = size_px / (float)f->upem; o.sx = shift_x;
    if (glyph == 0) {
        /* No font in the chain has the character. Fonts' .notdef glyphs vary (Mona Sans draws the GitHub mark), so
         * draw a plain missing-glyph box, as browsers do. */
        float u = (float)f->upem, x0 = 0.08f * u, x1 = 0.52f * u, y0 = 0, y1 = 0.7f * u;
        float t = RUI_MAX(0.06f * u, 1.0f / o.s);
        const float box[2][8] = { { x0, y0, x1, y0, x1, y1, x0, y1 }, { x0 + t, y0 + t, x0 + t, y1 - t, x1 - t, y1 - t, x1 - t, y0 + t } };
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < 4; i++) put(&o, box[k][i * 2], box[k][i * 2 + 1]);
            close_poly(&o);
        }
    } else {
        hb_font_draw_glyph(f->font, (hb_codepoint_t)glyph, ctx->hb_draw, &o);
        close_poly(&o);
    }
    *w = *h = 0; *ox = *oy = 0;
    if (o.overflow) return false;
    if (!o.npolys) return true; /* blank glyph (space) */
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < o.npts; i++) {
        x0 = RUI_MIN(x0, o.pts[i].x); x1 = RUI_MAX(x1, o.pts[i].x);
        y0 = RUI_MIN(y0, o.pts[i].y); y1 = RUI_MAX(y1, o.pts[i].y);
    }
    int ix0 = (int)floorf(x0), iy0 = (int)floorf(y0), ix1 = (int)ceilf(x1), iy1 = (int)ceilf(y1);
    if (ix1 <= ix0 || iy1 <= iy0) return true;
    if (ix1 - ix0 > RUI_SPRITE_MAX || iy1 - iy0 > RUI_SPRITE_MAX) return false;
    for (int i = 0; i < o.npts; i++) { o.pts[i].x -= (float)ix0; o.pts[i].y -= (float)iy0; }
    *w = ix1 - ix0; *h = iy1 - iy0; *ox = ix0; *oy = iy0;
    rui__raster_polys(ctx->raster_acc, ctx->raster_scratch, *w, *h, o.pts, o.counts, o.npolys);
    *out = ctx->raster_scratch;
    return true;
}

/* ---- text nodes ----------------------------------------------------------------------------------------------- */
void rui_text(rui_ctx *ctx, const char *utf8, const rui_text_style *style) {
    if (!utf8) utf8 = "";
    rui_node *n = rui__node_push(ctx, RUI_NODE_TEXT, 0);
    if (!n) return;
    size_t len = strlen(utf8);
    const char *copy = rui__arena_strdup(&ctx->arena[ctx->cur], utf8, len);
    if (!copy) { copy = ""; len = 0; }
    n->text = copy;
    n->text_len = (uint32_t)len;
    n->role = RUI_ROLE_TEXT;
    n->label = copy;
    if (style) {
        n->font_role = (uint8_t)style->role;
        n->font_handle = style->font;
        n->tracking = style->tracking;
        n->line_h = style->line_height;
        n->font_size = style->size;
        n->color = style->color;
        n->overflow = style->overflow;
        n->text_align = style->align;
        n->sw = style->w;
    }
    if (n->font_size <= 0) n->font_size = ctx->theme.text_size;
    if (!n->color.a && !(style && style->color.a)) n->color = ctx->theme.color[RUI_C_TEXT];
}
