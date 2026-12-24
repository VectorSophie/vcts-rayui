/* Turns the laid-out tree into quads. Everything is an axis-aligned textured quad sampling the atlas, so clipping is
 * done here on the CPU and the backend needs no scissor state: a frame is normally a single draw call. Also records
 * what is on screen for hit testing (hits) and the semantic tree. */
#include "internal.h"

void rui__atlas_reset(rui_ctx *ctx);

typedef rui_irect irect;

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

/* ---- commands -------------------------------------------------------------------------------------------------- */
/* Returns the command new primitives of this kind/texture/clip append to, starting a new one when anything differs. */
static rui_draw_cmd *cmd_for(rui_ctx *ctx, int kind, uint64_t texture, int tw, int th, irect clip) {
    if (ctx->cmd_count) {
        rui_draw_cmd *c = &ctx->cmds[ctx->cmd_count - 1];
        if (c->kind == kind && c->texture == texture &&
            (kind == RUI_CMD_QUADS || (c->clip_x0 == clip.x0 && c->clip_y0 == clip.y0 && c->clip_x1 == clip.x1 && c->clip_y1 == clip.y1)))
            return c;
    }
    if (ctx->cmd_count >= ctx->cfg.max_cmds) { ctx->cmds_dropped++; return NULL; }
    rui_draw_cmd *c = &ctx->cmds[ctx->cmd_count++];
    memset(c, 0, sizeof *c);
    c->kind = (uint8_t)kind;
    c->texture = texture;
    c->tex_w = (uint32_t)tw; c->tex_h = (uint32_t)th;
    c->first = kind == RUI_CMD_QUADS ? ctx->quad_count : ctx->vert_count;
    c->clip_x0 = clip.x0; c->clip_y0 = clip.y0; c->clip_x1 = clip.x1; c->clip_y1 = clip.y1;
    return c;
}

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
    rui_draw_cmd *c = cmd_for(ctx, RUI_CMD_QUADS, 0, 0, 0, clip);
    if (!c) return;
    c->count++;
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

