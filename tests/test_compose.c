/* Composability: styles (global, scoped, per call), custom painting, SVG icons, links, tooltips, disclosure,
 * selectable text and tables. Headless, against the core only. */
#include "rayui.h"
#include "sample_ui.h"
#include "swr.h"
#include "test_util.h"

#include <string.h>

int t_checks, t_failed;
static double T;

static rui_ctx *mk(void) {
    rui_ctx *c = rui_create(NULL);
    if (!c || !sample_fonts(c, NULL)) { fprintf(stderr, "setup failed\n"); exit(2); }
    return c;
}

typedef void (*build_fn)(rui_ctx *, void *);
static rui_frame_result frame(rui_ctx *c, build_fn b, void *u) {
    T += 1.0 / 60.0;
    rui_begin_frame(c, 600, 400, 1, T);
    b(c, u);
    return rui_end_frame(c);
}
static void settle(rui_ctx *c, build_fn b, void *u) {
    rui_frame_result r;
    int n = 0;
    do { r = frame(c, b, u); } while ((r.again || r.wake_in >= 0) && ++n < 40);
}
static void click(rui_ctx *c, float x, float y) {
    rui_input_mouse_move(c, x, y);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, true);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, false);
}
static bool center(rui_ctx *c, const char *name, float *x, float *y) {
    rui_rect r;
    if (!rui_get_rect(c, rui_id_str(c, name), &r)) return false;
    *x = r.x + r.w / 2; *y = r.y + r.h / 2;
    return true;
}
/* colour of the first quad (in emission order) whose rectangle contains (x, y), physical pixels */
static uint32_t colour_at(rui_ctx *c, float x, float y) {
    const rui_draw_list *dl = rui_get_draw_list(c);
    uint32_t col = 0;
    for (uint32_t i = 0; i < dl->quad_count; i++) {
        const rui_quad *q = &dl->quads[i];
        if (x >= q->x0 && x < q->x1 && y >= q->y0 && y < q->y1) col = q->color; /* last drawn wins */
    }
    return col;
}

/* ---- styles --------------------------------------------------------------------------------------------------- */
static void build_buttons(rui_ctx *c, void *u) {
    (void)u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10, .gap = 10 };
    rui_box_begin(c, 0, &b);
    rui_button(c, "global");
    rui_style red = *rui_get_style(c, RUI_STYLE_BUTTON);
    red.normal.bg = (rui_color){ 200, 0, 0, 255 };
    red.radius = 0; red.height = 40; red.pad_x = 30;
    rui_push_style(c, RUI_STYLE_BUTTON, &red);
    rui_button(c, "scoped");
    rui_pop_style(c);
    rui_style green = red;
    green.normal.bg = (rui_color){ 0, 160, 0, 255 };
    rui_button_ex(c, "percall", &(rui_button_opts){ .style = &green });
    rui_button(c, "after");
    rui_box_end(c);
}

static void test_styles(void) {
    rui_ctx *c = mk();
    settle(c, build_buttons, NULL);
    rui_rect g = { 0 }, s = { 0 }, p = { 0 }, a = { 0 };
    CHECK(rui_get_rect(c, rui_id_str(c, "global"), &g) && rui_get_rect(c, rui_id_str(c, "scoped"), &s) &&
          rui_get_rect(c, rui_id_str(c, "percall"), &p) && rui_get_rect(c, rui_id_str(c, "after"), &a));
    CHECK(s.h == 40 && p.h == 40 && g.h == a.h && g.h != 40);
    CHECK(s.w > g.w + 30); /* wider padding */
    CHECK(colour_at(c, s.x + 3, s.y + 3) == 0xFF0000C8u); /* red: r=200 */
    CHECK(colour_at(c, p.x + 3, p.y + 3) == 0xFF00A000u);
    CHECK(colour_at(c, a.x + s.w / 2, a.y + a.h / 2) != 0xFF0000C8u); /* the scope ended */
    /* global replacement reaches every button */
    rui_style big = *rui_get_style(c, RUI_STYLE_BUTTON);
    big.height = 50;
    rui_set_style(c, RUI_STYLE_BUTTON, &big);
    settle(c, build_buttons, NULL);
    CHECK(rui_get_rect(c, rui_id_str(c, "after"), &a) && a.h == 50);
    /* a theme change re-derives styles */
    rui_theme t = *rui_get_theme(c);
    rui_set_theme(c, &t);
    settle(c, build_buttons, NULL);
    CHECK(rui_get_rect(c, rui_id_str(c, "after"), &a) && a.h == t.control_height);
    rui_destroy(c);
}

