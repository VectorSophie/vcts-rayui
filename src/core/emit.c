/* Turns the laid-out tree into quads. Everything is an axis-aligned textured quad sampling the atlas, so clipping is
 * done here on the CPU and the backend needs no scissor state: a frame is normally a single draw call. Also records
 * what is on screen for hit testing (hits) and the semantic tree. */
#include "internal.h"

void rui__atlas_reset(rui_ctx *ctx);

typedef struct { int32_t x0, y0, x1, y1; } irect;

static uint32_t pack(rui_color c) { return (uint32_t)c.r | (uint32_t)c.g << 8 | (uint32_t)c.b << 16 | (uint32_t)c.a << 24; }

static int32_t px(const rui_ctx *ctx, float v) {
    float p = v * ctx->scale;
    if (!(p > -1e8f)) p = -1e8f; /* also catches NaN */
    if (p > 1e8f) p = 1e8f;
    return (int32_t)lroundf(p);
}

static irect node_rect(const rui_ctx *ctx, const rui_node *n) {
    irect r = { px(ctx, n->x), px(ctx, n->y), px(ctx, n->x + n->w), px(ctx, n->y + n->h) };
    return r;
}

static irect isect(irect a, irect b) {
    irect r = { RUI_MAX(a.x0, b.x0), RUI_MAX(a.y0, b.y0), RUI_MIN(a.x1, b.x1), RUI_MIN(a.y1, b.y1) };
    return r;
}
static bool iempty(irect r) { return r.x1 <= r.x0 || r.y1 <= r.y0; }

/* Emits one quad clipped to `clip`. A quad whose pixel size equals its texel size maps 1:1 and its texels are shifted
 * with the clip; a stretched quad (nine-slice edge, white block) keeps its texels. */
static void quad(rui_ctx *ctx, irect clip, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                 int u0, int v0, int u1, int v1, uint32_t color) {
    if (x1 <= x0 || y1 <= y0 || !(color >> 24)) return;
    if (x1 <= clip.x0 || x0 >= clip.x1 || y1 <= clip.y0 || y0 >= clip.y1) return;
    bool one_x = (x1 - x0) == (u1 - u0), one_y = (y1 - y0) == (v1 - v0);
    if (x0 < clip.x0) { if (one_x) u0 += clip.x0 - x0; x0 = clip.x0; }
    if (x1 > clip.x1) { if (one_x) u1 -= x1 - clip.x1; x1 = clip.x1; }
    if (y0 < clip.y0) { if (one_y) v0 += clip.y0 - y0; y0 = clip.y0; }
    if (y1 > clip.y1) { if (one_y) v1 -= y1 - clip.y1; y1 = clip.y1; }
    if (ctx->quad_count >= ctx->cfg.max_quads) { ctx->quads_dropped++; return; }
    rui_quad *q = &ctx->quads[ctx->quad_count++];
    q->x0 = (float)x0; q->y0 = (float)y0; q->x1 = (float)x1; q->y1 = (float)y1;
    q->u0 = (uint16_t)u0; q->v0 = (uint16_t)v0; q->u1 = (uint16_t)u1; q->v1 = (uint16_t)v1;
    q->color = color;
}

static void solid(rui_ctx *ctx, irect clip, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color) {
    quad(ctx, clip, x0, y0, x1, y1, 1, 1, 2, 2, color);
}

/* Nine-slice from a (2c+1)^2 sprite: corners c x c, edges stretched from the middle texel row/column. */
static void nine(rui_ctx *ctx, irect clip, irect r, const rui_sprite *s, int c, uint32_t color, bool center) {
    if (!s) return;
    int w = r.x1 - r.x0, h = r.y1 - r.y0;
    if (w <= 0 || h <= 0) return;
    int cx = RUI_MIN(c, w / 2), cy = RUI_MIN(c, h / 2);
    int sx = s->x, sy = s->y, m = c; /* middle texel offset */
    int sw = 2 * c + 1;
    /* corners (taken from the sprite's outer corners even when the rectangle is smaller than 2c) */
    quad(ctx, clip, r.x0, r.y0, r.x0 + cx, r.y0 + cy, sx, sy, sx + cx, sy + cy, color);
    quad(ctx, clip, r.x1 - cx, r.y0, r.x1, r.y0 + cy, sx + sw - cx, sy, sx + sw, sy + cy, color);
    quad(ctx, clip, r.x0, r.y1 - cy, r.x0 + cx, r.y1, sx, sy + sw - cy, sx + cx, sy + sw, color);
    quad(ctx, clip, r.x1 - cx, r.y1 - cy, r.x1, r.y1, sx + sw - cx, sy + sw - cy, sx + sw, sy + sw, color);
    /* edges */
    quad(ctx, clip, r.x0 + cx, r.y0, r.x1 - cx, r.y0 + cy, sx + m, sy, sx + m + 1, sy + cy, color);
    quad(ctx, clip, r.x0 + cx, r.y1 - cy, r.x1 - cx, r.y1, sx + m, sy + sw - cy, sx + m + 1, sy + sw, color);
    quad(ctx, clip, r.x0, r.y0 + cy, r.x0 + cx, r.y1 - cy, sx, sy + m, sx + cx, sy + m + 1, color);
    quad(ctx, clip, r.x1 - cx, r.y0 + cy, r.x1, r.y1 - cy, sx + sw - cx, sy + m, sx + sw, sy + m + 1, color);
    if (center) quad(ctx, clip, r.x0 + cx, r.y0 + cy, r.x1 - cx, r.y1 - cy, sx + m, sy + m, sx + m + 1, sy + m + 1, color);
}

