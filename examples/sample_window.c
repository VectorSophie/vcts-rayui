/* Opens the test suite's sample interface in a real window. --shot <png> draws one frame, saves it and exits. */
#include "rayui_raylib.h"
#include "sample_ui.h"

#include <stdio.h>
#include <string.h>

static void build(rui_ctx *ctx, void *u) { sample_ui(ctx, u); }

int main(int argc, char **argv) {
    const char *shot = NULL;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    rui_ctx *ctx = rui_create(NULL);
    if (!ctx || !sample_fonts(ctx, NULL)) { fprintf(stderr, "fonts missing\n"); return 1; }
    sample_state s;
    sample_state_init(&s, 2000);
    rui_window_desc d = { "vcts-rayui sample", 900, 560, 640, 400, RUI_WIN_RESIZABLE, { 0, 0, 0, 0 } };
    if (!rui_window_open(ctx, &d)) { fprintf(stderr, "no window\n"); rui_destroy(ctx); return 1; }
    if (shot) {
        /* step until the window has been drawn visibly; a further step would sleep until input */
        while (rui_window_get_stats().frames_drawn < 2 && rui_window_step(ctx, build, &s)) {}
        if (!rui_window_screenshot(ctx, build, &s, shot)) fprintf(stderr, "screenshot failed: %s\n", shot);
        rui_window_close(ctx);
    } else {
        rui_window_run(ctx, build, &s);
    }
    rui_destroy(ctx);
    return 0;
}