static void stroke_sides(rui_ctx *ctx, irect clip, irect r, int bw, uint32_t color, unsigned sides) {
    if (sides & RUI_SIDE_TOP) solid(ctx, clip, r.x0, r.y0, r.x1, r.y0 + bw, color);
    if (sides & RUI_SIDE_BOTTOM) solid(ctx, clip, r.x0, r.y1 - bw, r.x1, r.y1, color);
    if (sides & RUI_SIDE_LEFT) solid(ctx, clip, r.x0, r.y0, r.x0 + bw, r.y1, color);
    if (sides & RUI_SIDE_RIGHT) solid(ctx, clip, r.x1 - bw, r.y0, r.x1, r.y1, color);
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
static void glyph_run(rui_ctx *ctx, irect clip, rui_font font, float size_px, float track, const char *s, size_t len,
                      float pen, int32_t baseline, uint32_t color) {
    rui_gi it;
    rui__gi_init(&it, ctx, font, track, s, len);
    size_t at, end;
    const rui_sglyph *g;
    bool first = true;
    while ((g = rui__gi_next(&it, &at, &end))) {
        if (g->font == RUI_GLYPH_NEWLINE) continue;
        if (g->first && !first) pen += track * size_px; /* letter spacing between clusters */
        first = false;
        /* subpixel positioning: the glyph is rasterized at the pen's quarter-pixel phase and placed on whole pixels,
         * so spacing follows the shaped advances instead of accumulating rounding */
        float gxf = pen + g->dx * size_px;
        float fl = floorf(gxf);
        int phase = (int)lroundf((gxf - fl) * 4.0f);
        if (phase == 4) { phase = 0; fl += 1.0f; }
        const rui_sprite *sp = rui__glyph_sprite(ctx, g->font, g->gid, size_px, phase);
        if (sp && sp->w) {
            int32_t gx = (int32_t)fl + sp->ox, gy = baseline + sp->oy - (int32_t)lroundf(g->dy * size_px);
            quad(ctx, clip, gx, gy, gx + sp->w, gy + sp->h, sp->x, sp->y, sp->x + sp->w, sp->y + sp->h, color);
        }
        pen += g->adv * size_px;
    }
}

static void emit_text(rui_ctx *ctx, const rui_node *n, irect clip) {
    rui_font font = rui__font_index(ctx, n->font_handle, n->font_role);
    if (font < 0) return;
    float size_px = n->font_size * ctx->scale;
    float asc, desc;
    rui__font_vmetrics(ctx, font, size_px, &asc, &desc);
    float lh = n->font_size * (n->line_h > 0 ? n->line_h : ctx->theme.line_height) * ctx->scale;
    irect r = node_rect(ctx, n);
    float avail = n->w * ctx->scale;
    uint32_t color = pack(n->color);
    float top = (float)r.y0 + RUI_MAX(0.0f, ((float)(r.y1 - r.y0) - n->fit_h * ctx->scale) * 0.5f);
    float x0 = (float)r.x0 - n->scroll_x * ctx->scale;

    int32_t tl = (int32_t)n->text_len;
    int32_t caret = RUI_MIN(n->caret, tl), sel_a = RUI_CLAMP(n->sel_a, 0, tl), sel_b = RUI_CLAMP(n->sel_b, 0, tl);
    if (n->overflow == RUI_TEXT_WRAP && caret < 0 && sel_a != sel_b) { /* selectable wrapped text */
        int a = RUI_MIN(sel_a, sel_b), b = RUI_MAX(sel_a, sel_b);
        size_t at = 0, next = 0;
        rui_color sc = rui_get_style(ctx, RUI_STYLE_INPUT)->accent.bg;
        for (int line = 0; at < n->text_len && line < 10000; line++) {
            size_t end = rui__wrap_line(ctx, font, n->font_size, n->tracking, n->text, n->text_len, at, RUI_MAX(n->w, n->font_size), &next);
            int lo = RUI_MAX(a, (int)at), hi = RUI_MIN(b, (int)(next > end ? next : end));
            if (hi > lo) {
                float xa = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text + at, (size_t)lo - at);
                float xb = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text + at, (size_t)RUI_MIN(hi, (int)end) - at);
                if (hi > (int)end) xb += size_px * 0.3f; /* the selected break */
                int32_t y0 = (int32_t)lroundf(top + lh * (float)line), y1 = (int32_t)lroundf(top + lh * (float)(line + 1));
                solid(ctx, clip, (int32_t)lroundf(xa), y0, (int32_t)lroundf(xb), y1, pack(sc));
            }
            if (next <= at) break;
            at = next;
        }
    } else if (caret >= 0 || sel_a != sel_b) { /* text field: selection, caret */
        int32_t base = (int32_t)lroundf(top + (lh - (asc - desc)) * 0.5f);
        int32_t ly0 = base, ly1 = base + (int32_t)lroundf(asc - desc);
        if (sel_a != sel_b) {
            int a = RUI_MIN(sel_a, sel_b), b = RUI_MAX(sel_a, sel_b);
            float xa = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)a);
            float xb = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)b);
            rui_color sc = rui_get_style(ctx, RUI_STYLE_INPUT)->accent.bg;
            solid(ctx, clip, (int32_t)lroundf(xa), ly0, (int32_t)lroundf(xb), ly1, pack(sc));
        }
        if (n->pre_b > n->pre_a && n->pre_b <= tl) { /* composition underline, heavier under the clause in conversion */
            uint32_t uc = pack(n->color);
            int32_t th = RUI_MAX(1, (int32_t)lroundf(ctx->scale)), uy = ly1 - th;
            float xa = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)n->pre_a);
            float xb = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)n->pre_b);
            solid(ctx, clip, (int32_t)lroundf(xa), uy, (int32_t)lroundf(xb), uy + th, uc);
            if (n->pre_tb > n->pre_ta && n->pre_tb <= tl) {
                float ta = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)n->pre_ta);
                float tb = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)n->pre_tb);
                solid(ctx, clip, (int32_t)lroundf(ta), uy - th, (int32_t)lroundf(tb), uy + th, uc);
            }
        }
        if (caret >= 0) {
            float xc = x0 + rui__measure(ctx, font, size_px, n->tracking, n->text, (size_t)caret);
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
            size_t end = rui__wrap_line(ctx, font, n->font_size, n->tracking, n->text, n->text_len, at, RUI_MAX(n->w, n->font_size), &next);
            float lw = rui__measure(ctx, font, size_px, n->tracking, n->text + at, end - at);
            float pen = x0 + (n->text_align == RUI_ALIGN_CENTER ? (avail - lw) * 0.5f : n->text_align == RUI_ALIGN_END ? avail - lw : 0);
            int32_t baseline = (int32_t)lroundf(top + lh * (float)line + (lh - (asc - desc)) * 0.5f + asc);
            if ((float)baseline - asc > (float)clip.y1) break;
            glyph_run(ctx, clip, font, size_px, n->tracking, n->text + at, end - at, pen, baseline, color);
            line++;
            if (next <= at) break;
            at = next;
        }
        return;
    }

    int32_t baseline = (int32_t)lroundf(top + (lh - (asc - desc)) * 0.5f + asc);
    float tw = rui__measure(ctx, font, size_px, n->tracking, n->text, n->text_len);
    if (n->overflow == RUI_TEXT_ELIDE && tw > avail + 0.5f && n->caret < 0) {
        static const char ell[] = "\xE2\x80\xA6"; /* U+2026 */
        const rui_glyph_lookup *g = rui__lookup_glyph(ctx, font, 0x2026);
        const char *e = g->glyph ? ell : "...";
        size_t elen = 3;
        float ew = rui__measure(ctx, font, size_px, n->tracking, e, elen);
        size_t keep = rui__fit_bytes(ctx, font, size_px, n->tracking, n->text, n->text_len, avail - ew);
        while (keep > 0 && n->text[keep - 1] == ' ') keep--;
        float kw = rui__measure(ctx, font, size_px, n->tracking, n->text, keep);
        glyph_run(ctx, clip, font, size_px, n->tracking, n->text, keep, x0, baseline, color);
        glyph_run(ctx, clip, font, size_px, n->tracking, e, elen, x0 + kw, baseline, color);
        return;
    }
    float pen = x0;
    if (tw < avail) pen += n->text_align == RUI_ALIGN_CENTER ? (avail - tw) * 0.5f : n->text_align == RUI_ALIGN_END ? avail - tw : 0;
    glyph_run(ctx, clip, font, size_px, n->tracking, n->text, n->text_len, pen, baseline, color);
}

