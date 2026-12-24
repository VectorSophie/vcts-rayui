/* Typography: variable-font instances, shaping (kerning, features), fallback across scripts, line breaks, long text,
 * letter spacing, metrics, synthetic styles, runtime face replacement, bounded caches and steady-state allocation. */
#include "rayui.h"
#include "test_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef RAYUI_FONT_DIR
#define RAYUI_FONT_DIR "fonts"
#endif

int t_checks, t_failed;
static double T;
size_t rui__hb_heap_allocs(void); /* hbmem.c: HarfBuzz allocations, process-wide */

static rui_font mona, hubot, martian, cjk;

static rui_ctx *mk(void) {
    rui_ctx *c = rui_create(NULL);
    if (!c) exit(2);
    mona = rui_font_add_file(c, RAYUI_FONT_DIR "/MonaSans-Variable.ttf", 0);
    hubot = rui_font_add_file(c, RAYUI_FONT_DIR "/HubotSans-Variable.ttf", 0);
    martian = rui_font_add_file(c, RAYUI_FONT_DIR "/MartianMono-Variable.ttf", 0);
    cjk = rui_font_add_file(c, RAYUI_FONT_DIR "/Pretendard-Regular.otf", 0);
    if (mona == RUI_NO_FONT || hubot == RUI_NO_FONT || martian == RUI_NO_FONT || cjk == RUI_NO_FONT) {
        fprintf(stderr, "fonts missing in %s\n", RAYUI_FONT_DIR);
        exit(2);
    }
    return c;
}

static rui_font weight(rui_ctx *c, rui_font base, float w) {
    return rui_font_variant(c, base, &(rui_font_axis){ RUI_AXIS_WEIGHT, w }, 1, NULL);
}

typedef struct { const char *text; rui_font font; float size, tracking; uint8_t overflow; float w; } one_text;
static void build_one(rui_ctx *c, const one_text *t) {
    rui_box b = { .dir = RUI_COL, .w = t->w > 0 ? rui_fixed(t->w) : rui_fit() };
    rui_box_begin(c, rui_id_str(c, "box"), &b);
    rui_text(c, t->text, &(rui_text_style){ .font = t->font, .size = t->size, .tracking = t->tracking,
                                             .overflow = t->overflow, .w = t->w > 0 ? rui_grow(1) : rui_fit(),
                                             .color = { 255, 255, 255, 255 } });
    rui_box_end(c);
}
static void frame_one(rui_ctx *c, const one_text *t) {
    T += 1.0 / 60.0;
    rui_begin_frame(c, 1200, 4000, 1, T);
    build_one(c, t);
    rui_end_frame(c);
}
/* total atlas coverage under the frame's glyph quads: a weight measure */
static double ink(rui_ctx *c, const one_text *t) {
    frame_one(c, t);
    frame_one(c, t);
    const rui_draw_list *dl = rui_get_draw_list(c);
    double sum = 0;
    for (uint32_t i = 0; i < dl->quad_count; i++) {
        const rui_quad *q = &dl->quads[i];
        for (int v = q->v0; v < q->v1; v++)
            for (int u = q->u0; u < q->u1; u++) sum += dl->atlas_pixels[(size_t)v * dl->atlas_size + (size_t)u] / 255.0;
    }
    return sum;
}
static rui_rect box_rect(rui_ctx *c) {
    rui_rect r = { 0, 0, 0, 0 };
    rui_get_rect(c, rui_id_str(c, "box"), &r);
    return r;
}
static float width_of(rui_ctx *c, rui_font f, const char *s, float tracking) {
    one_text t = { s, f, 14, tracking, 0, 0 };
    frame_one(c, &t);
    return box_rect(c).w;
}

