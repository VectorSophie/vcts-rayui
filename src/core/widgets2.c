/* Links, tooltips, disclosure, selectable text and tables: the components the A3V dashboard needs beyond Phase I. */
#include "internal.h"

static rui_node *parent_node(rui_ctx *ctx) { return rui__current_parent(ctx); }

static void text_st(rui_ctx *ctx, const char *str, const rui_style *st, rui_color color, rui_size w, int overflow) {
    rui_text_style ts;
    memset(&ts, 0, sizeof ts);
    ts.role = (rui_font_role)st->font_role; ts.font = st->font; ts.size = st->font_size; ts.tracking = st->tracking;
    ts.color = color; ts.w = w; ts.overflow = (uint8_t)overflow;
    rui_text(ctx, str, &ts);
}

/* ---- link ----------------------------------------------------------------------------------------------------- */
bool rui_link(rui_ctx *ctx, const char *label) {
    const char *disp; size_t dlen;
    rui_id id = rui__label_id(ctx, label, &disp, &dlen);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in = rui_interact(ctx, id);
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_LINK);
    float hot = 0;
    if (st) { st->hot = rui__anim(ctx, st->hot, in.hovered || in.focused ? 1.0f : 0.0f); hot = st->hot; }
    rui_colors col = rui__style_colors(ss, hot, 0, false, false);
    if (in.hovered) ctx->cursor = RUI_CURSOR_POINTER;
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_COL; b.flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE; b.radius = 2;
    rui_box_begin(ctx, id, &b);
    rui_node *n = parent_node(ctx);
    char *lab = rui__arena_strdup(&ctx->arena[ctx->cur], disp, dlen);
    if (n && n->id == id) { n->role = RUI_ROLE_BUTTON; n->label = lab ? lab : ""; }
    text_st(ctx, lab ? lab : "", ss, col.fg, rui_fit(), RUI_TEXT_ELIDE);
    if (ss->border_w > 0) { /* underline, visible when hovered */
        rui_box u;
        memset(&u, 0, sizeof u);
        u.w = rui_grow(1); u.h = rui_fixed(ss->border_w); u.bg = col.border;
        rui_box_begin(ctx, 0, &u);
        rui_box_end(ctx);
    }
    rui_box_end(ctx);
    return in.activated;
}

/* ---- tooltip -------------------------------------------------------------------------------------------------- */
void rui_tooltip_ex(rui_ctx *ctx, const char *text, float delay) {
    rui_id item = ctx->last_item;
    if (!item || !text || !*text || ctx->hovered != item || ctx->active) return;
    if (delay <= 0) delay = 0.5f;
    double waited = ctx->time - ctx->hover_since;
    if (waited < delay) { rui_request_wake(ctx, delay - waited + 0.001); return; }
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_TOOLTIP);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_COL; b.w = rui_fit(); b.h = rui_fit();
    b.w.max = 360;
    b.pad_l = b.pad_r = ss->pad_x; b.pad_t = b.pad_b = ss->pad_y;
    b.bg = ss->normal.bg; b.border = ss->normal.border; b.border_w = ss->border_w; b.radius = ss->radius;
    b.shadow = ss->shadow; b.shadow_blur = ss->shadow_blur; b.shadow_y = ss->shadow_y;
    b.flags = RUI_BOX_FLOATING;
    b.anchor_x = ctx->mouse_x + 10; b.anchor_y = ctx->mouse_y + 18;
    rui_box_begin(ctx, 0, &b);
    rui_node *n = parent_node(ctx);
    if (n) n->float_layer = RUI_POPUP_STACK + 2; /* above every popup */
    rui_style ts = *ss;
    if (ts.font_size <= 0) ts.font_size = ctx->theme.small_size;
    text_st(ctx, text, &ts, ss->normal.fg, rui_fit(), RUI_TEXT_WRAP);
    rui_box_end(ctx);
}

void rui_tooltip(rui_ctx *ctx, const char *text) { rui_tooltip_ex(ctx, text, 0); }