/* ---- scrollbars ----------------------------------------------------------------------------------------------- */
static void emit_scrollbar(rui_ctx *ctx, const rui_node *n, irect clip) {
    if (n->content_h <= n->h + 0.5f) return;
    rui_state *s = rui__state_peek(ctx, n->id);
    const rui_style *ss = rui_get_style(ctx, RUI_STYLE_SCROLLBAR);
    float hot = s ? s->hot : 0;
    float track = n->h, thumb = RUI_MAX(24.0f, track * n->h / n->content_h);
    float t = n->scroll / RUI_MAX(1.0f, n->content_h - n->h);
    float y = n->y + (track - thumb) * RUI_CLAMP(t, 0.0f, 1.0f);
    float w = (ss->height > 0 ? ss->height : 4.0f) + ss->pad_x * hot, inset = ss->gap;
    irect r = { px(ctx, n->x + n->w - w - inset), px(ctx, y + inset), px(ctx, n->x + n->w - inset), px(ctx, y + thumb - inset) };
    rui_color c = ss->accent.bg;
    c.a = (uint8_t)(ss->accent.bg.a + (ss->hover.bg.a - ss->accent.bg.a) * hot);
    fill_rect(ctx, clip, r, RUI_MIN(px(ctx, ss->radius), (r.x1 - r.x0) / 2), pack(c));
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
    bool shadow = n->shadow.a && n->shadow_blur > 0;
    if (iempty(vis) && !shadow) return;
    int radius = px(ctx, n->radius);
    if (shadow) {
        int blur = RUI_CLAMP(px(ctx, n->shadow_blur), 2, SHADOW_B_MAX), off = px(ctx, n->shadow_y);
        int sr_r = RUI_CLAMP(radius, 0, SHADOW_R_MAX);
        irect sr = { r.x0 - blur, r.y0 - blur + off, r.x1 + blur, r.y1 + blur + off };
        nine(ctx, clip, sr, rui__shadow_sprite(ctx, sr_r, blur), sr_r + blur, pack(n->shadow), true);
    }
    if (n->bg.a) fill_rect(ctx, clip, r, radius, pack(n->bg));
    if (n->border.a && n->border_w > 0) {
        int bw = RUI_MAX(1, px(ctx, n->border_w));
        if (n->border_sides && n->border_sides != 15) stroke_sides(ctx, clip, r, bw, pack(n->border), n->border_sides);
        else stroke_rect(ctx, clip, r, radius, bw, pack(n->border));
    }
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
    if (n->kind == RUI_NODE_CUSTOM && n->paint && !iempty(vis)) {
        ctx->painting = true;
        ctx->paint_clip[0] = vis.x0; ctx->paint_clip[1] = vis.y0; ctx->paint_clip[2] = vis.x1; ctx->paint_clip[3] = vis.y1;
        rui_rect lr = { n->x, n->y, n->w, n->h };
        n->paint(ctx, lr, n->paint_user);
        ctx->painting = false;
    } else if (n->kind == RUI_NODE_IMAGE && n->texture) {
        rui__image_quad(ctx, vis, (float)r.x0, (float)r.y0, (float)r.x1, (float)r.y1, n->texture, n->tex_w, n->tex_h,
                        0, 0, (float)n->tex_w, (float)n->tex_h, pack(n->color));
    }
    if (n->focus_ring) {
        const rui_style *fs = rui_get_style(ctx, RUI_STYLE_FOCUS);
        int g = RUI_MAX(1, px(ctx, fs->border_w)), o = px(ctx, fs->pad_x);
        irect fr = { r.x0 - o, r.y0 - o, r.x1 + o, r.y1 + o };
        if (fs->normal.border.a) stroke_rect(ctx, clip, fr, radius + o, g, pack(fs->normal.border));
    }
}

