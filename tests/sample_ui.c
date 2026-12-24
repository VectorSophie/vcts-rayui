#include "sample_ui.h"

#include <stdio.h>
#include <string.h>

#ifndef RAYUI_FONT_DIR
#define RAYUI_FONT_DIR "fonts"
#endif

void sample_state_init(sample_state *s, int rows) {
    memset(s, 0, sizeof *s);
    s->selected = 2;
    s->toggle_a = true;
    s->rows = rows;
}

/* The A3V families: Mona Sans (body 400, strong 600), Hubot Sans (display 600 at width 108), Martian Mono (400 at
 * width 100, as the dashboard ships it), Pretendard for Hangul and Kana. */
bool sample_fonts(rui_ctx *ctx, const char *dir) {
    char p[512];
    if (!dir) dir = RAYUI_FONT_DIR;
    snprintf(p, sizeof p, "%s/MonaSans-Variable.ttf", dir);
    rui_font mona = rui_font_add_file(ctx, p, 0);
    snprintf(p, sizeof p, "%s/HubotSans-Variable.ttf", dir);
    rui_font hubot = rui_font_add_file(ctx, p, 0);
    snprintf(p, sizeof p, "%s/MartianMono-Variable.ttf", dir);
    rui_font martian = rui_font_add_file(ctx, p, 0);
    snprintf(p, sizeof p, "%s/Pretendard-Regular.otf", dir);
    rui_font cjk = rui_font_add_file(ctx, p, 0);
    if (mona == RUI_NO_FONT || hubot == RUI_NO_FONT || martian == RUI_NO_FONT) return false;
    rui_font body = rui_font_variant(ctx, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
    rui_font strong = rui_font_variant(ctx, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 600 }, 1, NULL);
    rui_font display = rui_font_variant(ctx, hubot, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 600 }, { RUI_AXIS_WIDTH, 108 } }, 2, NULL);
    rui_font mono = rui_font_variant(ctx, martian, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 400 }, { RUI_AXIS_WIDTH, 100 } }, 2, NULL);
    if (body == RUI_NO_FONT || strong == RUI_NO_FONT || display == RUI_NO_FONT || mono == RUI_NO_FONT) return false;
    if (cjk != RUI_NO_FONT) {
        rui_font_set_fallback(ctx, body, cjk); rui_font_set_fallback(ctx, strong, cjk);
        rui_font_set_fallback(ctx, display, cjk); rui_font_set_fallback(ctx, mono, cjk);
    }
    rui_theme t = *rui_get_theme(ctx);
    t.font[RUI_F_BODY] = body; t.font[RUI_F_STRONG] = strong; t.font[RUI_F_MONO] = mono; t.font[RUI_F_DISPLAY] = display;
    rui_set_theme(ctx, &t);
    return true;
}

static const char *titles[] = { "Change app icon for the new release", "Light cycle scheduler", "Secure enclave key rotation",
                                "Cleanup deprecated fields", "Write a project brief", "Faster way to create items",
                                "Explore design for the grid", "보안 정책 검토", "ログのリスト" };