/* sprite size limits, matching atlas.c: larger radii are drawn with the largest sprite (corners stay round) */
#define FILL_R_MAX  (RUI_SPRITE_MAX / 2 - 1)
#define RING_R_MAX  (RUI_SPRITE_MAX / 2 - 2)
#define RING_W_MAX  (RUI_SPRITE_MAX / 4)
#define SHADOW_R_MAX 32
#define SHADOW_B_MAX 48

static void fill_rect(rui_ctx *ctx, irect clip, irect r, int radius, uint32_t color) {
    radius = RUI_MIN(radius, RUI_MIN(r.x1 - r.x0, r.y1 - r.y0) / 2);
    radius = RUI_MIN(radius, FILL_R_MAX);
    if (radius <= 0) { solid(ctx, clip, r.x0, r.y0, r.x1, r.y1, color); return; }
    nine(ctx, clip, r, rui__fill_sprite(ctx, radius), radius, color, true);
}

static void stroke_rect(rui_ctx *ctx, irect clip, irect r, int radius, int bw, uint32_t color) {
    radius = RUI_MIN(radius, RUI_MIN(r.x1 - r.x0, r.y1 - r.y0) / 2);
    radius = RUI_MIN(radius, RING_R_MAX);
    bw = RUI_CLAMP(bw, 1, RING_W_MAX);
    if (radius <= 0) {
        solid(ctx, clip, r.x0, r.y0, r.x1, r.y0 + bw, color);
        solid(ctx, clip, r.x0, r.y1 - bw, r.x1, r.y1, color);
        solid(ctx, clip, r.x0, r.y0 + bw, r.x0 + bw, r.y1 - bw, color);
        solid(ctx, clip, r.x1 - bw, r.y0 + bw, r.x1, r.y1 - bw, color);
        return;
    }
    nine(ctx, clip, r, rui__ring_sprite(ctx, radius, bw), RUI_MAX(radius, bw), color, false);
}

/* ---- text ----------------------------------------------------------------------------------------------------- */
static void glyph_run(rui_ctx *ctx, irect clip, rui_font font, float size_px, const char *s, size_t len, float pen,
                      int32_t baseline, uint32_t color) {
    for (size_t i = 0; i < len;) {
        uint32_t cp = rui__utf8_decode(s, len, &i);
        if (cp == '\n') continue;
        const rui_glyph_lookup *g = rui__lookup_glyph(ctx, font, cp);
        if (g->font < 0) break;
        float adv = g->advance * rui__font_scale(ctx, g->font, size_px);
        if (cp != ' ') {
            /* subpixel positioning: the glyph is rasterized at the pen's quarter-pixel phase and placed on whole pixels,
             * so spacing follows the font's advances instead of accumulating rounding */
            float fl = floorf(pen);
            int phase = (int)lroundf((pen - fl) * 4.0f);
            if (phase == 4) { phase = 0; fl += 1.0f; }
            const rui_sprite *sp = rui__glyph_sprite(ctx, g->font, g->glyph, size_px, phase);
            if (sp && sp->w) {
                int32_t gx = (int32_t)fl + sp->ox, gy = baseline + sp->oy;
                quad(ctx, clip, gx, gy, gx + sp->w, gy + sp->h, sp->x, sp->y, sp->x + sp->w, sp->y + sp->h, color);
            }
        }
        pen += adv;
    }
}

