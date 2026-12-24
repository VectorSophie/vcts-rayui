/* Widget gallery: every widget, both themes, and a live stats panel (frames built vs drawn, atlas, memory).
 *   gallery [--shot out.png] [--light] [--section N] */
#include "rayui_raylib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int    section;
    bool   light;
    bool   reduce_motion;
    bool   t1, t2, c1, c2;
    char   name[64], secret[64], filter[64];
    int    seg, density;
    int    list_sel;
    int    clicks;
    float  progress;
    rui_theme dark, lightt;
} gallery;

static const char *sections[] = { "Overview", "Buttons", "Inputs", "Status", "Lists", "Typography", "Icons" };
#define NSECT (int)(sizeof sections / sizeof *sections)

static void heading(rui_ctx *ctx, const char *title, const char *sub) {
    const rui_theme *th = rui_get_theme(ctx);
    rui_text(ctx, title, &(rui_text_style){ .role = RUI_F_STRONG, .size = 20 });
    if (sub) rui_text(ctx, sub, &(rui_text_style){ .color = th->color[RUI_C_TEXT_MUTED], .overflow = RUI_TEXT_WRAP, .w = rui_grow(1) });
    rui_spacer(ctx, rui_fixed(1), rui_fixed(8));
}

static void panel_begin(rui_ctx *ctx, const char *title) {
    const rui_theme *th = rui_get_theme(ctx);
    rui_box p = { .dir = RUI_COL, .w = rui_grow(1), .pad_t = 12, .pad_b = 14, .pad_l = 14, .pad_r = 14, .gap = 8,
                  .bg = th->color[RUI_C_SURFACE], .border = th->color[RUI_C_BORDER], .border_w = 1, .radius = th->radius_panel };
    rui_box_begin(ctx, 0, &p);
    rui_text(ctx, title, &(rui_text_style){ .role = RUI_F_STRONG, .size = th->small_size, .color = th->color[RUI_C_TEXT_FAINT] });
}
static void panel_end(rui_ctx *ctx) { rui_box_end(ctx); }

static void row_begin(rui_ctx *ctx) {
    rui_box r = { .dir = RUI_ROW, .w = rui_grow(1), .gap = 8, .align_cross = RUI_ALIGN_CENTER };
    rui_box_begin(ctx, 0, &r);
}

static void stats_panel(rui_ctx *ctx) {
    rui_stats st = rui_get_stats(ctx);
    rui_window_stats ws = rui_window_get_stats();
    const rui_theme *th = rui_get_theme(ctx);
    rui_text_style mono = { .role = RUI_F_MONO, .size = 11, .color = th->color[RUI_C_TEXT_MUTED] };
    panel_begin(ctx, "Runtime");
    rui_textf(ctx, &mono, "frames built %llu  drawn %llu  waits %llu", (unsigned long long)ws.frames_built,
              (unsigned long long)ws.frames_drawn, (unsigned long long)ws.waits);
    rui_textf(ctx, &mono, "nodes %u  quads %u  state %u  glyphs %u", st.nodes, st.quads, st.state_used, st.glyphs_cached);
    rui_textf(ctx, &mono, "atlas %upx  resets %u  uploads %llu", st.atlas_size, st.atlas_resets, (unsigned long long)ws.atlas_uploads);
    rui_textf(ctx, &mono, "core memory %.2f MiB  build %.2f ms  draw %.2f ms", (double)st.bytes_reserved / 1048576.0,
              ws.last_build_ms, ws.last_draw_ms);
    panel_end(ctx);
}

