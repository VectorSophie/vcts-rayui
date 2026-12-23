/* Headless tests for the core: layout, input resolution, frame skipping, capacity limits, text, atlas, allocations. */
#include "rayui.h"
#include "sample_ui.h"
#include "swr.h"
#include "test_util.h"

#include <math.h>
#include <string.h>

int t_checks, t_failed;

/* ---- counting allocator --------------------------------------------------------------------------------------- */
static size_t g_allocs, g_live_bytes, g_peak_bytes;
static void *count_alloc(size_t n, void *u) {
    (void)u;
    size_t *p = malloc(n + 16);
    if (!p) return NULL;
    p[0] = n;
    g_allocs++;
    g_live_bytes += n;
    if (g_live_bytes > g_peak_bytes) g_peak_bytes = g_live_bytes;
    return (char *)p + 16;
}
static void count_free(void *ptr, void *u) {
    (void)u;
    if (!ptr) return;
    size_t *p = (size_t *)(void *)((char *)ptr - 16);
    g_live_bytes -= p[0];
    free(p);
}

static rui_ctx *make_ctx(void) {
    rui_ctx *ctx = rui_create(NULL);
    if (ctx && !sample_fonts(ctx, NULL)) { fprintf(stderr, "fonts missing (configure with RAYUI_FETCH_FONTS=ON)\n"); exit(2); }
    return ctx;
}

static double g_time;
static rui_frame_result frame(rui_ctx *ctx, void (*build)(rui_ctx *, void *), void *u, float w, float h) {
    g_time += 1.0 / 60.0;
    rui_begin_frame(ctx, w, h, 1.0f, g_time);
    build(ctx, u);
    return rui_end_frame(ctx);
}

/* runs frames until the core stops asking for another pass */
static rui_frame_result settle(rui_ctx *ctx, void (*build)(rui_ctx *, void *), void *u, float w, float h) {
    rui_frame_result r;
    int n = 0;
    do { r = frame(ctx, build, u, w, h); } while ((r.again || r.wake_in >= 0) && ++n < 60);
    return r;
}

/* ---- tests ---------------------------------------------------------------------------------------------------- */
static void test_create_destroy(void) {
    rui_config c = rui_config_default();
    c.alloc = count_alloc; c.free = count_free;
    g_live_bytes = 0;
    rui_ctx *ctx = rui_create(&c);
    CHECK(ctx != NULL);
    if (!ctx) return;
    rui_stats st = rui_get_stats(ctx);
    CHECKF(st.bytes_reserved == g_live_bytes, "reserved %zu live %zu", st.bytes_reserved, g_live_bytes);
    CHECKF(st.bytes_reserved < 4u << 20, "default context reserves %zu bytes", st.bytes_reserved);
    rui_destroy(ctx);
    CHECKF(g_live_bytes == 0, "leaked %zu bytes", g_live_bytes);
    rui_destroy(NULL);
}

static void build_layout(rui_ctx *ctx, void *u) {
    (void)u;
    rui_box row = { .dir = RUI_ROW, .w = rui_fixed(300), .h = rui_fixed(40), .gap = 10, .pad_l = 5, .pad_r = 5 };
    rui_box_begin(ctx, rui_id_str(ctx, "row"), &row);
    rui_box a = { .w = rui_fixed(50), .h = rui_grow(1) };
    rui_box_begin(ctx, rui_id_str(ctx, "a"), &a); rui_box_end(ctx);
    rui_box b = { .w = rui_grow(1), .h = rui_fixed(20) };
    rui_box_begin(ctx, rui_id_str(ctx, "b"), &b); rui_box_end(ctx);
    rui_box c = { .w = rui_grow(2), .h = rui_pct(0.5f) };
    rui_box_begin(ctx, rui_id_str(ctx, "c"), &c); rui_box_end(ctx);
    rui_box_end(ctx);
}

