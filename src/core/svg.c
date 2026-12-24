/* Application icons from SVG markup. A deliberately small subset that covers icon sets drawn for the web (Lucide,
 * Feather, hand-drawn 24-unit icons): viewBox; path (M L H V C S Q T A Z, absolute and relative); rect (rx);
 * circle; ellipse; line; polyline; polygon; fill/stroke/stroke-width attributes. Curves are flattened once at
 * registration into a bounded point store; rasterization per pixel size happens in atlas.c like the built-in icons. */
#include "internal.h"

#include <ctype.h>
#include <stdlib.h>

typedef struct {
    rui_ctx *ctx;
    int      icon;          /* index into ctx->icons */
    float    stroke_w;
    bool     fill;
    float    cx, cy, sx, sy; /* current point, subpath start */
    float    lcx, lcy;       /* last control point (S/T reflection) */
    char     last_cmd;
    bool     open;
    bool     overflow;
} svg_state;

/* ---- point store ---------------------------------------------------------------------------------------------- */
static void sub_begin(svg_state *s) {
    rui_ctx *ctx = s->ctx;
    rui_custom_icon *ic = &ctx->icons[s->icon];
    if (ic->sub_count >= RUI_ICON_SUBPATHS || ctx->icon_sub_used >= RUI_ICON_SUBPATH_POOL) { s->overflow = true; s->open = false; return; }
    rui_icon_subpath *sp = &ctx->icon_subs[ctx->icon_sub_used];
    sp->first = ctx->icon_pt_used;
    sp->count = 0;
    sp->closed = false;
    sp->fill = s->fill;
    sp->stroke_w = s->stroke_w;
    ic->sub_count++;
    ctx->icon_sub_used++;
    s->open = true;
}

static void pt(svg_state *s, float x, float y) {
    rui_ctx *ctx = s->ctx;
    if (!s->open) sub_begin(s);
    if (!s->open) return;
    if (ctx->icon_pt_used >= RUI_ICON_POINT_POOL) { s->overflow = true; return; }
    rui_icon_subpath *sp = &ctx->icon_subs[ctx->icon_sub_used - 1];
    ctx->icon_pts[ctx->icon_pt_used * 2] = x;
    ctx->icon_pts[ctx->icon_pt_used * 2 + 1] = y;
    ctx->icon_pt_used++;
    sp->count++;
}

static void sub_close(svg_state *s, bool closed) {
    if (s->open) s->ctx->icon_subs[s->ctx->icon_sub_used - 1].closed = closed;
    s->open = false;
}

/* ---- tokenizer ------------------------------------------------------------------------------------------------ */
static const char *skip_sep(const char *p) { while (*p && (isspace((unsigned char)*p) || *p == ',')) p++; return p; }

static bool num(const char **pp, float *out) {
    const char *p = skip_sep(*pp);
    char *end;
    double v = strtod(p, &end);
    if (end == p) return false;
    *out = (float)v;
    *pp = end;
    return true;
}

/* arc flags may be written without separators ("a1 1 0 01 2 2") */
static bool flag(const char **pp, float *out) {
    const char *p = skip_sep(*pp);
    if (*p == '0' || *p == '1') { *out = (float)(*p - '0'); *pp = p + 1; return true; }
    return false;
}

/* ---- curves --------------------------------------------------------------------------------------------------- */
static void cubic(svg_state *s, float x1, float y1, float x2, float y2, float x, float y) {
    float x0 = s->cx, y0 = s->cy;
    for (int i = 1; i <= 12; i++) {
        float t = (float)i / 12.0f, u = 1 - t;
        pt(s, u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x,
              u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y);
    }
    s->lcx = x2; s->lcy = y2; s->cx = x; s->cy = y;
}