/* ---- custom painting and icons -------------------------------------------------------------------------------- */
static int painted;
static void paint(rui_ctx *c, rui_rect r, void *u) {
    (void)u;
    painted++;
    float xy[8] = { r.x, r.y + r.h, r.x + r.w * 0.3f, r.y, r.x + r.w * 0.6f, r.y + r.h * 0.7f, r.x + r.w, r.y };
    rui_draw_polyline(c, xy, 4, 2, (rui_color){ 61, 133, 255, 255 });
    rui_draw_rect(c, (rui_rect){ r.x, r.y, 10, 10 }, 0, (rui_color){ 255, 0, 255, 255 });
}
static int icon_id;
static void build_paint(rui_ctx *c, void *u) {
    (void)u;
    rui_box b = { .dir = RUI_COL, .pad_l = 20, .pad_t = 20, .gap = 8 };
    rui_box_begin(c, 0, &b);
    rui_custom(c, rui_fixed(200), rui_fixed(80), paint, NULL);
    rui_icon(c, icon_id, 24, (rui_color){ 255, 255, 255, 255 });
    rui_box_end(c);
}

static void test_paint_and_icons(void) {
    rui_ctx *c = mk();
    icon_id = rui_icon_svg(c, "<svg viewBox=\"0 0 24 24\"><path d=\"M3 12a9 9 0 1 0 3-6.7\"/><path d=\"M3 4v5h5\"/></svg>", 1.6f);
    CHECK(icon_id >= RUI_ICON_COUNT);
    CHECK(rui_icon_svg(c, "not svg", 1) == -1);
    CHECK(rui_icon_svg(c, "<svg viewBox=\"0 0 24 24\"><path d=\"M 1 1 Q\"/></svg>", 1) == -1); /* nothing usable */
    painted = 0;
    frame(c, build_paint, NULL);
    CHECK(painted >= 1);
    rui_stats st = rui_get_stats(c);
    CHECK(st.vertices > 0 && st.cmds >= 2);
    CHECK(colour_at(c, 22, 22) == 0xFFFF00FFu); /* the painted square */
    swr_image img = { 0 };
    swr_render(&img, rui_get_draw_list(c));
    int blue = 0;
    for (int i = 0; i < img.w * img.h; i++) if (img.rgba[i * 4 + 2] > 200 && img.rgba[i * 4] < 120) blue++;
    CHECK(blue > 200); /* the polyline was rasterized */
    swr_free(&img);
    rui_frame_result r = frame(c, build_paint, NULL);
    CHECK(!r.changed); /* identical paint: no redraw */
    rui_destroy(c);
}

/* ---- link, tooltip, details ----------------------------------------------------------------------------------- */
typedef struct { int links; bool open; int content_frames; } misc_state;
static void build_misc(rui_ctx *c, void *u) {
    misc_state *s = u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10, .gap = 10, .w = rui_fixed(400) };
    rui_box_begin(c, 0, &b);
    if (rui_link(c, "Activity")) s->links++;
    rui_button(c, "tip");
    rui_tooltip(c, "Full session id: ko_leak_spaced");
    if (rui_details_begin(c, "why##d", &s->open)) {
        s->content_frames++;
        rui_text(c, "No sign.", NULL);
        rui_details_end(c);
    }
    rui_box_end(c);
}

