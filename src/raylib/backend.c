/* Draws a rui_draw_list with rlgl: one texture (the atlas), quads only, no scissor. rlgl batches the quads and splits
 * the batch only when its vertex buffer fills, so a typical frame is one draw call. */
#include "rl_internal.h"

#include "raylib.h"
#include "rlgl.h"

#include <stdlib.h>

static Texture2D g_tex;
static uint32_t  g_gen, g_size;
static bool      g_have;
static bool      g_swizzle;     /* GL 3.3: sample the single-channel atlas as (1,1,1,coverage) */
static uint8_t  *g_expand;      /* fallback without the shader: luminance-alpha staging copy */
static uint32_t  g_pend_y0 = UINT32_MAX, g_pend_y1; /* atlas rows changed by frames built but not drawn */
static size_t    g_expand_cap;

/* GL 1.1 entry points, exported by libGL and opengl32 themselves: no loader needed for these two. A custom shader
 * would also work but costs a compile on the first frame (measured +34 ms to first frame on Mesa llvmpipe). */
#if defined(_WIN32)
#define RUI_GLAPI __stdcall
#else
#define RUI_GLAPI
#endif
extern void RUI_GLAPI glBindTexture(unsigned int target, unsigned int texture);
extern void RUI_GLAPI glTexParameteriv(unsigned int target, unsigned int pname, const int *params);
#define RUI_GL_TEXTURE_2D 0x0DE1
#define RUI_GL_TEXTURE_SWIZZLE_RGBA 0x8E46
#define RUI_GL_ONE 1
#define RUI_GL_RED 0x1903

void rui__rl_reset(void) { g_have = false; g_gen = 0; g_size = 0; g_pend_y0 = UINT32_MAX; g_pend_y1 = 0; }

/* A frame was built but not drawn (hidden, minimized or unchanged window): its atlas rows still need uploading. */
void rui__rl_skip(const rui_draw_list *dl) {
    if (dl->dirty_y1 <= dl->dirty_y0) return;
    if (dl->dirty_y0 < g_pend_y0) g_pend_y0 = dl->dirty_y0;
    if (dl->dirty_y1 > g_pend_y1) g_pend_y1 = dl->dirty_y1;
}

void rui__rl_release(void) {
    if (g_have) UnloadTexture(g_tex);
    free(g_expand);
    g_expand = NULL;
    g_expand_cap = 0;
    rui__rl_reset();
}

static const void *expand_rows(const uint8_t *src, uint32_t width, uint32_t rows) {
    size_t need = (size_t)width * rows * 2;
    if (need > g_expand_cap) {
        uint8_t *n = realloc(g_expand, need);
        if (!n) return NULL;
        g_expand = n;
        g_expand_cap = need;
    }
    for (size_t i = 0; i < (size_t)width * rows; i++) { g_expand[i * 2] = 255; g_expand[i * 2 + 1] = src[i]; }
    return g_expand;
}

static void upload(const rui_draw_list *dl, rui_window_stats *st) {
    g_swizzle = rlGetVersion() == RL_OPENGL_33 || rlGetVersion() == RL_OPENGL_43; /* desktop GL: swizzle is core */
    if (!g_have || g_gen != dl->atlas_generation || g_size != dl->atlas_size) {
        if (g_have) UnloadTexture(g_tex);
        const void *px = g_swizzle ? (const void *)dl->atlas_pixels : expand_rows(dl->atlas_pixels, dl->atlas_size, dl->atlas_size);
        if (!px) { g_have = false; return; }
        Image img = { (void *)px, (int)dl->atlas_size, (int)dl->atlas_size, 1,
                      g_swizzle ? PIXELFORMAT_UNCOMPRESSED_GRAYSCALE : PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA };
        g_tex = LoadTextureFromImage(img);
        SetTextureFilter(g_tex, TEXTURE_FILTER_POINT); /* quads are pixel-aligned: sample texels exactly */
        if (g_swizzle && g_tex.id) { /* raylib swizzles GRAYSCALE to (R,R,R,1); we want white with alpha = R */
            const int sw[4] = { RUI_GL_ONE, RUI_GL_ONE, RUI_GL_ONE, RUI_GL_RED };
            glBindTexture(RUI_GL_TEXTURE_2D, g_tex.id);
            glTexParameteriv(RUI_GL_TEXTURE_2D, RUI_GL_TEXTURE_SWIZZLE_RGBA, sw);
            glBindTexture(RUI_GL_TEXTURE_2D, 0);
        }
        g_have = g_tex.id != 0;
        g_pend_y0 = UINT32_MAX; g_pend_y1 = 0;
        g_gen = dl->atlas_generation;
        g_size = dl->atlas_size;
        st->atlas_uploads++;
        return;
    }
    uint32_t y0 = dl->dirty_y0 < g_pend_y0 ? dl->dirty_y0 : g_pend_y0;
    uint32_t y1 = dl->dirty_y1 > g_pend_y1 ? dl->dirty_y1 : g_pend_y1;
    if (dl->dirty_y1 <= dl->dirty_y0) { y0 = g_pend_y0; y1 = g_pend_y1; }
    if (y1 > dl->atlas_size) y1 = dl->atlas_size;
    if (y1 > y0) {
        uint32_t rows = y1 - y0;
        Rectangle r = { 0, (float)y0, (float)dl->atlas_size, (float)rows };
        const uint8_t *src = dl->atlas_pixels + (size_t)y0 * dl->atlas_size;
        const void *px = g_swizzle ? (const void *)src : expand_rows(src, dl->atlas_size, rows);
        if (px) UpdateTextureRec(g_tex, r, px);
        st->atlas_row_uploads += rows;
    }
    g_pend_y0 = UINT32_MAX; g_pend_y1 = 0;
}

