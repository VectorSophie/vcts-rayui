/* Window benchmark on the real raylib backend (run under a display; Xvfb + Mesa llvmpipe in CI, a GPU elsewhere).
 * Measures startup to first visible frame, CPU and memory of an idle window, the cost of frames that change (pointer
 * sweep) and of frames that do not, repeated open/close of the window in one process, and peak RSS.
 *   bench_window [--idle-seconds N] [--cycles N] [--frames N] */
#define _GNU_SOURCE
#include "rayui_raylib.h"
#include "sample_ui.h"
#include "raylib.h" /* SetWindowSize for the resize storm */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

static double now_s(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9; }
static double cpu_s(void) {
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return (double)r.ru_utime.tv_sec + (double)r.ru_utime.tv_usec / 1e6 + (double)r.ru_stime.tv_sec + (double)r.ru_stime.tv_usec / 1e6;
}
static long status_kb(const char *key) {
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[256];
    long v = -1;
    size_t n = strlen(key);
    while (fgets(line, sizeof line, f)) if (!strncmp(line, key, n)) { v = atol(line + n); break; }
    fclose(f);
    return v;
}

static sample_state S;
static void build(rui_ctx *ctx, void *u) { (void)u; sample_ui(ctx, &S); }

static void step_until_drawn(rui_ctx *ctx, uint64_t n) {
    while (rui_window_get_stats().frames_drawn < n && rui_window_step(ctx, build, NULL)) {}
}

