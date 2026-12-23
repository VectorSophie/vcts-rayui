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
    for (uint32_t k = 0; k < dl->quad_count; k++) {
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
                unsigned cov = dl->atlas_pixels[((size_t)v * as + u) * 2 + 1];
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