/* ---- disclosure ----------------------------------------------------------------------------------------------- */
bool rui_details_begin(rui_ctx *ctx, const char *label, bool *open) {
    const char *disp; size_t dlen;
    rui_id id = rui__label_id(ctx, label, &disp, &dlen);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in = rui_interact(ctx, id);
    if (in.activated && open) *open = !*open;
    bool is_open = open && *open;
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_DETAILS);
    float hot = 0;
    if (st) { st->hot = rui__anim(ctx, st->hot, in.hovered ? 1.0f : 0.0f); hot = st->hot; }
    rui_colors col = rui__style_colors(ss, hot, 0, is_open, false);
    rui_box outer;
    memset(&outer, 0, sizeof outer);
    outer.dir = RUI_COL; outer.w = rui_grow(1); outer.bg = col.bg; outer.border = col.border; outer.border_w = ss->border_w;
    outer.radius = ss->radius; outer.pad_b = is_open ? ss->pad_y : 0;
    rui_box_begin(ctx, 0, &outer);
    rui_box sum;
    memset(&sum, 0, sizeof sum);
    sum.dir = RUI_ROW; sum.w = rui_grow(1); sum.gap = ss->gap; sum.align_cross = RUI_ALIGN_CENTER;
    sum.pad_l = sum.pad_r = ss->pad_x; sum.pad_t = sum.pad_b = ss->pad_y; sum.radius = ss->radius;
    sum.flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE;
    rui_box_begin(ctx, id, &sum);
    rui_node *n = parent_node(ctx);
    char *lab = rui__arena_strdup(&ctx->arena[ctx->cur], disp, dlen);
    if (n && n->id == id) { n->role = RUI_ROLE_TOGGLE; n->label = lab ? lab : ""; n->checked = is_open; }
    rui_icon(ctx, is_open ? RUI_ICON_CHEVRON_DOWN : RUI_ICON_CHEVRON_RIGHT, ss->icon_size > 0 ? ss->icon_size : 12, col.fg);
    text_st(ctx, lab ? lab : "", ss, col.fg, rui_grow(1), RUI_TEXT_ELIDE);
    rui_box_end(ctx);
    if (!is_open) { rui_box_end(ctx); return false; }
    rui_box content;
    memset(&content, 0, sizeof content);
    content.dir = RUI_COL; content.w = rui_grow(1); content.gap = ss->gap;
    content.pad_l = content.pad_r = ss->pad_x;
    rui_box_begin(ctx, 0, &content);
    return true;
}

void rui_details_end(rui_ctx *ctx) { rui_box_end(ctx); rui_box_end(ctx); }

