/* Widgets: compositions of boxes, text and sprites. Every colour and size comes from a rui_style (style.c), so an
 * application restyles a widget without touching this file. */
#include "internal.h"

static rui_color mix(rui_color a, rui_color b, float t) {
    t = RUI_CLAMP(t, 0.0f, 1.0f);
    rui_color c = { (uint8_t)(a.r + (b.r - a.r) * t), (uint8_t)(a.g + (b.g - a.g) * t), (uint8_t)(a.b + (b.b - a.b) * t),
                    (uint8_t)(a.a + (b.a - a.a) * t) };
    return c;
}

static const rui_color *tok(rui_ctx *ctx) { return ctx->theme.color; }

static const char *display_copy(rui_ctx *ctx, const char *label, size_t len) {
    const char *s = rui__arena_strdup(&ctx->arena[ctx->cur], label, len);
    return s ? s : "";
}

static rui_node *last_node(rui_ctx *ctx) { return ctx->node_count ? &ctx->nodes[ctx->node_count - 1] : NULL; }

static rui_node *open_node(rui_ctx *ctx) {
    rui_node *p = rui__current_parent(ctx);
    return p;
}

static const rui_style *sty(const rui_ctx *ctx, rui_style_id id, const rui_style *override) {
    return override ? override : rui_get_style(ctx, id);
}

/* text in a widget, in the style's font */
static void text_st(rui_ctx *ctx, const char *str, const rui_style *st, rui_color color, rui_size w, int overflow, int align) {
    rui_text_style ts;
    memset(&ts, 0, sizeof ts);
    ts.role = (rui_font_role)st->font_role; ts.font = st->font; ts.size = st->font_size; ts.tracking = st->tracking;
    ts.color = color; ts.w = w; ts.overflow = (uint8_t)overflow; ts.align = (uint8_t)align;
    rui_text(ctx, str, &ts);
}

static void text_in(rui_ctx *ctx, const char *s, int role, float size, rui_color color, rui_size w, int overflow, int align) {
    rui_text_style st;
    memset(&st, 0, sizeof st);
    st.role = (rui_font_role)role; st.size = size; st.color = color; st.w = w;
    st.overflow = (uint8_t)overflow; st.align = (uint8_t)align;
    rui_text(ctx, s, &st);
}

/* ---- icons and shapes ----------------------------------------------------------------------------------------- */
static void sprite_node(rui_ctx *ctx, int kind, int which, float size, rui_color color) {
    rui_node *n = rui__node_push(ctx, RUI_NODE_SPRITE, 0);
    if (!n) return;
    n->sprite_kind = (uint16_t)kind;
    n->sprite_param = (uint16_t)which;
    n->font_size = size > 0 ? size : ctx->theme.icon_size;
    n->sw = rui_fixed(n->font_size);
    n->sh = rui_fixed(n->font_size);
    n->color = color.a ? color : tok(ctx)[RUI_C_TEXT_MUTED];
}

void rui_icon(rui_ctx *ctx, int icon, float size, rui_color color) { sprite_node(ctx, RUI_SPR_ICON, icon, size, color); }
void rui_shape(rui_ctx *ctx, rui_shape_kind shape, float size, rui_color color) { sprite_node(ctx, RUI_SPR_SHAPE, shape, size, color); }

/* ---- buttons -------------------------------------------------------------------------------------------------- */
bool rui_button(rui_ctx *ctx, const char *label) { return rui_button_ex(ctx, label, NULL); }