static bool rect_is(rui_ctx *ctx, const char *name, float x, float y, float w, float h) {
    rui_rect r;
    rui_push_id(ctx, 0); /* names were hashed at the root scope */
    rui_pop_id(ctx);
    if (!rui_get_rect(ctx, rui_id_str(ctx, name), &r)) return false;
    bool ok = fabsf(r.x - x) < 0.01f && fabsf(r.y - y) < 0.01f && fabsf(r.w - w) < 0.01f && fabsf(r.h - h) < 0.01f;
    if (!ok) fprintf(stderr, "  %s: %.2f %.2f %.2f %.2f, want %.2f %.2f %.2f %.2f\n", name, r.x, r.y, r.w, r.h, x, y, w, h);
    return ok;
}

/* rui_get_rect only knows boxes that have state: give them some */
static void build_layout_hit(rui_ctx *ctx, void *u) {
    (void)u;
    rui_box row = { .dir = RUI_ROW, .w = rui_fixed(300), .h = rui_fixed(40), .gap = 10, .pad_l = 5, .pad_r = 5, .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "row"), &row);
    rui_box a = { .w = rui_fixed(50), .h = rui_grow(1), .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "a"), &a); rui_box_end(ctx);
    rui_box b = { .w = rui_grow(1), .h = rui_fixed(20), .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "b"), &b); rui_box_end(ctx);
    rui_box c = { .w = rui_grow(2), .h = rui_pct(0.5f), .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "c"), &c); rui_box_end(ctx);
    rui_box_end(ctx);
}

static void test_layout_row(void) {
    rui_ctx *ctx = make_ctx();
    (void)build_layout;
    frame(ctx, build_layout_hit, NULL, 400, 300);
    /* inner 290, gaps 20, fixed 50 -> 220 free: b 73.33, c 146.67 */
    CHECK(rect_is(ctx, "row", 0, 0, 300, 40));
    CHECK(rect_is(ctx, "a", 5, 0, 50, 40));
    CHECK(rect_is(ctx, "b", 65, 0, 220.0f / 3.0f, 20));
    CHECK(rect_is(ctx, "c", 65 + 220.0f / 3.0f + 10, 0, 440.0f / 3.0f, 20));
    rui_destroy(ctx);
}

static void build_fit(rui_ctx *ctx, void *u) {
    (void)u;
    rui_box col = { .dir = RUI_COL, .pad_t = 4, .pad_b = 4, .pad_l = 6, .pad_r = 6, .gap = 3, .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "col"), &col);
    rui_spacer(ctx, rui_fixed(100), rui_fixed(10));
    rui_spacer(ctx, rui_fixed(40), rui_fixed(20));
    rui_box_end(ctx);
    rui_box cen = { .dir = RUI_ROW, .w = rui_fixed(200), .h = rui_fixed(50), .align_main = RUI_ALIGN_CENTER,
                    .align_cross = RUI_ALIGN_END, .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "cen"), &cen);
    rui_box k = { .w = rui_fixed(20), .h = rui_fixed(10), .flags = RUI_BOX_HIT };
    rui_box_begin(ctx, rui_id_str(ctx, "k"), &k); rui_box_end(ctx);
    rui_box_end(ctx);
}

static void test_layout_fit_align(void) {
    rui_ctx *ctx = make_ctx();
    frame(ctx, build_fit, NULL, 400, 300);
    CHECK(rect_is(ctx, "col", 0, 0, 112, 41));
    CHECK(rect_is(ctx, "cen", 0, 41, 200, 50));
    CHECK(rect_is(ctx, "k", 90, 81, 20, 10));
    rui_destroy(ctx);
}

