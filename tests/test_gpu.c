/* GPU backend against the software reference: the same draw list rendered by raylib (read back from the screen) and
 * by swr must match within rounding, for the sample interface (quads) and for custom paths in both windings
 * (triangles). Needs a display (Xvfb is fine); exits 77 (skipped) without one. */
#include "rayui_raylib.h"
#include "sample_ui.h"
#include "swr.h"
#include "test_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* GLFW (inside raylib) marks a window this way when its title-bar close button is pressed */
typedef struct GLFWwindow GLFWwindow;
GLFWwindow *glfwGetCurrentContext(void);
void glfwSetWindowShouldClose(GLFWwindow *window, int value);

int t_checks, t_failed;
static sample_state S;
static void build(rui_ctx *ctx, void *u) { (void)u; sample_ui(ctx, &S); }

/* custom paths: lines, a polyline (both turn directions), a filled area and a convex shape */
static void paths(rui_ctx *c, rui_rect r, void *u) {
    (void)u;
    rui_draw_line(c, r.x, r.y + 20, r.x + r.w, r.y + 20, 1, (rui_color){ 0, 220, 90, 255 });
    rui_draw_line(c, r.x + r.w, r.y + 40, r.x, r.y + 44, 3, (rui_color){ 60, 130, 255, 255 }); /* right to left */
    float xy[10] = { r.x + 20, r.y + 150, r.x + 80, r.y + 60, r.x + 140, r.y + 140, r.x + 200, r.y + 70, r.x + 260, r.y + 120 };
    rui_draw_polyline(c, xy, 5, 2, (rui_color){ 250, 210, 40, 255 });
    float area[8] = { r.x + 300, r.y + 150, r.x + 360, r.y + 90, r.x + 420, r.y + 130, r.x + 480, r.y + 80 };
    rui_draw_area(c, area, 4, r.y + 170, (rui_color){ 220, 60, 60, 160 });
    float tri[6] = { r.x + 520, r.y + 160, r.x + 600, r.y + 160, r.x + 560, r.y + 90 }; /* clockwise on screen */
    rui_draw_convex(c, tri, 3, (rui_color){ 180, 120, 255, 255 });
}
static void build_paths(rui_ctx *ctx, void *u) {
    (void)u;
    rui_box b = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1), .pad_l = 10, .pad_t = 10 };
    rui_box_begin(ctx, 0, &b);
    rui_custom(ctx, rui_fixed(620), rui_fixed(200), paths, NULL);
    rui_box_end(ctx);
}

static void compare(rui_ctx *ctx, rui_build_fn fn, const char *name) {
    char shot[64], refp[64];
    snprintf(shot, sizeof shot, "gpu_%s.png", name);
    snprintf(refp, sizeof refp, "gpu_%s_reference.png", name);
    /* a step sleeps until something needs a frame; with no input queued, only a wake ends that wait */
    for (int i = 0; i < 2; i++) { rui_window_wake(); rui_window_step(ctx, fn, NULL); }
    CHECK(rui_window_screenshot(ctx, fn, NULL, shot));
    swr_image ref = { 0 }, gpu = { 0 };
    swr_render(&ref, rui_get_draw_list(ctx)); /* the draw list of the frame just presented */
    CHECK(swr_read_png(&gpu, shot) == 0);
    CHECKF(gpu.w == ref.w && gpu.h == ref.h, "%s: gpu %dx%d ref %dx%d", name, gpu.w, gpu.h, ref.w, ref.h);
    if (gpu.w == ref.w && gpu.h == ref.h) {
        int bad = 0, maxd = 0;
        for (int i = 0; i < ref.w * ref.h; i++)
            for (int c = 0; c < 3; c++) {
                int dd = abs((int)gpu.rgba[i * 4 + c] - (int)ref.rgba[i * 4 + c]);
                if (dd > maxd) maxd = dd;
                if (dd > 3) bad++;
            }
        CHECKF(bad < ref.w * ref.h / 500, "%s: %d channel values differ by more than 3 (max %d)", name, bad, maxd);
        printf("%s: gpu vs reference: %d values off by >3, max difference %d\n", name, bad, maxd);
        if (bad) swr_write_png(&ref, refp);
    }
    swr_free(&ref); swr_free(&gpu);
}

/* text built while the window is hidden: its glyphs must still reach the GPU atlas when the window is drawn */
static int g_variant;
static void build_text(rui_ctx *ctx, void *u) {
    (void)u;
    rui_box b = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1), .pad_l = 10, .pad_t = 10, .gap = 4 };
    rui_box_begin(ctx, 0, &b);
    rui_text(ctx, "Sessions newest first, records keep no content", NULL);
    if (g_variant) rui_text(ctx, "Quartz jinx vexed by bold glyph waltz: 0123456789", NULL);
    rui_box_end(ctx);
}

int main(void) {
#if !defined(_WIN32) && !defined(__APPLE__) /* X11/Wayland: no display server means nothing to draw on */
    if (!getenv("DISPLAY") && !getenv("WAYLAND_DISPLAY")) { printf("SKIP: no display\n"); return 77; }
#endif
    rui_ctx *ctx = rui_create(NULL);
    if (!ctx || !sample_fonts(ctx, NULL)) return 2;
    sample_state_init(&S, 200);
    rui_window_desc d = { "gpu test", 640, 400, 0, 0, RUI_WIN_NO_VSYNC, { 0, 0, 0, 0 } };
    if (!rui_window_open(ctx, &d)) { printf("SKIP: no GL window\n"); return 77; }
    while (rui_window_get_stats().frames_drawn < 2 && rui_window_step(ctx, build, NULL)) {}
    compare(ctx, build, "frame");
    compare(ctx, build_paths, "paths");
    /* hidden: frames are built (new glyphs enter the atlas) but not drawn */
    rui_window_set_visible(false);
    g_variant = 1;
    for (int i = 0; i < 3; i++) { rui_window_wake(); rui_window_step(ctx, build_text, NULL); } /* hidden windows wait without timeouts */
    rui_window_set_visible(true);
    compare(ctx, build_text, "hidden_then_shown");
    rui_window_close(ctx);

    /* a tray application: starts hidden, and the close button hides instead of ending the loop */
    d.flags |= RUI_WIN_START_HIDDEN | RUI_WIN_HIDE_ON_CLOSE;
    CHECK(rui_window_open(ctx, &d));
    for (int i = 0; i < 3; i++) { rui_window_wake(); CHECK(rui_window_step(ctx, build, NULL)); }
    CHECKF(rui_window_get_stats().frames_drawn >= 1 && !rui_window_is_visible(), "drawn %d, visible %d",
           (int)rui_window_get_stats().frames_drawn, rui_window_is_visible());
    rui_window_set_visible(true);
    rui_window_wake();
    CHECK(rui_window_step(ctx, build, NULL) && rui_window_is_visible());
    glfwSetWindowShouldClose(glfwGetCurrentContext(), 1);
    rui_window_wake();
    CHECKF(rui_window_step(ctx, build, NULL) && !rui_window_is_visible(), "close button ended the loop or left it shown");
    rui_window_request_close();
    CHECK(!rui_window_step(ctx, build, NULL));
    rui_window_close(ctx);
    rui_destroy(ctx);
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
