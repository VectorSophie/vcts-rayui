/* Draws a rui_draw_list with rlgl: one texture (the atlas), quads only, no scissor. rlgl batches the quads and splits
 * the batch only when its vertex buffer fills, so a typical frame is one draw call. */
#include "rl_internal.h"

#include "raylib.h"
#include "rlgl.h"

static Texture2D g_tex;
static uint32_t  g_gen, g_size;
static bool      g_have;

void rui__rl_reset(void) { g_have = false; g_gen = 0; g_size = 0; }

void rui__rl_release(void) {
    if (g_have) UnloadTexture(g_tex);
    rui__rl_reset();
}

static void upload(const rui_draw_list *dl, rui_window_stats *st) {
    if (!g_have || g_gen != dl->atlas_generation || g_size != dl->atlas_size) {
        if (g_have) UnloadTexture(g_tex);
        Image img = { (void *)dl->atlas_pixels, (int)dl->atlas_size, (int)dl->atlas_size, 1, PIXELFORMAT_UNCOMPRESSED_GRAY_ALPHA };
        g_tex = LoadTextureFromImage(img);
        SetTextureFilter(g_tex, TEXTURE_FILTER_POINT); /* quads are pixel-aligned: sample texels exactly */
        g_have = g_tex.id != 0;
        g_gen = dl->atlas_generation;
        g_size = dl->atlas_size;
        st->atlas_uploads++;
        return;
    }
    if (dl->dirty_y1 > dl->dirty_y0) {
        Rectangle r = { 0, (float)dl->dirty_y0, (float)dl->atlas_size, (float)(dl->dirty_y1 - dl->dirty_y0) };
        UpdateTextureRec(g_tex, r, dl->atlas_pixels + (size_t)dl->dirty_y0 * dl->atlas_size * 2);
        st->atlas_row_uploads += dl->dirty_y1 - dl->dirty_y0;
    }
}

void rui__rl_draw(const rui_draw_list *dl, rui_window_stats *st) {
    BeginDrawing();
    ClearBackground((Color){ dl->clear.r, dl->clear.g, dl->clear.b, 255 });
    upload(dl, st);
    if (!g_have) return;
    const float inv = 1.0f / (float)dl->atlas_size;
    rlSetTexture(g_tex.id);
    rlBegin(RL_QUADS);
    for (uint32_t i = 0; i < dl->quad_count; i++) {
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
}

void rui__rl_screenshot(const char *path) {
    rlDrawRenderBatchActive();
    Image img = LoadImageFromScreen();
    ExportImage(img, path);
    UnloadImage(img);
}
