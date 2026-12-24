/* The same widgets in two unrelated looks, side by side in one window: the library defaults on the left, and on the
 * right a scope that replaces every style it uses (monospace type, square corners, amber on black, dense rows).
 * Nothing in the library changes; the right panel is only rui_push_style calls around the same code.
 *   looks [--shot out.png] */
#include "rayui.h"
#include "rayui_raylib.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    bool live, quarantine, verbose;
    int view;
    char name[64];
} panel_state;

typedef struct {
    panel_state a, b;
    rui_font mono, mono_bold, body, body_strong;
} app;

static void panel(rui_ctx *c, const char *id, panel_state *s, rui_font title_font, rui_color title_color, rui_color row_color) {
    rui_push_id(c, rui_id_str(c, id));
    rui_text(c, "Agent sandbox", &(rui_text_style){ .font = title_font, .size = 18, .color = title_color });
    rui_spacer(c, rui_fixed(1), rui_fixed(8));
    rui_text_input(c, "name", s->name, sizeof s->name, &(rui_input_opts){ .placeholder = "Workspace name" });
    rui_spacer(c, rui_fixed(1), rui_fixed(6));
    static const char *const views[] = { "Overview", "Rules", "History" };
    rui_segmented(c, "view", views, 3, &s->view);
    rui_section(c, "Options");
    rui_toggle(c, "Live updates", &s->live);
    rui_toggle(c, "Quarantine on violation", &s->quarantine);
    rui_checkbox(c, "Verbose log", &s->verbose);
    rui_section(c, "Recent");
    static const char *const rows[] = { "ses_3f2a  blocked  .env read", "ses_91c0  held     push to origin", "ses_77de  allowed  npm test" };
    static const rui_status st[] = { RUI_STATUS_CRIT, RUI_STATUS_WARN, RUI_STATUS_OK };
    for (int i = 0; i < 3; i++) {
        rui_box r = { .dir = RUI_ROW, .w = rui_grow(1), .h = rui_fixed(rui_get_style(c, RUI_STYLE_LIST_ROW)->height > 0 ? rui_get_style(c, RUI_STYLE_LIST_ROW)->height : 30), .gap = 8, .align_cross = RUI_ALIGN_CENTER };
        rui_box_begin(c, 0, &r);
        rui_status_dot(c, st[i]);
        rui_text(c, rows[i], &(rui_text_style){ .role = RUI_F_MONO, .size = 12, .color = row_color, .w = rui_grow(1) });
        rui_box_end(c);
    }
    rui_spacer(c, rui_fixed(1), rui_grow(1));
    rui_box btns = { .dir = RUI_ROW, .w = rui_grow(1), .gap = 8, .align_main = RUI_ALIGN_END };
    rui_box_begin(c, 0, &btns);
    rui_button_ex(c, "Cancel", &(rui_button_opts){ .kind = RUI_BUTTON_GHOST });
    rui_button_ex(c, "Apply", &(rui_button_opts){ .kind = RUI_BUTTON_PRIMARY });
    rui_box_end(c);
    rui_pop_id(c);
}

static rui_colors cs(rui_color bg, rui_color fg, rui_color border) { return (rui_colors){ bg, fg, border }; }