static void test_variable_axes(void) {
    rui_ctx *c = mk();
    rui_font w4 = weight(c, mona, 400), w7 = weight(c, mona, 700);
    CHECK(w4 != RUI_NO_FONT && w7 != RUI_NO_FONT && w4 != w7);
    double i2 = ink(c, &(one_text){ "Activity", mona, 14, 0, 0, 0 });
    double i4 = ink(c, &(one_text){ "Activity", w4, 14, 0, 0, 0 });
    double i7 = ink(c, &(one_text){ "Activity", w7, 14, 0, 0, 0 });
    CHECKF(i2 < i4 * 0.7 && i4 < i7 * 0.8, "ink wght200 %.1f, 400 %.1f, 700 %.1f", i2, i4, i7);
    rui_font narrow = rui_font_variant(c, hubot, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 600 }, { RUI_AXIS_WIDTH, 75 } }, 2, NULL);
    rui_font wide = rui_font_variant(c, hubot, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 600 }, { RUI_AXIS_WIDTH, 125 } }, 2, NULL);
    float wn = width_of(c, narrow, "Protection", 0), ww = width_of(c, wide, "Protection", 0);
    CHECKF(ww > wn * 1.3f, "width axis: %.1f vs %.1f", wn, ww);
    /* a variant of a variant keeps the base axes it does not override */
    rui_font wide4 = rui_font_variant(c, wide, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
    CHECK(width_of(c, wide4, "Protection", 0) > wn * 1.25f);
    rui_font_metrics m;
    CHECK(rui_font_get_metrics(c, w4, 100, &m) && m.axis_count == 2 && m.units_per_em == 1000);
    CHECKF(m.ascent > 108 && m.ascent < 110 && m.descent < -31 && m.descent > -33, "metrics %.1f %.1f", m.ascent, m.descent);
    CHECK(rui_font_get_metrics(c, cjk, 100, &m) && m.axis_count == 0);
    CHECK(rui_font_variant(c, RUI_NO_FONT, NULL, 0, NULL) == RUI_NO_FONT);
    rui_destroy(c);
}

static void test_shaping(void) {
    rui_ctx *c = mk();
    rui_font w4 = weight(c, mona, 400);
    /* kerning (Mona's kerning is in GPOS extension lookups) */
    float av = width_of(c, w4, "AV", 0), a = width_of(c, w4, "A", 0), v = width_of(c, w4, "V", 0);
    CHECKF(av < a + v - 0.5f, "kerning: AV %.2f, A+V %.2f", av, a + v);
    /* features: tabular figures make every digit the same width */
    rui_font tnum = rui_font_variant(c, w4, NULL, 0, "tnum");
    CHECK(tnum != RUI_NO_FONT);
    float t1 = width_of(c, tnum, "1111", 0), t0 = width_of(c, tnum, "0000", 0);
    float p1 = width_of(c, w4, "1111", 0), p0 = width_of(c, w4, "0000", 0);
    CHECKF(t1 > t0 - 0.01f && t1 < t0 + 0.01f && (p0 - p1) > 1.0f, "tnum %.2f/%.2f, proportional %.2f/%.2f", t1, t0, p1, p0);
    /* letter spacing: one em fraction per cluster */
    float base = width_of(c, w4, "Protection", 0), tracked = width_of(c, w4, "Protection", 0.1f);
    CHECKF(tracked > base + 13.0f && tracked < base + 15.0f, "tracking %.2f -> %.2f", base, tracked);
    /* the monospace stays monospaced */
    rui_font mono = rui_font_variant(c, martian, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 400 }, { RUI_AXIS_WIDTH, 100 } }, 2, NULL);
    float m1 = width_of(c, mono, "iiii", 0), m2 = width_of(c, mono, "MMMM", 0);
    CHECKF(m1 > m2 - 0.01f && m1 < m2 + 0.01f, "mono %.2f %.2f", m1, m2);
    rui_destroy(c);
}