static void emit_pass(rui_ctx *ctx) {
    ctx->quad_count = 0;
    ctx->quads_dropped = 0;
    ctx->vert_count = ctx->verts_dropped = 0;
    ctx->cmd_count = ctx->cmds_dropped = 0;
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

/* ---- triangles and custom painting ------------------------------------------------------------------------------ */
static void vert(rui_ctx *ctx, float x, float y, float u, float v, uint32_t color) {
    rui_vertex *p = &ctx->verts[ctx->vert_count++];
    p->x = x; p->y = y; p->u = u; p->v = v; p->color = color;
}

/* reserves n vertices in a triangle command; false when out of room (counted) */
static bool tri_begin(rui_ctx *ctx, uint32_t n, uint64_t texture, int tw, int th, irect clip) {
    if (ctx->vert_count + n > ctx->cfg.max_vertices) { ctx->verts_dropped += n; return false; }
    rui_draw_cmd *c = cmd_for(ctx, RUI_CMD_TRIANGLES, texture, tw, th, clip);
    if (!c) return false;
    c->count += n;
    return true;
}

void rui__image_quad(rui_ctx *ctx, irect clip, float x0, float y0, float x1, float y1, uint64_t tex, int tw, int th,
                     float u0, float v0, float u1, float v1, uint32_t color) {
    if (iempty(clip) || x1 <= clip.x0 || x0 >= clip.x1 || y1 <= clip.y0 || y0 >= clip.y1) return;
    if (!tri_begin(ctx, 6, tex, tw, th, clip)) return;
    vert(ctx, x0, y0, u0, v0, color); vert(ctx, x0, y1, u0, v1, color); vert(ctx, x1, y1, u1, v1, color);
    vert(ctx, x0, y0, u0, v0, color); vert(ctx, x1, y1, u1, v1, color); vert(ctx, x1, y0, u1, v0, color);
}

static irect paint_clip(const rui_ctx *ctx) {
    irect c = { ctx->paint_clip[0], ctx->paint_clip[1], ctx->paint_clip[2], ctx->paint_clip[3] };
    return c;
}

static uint32_t with_alpha(uint32_t c, float a) {
    uint32_t al = (uint32_t)((float)(c >> 24) * RUI_CLAMP(a, 0.0f, 1.0f) + 0.5f);
    return (c & 0x00FFFFFFu) | al << 24;
}

/* white texel centre for untextured triangles */
#define WU 1.5f
#define WV 1.5f

void rui_draw_rect(rui_ctx *ctx, rui_rect r, float radius, rui_color color) {
    if (!ctx->painting) return;
    irect ir = { px(ctx, r.x), px(ctx, r.y), px(ctx, r.x + r.w), px(ctx, r.y + r.h) };
    fill_rect(ctx, isect(paint_clip(ctx), paint_clip(ctx)), ir, px(ctx, radius), pack(color));
}

void rui_draw_rect_lines(rui_ctx *ctx, rui_rect r, float radius, float width, rui_color color) {
    if (!ctx->painting) return;
    irect ir = { px(ctx, r.x), px(ctx, r.y), px(ctx, r.x + r.w), px(ctx, r.y + r.h) };
    stroke_rect(ctx, paint_clip(ctx), ir, px(ctx, radius), RUI_MAX(1, px(ctx, width)), pack(color));
}

/* Anti-aliased polyline: a core band of the stroke width plus a one-pixel fringe fading to transparent on each side.
 * Normals at joints are averaged (mitred) and limited so very sharp turns do not spike. */
void rui_draw_polyline(rui_ctx *ctx, const float *xy, int n, float width, rui_color color) {
    if (!ctx->painting || n < 2 || !xy) return;
    const float s = ctx->scale, hw = RUI_MAX(0.5f, width * s * 0.5f - 0.5f), fr = 1.0f;
    uint32_t c = pack(color), c0 = with_alpha(c, 0);
    if (n > 1024) n = 1024;
    float nx[1024], ny[1024];
    for (int i = 0; i < n; i++) { /* per-point averaged normal */
        float ax = 0, ay = 0;
        for (int k = -1; k <= 0; k++) {
            int i0 = i + k, i1 = i + k + 1;
            if (i0 < 0 || i1 >= n) continue;
            float dx = (xy[i1 * 2] - xy[i0 * 2]) * s, dy = (xy[i1 * 2 + 1] - xy[i0 * 2 + 1]) * s, l = sqrtf(dx * dx + dy * dy);
            if (l > 1e-6f) { ax += -dy / l; ay += dx / l; }
        }
        float l2 = ax * ax + ay * ay;
        if (l2 > 1e-6f) {
            float inv = 1.0f / l2; /* miter: normal / cos(half angle) */
            if (inv > 4.0f) inv = 4.0f; /* limit */
            ax *= inv; ay *= inv;
            /* the averaged vector has length 2cos(a/2) when both segments exist: scale back to unit miter */
            if (i > 0 && i < n - 1) { ax *= 2.0f; ay *= 2.0f; }
        }
        nx[i] = ax; ny[i] = ay;
    }
    irect clip = paint_clip(ctx);
    for (int i = 0; i + 1 < n; i++) {
        if (!tri_begin(ctx, 18, 0, 0, 0, clip)) return;
        float ax = xy[i * 2] * s, ay = xy[i * 2 + 1] * s, bx = xy[i * 2 + 2] * s, by = xy[i * 2 + 3] * s;
        float an = hw, af = hw + fr;
        /* inner band a+ a- b- b+ ; outer fringes */
        float ap[2] = { ax + nx[i] * an, ay + ny[i] * an }, am[2] = { ax - nx[i] * an, ay - ny[i] * an };
        float bp[2] = { bx + nx[i + 1] * an, by + ny[i + 1] * an }, bm[2] = { bx - nx[i + 1] * an, by - ny[i + 1] * an };
        float apo[2] = { ax + nx[i] * af, ay + ny[i] * af }, amo[2] = { ax - nx[i] * af, ay - ny[i] * af };
        float bpo[2] = { bx + nx[i + 1] * af, by + ny[i + 1] * af }, bmo[2] = { bx - nx[i + 1] * af, by - ny[i + 1] * af };
        vert(ctx, ap[0], ap[1], WU, WV, c); vert(ctx, am[0], am[1], WU, WV, c); vert(ctx, bm[0], bm[1], WU, WV, c);
        vert(ctx, ap[0], ap[1], WU, WV, c); vert(ctx, bm[0], bm[1], WU, WV, c); vert(ctx, bp[0], bp[1], WU, WV, c);
        vert(ctx, apo[0], apo[1], WU, WV, c0); vert(ctx, ap[0], ap[1], WU, WV, c); vert(ctx, bp[0], bp[1], WU, WV, c);
        vert(ctx, apo[0], apo[1], WU, WV, c0); vert(ctx, bp[0], bp[1], WU, WV, c); vert(ctx, bpo[0], bpo[1], WU, WV, c0);
        vert(ctx, am[0], am[1], WU, WV, c); vert(ctx, amo[0], amo[1], WU, WV, c0); vert(ctx, bmo[0], bmo[1], WU, WV, c0);
        vert(ctx, am[0], am[1], WU, WV, c); vert(ctx, bmo[0], bmo[1], WU, WV, c0); vert(ctx, bm[0], bm[1], WU, WV, c);
    }
}

void rui_draw_line(rui_ctx *ctx, float x0, float y0, float x1, float y1, float width, rui_color color) {
    float p[4] = { x0, y0, x1, y1 };
    rui_draw_polyline(ctx, p, 2, width, color);
}

void rui_draw_area(rui_ctx *ctx, const float *xy, int n, float baseline, rui_color color) {
    if (!ctx->painting || n < 2 || !xy) return;
    const float s = ctx->scale;
    uint32_t c = pack(color);
    irect clip = paint_clip(ctx);
    for (int i = 0; i + 1 < n; i++) {
        if (!tri_begin(ctx, 6, 0, 0, 0, clip)) return;
        float ax = xy[i * 2] * s, ay = xy[i * 2 + 1] * s, bx = xy[i * 2 + 2] * s, by = xy[i * 2 + 3] * s, b = baseline * s;
        vert(ctx, ax, ay, WU, WV, c); vert(ctx, ax, b, WU, WV, c); vert(ctx, bx, b, WU, WV, c);
        vert(ctx, ax, ay, WU, WV, c); vert(ctx, bx, b, WU, WV, c); vert(ctx, bx, by, WU, WV, c);
    }
}

void rui_draw_convex(rui_ctx *ctx, const float *xy, int n, rui_color color) {
    if (!ctx->painting || n < 3 || !xy) return;
    if (n > 512) n = 512;
    const float s = ctx->scale;
    uint32_t c = pack(color), c0 = with_alpha(c, 0);
    irect clip = paint_clip(ctx);
    float cx = 0, cy = 0, area = 0;
    for (int i = 0; i < n; i++) { cx += xy[i * 2]; cy += xy[i * 2 + 1]; }
    cx = cx / (float)n * s; cy = cy / (float)n * s;
    for (int i = 0; i < n; i++) { int j = (i + 1) % n; area += xy[i * 2] * xy[j * 2 + 1] - xy[j * 2] * xy[i * 2 + 1]; }
    float sign = area < 0 ? -1.0f : 1.0f;
    for (int i = 0; i < n; i++) {
        int j = (i + 1) % n;
        float ax = xy[i * 2] * s, ay = xy[i * 2 + 1] * s, bx = xy[j * 2] * s, by = xy[j * 2 + 1] * s;
        float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy);
        if (l < 1e-6f) continue;
        float ox = dy / l * sign, oy = -dx / l * sign; /* outward normal */
        float ix = -ox * 0.5f, iy = -oy * 0.5f;
        if (!tri_begin(ctx, 9, 0, 0, 0, clip)) return;
        vert(ctx, cx, cy, WU, WV, c); vert(ctx, ax + ix, ay + iy, WU, WV, c); vert(ctx, bx + ix, by + iy, WU, WV, c);
        vert(ctx, ax + ix, ay + iy, WU, WV, c); vert(ctx, ax + ox * 0.5f, ay + oy * 0.5f, WU, WV, c0); vert(ctx, bx + ox * 0.5f, by + oy * 0.5f, WU, WV, c0);
        vert(ctx, ax + ix, ay + iy, WU, WV, c); vert(ctx, bx + ox * 0.5f, by + oy * 0.5f, WU, WV, c0); vert(ctx, bx + ix, by + iy, WU, WV, c);
    }
}