int main(int argc, char **argv) {
    double t_start = now_s();
    int idle_s = 10, cycles = 30, frames = 300;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--idle-seconds") && i + 1 < argc) idle_s = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--cycles") && i + 1 < argc) cycles = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atoi(argv[++i]);
    }
    long rss0 = status_kb("VmRSS:");
    rui_ctx *ctx = rui_create(NULL);
    if (!ctx || !sample_fonts(ctx, NULL)) { fprintf(stderr, "fonts missing\n"); return 2; }
    sample_state_init(&S, 5000);
    long rss_ctx = status_kb("VmRSS:");

    rui_window_desc d = { "bench", 900, 600, 0, 0, RUI_WIN_NO_VSYNC, { 0, 0, 0, 0 } };
    double t0 = now_s();
    if (!rui_window_open(ctx, &d)) { fprintf(stderr, "no window\n"); return 2; }
    double t_open = now_s();
    step_until_drawn(ctx, 2);
    double t_first = now_s();
    long rss_open = status_kb("VmRSS:");
    printf("startup: process->window %.1f ms, window->first visible frame %.1f ms, total %.1f ms\n",
           (t_open - t0) * 1e3, (t_first - t_open) * 1e3, (t_first - t_start) * 1e3);
    printf("rss: process %ld KB, +context and fonts %ld KB, +window and first frames %ld KB\n", rss0, rss_ctx - rss0, rss_open - rss_ctx);

    /* idle: the loop must sleep; count wakeups and CPU */
    rui_window_stats w0 = rui_window_get_stats();
    double c0 = cpu_s(), i0 = now_s();
    rui_request_wake(ctx, -1);
    while (now_s() - i0 < idle_s) {
        /* a real app would block in rui_window_step forever; wake it once a second so the benchmark can end */
        rui_window_wake();
        rui_window_step(ctx, build, NULL);
        struct timespec ts = { 1, 0 };
        nanosleep(&ts, NULL);
    }
    rui_window_stats w1 = rui_window_get_stats();
    double idle_cpu = cpu_s() - c0;
    printf("idle %ds (woken 1/s): cpu %.1f ms total, frames built %llu, drawn %llu\n", idle_s, idle_cpu * 1e3,
           (unsigned long long)(w1.frames_built - w0.frames_built), (unsigned long long)(w1.frames_drawn - w0.frames_drawn));

    /* frames that change: synthetic pointer sweep over the list (hover moves row to row). Steps run back to back, so
     * transitions are switched off: otherwise a 110 ms hover fade advances by less than one colour step per frame and
     * the core correctly reports the frame as unchanged. */
    rui_theme th = *rui_get_theme(ctx);
    th.motion_ms = 0;
    rui_set_theme(ctx, &th);
    c0 = cpu_s();
    i0 = now_s();
    w0 = rui_window_get_stats();
    double build_ms = 0, draw_ms = 0;
    for (int i = 0; i < frames; i++) {
        rui_input_mouse_move(ctx, 500.0f, 70.0f + (float)(i % 12) * 40.0f);
        rui_window_step(ctx, build, NULL);
        rui_window_stats ws = rui_window_get_stats();
        build_ms += ws.last_build_ms;
        draw_ms += ws.last_draw_ms;
    }
    w1 = rui_window_get_stats();
    double el = now_s() - i0, cp = cpu_s() - c0;
    uint64_t drawn = w1.frames_drawn - w0.frames_drawn;
    printf("changing frames: %d steps, %llu drawn (paced to the display rate), wall %.3f ms/step, cpu %.3f ms per drawn frame "
           "(last build %.3f, last draw+present %.3f)\n", frames, (unsigned long long)drawn, el * 1e3 / frames,
           drawn ? cp * 1e3 / (double)drawn : 0.0, build_ms / frames, draw_ms / frames);

    /* frames that do not change: the same pointer position every step */
    c0 = cpu_s();
    i0 = now_s();
    w0 = rui_window_get_stats();
    for (int i = 0; i < frames; i++) { rui_input_mouse_move(ctx, 500.0f, 70.0f); rui_window_step(ctx, build, NULL); }
    w1 = rui_window_get_stats();
    printf("unchanged frames: %d steps, %llu drawn, cpu %.3f ms/step\n", frames,
           (unsigned long long)(w1.frames_drawn - w0.frames_drawn), (cpu_s() - c0) * 1e3 / frames);
    long hwm_steady = status_kb("VmHWM:");

    /* resize storm */
    for (int i = 0; i < 40; i++) {
        SetWindowSize(600 + (i % 10) * 60, 400 + (i % 7) * 40);
        rui_window_step(ctx, build, NULL);
    }
    rui_window_close(ctx);
    long rss_closed = status_kb("VmRSS:");
    printf("rss after close: %ld KB (%+ld KB vs before the window)\n", rss_closed, rss_closed - rss_ctx);

    /* repeated open/close in one process */
    long first_cycle = 0;
    double tc = now_s();
    for (int c = 0; c < cycles; c++) {
        if (!rui_window_open(ctx, &d)) { fprintf(stderr, "reopen failed at %d\n", c); return 1; }
        step_until_drawn(ctx, 2);
        for (int i = 0; i < 10; i++) { rui_input_mouse_move(ctx, 300.0f + (float)i * 20, 200.0f); rui_window_step(ctx, build, NULL); }
        rui_window_close(ctx);
#if defined(__GLIBC__)
        if (getenv("BENCH_TRIM")) malloc_trim(0);
#endif
        long rss = status_kb("VmRSS:");
        if (c == 0) first_cycle = rss;
        if (c == cycles - 1 || (c + 1) % 10 == 0) printf("open/close cycle %3d: rss %ld KB (%+ld KB since cycle 1)\n", c + 1, rss, rss - first_cycle);
    }
    printf("open/close: %.1f ms per cycle\n", (now_s() - tc) * 1e3 / cycles);
    rui_stats st = rui_get_stats(ctx);
    printf("core: reserved %.2f MiB, atlas %u px, resets %u\n", (double)st.bytes_reserved / 1048576.0, st.atlas_size, st.atlas_resets);
    printf("peak rss: %ld KB (steady-state peak before resize/cycles %ld KB)\n", status_kb("VmHWM:"), hwm_steady);
    rui_destroy(ctx);
    return 0;
}