/* the right panel's look: every style the panel uses, replaced for the scope */
static int push_terminal_look(rui_ctx *c, const app *a) {
    const rui_color amber = RUI_RGB(0xFFB000), dim = RUI_RGB(0x8A6A1F), black = RUI_RGB(0x0B0B0B), line = RUI_RGB(0x3A2E10);
    const rui_color none = { 0, 0, 0, 0 };
    int pushed = 0;
    rui_style s;
#define PUSH(id) (rui_push_style(c, id, &s), pushed++)
    for (int k = RUI_STYLE_BUTTON; k <= RUI_STYLE_BUTTON_DANGER; k++) {
        s = *rui_get_style(c, (rui_style_id)k);
        s.radius = 0; s.border_w = 1; s.font = a->mono_bold; s.font_size = 12; s.tracking = 0.06f; s.height = 26; s.pad_x = 12;
        s.normal = k == RUI_STYLE_BUTTON_PRIMARY ? cs(amber, black, amber) : cs(none, amber, k == RUI_STYLE_BUTTON_GHOST ? none : amber);
        s.hover = k == RUI_STYLE_BUTTON_PRIMARY ? cs(RUI_RGB(0xFFC640), black, amber) : cs(line, amber, amber);
        s.active = s.hover;
        PUSH((rui_style_id)k);
    }
    s = *rui_get_style(c, RUI_STYLE_INPUT);
    s.radius = 0; s.font = a->mono; s.font_size = 12; s.height = 26;
    s.normal = cs(black, amber, line); s.hover = cs(black, amber, dim); s.selected = cs(black, amber, amber);
    s.accent = cs(RUI_RGBA(0xFFB000, 90), dim, none);
    PUSH(RUI_STYLE_INPUT);
    s = *rui_get_style(c, RUI_STYLE_SEGMENTED);
    s.radius = 0; s.normal = cs(none, amber, line); s.border_w = 1; s.pad_x = 0; s.pad_y = 0; s.height = 26;
    PUSH(RUI_STYLE_SEGMENTED);
    s = *rui_get_style(c, RUI_STYLE_SEGMENT);
    s.radius = 0; s.font = a->mono; s.font_size = 12;
    s.normal = cs(none, dim, none); s.hover = cs(line, amber, none); s.selected = cs(amber, black, none);
    PUSH(RUI_STYLE_SEGMENT);
    for (int k = RUI_STYLE_TOGGLE; k <= RUI_STYLE_CHECKBOX; k++) {
        s = *rui_get_style(c, (rui_style_id)k);
        s.radius = 0; s.normal = cs(black, dim, dim); s.hover = cs(black, amber, amber); s.accent = cs(amber, black, amber);
        s.label = amber; s.font = a->mono; s.font_size = 12.5f;
        PUSH((rui_style_id)k);
    }
    s = *rui_get_style(c, RUI_STYLE_SECTION);
    s.font = a->mono_bold; s.font_size = 11; s.tracking = 0.12f; s.normal.fg = dim;
    PUSH(RUI_STYLE_SECTION);
    s = *rui_get_style(c, RUI_STYLE_LIST_ROW);
    s.height = 24;
    PUSH(RUI_STYLE_LIST_ROW);
    s = *rui_get_style(c, RUI_STYLE_FOCUS);
    s.normal.border = amber; s.border_w = 1; s.pad_x = 1;
    PUSH(RUI_STYLE_FOCUS);
#undef PUSH
    return pushed;
}

static void build(rui_ctx *c, void *user) {
    app *a = user;
    const rui_theme *t = rui_get_theme(c);
    rui_box root = { .dir = RUI_ROW, .w = rui_grow(1), .h = rui_grow(1), .gap = 0 };
    rui_box_begin(c, 0, &root);
    rui_box left = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1), .pad_t = 28, .pad_r = 32, .pad_b = 24, .pad_l = 32, .gap = 4, .bg = t->color[RUI_C_BG] };
    rui_box_begin(c, 0, &left);
    panel(c, "a", &a->a, a->body_strong, t->color[RUI_C_TEXT], t->color[RUI_C_TEXT]);
    rui_box_end(c);
    rui_box right = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1), .pad_t = 28, .pad_r = 32, .pad_b = 24, .pad_l = 32, .gap = 2, .bg = RUI_RGB(0x0B0B0B) };
    rui_box_begin(c, 0, &right);
    int n = push_terminal_look(c, a);
    panel(c, "b", &a->b, a->mono_bold, RUI_RGB(0xFFB000), RUI_RGB(0xE8C77A));
    for (int i = 0; i < n; i++) rui_pop_style(c);
    rui_box_end(c);
    rui_box_end(c);
}

int main(int argc, char **argv) {
    const char *shot = argc > 2 && !strcmp(argv[1], "--shot") ? argv[2] : NULL;
    rui_ctx *c = rui_create(NULL);
    if (!c) return 1;
    app a;
    memset(&a, 0, sizeof a);
    rui_font mona = rui_font_add_file(c, RAYUI_FONT_DIR "/MonaSans-Variable.ttf", 0);
    rui_font martian = rui_font_add_file(c, RAYUI_FONT_DIR "/MartianMono-Variable.ttf", 0);
    if (mona == RUI_NO_FONT || martian == RUI_NO_FONT) { fprintf(stderr, "fonts missing in %s\n", RAYUI_FONT_DIR); return 1; }
    a.body = rui_font_variant(c, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
    a.body_strong = rui_font_variant(c, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 600 }, 1, NULL);
    a.mono = rui_font_variant(c, martian, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 400 }, { RUI_AXIS_WIDTH, 100 } }, 2, NULL);
    a.mono_bold = rui_font_variant(c, martian, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 600 }, { RUI_AXIS_WIDTH, 100 } }, 2, NULL);
    rui_theme t = rui_theme_dark();
    t.font[RUI_F_BODY] = a.body; t.font[RUI_F_STRONG] = a.body_strong; t.font[RUI_F_MONO] = a.mono; t.font[RUI_F_DISPLAY] = a.body_strong;
    rui_set_theme(c, &t);
    a.a = (panel_state){ true, false, true, 0, "payments-api" };
    a.b = (panel_state){ true, true, false, 1, "payments-api" };
    if (!rui_window_open(c, &(rui_window_desc){ .title = "Two looks, one library", .width = 900, .height = 520 })) return 1;
    int rc = 0;
    if (shot) rc = rui_window_screenshot(c, build, &a, shot) ? 0 : 1;
    else rui_window_run(c, build, &a);
    rui_window_close(c);
    rui_destroy(c);
    return rc;
}
