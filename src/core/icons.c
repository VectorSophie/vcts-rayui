/* Icon and status-shape geometry. Icons are drawn on a 16-unit grid with 1.5-unit strokes, round caps and joins, so
 * they share one weight and rhythm; strokes become polygons (segment quads plus joint discs) rasterized in raster.c. */
#include "internal.h"

typedef struct {
    rui_pt *pts; int *counts;
    int max_pts, max_polys, np, npoly;
    float k;          /* pixels per design unit */
    float stroke;     /* design units */
    bool overflow;
} builder;

static float poly_area(const rui_pt *p, int n) {
    float a = 0;
    for (int i = 0; i < n; i++) { rui_pt u = p[i], v = p[(i + 1) % n]; a += u.x * v.y - v.x * u.y; }
    return a * 0.5f;
}

/* Starts and finishes a polygon in design units; orient > 0 forces positive area, < 0 negative (a hole). */
static void poly(builder *b, const rui_pt *in, int n, int orient) {
    if (b->np + n > b->max_pts || b->npoly >= b->max_polys || n < 3) { b->overflow = true; return; }
    rui_pt *o = &b->pts[b->np];
    for (int i = 0; i < n; i++) { o[i].x = in[i].x * b->k; o[i].y = in[i].y * b->k; }
    float a = poly_area(o, n);
    if ((orient > 0 && a < 0) || (orient < 0 && a > 0))
        for (int i = 0; i < n / 2; i++) { rui_pt t = o[i]; o[i] = o[n - 1 - i]; o[n - 1 - i] = t; }
    b->counts[b->npoly++] = n;
    b->np += n;
}

static int circle_segments(float r_px) {
    int n = (int)(r_px * 2.2f) + 8;  /* chord error stays well under 0.1 px */
    return RUI_CLAMP(n, 8, 64);
}

static void disc(builder *b, float cx, float cy, float r, int orient) {
    rui_pt tmp[64];
    int n = circle_segments(r * b->k);
    for (int i = 0; i < n; i++) {
        float t = 6.2831853f * (float)i / (float)n;
        tmp[i].x = cx + cosf(t) * r; tmp[i].y = cy + sinf(t) * r;
    }
    poly(b, tmp, n, orient);
}

static void segment(builder *b, rui_pt a, rui_pt c) {
    float dx = c.x - a.x, dy = c.y - a.y, len = sqrtf(dx * dx + dy * dy);
    float hw = b->stroke * 0.5f;
    if (len < 1e-4f) { disc(b, a.x, a.y, hw, 1); return; }
    float nx = -dy / len * hw, ny = dx / len * hw;
    rui_pt q[4] = { { a.x + nx, a.y + ny }, { c.x + nx, c.y + ny }, { c.x - nx, c.y - ny }, { a.x - nx, a.y - ny } };
    poly(b, q, 4, 1);
}

static void polyline(builder *b, const rui_pt *p, int n, bool closed) {
    for (int i = 0; i + 1 < n; i++) segment(b, p[i], p[i + 1]);
    if (closed && n > 2) segment(b, p[n - 1], p[0]);
    for (int i = 0; i < n; i++) disc(b, p[i].x, p[i].y, b->stroke * 0.5f, 1);
}

static void line2(builder *b, float x0, float y0, float x1, float y1) {
    rui_pt p[2] = { { x0, y0 }, { x1, y1 } };
    polyline(b, p, 2, false);
}

static void ring(builder *b, float cx, float cy, float r) {
    disc(b, cx, cy, r + b->stroke * 0.5f, 1);
    disc(b, cx, cy, r - b->stroke * 0.5f, -1);
}

static void arc(builder *b, float cx, float cy, float r, float a0, float a1) {
    rui_pt p[48];
    int n = 24;
    for (int i = 0; i < n; i++) {
        float t = a0 + (a1 - a0) * (float)i / (float)(n - 1);
        p[i].x = cx + cosf(t) * r; p[i].y = cy + sinf(t) * r;
    }
    polyline(b, p, n, false);
}