bool rui_button_ex(rui_ctx *ctx, const char *label, const rui_button_opts *opts) {
    rui_button_opts def;
    memset(&def, 0, sizeof def);
    if (!opts) opts = &def;
    static const rui_style_id ids[] = { RUI_STYLE_BUTTON, RUI_STYLE_BUTTON_PRIMARY, RUI_STYLE_BUTTON_GHOST, RUI_STYLE_BUTTON_DANGER };
    const rui_style *ss = sty(ctx, ids[opts->kind < 4 ? opts->kind : 0], opts->style);
    const char *disp; size_t dlen;
    rui_id id = rui__label_id(ctx, label, &disp, &dlen);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in;
    memset(&in, 0, sizeof in);
    if (!opts->disabled) in = rui_interact(ctx, id);
    float hot = 0, act = 0;
    if (st) {
        st->hot = rui__anim(ctx, st->hot, in.hovered || in.held ? 1.0f : 0.0f);
        st->act = rui__anim(ctx, st->act, in.held ? 1.0f : 0.0f);
        hot = st->hot; act = st->act;
    }
    rui_colors col = rui__style_colors(ss, hot, act, opts->selected, opts->disabled);
    float icon = ss->icon_size > 0 ? ss->icon_size : ctx->theme.icon_size;
    float height = ss->height > 0 ? ss->height : ctx->theme.control_height;
    bool icon_only = dlen == 0 && opts->icon;
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW;
    b.w = opts->w.kind ? opts->w : rui_fit();
    b.h = rui_fixed(height);
    b.align_main = icon_only ? RUI_ALIGN_CENTER : ss->align;
    b.align_cross = RUI_ALIGN_CENTER;
    b.gap = ss->gap;
    b.pad_l = b.pad_r = icon_only ? (height - icon) * 0.5f : ss->pad_x;
    if (opts->icon && !icon_only) b.pad_l = RUI_MAX(0.0f, ss->pad_x - 3);
    b.pad_t = b.pad_b = ss->pad_y;
    b.bg = col.bg; b.border = col.border; b.border_w = col.border.a ? ss->border_w : 0.0f;
    b.radius = ss->radius;
    b.flags = opts->disabled ? 0 : (RUI_BOX_HIT | RUI_BOX_FOCUSABLE);
    rui_box_begin(ctx, id, &b);
    rui_node *n = open_node(ctx);
    if (n) { n->role = RUI_ROLE_BUTTON; n->label = display_copy(ctx, disp, dlen); n->disabled = opts->disabled; n->checked = opts->selected; }
    if (opts->icon) rui_icon(ctx, opts->icon, icon, col.fg);
    if (dlen) text_st(ctx, n ? n->label : "", ss, col.fg, rui_fit(), RUI_TEXT_ELIDE, RUI_ALIGN_CENTER);
    rui_box_end(ctx);
    return in.activated && !opts->disabled;
}

/* ---- toggles -------------------------------------------------------------------------------------------------- */
static bool row_control(rui_ctx *ctx, const char *label, bool *value, bool is_switch) {
    const char *disp; size_t dlen;
    rui_id id = rui__label_id(ctx, label, &disp, &dlen);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in = rui_interact(ctx, id);
    bool changed = false;
    if (in.activated && value) { *value = !*value; changed = true; }
    bool on = value && *value;
    float hot = 0, t = on ? 1.0f : 0.0f;
    if (st) {
        if (st->flags == 0) { st->t = t; st->flags = 1; } /* first sight: no slide-in */
        st->hot = rui__anim(ctx, st->hot, in.hovered ? 1.0f : 0.0f);
        st->t = rui__anim(ctx, st->t, t);
        hot = st->hot; t = st->t;
    }
    const rui_style *ss = rui_get_style(ctx, is_switch ? RUI_STYLE_TOGGLE : RUI_STYLE_CHECKBOX);
    rui_colors off = rui__style_colors(ss, hot, 0, false, false);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.w = rui_grow(1); b.h = rui_fixed(ctx->theme.control_height);
    b.align_cross = RUI_ALIGN_CENTER; b.gap = ss->gap; b.radius = ctx->theme.radius;
    b.pad_l = 2; b.pad_r = 2;
    b.flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE;
    rui_box_begin(ctx, id, &b);
    rui_node *n = open_node(ctx);
    const char *lab = display_copy(ctx, disp, dlen);
    if (n) { n->role = is_switch ? RUI_ROLE_TOGGLE : RUI_ROLE_CHECKBOX; n->label = lab; n->checked = on; }
    if (!is_switch) {
        float sz = ss->height > 0 ? ss->height : 16;
        rui_box cb;
        memset(&cb, 0, sizeof cb);
        cb.w = rui_fixed(sz); cb.h = rui_fixed(sz); cb.radius = ss->radius;
        cb.align_main = RUI_ALIGN_CENTER; cb.align_cross = RUI_ALIGN_CENTER;
        cb.bg = on ? ss->accent.bg : off.bg;
        cb.border = on ? ss->accent.border : off.border; cb.border_w = ss->border_w;
        rui_box_begin(ctx, 0, &cb);
        if (on) rui_icon(ctx, RUI_ICON_CHECK, ss->icon_size > 0 ? ss->icon_size : sz - 2, ss->accent.fg);
        rui_box_end(ctx);
    }
    text_st(ctx, lab, ss, ss->label.a ? ss->label : ctx->theme.color[RUI_C_TEXT], rui_grow(1), RUI_TEXT_ELIDE, RUI_ALIGN_START);
    if (is_switch) {
        const float th = ss->height > 0 ? ss->height : 18, inset = ss->pad_x, knob = ss->icon_size > 0 ? ss->icon_size : th - 4;
        const float tw = th * 1.6667f;
        rui_box tr;
        memset(&tr, 0, sizeof tr);
        tr.dir = RUI_ROW; tr.w = rui_fixed(tw); tr.h = rui_fixed(th); tr.radius = ss->radius;
        tr.align_cross = RUI_ALIGN_CENTER; tr.pad_l = inset; tr.pad_r = inset;
        tr.bg = mix(off.bg, ss->accent.bg, t);
        tr.border = mix(off.border, ss->accent.border, t); tr.border_w = ss->border_w;
        rui_box_begin(ctx, 0, &tr);
        rui_spacer(ctx, rui_fixed((tw - 2 * inset - knob) * t), rui_fixed(1));
        rui_box kb;
        memset(&kb, 0, sizeof kb);
        kb.w = rui_fixed(knob); kb.h = rui_fixed(knob); kb.radius = RUI_MIN(ss->radius, knob * 0.5f); /* square tracks, square knobs */
        kb.bg = mix(off.fg, ss->accent.fg, t);
        rui_box_begin(ctx, 0, &kb);
        rui_box_end(ctx);
        rui_box_end(ctx);
    }
    rui_box_end(ctx);
    return changed;
}