static void quadratic(svg_state *s, float x1, float y1, float x, float y) {
    float x0 = s->cx, y0 = s->cy;
    for (int i = 1; i <= 10; i++) {
        float t = (float)i / 10.0f, u = 1 - t;
        pt(s, u * u * x0 + 2 * u * t * x1 + t * t * x, u * u * y0 + 2 * u * t * y1 + t * t * y);
    }
    s->lcx = x1; s->lcy = y1; s->cx = x; s->cy = y;
}

/* SVG elliptical arc, endpoint to centre parameterization (SVG 1.1 implementation notes, F.6.5) */
static void arc(svg_state *s, float rx, float ry, float phi_deg, int large, int sweep, float x, float y) {
    float x1 = s->cx, y1 = s->cy;
    if (rx == 0 || ry == 0 || (x1 == x && y1 == y)) { pt(s, x, y); s->cx = x; s->cy = y; return; }
    rx = fabsf(rx); ry = fabsf(ry);
    float phi = phi_deg * 3.14159265f / 180.0f, c = cosf(phi), sn = sinf(phi);
    float dx = (x1 - x) / 2, dy = (y1 - y) / 2;
    float x1p = c * dx + sn * dy, y1p = -sn * dx + c * dy;
    float lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
    if (lam > 1) { float r = sqrtf(lam); rx *= r; ry *= r; }
    float num_ = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
    float den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
    float co = den > 0 ? sqrtf(RUI_MAX(0.0f, num_ / den)) : 0;
    if (large == sweep) co = -co;
    float cxp = co * rx * y1p / ry, cyp = -co * ry * x1p / rx;
    float cx = c * cxp - sn * cyp + (x1 + x) / 2, cy = sn * cxp + c * cyp + (y1 + y) / 2;
    float ux = (x1p - cxp) / rx, uy = (y1p - cyp) / ry, vx = (-x1p - cxp) / rx, vy = (-y1p - cyp) / ry;
    float t1 = atan2f(uy, ux), dt = atan2f(ux * vy - uy * vx, ux * vx + uy * vy);
    if (!sweep && dt > 0) dt -= 6.2831853f;
    else if (sweep && dt < 0) dt += 6.2831853f;
    int n = RUI_CLAMP((int)(fabsf(dt) / 0.2f) + 2, 2, 64);
    for (int i = 1; i <= n; i++) {
        float t = t1 + dt * (float)i / (float)n;
        float ex = rx * cosf(t), ey = ry * sinf(t);
        pt(s, c * ex - sn * ey + cx, sn * ex + c * ey + cy);
    }
    s->cx = x; s->cy = y;
}

