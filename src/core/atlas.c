/* One atlas for everything drawn: a white block for solid fills, nine-slice corner sprites for rounded rectangles,
 * rings, shadows, icons, status shapes and glyphs. Shelf packing; the atlas doubles up to atlas_max (texel coordinates
 * stay valid when it grows) and is cleared when full at that size. */
#include "internal.h"

#define WHITE_BLOCK 4

bool rui__glyph_bitmap(rui_ctx *ctx, int font, int glyph, float size_px, float shift_x, uint8_t **out, int *w, int *h,
                       int *ox, int *oy);

static void atlas_clear(rui_ctx *ctx) {
    memset(ctx->atlas, 0, (size_t)ctx->atlas_size * ctx->atlas_size);
    for (int y = 0; y < WHITE_BLOCK; y++) memset(ctx->atlas + (size_t)y * ctx->atlas_size, 255, WHITE_BLOCK);
    ctx->shelf_count = 0;
    ctx->shelf_bottom = WHITE_BLOCK + 1;
    memset(ctx->sprites, 0, sizeof(rui_sprite) * (ctx->sprite_mask + 1));
    ctx->sprite_used = 0;
    ctx->atlas_gen++;
    ctx->dirty_y0 = 0;
    ctx->dirty_y1 = ctx->atlas_size;
}

bool rui__atlas_init(rui_ctx *ctx) {
    ctx->atlas_size = ctx->cfg.atlas_min;
    ctx->atlas = rui__alloc(ctx, (size_t)ctx->atlas_size * ctx->atlas_size);
    ctx->sprites = rui__alloc(ctx, sizeof(rui_sprite) * ctx->cfg.glyph_slots);
    ctx->sprite_mask = ctx->cfg.glyph_slots - 1;
    ctx->raster_scratch_cap = 512 * 512;
    ctx->raster_scratch = rui__alloc(ctx, ctx->raster_scratch_cap);
    ctx->raster_acc = rui__alloc(ctx, sizeof(float) * (RUI_SPRITE_MAX * RUI_SPRITE_MAX + 8));
    if (!ctx->atlas || !ctx->sprites || !ctx->raster_scratch || !ctx->raster_acc) return false;
    atlas_clear(ctx);
    return true;
}

void rui__atlas_free(rui_ctx *ctx) {
    rui__free(ctx, ctx->atlas);
    rui__free(ctx, ctx->sprites);
    rui__free(ctx, ctx->raster_scratch);
    rui__free(ctx, ctx->raster_acc);
    ctx->atlas = NULL;
}

void rui__atlas_frame_begin(rui_ctx *ctx) {
    ctx->rasterized = 0;
    ctx->atlas_full_this_emit = false;
}

static bool atlas_grow(rui_ctx *ctx) {
    uint32_t old = ctx->atlas_size, nsz = old * 2;
    if (nsz > ctx->cfg.atlas_max) return false;
    uint8_t *n = ctx->cfg.alloc((size_t)nsz * nsz, ctx->cfg.alloc_user);
    if (!n) return false;
    memset(n, 0, (size_t)nsz * nsz);
    for (uint32_t y = 0; y < old; y++) memcpy(n + (size_t)y * nsz, ctx->atlas + (size_t)y * old, old);
    ctx->reserved += (size_t)nsz * nsz;
    ctx->reserved -= (size_t)old * old;
    ctx->cfg.free(ctx->atlas, ctx->cfg.alloc_user);
    ctx->atlas = n;
    ctx->atlas_size = nsz;
    ctx->atlas_gen++;          /* backend recreates the texture */
    ctx->dirty_y0 = 0;
    ctx->dirty_y1 = nsz;
    return true;
}