static void emit_text(rui_ctx *ctx, const rui_node *n, irect clip) {
    rui_font font = rui__role_font(ctx, n->font_role);
    if (font < 0) return;
    float size_px = n->font_size * ctx->scale;
    float asc, desc;
    rui__font_vmetrics(ctx, font, size_px, &asc, &desc);
    float lh = n->font_size * ctx->theme.line_height * ctx->scale;
    irect r = node_rect(ctx, n);
    float avail = n->w * ctx->scale;
    uint32_t color = pack(n->color);
    float top = (float)r.y0 + RUI_MAX(0.0f, ((float)(r.y1 - r.y0) - n->fit_h * ctx->scale) * 0.5f);
    float x0 = (float)r.x0 - n->scroll_x * ctx->scale;

    int32_t tl = (int32_t)n->text_len;
    int32_t caret = RUI_MIN(n->caret, tl), sel_a = RUI_CLAMP(n->sel_a, 0, tl), sel_b = RUI_CLAMP(n->sel_b, 0, tl);
    if (caret >= 0 || sel_a != sel_b) { /* text field: selection, caret */
        int32_t base = (int32_t)lroundf(top + (lh - (asc - desc)) * 0.5f);
        int32_t ly0 = base, ly1 = base + (int32_t)lroundf(asc - desc);
        if (sel_a != sel_b) {
            int a = RUI_MIN(sel_a, sel_b), b = RUI_MAX(sel_a, sel_b);
            float xa = x0 + rui__measure(ctx, font, size_px, n->text, (size_t)a);
            float xb = x0 + rui__measure(ctx, font, size_px, n->text, (size_t)b);
            rui_color sc = ctx->theme.color[RUI_C_ACCENT];
            sc.a = 90;
            solid(ctx, clip, (int32_t)lroundf(xa), ly0, (int32_t)lroundf(xb), ly1, pack(sc));
        }
        if (caret >= 0) {
            float xc = x0 + rui__measure(ctx, font, size_px, n->text, (size_t)caret);
            int32_t cx = (int32_t)lroundf(xc), cw = RUI_MAX(1, (int32_t)lroundf(ctx->scale));
            solid(ctx, clip, cx, ly0, cx + cw, ly1, pack(ctx->theme.color[RUI_C_TEXT]));
            ctx->caret_rect.x = (float)cx / ctx->scale; ctx->caret_rect.y = (float)ly0 / ctx->scale;
            ctx->caret_rect.w = (float)cw / ctx->scale; ctx->caret_rect.h = (float)(ly1 - ly0) / ctx->scale;
            ctx->caret_valid = true;
        }
    }

    if (n->overflow == RUI_TEXT_WRAP) {
        size_t at = 0, next = 0;
        int line = 0;
        while (at < n->text_len && line < 10000) {
            size_t end = rui__wrap_line(ctx, font, n->font_size, n->text, n->text_len, at, RUI_MAX(n->w, n->font_size), &next);
            float lw = rui__measure(ctx, font, size_px, n->text + at, end - at);
            float pen = x0 + (n->text_align == RUI_ALIGN_CENTER ? (avail - lw) * 0.5f : n->text_align == RUI_ALIGN_END ? avail - lw : 0);
            int32_t baseline = (int32_t)lroundf(top + lh * (float)line + (lh - (asc - desc)) * 0.5f + asc);
            if ((float)baseline - asc > (float)clip.y1) break;
            glyph_run(ctx, clip, font, size_px, n->text + at, end - at, pen, baseline, color);
            line++;
            if (next <= at) break;
            at = next;
        }
        return;
    }

    int32_t baseline = (int32_t)lroundf(top + (lh - (asc - desc)) * 0.5f + asc);
    float tw = rui__measure(ctx, font, size_px, n->text, n->text_len);
    if (n->overflow == RUI_TEXT_ELIDE && tw > avail + 0.5f && n->caret < 0) {
        static const char ell[] = "\xE2\x80\xA6"; /* U+2026 */
        const rui_glyph_lookup *g = rui__lookup_glyph(ctx, font, 0x2026);
        const char *e = g->glyph ? ell : "...";
        size_t elen = g->glyph ? 3 : 3;
        float ew = rui__measure(ctx, font, size_px, e, elen);
        size_t keep = rui__fit_bytes(ctx, font, size_px, n->text, n->text_len, avail - ew);
        while (keep > 0 && n->text[keep - 1] == ' ') keep--;
        float kw = rui__measure(ctx, font, size_px, n->text, keep);
        glyph_run(ctx, clip, font, size_px, n->text, keep, x0, baseline, color);
        glyph_run(ctx, clip, font, size_px, e, elen, x0 + kw, baseline, color);
        return;
    }
    float pen = x0;
    if (tw < avail) pen += n->text_align == RUI_ALIGN_CENTER ? (avail - tw) * 0.5f : n->text_align == RUI_ALIGN_END ? avail - tw : 0;
    glyph_run(ctx, clip, font, size_px, n->text, n->text_len, pen, baseline, color);
}