bool rui_toggle(rui_ctx *ctx, const char *label, bool *value) { return row_control(ctx, label, value, true); }
bool rui_checkbox(rui_ctx *ctx, const char *label, bool *value) { return row_control(ctx, label, value, false); }

/* ---- segmented control ------------------------------------------------------------------------------------- */
bool rui_segmented(rui_ctx *ctx, const char *id_label, const char *const *labels, int n, int *selected) {
    rui_id id = rui__label_id(ctx, id_label, NULL, NULL);
    const rui_style *gs = rui_get_style(ctx, RUI_STYLE_SEGMENTED), *ss = rui_get_style(ctx, RUI_STYLE_SEGMENT);
    bool changed = false;
    int sel = selected ? *selected : 0;
    if (ctx->focused == id && n > 0) {
        if (rui__key_pressed(ctx, RUI_KEY_LEFT, NULL) && sel > 0) { sel--; changed = true; }
        if (rui__key_pressed(ctx, RUI_KEY_RIGHT, NULL) && sel < n - 1) { sel++; changed = true; }
    }
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.h = rui_fixed(gs->height > 0 ? gs->height : ctx->theme.control_height - 2);
    b.pad_l = b.pad_r = gs->pad_x; b.pad_t = b.pad_b = gs->pad_y; b.gap = gs->gap;
    b.bg = gs->normal.bg; b.radius = gs->radius; b.border = gs->normal.border; b.border_w = gs->border_w;
    b.flags = RUI_BOX_FOCUSABLE;
    rui__state(ctx, id);
    rui_box_begin(ctx, id, &b);
    rui_push_id(ctx, id);
    for (int i = 0; i < n; i++) {
        rui_id sid = rui_id_int(ctx, i);
        rui_state *st = rui__state(ctx, sid);
        rui_interaction in = rui_interact(ctx, sid);
        if (in.clicked || in.pressed) { if (sel != i) changed = true; sel = i; ctx->focused = id; ctx->focus_visible = false; }
        float hot = 0;
        if (st) { st->hot = rui__anim(ctx, st->hot, in.hovered ? 1.0f : 0.0f); hot = st->hot; }
        bool on = sel == i;
        rui_colors col = rui__style_colors(ss, on ? 0 : hot, 0, on, false);
        rui_box sb;
        memset(&sb, 0, sizeof sb);
        sb.dir = RUI_ROW; sb.h = rui_grow(1); sb.pad_l = sb.pad_r = ss->pad_x; sb.align_cross = RUI_ALIGN_CENTER;
        sb.align_main = ss->align;
        sb.radius = ss->radius;
        sb.bg = col.bg; sb.border = col.border; sb.border_w = col.border.a ? ss->border_w : 0;
        sb.flags = RUI_BOX_HIT;
        rui_box_begin(ctx, sid, &sb);
        rui_node *nd = open_node(ctx);
        if (nd) { nd->role = RUI_ROLE_BUTTON; nd->label = display_copy(ctx, labels[i], strlen(labels[i])); nd->checked = on; }
        rui_style ts = *ss;
        if (on) ts.font_role = RUI_F_STRONG;
        text_st(ctx, labels[i], &ts, col.fg, rui_fit(), RUI_TEXT_CLIP, RUI_ALIGN_CENTER);
        rui_box_end(ctx);
    }
    rui_pop_id(ctx);
    rui_box_end(ctx);
    if (changed && selected) *selected = sel;
    return changed;
}