void sample_ui(rui_ctx *ctx, sample_state *s) {
    const rui_theme *th = rui_get_theme(ctx);
    rui_box root = { .dir = RUI_ROW, .w = rui_grow(1), .h = rui_grow(1) };
    rui_box_begin(ctx, 0, &root);

    /* sidebar */
    rui_box side = { .dir = RUI_COL, .w = rui_fixed(220), .h = rui_grow(1), .pad_t = 12, .pad_l = 10, .pad_r = 10,
                     .gap = 2, .bg = th->color[RUI_C_SURFACE] };
    rui_box_begin(ctx, rui_id_str(ctx, "side"), &side);
    rui_box head = { .dir = RUI_ROW, .w = rui_grow(1), .h = rui_fixed(32), .gap = 8, .align_cross = RUI_ALIGN_CENTER, .pad_l = 4 };
    rui_box_begin(ctx, 0, &head);
    rui_icon(ctx, RUI_ICON_SHIELD, 16, th->color[RUI_C_TEXT]);
    rui_text(ctx, "Workspace", &(rui_text_style){ .role = RUI_F_STRONG, .size = th->title_size, .w = rui_grow(1) });
    rui_box_end(ctx);
    rui_spacer(ctx, rui_fixed(1), rui_fixed(6));
    rui_text_input(ctx, "search", s->search, sizeof s->search, &(rui_input_opts){ .placeholder = "Search" });
    rui_spacer(ctx, rui_fixed(1), rui_fixed(6));
    rui_section(ctx, "Views");
    if (rui_button_ex(ctx, "Inbox", &(rui_button_opts){ .kind = RUI_BUTTON_GHOST, .icon = RUI_ICON_BELL, .w = rui_grow(1) })) s->clicks++;
    rui_button_ex(ctx, "Files", &(rui_button_opts){ .kind = RUI_BUTTON_GHOST, .icon = RUI_ICON_FOLDER, .w = rui_grow(1) });
    rui_button_ex(ctx, "Settings", &(rui_button_opts){ .kind = RUI_BUTTON_GHOST, .icon = RUI_ICON_GEAR, .w = rui_grow(1) });
    rui_section(ctx, "Options");
    rui_toggle(ctx, "Live updates", &s->toggle_a);
    rui_toggle(ctx, "Quarantine", &s->toggle_b);
    rui_checkbox(ctx, "Compact rows", &s->check);
    rui_box_end(ctx);
    rui_box vline = { .w = rui_fixed(1.0f), .h = rui_grow(1), .bg = th->color[RUI_C_BORDER] };
    rui_box_begin(ctx, 0, &vline); rui_box_end(ctx);

    /* main */
    rui_box main = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1) };
    rui_box_begin(ctx, 0, &main);
    rui_box bar = { .dir = RUI_ROW, .w = rui_grow(1), .h = rui_fixed(48), .pad_l = 20, .pad_r = 14, .gap = 10,
                    .align_cross = RUI_ALIGN_CENTER };
    rui_box_begin(ctx, 0, &bar);
    rui_text(ctx, "Active items", &(rui_text_style){ .role = RUI_F_STRONG, .size = th->title_size });
    rui_textf(ctx, &(rui_text_style){ .color = th->color[RUI_C_TEXT_MUTED] }, "%d", s->rows);
    rui_spacer(ctx, rui_grow(1), rui_fixed(1));
    rui_badge(ctx, "2 critical", RUI_STATUS_CRIT);
    if (rui_button_ex(ctx, "New item", &(rui_button_opts){ .kind = RUI_BUTTON_PRIMARY, .icon = RUI_ICON_PLUS }))
        rui_popup_open_at_widget(ctx, "newmenu", rui_id_str(ctx, "New item"));
    rui_box_end(ctx);
    rui_separator(ctx);

    int first, last;
    rui_list_begin(ctx, "items", &(rui_list_opts){ .count = s->rows, .row_height = 40, .selected = &s->selected }, &first, &last);
    for (int i = first; i < last; i++) {
        rui_list_row_begin(ctx, i);
        static const rui_status st[] = { RUI_STATUS_OK, RUI_STATUS_WARN, RUI_STATUS_HIGH, RUI_STATUS_CRIT, RUI_STATUS_LOW };
        rui_status_dot(ctx, st[i % 5]);
        rui_textf(ctx, &(rui_text_style){ .role = RUI_F_MONO, .size = 11.5f, .color = th->color[RUI_C_TEXT_FAINT], .w = rui_fixed(64) }, "ENG-%d", 10 + i);
        rui_text(ctx, titles[i % 9], &(rui_text_style){ .w = rui_grow(1) });
        rui_text(ctx, i % 3 ? "2h ago" : "yesterday", &(rui_text_style){ .size = th->small_size, .color = th->color[RUI_C_TEXT_FAINT] });
        rui_list_row_end(ctx);
    }
    rui_list_end(ctx);
    rui_box_end(ctx);
    rui_box_end(ctx);

    if (rui_popup_begin(ctx, "newmenu", rui_fixed(200))) {
        rui_menu_item(ctx, "New item", "N");
        rui_menu_item(ctx, "New from template", NULL);
        rui_separator(ctx);
        rui_menu_item(ctx, "Import...", "Ctrl+I");
        rui_popup_end(ctx);
    }
}