static void test_fallback_and_scripts(void) {
    rui_ctx *c = mk();
    rui_font w4 = weight(c, mona, 400);
    CHECK(!rui_font_has_glyph(c, w4, 0xD55C) && rui_font_has_glyph(c, cjk, 0xD55C) && rui_font_has_glyph(c, w4, 'A'));
    float before = width_of(c, w4, "한국어", 0);
    CHECK(rui_font_set_fallback(c, w4, cjk));
    float after = width_of(c, w4, "한국어", 0);
    CHECKF(after > 30 && after != before, "Hangul via fallback: %.1f (without: %.1f)", after, before);
    /* mixed text: Latin stays in Mona (kerned), Hangul and Kana come from the fallback */
    const char *mixed = "Policy 정책 · ログ AV";
    one_text t = { mixed, w4, 14, 0, 0, 0 };
    double i = ink(c, &t);
    CHECK(i > 50);
    const rui_draw_list *dl = rui_get_draw_list(c);
    CHECKF(dl->quad_count == 13, "%u glyph quads", dl->quad_count); /* 13 visible glyphs; spaces draw nothing */
    float mw = width_of(c, w4, mixed, 0);
    float parts = width_of(c, w4, "Policy ", 0) + width_of(c, w4, "정책", 0) + width_of(c, w4, " · ", 0) +
                  width_of(c, w4, "ログ", 0) + width_of(c, w4, " AV", 0);
    CHECKF(mw > parts - 1.0f && mw < parts + 1.0f, "mixed %.2f vs parts %.2f", mw, parts); /* spaces from Mona, as CSS */
    /* decomposed Hangul jamo compose into a syllable when the font supports it (Hangul shaper) */
    float syll = width_of(c, cjk, "\xED\x95\x9C", 0);              /* 한 U+D55C */
    float jamo = width_of(c, cjk, "\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB", 0); /* ᄒ ᅡ ᆫ */
    CHECKF(jamo < syll * 1.6f, "jamo sequence %.2f vs syllable %.2f", jamo, syll);
    rui_destroy(c);
}

static void test_lines_and_long_text(void) {
    rui_ctx *c = mk();
    rui_font w4 = weight(c, mona, 400);
    float lh = 0;
    { one_text t = { "one", w4, 14, 0, RUI_TEXT_WRAP, 300 }; frame_one(c, &t); lh = box_rect(c).h; }
    struct { const char *s; int lines; } cases[] = {
        { "a\nb", 2 }, { "\na", 2 }, { "a\n\nb", 3 }, { "a\n", 2 }, { "\n\n", 3 }, { "", 1 }, /* textarea rules */
    };
    for (size_t k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        one_text t = { cases[k].s, w4, 14, 0, RUI_TEXT_WRAP, 300 };
        frame_one(c, &t);
        float h = box_rect(c).h;
        int lines = (int)(h / lh + 0.5f);
        CHECKF(lines == cases[k].lines, "case %zu: %d lines (h %.1f, line %.1f)", k, lines, h, lh);
    }
    /* longer than a shaping chunk, with and without spaces: widths add up, wrapping terminates */
    static char spaced[6000], solid[3000];
    for (int k = 0; k < 600; k++) memcpy(spaced + k * 9, "evidence ", 9);
    spaced[5399] = 0;
    memset(solid, 'x', 2999);
    solid[2999] = 0;
    rui_theme th = *rui_get_theme(c);
    th.font[RUI_F_BODY] = w4;
    rui_set_theme(c, &th); /* rui_measure_text: widths beyond the frame */
    float ws = rui_measure_text(c, spaced, RUI_F_BODY, 14), w1 = rui_measure_text(c, "evidence ", RUI_F_BODY, 14);
    CHECKF(ws > w1 * 599.0f && ws < w1 * 601.0f, "long spaced: %.1f vs %.1f per word", ws, w1);
    float wx = rui_measure_text(c, solid, RUI_F_BODY, 14), x1 = rui_measure_text(c, "x", RUI_F_BODY, 14);
    float pair = rui_measure_text(c, "xx", RUI_F_BODY, 14) - x1; /* Mona kerns x-x; chunk splits inside a word lose it */
    float want = x1 + 2998.0f * pair;
    CHECKF(wx > want - 4.0f && wx < want + 4.0f, "long solid: %.1f, expected %.1f", wx, want);
    one_text wrapped = { spaced, w4, 14, 0, RUI_TEXT_WRAP, 400 };
    frame_one(c, &wrapped);
    CHECKF(box_rect(c).h > lh * 80, "%.0f lines", box_rect(c).h / lh);
    one_text wrapped2 = { solid, w4, 14, 0, RUI_TEXT_WRAP, 400 };
    frame_one(c, &wrapped2);
    CHECK(box_rect(c).h > lh * 40);
    /* invalid UTF-8 is drawn as replacement characters, never read past the end */
    float bad = width_of(c, w4, "ab\xC3", 0);
    CHECK(bad > width_of(c, w4, "ab", 0));
    rui_destroy(c);
}