/* Finds room for w x h (plus a 1-texel gap). Returns false when the atlas is full at its largest size. */
static bool atlas_alloc(rui_ctx *ctx, int w, int h, uint16_t *ox, uint16_t *oy) {
    int pw = w + 1, ph = h + 1;
    for (;;) {
        int best = -1;
        for (int i = 0; i < ctx->shelf_count; i++) {
            rui_shelf *s = &ctx->shelves[i];
            if (s->h >= ph && s->h <= ph + ph / 3 + 2 && (uint32_t)(s->x + pw) <= ctx->atlas_size) {
                if (best < 0 || s->h < ctx->shelves[best].h) best = i;
            }
        }
        if (best >= 0) {
            rui_shelf *s = &ctx->shelves[best];
            *ox = s->x; *oy = s->y;
            s->x = (uint16_t)(s->x + pw);
            return true;
        }
        /* new shelf; the first one starts right of the white block */
        if ((uint32_t)(ctx->shelf_bottom + ph) <= ctx->atlas_size && ctx->shelf_count < (int)(sizeof ctx->shelves / sizeof ctx->shelves[0])
            && (uint32_t)pw <= ctx->atlas_size) {
            rui_shelf *s = &ctx->shelves[ctx->shelf_count++];
            s->y = ctx->shelf_bottom; s->h = (uint16_t)ph; s->x = 0;
            ctx->shelf_bottom = (uint16_t)(ctx->shelf_bottom + ph);
            continue;
        }
        if (!atlas_grow(ctx)) return false;
    }
}

static void mark_dirty(rui_ctx *ctx, uint32_t y0, uint32_t y1) {
    if (ctx->dirty_y1 <= ctx->dirty_y0) { ctx->dirty_y0 = y0; ctx->dirty_y1 = y1; return; }
    if (y0 < ctx->dirty_y0) ctx->dirty_y0 = y0;
    if (y1 > ctx->dirty_y1) ctx->dirty_y1 = y1;
}

static void blit(rui_ctx *ctx, const uint8_t *cov, int w, int h, uint16_t x, uint16_t y) {
    for (int row = 0; row < h; row++) {
        memcpy(ctx->atlas + ((size_t)y + (size_t)row) * ctx->atlas_size + x, cov + (size_t)row * (size_t)w, (size_t)w);
    }
    mark_dirty(ctx, y, (uint32_t)y + (uint32_t)h);
}

static rui_sprite *sprite_find(rui_ctx *ctx, uint64_t key, bool *found) {
    uint32_t mask = ctx->sprite_mask;
    uint32_t i = (uint32_t)(key ^ (key >> 29) ^ (key >> 47)) * 2654435761u & mask;
    for (;;) {
        rui_sprite *s = &ctx->sprites[i];
        if (s->key == key) { *found = true; return s; }
        if (!s->key) { *found = false; return s; }
        i = (i + 1) & mask;
    }
}

/* Inserts a coverage bitmap. NULL (and atlas_full_this_emit set) when there is no room. */
static const rui_sprite *sprite_store(rui_ctx *ctx, uint64_t key, const uint8_t *cov, int w, int h, int ox, int oy) {
    if ((ctx->sprite_used + 1) * 4 > (ctx->sprite_mask + 1) * 3) { ctx->atlas_full_this_emit = true; return NULL; }
    uint16_t ax = 0, ay = 0;
    if (w > 0 && h > 0) {
        if (!atlas_alloc(ctx, w, h, &ax, &ay)) { ctx->atlas_full_this_emit = true; return NULL; }
        blit(ctx, cov, w, h, ax, ay);
    }
    bool found;
    rui_sprite *s = sprite_find(ctx, key, &found);
    s->key = key;
    s->x = ax; s->y = ay; s->w = (uint16_t)w; s->h = (uint16_t)h;
    s->ox = (int16_t)ox; s->oy = (int16_t)oy;
    s->used_frame = ctx->frame;
    ctx->sprite_used++;
    ctx->rasterized++;
    return s;
}

/* Cached sprites stay usable after the atlas filled up this pass; only new insertions stop. */
static const rui_sprite *sprite_get(rui_ctx *ctx, uint64_t key) {
    bool found;
    rui_sprite *s = sprite_find(ctx, key, &found);
    if (!found) return NULL;
    s->used_frame = ctx->frame;
    return s;
}

static uint64_t make_key(unsigned kind, uint64_t a, uint64_t b, uint64_t c) {
    return ((uint64_t)kind << 60) | ((a & 0xFFFFF) << 36) | ((b & 0xFFFFF) << 16) | (c & 0xFFFF);
}