static void test_text_measure_fallback(void) {
    rui_ctx *ctx = make_ctx();
    float w = rui_measure_text(ctx, "Hello", RUI_F_BODY, 13);
    CHECKF(w > 25 && w < 45, "width %f", w);
    CHECK(rui_measure_text(ctx, "Hello##hidden", RUI_F_BODY, 13) == w);
    float k = rui_measure_text(ctx, "한국어", RUI_F_BODY, 13);
    CHECKF(k > 30, "hangul via fallback measured %f", k);
    float bad = rui_measure_text(ctx, "\xff\xfe\xc3", RUI_F_BODY, 13); /* invalid UTF-8 must not crash */
    CHECK(bad >= 0);
    rui_destroy(ctx);
}

static void build_static(rui_ctx *ctx, void *u) {
    (void)u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10, .gap = 6, .w = rui_grow(1), .h = rui_grow(1) };
    rui_box_begin(ctx, 0, &b);
    rui_text(ctx, "Static text", NULL);
    rui_button(ctx, "Button");
    rui_box_end(ctx);
}

static void test_frame_skip(void) {
    rui_ctx *ctx = make_ctx();
    rui_frame_result r = frame(ctx, build_static, NULL, 300, 200);
    CHECK(r.changed);
    r = settle(ctx, build_static, NULL, 300, 200);
    r = frame(ctx, build_static, NULL, 300, 200);
    CHECK(!r.changed);
    CHECK(r.wake_in < 0);
    r = frame(ctx, build_static, NULL, 301, 200);
    CHECK(r.changed);
    rui_invalidate(ctx);
    r = frame(ctx, build_static, NULL, 301, 200);
    CHECK(r.changed);
    rui_destroy(ctx);
}

typedef struct { int clicks; } click_state;
static void build_click(rui_ctx *ctx, void *u) {
    click_state *s = u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10 };
    rui_box_begin(ctx, 0, &b);
    if (rui_button(ctx, "Press")) s->clicks++;
    rui_box_end(ctx);
}

static void test_click_resolution(void) {
    rui_ctx *ctx = make_ctx();
    click_state s = { 0 };
    settle(ctx, build_click, &s, 300, 200);
    rui_rect r;
    CHECK(rui_get_rect(ctx, rui_id_str(ctx, "Press"), &r));
    float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    /* press and release between two frames (a quick click while the loop slept) still counts once */
    rui_input_mouse_move(ctx, cx, cy);
    rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, true);
    rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, false);
    frame(ctx, build_click, &s, 300, 200);
    CHECK(s.clicks == 1);
    /* press inside, release outside: no click */
    rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, true);
    frame(ctx, build_click, &s, 300, 200);
    rui_input_mouse_move(ctx, 290, 190);
    rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, false);
    frame(ctx, build_click, &s, 300, 200);
    CHECK(s.clicks == 1);
    /* keyboard: Tab to focus, Enter to activate */
    rui_input_key(ctx, RUI_KEY_TAB, 0, true, false);
    frame(ctx, build_click, &s, 300, 200);
    CHECK(rui_focused(ctx) == rui_id_str(ctx, "Press"));
    rui_input_key(ctx, RUI_KEY_ENTER, 0, true, false);
    frame(ctx, build_click, &s, 300, 200);
    CHECK(s.clicks == 2);
    rui_destroy(ctx);
}

typedef struct { int rows, first, last; int sel; } list_state;
static void build_list(rui_ctx *ctx, void *u) {
    list_state *s = u;
    rui_list_begin(ctx, "big", &(rui_list_opts){ .count = s->rows, .row_height = 20, .selected = &s->sel, .h = rui_fixed(200) },
                   &s->first, &s->last);
    for (int i = s->first; i < s->last; i++) {
        rui_list_row_begin(ctx, i);
        rui_textf(ctx, NULL, "row %d", i);
        rui_list_row_end(ctx);
    }
    rui_list_end(ctx);
}