/* ---- static decorations --------------------------------------------------------------------------------------- */
void rui_separator(rui_ctx *ctx) {
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_SEPARATOR);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.w = rui_grow(1);
    b.h = rui_fixed(ss->height > 0 ? ss->height : 1.0f / ctx->scale); /* default: exactly one physical pixel */
    b.bg = ss->normal.bg;
    rui_box_begin(ctx, 0, &b);
    rui_box_end(ctx);
}

void rui_section(rui_ctx *ctx, const char *label) {
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_SECTION);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.w = rui_grow(1); b.h = rui_fit(); b.pad_t = ss->gap; b.pad_b = ss->pad_y; b.pad_l = ss->pad_x;
    rui_box_begin(ctx, 0, &b);
    rui_style ts = *ss;
    if (ts.font_size <= 0) ts.font_size = ctx->theme.small_size;
    text_st(ctx, label, &ts, ss->normal.fg, rui_grow(1), RUI_TEXT_ELIDE, RUI_ALIGN_START);
    rui_box_end(ctx);
}

/* ---- status --------------------------------------------------------------------------------------------------- */
rui_color rui_status_color(const rui_ctx *ctx, rui_status s) {
    const rui_color *c = ctx->theme.color;
    switch (s) {
    case RUI_STATUS_OK: return c[RUI_C_OK];
    case RUI_STATUS_INFO: return c[RUI_C_INFO];
    case RUI_STATUS_LOW: return c[RUI_C_TEXT_MUTED];
    case RUI_STATUS_WARN: return c[RUI_C_WARN];
    case RUI_STATUS_HIGH: return c[RUI_C_HIGH];
    case RUI_STATUS_CRIT: return c[RUI_C_CRIT];
    default: return c[RUI_C_TEXT_FAINT];
    }
}

static rui_shape_kind status_shape(rui_status s) {
    switch (s) {
    case RUI_STATUS_OK: return RUI_SHAPE_DOT;
    case RUI_STATUS_WARN: return RUI_SHAPE_DIAMOND;
    case RUI_STATUS_HIGH: return RUI_SHAPE_TRIANGLE;
    case RUI_STATUS_CRIT: return RUI_SHAPE_SQUARE;
    default: return RUI_SHAPE_RING;
    }
}

void rui_status_dot(rui_ctx *ctx, rui_status s) {
    rui_shape(ctx, status_shape(s), 10, rui_status_color(ctx, s));
    rui_node *n = last_node(ctx);
    if (n && n->kind == RUI_NODE_SPRITE) {
        static const char *names[] = { "ok", "info", "low", "warning", "high", "critical", "idle" };
        n->role = RUI_ROLE_STATUS;
        n->label = names[RUI_CLAMP((int)s, 0, 6)];
    }
}

void rui_status_label(rui_ctx *ctx, rui_status s, const char *label) {
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.gap = 7; b.align_cross = RUI_ALIGN_CENTER; b.h = rui_fit();
    rui_box_begin(ctx, 0, &b);
    rui_status_dot(ctx, s);
    text_in(ctx, label, RUI_F_BODY, 0, (rui_color){ 0, 0, 0, 0 }, rui_fit(), RUI_TEXT_ELIDE, RUI_ALIGN_START);
    rui_box_end(ctx);
}

void rui_badge(rui_ctx *ctx, const char *text, rui_status s) {
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_BADGE);
    rui_color col = rui_status_color(ctx, s), bg = col;
    bg.a = ss->normal.bg.a;
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.align_cross = RUI_ALIGN_CENTER;
    b.pad_l = b.pad_r = ss->pad_x; b.h = rui_fixed(ss->height > 0 ? ss->height : ctx->theme.small_size + 7);
    b.bg = bg; b.radius = ss->radius;
    if (ss->border_w > 0) { b.border = col; b.border_w = ss->border_w; }
    rui_box_begin(ctx, 0, &b);
    text_st(ctx, text, ss, col, rui_fit(), RUI_TEXT_CLIP, RUI_ALIGN_START);
    rui_box_end(ctx);
}

