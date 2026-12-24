#include "swr.h"

#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include "stb_image_write.h"
#include "stb_image.h"

#define SWR_MIN(a, b) ((a) < (b) ? (a) : (b))
#define SWR_MAX(a, b) ((a) > (b) ? (a) : (b))

/* Triangles with per-vertex colour (alpha fringes); texture sampled only for the atlas (application textures draw as
 * their tint, which is enough for layout tests). Pixel centres, top-left fill convention approximated by >= 0. */
static void swr_triangles(swr_image *img, const rui_draw_list *dl, const rui_draw_cmd *cmd) {
    for (uint32_t t = cmd->first; t + 2 < cmd->first + cmd->count; t += 3) {
        const rui_vertex *v = &dl->vertices[t];
        float minx = v[0].x, maxx = v[0].x, miny = v[0].y, maxy = v[0].y;
        for (int k = 1; k < 3; k++) {
            minx = SWR_MIN(minx, v[k].x); maxx = SWR_MAX(maxx, v[k].x);
            miny = SWR_MIN(miny, v[k].y); maxy = SWR_MAX(maxy, v[k].y);
        }
        int x0 = SWR_MAX((int)minx, SWR_MAX(cmd->clip_x0, 0)), y0 = SWR_MAX((int)miny, SWR_MAX(cmd->clip_y0, 0));
        int x1 = SWR_MIN((int)maxx + 1, SWR_MIN(cmd->clip_x1, img->w)), y1 = SWR_MIN((int)maxy + 1, SWR_MIN(cmd->clip_y1, img->h));
        float area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
        if (area == 0) continue;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++) {
                float px = (float)x + 0.5f, py = (float)y + 0.5f;
                float w0 = ((v[1].x - px) * (v[2].y - py) - (v[2].x - px) * (v[1].y - py)) / area;
                float w1 = ((v[2].x - px) * (v[0].y - py) - (v[0].x - px) * (v[2].y - py)) / area;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float ch[4];
                for (int c = 0; c < 4; c++)
                    ch[c] = w0 * (float)((v[0].color >> (8 * c)) & 255) + w1 * (float)((v[1].color >> (8 * c)) & 255) +
                            w2 * (float)((v[2].color >> (8 * c)) & 255);
                unsigned a = (unsigned)(ch[3] + 0.5f);
                if (!cmd->texture) {
                    float u = w0 * v[0].u + w1 * v[1].u + w2 * v[2].u, vv = w0 * v[0].v + w1 * v[1].v + w2 * v[2].v;
                    uint32_t ui = (uint32_t)u, vi = (uint32_t)vv;
                    if (ui < dl->atlas_size && vi < dl->atlas_size) a = a * dl->atlas_pixels[(size_t)vi * dl->atlas_size + ui] / 255;
                }
                if (!a) continue;
                uint8_t *d = img->rgba + ((size_t)y * (size_t)img->w + (size_t)x) * 4;
                for (int c = 0; c < 3; c++) d[c] = (uint8_t)(((unsigned)(ch[c] + 0.5f) * a + d[c] * (255 - a) + 127) / 255);
            }
    }
}

void swr_render(swr_image *img, const rui_draw_list *dl) {
    int w = (int)dl->width_px, h = (int)dl->height_px;
    if (img->w != w || img->h != h || !img->rgba) {
        free(img->rgba);
        img->rgba = malloc((size_t)w * (size_t)h * 4);
        img->w = w; img->h = h;
    }
    for (int i = 0; i < w * h; i++) {
        img->rgba[i * 4 + 0] = dl->clear.r; img->rgba[i * 4 + 1] = dl->clear.g;
        img->rgba[i * 4 + 2] = dl->clear.b; img->rgba[i * 4 + 3] = 255;
    }
    const uint32_t as = dl->atlas_size;
    for (uint32_t ci = 0; ci < dl->cmd_count; ci++) {
    const rui_draw_cmd *cmd = &dl->cmds[ci];
    if (cmd->kind == RUI_CMD_TRIANGLES) { swr_triangles(img, dl, cmd); continue; }
    if (cmd->kind != RUI_CMD_QUADS) continue;
    for (uint32_t k = cmd->first; k < cmd->first + cmd->count; k++) {
        const rui_quad *q = &dl->quads[k];
        int x0 = (int)q->x0, y0 = (int)q->y0, x1 = (int)q->x1, y1 = (int)q->y1;
        float du = (float)(q->u1 - q->u0) / (float)(x1 - x0), dv = (float)(q->v1 - q->v0) / (float)(y1 - y0);
        unsigned cr = q->color & 255, cg = (q->color >> 8) & 255, cb = (q->color >> 16) & 255, ca = q->color >> 24;
        for (int y = y0 < 0 ? 0 : y0; y < y1 && y < h; y++) {
            uint32_t v = (uint32_t)((float)q->v0 + ((float)(y - y0) + 0.5f) * dv);
            if (v >= as) v = as - 1;
            for (int x = x0 < 0 ? 0 : x0; x < x1 && x < w; x++) {
                uint32_t u = (uint32_t)((float)q->u0 + ((float)(x - x0) + 0.5f) * du);
                if (u >= as) u = as - 1;
                unsigned cov = dl->atlas_pixels[(size_t)v * as + u];
                unsigned a = cov * ca / 255;
                if (!a) continue;
                uint8_t *d = img->rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
                d[0] = (uint8_t)((cr * a + d[0] * (255 - a) + 127) / 255);
                d[1] = (uint8_t)((cg * a + d[1] * (255 - a) + 127) / 255);
                d[2] = (uint8_t)((cb * a + d[2] * (255 - a) + 127) / 255);
            }
        }
    }
    }
}

void swr_free(swr_image *img) { free(img->rgba); img->rgba = NULL; img->w = img->h = 0; }

int swr_write_png(const swr_image *img, const char *path) {
    return stbi_write_png(path, img->w, img->h, 4, img->rgba, img->w * 4) ? 0 : -1;
}

int swr_read_png(swr_image *img, const char *path) {
    int w, h, n;
    unsigned char *p = stbi_load(path, &w, &h, &n, 4);
    if (!p) return -1;
    free(img->rgba);
    img->rgba = malloc((size_t)w * (size_t)h * 4);
    memcpy(img->rgba, p, (size_t)w * (size_t)h * 4);
    stbi_image_free(p);
    img->w = w; img->h = h;
    return 0;
}