/* ---- selectable text ------------------------------------------------------------------------------------------ */
static size_t next_cp(const char *s, size_t len, size_t i) {
    if (i >= len) return len;
    i++;
    while (i < len && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
    return i;
}

/* byte offset under (x, y) inside text laid out at rect r with the node's wrapping */
static size_t text_hit(rui_ctx *ctx, const char *s, size_t len, int font, float size, float track, float lh, bool wrap, rui_rect r,
                       float x, float y) {
    size_t at = 0, end = len, next = len;
    if (wrap) {
        int line = (int)((y - r.y) / lh);
        if (line < 0) return 0;
        for (int l = 0; at < len; l++) {
            end = rui__wrap_line(ctx, font, size, track, s, len, at, RUI_MAX(r.w, size), &next);
            if (l == line) break;
            if (next <= at) break;
            at = next;
            if (at >= len) return len;
        }
    }
    float dx = x - r.x;
    size_t k = at + rui__fit_bytes(ctx, font, size, track, s + at, end - at, RUI_MAX(0.0f, dx));
    if (k < end) { /* nearer to the next boundary? */
        float a = rui__measure(ctx, font, size, track, s + at, k - at), b = rui__measure(ctx, font, size, track, s + at, next_cp(s, len, k) - at);
        if (dx - a > b - dx) k = next_cp(s, len, k);
    }
    return k;
}

static bool word_byte(unsigned char c) { return c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' || c == '.'; }

void rui_text_selectable(rui_ctx *ctx, const char *id_label, const char *utf8, const rui_text_style *style) {
    if (!utf8) utf8 = "";
    rui_id id = rui__label_id(ctx, id_label, NULL, NULL);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in = rui_interact(ctx, id);
    size_t len = strlen(utf8);
    rui_text_style ts;
    if (style) ts = *style; else memset(&ts, 0, sizeof ts);
    float size = ts.size > 0 ? ts.size : ctx->theme.text_size;
    float lh = size * (ts.line_height > 0 ? ts.line_height : ctx->theme.line_height);
    int font = rui__font_index(ctx, ts.font, ts.role);
    bool wrap = ts.overflow == RUI_TEXT_WRAP;
    int32_t a = st ? st->sel_anchor : 0, c = st ? st->caret : 0;
    if (a < 0 || (size_t)a > len) a = 0;
    if (c < 0 || (size_t)c > len) c = 0;
    if (st && font >= 0 && (in.pressed || in.held) && st->rect.w > 0) {
        size_t k = text_hit(ctx, utf8, len, font, size, ts.tracking, lh, wrap, st->rect, ctx->mouse_x, ctx->mouse_y);
        c = (int32_t)k;
        if (in.pressed) a = c;
        if (in.double_clicked) { /* select the word under the pointer */
            size_t lo = k, hi = k;
            while (lo > 0 && word_byte((unsigned char)utf8[lo - 1])) lo--;
            while (hi < len && word_byte((unsigned char)utf8[hi])) hi++;
            a = (int32_t)lo; c = (int32_t)hi;
        }
    }
    if (in.hovered || in.held) ctx->cursor = RUI_CURSOR_TEXT;
    if (ctx->focused == id) {
        int mods = 0;
        if (rui__key_pressed(ctx, RUI_KEY_A, &mods) && (mods & (RUI_MOD_CTRL | RUI_MOD_SUPER))) { a = 0; c = (int32_t)len; }
        if (rui__key_pressed(ctx, RUI_KEY_C, &mods) && (mods & (RUI_MOD_CTRL | RUI_MOD_SUPER)) && a != c && ctx->clip_set) {
            size_t lo = (size_t)RUI_MIN(a, c), hi = (size_t)RUI_MAX(a, c);
            char *tmp = rui__arena_alloc(&ctx->arena[ctx->cur], hi - lo + 1);
            if (tmp) { memcpy(tmp, utf8 + lo, hi - lo); tmp[hi - lo] = 0; ctx->clip_set(ctx->clip_user, tmp); }
        }
    } else if (!in.held && a != c && ctx->focused && ctx->focused != id) {
        a = c; /* focus moved elsewhere: drop the selection */
    }
    if (st) { st->sel_anchor = a; st->caret = c; }
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_COL; b.w = ts.w.kind ? ts.w : (wrap ? rui_grow(1) : rui_fit());
    b.flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE;
    rui_box_begin(ctx, id, &b);
    rui_node *box = parent_node(ctx);
    if (box && box->id == id) box->focus_ring = false;
    ts.w = rui_grow(1);
    uint32_t before = ctx->node_count;
    rui_text(ctx, utf8, &ts);
    if (ctx->node_count > before) {
        rui_node *tn = &ctx->nodes[ctx->node_count - 1];
        if (tn->kind == RUI_NODE_TEXT && tn->text_len == len) { tn->sel_a = a; tn->sel_b = c; tn->caret = -1; }
    }
    rui_box_end(ctx);
}

/* ---- tables --------------------------------------------------------------------------------------------------- */
static int table_slot(rui_ctx *ctx, rui_id id) {
    for (int i = 0; i < ctx->table_store_n; i++) if (ctx->table_store[i].id == id) return i;
    int at = ctx->table_store_n < 16 ? ctx->table_store_n++ : (int)(id % 16); /* full: reuse a slot */
    memset(&ctx->table_store[at], 0, sizeof ctx->table_store[at]);
    ctx->table_store[at].id = id;
    return at;
}

bool rui_table_begin(rui_ctx *ctx, const char *id_label, const rui_table_opts *opts, int *first, int *last) {
    if (!opts || !opts->cols || opts->ncols <= 0 || ctx->in_table) return false;
    rui_id id = rui__label_id(ctx, id_label, NULL, NULL);
    int nc = RUI_MIN(opts->ncols, 16);
    int slot = table_slot(ctx, id);
    const rui_style *hs = opts->header_style ? opts->header_style : rui_get_style(ctx, RUI_STYLE_TABLE_HEADER);
    rui_push_id(ctx, id);

    /* column sizes: dragged columns are fixed at their stored width, the rest as declared */
    for (int c = 0; c < nc; c++) {
        rui_size w = opts->cols[c].w;
        if (w.kind == RUI_SIZE_FIT || w.kind == 0) w = rui_grow(1);
        if (ctx->table_store[slot].fixed_mask & (1u << c)) w = rui_fixed(ctx->table_store[slot].w[c]);
        if (opts->cols[c].min_w > 0) w.min = opts->cols[c].min_w;
        ctx->table.colw[c] = w;
    }
    rui_box outer;
    memset(&outer, 0, sizeof outer);
    outer.dir = RUI_COL; outer.w = opts->w.kind ? opts->w : rui_grow(1); outer.h = opts->h.kind ? opts->h : rui_fit();
    rui_box_begin(ctx, 0, &outer);

    if (!opts->no_header) {
        rui_box hr;
        memset(&hr, 0, sizeof hr);
        hr.dir = RUI_ROW; hr.w = rui_grow(1); hr.h = rui_fixed(hs->height > 0 ? hs->height : 34);
        hr.align_cross = RUI_ALIGN_CENTER; hr.bg = hs->normal.bg;
        hr.border = hs->normal.border; hr.border_w = hs->border_w; hr.border_sides = RUI_SIDE_BOTTOM;
        rui_box_begin(ctx, 0, &hr);
        for (int c = 0; c < nc; c++) {
            const rui_column *col = &opts->cols[c];
            rui_id cid = rui_id_int(ctx, 1000 + c);
            rui_interaction ci;
            memset(&ci, 0, sizeof ci);
            if (col->sortable) ci = rui_interact(ctx, cid);
            bool sorted = opts->sort_col && *opts->sort_col == c;
            if (ci.activated && opts->sort_col) {
                if (sorted && opts->sort_desc) *opts->sort_desc = !*opts->sort_desc;
                else { *opts->sort_col = c; if (opts->sort_desc) *opts->sort_desc = false; }
                sorted = true;
            }
            rui_colors cc = rui__style_colors(hs, ci.hovered ? 1.0f : 0.0f, 0, sorted, false);
            rui_box cell;
            memset(&cell, 0, sizeof cell);
            cell.dir = RUI_ROW; cell.w = ctx->table.colw[c]; cell.h = rui_grow(1); cell.align_cross = RUI_ALIGN_CENTER;
            cell.align_main = col->align; cell.gap = 4; cell.pad_l = hs->pad_x; cell.pad_r = col->resizable ? 4 : hs->pad_x;
            cell.flags = col->sortable ? RUI_BOX_HIT : 0;
            rui_box_begin(ctx, cid, &cell);
            rui_node *hn = parent_node(ctx);
            if (hn) {
                /* the semantics outlive the caller's string: copy it into the frame arena, as other labels are */
                const char *t = col->title ? col->title : "";
                const char *copy = rui__arena_strdup(&ctx->arena[ctx->cur], t, strlen(t));
                hn->role = RUI_ROLE_TEXT;
                hn->label = copy ? copy : "";
            }
            text_st(ctx, col->title ? col->title : "", hs, cc.fg, rui_fit(), RUI_TEXT_ELIDE);
            if (col->tooltip) rui_tooltip(ctx, col->tooltip);
            if (sorted) rui_icon(ctx, opts->sort_desc && *opts->sort_desc ? RUI_ICON_CHEVRON_DOWN : RUI_ICON_CHEVRON_RIGHT, 10, cc.fg);
            if (col->resizable) {
                rui_spacer(ctx, rui_grow(1), rui_fixed(1));
                rui_id gid = rui_id_int(ctx, 2000 + c);
                rui_interaction gi = rui_interact(ctx, gid);
                float dx = 0;
                if (rui_drag_delta(ctx, gid, &dx, NULL)) {
                    rui_rect cr;
                    if (!(ctx->table_store[slot].fixed_mask & (1u << c)) && rui_get_rect(ctx, cid, &cr)) ctx->table_store[slot].w[c] = cr.w;
                    ctx->table_store[slot].fixed_mask |= (uint16_t)(1u << c);
                    ctx->table_store[slot].w[c] = RUI_MAX(col->min_w > 0 ? col->min_w : 24.0f, ctx->table_store[slot].w[c] + dx);
                    ctx->again = true;
                }
                if (gi.hovered || gi.held) ctx->cursor = RUI_CURSOR_RESIZE_H;
                rui_box grip;
                memset(&grip, 0, sizeof grip);
                grip.w = rui_fixed(6); grip.h = rui_grow(1); grip.flags = RUI_BOX_HIT;
                grip.bg = gi.hovered || gi.held ? hs->hover.border : (rui_color){ 0, 0, 0, 0 };
                rui_box_begin(ctx, gid, &grip);
                rui_box_end(ctx);
            }
            rui_box_end(ctx);
        }
        rui_box_end(ctx);
    }

    /* body: virtualized list when rows have a fixed height, else a plain column */
    ctx->table.id = id;
    ctx->table.ncols = nc;
    ctx->table.cols = opts->cols;
    ctx->table.count = opts->count;
    ctx->table.row_h = opts->row_height;
    ctx->table.selected = opts->selected;
    ctx->table.row_style = opts->row_style ? opts->row_style : rui_get_style(ctx, RUI_STYLE_TABLE_ROW);
    ctx->table.col = -1;
    ctx->table.open_cell = false;
    ctx->in_table = true;
    int f = 0, l = opts->count;
    if (opts->row_height > 0) {
        rui_list_opts lo;
        memset(&lo, 0, sizeof lo);
        lo.count = opts->count; lo.row_height = opts->row_height; lo.selected = opts->selected; lo.row_style = ctx->table.row_style;
        lo.h = opts->h.kind ? rui_grow(1) : rui_fixed(RUI_MIN((float)opts->count * opts->row_height, 100000.0f));
        rui_list_begin(ctx, "body", &lo, &f, &l);
    } else {
        rui_box body;
        memset(&body, 0, sizeof body);
        body.dir = RUI_COL; body.w = rui_grow(1);
        if (opts->h.kind) { body.h = rui_grow(1); body.flags = RUI_BOX_SCROLL; }
        rui_box_begin(ctx, rui_id_str(ctx, "body"), &body);
    }
    ctx->table.first = f; ctx->table.last = l;
    if (first) *first = f;
    if (last) *last = l;
    return true;
}

static void close_cell(rui_ctx *ctx) {
    if (ctx->table.open_cell) { rui_box_end(ctx); ctx->table.open_cell = false; }
}

rui_interaction rui_table_row_begin(rui_ctx *ctx, int index) {
    rui_interaction in;
    memset(&in, 0, sizeof in);
    if (!ctx->in_table) return in;
    const rui_style *rs = ctx->table.row_style;
    if (ctx->table.row_h > 0) {
        in = rui_list_row_begin(ctx, index);
        rui_node *n = parent_node(ctx);
        if (n) { n->pad[1] = n->pad[3] = 0; n->gap = 0; n->border = rs->normal.border; n->border_w = rs->border_w; n->border_sides = RUI_SIDE_BOTTOM; }
    } else {
        rui_id rid = rui_id_int(ctx, index);
        rui_state *st = rui__state(ctx, rid);
        in = rui_interact(ctx, rid);
        if ((in.clicked || in.pressed) && ctx->table.selected) *ctx->table.selected = index;
        bool sel = ctx->table.selected && *ctx->table.selected == index;
        float hot = 0;
        if (st) { st->hot = rui__anim(ctx, st->hot, in.hovered ? 1.0f : 0.0f); hot = st->hot; }
        rui_colors col = rui__style_colors(rs, sel ? 0 : hot, 0, sel, false);
        rui_box b;
        memset(&b, 0, sizeof b);
        b.dir = RUI_ROW; b.w = rui_grow(1); b.align_cross = RUI_ALIGN_CENTER;
        b.bg = col.bg; b.border = col.border; b.border_w = rs->border_w; b.border_sides = RUI_SIDE_BOTTOM;
        b.flags = RUI_BOX_HIT;
        rui_box_begin(ctx, rid, &b);
        rui_node *n = parent_node(ctx);
        if (n) { n->role = RUI_ROLE_ROW; n->label = ""; n->checked = sel; }
    }
    ctx->table.col = -1;
    return in;
}

void rui_table_cell(rui_ctx *ctx) {
    if (!ctx->in_table) return;
    close_cell(ctx);
    int c = ++ctx->table.col;
    if (c >= ctx->table.ncols) c = ctx->table.ncols - 1; /* extra cells share the last column */
    const rui_style *rs = ctx->table.row_style;
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.w = ctx->table.colw[c]; b.gap = 6; b.align_cross = RUI_ALIGN_CENTER;
    b.align_main = ctx->table.cols[c].align;
    b.pad_l = b.pad_r = rs->pad_x; b.pad_t = b.pad_b = rs->pad_y;
    b.flags = RUI_BOX_CLIP;
    rui_box_begin(ctx, 0, &b);
    ctx->table.open_cell = true;
}

void rui_table_row_end(rui_ctx *ctx) {
    if (!ctx->in_table) return;
    close_cell(ctx);
    if (ctx->table.row_h > 0) rui_list_row_end(ctx); else rui_box_end(ctx);
}

void rui_table_end(rui_ctx *ctx) {
    if (!ctx->in_table) return;
    close_cell(ctx);
    if (ctx->table.row_h > 0) rui_list_end(ctx); else rui_box_end(ctx);
    rui_box_end(ctx); /* outer */
    rui_pop_id(ctx);
    ctx->in_table = false;
}