void rui_draw_icon(rui_ctx *ctx, rui_rect r, int icon, rui_color color) {
    if (!ctx->painting) return;
    int size = px(ctx, RUI_MIN(r.w, r.h));
    const rui_sprite *sp = rui__icon_sprite(ctx, icon, size);
    if (!sp) return;
    int32_t x = px(ctx, r.x) + (px(ctx, r.w) - sp->w) / 2, y = px(ctx, r.y) + (px(ctx, r.h) - sp->h) / 2;
    quad(ctx, paint_clip(ctx), x, y, x + sp->w, y + sp->h, sp->x, sp->y, sp->x + sp->w, sp->y + sp->h, pack(color));
}

void rui_draw_image(rui_ctx *ctx, rui_rect r, uint64_t texture, int tex_w, int tex_h, rui_rect src, rui_color tint) {
    if (!ctx->painting || !texture) return;
    rui__image_quad(ctx, paint_clip(ctx), r.x * ctx->scale, r.y * ctx->scale, (r.x + r.w) * ctx->scale, (r.y + r.h) * ctx->scale,
                    texture, tex_w, tex_h, src.x, src.y, src.x + src.w, src.y + src.h, pack(tint));
}

void rui_draw_callback(rui_ctx *ctx, rui_rect r, rui_backend_fn fn, void *user) {
    if (!ctx->painting || !fn) return;
    if (ctx->cmd_count >= ctx->cfg.max_cmds) { ctx->cmds_dropped++; return; }
    rui_draw_cmd *c = &ctx->cmds[ctx->cmd_count++];
    memset(c, 0, sizeof *c);
    c->kind = RUI_CMD_CALLBACK;
    c->clip_x0 = ctx->paint_clip[0]; c->clip_y0 = ctx->paint_clip[1]; c->clip_x1 = ctx->paint_clip[2]; c->clip_y1 = ctx->paint_clip[3];
    c->x = r.x * ctx->scale; c->y = r.y * ctx->scale; c->w = r.w * ctx->scale; c->h = r.h * ctx->scale;
    c->fn = fn; c->user = user;
}