void rui_progress(rui_ctx *ctx, float value) {
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_PROGRESS);
    rui_box tr;
    memset(&tr, 0, sizeof tr);
    tr.dir = RUI_ROW; tr.w = rui_grow(1); tr.h = rui_fixed(ss->height > 0 ? ss->height : 4); tr.radius = ss->radius;
    tr.bg = ss->normal.bg;
    tr.flags = RUI_BOX_CLIP;
    rui_box_begin(ctx, 0, &tr);
    rui_node *n = open_node(ctx);
    if (n) { n->role = RUI_ROLE_PROGRESS; n->label = ""; }
    rui_box f;
    memset(&f, 0, sizeof f);
    f.h = rui_grow(1); f.radius = ss->radius; f.bg = ss->accent.bg;
    if (value >= 0) {
        f.w = rui_pct(RUI_CLAMP(value, 0.0f, 1.0f));
    } else {
        float t = (float)fmod(ctx->time * 0.8, 1.0);
        rui_spacer(ctx, rui_pct(t * 1.3f - 0.3f > 0 ? t * 1.3f - 0.3f : 0), rui_fixed(1));
        f.w = rui_pct(0.3f);
        ctx->animating = true;
    }
    rui_box_begin(ctx, 0, &f);
    rui_box_end(ctx);
    rui_box_end(ctx);
}

/* ---- scroll regions ------------------------------------------------------------------------------------------- */
static void scroll_hot(rui_ctx *ctx, rui_id id) {
    rui_state *st = rui__state(ctx, id);
    if (!st) return;
    bool inside = ctx->mouse_in && ctx->mouse_x >= st->rect.x && ctx->mouse_x < st->rect.x + st->rect.w &&
                  ctx->mouse_y >= st->rect.y && ctx->mouse_y < st->rect.y + st->rect.h;
    bool near_bar = inside && ctx->mouse_x >= st->rect.x + st->rect.w - 12;
    st->hot = rui__anim(ctx, st->hot, near_bar || ctx->scroll_drag == id ? 1.0f : 0.0f);
}

void rui_scroll_begin(rui_ctx *ctx, const char *id_label, rui_size w, rui_size h) {
    rui_id id = rui__label_id(ctx, id_label, NULL, NULL);
    scroll_hot(ctx, id);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.w = w; b.h = h; b.flags = RUI_BOX_SCROLL;
    rui_box_begin(ctx, id, &b);
    rui_node *n = open_node(ctx);
    if (n) { n->role = RUI_ROLE_SCROLL; n->label = ""; }
}

void rui_scroll_end(rui_ctx *ctx) { rui_box_end(ctx); }

/* ---- virtualized list ----------------------------------------------------------------------------------------- */
void rui_list_scroll_to(rui_ctx *ctx, const char *id_label, int index) {
    rui_state *st = rui__state(ctx, rui__label_id(ctx, id_label, NULL, NULL));
    if (st) { st->scroll_to = index; ctx->again = true; }
}