void rui__rl_draw(const rui_draw_list *dl, rui_window_stats *st) {
    BeginDrawing();
    ClearBackground((Color){ dl->clear.r, dl->clear.g, dl->clear.b, 255 });
    upload(dl, st);
    if (!g_have) return;
    const float inv = 1.0f / (float)dl->atlas_size;
    for (uint32_t ci = 0; ci < dl->cmd_count; ci++) {
        const rui_draw_cmd *c = &dl->cmds[ci];
        if (c->kind == RUI_CMD_QUADS) {
            rlSetTexture(g_tex.id);
            rlBegin(RL_QUADS);
            for (uint32_t i = c->first; i < c->first + c->count; i++) {
                const rui_quad *q = &dl->quads[i];
                unsigned char r = (unsigned char)(q->color), g = (unsigned char)(q->color >> 8),
                              b = (unsigned char)(q->color >> 16), a = (unsigned char)(q->color >> 24);
                float u0 = q->u0 * inv, v0 = q->v0 * inv, u1 = q->u1 * inv, v1 = q->v1 * inv;
                rlColor4ub(r, g, b, a);
                rlTexCoord2f(u0, v0); rlVertex2f(q->x0, q->y0);
                rlTexCoord2f(u0, v1); rlVertex2f(q->x0, q->y1);
                rlTexCoord2f(u1, v1); rlVertex2f(q->x1, q->y1);
                rlTexCoord2f(u1, v0); rlVertex2f(q->x1, q->y0);
            }
            rlEnd();
            rlSetTexture(0);
        } else if (c->kind == RUI_CMD_TRIANGLES) {
            /* custom paths and application textures: GPU scissor instead of CPU clipping */
            BeginScissorMode(c->clip_x0, c->clip_y0, c->clip_x1 - c->clip_x0, c->clip_y1 - c->clip_y0); /* flushes */
            rlDisableBackfaceCulling(); /* raylib culls clockwise triangles; paths come in either winding */
            unsigned int tex = c->texture ? (unsigned int)c->texture : g_tex.id;
            float iu = c->texture ? 1.0f / (float)(c->tex_w ? c->tex_w : 1) : inv;
            float iv = c->texture ? 1.0f / (float)(c->tex_h ? c->tex_h : 1) : inv;
            rlSetTexture(tex);
            rlBegin(RL_TRIANGLES);
            for (uint32_t i = c->first; i < c->first + c->count; i++) {
                const rui_vertex *v = &dl->vertices[i];
                rlColor4ub((unsigned char)v->color, (unsigned char)(v->color >> 8), (unsigned char)(v->color >> 16),
                           (unsigned char)(v->color >> 24));
                rlTexCoord2f(v->u * iu, v->v * iv);
                rlVertex2f(v->x, v->y);
            }
            rlEnd();
            rlSetTexture(0);
            EndScissorMode(); /* flushes, with culling still off */
            rlEnableBackfaceCulling();
        } else if (c->kind == RUI_CMD_CALLBACK && c->fn) {
            rlDrawRenderBatchActive();
            BeginScissorMode(c->clip_x0, c->clip_y0, c->clip_x1 - c->clip_x0, c->clip_y1 - c->clip_y0);
            c->fn(c, c->user);
            rlDrawRenderBatchActive();
            EndScissorMode();
        }
    }
}

bool rui__rl_screenshot(const char *path) {
    rlDrawRenderBatchActive();
    /* not LoadImageFromScreen: it multiplies by the DPI scale, which is wrong without FLAG_WINDOW_HIGHDPI */
    int w = GetRenderWidth(), h = GetRenderHeight();
    unsigned char *px = rlReadScreenPixels(w, h);
    if (!px) return false;
    Image img = { px, w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    bool ok = ExportImage(img, path);
    UnloadImage(img); /* frees px (allocated with RL_MALLOC by rlReadScreenPixels) */
    return ok;
}
