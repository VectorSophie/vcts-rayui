/* The minimal program from docs/api.md. */
#include "rayui_raylib.h"

typedef struct { bool armed; int count; } state;

static void build(rui_ctx *ui, void *user) {
    state *s = user;
    rui_box_begin(ui, 0, &(rui_box){ .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1),
                                      .pad_t = 16, .pad_l = 16, .gap = 8 });
    rui_text(ui, "Hello", &(rui_text_style){ .role = RUI_F_STRONG, .size = 15 });
    if (rui_button(ui, "Count")) s->count++;
    rui_textf(ui, NULL, "pressed %d times", s->count);
    rui_toggle(ui, "Armed", &s->armed);
    rui_box_end(ui);
}

int main(void) {
    rui_ctx *ui = rui_create(NULL);
    rui_theme t = rui_theme_dark();
    rui_font mona = rui_font_add_file(ui, RAYUI_FONT_DIR "/MonaSans-Variable.ttf", 0); /* variable: wght 200-900 */
    t.font[RUI_F_BODY] = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
    t.font[RUI_F_STRONG] = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 600 }, 1, NULL);
    rui_set_theme(ui, &t);
    state s = { 0 };
    if (rui_window_open(ui, &(rui_window_desc){ .title = "Demo", .width = 360, .height = 240 }))
        rui_window_run(ui, build, &s);   /* returns after the window is closed */
    rui_destroy(ui);
}