static void test_virtual_list(void) {
    rui_ctx *ctx = make_ctx();
    list_state s = { 1000000, 0, 0, -1 };
    settle(ctx, build_list, &s, 300, 400);
    rui_stats st = rui_get_stats(ctx);
    CHECKF(s.last - s.first <= 12, "visible rows %d..%d", s.first, s.last);
    CHECKF(st.nodes < 64, "nodes %u for a million-row list", st.nodes);
    /* scroll far down with the wheel */
    rui_input_mouse_move(ctx, 100, 100);
    for (int i = 0; i < 50; i++) rui_input_scroll(ctx, 0, -10);
    settle(ctx, build_list, &s, 300, 400);
    CHECKF(s.first > 0, "first %d after scrolling", s.first);
    /* keyboard: focus list, End jumps to the last row */
    rui_set_focus(ctx, rui_id_str(ctx, "big"));
    frame(ctx, build_list, &s, 300, 400);
    rui_input_key(ctx, RUI_KEY_END, 0, true, false);
    settle(ctx, build_list, &s, 300, 400);
    CHECK(s.sel == s.rows - 1);
    CHECKF(s.last == s.rows, "last %d", s.last);
    rui_destroy(ctx);
}

static void build_many(rui_ctx *ctx, void *u) {
    int n = *(int *)u;
    for (int i = 0; i < n; i++) rui_textf(ctx, NULL, "%d", i);
}

static void test_node_overflow(void) {
    rui_config c = rui_config_default();
    c.max_nodes = 64; c.max_quads = 128;
    rui_ctx *ctx = rui_create(&c);
    CHECK(sample_fonts(ctx, NULL));
    int n = 500;
    frame(ctx, build_many, &n, 300, 4000);
    rui_stats st = rui_get_stats(ctx);
    CHECK(st.nodes_dropped > 0);
    CHECK(st.nodes <= 64);
    CHECK(st.quads <= 128);
    rui_destroy(ctx);
}

static int enc(uint32_t cp, char *o) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

static void build_glyph_storm(rui_ctx *ctx, void *u) {
    int base = *(int *)u;
    char buf[64];
    rui_box b = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1), .flags = RUI_BOX_CLIP };
    rui_box_begin(ctx, 0, &b);
    for (int line = 0; line < 30; line++) {
        int k = 0;
        for (int i = 0; i < 16; i++) k += enc((uint32_t)(0xAC00 + base + line * 16 + i), buf + k);
        buf[k] = 0;
        rui_text(ctx, buf, &(rui_text_style){ .size = 22 });
    }
    rui_box_end(ctx);
}

static void test_atlas_pressure(void) {
    /* a small atlas and a stream of distinct Hangul syllables: must reset and keep going, never grow past the cap */
    rui_config c = rui_config_default();
    c.atlas_min = 128; c.atlas_max = 256;
    rui_ctx *ctx = rui_create(&c);
    CHECK(sample_fonts(ctx, NULL));
    for (int base = 0; base < 4000; base += 480) frame(ctx, build_glyph_storm, &base, 600, 900);
    rui_stats st = rui_get_stats(ctx);
    CHECK(st.atlas_size <= 256);
    CHECKF(st.atlas_resets > 0, "resets %u", st.atlas_resets);
    rui_destroy(ctx);
}

static void test_steady_state_allocations(void) {
    rui_config c = rui_config_default();
    c.alloc = count_alloc; c.free = count_free;
    rui_ctx *ctx = rui_create(&c);
    CHECK(sample_fonts(ctx, NULL));
    sample_state s;
    sample_state_init(&s, 5000);
    for (int i = 0; i < 30; i++) frame(ctx, (void (*)(rui_ctx *, void *))sample_ui, &s, 900, 600);
    size_t before = g_allocs;
    for (int i = 0; i < 200; i++) {
        rui_input_mouse_move(ctx, (float)(300 + i % 400), (float)(100 + i % 300));
        if (i % 20 == 0) rui_input_scroll(ctx, 0, -1);
        frame(ctx, (void (*)(rui_ctx *, void *))sample_ui, &s, 900, 600);
    }
    CHECKF(g_allocs == before, "%zu allocations in 200 steady-state frames", g_allocs - before);
    rui_destroy(ctx);
}

