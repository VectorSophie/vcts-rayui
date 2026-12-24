/* Fonts (stb_truetype), UTF-8, glyph lookup with fallback chains, measurement and line breaking. */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L /* O_CLOEXEC, mmap */
#endif
#include "internal.h"

#include <stdio.h>
#include <stdlib.h>

#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#include "stb_truetype.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

struct rui_font_slot {
    stbtt_fontinfo info;
    unsigned char *data;
    bool           owned;
    void          *map;      /* non-NULL: data is a read-only file mapping of map_size bytes */
    size_t         map_size;
    int            fallback;
    int            ascent, descent, line_gap; /* font units */
    float          em_scale;                  /* pixels per font unit at 1 px em */
};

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

/* ---- fonts ---------------------------------------------------------------------------------------------------- */
rui_font rui_font_add_memory(rui_ctx *ctx, const void *data, size_t size, int index, bool copy) {
    if (!data || size < 12 || ctx->font_count >= RUI_MAX_FONTS || size > 0x7FFFFFFF) return RUI_NO_FONT;
    int off = stbtt_GetFontOffsetForIndex(data, index);
    if (off < 0 || (size_t)off >= size) return RUI_NO_FONT;
    rui_font_slot *f = rui__alloc(ctx, sizeof *f);
    if (!f) return RUI_NO_FONT;
    unsigned char *bytes = (unsigned char *)(uintptr_t)data;
    if (copy) {
        bytes = rui__alloc(ctx, size);
        if (!bytes) { rui__free(ctx, f); return RUI_NO_FONT; }
        memcpy(bytes, data, size);
        f->owned = true;
    }
    if (!stbtt_InitFont(&f->info, bytes, off)) {
        if (f->owned) rui__free(ctx, bytes);
        rui__free(ctx, f);
        return RUI_NO_FONT;
    }
    f->data = bytes;
    f->fallback = -1;
    stbtt_GetFontVMetrics(&f->info, &f->ascent, &f->descent, &f->line_gap);
    f->em_scale = stbtt_ScaleForMappingEmToPixels(&f->info, 1.0f);
    ctx->fonts[ctx->font_count] = f;
    return ++ctx->font_count; /* public handles are 1-based: 0 is "none" so zeroed styles mean "default" */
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

rui_font rui_font_add_file(rui_ctx *ctx, const char *path, int index) {
    if (!path) return RUI_NO_FONT;
    size_t size = 0;
    void *map = map_file(path, &size);
    if (!map) return RUI_NO_FONT;
    rui_font f = rui_font_add_memory(ctx, map, size, index, false);
    if (f == RUI_NO_FONT) { unmap_file(map, size); return RUI_NO_FONT; }
    ctx->fonts[f - 1]->map = map;
    ctx->fonts[f - 1]->map_size = size;
    return f;
}

rui_font rui_font_add_system_fallback(rui_ctx *ctx) {
    static const char *const candidates[] = {
#if defined(_WIN32)
        "%WINDIR%\\Fonts\\msyh.ttc", "%WINDIR%\\Fonts\\YuGothM.ttc", "%WINDIR%\\Fonts\\malgun.ttf",
        "%WINDIR%\\Fonts\\msgothic.ttc",
#elif defined(__APPLE__)
        "/System/Library/Fonts/PingFang.ttc", "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/AppleSDGothicNeo.ttc",
#else
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc", "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
#endif
    };
    for (size_t i = 0; i < sizeof candidates / sizeof candidates[0]; i++) {
        char path[512];
        const char *c = candidates[i];
#if defined(_WIN32)
        const char *win = getenv("WINDIR");
        if (!strncmp(c, "%WINDIR%", 8)) { snprintf(path, sizeof path, "%s%s", win ? win : "C:\\Windows", c + 8); c = path; }
#endif
        rui_font f = rui_font_add_file(ctx, c, 0);
        if (f != RUI_NO_FONT) return f;
        (void)path;
    }
    return RUI_NO_FONT;
}

bool rui_font_set_fallback(rui_ctx *ctx, rui_font font, rui_font fallback) {
    int fi = font - 1, fb = fallback - 1; /* internal indices; -1 = none */
    if (fi < 0 || fi >= ctx->font_count || fb >= ctx->font_count || fi == fb) return false;
    ctx->fonts[fi]->fallback = fb < 0 ? -1 : fb;
    for (uint32_t i = 0; i < RUI_GLYPH_LOOKUP; i++) ctx->glyph_lookup[i].codepoint = 0xFFFFFFFFu;
    ctx->glyph_lookup_used = 0;
    return true;
}

void rui__fonts_free(rui_ctx *ctx) {
    for (int i = 0; i < ctx->font_count; i++) {
        if (ctx->fonts[i]->map) unmap_file(ctx->fonts[i]->map, ctx->fonts[i]->map_size);
        else if (ctx->fonts[i]->owned) rui__free(ctx, ctx->fonts[i]->data);
        rui__free(ctx, ctx->fonts[i]);
        ctx->fonts[i] = NULL;
    }
    ctx->font_count = 0;
}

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

float rui__font_scale(rui_ctx *ctx, int font, float size_px) { return ctx->fonts[font]->em_scale * size_px; }

void rui__font_vmetrics(rui_ctx *ctx, rui_font font, float size, float *ascent, float *descent) {
    if (font < 0) { *ascent = size * 0.8f; *descent = -size * 0.2f; return; }
    rui_font_slot *f = ctx->fonts[font];
    float s = f->em_scale * size;
    *ascent = (float)f->ascent * s;
    *descent = (float)f->descent * s;
}

/* Codepoint -> first font in the chain that has it. Cached; the cache is cleared when it fills up. */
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
    int f = font, found_font = font, glyph = 0;
    for (int hops = 0; f >= 0 && hops < RUI_MAX_FONTS; hops++) {
        int g = stbtt_FindGlyphIndex(&ctx->fonts[f]->info, (int)cp);
        if (g) { found_font = f; glyph = g; break; }
        f = ctx->fonts[f]->fallback;
    }
    int adv = 0, lsb = 0;
    stbtt_GetGlyphHMetrics(&ctx->fonts[found_font]->info, glyph, &adv, &lsb);
    rui_glyph_lookup *e = &ctx->glyph_lookup[i];
    e->codepoint = cp;
    e->primary = (int16_t)font;
    e->font = (int16_t)found_font;
    e->glyph = glyph;
    e->advance = (float)adv;
    ctx->glyph_lookup_used++;
    return e;
}

