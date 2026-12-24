/* Component styles: defaults derived from theme tokens, global replacement, scoped overrides. */
#include "internal.h"

static rui_color none(void) { rui_color c = { 0, 0, 0, 0 }; return c; }

static rui_color mix(rui_color a, rui_color b, float t) {
    /* a transparent end contributes no colour of its own: fade alpha only */
    if (a.a == 0) { a.r = b.r; a.g = b.g; a.b = b.b; }
    if (b.a == 0) { b.r = a.r; b.g = a.g; b.b = a.b; }
    rui_color c = { (uint8_t)(a.r + (b.r - a.r) * t), (uint8_t)(a.g + (b.g - a.g) * t), (uint8_t)(a.b + (b.b - a.b) * t),
                    (uint8_t)(a.a + (b.a - a.a) * t) };
    return c;
}

/* overlay colour o (with its alpha, times k) on base; on a transparent base the overlay itself, alpha scaled */
static rui_color over(rui_color base, rui_color o, float k) {
    float a = (float)o.a / 255.0f * k;
    if (a > 1) a = 1;
    if (base.a == 0) { rui_color c = o; c.a = (uint8_t)(a * 255.0f + 0.5f); return c; }
    rui_color c = { (uint8_t)(base.r + (o.r - base.r) * a), (uint8_t)(base.g + (o.g - base.g) * a),
                    (uint8_t)(base.b + (o.b - base.b) * a), base.a };
    return c;
}

static rui_colors cs(rui_color bg, rui_color fg, rui_color border) { rui_colors c = { bg, fg, border }; return c; }

