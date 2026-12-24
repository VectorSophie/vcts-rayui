/* Layout over the flat, pre-ordered node array. Children always follow their parent, so bottom-up passes walk the
 * array backwards and top-down passes walk it forwards; nothing recurses.
 *   A  fit widths    (bottom-up)   content-driven preferred widths
 *   B  widths        (top-down)    fixed / percent / fit / grow, shrinking fit children on overflow
 *      text wrap                    line count now that widths are final
 *   C  fit heights   (bottom-up)
 *   D  heights, positions (top-down), floating placement, scroll offsets */
#include "internal.h"

static float clamp_size(const rui_size *s, float v) {
    if (s->min > 0 && v < s->min) v = s->min;
    if (s->max > 0 && v > s->max) v = s->max;
    return v < 0 ? 0 : v;
}

static float line_h(const rui_ctx *ctx, const rui_node *n) { return n->font_size * (n->line_h > 0 ? n->line_h : ctx->theme.line_height); }

static bool is_flow(const rui_node *n) { return !(n->flags & RUI_BOX_FLOATING); }

/* preferred size of a child along an axis, as seen by a fitting parent */
static float pref(const rui_size *s, float fit) {
    switch (s->kind) {
    case RUI_SIZE_FIXED: return clamp_size(s, s->value);
    case RUI_SIZE_PCT: return clamp_size(s, 0);
    default: return clamp_size(s, fit);
    }
}

static void reset_acc(rui_ctx *ctx) {
    for (uint32_t i = 0; i < ctx->node_count; i++) { ctx->nodes[i].acc_main = ctx->nodes[i].acc_cross = 0; ctx->nodes[i].acc_n = 0; }
}

static void pass_fit(rui_ctx *ctx, bool horizontal) {
    reset_acc(ctx);
    for (uint32_t k = ctx->node_count; k-- > 0;) {
        rui_node *n = &ctx->nodes[k];
        const rui_size *s = horizontal ? &n->sw : &n->sh;
        float content = 0;
        if (n->kind == RUI_NODE_BOX) {
            bool main = (n->dir == RUI_ROW) == horizontal;
            float inner = main ? n->acc_main + (n->acc_n > 1 ? n->gap * (float)(n->acc_n - 1) : 0) : n->acc_cross;
            content = inner + (horizontal ? n->pad[1] + n->pad[3] : n->pad[0] + n->pad[2]);
            if (!horizontal && (n->flags & RUI_BOX_SCROLL)) n->content_h = content;
        } else if (n->kind == RUI_NODE_TEXT) {
            if (horizontal) content = rui__measure(ctx, rui__font_index(ctx, n->font_handle, n->font_role), n->font_size, n->tracking, n->text, n->text_len);
            else content = n->fit_h; /* set by the wrap step */
        } else if (n->kind == RUI_NODE_SPRITE) {
            content = n->font_size;
        }
        float fit = s->kind == RUI_SIZE_FIXED ? s->value : content;
        fit = clamp_size(s, fit);
        if (horizontal) n->fit_w = fit; else n->fit_h = fit;
        if (n->parent >= 0 && is_flow(n)) {
            rui_node *p = &ctx->nodes[n->parent];
            bool pmain = (p->dir == RUI_ROW) == horizontal;
            float v = pref(s, fit);
            if (pmain) p->acc_main += v; else p->acc_cross = RUI_MAX(p->acc_cross, v);
            p->acc_n++;
        }
    }
}

/* Resolves one child's size along the parent's cross axis. */
static float cross_size(const rui_size *s, float fit, float inner) {
    switch (s->kind) {
    case RUI_SIZE_FIXED: return clamp_size(s, s->value);
    case RUI_SIZE_PCT: return clamp_size(s, inner * s->value);
    case RUI_SIZE_GROW: return clamp_size(s, inner);
    default: return clamp_size(s, RUI_MIN(fit, inner));
    }
}