static float glyph_advance(rui_ctx *ctx, rui_font font, float size, uint32_t cp) {
    const rui_glyph_lookup *g = rui__lookup_glyph(ctx, font, cp);
    if (g->font < 0) return size * 0.5f;
    return g->advance * ctx->fonts[g->font]->em_scale * size;
}

float rui__measure(rui_ctx *ctx, rui_font font, float size, const char *s, size_t len) {
    float w = 0;
    for (size_t i = 0; i < len;) {
        uint32_t cp = rui__utf8_decode(s, len, &i);
        if (cp == '\n') continue;
        w += glyph_advance(ctx, font, size, cp);
    }
    return w;
}

float rui_measure_text(rui_ctx *ctx, const char *utf8, rui_font_role role, float size) {
    if (!utf8) return 0;
    if (size <= 0) size = ctx->theme.text_size;
    const char *hash = strstr(utf8, "##");
    size_t len = hash ? (size_t)(hash - utf8) : strlen(utf8);
    return rui__measure(ctx, rui__role_font(ctx, role), size, utf8, len);
}

size_t rui__fit_bytes(rui_ctx *ctx, rui_font font, float size, const char *s, size_t len, float max_w) {
    float w = 0;
    size_t i = 0;
    while (i < len) {
        size_t at = i;
        uint32_t cp = rui__utf8_decode(s, len, &i);
        float a = glyph_advance(ctx, font, size, cp);
        if (w + a > max_w + 0.01f) return at;
        w += a;
    }
    return len;
}

static bool cjk_breakable(uint32_t cp) {
    return (cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0xFF00 && cp <= 0xFF60);
}

size_t rui__wrap_line(rui_ctx *ctx, rui_font font, float size, const char *s, size_t len, size_t start, float max_w,
                      size_t *next) {
    float w = 0;
    size_t i = start, last_break = 0, last_break_next = 0;
    bool have_break = false;
    while (i < len) {
        size_t at = i;
        uint32_t cp = rui__utf8_decode(s, len, &i);
        if (cp == '\n') { *next = i; return at; }
        float a = glyph_advance(ctx, font, size, cp);
        if (cp == ' ') { last_break = at; last_break_next = i; have_break = true; w += a; continue; }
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

/* ---- glyph bitmaps for the atlas ------------------------------------------------------------------------------ */
bool rui__glyph_bitmap(rui_ctx *ctx, int font, int glyph, float size_px, float shift_x, uint8_t **out, int *w, int *h,
                       int *ox, int *oy);
bool rui__glyph_bitmap(rui_ctx *ctx, int font, int glyph, float size_px, float shift_x, uint8_t **out, int *w, int *h,
                       int *ox, int *oy) {
    rui_font_slot *f = ctx->fonts[font];
    float s = f->em_scale * size_px;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBoxSubpixel(&f->info, glyph, s, s, shift_x, 0, &x0, &y0, &x1, &y1);
    *w = x1 - x0; *h = y1 - y0; *ox = x0; *oy = y0;
    if (*w <= 0 || *h <= 0) { *w = *h = 0; return true; } /* blank glyph (space) */
    if (*w > 1024 || *h > 1024) return false;
    size_t need = (size_t)(*w) * (size_t)(*h);
    if (need > ctx->raster_scratch_cap) return false;
    stbtt_MakeGlyphBitmapSubpixel(&f->info, ctx->raster_scratch, *w, *h, *w, s, s, shift_x, 0, glyph);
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