rui_style rui_style_default(const rui_theme *t, rui_style_id id) {
    const rui_color *c = t->color;
    const rui_color white = { 255, 255, 255, 255 }, black = { 0, 0, 0, 255 };
    rui_style s;
    memset(&s, 0, sizeof s);
    s.radius = t->radius;
    s.font_role = RUI_F_BODY;
    s.align = RUI_ALIGN_START;
    switch (id) {
    case RUI_STYLE_BUTTON:
    case RUI_STYLE_BUTTON_DANGER: {
        rui_color fg = id == RUI_STYLE_BUTTON_DANGER ? c[RUI_C_CRIT] : c[RUI_C_TEXT];
        rui_color hover = over(c[RUI_C_RAISED], c[RUI_C_HOVER], 1);
        s.normal = cs(c[RUI_C_RAISED], fg, c[RUI_C_BORDER_STRONG]);
        s.hover = cs(hover, fg, c[RUI_C_BORDER_STRONG]);
        s.active = cs(over(hover, c[RUI_C_PRESSED], 1), fg, c[RUI_C_BORDER_STRONG]);
        s.selected = s.hover;
        rui_color dbg = c[RUI_C_RAISED];
        dbg.a /= 2;
        s.disabled = cs(dbg, c[RUI_C_TEXT_FAINT], c[RUI_C_BORDER_STRONG]);
        s.border_w = 1; s.pad_x = 12; s.height = t->control_height; s.gap = 8;
        s.font_role = RUI_F_STRONG; s.align = RUI_ALIGN_CENTER;
        break;
    }
    case RUI_STYLE_BUTTON_PRIMARY: {
        rui_color a = c[RUI_C_ACCENT], h = mix(a, white, 0.10f);
        s.normal = cs(a, c[RUI_C_ACCENT_TEXT], none());
        s.hover = cs(h, c[RUI_C_ACCENT_TEXT], none());
        s.active = cs(mix(h, black, 0.12f), c[RUI_C_ACCENT_TEXT], none());
        s.selected = s.hover;
        rui_color d = a;
        d.a /= 2;
        s.disabled = cs(d, c[RUI_C_TEXT_FAINT], none());
        s.pad_x = 12; s.height = t->control_height; s.gap = 8;
        s.font_role = RUI_F_STRONG; s.align = RUI_ALIGN_CENTER;
        break;
    }
    case RUI_STYLE_BUTTON_GHOST:
        s.normal = cs(none(), c[RUI_C_TEXT], none());
        s.hover = cs(over(none(), c[RUI_C_HOVER], 1), c[RUI_C_TEXT], none());
        s.active = cs(over(s.hover.bg, c[RUI_C_PRESSED], 1), c[RUI_C_TEXT], none());
        s.selected = cs(over(none(), c[RUI_C_HOVER], 1.6f), c[RUI_C_TEXT], none());
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.pad_x = 12; s.height = t->control_height; s.gap = 8;
        s.font_role = RUI_F_STRONG; s.align = RUI_ALIGN_START;
        break;
    case RUI_STYLE_INPUT:
        s.normal = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], c[RUI_C_BORDER_STRONG]);
        s.hover = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], c[RUI_C_TEXT_FAINT]);
        s.active = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], c[RUI_C_ACCENT]); /* focused */
        s.selected = s.active;
        s.disabled = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT_FAINT], c[RUI_C_BORDER]);
        s.accent = cs(c[RUI_C_ACCENT], c[RUI_C_TEXT_FAINT], none()); /* selection, placeholder */
        s.accent.bg.a = 90;
        s.border_w = 1; s.pad_x = 8; s.height = t->control_height;
        break;
    case RUI_STYLE_TOGGLE:
        s.normal = cs(c[RUI_C_RAISED], c[RUI_C_TEXT_MUTED], c[RUI_C_BORDER_STRONG]); /* track off, knob */
        s.hover = cs(over(c[RUI_C_RAISED], c[RUI_C_HOVER], 1), c[RUI_C_TEXT_MUTED], c[RUI_C_BORDER_STRONG]);
        s.active = s.hover;
        s.selected = s.normal;
        s.disabled = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT_FAINT], c[RUI_C_BORDER]);
        s.accent = cs(c[RUI_C_ACCENT], white, c[RUI_C_ACCENT]); /* track on, knob */
        s.border_w = 1; s.radius = 9; s.height = 18; s.pad_x = 2; s.gap = 10; s.icon_size = 14; /* knob */
        break;
    case RUI_STYLE_CHECKBOX:
        s.normal = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], c[RUI_C_BORDER_STRONG]);
        s.hover = cs(over(c[RUI_C_SURFACE_ALT], c[RUI_C_HOVER], 1), c[RUI_C_TEXT], c[RUI_C_BORDER_STRONG]);
        s.active = s.hover;
        s.selected = s.normal;
        s.disabled = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT_FAINT], c[RUI_C_BORDER]);
        s.accent = cs(c[RUI_C_ACCENT], c[RUI_C_ACCENT_TEXT], none());
        s.border_w = 1; s.radius = 4; s.height = 16; s.gap = 10; s.icon_size = 14;
        break;
    case RUI_STYLE_SEGMENTED:
        s.normal = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], c[RUI_C_BORDER]);
        s.border_w = 1; s.radius = t->radius + 1; s.pad_x = 2; s.pad_y = 2; s.gap = 2; s.height = t->control_height - 2;
        break;
    case RUI_STYLE_SEGMENT:
        s.normal = cs(none(), c[RUI_C_TEXT_MUTED], none());
        s.hover = cs(over(none(), c[RUI_C_HOVER], 1), c[RUI_C_TEXT_MUTED], none());
        s.active = s.hover;
        s.selected = cs(c[RUI_C_RAISED], c[RUI_C_TEXT], c[RUI_C_BORDER_STRONG]);
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.border_w = 1; s.pad_x = 10; s.font_size = t->small_size + 0.5f; s.align = RUI_ALIGN_CENTER;
        break;
    case RUI_STYLE_LIST_ROW:
        s.normal = cs(none(), c[RUI_C_TEXT], none());
        s.hover = cs(over(none(), c[RUI_C_HOVER], 1), c[RUI_C_TEXT], none());
        s.active = s.hover;
        s.selected = cs(c[RUI_C_SELECTED], c[RUI_C_TEXT], c[RUI_C_FOCUS]); /* border: when focused */
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.radius = 0; s.border_w = 1; s.pad_x = t->pad + 2; s.gap = 10; s.height = t->row_height;
        break;
    case RUI_STYLE_TABLE_HEADER:
        s.normal = cs(none(), c[RUI_C_TEXT_MUTED], c[RUI_C_BORDER]);
        s.hover = cs(none(), c[RUI_C_TEXT], c[RUI_C_BORDER]);
        s.active = s.hover;
        s.selected = cs(none(), c[RUI_C_TEXT], c[RUI_C_ACCENT]); /* sorted column */
        s.disabled = s.normal;
        s.radius = 0; s.border_w = 1; s.pad_x = 16; s.pad_y = 8; s.height = 34; s.font_size = t->small_size + 0.5f;
        s.font_role = RUI_F_STRONG;
        break;
    case RUI_STYLE_TABLE_ROW:
        s.normal = cs(none(), c[RUI_C_TEXT], c[RUI_C_BORDER]); /* border: the line between rows */
        s.hover = cs(over(none(), c[RUI_C_HOVER], 1), c[RUI_C_TEXT], c[RUI_C_BORDER]);
        s.active = s.hover;
        s.selected = cs(c[RUI_C_SELECTED], c[RUI_C_TEXT], c[RUI_C_BORDER]);
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], c[RUI_C_BORDER]);
        s.radius = 0; s.border_w = 1; s.pad_x = 16; s.pad_y = 9; s.height = 0; s.gap = 0;
        break;
    case RUI_STYLE_POPUP:
        s.normal = cs(c[RUI_C_SURFACE], c[RUI_C_TEXT], c[RUI_C_BORDER_STRONG]);
        s.border_w = 1; s.radius = t->radius_panel; s.pad_x = 4; s.pad_y = 4; s.gap = 1;
        s.shadow_blur = 14; s.shadow_y = 4; s.shadow = c[RUI_C_SHADOW];
        break;
    case RUI_STYLE_MENU_ITEM:
        s.normal = cs(none(), c[RUI_C_TEXT], none());
        s.hover = cs(over(none(), c[RUI_C_HOVER], 1), c[RUI_C_TEXT], none());
        s.active = s.hover;
        s.selected = s.hover;
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.accent = cs(none(), c[RUI_C_TEXT_FAINT], none()); /* shortcut text */
        s.pad_x = 8; s.height = t->row_height - 4; s.gap = 8; s.icon_size = 14;
        break;
    case RUI_STYLE_BADGE:
        s.normal = cs(c[RUI_C_TEXT_MUTED], c[RUI_C_TEXT_MUTED], none());
        s.normal.bg.a = 38; /* the badge's colour comes from its status; this alpha tints the background */
        s.radius = 4; s.pad_x = 6; s.height = t->small_size + 7; s.font_size = t->small_size; s.font_role = RUI_F_STRONG;
        break;
    case RUI_STYLE_PROGRESS:
        s.normal = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], none());
        s.accent = cs(c[RUI_C_ACCENT], c[RUI_C_ACCENT_TEXT], none());
        s.radius = 2; s.height = 4;
        break;
    case RUI_STYLE_SCROLLBAR: {
        rui_color th = c[RUI_C_TEXT_FAINT];
        th.a = 110;
        s.accent = cs(th, th, none());
        s.hover = s.accent;
        s.hover.bg.a = 190;
        s.height = 4; s.pad_x = 2; s.gap = 2; s.radius = 2; /* thumb width, extra width when hot, inset */
        break;
    }
    case RUI_STYLE_TOOLTIP:
        s.normal = cs(c[RUI_C_TEXT], c[RUI_C_BG], none());
        s.radius = 4; s.pad_x = 7; s.pad_y = 4; s.font_size = t->small_size;
        s.shadow_blur = 8; s.shadow_y = 2; s.shadow = c[RUI_C_SHADOW];
        break;
    case RUI_STYLE_LINK:
        s.normal = cs(none(), c[RUI_C_ACCENT], none());
        s.hover = cs(none(), mix(c[RUI_C_ACCENT], c[RUI_C_TEXT], 0.3f), c[RUI_C_ACCENT]); /* border: underline */
        s.active = s.hover;
        s.selected = s.normal;
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.border_w = 1; s.radius = 0;
        break;
    case RUI_STYLE_DETAILS:
        s.normal = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT_MUTED], none());
        s.hover = cs(c[RUI_C_SURFACE_ALT], c[RUI_C_TEXT], none());
        s.active = s.hover;
        s.selected = s.normal;
        s.disabled = s.normal;
        s.radius = 6; s.pad_x = 10; s.pad_y = 6; s.gap = 6; s.icon_size = 12;
        break;
    case RUI_STYLE_FOCUS:
        s.normal = cs(none(), none(), c[RUI_C_FOCUS]);
        s.border_w = 2; s.pad_x = 2; /* ring width and its distance from the widget */
        break;
    case RUI_STYLE_SECTION:
        s.normal = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.pad_x = 2; s.pad_y = 4; s.gap = 10; /* gap: space above */
        s.font_size = t->small_size; s.font_role = RUI_F_STRONG;
        break;
    case RUI_STYLE_SEPARATOR:
        s.normal = cs(c[RUI_C_BORDER], none(), none());
        s.height = 0; /* 0: exactly one physical pixel */
        break;
    case RUI_STYLE_TAB:
        s.normal = cs(none(), c[RUI_C_TEXT_MUTED], none());
        s.hover = cs(none(), c[RUI_C_TEXT], none());
        s.active = s.hover;
        s.selected = cs(none(), c[RUI_C_TEXT], c[RUI_C_ACCENT]); /* border: underline of the current tab */
        s.disabled = cs(none(), c[RUI_C_TEXT_FAINT], none());
        s.border_w = 2; s.radius = 0; s.pad_x = 12; s.height = t->control_height + 4; s.font_role = RUI_F_STRONG;
        s.align = RUI_ALIGN_CENTER;
        break;
    default: break;
    }
    return s;
}