static void test_link_tooltip_details(void) {
    rui_ctx *c = mk();
    misc_state s = { 0 };
    settle(c, build_misc, &s);
    float x, y;
    CHECK(center(c, "Activity", &x, &y));
    click(c, x, y);
    frame(c, build_misc, &s);
    CHECK(s.links == 1);
    /* tooltip: not before the delay, then visible, as floating text with the content */
    CHECK(center(c, "tip", &x, &y));
    rui_input_mouse_move(c, x, y);
    frame(c, build_misc, &s);
    rui_frame_result r = frame(c, build_misc, &s);
    CHECK(r.wake_in > 0 && r.wake_in <= 0.5); /* asks to be woken when the delay ends */
    uint32_t n0 = rui_get_stats(c).nodes;
    T += 0.6;
    frame(c, build_misc, &s);
    CHECK(rui_get_stats(c).nodes > n0);
    rui_node_info info[64];
    uint32_t ni = rui_get_semantics(c, info, 64);
    bool tip = false;
    for (uint32_t i = 0; i < ni && i < 64; i++) if (info[i].label && strstr(info[i].label, "ko_leak_spaced")) tip = true;
    CHECK(tip);
    /* details: closed, then opened by a click, content built only when open */
    CHECK(s.content_frames == 0);
    CHECK(center(c, "why##d", &x, &y));
    click(c, x, y);
    settle(c, build_misc, &s);
    CHECK(s.open && s.content_frames > 0);
    /* keyboard: Space on the focused summary closes it */
    rui_set_focus(c, rui_id_str(c, "why##d"));
    frame(c, build_misc, &s);
    rui_input_key(c, RUI_KEY_SPACE, 0, true, false);
    frame(c, build_misc, &s);
    CHECK(!s.open);
    rui_destroy(c);
}

/* ---- selectable text ------------------------------------------------------------------------------------------ */
static char clip_buf[256];
static void clip_set(void *u, const char *t) { (void)u; snprintf(clip_buf, sizeof clip_buf, "%s", t); }
static void build_sel(rui_ctx *c, void *u) {
    (void)u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10, .w = rui_fixed(300) };
    rui_box_begin(c, 0, &b);
    rui_text_selectable(c, "sel", "engine 8 · 901e67d494c2 · checks run sequential, wrapped across lines for the test",
                        &(rui_text_style){ .overflow = RUI_TEXT_WRAP });
    rui_box_end(c);
}

static void test_selectable(void) {
    rui_ctx *c = mk();
    rui_set_clipboard(c, NULL, clip_set, NULL);
    settle(c, build_sel, NULL);
    rui_rect r;
    CHECK(rui_get_rect(c, rui_id_str(c, "sel"), &r));
    CHECK(r.h > 30); /* wrapped onto more than one line */
    /* drag from the start of the first line to the middle of the second */
    rui_input_mouse_move(c, r.x + 1, r.y + 5);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, true);
    frame(c, build_sel, NULL);
    rui_input_mouse_move(c, r.x + 60, r.y + r.h - 4);
    frame(c, build_sel, NULL);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, false);
    frame(c, build_sel, NULL);
    rui_input_key(c, RUI_KEY_C, RUI_MOD_CTRL, true, false);
    frame(c, build_sel, NULL);
    CHECKF(strncmp(clip_buf, "engine 8", 8) == 0 && strlen(clip_buf) > 30, "copied '%s'", clip_buf);
    rui_input_key(c, RUI_KEY_A, RUI_MOD_CTRL, true, false);
    rui_input_key(c, RUI_KEY_C, RUI_MOD_CTRL, true, false);
    frame(c, build_sel, NULL);
    CHECK(strstr(clip_buf, "for the test") != NULL);
    /* a double click selects the word under the pointer (after a pause, so it does not pair with the drag) */
    T += 1.0;
    rui_input_mouse_move(c, r.x + 70, r.y + 5);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, true);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, false);
    frame(c, build_sel, NULL);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, true);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, false);
    frame(c, build_sel, NULL);
    rui_input_key(c, RUI_KEY_C, RUI_MOD_CTRL, true, false);
    frame(c, build_sel, NULL);
    CHECKF(strchr(clip_buf, ' ') == NULL && strlen(clip_buf) >= 3, "word '%s'", clip_buf);
    rui_destroy(c);
}