void rui_draw_text(rui_ctx *ctx, float x, float y, const char *utf8, const rui_text_style *style) {
    if (!ctx->painting || !utf8) return;
    rui_node tmp;
    memset(&tmp, 0, sizeof tmp);
    tmp.kind = RUI_NODE_TEXT;
    tmp.text = utf8;
    tmp.text_len = (uint32_t)strlen(utf8);
    tmp.font_size = style && style->size > 0 ? style->size : ctx->theme.text_size;
    tmp.font_role = style ? (uint8_t)style->role : 0;
    tmp.font_handle = style ? style->font : RUI_NO_FONT;
    tmp.tracking = style ? style->tracking : 0;
    tmp.line_h = style ? style->line_height : 0;
    tmp.color = style && style->color.a ? style->color : ctx->theme.color[RUI_C_TEXT];
    tmp.overflow = RUI_TEXT_CLIP;
    tmp.caret = -1;
    tmp.x = x; tmp.y = y;
    tmp.w = rui__measure(ctx, rui__font_index(ctx, tmp.font_handle, tmp.font_role), tmp.font_size, tmp.tracking, utf8, tmp.text_len) + 1;
    tmp.h = tmp.font_size * (tmp.line_h > 0 ? tmp.line_h : ctx->theme.line_height);
    tmp.fit_h = tmp.h;
    emit_text(ctx, &tmp, paint_clip(ctx));
}
