/* Headless core benchmark: build + layout + emit per frame, without a GPU. Reports median and p99 frame time,
 * allocations in steady state, quads, nodes and memory. Scenes mirror real use: idle redraw of the sample interface,
 * pointer sweeps, list scrolling, wrapped text, glyph churn under a small atlas, and a million-row list.
 *   bench_core [--frames N] [--csv] */
#define _POSIX_C_SOURCE 200809L
#include "rayui.h"
#include "sample_ui.h"
#include "swr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static size_t g_allocs, g_live, g_peak;
static void *a_alloc(size_t n, void *u) {
    (void)u;
    size_t *p = malloc(n + 16);
    if (!p) return NULL;
    p[0] = n; g_allocs++; g_live += n; if (g_live > g_peak) g_peak = g_live;
    return (char *)p + 16;
}
static void a_free(void *q, void *u) {
    (void)u;
    if (!q) return;
    size_t *p = (size_t *)(void *)((char *)q - 16);
    g_live -= p[0];
    free(p);
}

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static double now_ms(void) {
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1e3 / (double)f.QuadPart;
}
#else
static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec / 1e6;
}
#endif

static int cmp_d(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

typedef struct { const char *name; void (*setup)(rui_ctx *, void *); void (*input)(rui_ctx *, int, void *); void (*build)(rui_ctx *, void *); } scene;

/* ---- scenes --------------------------------------------------------------------------------------------------- */
static sample_state g_sample;
static void sample_build(rui_ctx *ctx, void *u) { (void)u; sample_ui(ctx, &g_sample); }
static void idle_input(rui_ctx *ctx, int f, void *u) { (void)ctx; (void)f; (void)u; }
static void hover_input(rui_ctx *ctx, int f, void *u) { (void)u; rui_input_mouse_move(ctx, (float)(240 + (f * 7) % 640), (float)(60 + (f * 13) % 480)); }
static void scroll_input(rui_ctx *ctx, int f, void *u) { (void)u; rui_input_mouse_move(ctx, 500, 300); rui_input_scroll(ctx, 0, (f / 200) % 2 ? 1.0f : -1.0f); }

static const char *para = "Agents read and write files, run commands and call tools. A guard watches the workspace for "
                          "changes to credentials, shell profiles and agent configuration, and records every finding "
                          "with its severity so the interface can show what happened and when. 한국어 문장도 함께 "
                          "줄바꿈됩니다. ";
static void text_build(rui_ctx *ctx, void *u) {
    (void)u;
    rui_scroll_begin(ctx, "doc", rui_grow(1), rui_grow(1));
    rui_box b = { .dir = RUI_COL, .w = rui_grow(1), .pad_l = 20, .pad_r = 20, .gap = 10 };
    rui_box_begin(ctx, 0, &b);
    for (int i = 0; i < 40; i++)
        rui_text(ctx, para, &(rui_text_style){ .overflow = RUI_TEXT_WRAP, .w = rui_grow(1) });
    rui_box_end(ctx);
    rui_scroll_end(ctx);
}
static void text_input_scroll(rui_ctx *ctx, int f, void *u) { (void)u; rui_input_mouse_move(ctx, 400, 300); if (f % 10 == 0) rui_input_scroll(ctx, 0, -1); }

static int g_churn;
static void churn_build(rui_ctx *ctx, void *u) {
    (void)u;
    char buf[128];
    for (int line = 0; line < 20; line++) {
        int k = 0;
        for (int i = 0; i < 24; i++) {
            uint32_t cp = 0xAC00u + (uint32_t)((g_churn * 480 + line * 24 + i) % 11172);
            buf[k++] = (char)(0xE0 | (cp >> 12)); buf[k++] = (char)(0x80 | ((cp >> 6) & 0x3F)); buf[k++] = (char)(0x80 | (cp & 0x3F));
        }
        buf[k] = 0;
        rui_text(ctx, buf, &(rui_text_style){ .size = 18 });
    }
}
static void churn_input(rui_ctx *ctx, int f, void *u) { (void)ctx; (void)u; g_churn = f; }

static int g_first, g_last, g_sel = -1;
static void million_build(rui_ctx *ctx, void *u) {
    (void)u;
    rui_list_begin(ctx, "m", &(rui_list_opts){ .count = 1000000, .selected = &g_sel }, &g_first, &g_last);
    for (int i = g_first; i < g_last; i++) {
        rui_list_row_begin(ctx, i);
        rui_status_dot(ctx, (rui_status)(i % 6));
        rui_textf(ctx, &(rui_text_style){ .role = RUI_F_MONO, .w = rui_fixed(80) }, "%07d", i);
        rui_textf(ctx, &(rui_text_style){ .w = rui_grow(1) }, "Event %d: sensitive file changed in the workspace", i);
        rui_list_row_end(ctx);
    }
    rui_list_end(ctx);
}
static void million_input(rui_ctx *ctx, int f, void *u) { (void)u; rui_input_mouse_move(ctx, 400, 300); rui_input_scroll(ctx, 0, -(float)(f % 7)); }

/* ---- runner --------------------------------------------------------------------------------------------------- */
static void run(const scene *s, int frames, bool csv, rui_config cfg, bool render) {
    cfg.alloc = a_alloc; cfg.free = a_free;
    g_live = g_peak = 0;
    rui_ctx *ctx = rui_create(&cfg);
    if (!ctx || !sample_fonts(ctx, NULL)) { fprintf(stderr, "setup failed (fonts?)\n"); exit(2); }
    sample_state_init(&g_sample, 5000);
    double *t = malloc(sizeof(double) * (size_t)frames);
    double time = 0;
    swr_image img = { 0 };
    int warm = 30, changed = 0;
    size_t allocs_before = 0;
    uint64_t miss_before = 0, hit_before = 0;
    double sw_total = 0;
    for (int f = -warm; f < frames; f++) {
        if (f == 0) { rui_stats s0 = rui_get_stats(ctx); allocs_before = g_allocs; miss_before = s0.shape_misses; hit_before = s0.shape_hits; }
        if (f >= 0) s->input(ctx, f, NULL); /* warm-up frames see no input */
        time += 1.0 / 60.0;
        double t0 = now_ms();
        rui_begin_frame(ctx, 900, 600, 1.0f, time);
        s->build(ctx, NULL);
        rui_frame_result r = rui_end_frame(ctx);
        double t1 = now_ms();
        if (f >= 0) { t[f] = t1 - t0; changed += r.changed; }
        if (render && r.changed && f >= 0) { double s0 = now_ms(); swr_render(&img, rui_get_draw_list(ctx)); sw_total += now_ms() - s0; }
    }
    size_t allocs = g_allocs - allocs_before;
    rui_stats st = rui_get_stats(ctx);
    qsort(t, (size_t)frames, sizeof *t, cmp_d);
    double med = t[frames / 2], p99 = t[(int)(frames * 0.99)], mx = t[frames - 1];
    if (csv)
        printf("%s,%.4f,%.4f,%.4f,%d,%zu,%u,%u,%u,%u,%.2f,%.2f,%.2f,%.2f\n", s->name, med, p99, mx, changed, allocs, st.nodes,
               st.quads, st.atlas_size, st.atlas_resets, (double)st.bytes_reserved / 1048576.0, (double)g_peak / 1048576.0,
               (double)(st.shape_misses - miss_before) / frames, (double)(st.shape_hits - hit_before) / frames);
    else
        printf("%-22s median %7.3f ms  p99 %7.3f ms  max %7.3f ms  changed %4d/%d  allocs %zu  nodes %4u  quads %5u  "
               "atlas %4u resets %3u  mem %.2f MiB (peak %.2f)  shape miss/hit per frame %.1f/%.0f\n",
               s->name, med, p99, mx, changed, frames, allocs, st.nodes, st.quads, st.atlas_size, st.atlas_resets,
               (double)st.bytes_reserved / 1048576.0, (double)g_peak / 1048576.0,
               (double)(st.shape_misses - miss_before) / frames, (double)(st.shape_hits - hit_before) / frames);
    if (render && changed) printf("%-22s software raster of changed frames: %.3f ms average (reference only)\n", "", sw_total / changed);
    swr_free(&img);
    free(t);
    rui_destroy(ctx);
}

int main(int argc, char **argv) {
    int frames = 1000;
    bool csv = false, render = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--csv")) csv = true;
        else if (!strcmp(argv[i], "--raster")) render = true;
    }
    if (frames < 100) frames = 100;
    const scene scenes[] = {
        { "sample_idle", NULL, idle_input, sample_build },
        { "sample_hover_sweep", NULL, hover_input, sample_build },
        { "sample_scroll", NULL, scroll_input, sample_build },
        { "wrapped_text_40", NULL, text_input_scroll, text_build },
        { "million_row_list", NULL, million_input, million_build },
    };
    if (csv) printf("scene,median_ms,p99_ms,max_ms,changed,allocs,nodes,quads,atlas,resets,core_mib,peak_mib,shape_miss,shape_hit\n");
    rui_config cfg = rui_config_default();
    for (size_t i = 0; i < sizeof scenes / sizeof scenes[0]; i++) run(&scenes[i], frames, csv, cfg, render);
    /* glyph churn: every frame draws 480 new Hangul syllables into a 512..1024 atlas, forcing resets */
    rui_config small = cfg;
    small.atlas_min = 512; small.atlas_max = 1024;
    scene churn = { "glyph_churn_1k_atlas", NULL, churn_input, churn_build };
    run(&churn, frames / 4, csv, small, render);
    return 0;
}