void rui__styles_derive(rui_ctx *ctx) {
    for (int i = 0; i < RUI_STYLE_COUNT; i++) ctx->styles[i] = rui_style_default(&ctx->theme, (rui_style_id)i);
}

void rui_set_style(rui_ctx *ctx, rui_style_id id, const rui_style *style) {
    if (id < 0 || id >= RUI_STYLE_COUNT || !style) return;
    ctx->styles[id] = *style;
    ctx->invalidated = true;
}

const rui_style *rui_get_style(const rui_ctx *ctx, rui_style_id id) {
    if (id < 0 || id >= RUI_STYLE_COUNT) id = RUI_STYLE_BUTTON;
    for (int i = RUI_MIN(ctx->style_depth, RUI_STYLE_STACK) - 1; i >= 0; i--)
        if (ctx->style_stack[i].id == id) return &ctx->style_stack[i].style;
    return &ctx->styles[id];
}

void rui_push_style(rui_ctx *ctx, rui_style_id id, const rui_style *style) {
    if (ctx->style_depth < RUI_STYLE_STACK && style && id >= 0 && id < RUI_STYLE_COUNT) {
        ctx->style_stack[ctx->style_depth].id = id;
        ctx->style_stack[ctx->style_depth].style = *style;
    }
    ctx->style_depth++; /* counted even when full, so pops stay balanced */
}

void rui_pop_style(rui_ctx *ctx) { if (ctx->style_depth > 0) ctx->style_depth--; }

/* Colours of a style for an interaction state: normal blended toward hover by `hot` and toward active by `act`;
 * selected and disabled replace normal. */
rui_colors rui__style_colors(const rui_style *s, float hot, float act, bool selected, bool disabled) {
    if (disabled) return s->disabled;
    rui_colors base = selected ? s->selected : s->normal;
    rui_colors r = base;
    if (hot > 0) {
        r.bg = mix(base.bg, s->hover.bg, hot); r.fg = mix(base.fg, s->hover.fg, hot); r.border = mix(base.border, s->hover.border, hot);
        if (selected) r.bg = mix(base.bg, over(base.bg, s->hover.bg, 1), hot);
    }
    if (act > 0) { r.bg = mix(r.bg, s->active.bg, act); r.fg = mix(r.fg, s->active.fg, act); r.border = mix(r.border, s->active.border, act); }
    return r;
}
