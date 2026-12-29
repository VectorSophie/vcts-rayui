/* vcts-rayui raylib backend: one native window, an event-driven loop and GPU drawing of rui draw lists.
 *
 * raylib supports a single window per process, so this API is a singleton. The loop sleeps in the OS until input,
 * a timer the interface asked for (animations, rui_request_wake) or rui_window_wake() from another thread; it builds
 * frames only then, and draws only when the quad list changed. GLFW input callbacks are chained (raylib's still run),
 * so input that arrives while the loop sleeps is queued in order and nothing is lost between frames.
 *
 * The window is created hidden, placed on the target monitor at that monitor's scale, drawn once while hidden so every
 * glyph is rasterized at the final size, and only then shown. rui_window_close() destroys the window and the GL
 * context and frees every GPU resource; the rui_ctx stays valid and can open a window again. */
#ifndef RAYUI_RAYLIB_H
#define RAYUI_RAYLIB_H

#include "rayui.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    RUI_WIN_RESIZABLE    = 1 << 0,
    RUI_WIN_UNDECORATED  = 1 << 1,
    RUI_WIN_TOPMOST      = 1 << 2,
    RUI_WIN_PLACE_CURSOR = 1 << 3, /* centre on the monitor under the pointer (default: primary monitor) */
    RUI_WIN_PLACE_ANCHOR = 1 << 4, /* next to `anchor` (screen coordinates, e.g. a tray icon) */
    RUI_WIN_HIDE_ON_BLUR = 1 << 5, /* flyout behaviour: hide when focus leaves the window */
    RUI_WIN_NO_VSYNC     = 1 << 6,
    RUI_WIN_START_HIDDEN = 1 << 7, /* stay hidden after the first (hidden) frame: tray applications */
    RUI_WIN_HIDE_ON_CLOSE = 1 << 8 /* the title-bar close button hides the window; rui_window_request_close still ends */
};

typedef struct {
    const char *title;
    int         width, height;          /* logical units */
    int         min_width, min_height;  /* resizable windows */
    unsigned    flags;
    rui_rect    anchor;                 /* RUI_WIN_PLACE_ANCHOR, screen pixels */
} rui_window_desc;

typedef void (*rui_build_fn)(rui_ctx *ctx, void *user);

/* Handle for rui_draw_image / rui_image from a raylib Texture2D: rui_rl_texture(tex.id). */
static inline uint64_t rui_rl_texture(unsigned int raylib_texture_id) { return (uint64_t)raylib_texture_id; }

bool rui_window_open(rui_ctx *ctx, const rui_window_desc *desc);
void rui_window_close(rui_ctx *ctx);     /* frees the window, GL context and textures; a no-op for any context but
                                            * the one that opened it (NULL included); inside a build it ends the
                                            * loop after the frame instead */
bool rui_window_is_open(void);

/* One iteration: sleep until something needs a frame, build until layout settles, draw if anything changed.
 * Returns false once the user asked to close the window (the window is still open; call rui_window_close). */
bool rui_window_step(rui_ctx *ctx, rui_build_fn build, void *user);
/* Steps until close is requested, then closes the window. */
void rui_window_run(rui_ctx *ctx, rui_build_fn build, void *user);

void rui_window_wake(void);              /* thread-safe; makes the next (or current) wait return and build a frame */
void rui_window_request_close(void);
void rui_window_set_visible(bool visible); /* hidden windows draw nothing and wait without timeouts */
bool rui_window_is_visible(void);
void rui_window_focus(void);
void rui_window_set_title(const char *utf8);
void rui_window_place_near(rui_rect anchor); /* screen pixels; uses rui_place_near on the anchor's monitor */
float rui_window_scale(void);

typedef struct {
    uint64_t waits;          /* times the loop slept */
    uint64_t wakeups;        /* times a sleep ended */
    uint64_t frames_built;   /* rui frames run (including layout settle passes) */
    uint64_t frames_drawn;   /* frames sent to the GPU */
    uint64_t atlas_uploads;  /* full texture (re)creations */
    uint64_t atlas_row_uploads;
    double   last_build_ms, last_draw_ms;
} rui_window_stats;
rui_window_stats rui_window_get_stats(void);

/* Builds and draws a frame now and saves it as PNG. For documentation and tests. Returns false if no window is open
 * or the file could not be written. */
bool rui_window_screenshot(rui_ctx *ctx, rui_build_fn build, void *user, const char *path);

#ifdef __cplusplus
}
#endif
#endif