/* ---- sprites -------------------------------------------------------------------------------------------------- */
const rui_sprite *rui__glyph_sprite(rui_ctx *ctx, int font, int glyph, float size_px, int phase) {
    uint32_t q = (uint32_t)lroundf(size_px * 4.0f);
    /* key: glyph (20 bits) | font (4 bits) and phase (2 bits) | size in quarter pixels (14 bits) */
    uint64_t key = make_key(RUI_SPR_GLYPH, (uint64_t)glyph, (uint64_t)font | ((uint64_t)(phase & 3) << 8), q);
    const rui_sprite *s = sprite_get(ctx, key);
    if (s || ctx->atlas_full_this_emit) return s;
    uint8_t *bmp = NULL;
    int w, h, ox, oy;
    if (!rui__glyph_bitmap(ctx, font, glyph, (float)q / 4.0f, (float)(phase & 3) * 0.25f, &bmp, &w, &h, &ox, &oy)) return NULL;
    return sprite_store(ctx, key, bmp, w, h, ox, oy);
}

static void rrect_poly(rui_pt *p, int *n, float x0, float y0, float x1, float y1, float r) {
    int k = 0;
    if (r <= 0.01f) {
        p[k++] = (rui_pt){ x0, y0 }; p[k++] = (rui_pt){ x1, y0 }; p[k++] = (rui_pt){ x1, y1 }; p[k++] = (rui_pt){ x0, y1 };
        *n = k; return;
    }
    int seg = RUI_CLAMP((int)(r * 1.1f) + 4, 4, 24);
    const float cx[4] = { x1 - r, x1 - r, x0 + r, x0 + r }, cy[4] = { y0 + r, y1 - r, y1 - r, y0 + r };
    const float a0[4] = { -1.5707963f, 0.0f, 1.5707963f, 3.14159265f };
    for (int c = 0; c < 4; c++)
        for (int i = 0; i <= seg; i++) {
            float t = a0[c] + 1.5707963f * (float)i / (float)seg;
            p[k++] = (rui_pt){ cx[c] + cosf(t) * r, cy[c] + sinf(t) * r };
        }
    *n = k;
}

static void reverse(rui_pt *p, int n) { for (int i = 0; i < n / 2; i++) { rui_pt t = p[i]; p[i] = p[n - 1 - i]; p[n - 1 - i] = t; } }

const rui_sprite *rui__fill_sprite(rui_ctx *ctx, int r) {
    r = RUI_CLAMP(r, 1, RUI_SPRITE_MAX / 2 - 1);
    uint64_t key = make_key(RUI_SPR_FILL, (uint64_t)r, 0, 0);
    const rui_sprite *s = sprite_get(ctx, key);
    if (s || ctx->atlas_full_this_emit) return s;
    int size = 2 * r + 1, n;
    rui_pt pts[128];
    rrect_poly(pts, &n, 0, 0, (float)size, (float)size, (float)r);
    rui__raster_polys(ctx->raster_acc, ctx->raster_scratch, size, size, pts, &n, 1);
    return sprite_store(ctx, key, ctx->raster_scratch, size, size, r, r);
}

const rui_sprite *rui__ring_sprite(rui_ctx *ctx, int r, int bw) {
    r = RUI_CLAMP(r, 0, RUI_SPRITE_MAX / 2 - 2);
    bw = RUI_CLAMP(bw, 1, RUI_SPRITE_MAX / 4);
    uint64_t key = make_key(RUI_SPR_RING, (uint64_t)r, (uint64_t)bw, 0);
    const rui_sprite *s = sprite_get(ctx, key);
    if (s || ctx->atlas_full_this_emit) return s;
    int c = RUI_MAX(r, bw), size = 2 * c + 1, n0, n1;
    rui_pt pts[256];
    rrect_poly(pts, &n0, 0, 0, (float)size, (float)size, (float)r);
    rrect_poly(pts + n0, &n1, (float)bw, (float)bw, (float)(size - bw), (float)(size - bw), (float)RUI_MAX(0, r - bw));
    reverse(pts + n0, n1); /* the inner outline is a hole */
    int counts[2] = { n0, n1 };
    rui__raster_polys(ctx->raster_acc, ctx->raster_scratch, size, size, pts, counts, 2);
    return sprite_store(ctx, key, ctx->raster_scratch, size, size, c, c);
}

