/* GPU backend against the software reference: the same draw list rendered by raylib (read back from the screen) and
 * by swr must match within rounding. Needs a display (Xvfb is fine); exits 77 (skipped) without one. */
#include "rayui_raylib.h"
#include "sample_ui.h"
#include "swr.h"
#include "test_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int t_checks, t_failed;
static sample_state S;
static void build(rui_ctx *ctx, void *u) { (void)u; sample_ui(ctx, &S); }

int main(void) {
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) { printf("SKIP: no display\n"); return 77; }
    rui_ctx *ctx = rui_create(NULL);
    if (!ctx || !sample_fonts(ctx, NULL)) return 2;
    sample_state_init(&S, 200);
    rui_window_desc d = { "gpu test", 640, 400, 0, 0, RUI_WIN_NO_VSYNC, { 0, 0, 0, 0 } };
    if (!rui_window_open(ctx, &d)) { printf("SKIP: no GL window\n"); return 77; }
    while (rui_window_get_stats().frames_drawn < 2 && rui_window_step(ctx, build, NULL)) {}
    rui_window_screenshot("gpu_frame.png");
    rui_window_step(ctx, build, NULL);
    swr_image ref = { 0 }, gpu = { 0 };
    swr_render(&ref, rui_get_draw_list(ctx)); /* the draw list of the frame just presented */
    rui_window_close(ctx);
    CHECK(swr_read_png(&gpu, "gpu_frame.png") == 0);
    CHECKF(gpu.w == ref.w && gpu.h == ref.h, "gpu %dx%d ref %dx%d", gpu.w, gpu.h, ref.w, ref.h);
    if (gpu.w == ref.w && gpu.h == ref.h) {
        int bad = 0, maxd = 0;
        for (int i = 0; i < ref.w * ref.h; i++)
            for (int c = 0; c < 3; c++) {
                int dd = abs((int)gpu.rgba[i * 4 + c] - (int)ref.rgba[i * 4 + c]);
                if (dd > maxd) maxd = dd;
                if (dd > 3) bad++;
            }
        CHECKF(bad < ref.w * ref.h / 500, "%d channel values differ by more than 3 (max %d)", bad, maxd);
        printf("gpu vs reference: %d values off by >3, max difference %d\n", bad, maxd);
        if (bad) swr_write_png(&ref, "gpu_reference.png");
    }
    swr_free(&ref); swr_free(&gpu);
    rui_destroy(ctx);
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