/* Distributes `inner` along the main axis among the flow children of n. */
static void distribute_main(rui_ctx *ctx, rui_node *n, bool horizontal, float inner) {
    float used = 0, grow_w = 0, shrinkable = 0;
    int count = 0;
    for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
        rui_node *ch = &ctx->nodes[c];
        if (!is_flow(ch)) continue;
        const rui_size *s = horizontal ? &ch->sw : &ch->sh;
        float fit = horizontal ? ch->fit_w : ch->fit_h, v = 0;
        switch (s->kind) {
        case RUI_SIZE_FIXED: v = clamp_size(s, s->value); break;
        case RUI_SIZE_PCT: v = clamp_size(s, inner * s->value); break;
        case RUI_SIZE_GROW: v = clamp_size(s, 0); grow_w += s->value; break;
        default: v = fit; shrinkable += RUI_MAX(0.0f, fit - s->min); break;
        }
        if (horizontal) ch->w = v; else ch->h = v;
        used += v;
        count++;
    }
    if (count > 1) used += n->gap * (float)(count - 1);
    float free_space = inner - used;
    if (free_space > 0 && grow_w > 0) {
        for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
            rui_node *ch = &ctx->nodes[c];
            const rui_size *s = horizontal ? &ch->sw : &ch->sh;
            if (!is_flow(ch) || s->kind != RUI_SIZE_GROW) continue;
            float *v = horizontal ? &ch->w : &ch->h;
            *v = clamp_size(s, *v + free_space * s->value / grow_w);
        }
    } else if (free_space < 0 && shrinkable > 0) {
        /* overflow: fit children give up width in proportion to what they can give (text then elides or wraps) */
        float take = RUI_MIN(-free_space, shrinkable);
        for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
            rui_node *ch = &ctx->nodes[c];
            const rui_size *s = horizontal ? &ch->sw : &ch->sh;
            if (!is_flow(ch) || s->kind != RUI_SIZE_FIT) continue;
            float *v = horizontal ? &ch->w : &ch->h;
            float can = RUI_MAX(0.0f, *v - s->min);
            *v -= take * can / shrinkable;
        }
    }
}

static float resolve_root(const rui_size *s, float fit, float window) {
    switch (s->kind) {
    case RUI_SIZE_FIXED: return clamp_size(s, s->value);
    case RUI_SIZE_PCT: return clamp_size(s, window * s->value);
    case RUI_SIZE_GROW: return clamp_size(s, window);
    default: return clamp_size(s, RUI_MIN(fit, window));
    }
}

static void pass_widths(rui_ctx *ctx) {
    for (uint32_t k = 0; k < ctx->node_count; k++) {
        rui_node *n = &ctx->nodes[k];
        if (k == 0 || !is_flow(n)) n->w = resolve_root(&n->sw, n->fit_w, ctx->width);
        if (n->kind != RUI_NODE_BOX || n->first < 0) continue;
        float inner = RUI_MAX(0.0f, n->w - n->pad[1] - n->pad[3]);
        if (n->flags & RUI_BOX_SCROLL) inner = RUI_MAX(0.0f, inner);
        if (n->dir == RUI_ROW) distribute_main(ctx, n, true, inner);
        else
            for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
                rui_node *ch = &ctx->nodes[c];
                if (is_flow(ch)) ch->w = cross_size(&ch->sw, ch->fit_w, inner);
            }
    }
}

static void pass_wrap(rui_ctx *ctx) {
    for (uint32_t k = 0; k < ctx->node_count; k++) {
        rui_node *n = &ctx->nodes[k];
        if (n->kind != RUI_NODE_TEXT) continue;
        float lh = line_h(ctx, n);
        if (n->overflow != RUI_TEXT_WRAP || n->text_len == 0) { n->fit_h = lh; continue; }
        rui_font f = rui__font_index(ctx, n->font_handle, n->font_role);
        int lines = 0;
        size_t at = 0, next = 0;
        float w = RUI_MAX(n->w, n->font_size);
        while (at < n->text_len && lines < 10000) {
            rui__wrap_line(ctx, f, n->font_size, n->tracking, n->text, n->text_len, at, w, &next);
            lines++;
            if (next <= at) break;
            at = next;
        }
        if (n->text_len && n->text[n->text_len - 1] == '\n') lines++;
        n->fit_h = lh * (float)RUI_MAX(lines, 1);
    }
}

static void place_floating(rui_ctx *ctx, rui_node *n) {
    const float m = 4.0f, W = ctx->width, H = ctx->height;
    float x = n->anchor.x, y = n->anchor.y;
    if (n->placement == 1) {
        y = n->anchor.y + n->anchor.h + 2.0f;
        if (y + n->h > H - m && n->anchor.y - n->h - 2.0f >= m) y = n->anchor.y - n->h - 2.0f;
    }
    if (x + n->w > W - m) x = W - m - n->w;
    if (y + n->h > H - m) y = H - m - n->h;
    n->x = RUI_MAX(m, x);
    n->y = RUI_MAX(m, y);
    if (n->w > W - 2 * m) n->x = 0;
    if (n->h > H - 2 * m) n->y = 0;
}