/* ---- scrollbars ----------------------------------------------------------------------------------------------- */
static void emit_scrollbar(rui_ctx *ctx, const rui_node *n, irect clip) {
    if (n->content_h <= n->h + 0.5f) return;
    rui_state *s = rui__state_peek(ctx, n->id);
    float hot = s ? s->hot : 0;
    float track = n->h, thumb = RUI_MAX(24.0f, track * n->h / n->content_h);
    float t = n->scroll / RUI_MAX(1.0f, n->content_h - n->h);
    float y = n->y + (track - thumb) * RUI_CLAMP(t, 0.0f, 1.0f);
    float w = 4.0f + 2.0f * hot;
    irect r = { px(ctx, n->x + n->w - w - 2.0f), px(ctx, y + 2.0f), px(ctx, n->x + n->w - 2.0f), px(ctx, y + thumb - 2.0f) };
    rui_color c = ctx->theme.color[RUI_C_TEXT_FAINT];
    c.a = (uint8_t)(110 + 80 * hot);
    fill_rect(ctx, clip, r, (r.x1 - r.x0) / 2, pack(c));
}

/* ---- tree walk ------------------------------------------------------------------------------------------------ */
static void record_hit(rui_ctx *ctx, const rui_node *n, irect vis) {
    if (!n->id || !(n->flags & (RUI_BOX_HIT | RUI_BOX_SCROLL | RUI_BOX_FOCUSABLE)) || iempty(vis)) return;
    uint32_t *cnt = &ctx->hit_count[ctx->cur];
    if (*cnt >= ctx->hit_cap) return;
    rui_hit *h = &ctx->hits[ctx->cur][(*cnt)++];
    h->id = n->id;
    h->rect.x = (float)vis.x0 / ctx->scale; h->rect.y = (float)vis.y0 / ctx->scale;
    h->rect.w = (float)(vis.x1 - vis.x0) / ctx->scale; h->rect.h = (float)(vis.y1 - vis.y0) / ctx->scale;
    h->flags = n->flags;
    h->layer = n->layer;
}

static void record_sem(rui_ctx *ctx, const rui_node *n, irect vis) {
    if (!n->role || iempty(vis)) return;
    uint32_t *cnt = &ctx->sem_count[ctx->cur];
    if (*cnt >= ctx->cfg.max_nodes) return;
    rui_sem *s = &ctx->sems[ctx->cur][(*cnt)++];
    s->id = n->id; s->role = n->role; s->checked = n->checked; s->disabled = n->disabled;
    s->focused = n->id && n->id == ctx->focused;
    s->rect.x = n->x; s->rect.y = n->y; s->rect.w = n->w; s->rect.h = n->h;
    s->label = n->label;
}

static void emit_node(rui_ctx *ctx, rui_node *n, irect clip) {
    irect r = node_rect(ctx, n);
    irect vis = isect(r, clip);
    record_hit(ctx, n, vis);
    record_sem(ctx, n, vis);
    if (iempty(vis) && !(n->flags & RUI_BOX_SHADOW)) return;
    int radius = px(ctx, n->radius);
    if (n->flags & RUI_BOX_SHADOW) {
        int blur = RUI_CLAMP(px(ctx, 14.0f), 2, SHADOW_B_MAX), off = px(ctx, 4.0f);
        int sr_r = RUI_CLAMP(radius, 0, SHADOW_R_MAX);
        irect sr = { r.x0 - blur, r.y0 - blur + off, r.x1 + blur, r.y1 + blur + off };
        nine(ctx, clip, sr, rui__shadow_sprite(ctx, sr_r, blur), sr_r + blur, pack(ctx->theme.color[RUI_C_SHADOW]), true);
    }
    if (n->bg.a) fill_rect(ctx, clip, r, radius, pack(n->bg));
    if (n->border.a && n->border_w > 0) stroke_rect(ctx, clip, r, radius, RUI_MAX(1, px(ctx, n->border_w)), pack(n->border));
    if (n->kind == RUI_NODE_TEXT && n->text_len + (n->caret >= 0 ? 1u : 0u) > 0) {
        irect tc = n->caret >= 0 ? clip : clip; /* text draws within the inherited clip */
        emit_text(ctx, n, tc);
    } else if (n->kind == RUI_NODE_SPRITE) {
        int size = px(ctx, n->font_size);
        const rui_sprite *sp = n->sprite_kind == RUI_SPR_ICON ? rui__icon_sprite(ctx, n->sprite_param, size)
                                                              : rui__shape_sprite(ctx, n->sprite_param, size);
        if (sp) {
            int32_t x = r.x0 + ((r.x1 - r.x0) - sp->w) / 2, y = r.y0 + ((r.y1 - r.y0) - sp->h) / 2;
            quad(ctx, clip, x, y, x + sp->w, y + sp->h, sp->x, sp->y, sp->x + sp->w, sp->y + sp->h, pack(n->color));
        }
    }
    if (n->focus_ring) {
        int g = RUI_MAX(1, px(ctx, 2.0f));
        irect fr = { r.x0 - g, r.y0 - g, r.x1 + g, r.y1 + g };
        stroke_rect(ctx, clip, fr, radius + g, g, pack(ctx->theme.color[RUI_C_FOCUS]));
    }
}

