/* Theme presets. Values come from the visual references (neutral graphite surfaces, hairline separators, one accent,
 * severity by shape and colour) and are deliberately few: every widget reads only these tokens. */
#include "internal.h"

static void common(rui_theme *t) {
    for (int i = 0; i < RUI_F_COUNT; i++) t->font[i] = RUI_NO_FONT;
    t->text_size = 13.0f;
    t->small_size = 11.5f;
    t->title_size = 15.0f;
    t->line_height = 1.4f;
    t->row_height = 32.0f;
    t->control_height = 28.0f;
    t->pad = 10.0f;
    t->gap = 8.0f;
    t->radius = 5.0f;
    t->radius_panel = 8.0f;
    t->icon_size = 16.0f;
    t->motion_ms = 110.0f;
}

rui_theme rui_theme_dark(void) {
    rui_theme t;
    memset(&t, 0, sizeof t);
    common(&t);
    rui_color *c = t.color;
    c[RUI_C_BG]            = RUI_RGB(0x1B1C1E);
    c[RUI_C_SURFACE]       = RUI_RGB(0x202124);
    c[RUI_C_SURFACE_ALT]   = RUI_RGB(0x25262A);
    c[RUI_C_RAISED]        = RUI_RGB(0x2A2B2F);
    c[RUI_C_HOVER]         = RUI_RGBA(0xFFFFFF, 14);
    c[RUI_C_PRESSED]       = RUI_RGBA(0xFFFFFF, 24);
    c[RUI_C_SELECTED]      = RUI_RGB(0x2C3A55);
    c[RUI_C_BORDER]        = RUI_RGB(0x2C2D31);
    c[RUI_C_BORDER_STRONG] = RUI_RGB(0x3A3B40);
    c[RUI_C_TEXT]          = RUI_RGB(0xE4E5E7);
    c[RUI_C_TEXT_MUTED]    = RUI_RGB(0x9A9CA3);
    c[RUI_C_TEXT_FAINT]    = RUI_RGB(0x6C6E76);
    c[RUI_C_ACCENT]        = RUI_RGB(0x3D7EFF);
    c[RUI_C_ACCENT_TEXT]   = RUI_RGB(0xFFFFFF);
    c[RUI_C_FOCUS]         = RUI_RGBA(0x5B93FF, 220);
    c[RUI_C_OK]            = RUI_RGB(0x4CB782);
    c[RUI_C_INFO]          = RUI_RGB(0x6E9BFF);
    c[RUI_C_WARN]          = RUI_RGB(0xE5B53D);
    c[RUI_C_HIGH]          = RUI_RGB(0xF08A4B);
    c[RUI_C_CRIT]          = RUI_RGB(0xEF5A5A);
    c[RUI_C_SHADOW]        = RUI_RGBA(0x000000, 150);
    return t;
}

rui_theme rui_theme_light(void) {
    rui_theme t;
    memset(&t, 0, sizeof t);
    common(&t);
    rui_color *c = t.color;
    c[RUI_C_BG]            = RUI_RGB(0xFAFAF9);
    c[RUI_C_SURFACE]       = RUI_RGB(0xF3F3F2);
    c[RUI_C_SURFACE_ALT]   = RUI_RGB(0xEDEDEB);
    c[RUI_C_RAISED]        = RUI_RGB(0xFFFFFF);
    c[RUI_C_HOVER]         = RUI_RGBA(0x000000, 10);
    c[RUI_C_PRESSED]       = RUI_RGBA(0x000000, 20);
    c[RUI_C_SELECTED]      = RUI_RGB(0xDCE7FF);
    c[RUI_C_BORDER]        = RUI_RGB(0xE5E4E2);
    c[RUI_C_BORDER_STRONG] = RUI_RGB(0xD3D2CF);
    c[RUI_C_TEXT]          = RUI_RGB(0x1C1B19);
    c[RUI_C_TEXT_MUTED]    = RUI_RGB(0x5F5D58);
    c[RUI_C_TEXT_FAINT]    = RUI_RGB(0x8E8C86);
    c[RUI_C_ACCENT]        = RUI_RGB(0x005FFC);
    c[RUI_C_ACCENT_TEXT]   = RUI_RGB(0xFFFFFF);
    c[RUI_C_FOCUS]         = RUI_RGBA(0x005FFC, 200);
    c[RUI_C_OK]            = RUI_RGB(0x15803D);
    c[RUI_C_INFO]          = RUI_RGB(0x2563EB);
    c[RUI_C_WARN]          = RUI_RGB(0xB7791F);
    c[RUI_C_HIGH]          = RUI_RGB(0xD9480F);
    c[RUI_C_CRIT]          = RUI_RGB(0xC0262D);
    c[RUI_C_SHADOW]        = RUI_RGBA(0x000000, 60);
    return t;
}