static void test_synthetic_and_replace(void) {
    rui_ctx *c = mk();
    rui_font k = rui_font_variant(c, cjk, NULL, 0, NULL);
    double plain = ink(c, &(one_text){ "보안 정책", k, 16, 0, 0, 0 });
    CHECK(rui_font_set_synthetic(c, k, 0.03f, 0));
    double bold = ink(c, &(one_text){ "보안 정책", k, 16, 0, 0, 0 });
    CHECKF(bold > plain * 1.15, "synthetic bold %.1f -> %.1f", plain, bold);
    CHECK(rui_font_set_synthetic(c, k, 0, 0));
    /* replacing a face keeps handles and their variants working with the new face */
    rui_font w4 = weight(c, mona, 400);
    float before = width_of(c, w4, "iiiiii", 0);
    CHECK(rui_font_replace_file(c, mona, RAYUI_FONT_DIR "/MartianMono-Variable.ttf", 0));
    float after = width_of(c, w4, "iiiiii", 0);
    CHECKF(after > before * 1.5f, "replaced: %.1f -> %.1f", before, after);
    CHECK(width_of(c, mona, "MMMMMM", 0) > after - 0.1f && width_of(c, mona, "MMMMMM", 0) < after + 0.1f);
    CHECK(!rui_font_replace_file(c, mona, RAYUI_FONT_DIR "/does-not-exist.ttf", 0));
    CHECK(!rui_font_replace_memory(c, mona, "not a font at all", 17, 0, true));
    CHECK(width_of(c, w4, "iiiiii", 0) > after - 0.1f); /* a failed replacement changes nothing */
    /* invalid data is refused without leaks (sanitizer builds check) */
    static const unsigned char junk[64] = { 0, 1, 0, 0 };
    CHECK(rui_font_add_memory(c, junk, sizeof junk, 0, true) == RUI_NO_FONT);
    CHECK(rui_font_add_memory(c, junk, sizeof junk, 0, false) == RUI_NO_FONT);
    CHECK(rui_font_add_file(c, RAYUI_FONT_DIR "/MonaSans-OFL.txt", 0) == RUI_NO_FONT);
    rui_destroy(c);
}

/* rui_draw_text in custom painting honours the style's font, tracking and line height */
static rui_font g_paint_font;
static void paint_text(rui_ctx *c, rui_rect r, void *u) {
    (void)u;
    rui_draw_text(c, r.x, r.y, "Activity", &(rui_text_style){ .font = g_paint_font, .size = 14, .color = { 255, 255, 255, 255 } });
}
static double paint_ink(rui_ctx *c, rui_font f) {
    g_paint_font = f;
    double sum = 0;
    for (int k = 0; k < 2; k++) {
        T += 0.016;
        rui_begin_frame(c, 400, 100, 1, T);
        rui_custom(c, rui_fixed(200), rui_fixed(40), paint_text, NULL);
        rui_end_frame(c);
    }
    const rui_draw_list *dl = rui_get_draw_list(c);
    for (uint32_t i = 0; i < dl->quad_count; i++) {
        const rui_quad *q = &dl->quads[i];
        for (int v = q->v0; v < q->v1; v++)
            for (int u = q->u0; u < q->u1; u++) sum += dl->atlas_pixels[(size_t)v * dl->atlas_size + (size_t)u] / 255.0;
    }
    return sum;
}

static void test_paint_text_font(void) {
    rui_ctx *c = mk();
    double light = paint_ink(c, weight(c, mona, 300)), bold = paint_ink(c, weight(c, mona, 800));
    CHECKF(bold > light * 1.5, "custom-painted text weight: 300 %.1f, 800 %.1f", light, bold);
    rui_destroy(c);
}

static void build_page(rui_ctx *c, void *u) {
    int seed = *(int *)u;
    rui_box b = { .dir = RUI_COL, .w = rui_fixed(500) };
    rui_box_begin(c, 0, &b);
    for (int i = 0; i < 60; i++)
        rui_textf(c, &(rui_text_style){ .overflow = RUI_TEXT_WRAP, .w = rui_grow(1) },
                  "Row %d: 세션 %d recorded a finding in .claude/settings.json", i + seed, i * 7 + seed);
    rui_box_end(c);
}