typedef struct { char buf[32]; bool changed; } input_state;
static void build_input(rui_ctx *ctx, void *u) {
    input_state *s = u;
    s->changed = rui_text_input(ctx, "field", s->buf, sizeof s->buf, NULL);
}

static void test_text_input(void) {
    rui_ctx *ctx = make_ctx();
    input_state s;
    memset(&s, 0, sizeof s);
    settle(ctx, build_input, &s, 300, 100);
    rui_set_focus(ctx, rui_id_str(ctx, "field"));
    frame(ctx, build_input, &s, 300, 100);
    const uint32_t cps[] = { 'a', 0xD55C, 0xAE00, 'z' };
    for (int i = 0; i < 4; i++) rui_input_char(ctx, cps[i]);
    frame(ctx, build_input, &s, 300, 100);
    CHECK(s.changed);
    CHECK(strcmp(s.buf, "a\xED\x95\x9C\xEA\xB8\x80z") == 0);
    rui_input_key(ctx, RUI_KEY_LEFT, 0, true, false);
    rui_input_key(ctx, RUI_KEY_BACKSPACE, 0, true, false); /* removes a whole Hangul syllable */
    frame(ctx, build_input, &s, 300, 100);
    CHECK(strcmp(s.buf, "a\xED\x95\x9Cz") == 0);
    rui_input_key(ctx, RUI_KEY_A, RUI_MOD_CTRL, true, false);
    rui_input_char(ctx, 'q');
    frame(ctx, build_input, &s, 300, 100);
    CHECK(strcmp(s.buf, "q") == 0);
    for (int i = 0; i < 100; i++) rui_input_char(ctx, 0x1F600); /* overflow the 32-byte buffer with 4-byte emoji */
    frame(ctx, build_input, &s, 300, 100);
    CHECK(strlen(s.buf) <= 31);
    CHECK(strlen(s.buf) % 4 == 1); /* only whole codepoints were inserted */
    rui_rect caret;
    CHECK(rui_text_input_caret(ctx, &caret));
    rui_destroy(ctx);
}

typedef struct { int chosen; } menu_state;
static void build_menu(rui_ctx *ctx, void *u) {
    menu_state *s = u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10 };
    rui_box_begin(ctx, 0, &b);
    if (rui_button(ctx, "Open")) rui_popup_open_at_widget(ctx, "menu", rui_id_str(ctx, "Open"));
    rui_box_end(ctx);
    if (rui_popup_begin(ctx, "menu", rui_fixed(160))) {
        if (rui_menu_item(ctx, "First", NULL)) s->chosen = 1;
        if (rui_menu_item(ctx, "Second", NULL)) s->chosen = 2;
        rui_popup_end(ctx);
    }
}

static void click_at(rui_ctx *ctx, float x, float y) {
    rui_input_mouse_move(ctx, x, y);
    rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, true);
    rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, false);
}

static void test_popup_menu(void) {
    rui_ctx *ctx = make_ctx();
    menu_state s = { 0 };
    settle(ctx, build_menu, &s, 400, 300);
    rui_rect r;
    CHECK(rui_get_rect(ctx, rui_id_str(ctx, "Open"), &r));
    click_at(ctx, r.x + 5, r.y + 5);
    settle(ctx, build_menu, &s, 400, 300);
    CHECK(rui_popup_is_open(ctx, "menu"));
    /* click outside closes it without activating anything underneath */
    click_at(ctx, 390, 290);
    settle(ctx, build_menu, &s, 400, 300);
    CHECK(!rui_popup_is_open(ctx, "menu"));
    /* open again, choose Second with the keyboard */
    click_at(ctx, r.x + 5, r.y + 5);
    settle(ctx, build_menu, &s, 400, 300);
    rui_input_key(ctx, RUI_KEY_DOWN, 0, true, false);
    frame(ctx, build_menu, &s, 400, 300);
    rui_input_key(ctx, RUI_KEY_DOWN, 0, true, false);
    frame(ctx, build_menu, &s, 400, 300);
    rui_input_key(ctx, RUI_KEY_ENTER, 0, true, false);
    settle(ctx, build_menu, &s, 400, 300);
    CHECK(s.chosen == 2);
    CHECK(!rui_popup_is_open(ctx, "menu"));
    rui_destroy(ctx);
}