void rui_list_begin(rui_ctx *ctx, const char *id_label, const rui_list_opts *opts, int *first, int *last) {
    rui_id id = rui__label_id(ctx, id_label, NULL, NULL);
    rui_state *st = rui__state(ctx, id);
    int count = opts && opts->count > 0 ? opts->count : 0;
    const rui_style *rs = opts && opts->row_style ? opts->row_style : rui_get_style(ctx, RUI_STYLE_LIST_ROW);
    float rh = opts && opts->row_height > 0 ? opts->row_height : (rs->height > 0 ? rs->height : ctx->theme.row_height);
    int *sel = opts ? opts->selected : NULL;

    if (st && ctx->focused == id && sel && count > 0) {
        int page = st->view_h > rh ? (int)(st->view_h / rh) - 1 : 1;
        int s0 = *sel, s = s0;
        if (rui__key_pressed(ctx, RUI_KEY_DOWN, NULL)) s = s < 0 ? 0 : s + 1;
        if (rui__key_pressed(ctx, RUI_KEY_UP, NULL)) s = s < 0 ? 0 : s - 1;
        if (rui__key_pressed(ctx, RUI_KEY_PAGE_DOWN, NULL)) s = (s < 0 ? 0 : s) + RUI_MAX(page, 1);
        if (rui__key_pressed(ctx, RUI_KEY_PAGE_UP, NULL)) s = (s < 0 ? 0 : s) - RUI_MAX(page, 1);
        if (rui__key_pressed(ctx, RUI_KEY_HOME, NULL)) s = 0;
        if (rui__key_pressed(ctx, RUI_KEY_END, NULL)) s = count - 1;
        s = RUI_CLAMP(s, 0, count - 1);
        if (s != s0) { *sel = s; st->scroll_to = s; ctx->focus_visible = true; }
    }
    if (st && st->scroll_to >= 0 && st->view_h > 0) {
        float top = (float)st->scroll_to * rh, bottom = top + rh;
        if (top < st->scroll_target) st->scroll_target = top;
        else if (bottom > st->scroll_target + st->view_h) st->scroll_target = bottom - st->view_h;
        if (ctx->theme.motion_ms <= 0 || fabsf(st->scroll_target - st->scroll) > st->view_h) st->scroll = st->scroll_target;
        st->scroll_to = -1;
    }
    scroll_hot(ctx, id);

    rui_box b;
    memset(&b, 0, sizeof b);
    b.w = opts && opts->w.kind ? opts->w : rui_grow(1);
    b.h = opts && opts->h.kind ? opts->h : rui_grow(1);
    b.flags = RUI_BOX_SCROLL | RUI_BOX_FOCUSABLE;
    rui_box_begin(ctx, id, &b); /* applies wheel/drag scrolling to st->scroll */
    rui_node *n = open_node(ctx);
    if (n) { n->role = RUI_ROLE_LIST; n->label = ""; n->focus_ring = false; }

    float view = st && st->view_h > 0 ? st->view_h
               : (opts && opts->h.kind == RUI_SIZE_FIXED ? opts->h.value : ctx->height);
    float scroll = n ? n->scroll : 0;
    int f = (int)(scroll / rh);
    int l = (int)ceilf((scroll + view) / rh) + 1;
    f = RUI_CLAMP(f, 0, count);
    l = RUI_CLAMP(l, f, count);
    rui_spacer(ctx, rui_grow(1), rui_fixed((float)f * rh));
    rui_push_id(ctx, id);
    if (ctx->list_depth < 4) {
        ctx->lists[ctx->list_depth].id = id; ctx->lists[ctx->list_depth].row_h = rh;
        ctx->lists[ctx->list_depth].selected = sel; ctx->lists[ctx->list_depth].count = count;
        ctx->lists[ctx->list_depth].first = f; ctx->lists[ctx->list_depth].last = l;
        ctx->lists[ctx->list_depth].row_style = opts ? opts->row_style : NULL;
    }
    ctx->list_depth++;
    if (first) *first = f;
    if (last) *last = l;
}

rui_interaction rui_list_row_begin(rui_ctx *ctx, int index) {
    rui_interaction in;
    memset(&in, 0, sizeof in);
    if (ctx->list_depth <= 0 || ctx->list_depth > 4) { rui_box_begin(ctx, 0, NULL); return in; } /* keeps row_end balanced */
    rui_list_frame *L = &ctx->lists[ctx->list_depth - 1];
    rui_id id = rui_id_int(ctx, index);
    rui_state *st = rui__state(ctx, id);
    in = rui_interact(ctx, id);
    if (in.clicked || in.pressed) {
        if (L->selected) *L->selected = index;
        ctx->focused = L->id;
        ctx->focus_visible = false;
    }
    bool selected = L->selected && *L->selected == index;
    const rui_style *ss = L->row_style ? L->row_style : rui_get_style(ctx, RUI_STYLE_LIST_ROW);
    float hot = 0;
    if (st) { st->hot = rui__anim(ctx, st->hot, in.hovered ? 1.0f : 0.0f); hot = st->hot; }
    rui_colors col = rui__style_colors(ss, selected ? 0 : hot, 0, selected, false);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.w = rui_grow(1); b.h = rui_fixed(L->row_h);
    b.align_cross = RUI_ALIGN_CENTER; b.gap = ss->gap;
    b.pad_l = b.pad_r = ss->pad_x;
    b.bg = col.bg; b.radius = ss->radius;
    if (selected && ctx->focused == L->id && ctx->focus_visible && ss->border_w > 0) { b.border = col.border; b.border_w = ss->border_w; }
    b.flags = RUI_BOX_HIT;
    rui_box_begin(ctx, id, &b);
    rui_node *n = open_node(ctx);
    if (n) { n->role = RUI_ROLE_ROW; n->label = ""; n->checked = selected; }
    return in;
}

void rui_list_row_end(rui_ctx *ctx) { rui_box_end(ctx); }

void rui_list_end(rui_ctx *ctx) {
    if (ctx->list_depth <= 0) return;
    ctx->list_depth--;
    if (ctx->list_depth < 4) {
        rui_list_frame *L = &ctx->lists[ctx->list_depth];
        rui_spacer(ctx, rui_grow(1), rui_fixed((float)(L->count - L->last) * L->row_h));
    }
    rui_pop_id(ctx);
    rui_box_end(ctx);
}