static void test_caches(void) {
    rui_ctx *c = mk();
    rui_font w4 = weight(c, mona, 400);
    rui_font_set_fallback(c, w4, cjk);
    rui_theme th = *rui_get_theme(c);
    th.font[RUI_F_BODY] = w4;
    rui_set_theme(c, &th);
    int seed = 0;
    for (int f = 0; f < 5; f++) { T += 0.016; rui_begin_frame(c, 800, 2000, 1, T); build_page(c, &seed); rui_end_frame(c); }
    size_t hb_allocs = rui__hb_heap_allocs();
    rui_stats s0 = rui_get_stats(c);
    for (int f = 0; f < 50; f++) { T += 0.016; rui_begin_frame(c, 800, 2000, 1, T); build_page(c, &seed); rui_end_frame(c); }
    rui_stats s1 = rui_get_stats(c);
    CHECKF(s1.shape_misses == s0.shape_misses, "repeat frames shaped %llu strings", (unsigned long long)(s1.shape_misses - s0.shape_misses));
    CHECKF(rui__hb_heap_allocs() == hb_allocs, "HarfBuzz allocated %zu times in steady state", rui__hb_heap_allocs() - hb_allocs);
    /* a stream of new strings: shaping keeps working inside fixed memory */
    for (int f = 0; f < 400; f++) { seed = f * 61; T += 0.016; rui_begin_frame(c, 800, 2000, 1, T); build_page(c, &seed); rui_end_frame(c); }
    rui_stats s2 = rui_get_stats(c);
    CHECK(s2.bytes_reserved == s1.bytes_reserved);
    CHECKF(s2.shape_misses - s1.shape_misses > 20000, "%llu misses", (unsigned long long)(s2.shape_misses - s1.shape_misses));
    CHECKF(rui__hb_heap_allocs() - hb_allocs < 200, "HarfBuzz allocations under churn: %zu", rui__hb_heap_allocs() - hb_allocs);
    CHECK(s2.text_heap_bytes > 0 && s2.text_heap_bytes < (4u << 20));
    rui_destroy(c);
}

/* The system fallback is a chain: on Korean Windows the first font (Malgun Gothic) lacks Japanese forms such as 済
 * and symbols such as ✕, which then drew as boxes (found in the specimen on a Korean Windows 11 desktop). */
#if defined(_WIN32)
static int file_exists(const char *p) { FILE *f = fopen(p, "rb"); if (f) fclose(f); return f != NULL; }
#endif
static void test_system_fallback_chain(void) {
    rui_ctx *c = mk();
    rui_font sys = rui_font_add_system_fallback(c);
    if (sys == RUI_NO_FONT) { printf("  (no system CJK font: skipped)\n"); rui_destroy(c); return; }
    CHECK(rui_font_covers(c, sys, 0x3042)); /* あ: every candidate's first choice has kana */
    const uint32_t probe[] = { 0x6E08, 0x2715, 0xAC00, 0x3042 }; /* 済 ✕ 가 あ */
    for (size_t i = 0; i < 4; i++) CHECK(!rui_font_has_glyph(c, sys, probe[i]) || rui_font_covers(c, sys, probe[i]));
#if defined(_WIN32)
    char a[260], b[260], d[260];
    const char *w = getenv("WINDIR");
    snprintf(a, sizeof a, "%s\\Fonts\\malgun.ttf", w ? w : "C:\\Windows");
    snprintf(b, sizeof b, "%s\\Fonts\\YuGothM.ttc", w ? w : "C:\\Windows");
    snprintf(d, sizeof d, "%s\\Fonts\\seguisym.ttf", w ? w : "C:\\Windows");
    if (file_exists(a) && file_exists(b) && file_exists(d))
        for (size_t i = 0; i < 4; i++) CHECKF(rui_font_covers(c, sys, probe[i]), "U+%04X not covered by the system chain", (unsigned)probe[i]);
#endif
    rui_destroy(c);
}

int main(void) {
    RUN(test_variable_axes);
    RUN(test_shaping);
    RUN(test_fallback_and_scripts);
    RUN(test_system_fallback_chain);
    RUN(test_lines_and_long_text);
    RUN(test_synthetic_and_replace);
    RUN(test_caches);
    RUN(test_paint_text_font);
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
