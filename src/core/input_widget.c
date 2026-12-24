/* Single-line text input over a caller-owned UTF-8 buffer. The caret does not blink: a blinking caret would need a
 * timer wakeup twice a second for as long as a field has focus. */
#include "internal.h"

static size_t prev_cp(const char *s, size_t i) {
    if (i == 0) return 0;
    i--;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

static size_t next_cp(const char *s, size_t len, size_t i) {
    if (i >= len) return len;
    i++;
    while (i < len && ((unsigned char)s[i] & 0xC0) == 0x80) i++;
    return i;
}

static size_t snap(const char *s, size_t len, size_t i) { /* never leave the caret inside a sequence */
    if (i > len) i = len;
    while (i > 0 && i < len && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

static void erase(char *buf, size_t *len, size_t a, size_t b) {
    if (b <= a) return;
    memmove(buf + a, buf + b, *len - b + 1);
    *len -= b - a;
}

static size_t insert(char *buf, size_t *len, size_t cap, size_t at, const char *s, size_t n) {
    if (cap == 0 || *len + n + 1 > cap) {
        /* insert only whole codepoints that fit */
        size_t room = cap > *len + 1 ? cap - *len - 1 : 0, k = 0;
        while (k < n) { size_t nk = next_cp(s, n, k); if (nk > room) break; k = nk; }
        n = k;
    }
    if (!n) return at;
    memmove(buf + at + n, buf + at, *len - at + 1);
    memcpy(buf + at, s, n);
    *len += n;
    return at + n;
}

/* bullets for password fields: caret offsets map by codepoint index */
static size_t cp_count(const char *s, size_t n) { size_t c = 0; for (size_t i = 0; i < n; i = next_cp(s, n, i)) c++; return c; }

bool rui_text_input(rui_ctx *ctx, const char *id_label, char *buf, size_t cap, const rui_input_opts *opts) {
    rui_input_opts def;
    memset(&def, 0, sizeof def);
    if (!opts) opts = &def;
    if (!buf || cap == 0) return false;
    buf[cap - 1] = 0;
    rui_id id = rui__label_id(ctx, id_label, NULL, NULL);
    rui_state *st = rui__state(ctx, id);
    rui_interaction in = rui_interact(ctx, id);
    size_t len = strlen(buf);
    bool changed = false, focused = ctx->focused == id;
    const rui_style *ss = opts->style ? opts->style : rui_get_style(ctx, RUI_STYLE_INPUT);
    rui_font font = rui__font_index(ctx, ss->font, ss->font_role);
    float size = ss->font_size > 0 ? ss->font_size : ctx->theme.text_size, pad = ss->pad_x;
    int32_t caret = st ? st->caret : -1, anchor = st ? st->sel_anchor : -1;
    if (caret < 0 || (size_t)caret > len) caret = (int32_t)len;
    if (anchor < 0 || (size_t)anchor > len) anchor = caret;
    caret = (int32_t)snap(buf, len, (size_t)caret);
    anchor = (int32_t)snap(buf, len, (size_t)anchor);

    /* pointer: place the caret where the press landed, extend while dragging */
    if (st && (in.pressed || in.held) && font >= 0 && !opts->password) {
        float x = ctx->mouse_x - (st->rect.x + pad) + st->scroll_x;
        int32_t at = (int32_t)rui__fit_bytes(ctx, font, size, ss->tracking, buf, len, RUI_MAX(0.0f, x));
        if ((size_t)at < len) { /* nearer to the next boundary? */
            float a = rui__measure(ctx, font, size, ss->tracking, buf, (size_t)at);
            size_t nx = next_cp(buf, len, (size_t)at);
            float b = rui__measure(ctx, font, size, ss->tracking, buf, nx);
            if (x - a > b - x) at = (int32_t)nx;
        }
        caret = at;
        if (in.pressed) anchor = at;
        if (in.double_clicked) { anchor = 0; caret = (int32_t)len; }
    }

    if (focused) {
        int mods = 0;
        size_t lo = (size_t)RUI_MIN(caret, anchor), hi = (size_t)RUI_MAX(caret, anchor);
        for (int k = 0; k < ctx->key_n; k++) {
            rui_key key = ctx->keys[k].key;
            mods = ctx->keys[k].mods;
            bool shift = (mods & RUI_MOD_SHIFT) != 0, ctrl = (mods & (RUI_MOD_CTRL | RUI_MOD_SUPER)) != 0;
            size_t c = (size_t)caret;
            switch (key) {
            case RUI_KEY_LEFT: c = (!shift && lo != hi) ? lo : prev_cp(buf, c); break;
            case RUI_KEY_RIGHT: c = (!shift && lo != hi) ? hi : next_cp(buf, len, c); break;
            case RUI_KEY_HOME: c = 0; break;
            case RUI_KEY_END: c = len; break;
            case RUI_KEY_BACKSPACE:
                if (lo != hi) { erase(buf, &len, lo, hi); c = lo; }
                else if (c > 0) { size_t p = prev_cp(buf, c); erase(buf, &len, p, c); c = p; }
                shift = false; changed = true; break;
            case RUI_KEY_DELETE:
                if (lo != hi) { erase(buf, &len, lo, hi); c = lo; }
                else if (c < len) erase(buf, &len, c, next_cp(buf, len, c));
                shift = false; changed = true; break;
            case RUI_KEY_A: if (ctrl) { anchor = 0; caret = (int32_t)len; lo = 0; hi = len; ctx->keys[k].key = RUI_KEY_NONE; continue; } continue;
            case RUI_KEY_C: case RUI_KEY_X:
                if (ctrl && lo != hi && ctx->clip_set && !opts->password) {
                    char tmp = buf[hi]; buf[hi] = 0; ctx->clip_set(ctx->clip_user, buf + lo); buf[hi] = tmp;
                    if (key == RUI_KEY_X) { erase(buf, &len, lo, hi); c = lo; changed = true; shift = false; break; }
                }
                ctx->keys[k].key = RUI_KEY_NONE;
                continue;
            case RUI_KEY_V:
                if (ctrl && ctx->clip_get) {
                    const char *clip = ctx->clip_get(ctx->clip_user);
                    if (clip) {
                        if (lo != hi) { erase(buf, &len, lo, hi); c = lo; }
                        size_t n = 0;
                        while (clip[n] && clip[n] != '\n' && clip[n] != '\r') n++; /* single line */
                        c = insert(buf, &len, cap, c, clip, n);
                        changed = true; shift = false;
                        break;
                    }
                }
                ctx->keys[k].key = RUI_KEY_NONE;
                continue;
            default: continue;
            }
            ctx->keys[k].key = RUI_KEY_NONE; /* consumed */
            caret = (int32_t)c;
            if (!shift) anchor = caret;
            lo = (size_t)RUI_MIN(caret, anchor); hi = (size_t)RUI_MAX(caret, anchor);
        }
        if (ctx->char_n) {
            if (lo != hi) { erase(buf, &len, lo, hi); caret = (int32_t)lo; }
            for (int k = 0; k < ctx->char_n; k++) {
                char enc[4];
                size_t n = rui__utf8_encode(ctx->chars[k], enc);
                caret = (int32_t)insert(buf, &len, cap, (size_t)caret, enc, n);
            }
            ctx->char_n = 0;
            anchor = caret;
            changed = true;
        }
    }

    /* IME composition: shown inside the text at the caret; committed by the field if focus leaves mid-composition */
    bool composing = focused && ctx->preedit_len > 0 && !opts->password;
    if (!focused && ctx->preedit_owner == id && ctx->preedit_len > 0) {
        if (!opts->password) {
            caret = (int32_t)insert(buf, &len, cap, (size_t)caret, ctx->preedit, (size_t)ctx->preedit_len);
            anchor = caret;
            changed = true;
        }
        ctx->preedit_len = 0; ctx->preedit[0] = 0; ctx->preedit_owner = 0;
        ctx->ime_reset = true;
    }

    /* keep the caret visible */
    float scroll_x = st ? st->scroll_x : 0;
    if (st && font >= 0 && st->rect.w > 0) {
        float view = st->rect.w - 2 * pad;
        float cx = opts->password ? rui__measure(ctx, font, size, ss->tracking, "\xE2\x80\xA2", 3) * (float)cp_count(buf, (size_t)caret)
                                  : rui__measure(ctx, font, size, ss->tracking, buf, (size_t)caret);
        if (composing) cx += rui__measure(ctx, font, size, ss->tracking, ctx->preedit, (size_t)ctx->preedit_caret);
        if (cx - scroll_x > view) scroll_x = cx - view;
        if (cx < scroll_x) scroll_x = cx;
        float total = rui__measure(ctx, font, size, ss->tracking, buf, len);
        if (total - scroll_x < view) scroll_x = RUI_MAX(0.0f, total - view);
    }
    if (st) { st->caret = caret; st->sel_anchor = anchor; st->scroll_x = scroll_x; }

    rui_colors col = rui__style_colors(ss, in.hovered && !focused ? 1.0f : 0.0f, 0, focused, false);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.dir = RUI_ROW; b.w = opts->w.kind ? opts->w : rui_grow(1);
    b.h = rui_fixed(ss->height > 0 ? ss->height : ctx->theme.control_height);
    b.align_cross = RUI_ALIGN_CENTER; b.pad_l = b.pad_r = pad; b.radius = ss->radius;
    b.bg = col.bg;
    b.border = col.border;
    b.border_w = ss->border_w;
    b.flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE | RUI_BOX_CLIP;
    if (in.hovered || in.held) ctx->cursor = RUI_CURSOR_TEXT;
    rui_box_begin(ctx, id, &b);
    rui_node *box = rui__current_parent(ctx);
    if (box && box->id == id) { box->role = RUI_ROLE_INPUT; box->focus_ring = false; box->label = opts->placeholder ? opts->placeholder : ""; }

    const char *shown = buf;
    size_t shown_len = len;
    int32_t sc = caret, sa = anchor;
    if (opts->password) {
        size_t n = cp_count(buf, len);
        char *m = rui__arena_alloc(&ctx->arena[ctx->cur], n * 3 + 1);
        if (m) {
            for (size_t k = 0; k < n; k++) memcpy(m + k * 3, "\xE2\x80\xA2", 3);
            m[n * 3] = 0;
            shown = m; shown_len = n * 3;
            sc = (int32_t)(cp_count(buf, (size_t)caret) * 3);
            sa = (int32_t)(cp_count(buf, (size_t)anchor) * 3);
        } else { shown = ""; shown_len = 0; sc = sa = 0; }
    }
    if (composing) { /* splice the composition in at the caret, replacing any selection visually */
        size_t lo = (size_t)RUI_MIN(caret, anchor), hi = (size_t)RUI_MAX(caret, anchor);
        size_t pl = (size_t)ctx->preedit_len, total = lo + pl + (len - hi);
        char *m = rui__arena_alloc(&ctx->arena[ctx->cur], total + 1);
        if (m) {
            memcpy(m, buf, lo); memcpy(m + lo, ctx->preedit, pl); memcpy(m + lo + pl, buf + hi, len - hi);
            m[total] = 0;
            shown = m; shown_len = total;
            sc = sa = (int32_t)lo + ctx->preedit_caret;
        } else {
            composing = false;
        }
    }
    bool empty = len == 0 && !composing;
    rui_text_style ts;
    memset(&ts, 0, sizeof ts);
    ts.w = rui_grow(1);
    ts.overflow = RUI_TEXT_CLIP;
    ts.color = empty ? (ss->accent.fg.a ? ss->accent.fg : ctx->theme.color[RUI_C_TEXT_FAINT]) : col.fg;
    ts.font = ss->font; ts.role = (rui_font_role)ss->font_role; ts.size = ss->font_size; ts.tracking = ss->tracking;
    uint32_t before = ctx->node_count;
    rui_text(ctx, empty ? (opts->placeholder ? opts->placeholder : "") : shown, &ts);
    rui_node *tn = ctx->node_count > before ? &ctx->nodes[ctx->node_count - 1] : NULL; /* NULL: dropped at the node limit */
    if (tn && tn->kind == RUI_NODE_TEXT) {
        if (tn->text_len == 0) { sc = sa = 0; } /* the arena could not hold the text: no offsets into it */
        tn->role = RUI_ROLE_NONE;
        tn->scroll_x = empty ? 0 : scroll_x;
        tn->caret = focused ? (empty ? 0 : sc) : -1;
        tn->sel_a = focused && !empty ? sa : 0;
        tn->sel_b = focused && !empty ? sc : 0;
        if (empty && focused) { tn->sel_a = tn->sel_b = 0; }
        if (empty) tn->caret = focused ? 0 : -1;
        if (composing && tn->text_len == shown_len) {
            int32_t at = (int32_t)RUI_MIN(caret, anchor);
            tn->pre_a = at; tn->pre_b = at + ctx->preedit_len;
            tn->pre_ta = at + ctx->preedit_ta; tn->pre_tb = tn->pre_ta + ctx->preedit_tl;
        }
        (void)shown_len;
    }
    rui_box_end(ctx);

    if (focused && opts->submit_on_enter && rui__key_pressed(ctx, RUI_KEY_ENTER, NULL)) return true;
    return changed;
}

bool rui_text_input_caret(const rui_ctx *ctx, rui_rect *out) {
    if (!ctx->caret_valid) return false;
    if (out) *out = ctx->caret_rect;
    return true;
}

rui_cursor rui_cursor_hint(const rui_ctx *ctx) { return (rui_cursor)ctx->cursor; }
