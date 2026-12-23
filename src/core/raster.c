/* Anti-aliased polygon coverage by signed-area accumulation: each edge adds its exact area contribution to the cells it
 * crosses, and a running sum over the buffer yields coverage. Overlapping polygons of the same orientation saturate
 * (union); opposite orientation cancels (holes). Same technique as font-rs; written for this library. */
#include "internal.h"

static void line(float *acc, int w, int h, rui_pt p0, rui_pt p1) {
    if (p0.y == p1.y) return;
    float dir = 1.0f;
    if (p0.y > p1.y) { rui_pt t = p0; p0 = p1; p1 = t; dir = -1.0f; }
    float dxdy = (p1.x - p0.x) / (p1.y - p0.y);
    float x = p0.x;
    int y0 = (int)p0.y;
    if (p0.y < 0) { x -= p0.y * dxdy; y0 = 0; }
    int yend = (int)ceilf(p1.y);
    if (yend > h) yend = h;
    for (int y = y0; y < yend; y++) {
        int ls = y * w;
        float dy = RUI_MIN((float)(y + 1), p1.y) - RUI_MAX((float)y, p0.y);
        float xnext = x + dxdy * dy;
        float d = dy * dir;
        float x0 = x < xnext ? x : xnext, x1 = x < xnext ? xnext : x;
        float x0floor = floorf(x0);
        int x0i = (int)x0floor;
        float x1ceil = ceilf(x1);
        int x1i = (int)x1ceil;
        if (x1i <= x0i + 1) {
            float xmf = 0.5f * (x + xnext) - x0floor;
            acc[ls + x0i] += d - d * xmf;
            acc[ls + x0i + 1] += d * xmf;
        } else {
            float s = 1.0f / (x1 - x0);
            float x0f = x0 - x0floor;
            float a0 = 0.5f * s * (1.0f - x0f) * (1.0f - x0f);
            float x1f = x1 - x1ceil + 1.0f;
            float am = 0.5f * s * x1f * x1f;
            acc[ls + x0i] += d * a0;
            if (x1i == x0i + 2) {
                acc[ls + x0i + 1] += d * (1.0f - a0 - am);
            } else {
                float a1 = s * (1.5f - x0f);
                acc[ls + x0i + 1] += d * (a1 - a0);
                for (int xi = x0i + 2; xi < x1i - 1; xi++) acc[ls + xi] += d * s;
                float a2 = a1 + (float)(x1i - x0i - 3) * s;
                acc[ls + x1i - 1] += d * (1.0f - a2 - am);
            }
            acc[ls + x1i] += d * am;
        }
        x = xnext;
    }
}

void rui__raster_polys(float *acc, uint8_t *dst, int w, int h, const rui_pt *pts, const int *counts, int npolys) {
    size_t cells = (size_t)w * (size_t)h;
    memset(acc, 0, sizeof(float) * (cells + 4));
    const float maxx = (float)w - 0.001f, maxy = (float)h;
    for (int p = 0, base = 0; p < npolys; base += counts[p], p++) {
        for (int i = 0; i < counts[p]; i++) {
            rui_pt a = pts[base + i], b = pts[base + (i + 1) % counts[p]];
            a.x = RUI_CLAMP(a.x, 0.0f, maxx); b.x = RUI_CLAMP(b.x, 0.0f, maxx);
            a.y = RUI_CLAMP(a.y, 0.0f, maxy); b.y = RUI_CLAMP(b.y, 0.0f, maxy);
            line(acc, w, h, a, b);
        }
    }
    float sum = 0;
    for (size_t i = 0; i < cells; i++) {
        sum += acc[i];
        float c = fabsf(sum);
        dst[i] = (uint8_t)(c >= 1.0f ? 255 : (int)(c * 255.0f + 0.5f));
    }
}