const rui_sprite *rui__shadow_sprite(rui_ctx *ctx, int r, int blur) {
    r = RUI_CLAMP(r, 0, 32);
    blur = RUI_CLAMP(blur, 1, 48);
    uint64_t key = make_key(RUI_SPR_SHADOW, (uint64_t)r, (uint64_t)blur, 0);
    const rui_sprite *s = sprite_get(ctx, key);
    if (s || ctx->atlas_full_this_emit) return s;
    int c = r + blur, size = 2 * c + 1, n;
    rui_pt pts[128];
    rrect_poly(pts, &n, (float)blur, (float)blur, (float)(size - blur), (float)(size - blur), (float)r);
    uint8_t *img = ctx->raster_scratch;
    rui__raster_polys(ctx->raster_acc, img, size, size, pts, &n, 1);
    /* three box blurs approximate a gaussian; the float accumulator is free again and serves as scratch */
    float *tmp = ctx->raster_acc;
    int rad = RUI_MAX(1, blur / 2);
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                int sum = 0, cnt = 0;
                for (int k = -rad; k <= rad; k++) { int xx = x + k; if (xx >= 0 && xx < size) sum += img[y * size + xx]; cnt++; }
                tmp[y * size + x] = (float)sum / (float)cnt;
            }
        for (int y = 0; y < size; y++)
            for (int x = 0; x < size; x++) {
                float sum = 0; int cnt = 0;
                for (int k = -rad; k <= rad; k++) { int yy = y + k; if (yy >= 0 && yy < size) sum += tmp[yy * size + x]; cnt++; }
                img[y * size + x] = (uint8_t)(sum / (float)cnt + 0.5f);
            }
    }
    return sprite_store(ctx, key, img, size, size, c, c);
}

static const rui_sprite *poly_sprite(rui_ctx *ctx, unsigned kind, int which, int size_px) {
    size_px = RUI_CLAMP(size_px, 4, RUI_SPRITE_MAX);
    uint64_t key = make_key(kind, (uint64_t)which, (uint64_t)size_px, 0);
    const rui_sprite *s = sprite_get(ctx, key);
    if (s || ctx->atlas_full_this_emit) return s;
    rui_pt pts[4096];
    int counts[160];
    int np;
    rui_pt *pp = pts;
    int *cp = counts;
    if (kind == RUI_SPR_ICON && which >= RUI_ICON_COUNT) { /* application icon: larger heap scratch */
        pp = ctx->icon_raster_pts; cp = ctx->icon_raster_counts;
        np = rui__custom_icon_polys(ctx, which, pp, cp, RUI_ICON_RASTER_PTS, RUI_ICON_RASTER_POLYS, (float)size_px);
    } else {
        np = kind == RUI_SPR_ICON ? rui__icon_polys(which, pts, counts, 4096, 160, (float)size_px)
                                  : rui__shape_polys(which, pts, counts, 4096, 160, (float)size_px);
    }
    if (np < 0) return NULL;
    rui__raster_polys(ctx->raster_acc, ctx->raster_scratch, size_px, size_px, pp, cp, np);
    return sprite_store(ctx, key, ctx->raster_scratch, size_px, size_px, 0, 0);
}

const rui_sprite *rui__icon_sprite(rui_ctx *ctx, int icon, int size_px) { return poly_sprite(ctx, RUI_SPR_ICON, icon, size_px); }
const rui_sprite *rui__shape_sprite(rui_ctx *ctx, int shape, int size_px) { return poly_sprite(ctx, RUI_SPR_SHAPE, shape, size_px); }

/* Called by emit when an emit pass ran out of atlas room: start over with an empty atlas. */
void rui__atlas_reset(rui_ctx *ctx);
void rui__atlas_reset(rui_ctx *ctx) {
    atlas_clear(ctx);
    ctx->atlas_resets++;
    ctx->atlas_full_this_emit = false;
}