static void overview(rui_ctx *ctx, gallery *g) {
    heading(ctx, "vcts-rayui", "A small immediate-mode UI core with retained state, drawn with raylib. "
                               "Frames are built on input and drawn only when something visible changed.");
    rui_box cols = { .dir = RUI_ROW, .w = rui_grow(1), .gap = 12 };
    rui_box_begin(ctx, 0, &cols);
    rui_box left = { .dir = RUI_COL, .w = rui_grow(1), .gap = 12 };
    rui_box_begin(ctx, 0, &left);
    panel_begin(ctx, "Appearance");
    if (rui_toggle(ctx, "Light theme", &g->light)) rui_set_theme(ctx, g->light ? &g->lightt : &g->dark);
    if (rui_toggle(ctx, "Reduce motion", &g->reduce_motion)) {
        g->dark.motion_ms = g->lightt.motion_ms = g->reduce_motion ? 0 : 110;
        rui_set_theme(ctx, g->light ? &g->lightt : &g->dark);
    }
    static const char *const dens[] = { "Compact", "Regular", "Roomy" };
    row_begin(ctx);
    rui_text(ctx, "Density", &(rui_text_style){ .w = rui_grow(1) });
    if (rui_segmented(ctx, "density", dens, 3, &g->density)) {
        float rows[] = { 28, 32, 38 }, ctl[] = { 26, 28, 32 };
        g->dark.row_height = g->lightt.row_height = rows[g->density];
        g->dark.control_height = g->lightt.control_height = ctl[g->density];
        rui_set_theme(ctx, g->light ? &g->lightt : &g->dark);
    }
    rui_box_end(ctx);
    panel_end(ctx);
    rui_box_end(ctx);
    rui_box right = { .dir = RUI_COL, .w = rui_grow(1), .gap = 12 };
    rui_box_begin(ctx, 0, &right);
    stats_panel(ctx);
    rui_box_end(ctx);
    rui_box_end(ctx);
}

static void buttons(rui_ctx *ctx, gallery *g) {
    heading(ctx, "Buttons", "Default, primary, ghost and danger, with and without icons. Enter or Space activates the focused one.");
    panel_begin(ctx, "Kinds");
    row_begin(ctx);
    if (rui_button(ctx, "Default")) g->clicks++;
    if (rui_button_ex(ctx, "Primary", &(rui_button_opts){ .kind = RUI_BUTTON_PRIMARY })) g->clicks++;
    if (rui_button_ex(ctx, "Ghost", &(rui_button_opts){ .kind = RUI_BUTTON_GHOST })) g->clicks++;
    if (rui_button_ex(ctx, "Delete", &(rui_button_opts){ .kind = RUI_BUTTON_DANGER })) g->clicks++;
    rui_button_ex(ctx, "Disabled", &(rui_button_opts){ .disabled = true });
    rui_box_end(ctx);
    row_begin(ctx);
    rui_button_ex(ctx, "New", &(rui_button_opts){ .icon = RUI_ICON_PLUS, .kind = RUI_BUTTON_PRIMARY });
    rui_button_ex(ctx, "Refresh", &(rui_button_opts){ .icon = RUI_ICON_REFRESH });
    rui_button_ex(ctx, "##search", &(rui_button_opts){ .icon = RUI_ICON_SEARCH });
    rui_button_ex(ctx, "##gear", &(rui_button_opts){ .icon = RUI_ICON_GEAR, .kind = RUI_BUTTON_GHOST });
    if (rui_button_ex(ctx, "Menu", &(rui_button_opts){ .icon = RUI_ICON_CHEVRON_DOWN }))
        rui_popup_open_at_widget(ctx, "demo-menu", rui_id_str(ctx, "Menu"));
    rui_box_end(ctx);
    rui_textf(ctx, &(rui_text_style){ .color = rui_get_theme(ctx)->color[RUI_C_TEXT_MUTED] }, "clicked %d times", g->clicks);
    panel_end(ctx);
    rui_spacer(ctx, rui_fixed(1), rui_fixed(4));
    panel_begin(ctx, "Toggles");
    rui_toggle(ctx, "Start at login", &g->t1);
    rui_toggle(ctx, "Notify on critical events", &g->t2);
    rui_checkbox(ctx, "Include hidden files", &g->c1);
    rui_checkbox(ctx, "Follow symbolic links", &g->c2);
    panel_end(ctx);
}

static void inputs(rui_ctx *ctx, gallery *g) {
    heading(ctx, "Inputs", "Single-line fields with selection, clipboard and UTF-8 editing. The caret does not blink, so a focused field costs no timer wakeups.");
    panel_begin(ctx, "Fields");
    rui_text_input(ctx, "name", g->name, sizeof g->name, &(rui_input_opts){ .placeholder = "Workspace name" });
    rui_text_input(ctx, "secret", g->secret, sizeof g->secret, &(rui_input_opts){ .placeholder = "Token", .password = true });
    static const char *const segs[] = { "Day", "Week", "Month", "Year" };
    row_begin(ctx);
    rui_text(ctx, "Range", &(rui_text_style){ .w = rui_grow(1) });
    rui_segmented(ctx, "range", segs, 4, &g->seg);
    rui_box_end(ctx);
    panel_end(ctx);
}