static void test_place_near(void) {
    rui_rect work = { 0, 0, 1920, 1040 };
    rui_rect tray = { 1800, 1045, 24, 30 };  /* bottom taskbar, right side */
    rui_rect r = rui_place_near(tray, 360, 480, work, 12);
    CHECK(r.y + r.h <= work.y + work.h);
    CHECK(r.x + r.w <= work.x + work.w);
    rui_rect top = { 1800, 2, 24, 24 };      /* top bar */
    r = rui_place_near(top, 360, 480, work, 12);
    CHECK(r.y >= 26);
    rui_rect left = { 0, 500, 40, 600 };     /* left vertical taskbar */
    r = rui_place_near(left, 360, 480, work, 12);
    CHECK(r.x >= 40);
}

static void test_semantics(void) {
    rui_ctx *ctx = make_ctx();
    click_state s = { 0 };
    settle(ctx, build_click, &s, 300, 200);
    rui_node_info info[32];
    uint32_t n = rui_get_semantics(ctx, info, 32);
    bool found = false;
    for (uint32_t i = 0; i < n && i < 32; i++)
        if (info[i].role == RUI_ROLE_BUTTON && strcmp(info[i].label, "Press") == 0) found = true;
    CHECK(found);
    rui_destroy(ctx);
}

static int image_diff(const swr_image *a, const swr_image *b, int *maxd) {
    if (a->w != b->w || a->h != b->h) return -1;
    int bad = 0;
    *maxd = 0;
    for (int i = 0; i < a->w * a->h * 4; i++) {
        int d = abs((int)a->rgba[i] - (int)b->rgba[i]);
        if (d > *maxd) *maxd = d;
        if (d > 2) bad++;
    }
    return bad;
}

static void test_golden(void) {
    rui_ctx *ctx = make_ctx();
    sample_state s;
    sample_state_init(&s, 40);
    rui_input_mouse_move(ctx, 600, 160);
    settle(ctx, (void (*)(rui_ctx *, void *))sample_ui, &s, 900, 560);
    rui_invalidate(ctx);
    frame(ctx, (void (*)(rui_ctx *, void *))sample_ui, &s, 900, 560);
    swr_image img = { 0 }, ref = { 0 };
    swr_render(&img, rui_get_draw_list(ctx));
    const char *update = getenv("UPDATE_GOLDEN");
    const char *path = RAYUI_GOLDEN_DIR "/sample_dark.png";
    if (update && *update == '1') {
        CHECK(swr_write_png(&img, path) == 0);
        printf("  wrote %s\n", path);
    } else if (swr_read_png(&ref, path) == 0) {
        int maxd = 0, bad = image_diff(&img, &ref, &maxd);
        CHECKF(bad >= 0 && bad < img.w * img.h / 1000, "%d channels differ (max %d); run with UPDATE_GOLDEN=1 after a deliberate change", bad, maxd);
        if (bad != 0) swr_write_png(&img, "sample_dark.actual.png");
    } else {
        fprintf(stderr, "  no golden image at %s (run with UPDATE_GOLDEN=1)\n", path);
        t_failed++;
    }
    swr_write_png(&img, "sample_dark.png");
    swr_free(&img); swr_free(&ref);
    rui_destroy(ctx);
}

/* allocator that fails after a budget: creation and font loading must fail cleanly, never crash or leak */
static long g_budget;
static void *fail_alloc(size_t n, void *u) { if (g_budget-- <= 0) return NULL; return count_alloc(n, u); }