static void path_data(svg_state *s, const char *d) {
    const char *p = d;
    char cmd = 0;
    for (;;) {
        p = skip_sep(p);
        if (!*p) break;
        if (isalpha((unsigned char)*p)) cmd = *p++;
        else if (!cmd) break;
        bool rel = islower((unsigned char)cmd) != 0;
        float ox = rel ? s->cx : 0, oy = rel ? s->cy : 0;
        float a[7];
        switch (toupper((unsigned char)cmd)) {
        case 'M':
            if (!num(&p, &a[0]) || !num(&p, &a[1])) return;
            sub_close(s, false);
            s->cx = s->sx = ox + a[0]; s->cy = s->sy = oy + a[1];
            pt(s, s->cx, s->cy);
            cmd = rel ? 'l' : 'L'; /* further pairs are line-tos */
            break;
        case 'L':
            if (!num(&p, &a[0]) || !num(&p, &a[1])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            s->cx = ox + a[0]; s->cy = oy + a[1];
            pt(s, s->cx, s->cy);
            break;
        case 'H':
            if (!num(&p, &a[0])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            s->cx = ox + a[0];
            pt(s, s->cx, s->cy);
            break;
        case 'V':
            if (!num(&p, &a[0])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            s->cy = oy + a[0];
            pt(s, s->cx, s->cy);
            break;
        case 'C':
            for (int i = 0; i < 6; i++) if (!num(&p, &a[i])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            cubic(s, ox + a[0], oy + a[1], ox + a[2], oy + a[3], ox + a[4], oy + a[5]);
            break;
        case 'S': {
            for (int i = 0; i < 4; i++) if (!num(&p, &a[i])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            char lc = (char)toupper((unsigned char)s->last_cmd);
            float rx1 = (lc == 'C' || lc == 'S') ? 2 * s->cx - s->lcx : s->cx;
            float ry1 = (lc == 'C' || lc == 'S') ? 2 * s->cy - s->lcy : s->cy;
            cubic(s, rx1, ry1, ox + a[0], oy + a[1], ox + a[2], oy + a[3]);
            break;
        }
        case 'Q':
            for (int i = 0; i < 4; i++) if (!num(&p, &a[i])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            quadratic(s, ox + a[0], oy + a[1], ox + a[2], oy + a[3]);
            break;
        case 'T': {
            if (!num(&p, &a[0]) || !num(&p, &a[1])) return;
            if (!s->open) pt(s, s->cx, s->cy);
            char lc = (char)toupper((unsigned char)s->last_cmd);
            float qx = (lc == 'Q' || lc == 'T') ? 2 * s->cx - s->lcx : s->cx;
            float qy = (lc == 'Q' || lc == 'T') ? 2 * s->cy - s->lcy : s->cy;
            quadratic(s, qx, qy, ox + a[0], oy + a[1]);
            break;
        }
        case 'A':
            if (!num(&p, &a[0]) || !num(&p, &a[1]) || !num(&p, &a[2]) || !flag(&p, &a[3]) || !flag(&p, &a[4]) ||
                !num(&p, &a[5]) || !num(&p, &a[6]))
                return;
            if (!s->open) pt(s, s->cx, s->cy);
            arc(s, a[0], a[1], a[2], (int)a[3], (int)a[4], ox + a[5], oy + a[6]);
            break;
        case 'Z':
            sub_close(s, true);
            s->cx = s->sx; s->cy = s->sy;
            break;
        default: return; /* unsupported command: stop, keep what was parsed */
        }
        s->last_cmd = cmd;
        if (s->overflow) return;
    }
    sub_close(s, false);
}

/* ---- attribute helpers ---------------------------------------------------------------------------------------- */
/* finds attribute `name` inside the element text [el, end): returns a pointer to its value (after the quote) */
static const char *attr(const char *el, const char *end, const char *name, size_t *len) {
    size_t n = strlen(name);
    for (const char *p = el; p + n + 2 < end; p++) {
        if ((p == el || isspace((unsigned char)p[-1])) && !strncmp(p, name, n) && p[n] == '=' && (p[n + 1] == '"' || p[n + 1] == '\'')) {
            char q = p[n + 1];
            const char *v = p + n + 2, *e = v;
            while (e < end && *e != q) e++;
            *len = (size_t)(e - v);
            return v;
        }
    }
    return NULL;
}

static float attr_f(const char *el, const char *end, const char *name, float def) {
    size_t len;
    const char *v = attr(el, end, name, &len);
    if (!v) return def;
    char buf[48];
    if (len >= sizeof buf) len = sizeof buf - 1;
    memcpy(buf, v, len);
    buf[len] = 0;
    return (float)atof(buf);
}

static void element(svg_state *s, const char *tag, size_t tlen, const char *el, const char *end, bool fill_default,
                    float stroke_default) {
    size_t len;
    const char *f = attr(el, end, "fill", &len);
    s->fill = f ? !(len == 4 && !strncmp(f, "none", 4)) : fill_default;
    const char *st = attr(el, end, "stroke", &len);
    bool stroked = st ? !(len == 4 && !strncmp(st, "none", 4)) : !s->fill;
    s->stroke_w = stroked ? attr_f(el, end, "stroke-width", stroke_default) : 0;
    s->open = false;
    s->last_cmd = 0;
#define TAG(lit) (tlen == sizeof(lit) - 1 && !strncmp(tag, lit, tlen))
    if (TAG("path")) {
        const char *d = attr(el, end, "d", &len);
        if (!d) return;
        char buf[4096];
        if (len >= sizeof buf) { s->overflow = true; return; }
        memcpy(buf, d, len);
        buf[len] = 0;
        path_data(s, buf);
    } else if (TAG("rect")) {
        float x = attr_f(el, end, "x", 0), y = attr_f(el, end, "y", 0), w = attr_f(el, end, "width", 0), h = attr_f(el, end, "height", 0);
        float rx = attr_f(el, end, "rx", attr_f(el, end, "ry", 0));
        rx = RUI_MIN(rx, RUI_MIN(w, h) / 2);
        if (rx <= 0) { pt(s, x, y); pt(s, x + w, y); pt(s, x + w, y + h); pt(s, x, y + h); }
        else {
            const float cx[4] = { x + w - rx, x + w - rx, x + rx, x + rx }, cy[4] = { y + rx, y + h - rx, y + h - rx, y + rx };
            for (int c = 0; c < 4; c++)
                for (int i = 0; i <= 6; i++) {
                    float t = -1.5707963f + 1.5707963f * (float)c + 1.5707963f * (float)i / 6.0f;
                    pt(s, cx[c] + cosf(t) * rx, cy[c] + sinf(t) * rx);
                }
        }
        sub_close(s, true);
    } else if (TAG("circle") || TAG("ellipse")) {
        float cx = attr_f(el, end, "cx", 0), cy = attr_f(el, end, "cy", 0);
        float rx = TAG("circle") ? attr_f(el, end, "r", 0) : attr_f(el, end, "rx", 0);
        float ry = TAG("circle") ? rx : attr_f(el, end, "ry", 0);
        int n = RUI_CLAMP((int)(RUI_MAX(rx, ry) * 4) + 12, 12, 64);
        for (int i = 0; i < n; i++) {
            float t = 6.2831853f * (float)i / (float)n;
            pt(s, cx + cosf(t) * rx, cy + sinf(t) * ry);
        }
        sub_close(s, true);
    } else if (TAG("line")) {
        pt(s, attr_f(el, end, "x1", 0), attr_f(el, end, "y1", 0));
        pt(s, attr_f(el, end, "x2", 0), attr_f(el, end, "y2", 0));
        sub_close(s, false);
    } else if (TAG("polyline") || TAG("polygon")) {
        const char *ps = attr(el, end, "points", &len);
        if (!ps) return;
        char buf[2048];
        if (len >= sizeof buf) { s->overflow = true; return; }
        memcpy(buf, ps, len);
        buf[len] = 0;
        const char *p = buf;
        float x, y;
        while (num(&p, &x) && num(&p, &y)) pt(s, x, y);
        sub_close(s, TAG("polygon"));
    }
#undef TAG
}

static bool icon_store(rui_ctx *ctx) {
    if (ctx->icons) return true;
    ctx->icons = rui__alloc(ctx, sizeof(rui_custom_icon) * RUI_MAX_CUSTOM_ICONS);
    ctx->icon_subs = rui__alloc(ctx, sizeof(rui_icon_subpath) * RUI_ICON_SUBPATH_POOL);
    ctx->icon_pts = rui__alloc(ctx, sizeof(float) * 2 * RUI_ICON_POINT_POOL);
    ctx->icon_raster_pts = rui__alloc(ctx, sizeof(rui_pt) * RUI_ICON_RASTER_PTS);
    ctx->icon_raster_counts = rui__alloc(ctx, sizeof(int) * RUI_ICON_RASTER_POLYS);
    if (ctx->icons && ctx->icon_subs && ctx->icon_pts && ctx->icon_raster_pts && ctx->icon_raster_counts) return true;
    rui__free(ctx, ctx->icons); rui__free(ctx, ctx->icon_subs); rui__free(ctx, ctx->icon_pts);
    rui__free(ctx, ctx->icon_raster_pts); rui__free(ctx, ctx->icon_raster_counts);
    ctx->icons = NULL; ctx->icon_subs = NULL; ctx->icon_pts = NULL; ctx->icon_raster_pts = NULL; ctx->icon_raster_counts = NULL;
    return false;
}

int rui_icon_svg(rui_ctx *ctx, const char *svg, float stroke_width) {
    if (!ctx || !svg || !icon_store(ctx) || ctx->icon_count >= RUI_MAX_CUSTOM_ICONS) return -1;
    const char *root = strstr(svg, "<svg");
    if (!root) return -1;
    const char *root_end = strchr(root, '>');
    if (!root_end) return -1;
    rui_custom_icon *ic = &ctx->icons[ctx->icon_count];
    memset(ic, 0, sizeof *ic);
    ic->first_sub = ctx->icon_sub_used;
    ic->vb_x = 0; ic->vb_y = 0; ic->vb_w = 24; ic->vb_h = 24;
    size_t len;
    const char *vb = attr(root, root_end, "viewBox", &len);
    if (vb) {
        char buf[96];
        if (len >= sizeof buf) len = sizeof buf - 1;
        memcpy(buf, vb, len);
        buf[len] = 0;
        const char *p = buf;
        float v[4];
        if (num(&p, &v[0]) && num(&p, &v[1]) && num(&p, &v[2]) && num(&p, &v[3]) && v[2] > 0 && v[3] > 0) {
            ic->vb_x = v[0]; ic->vb_y = v[1]; ic->vb_w = v[2]; ic->vb_h = v[3];
        }
    }
    /* the root's fill/stroke attributes set the defaults for its children (icon sets put them there) */
    const char *f = attr(root, root_end, "fill", &len);
    bool fill_default = f ? !(len == 4 && !strncmp(f, "none", 4)) : (stroke_width <= 0);
    float sw = attr_f(root, root_end, "stroke-width", stroke_width > 0 ? stroke_width : 1.5f);
    size_t pt_mark = ctx->icon_pt_used, sub_mark = ctx->icon_sub_used;
    svg_state s;
    memset(&s, 0, sizeof s);
    s.ctx = ctx;
    s.icon = ctx->icon_count;
    for (const char *p = root_end + 1; (p = strchr(p, '<')) != NULL;) {
        const char *tag = p + 1;
        if (*tag == '/' || *tag == '!' || *tag == '?') { p++; continue; }
        const char *te = tag;
        while (*te && !isspace((unsigned char)*te) && *te != '>' && *te != '/') te++;
        const char *end = strchr(te, '>');
        if (!end) break;
        element(&s, tag, (size_t)(te - tag), te, end, fill_default, sw);
        if (s.overflow) break;
        p = end + 1;
    }
    uint32_t drawable = 0; /* a lone moveto draws nothing; "M12 18h.01" (a dot) has two points and does */
    for (int k = 0; k < ic->sub_count; k++) if (ctx->icon_subs[ic->first_sub + (uint32_t)k].count >= 2) drawable++;
    if (s.overflow || drawable == 0) { /* roll back */
        ctx->icon_pt_used = (uint32_t)pt_mark;
        ctx->icon_sub_used = (uint32_t)sub_mark;
        return -1;
    }
    return RUI_ICON_COUNT + ctx->icon_count++;
}

/* Polygons for a custom icon at size_px (same contract as rui__icon_polys). */
int rui__custom_icon_polys(rui_ctx *ctx, int icon, rui_pt *pts, int *counts, int max_pts, int max_polys, float size_px) {
    int idx = icon - RUI_ICON_COUNT;
    if (idx < 0 || idx >= ctx->icon_count) return -1;
    const rui_custom_icon *ic = &ctx->icons[idx];
    float k = size_px / RUI_MAX(ic->vb_w, ic->vb_h);
    float offx = (size_px - ic->vb_w * k) * 0.5f, offy = (size_px - ic->vb_h * k) * 0.5f;
    int np = 0, npoly = 0;
#define EMIT_POLY(arr, n) do { if (np + (n) > max_pts || npoly >= max_polys) return -1; \
        for (int q_ = 0; q_ < (n); q_++) { pts[np + q_] = (arr)[q_]; } counts[npoly++] = (n); np += (n); } while (0)
    for (int si = 0; si < ic->sub_count; si++) {
        const rui_icon_subpath *sp = &ctx->icon_subs[ic->first_sub + si];
        const float *v = &ctx->icon_pts[sp->first * 2];
        if (sp->fill && sp->count >= 3) {
            rui_pt tmp[512];
            int n = RUI_MIN((int)sp->count, 512);
            float area = 0;
            for (int i = 0; i < n; i++) {
                tmp[i].x = offx + (v[i * 2] - ic->vb_x) * k;
                tmp[i].y = offy + (v[i * 2 + 1] - ic->vb_y) * k;
            }
            for (int i = 0; i < n; i++) { int j = (i + 1) % n; area += tmp[i].x * tmp[j].y - tmp[j].x * tmp[i].y; }
            if (area < 0) for (int i = 0; i < n / 2; i++) { rui_pt t = tmp[i]; tmp[i] = tmp[n - 1 - i]; tmp[n - 1 - i] = t; }
            EMIT_POLY(tmp, n);
        }
        if (sp->stroke_w > 0 && sp->count >= 1) {
            float hw = sp->stroke_w * k * 0.5f;
            int n = (int)sp->count, segs = sp->closed ? n : n - 1;
            for (int i = 0; i < segs; i++) {
                int j = (i + 1) % n;
                float ax = offx + (v[i * 2] - ic->vb_x) * k, ay = offy + (v[i * 2 + 1] - ic->vb_y) * k;
                float bx = offx + (v[j * 2] - ic->vb_x) * k, by = offy + (v[j * 2 + 1] - ic->vb_y) * k;
                float dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy);
                if (l < 1e-4f) continue;
                float nx = -dy / l * hw, ny = dx / l * hw;
                rui_pt q[4] = { { ax + nx, ay + ny }, { bx + nx, by + ny }, { bx - nx, by - ny }, { ax - nx, ay - ny } };
                float area = 0;
                for (int a = 0; a < 4; a++) { int b = (a + 1) % 4; area += q[a].x * q[b].y - q[b].x * q[a].y; }
                if (area < 0) { rui_pt t = q[1]; q[1] = q[3]; q[3] = t; }
                EMIT_POLY(q, 4);
            }
            /* round joins and caps: discs at endpoints and at real corners (flattened curves turn by a few degrees
             * per point; overlapping segment quads already cover those joints) */
            for (int i = 0; i < n; i++) {
                bool end_pt = !sp->closed && (i == 0 || i == n - 1);
                if (!end_pt && n > 2) {
                    int ip = (i - 1 + n) % n, in = (i + 1) % n;
                    float ux = v[i * 2] - v[ip * 2], uy = v[i * 2 + 1] - v[ip * 2 + 1];
                    float wx = v[in * 2] - v[i * 2], wy = v[in * 2 + 1] - v[i * 2 + 1];
                    float lu = sqrtf(ux * ux + uy * uy), lw = sqrtf(wx * wx + wy * wy);
                    if (lu > 1e-5f && lw > 1e-5f && (ux * wx + uy * wy) / (lu * lw) > 0.94f) continue;
                }
                float cx = offx + (v[i * 2] - ic->vb_x) * k, cy = offy + (v[i * 2 + 1] - ic->vb_y) * k;
                int segn = RUI_CLAMP((int)(hw * 2.5f) + 6, 6, 24);
                rui_pt d[24];
                for (int a = 0; a < segn; a++) {
                    float t = 6.2831853f * (float)a / (float)segn;
                    d[a].x = cx + cosf(t) * hw; d[a].y = cy + sinf(t) * hw;
                }
                EMIT_POLY(d, segn);
            }
        }
    }
#undef EMIT_POLY
    return npoly;
}