/* ---- tables --------------------------------------------------------------------------------------------------- */
typedef struct { int rows, sort_col, sel, first, last; bool desc; float row_h; } table_state;
static const rui_column cols[] = {
    { "Session", { RUI_SIZE_FIXED, 160, 0, 0 }, RUI_ALIGN_START, true, true, 60, "Session id" },
    { "Agent", { RUI_SIZE_GROW, 1, 0, 0 }, RUI_ALIGN_START, true, false, 0, NULL },
    { "Events", { RUI_SIZE_FIXED, 70, 0, 0 }, RUI_ALIGN_END, true, false, 0, NULL },
};
static void build_table(rui_ctx *c, void *u) {
    table_state *s = u;
    rui_table_begin(c, "sessions", &(rui_table_opts){ .cols = cols, .ncols = 3, .count = s->rows, .row_height = s->row_h,
                    .selected = &s->sel, .sort_col = &s->sort_col, .sort_desc = &s->desc, .h = rui_fixed(300) },
                    &s->first, &s->last);
    for (int i = s->first; i < s->last; i++) {
        rui_table_row_begin(c, i);
        rui_table_cell(c); rui_textf(c, NULL, "ses_%05d", i);
        rui_table_cell(c); rui_text(c, "claude-code", NULL);
        rui_table_cell(c); rui_textf(c, NULL, "%d", i * 3);
        rui_table_row_end(c);
    }
    rui_table_end(c);
}

static void test_tables(void) {
    rui_ctx *c = mk();
    table_state s = { 100000, -1, -1, 0, 0, false, 32 };
    settle(c, build_table, &s);
    CHECKF(s.last - s.first < 20, "virtualized rows %d..%d", s.first, s.last);
    CHECK(rui_get_stats(c).nodes < 200);
    /* sort by Agent, then reverse */
    rui_push_id(c, rui_id_str(c, "sessions"));
    rui_id agent_h = rui_id_int(c, 1001), grip = rui_id_int(c, 2000), sess_h = rui_id_int(c, 1000);
    rui_pop_id(c);
    rui_rect hr;
    CHECK(rui_get_rect(c, agent_h, &hr));
    click(c, hr.x + 10, hr.y + 10);
    settle(c, build_table, &s);
    CHECK(s.sort_col == 1 && !s.desc);
    click(c, hr.x + 10, hr.y + 10);
    settle(c, build_table, &s);
    CHECK(s.sort_col == 1 && s.desc);
    /* resize the first column by dragging its grip 50 units */
    rui_rect gr = { 0 }, before = { 0 }, after = { 0 };
    CHECK(rui_get_rect(c, grip, &gr) && rui_get_rect(c, sess_h, &before));
    rui_input_mouse_move(c, gr.x + 2, gr.y + 5);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, true);
    frame(c, build_table, &s);
    rui_input_mouse_move(c, gr.x + 52, gr.y + 5);
    frame(c, build_table, &s);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, false);
    settle(c, build_table, &s);
    CHECK(rui_get_rect(c, sess_h, &after));
    CHECKF(after.w > before.w + 40, "width %.1f -> %.1f", before.w, after.w);
    /* click a row, then move with the keyboard */
    click(c, 300, 34 + 32 * 2 + 10);
    settle(c, build_table, &s);
    CHECKF(s.sel == 2, "selected %d", s.sel);
    rui_input_key(c, RUI_KEY_DOWN, 0, true, false);
    settle(c, build_table, &s);
    CHECK(s.sel == 3);
    /* auto-height table: every row built, cells aligned with the header */
    table_state a = { 5, -1, -1, 0, 0, false, 0 };
    settle(c, build_table, &a);
    CHECK(a.first == 0 && a.last == 5);
    rui_destroy(c);
}