/* ---- popups and menus ----------------------------------------------------------------------------------------- */
/* Popups are window-level: their names resolve at the root scope, so a popup opened inside a list row or another
 * popup's body is the same popup that rui_popup_begin names elsewhere. */
static rui_id popup_id(const char *label) {
    if (!label) label = "";
    return rui__hash(label, strlen(label), 0x9e3779b9u ^ 0x50505050u);
}

static int popup_index(rui_ctx *ctx, rui_id id) {
    for (int i = 0; i < ctx->popup_n; i++) if (ctx->popups[i].id == id) return i;
    return -1;
}

void rui_popup_open(rui_ctx *ctx, const char *id_label, rui_rect anchor) {
    rui_id id = popup_id(id_label);
    int at = popup_index(ctx, id);
    if (at >= 0) { ctx->popups[at].anchor = anchor; return; }
    int depth = RUI_MIN(ctx->popup_layer, ctx->popup_n); /* opening from inside popup k keeps popups 1..k */
    if (depth >= RUI_POPUP_STACK) return;
    ctx->popup_n = depth + 1;
    ctx->popups[depth].id = id;
    ctx->popups[depth].anchor = anchor;
    ctx->popups[depth].opened_frame = ctx->frame;
    ctx->again = true;
}

void rui_popup_open_at_widget(rui_ctx *ctx, const char *id_label, rui_id widget) {
    rui_rect r = { ctx->mouse_x, ctx->mouse_y, 0, 0 };
    rui_get_rect(ctx, widget, &r);
    rui_popup_open(ctx, id_label, r);
}

bool rui_popup_is_open(rui_ctx *ctx, const char *id_label) {
    return popup_index(ctx, popup_id(id_label)) >= 0;
}

bool rui_popup_begin(rui_ctx *ctx, const char *id_label, rui_size w) {
    rui_id id = popup_id(id_label);
    int at = popup_index(ctx, id);
    if (at < 0) return false;
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_COL;
    b.w = w.kind ? w : rui_fit();
    b.h = rui_fit();
    const rui_style *ps = rui_get_style(ctx, RUI_STYLE_POPUP);
    b.pad_t = b.pad_b = ps->pad_y; b.pad_l = b.pad_r = ps->pad_x;
    b.gap = ps->gap;
    b.bg = ps->normal.bg;
    b.border = ps->normal.border; b.border_w = ps->border_w;
    b.radius = ps->radius;
    b.flags = RUI_BOX_FLOATING | RUI_BOX_CLIP;
    b.shadow = ps->shadow; b.shadow_blur = ps->shadow_blur; b.shadow_y = ps->shadow_y;
    rui_box_begin(ctx, id, &b);
    rui_node *n = open_node(ctx);
    if (n && n->id == id) {
        n->placement = 1;
        n->anchor = ctx->popups[at].anchor;
        n->float_layer = (uint8_t)(at + 1);
        n->role = RUI_ROLE_MENU; n->label = "";
    }
    if (ctx->popup_save_n < RUI_POPUP_STACK) ctx->popup_save[ctx->popup_save_n] = ctx->popup_layer;
    ctx->popup_save_n++;
    ctx->popup_layer = at + 1;
    rui_push_id(ctx, id);
    return true;
}

void rui_popup_end(rui_ctx *ctx) {
    rui_pop_id(ctx);
    rui_box_end(ctx);
    if (ctx->popup_save_n > 0) ctx->popup_save_n--;
    ctx->popup_layer = ctx->popup_save_n < RUI_POPUP_STACK ? ctx->popup_save[ctx->popup_save_n] : 0; /* the enclosing popup, if any */
}

void rui_popup_close(rui_ctx *ctx) {
    if (ctx->popup_layer > 0) ctx->popup_n = RUI_MIN(ctx->popup_n, ctx->popup_layer - 1);
    else if (ctx->popup_n > 0) ctx->popup_n--;
    ctx->again = true;
}