static void status(rui_ctx *ctx, gallery *g) {
    const rui_theme *th = rui_get_theme(ctx);
    heading(ctx, "Status", "Severity is carried by shape as well as colour: ring, diamond, triangle, square.");
    panel_begin(ctx, "Indicators");
    row_begin(ctx);
    rui_status_label(ctx, RUI_STATUS_OK, "Healthy");
    rui_status_label(ctx, RUI_STATUS_INFO, "Info");
    rui_status_label(ctx, RUI_STATUS_WARN, "Warning");
    rui_status_label(ctx, RUI_STATUS_HIGH, "High");
    rui_status_label(ctx, RUI_STATUS_CRIT, "Critical");
    rui_status_label(ctx, RUI_STATUS_IDLE, "Paused");
    rui_box_end(ctx);
    row_begin(ctx);
    rui_badge(ctx, "OK", RUI_STATUS_OK);
    rui_badge(ctx, "3 warnings", RUI_STATUS_WARN);
    rui_badge(ctx, "1 critical", RUI_STATUS_CRIT);
    rui_box_end(ctx);
    panel_end(ctx);
    rui_spacer(ctx, rui_fixed(1), rui_fixed(4));
    panel_begin(ctx, "Progress");
    g->progress += 0.0f;
    rui_text(ctx, "Indexing 1,284 files", &(rui_text_style){ .size = th->small_size, .color = th->color[RUI_C_TEXT_MUTED] });
    rui_progress(ctx, 0.62f);
    rui_text(ctx, "Waiting for the agent (indeterminate: animates, so the loop wakes at 60 Hz while visible)",
             &(rui_text_style){ .size = th->small_size, .color = th->color[RUI_C_TEXT_MUTED], .overflow = RUI_TEXT_WRAP, .w = rui_grow(1) });
    rui_progress(ctx, -1);
    panel_end(ctx);
}

static void lists(rui_ctx *ctx, gallery *g) {
    const rui_theme *th = rui_get_theme(ctx);
    heading(ctx, "Lists", "A virtualized list of 100,000 rows: only visible rows are built. Arrow keys, Page Up/Down, Home and End move the selection.");
    rui_box frame = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_fixed(330), .border = th->color[RUI_C_BORDER], .border_w = 1,
                      .radius = th->radius_panel, .flags = RUI_BOX_CLIP, .pad_t = 1, .pad_b = 1, .pad_l = 1, .pad_r = 1 };
    rui_box_begin(ctx, 0, &frame);
    int first, last;
    rui_list_begin(ctx, "big", &(rui_list_opts){ .count = 100000, .selected = &g->list_sel }, &first, &last);
    for (int i = first; i < last; i++) {
        rui_list_row_begin(ctx, i);
        rui_status_dot(ctx, (rui_status)(i * 7 % 6));
        rui_textf(ctx, &(rui_text_style){ .role = RUI_F_MONO, .size = 11, .color = th->color[RUI_C_TEXT_FAINT], .w = rui_fixed(70) }, "#%06d", i);
        rui_textf(ctx, &(rui_text_style){ .w = rui_grow(1) }, "Record %d with a title long enough to be elided when the window is narrow", i);
        rui_list_row_end(ctx);
    }
    rui_list_end(ctx);
    rui_box_end(ctx);
    rui_textf(ctx, &(rui_text_style){ .size = th->small_size, .color = th->color[RUI_C_TEXT_MUTED] }, "rows %d to %d built, selected %d", first, last - 1, g->list_sel);
}

static void typography(rui_ctx *ctx) {
    const rui_theme *th = rui_get_theme(ctx);
    heading(ctx, "Typography", "Glyphs are rasterized on demand into one atlas at the exact pixel size; missing glyphs fall back along a font chain.");
    panel_begin(ctx, "Scale");
    rui_text(ctx, "Display 28", &(rui_text_style){ .role = RUI_F_DISPLAY, .size = 28 });
    rui_text(ctx, "Title 15, strong", &(rui_text_style){ .role = RUI_F_STRONG, .size = th->title_size });
    rui_text(ctx, "Body 13: the quick brown fox jumps over the lazy dog", NULL);
    rui_text(ctx, "Caption 11.5, muted", &(rui_text_style){ .size = th->small_size, .color = th->color[RUI_C_TEXT_MUTED] });
    rui_text(ctx, "Mono 11.5: 0123456789 sk-live-••••4821", &(rui_text_style){ .role = RUI_F_MONO, .size = 11.5f });
    panel_end(ctx);
    rui_spacer(ctx, rui_fixed(1), rui_fixed(4));
    panel_begin(ctx, "Fallback and wrapping");
    rui_text(ctx, "한국어 텍스트는 대체 글꼴로 그려집니다. 日本語のかなも表示されます。", NULL);
    rui_text(ctx, "Wrapped paragraph: long lines break at spaces, CJK text may break between characters, and a single "
                  "word wider than the line is broken inside the word rather than overflowing the panel.",
             &(rui_text_style){ .overflow = RUI_TEXT_WRAP, .w = rui_grow(1), .color = th->color[RUI_C_TEXT_MUTED] });
    panel_end(ctx);
}