static void rect_fill(builder *b, float x, float y, float w, float h) {
    rui_pt q[4] = { { x, y }, { x + w, y }, { x + w, y + h }, { x, y + h } };
    poly(b, q, 4, 1);
}

int rui__icon_polys(int icon, rui_pt *pts, int *counts, int max_pts, int max_polys, float size_px) {
    builder b = { pts, counts, max_pts, max_polys, 0, 0, size_px / 16.0f, 1.5f, false };
    switch (icon) {
    case RUI_ICON_CHECK: { rui_pt p[3] = { { 3.5f, 8.5f }, { 6.5f, 11.5f }, { 12.5f, 4.75f } }; polyline(&b, p, 3, false); break; }
    case RUI_ICON_CLOSE: line2(&b, 4.5f, 4.5f, 11.5f, 11.5f); line2(&b, 11.5f, 4.5f, 4.5f, 11.5f); break;
    case RUI_ICON_CHEVRON_RIGHT: { rui_pt p[3] = { { 6.25f, 3.75f }, { 10.5f, 8 }, { 6.25f, 12.25f } }; polyline(&b, p, 3, false); break; }
    case RUI_ICON_CHEVRON_DOWN: { rui_pt p[3] = { { 3.75f, 6.25f }, { 8, 10.5f }, { 12.25f, 6.25f } }; polyline(&b, p, 3, false); break; }
    case RUI_ICON_PLUS: line2(&b, 8, 3.25f, 8, 12.75f); line2(&b, 3.25f, 8, 12.75f, 8); break;
    case RUI_ICON_SEARCH: ring(&b, 7, 7, 4.25f); line2(&b, 10.25f, 10.25f, 13.25f, 13.25f); break;
    case RUI_ICON_SHIELD: {
        rui_pt p[9] = { { 8, 1.75f }, { 13, 3.5f }, { 13, 7.75f }, { 12, 10.5f }, { 10, 12.75f }, { 8, 14.25f },
                        { 6, 12.75f }, { 4, 10.5f }, { 3, 7.75f } };
        rui_pt q[10];
        for (int i = 0; i < 9; i++) q[i] = p[i];
        q[9] = (rui_pt){ 3, 3.5f };
        polyline(&b, q, 10, true);
        break;
    }
    case RUI_ICON_BELL: {
        rui_pt p[9] = { { 3, 11.5f }, { 4.25f, 9.75f }, { 4.25f, 6.75f }, { 5.5f, 3.75f }, { 8, 2.75f }, { 10.5f, 3.75f },
                        { 11.75f, 6.75f }, { 11.75f, 9.75f }, { 13, 11.5f } };
        polyline(&b, p, 9, true);
        line2(&b, 6.5f, 13.75f, 9.5f, 13.75f);
        break;
    }
    case RUI_ICON_GEAR:
        ring(&b, 8, 8, 2.25f);
        for (int i = 0; i < 8; i++) {
            float t = 6.2831853f * (float)i / 8.0f;
            line2(&b, 8 + cosf(t) * 4.5f, 8 + sinf(t) * 4.5f, 8 + cosf(t) * 6.0f, 8 + sinf(t) * 6.0f);
        }
        ring(&b, 8, 8, 4.75f);
        break;
    case RUI_ICON_PAUSE: rect_fill(&b, 4.5f, 3.5f, 2.25f, 9); rect_fill(&b, 9.25f, 3.5f, 2.25f, 9); break;
    case RUI_ICON_PLAY: { rui_pt p[3] = { { 5, 3.25f }, { 12.75f, 8 }, { 5, 12.75f } }; poly(&b, p, 3, 1); break; }
    case RUI_ICON_DOTS: disc(&b, 3.5f, 8, 1.25f, 1); disc(&b, 8, 8, 1.25f, 1); disc(&b, 12.5f, 8, 1.25f, 1); break;
    case RUI_ICON_ARROW_LEFT: { line2(&b, 13, 8, 3.25f, 8); rui_pt p[3] = { { 7.5f, 3.75f }, { 3.25f, 8 }, { 7.5f, 12.25f } }; polyline(&b, p, 3, false); break; }
    case RUI_ICON_ARROW_RIGHT: { line2(&b, 3, 8, 12.75f, 8); rui_pt p[3] = { { 8.5f, 3.75f }, { 12.75f, 8 }, { 8.5f, 12.25f } }; polyline(&b, p, 3, false); break; }
    case RUI_ICON_REFRESH: {
        arc(&b, 8, 8, 5.0f, -1.3f, 3.9f);
        float ex = 8 + cosf(-1.3f) * 5.0f, ey = 8 + sinf(-1.3f) * 5.0f;
        rui_pt p[3] = { { ex - 3.0f, ey - 1.6f }, { ex, ey }, { ex - 1.2f, ey + 2.9f } };
        polyline(&b, p, 3, false);
        break;
    }
    case RUI_ICON_FILE: {
        rui_pt p[5] = { { 3.75f, 1.75f }, { 9.25f, 1.75f }, { 12.25f, 4.75f }, { 12.25f, 14.25f }, { 3.75f, 14.25f } };
        polyline(&b, p, 5, true);
        rui_pt f[3] = { { 9.25f, 1.75f }, { 9.25f, 4.75f }, { 12.25f, 4.75f } };
        polyline(&b, f, 3, false);
        break;
    }
    case RUI_ICON_FOLDER: {
        rui_pt p[6] = { { 1.75f, 3.25f }, { 6, 3.25f }, { 7.5f, 4.75f }, { 14.25f, 4.75f }, { 14.25f, 12.75f }, { 1.75f, 12.75f } };
        polyline(&b, p, 6, true);
        break;
    }
    case RUI_ICON_EYE: {
        rui_pt p[24]; /* lens: two sine arcs meeting at the corners */
        for (int i = 0; i < 12; i++) {
            float t = (float)i / 11.0f;
            p[i].x = 1.75f + 12.5f * t;       p[i].y = 8 - 4.0f * sinf(3.14159265f * t);
            p[12 + i].x = 14.25f - 12.5f * t; p[12 + i].y = 8 + 4.0f * sinf(3.14159265f * t);
        }
        polyline(&b, p, 24, true);
        disc(&b, 8, 8, 1.9f, 1);
        break;
    }
    case RUI_ICON_LOCK: {
        rui_pt p[4] = { { 3.25f, 7.25f }, { 12.75f, 7.25f }, { 12.75f, 14 }, { 3.25f, 14 } };
        polyline(&b, p, 4, true);
        arc(&b, 8, 5.5f, 2.75f, 3.14159265f, 6.2831853f);
        line2(&b, 5.25f, 5.5f, 5.25f, 7.25f);
        line2(&b, 10.75f, 5.5f, 10.75f, 7.25f);
        break;
    }
    case RUI_ICON_LIST:
        for (int i = 0; i < 3; i++) { disc(&b, 3, 4.5f + 3.5f * (float)i, 1.1f, 1); line2(&b, 6.25f, 4.5f + 3.5f * (float)i, 13.5f, 4.5f + 3.5f * (float)i); }
        break;
    default: break;
    }
    return b.overflow ? -1 : b.npoly;
}

int rui__shape_polys(int shape, rui_pt *pts, int *counts, int max_pts, int max_polys, float size_px) {
    builder b = { pts, counts, max_pts, max_polys, 0, 0, size_px / 16.0f, 2.25f, false };
    switch (shape) {
    case RUI_SHAPE_DOT: disc(&b, 8, 8, 6.0f, 1); break;
    case RUI_SHAPE_RING: ring(&b, 8, 8, 4.75f); break;
    case RUI_SHAPE_SQUARE: rect_fill(&b, 2.5f, 2.5f, 11, 11); break;
    case RUI_SHAPE_DIAMOND: { rui_pt p[4] = { { 8, 1 }, { 15, 8 }, { 8, 15 }, { 1, 8 } }; poly(&b, p, 4, 1); break; }
    case RUI_SHAPE_TRIANGLE: { rui_pt p[3] = { { 8, 1.75f }, { 15, 14 }, { 1, 14 } }; poly(&b, p, 3, 1); break; }
    default: break;
    }
    return b.overflow ? -1 : b.npoly;
}