static void test_alloc_failure(void) {
    int failures = 0, created = 0;
    for (long b = 0; b < 40; b++) {
        g_budget = b;
        g_live_bytes = 0;
        rui_config c = rui_config_default();
        c.alloc = fail_alloc; c.free = count_free;
        rui_ctx *ctx = rui_create(&c);
        if (!ctx) { failures++; CHECKF(g_live_bytes == 0, "budget %ld leaked %zu", b, g_live_bytes); continue; }
        created++;
        /* font loading may fail for lack of memory too; frames must still work */
        sample_fonts(ctx, NULL);
        click_state s = { 0 };
        for (int i = 0; i < 3; i++) frame(ctx, build_click, &s, 300, 200);
        rui_destroy(ctx);
        CHECKF(g_live_bytes == 0, "budget %ld leaked %zu after destroy", b, g_live_bytes);
    }
    CHECK(failures > 0 && created > 0);
}

static void test_input_flood(void) {
    rui_ctx *ctx = make_ctx();
    click_state s = { 0 };
    settle(ctx, build_click, &s, 300, 200);
    rui_rect r;
    CHECK(rui_get_rect(ctx, rui_id_str(ctx, "Press"), &r));
    /* 10,000 pointer moves and 5 clicks between two frames: moves are coalesced, clicks are kept */
    for (int i = 0; i < 10000; i++) {
        rui_input_mouse_move(ctx, (float)(i % 300), (float)(i % 200));
        if (i % 2000 == 1999) {
            rui_input_mouse_move(ctx, r.x + 3, r.y + 3);
            rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, true);
            rui_input_mouse_button(ctx, RUI_MOUSE_LEFT, false);
        }
        if (i % 7 == 0) rui_input_char(ctx, 'x');
    }
    int frames = 0;
    rui_frame_result fr;
    do { fr = frame(ctx, build_click, &s, 300, 200); frames++; } while (fr.again && frames < 100);
    CHECKF(s.clicks == 5, "clicks %d of 5", s.clicks);
    CHECKF(frames >= 5 && frames < 100, "took %d frames", frames);
    CHECK(!rui_input_pending(ctx));
    rui_destroy(ctx);
}

static void test_theme_and_scale_churn(void) {
    rui_ctx *ctx = make_ctx();
    sample_state s;
    sample_state_init(&s, 300);
    rui_theme dark = *rui_get_theme(ctx), light = rui_theme_light();
    for (int i = 0; i < RUI_F_COUNT; i++) light.font[i] = dark.font[i];
    const float scales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f };
    for (int i = 0; i < 60; i++) {
        rui_set_theme(ctx, i % 2 ? &light : &dark);
        g_time += 0.016;
        rui_begin_frame(ctx, 900, 600, scales[i % 7], g_time);
        sample_ui(ctx, &s);
        rui_frame_result r = rui_end_frame(ctx);
        CHECK(r.changed);
    }
    rui_stats st = rui_get_stats(ctx);
    CHECKF(st.atlas_size <= 1024, "atlas %u", st.atlas_size);
    CHECK(st.quads_dropped == 0 && st.nodes_dropped == 0);
    rui_destroy(ctx);
}

int main(void) {
    RUN(test_create_destroy);
    RUN(test_layout_row);
    RUN(test_layout_fit_align);
    RUN(test_text_measure_fallback);
    RUN(test_frame_skip);
    RUN(test_click_resolution);
    RUN(test_virtual_list);
    RUN(test_node_overflow);
    RUN(test_atlas_pressure);
    RUN(test_steady_state_allocations);
    RUN(test_text_input);
    RUN(test_popup_menu);
    RUN(test_place_near);
    RUN(test_semantics);
    RUN(test_alloc_failure);
    RUN(test_input_flood);
    RUN(test_theme_and_scale_churn);
    RUN(test_golden);
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