static void icons(rui_ctx *ctx) {
    const rui_theme *th = rui_get_theme(ctx);
    static const char *names[] = { "", "check", "close", "chevron-right", "chevron-down", "plus", "search", "shield",
                                   "bell", "gear", "pause", "play", "dots", "arrow-left", "arrow-right", "refresh",
                                   "file", "folder", "eye", "lock", "list" };
    heading(ctx, "Icons", "One stroke weight on a 16-unit grid, rasterized per pixel size, anti-aliased, in the same atlas as text.");
    panel_begin(ctx, "Set");
    for (int r = 0; r < 4; r++) {
        row_begin(ctx);
        for (int k = 1 + r * 5; k <= 5 + r * 5 && k < RUI_ICON_COUNT; k++) {
            rui_box cell = { .dir = RUI_COL, .w = rui_grow(1), .gap = 6, .align_cross = RUI_ALIGN_CENTER, .pad_t = 8, .pad_b = 8 };
            rui_box_begin(ctx, 0, &cell);
            rui_icon(ctx, (rui_icon_kind)k, 16, th->color[RUI_C_TEXT]);
            rui_text(ctx, names[k], &(rui_text_style){ .size = 10.5f, .color = th->color[RUI_C_TEXT_FAINT] });
            rui_box_end(ctx);
        }
        rui_box_end(ctx);
    }
    panel_end(ctx);
    rui_spacer(ctx, rui_fixed(1), rui_fixed(4));
    panel_begin(ctx, "Sizes");
    row_begin(ctx);
    float sizes[] = { 12, 14, 16, 20, 24, 32 };
    for (int i = 0; i < 6; i++) rui_icon(ctx, RUI_ICON_SHIELD, sizes[i], th->color[RUI_C_ACCENT]);
    for (int i = 0; i < RUI_SHAPE_COUNT; i++) rui_shape(ctx, (rui_shape_kind)i, 12, th->color[RUI_C_TEXT_MUTED]);
    rui_box_end(ctx);
    panel_end(ctx);
}

static void build(rui_ctx *ctx, void *user) {
    gallery *g = user;
    const rui_theme *th = rui_get_theme(ctx);
    rui_box root = { .dir = RUI_ROW, .w = rui_grow(1), .h = rui_grow(1) };
    rui_box_begin(ctx, 0, &root);
    rui_box nav = { .dir = RUI_COL, .w = rui_fixed(200), .h = rui_grow(1), .pad_t = 14, .pad_l = 10, .pad_r = 10, .gap = 2,
                    .bg = th->color[RUI_C_SURFACE] };
    rui_box_begin(ctx, 0, &nav);
    rui_box brand = { .dir = RUI_ROW, .gap = 8, .pad_l = 6, .pad_b = 12, .align_cross = RUI_ALIGN_CENTER };
    rui_box_begin(ctx, 0, &brand);
    rui_icon(ctx, RUI_ICON_LIST, 16, th->color[RUI_C_ACCENT]);
    rui_text(ctx, "Gallery", &(rui_text_style){ .role = RUI_F_STRONG, .size = th->title_size });
    rui_box_end(ctx);
    for (int i = 0; i < NSECT; i++) {
        rui_button_opts o = { .kind = RUI_BUTTON_GHOST, .w = rui_grow(1) };
        char label[48];
        snprintf(label, sizeof label, "%s##nav%d", sections[i], i);
        o.selected = g->section == i;
        if (rui_button_ex(ctx, label, &o)) g->section = i;
    }
    rui_box_end(ctx);
    rui_box vline = { .w = rui_fixed(1.0f), .h = rui_grow(1), .bg = th->color[RUI_C_BORDER] };
    rui_box_begin(ctx, 0, &vline); rui_box_end(ctx);

    rui_scroll_begin(ctx, "content", rui_grow(1), rui_grow(1));
    rui_box body = { .dir = RUI_COL, .w = rui_grow(1), .pad_t = 24, .pad_l = 28, .pad_r = 28, .pad_b = 28, .gap = 6 };
    rui_box_begin(ctx, 0, &body);
    switch (g->section) {
    case 0: overview(ctx, g); break;
    case 1: buttons(ctx, g); break;
    case 2: inputs(ctx, g); break;
    case 3: status(ctx, g); break;
    case 4: lists(ctx, g); break;
    case 5: typography(ctx); break;
    default: icons(ctx); break;
    }
    rui_box_end(ctx);
    rui_scroll_end(ctx);
    rui_box_end(ctx);

    if (rui_popup_begin(ctx, "demo-menu", rui_fixed(210))) {
        rui_menu_item(ctx, "Rename", "F2");
        rui_menu_item(ctx, "Duplicate", "Ctrl+D");
        rui_menu_check(ctx, "Pinned", &g->c1);
        rui_separator(ctx);
        rui_menu_item(ctx, "Delete", "Del");
        rui_popup_end(ctx);
    }
}