static void emit_pass(rui_ctx *ctx) {
    ctx->quad_count = 0;
    ctx->quads_dropped = 0;
    ctx->hit_count[ctx->cur] = 0;
    ctx->sem_count[ctx->cur] = 0;
    irect window = { 0, 0, px(ctx, ctx->width), px(ctx, ctx->height) };
    int max_layer = 0;

    /* clips, layers and culling in one forward sweep */
    for (uint32_t k = 0; k < ctx->node_count; k++) {
        rui_node *n = &ctx->nodes[k];
        irect pclip = window;
        if (n->parent >= 0) {
            rui_node *p = &ctx->nodes[n->parent];
            n->layer = p->layer;
            n->hidden = p->hidden;
            pclip = (irect){ p->clip[0], p->clip[1], p->clip[2], p->clip[3] };
        } else { n->layer = 0; n->hidden = 0; }
        if (n->flags & RUI_BOX_FLOATING) { /* popups have explicit layers; other overlays go above every popup */
            n->layer = n->float_layer ? n->float_layer : (uint8_t)RUI_MAX(n->layer + 1, RUI_POPUP_STACK + 1);
            pclip = window; n->hidden = 0; }
        if (n->layer > max_layer) max_layer = n->layer;
        irect cc = pclip;
        if (n->flags & RUI_BOX_CLIP) {
            irect r = node_rect(ctx, n);
            irect inner = { r.x0 + px(ctx, n->pad[3] * 0), r.y0, r.x1, r.y1 };
            cc = isect(pclip, inner);
            if (iempty(cc)) n->hidden = 1; /* nothing below can be visible */
        }
        n->clip[0] = cc.x0; n->clip[1] = cc.y0; n->clip[2] = cc.x1; n->clip[3] = cc.y1;
    }

    for (int layer = 0; layer <= max_layer; layer++) {
        uint32_t first_bar = ctx->quad_count; (void)first_bar;
        for (uint32_t k = 0; k < ctx->node_count; k++) {
            rui_node *n = &ctx->nodes[k];
            if (n->layer != layer || (n->hidden && !(n->flags & RUI_BOX_FLOATING))) continue;
            irect own = window;
            if (n->parent >= 0 && !(n->flags & RUI_BOX_FLOATING)) {
                rui_node *p = &ctx->nodes[n->parent];
                own = (irect){ p->clip[0], p->clip[1], p->clip[2], p->clip[3] };
            }
            emit_node(ctx, n, own);
        }
        /* scrollbars sit above the content of their layer */
        for (uint32_t k = 0; k < ctx->node_count; k++) {
            rui_node *n = &ctx->nodes[k];
            if (n->layer != layer || n->hidden || !(n->flags & RUI_BOX_SCROLL)) continue;
            irect own = window;
            if (n->parent >= 0 && !(n->flags & RUI_BOX_FLOATING)) {
                rui_node *p = &ctx->nodes[n->parent];
                own = (irect){ p->clip[0], p->clip[1], p->clip[2], p->clip[3] };
            }
            emit_scrollbar(ctx, n, own);
        }
    }
}

void rui__emit(rui_ctx *ctx) {
    rui__atlas_frame_begin(ctx);
    emit_pass(ctx);
    ctx->stats.layout_passes = 1;
    if (ctx->atlas_full_this_emit && ctx->last_atlas_reset + 1 < ctx->frame) {
        /* the atlas filled up mid-frame: clear it and emit again so every quad refers to the new contents */
        rui__atlas_reset(ctx);
        ctx->last_atlas_reset = ctx->frame; /* at most every other frame: a frame that needs more than the whole
                                               atlas would otherwise reset and re-upload it every frame */
        emit_pass(ctx);
        ctx->stats.layout_passes = 2;
        ctx->atlas_full_this_emit = false; /* a frame needing more than the whole atlas just misses some glyphs */
    }
}