static void pass_heights_positions(rui_ctx *ctx) {
    for (uint32_t k = 0; k < ctx->node_count; k++) {
        rui_node *n = &ctx->nodes[k];
        if (k == 0) { n->h = resolve_root(&n->sh, n->fit_h, ctx->height); n->x = 0; n->y = 0; }
        else if (!is_flow(n)) { n->h = resolve_root(&n->sh, n->fit_h, ctx->height); place_floating(ctx, n); }
        if (n->kind != RUI_NODE_BOX || n->first < 0) continue;

        float inner_w = RUI_MAX(0.0f, n->w - n->pad[1] - n->pad[3]);
        float inner_h = RUI_MAX(0.0f, n->h - n->pad[0] - n->pad[2]);
        bool scroll = (n->flags & RUI_BOX_SCROLL) != 0;
        if (n->dir == RUI_COL) {
            if (scroll) {
                /* children keep their natural height: grow means "at least the viewport" */
                for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
                    rui_node *ch = &ctx->nodes[c];
                    if (!is_flow(ch)) continue;
                    ch->h = ch->sh.kind == RUI_SIZE_FIXED ? clamp_size(&ch->sh, ch->sh.value)
                          : ch->sh.kind == RUI_SIZE_PCT ? clamp_size(&ch->sh, inner_h * ch->sh.value)
                          : clamp_size(&ch->sh, ch->fit_h);
                }
            } else {
                distribute_main(ctx, n, false, inner_h);
            }
        } else {
            for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
                rui_node *ch = &ctx->nodes[c];
                if (is_flow(ch)) ch->h = cross_size(&ch->sh, ch->fit_h, inner_h);
            }
        }

        /* positions */
        bool row = n->dir == RUI_ROW;
        float main_inner = row ? inner_w : inner_h;
        float total = 0;
        int count = 0;
        bool has_grow = false;
        for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
            rui_node *ch = &ctx->nodes[c];
            if (!is_flow(ch)) continue;
            total += row ? ch->w : ch->h;
            if ((row ? ch->sw.kind : ch->sh.kind) == RUI_SIZE_GROW) has_grow = true;
            count++;
        }
        if (count > 1) total += n->gap * (float)(count - 1);
        float offset = 0;
        if (!has_grow && total < main_inner) {
            if (n->align_main == RUI_ALIGN_CENTER) offset = (main_inner - total) * 0.5f;
            else if (n->align_main == RUI_ALIGN_END) offset = main_inner - total;
        }
        float cursor = (row ? n->pad[3] : n->pad[0]) + offset;
        float scroll_off = scroll ? n->scroll : 0;
        for (int32_t c = n->first; c >= 0; c = ctx->nodes[c].next) {
            rui_node *ch = &ctx->nodes[c];
            if (!is_flow(ch)) continue;
            float cross_inner = row ? inner_h : inner_w, cs = row ? ch->h : ch->w, co = 0;
            if (n->align_cross == RUI_ALIGN_CENTER) co = (cross_inner - cs) * 0.5f;
            else if (n->align_cross == RUI_ALIGN_END) co = cross_inner - cs;
            if (row) {
                ch->x = n->x + cursor;
                ch->y = n->y + n->pad[0] + co - scroll_off;
                cursor += ch->w + n->gap;
            } else {
                ch->x = n->x + n->pad[3] + co;
                ch->y = n->y + cursor - scroll_off;
                cursor += ch->h + n->gap;
            }
        }
        if (scroll) {
            n->content_h = row ? n->fit_h : total + n->pad[0] + n->pad[2];
            rui_state *s = rui__state_peek(ctx, n->id);
            if (s) {
                float old_view = s->view_h, old_content = s->content_h;
                s->content_h = n->content_h;
                s->view_h = n->h;
                float maxs = RUI_MAX(0.0f, s->content_h - s->view_h);
                if (s->scroll > maxs || s->scroll_target > maxs) {
                    s->scroll = RUI_MIN(s->scroll, maxs); s->scroll_target = RUI_MIN(s->scroll_target, maxs);
                    ctx->again = true;
                }
                if (old_view != s->view_h || old_content != s->content_h) {
                    /* lists size their visible range from the viewport: rebuild once it is known */
                    if (old_view == 0) ctx->again = true;
                }
            }
        }
    }
}

void rui__layout(rui_ctx *ctx) {
    if (!ctx->node_count) return;
    pass_fit(ctx, true);
    pass_widths(ctx);
    pass_wrap(ctx);
    pass_fit(ctx, false);
    pass_heights_positions(ctx);
    for (uint32_t k = 0; k < ctx->node_count; k++) {
        rui_node *n = &ctx->nodes[k];
        if (!n->id) continue;
        rui_state *s = rui__state_peek(ctx, n->id);
        if (s && s->last_frame == ctx->frame) { s->rect.x = n->x; s->rect.y = n->y; s->rect.w = n->w; s->rect.h = n->h; }
    }
}