static bool menu_row(rui_ctx *ctx, const char *label, const char *shortcut, bool *check) {
    const char *disp; size_t dlen;
    rui_id id = rui__label_id(ctx, label, &disp, &dlen);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in = rui_interact(ctx, id);
    float hot = 0;
    bool lit = in.hovered || (in.focused && ctx->focus_visible);
    if (st) { st->hot = rui__anim(ctx, st->hot, lit ? 1.0f : 0.0f); hot = st->hot; }
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_MENU_ITEM);
    rui_colors col = rui__style_colors(ss, hot, 0, false, false);
    float isz = ss->icon_size > 0 ? ss->icon_size : 14;
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.w = rui_grow(1); b.h = rui_fixed(ss->height > 0 ? ss->height : ctx->theme.row_height - 4);
    b.align_cross = RUI_ALIGN_CENTER; b.gap = ss->gap; b.pad_l = ss->pad_x; b.pad_r = ss->pad_x + 2; b.radius = ss->radius;
    b.bg = col.bg;
    b.flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE;
    rui_box_begin(ctx, id, &b);
    rui_node *n = open_node(ctx);
    const char *lab = display_copy(ctx, disp, dlen);
    if (n) { n->role = RUI_ROLE_MENU_ITEM; n->label = lab; n->focus_ring = false; n->checked = check && *check; }
    if (check) {
        rui_box slot;
        memset(&slot, 0, sizeof slot);
        slot.w = rui_fixed(isz); slot.h = rui_fixed(isz); slot.align_main = slot.align_cross = RUI_ALIGN_CENTER;
        rui_box_begin(ctx, 0, &slot);
        if (*check) rui_icon(ctx, RUI_ICON_CHECK, isz, col.fg);
        rui_box_end(ctx);
    }
    text_st(ctx, lab, ss, col.fg, rui_grow(1), RUI_TEXT_ELIDE, RUI_ALIGN_START);
    if (shortcut && *shortcut) {
        rui_style sc = *ss;
        sc.font_size = ctx->theme.small_size;
        text_st(ctx, shortcut, &sc, ss->accent.fg.a ? ss->accent.fg : ctx->theme.color[RUI_C_TEXT_FAINT], rui_fit(), RUI_TEXT_CLIP, RUI_ALIGN_END);
    }
    rui_box_end(ctx);
    if (in.activated) {
        if (check) *check = !*check;
        ctx->popup_n = 0; /* choosing an item dismisses the whole menu chain */
        ctx->again = true;
        return true;
    }
    return false;
}

bool rui_menu_item(rui_ctx *ctx, const char *label, const char *shortcut) { return menu_row(ctx, label, shortcut, NULL); }
bool rui_menu_check(rui_ctx *ctx, const char *label, bool *value) { return value ? menu_row(ctx, label, NULL, value) : false; }

/* ---- placement ------------------------------------------------------------------------------------------------ */
rui_rect rui_place_near(rui_rect a, float w, float h, rui_rect work, float m) {
    rui_rect r = { 0, 0, w, h };
    float acx = a.x + a.w * 0.5f, acy = a.y + a.h * 0.5f;
    float wcx = work.x + work.w * 0.5f, wcy = work.y + work.h * 0.5f;
    bool vertical_bar = a.h > a.w * 2.0f && (a.x < work.x + work.w * 0.2f || a.x > work.x + work.w * 0.8f);
    if (vertical_bar) { /* taskbar on the left or right: open beside it */
        r.x = acx < wcx ? a.x + a.w + m : a.x - w - m;
        r.y = acy - h * 0.5f;
    } else {
        r.x = acx - w * 0.5f;
        r.y = acy > wcy ? a.y - h - m : a.y + a.h + m;
    }
    r.x = RUI_CLAMP(r.x, work.x + m, RUI_MAX(work.x + m, work.x + work.w - w - m));
    r.y = RUI_CLAMP(r.y, work.y + m, RUI_MAX(work.y + m, work.y + work.h - h - m));
    return r;
}

/* ---- custom painting and images ------------------------------------------------------------------------------- */
void rui_custom(rui_ctx *ctx, rui_size w, rui_size h, rui_paint_fn paint, void *user) {
    rui_node *n = rui__node_push(ctx, RUI_NODE_CUSTOM, 0);
    if (!n) return;
    n->sw = w; n->sh = h;
    n->paint = paint; n->paint_user = user;
}

void rui_image(rui_ctx *ctx, uint64_t texture, int tex_w, int tex_h, rui_size w, rui_size h) {
    rui_node *n = rui__node_push(ctx, RUI_NODE_IMAGE, 0);
    if (!n) return;
    n->sw = w.kind ? w : rui_fixed((float)tex_w);
    n->sh = h.kind ? h : rui_fixed((float)tex_h);
    n->texture = texture; n->tex_w = tex_w; n->tex_h = tex_h;
    n->color = (rui_color){ 255, 255, 255, 255 };
}