int main(int argc, char **argv) {
    const char *shot = NULL;
    gallery g;
    memset(&g, 0, sizeof g);
    g.density = 1;
    g.t2 = true;
    g.c1 = true;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--light")) g.light = true;
        else if (!strcmp(argv[i], "--section") && i + 1 < argc) g.section = atoi(argv[++i]) % NSECT;
    }
    rui_ctx *ctx = rui_create(NULL);
    if (!ctx) return 1;
    rui_font mona = rui_font_add_file(ctx, RAYUI_FONT_DIR "/MonaSans-Variable.ttf", 0);
    rui_font martian = rui_font_add_file(ctx, RAYUI_FONT_DIR "/MartianMono-Variable.ttf", 0);
    rui_font body = rui_font_variant(ctx, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
    rui_font strong = rui_font_variant(ctx, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 600 }, 1, NULL);
    rui_font mono = rui_font_variant(ctx, martian, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 400 }, { RUI_AXIS_WIDTH, 100 } }, 2, NULL);
    rui_font cjk = rui_font_add_file(ctx, RAYUI_FONT_DIR "/Pretendard-Regular.otf", 0);
    if (body == RUI_NO_FONT || strong == RUI_NO_FONT || mono == RUI_NO_FONT) { fprintf(stderr, "fonts missing in %s\n", RAYUI_FONT_DIR); return 1; }
    rui_font sys = rui_font_add_system_fallback(ctx); /* kanji/hanzi: Pretendard covers Hangul and kana only */
    if (cjk != RUI_NO_FONT && sys != RUI_NO_FONT) rui_font_set_fallback(ctx, cjk, sys);
    if (cjk == RUI_NO_FONT) cjk = sys;
    rui_font_set_fallback(ctx, body, cjk); rui_font_set_fallback(ctx, strong, cjk); rui_font_set_fallback(ctx, mono, cjk);
    g.dark = rui_theme_dark();
    g.lightt = rui_theme_light();
    rui_theme *ts[2] = { &g.dark, &g.lightt };
    for (int i = 0; i < 2; i++) {
        ts[i]->font[RUI_F_BODY] = body; ts[i]->font[RUI_F_STRONG] = strong;
        ts[i]->font[RUI_F_MONO] = mono; ts[i]->font[RUI_F_DISPLAY] = strong;
    }
    rui_set_theme(ctx, g.light ? &g.lightt : &g.dark);
    strcpy(g.name, "agent-sandbox");
    strcpy(g.secret, "hunter2");

    rui_window_desc d = { "vcts-rayui gallery", 980, 640, 720, 480, RUI_WIN_RESIZABLE, { 0, 0, 0, 0 } };
    if (!rui_window_open(ctx, &d)) { rui_destroy(ctx); return 1; }
    if (shot) {
        /* step until the window has been drawn visibly; a further step would sleep until input */
        while (rui_window_get_stats().frames_drawn < 2 && rui_window_step(ctx, build, &g)) {}
        if (!rui_window_screenshot(ctx, build, &g, shot)) fprintf(stderr, "screenshot failed: %s\n", shot);
        rui_window_close(ctx);
    } else {
        rui_window_run(ctx, build, &g);
    }
    rui_destroy(ctx);
    return 0;
}