/* ---- IME composition ----------------------------------------------------------------------------------------- */
typedef struct { char a[64], b[64]; } ime_state;
static void build_ime(rui_ctx *c, void *u) {
    ime_state *s = u;
    rui_box b = { .dir = RUI_COL, .pad_l = 10, .pad_t = 10, .gap = 10, .w = rui_fixed(300) };
    rui_box_begin(c, 0, &b);
    rui_text_input(c, "a", s->a, sizeof s->a, NULL);
    rui_text_input(c, "b", s->b, sizeof s->b, NULL);
    rui_box_end(c);
}
static void test_ime(void) {
    rui_ctx *c = mk();
    ime_state s = { "ab", "" };
    settle(c, build_ime, &s);
    float x, y;
    CHECK(center(c, "a", &x, &y));
    click(c, x, y);
    settle(c, build_ime, &s);
    rui_rect caret0;
    CHECK(rui_text_input_caret(c, &caret0));
    /* Korean: composing 한 (shown inline, buffer untouched, caret after the composition) */
    rui_input_preedit(c, "\xED\x95\x9C", 3, 0, 0);
    CHECK(rui_input_pending(c));
    frame(c, build_ime, &s);
    rui_rect caret1;
    CHECK(rui_text_input_caret(c, &caret1) && caret1.x > caret0.x + 5);
    CHECK(strcmp(s.a, "ab") == 0);
    /* the IME commits 한 and starts 글 in the same message */
    rui_input_char(c, 0xD55C);
    rui_input_preedit(c, "\xEA\xB8\x80", 3, 0, 0);
    frame(c, build_ime, &s);
    CHECKF(strcmp(s.a, "ab\xED\x95\x9C") == 0, "buffer '%s'", s.a);
    /* Japanese: a two-clause composition with the second clause in conversion */
    rui_input_preedit(c, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E", 9, 3, 6);
    frame(c, build_ime, &s);
    CHECK(strcmp(s.a, "ab\xED\x95\x9C") == 0);
    /* clicking the other field mid-composition commits it to the first, and asks the backend to cancel its copy */
    CHECK(center(c, "b", &x, &y));
    click(c, x, y);
    frame(c, build_ime, &s);
    CHECKF(strcmp(s.a, "ab\xED\x95\x9C\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E") == 0, "buffer '%s'", s.a);
    CHECK(rui_ime_take_reset(c) && !rui_ime_take_reset(c));
    CHECK(s.b[0] == 0);
    /* an empty preedit ends a composition without committing */
    rui_input_preedit(c, "x", 1, 0, 0);
    frame(c, build_ime, &s);
    rui_input_preedit(c, "", 0, 0, 0);
    settle(c, build_ime, &s);
    CHECK(s.b[0] == 0 && !rui_ime_take_reset(c));
    /* overlong compositions are cut at a codepoint boundary */
    char big[400];
    for (int i = 0; i < 133; i++) memcpy(big + i * 3, "\xED\x95\x9C", 3);
    big[399] = 0;
    rui_input_preedit(c, big, 399, 0, 0);
    frame(c, build_ime, &s);
    rui_input_preedit(c, "", 0, 0, 0);
    frame(c, build_ime, &s);
    rui_destroy(c);
}

int main(void) {
    RUN(test_styles);
    RUN(test_paint_and_icons);
    RUN(test_link_tooltip_details);
    RUN(test_selectable);
    RUN(test_tables);
    RUN(test_ime);
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
