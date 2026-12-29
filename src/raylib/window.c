/* Window lifecycle and the event-driven loop on raylib + its bundled GLFW.
 *
 * raylib's EnableEventWaiting() blocks in glfwWaitEvents() with no timeout and no cross-thread wake, so this file
 * drives GLFW directly for waiting (glfwWaitEventsTimeout, glfwPostEmptyEvent) and chains GLFW's input callbacks to
 * feed rui's ordered event queue while still calling raylib's own handlers. */
#include "rayui_raylib.h"
#include "rl_internal.h"

#include "raylib.h"
#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif

/* atomics for rui_window_wake (any thread): C11 atomics, or Interlocked intrinsics on MSVC, whose <stdatomic.h> needs
 * an experimental flag. <intrin.h> rather than <windows.h>, whose names collide with raylib.h. */
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
typedef volatile long rui_atomic;
#define ATOMIC_SET(p, v) ((void)_InterlockedExchange((p), (v)))
#define ATOMIC_GET(p) _InterlockedCompareExchange((p), 0, 0)
#define ATOMIC_XCHG(p, v) _InterlockedExchange((p), (v))
#define ATOMIC_CAS(p, expect, v) (_InterlockedCompareExchange((p), (v), (expect)) == (expect))
#else
#include <stdatomic.h>
typedef atomic_long rui_atomic;
#define ATOMIC_SET(p, v) atomic_store((p), (v))
#define ATOMIC_GET(p) atomic_load(p)
#define ATOMIC_XCHG(p, v) atomic_exchange((p), (v))
static inline bool atomic_cas_long(rui_atomic *p, long expect, long v) { return atomic_compare_exchange_strong(p, &expect, v); }
#define ATOMIC_CAS(p, expect, v) atomic_cas_long((p), (expect), (v))
#endif

/* Spin lock held across "is GLFW up?" + glfwPostEmptyEvent in rui_window_wake, and while close takes GLFW down: a wake
 * that passed the check must not post into a terminated GLFW. Both critical sections are a few instructions. */
static rui_atomic g_wake_lock;
static void wake_lock(void) { while (!ATOMIC_CAS(&g_wake_lock, 0, 1)) {} }
static void wake_unlock(void) { ATOMIC_SET(&g_wake_lock, 0); }

static struct {
    rui_ctx     *ctx;
    GLFWwindow  *win;
    bool         open, visible, close_requested, focused;
    bool         building;          /* inside a build callback: closing now would end GLFW under it */
    unsigned     flags;
    float        scale;
    int          lw, lh;            /* logical size */
    int          min_w, min_h;
    double       deadline;          /* absolute time a timer wants a frame, < 0 none */
    double       last_frame;        /* when the last frame was built */
    double       min_interval;      /* 1 / monitor refresh rate: frames are never built faster */
    rui_atomic   open_flag;         /* for rui_window_wake from other threads */
    bool         need_frame;        /* input, resize, expose, first frame */
    rui_atomic   woken;
    rui_window_stats stats;
    char         shot_path[512];
    bool         shot_ok;
    int          cursor;
    GLFWcursor  *cursors[5];        /* rui_cursor kinds: created once per window (raylib creates one per call) */
    /* chained raylib callbacks */
    GLFWkeyfun          prev_key;
    GLFWcharfun         prev_char;
    GLFWmousebuttonfun  prev_button;
    GLFWcursorposfun    prev_pos;
    GLFWscrollfun       prev_scroll;
    GLFWcursorenterfun  prev_enter;
    GLFWwindowfocusfun  prev_focus;
    GLFWframebuffersizefun prev_fbsize;
    GLFWwindowcontentscalefun prev_scale;
    GLFWwindowrefreshfun prev_refresh;
    GLFWwindowiconifyfun prev_iconify;
} W;

/* ---- input translation ---------------------------------------------------------------------------------------- */
static int mods_of(int m) {
    return ((m & GLFW_MOD_SHIFT) ? RUI_MOD_SHIFT : 0) | ((m & GLFW_MOD_CONTROL) ? RUI_MOD_CTRL : 0) |
           ((m & GLFW_MOD_ALT) ? RUI_MOD_ALT : 0) | ((m & GLFW_MOD_SUPER) ? RUI_MOD_SUPER : 0);
}

static rui_key key_of(int k) {
    switch (k) {
    case GLFW_KEY_TAB: return RUI_KEY_TAB;
    case GLFW_KEY_ENTER: case GLFW_KEY_KP_ENTER: return RUI_KEY_ENTER;
    case GLFW_KEY_ESCAPE: return RUI_KEY_ESCAPE;
    case GLFW_KEY_SPACE: return RUI_KEY_SPACE;
    case GLFW_KEY_BACKSPACE: return RUI_KEY_BACKSPACE;
    case GLFW_KEY_DELETE: return RUI_KEY_DELETE;
    case GLFW_KEY_LEFT: return RUI_KEY_LEFT;
    case GLFW_KEY_RIGHT: return RUI_KEY_RIGHT;
    case GLFW_KEY_UP: return RUI_KEY_UP;
    case GLFW_KEY_DOWN: return RUI_KEY_DOWN;
    case GLFW_KEY_HOME: return RUI_KEY_HOME;
    case GLFW_KEY_END: return RUI_KEY_END;
    case GLFW_KEY_PAGE_UP: return RUI_KEY_PAGE_UP;
    case GLFW_KEY_PAGE_DOWN: return RUI_KEY_PAGE_DOWN;
    case GLFW_KEY_A: return RUI_KEY_A;
    case GLFW_KEY_C: return RUI_KEY_C;
    case GLFW_KEY_V: return RUI_KEY_V;
    case GLFW_KEY_X: return RUI_KEY_X;
    default: return RUI_KEY_NONE;
    }
}

static void on_key(GLFWwindow *w, int key, int sc, int action, int mods) {
    if (W.prev_key) W.prev_key(w, key, sc, action, mods);
    rui_key k = key_of(key);
    if (k != RUI_KEY_NONE && W.ctx) rui_input_key(W.ctx, k, mods_of(mods), action != GLFW_RELEASE, action == GLFW_REPEAT);
    W.need_frame = true;
}
static void on_char(GLFWwindow *w, unsigned cp) {
    if (W.prev_char) W.prev_char(w, cp);
    if (W.ctx) rui_input_char(W.ctx, cp);
    W.need_frame = true;
}
static void on_button(GLFWwindow *w, int b, int action, int mods) {
    if (W.prev_button) W.prev_button(w, b, action, mods);
    int rb = b == GLFW_MOUSE_BUTTON_LEFT ? RUI_MOUSE_LEFT : b == GLFW_MOUSE_BUTTON_RIGHT ? RUI_MOUSE_RIGHT
           : b == GLFW_MOUSE_BUTTON_MIDDLE ? RUI_MOUSE_MIDDLE : -1;
    if (rb >= 0 && W.ctx) rui_input_mouse_button(W.ctx, rb, action == GLFW_PRESS);
    W.need_frame = true;
}
static void on_pos(GLFWwindow *w, double x, double y) {
    if (W.prev_pos) W.prev_pos(w, x, y);
    if (W.ctx) rui_input_mouse_move(W.ctx, (float)(x / W.scale), (float)(y / W.scale));
    W.need_frame = true;
}
static void on_scroll(GLFWwindow *w, double dx, double dy) {
    if (W.prev_scroll) W.prev_scroll(w, dx, dy);
    if (W.ctx) rui_input_scroll(W.ctx, (float)dx, (float)dy);
    W.need_frame = true;
}
static void on_enter(GLFWwindow *w, int entered) {
    if (W.prev_enter) W.prev_enter(w, entered);
    if (!entered && W.ctx) rui_input_mouse_leave(W.ctx);
    W.need_frame = true;
}
static void on_focus(GLFWwindow *w, int focused) {
    if (W.prev_focus) W.prev_focus(w, focused);
    W.focused = focused != 0;
    if (W.ctx) rui_input_focus(W.ctx, W.focused);
    if (!focused && (W.flags & RUI_WIN_HIDE_ON_BLUR)) rui_window_set_visible(false);
    W.need_frame = true;
}
static void on_fbsize(GLFWwindow *w, int fw, int fh) {
    if (W.prev_fbsize) W.prev_fbsize(w, fw, fh);
    if (fw > 0 && fh > 0) { W.lw = (int)lroundf((float)fw / W.scale); W.lh = (int)lroundf((float)fh / W.scale); }
    W.need_frame = true;
}
static void on_content_scale(GLFWwindow *w, float sx, float sy) {
    if (W.prev_scale) W.prev_scale(w, sx, sy);
    (void)sy;
    if (sx > 0 && fabsf(sx - W.scale) > 0.01f && !getenv("RAYUI_SCALE")) {
        /* moved to a monitor with another scale: keep the logical size; glyphs re-rasterize at the new pixel size */
        W.scale = sx;
        if (W.min_w > 0 && W.min_h > 0)
            glfwSetWindowSizeLimits(w, (int)((float)W.min_w * sx), (int)((float)W.min_h * sx), GLFW_DONT_CARE, GLFW_DONT_CARE);
        glfwSetWindowSize(w, (int)lroundf((float)W.lw * sx), (int)lroundf((float)W.lh * sx));
        if (W.ctx) rui_invalidate(W.ctx);
    }
    W.need_frame = true;
}
static void on_refresh(GLFWwindow *w) {
    if (W.prev_refresh) W.prev_refresh(w);
    if (W.ctx) rui_invalidate(W.ctx); /* the system lost our pixels (expose): draw again even if nothing changed */
    W.need_frame = true;
}
static void on_iconify(GLFWwindow *w, int iconified) {
    if (W.prev_iconify) W.prev_iconify(w, iconified);
    if (!iconified && W.ctx) rui_invalidate(W.ctx);
    W.need_frame = true;
}

static const char *clip_get(void *u) { (void)u; return GetClipboardText(); }
static void clip_set(void *u, const char *s) { (void)u; SetClipboardText(s); }

/* ---- placement ------------------------------------------------------------------------------------------------ */
typedef struct { int x, y, w, h; float scale; } mon_info;

static bool monitor_at(int px, int py, mon_info *out) {
    int n = 0;
    GLFWmonitor **mons = glfwGetMonitors(&n);
    GLFWmonitor *best = n > 0 ? mons[0] : NULL;
    for (int i = 0; i < n; i++) {
        int x, y, w, h;
        glfwGetMonitorWorkarea(mons[i], &x, &y, &w, &h);
        int mx, my;
        glfwGetMonitorPos(mons[i], &mx, &my);
        const GLFWvidmode *vm = glfwGetVideoMode(mons[i]);
        if (vm && px >= mx && py >= my && px < mx + vm->width && py < my + vm->height) { best = mons[i]; break; }
    }
    if (!best) return false;
    glfwGetMonitorWorkarea(best, &out->x, &out->y, &out->w, &out->h);
    float sx = 1, sy = 1;
    glfwGetMonitorContentScale(best, &sx, &sy);
    out->scale = sx > 0 ? sx : 1;
    return true;
}

static void place(const rui_window_desc *d) {
    int cx = 0, cy = 0;
    bool have = false;
    if (d && (d->flags & RUI_WIN_PLACE_ANCHOR)) { cx = (int)(d->anchor.x + d->anchor.w / 2); cy = (int)(d->anchor.y + d->anchor.h / 2); have = true; }
    else if (d && (d->flags & RUI_WIN_PLACE_CURSOR)) have = rui__native_cursor_pos(W.win, &cx, &cy);
    if (!have) {
        GLFWmonitor *pm = glfwGetPrimaryMonitor();
        if (pm) { int x, y; glfwGetMonitorPos(pm, &x, &y); const GLFWvidmode *vm = glfwGetVideoMode(pm); cx = x + (vm ? vm->width / 2 : 0); cy = y + (vm ? vm->height / 2 : 0); }
    }
    mon_info m;
    if (!monitor_at(cx, cy, &m)) return;
    W.scale = m.scale;
    const char *force = getenv("RAYUI_SCALE"); /* screenshots and tests at fractional scales on any display */
    if (force && atof(force) >= 0.5 && atof(force) <= 4.0) W.scale = (float)atof(force);
    int pw = (int)lroundf((float)W.lw * W.scale), ph = (int)lroundf((float)W.lh * W.scale);
    glfwSetWindowSize(W.win, pw, ph);
    rui_rect work = { (float)m.x, (float)m.y, (float)m.w, (float)m.h };
    rui_rect r;
    if (d && (d->flags & RUI_WIN_PLACE_ANCHOR)) r = rui_place_near(d->anchor, (float)pw, (float)ph, work, 12.0f * W.scale);
    else { r.x = work.x + (work.w - (float)pw) / 2; r.y = work.y + (work.h - (float)ph) / 2; }
    glfwSetWindowPos(W.win, (int)r.x, (int)r.y);
}

static void build_and_draw(rui_ctx *ctx, rui_build_fn build, void *user);
static double now(void);

/* ---- lifecycle ------------------------------------------------------------------------------------------------ */
bool rui_window_open(rui_ctx *ctx, const rui_window_desc *d) {
    if (W.open || !ctx) return false;
    rui_window_desc def = { "vcts-rayui", 480, 360, 0, 0, 0, { 0, 0, 0, 0 } };
    if (!d) d = &def;
    memset(&W.stats, 0, sizeof W.stats);
    W.ctx = ctx;
    W.flags = d->flags;
    W.lw = d->width > 0 ? d->width : 480;
    W.lh = d->height > 0 ? d->height : 360;
    W.min_w = d->min_width; W.min_h = d->min_height;
    W.scale = 1;

    /* ALWAYS_RUN: otherwise raylib's PollInputEvents (inside EndDrawing) blocks in glfwWaitEvents while minimized,
     * where neither wakes, timers nor close requests reach this loop. We do our own waiting. */
    unsigned flags = FLAG_WINDOW_HIDDEN | FLAG_WINDOW_ALWAYS_RUN;
    if (!(d->flags & RUI_WIN_NO_VSYNC)) flags |= FLAG_VSYNC_HINT;
    if (d->flags & RUI_WIN_RESIZABLE) flags |= FLAG_WINDOW_RESIZABLE;
    if (d->flags & RUI_WIN_UNDECORATED) flags |= FLAG_WINDOW_UNDECORATED;
    if (d->flags & RUI_WIN_TOPMOST) flags |= FLAG_WINDOW_TOPMOST;
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(flags);
    InitWindow(W.lw, W.lh, d->title ? d->title : "");
    if (!IsWindowReady()) { W.ctx = NULL; return false; }
    SetExitKey(KEY_NULL);  /* raylib closes on Escape by default; Escape belongs to the interface */
    /* raylib ORs config flags into global state that CloseWindow keeps, so a second window inherits the first one's
     * options; drop the ones this window did not ask for */
    const unsigned optional = FLAG_VSYNC_HINT | FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_UNDECORATED | FLAG_WINDOW_TOPMOST;
    for (unsigned bit = 1; bit; bit <<= 1)
        if ((optional & bit) && !(flags & bit) && IsWindowState(bit)) ClearWindowState(bit);
    W.win = glfwGetCurrentContext();
    W.open = true;
    ATOMIC_SET(&W.open_flag, 1);
    {
        GLFWmonitor *pm = glfwGetPrimaryMonitor();
        const GLFWvidmode *vm = pm ? glfwGetVideoMode(pm) : NULL;
        int hz = vm && vm->refreshRate >= 30 && vm->refreshRate <= 500 ? vm->refreshRate : 60;
        W.min_interval = 1.0 / (double)hz;
        W.last_frame = 0;
    }
    W.close_requested = false;
    W.visible = false;
    W.focused = true;
    W.deadline = -1;
    W.cursor = -1;
    ATOMIC_SET(&W.woken, 0);

    W.prev_key = glfwSetKeyCallback(W.win, on_key);
    W.prev_char = glfwSetCharCallback(W.win, on_char);
    W.prev_button = glfwSetMouseButtonCallback(W.win, on_button);
    W.prev_pos = glfwSetCursorPosCallback(W.win, on_pos);
    W.prev_scroll = glfwSetScrollCallback(W.win, on_scroll);
    W.prev_enter = glfwSetCursorEnterCallback(W.win, on_enter);
    W.prev_focus = glfwSetWindowFocusCallback(W.win, on_focus);
    W.prev_fbsize = glfwSetFramebufferSizeCallback(W.win, on_fbsize);
    W.prev_scale = glfwSetWindowContentScaleCallback(W.win, on_content_scale);
    W.prev_refresh = glfwSetWindowRefreshCallback(W.win, on_refresh);
    W.prev_iconify = glfwSetWindowIconifyCallback(W.win, on_iconify);
    rui_set_clipboard(ctx, clip_get, clip_set, NULL);
    rui__native_ime_attach(W.win, ctx);

    place(d);
    if (W.min_w > 0 && W.min_h > 0)
        glfwSetWindowSizeLimits(W.win, (int)((float)W.min_w * W.scale), (int)((float)W.min_h * W.scale), GLFW_DONT_CARE, GLFW_DONT_CARE);
    rui__rl_reset();
    rui_invalidate(ctx);
    W.need_frame = true;
    return true;
}

void rui_window_set_visible(bool visible) {
    if (!W.open || visible == W.visible) return;
    W.visible = visible;
    if (visible) {
        glfwShowWindow(W.win);
        if (glfwGetWindowAttrib(W.win, GLFW_ICONIFIED)) glfwRestoreWindow(W.win);
        glfwFocusWindow(W.win);
        if (W.ctx) rui_invalidate(W.ctx);
    }
    else glfwHideWindow(W.win);
    W.need_frame = true;
}

bool rui_window_is_visible(void) { return W.open && W.visible; }
bool rui_window_is_open(void) { return W.open; }
void rui_window_focus(void) {
    if (!W.open) return;
    if (glfwGetWindowAttrib(W.win, GLFW_ICONIFIED)) glfwRestoreWindow(W.win); /* focusing alone shows nothing */
    glfwFocusWindow(W.win);
}
void rui_window_set_title(const char *s) { if (W.open && s) glfwSetWindowTitle(W.win, s); }
void rui_window_request_close(void) { W.close_requested = true; rui_window_wake(); }
float rui_window_scale(void) { return W.scale; }
rui_window_stats rui_window_get_stats(void) { return W.stats; }

void rui_window_place_near(rui_rect anchor) {
    if (!W.open) return;
    rui_window_desc d;
    memset(&d, 0, sizeof d);
    d.flags = RUI_WIN_PLACE_ANCHOR;
    d.anchor = anchor;
    place(&d);
}

void rui_window_wake(void) {
    ATOMIC_SET(&W.woken, 1);
    wake_lock();
    if (ATOMIC_GET(&W.open_flag)) glfwPostEmptyEvent(); /* callable from any thread, but only while GLFW is up */
    wake_unlock();
}

bool rui_window_screenshot(rui_ctx *ctx, rui_build_fn build, void *user, const char *path) {
    if (!W.open || !ctx || ctx != W.ctx || W.building || !path || !*path) return false;
    snprintf(W.shot_path, sizeof W.shot_path, "%s", path);
    rui_invalidate(ctx);
    glfwPollEvents();
    bool was_visible = W.visible;
    W.visible = true; /* a hidden window still has a back buffer to read */
    build_and_draw(ctx, build, user);
    W.visible = was_visible;
    W.last_frame = now();
    bool ok = W.shot_ok;
    W.shot_ok = false;
    return ok;
}

void rui_window_close(rui_ctx *ctx) {
    if (!W.open || ctx != W.ctx) return; /* only the context that opened the window closes it */
    if (W.building) { W.close_requested = true; return; } /* ends the loop after this frame */
    wake_lock();
    ATOMIC_SET(&W.open_flag, 0);
    wake_unlock();
    for (int i = 0; i < 5; i++) if (W.cursors[i]) { glfwDestroyCursor(W.cursors[i]); W.cursors[i] = NULL; }
    rui__native_ime_detach(W.win);
    rui__rl_release();
    CloseWindow();
    if (W.ctx) rui_set_clipboard(W.ctx, NULL, NULL, NULL);
    W.open = false;
    W.visible = false;
    W.win = NULL;
    W.ctx = NULL;
#if defined(__GLIBC__)
    /* The GL driver frees tens of megabytes on teardown, but glibc keeps freed heap: measured 115 MB vs 71 MB RSS
     * after 30 open/close cycles on Mesa llvmpipe. Returning it is what makes closing the window worth it. */
    malloc_trim(0);
#endif
}

/* ---- the loop ------------------------------------------------------------------------------------------------- */
static double now(void) { return glfwGetTime(); }

static void build_and_draw(rui_ctx *ctx, rui_build_fn build, void *user) {
    double t0 = now();
    rui_frame_result r;
    bool changed = false;
    int pass = 0;
    do {
        rui_begin_frame(ctx, (float)W.lw, (float)W.lh, W.scale, now());
        W.building = true;
        if (build) build(ctx, user);
        W.building = false;
        r = rui_end_frame(ctx);
        changed |= r.changed;
        W.stats.frames_built++;
        if (r.again && pass + 1 < 4) rui__rl_skip(rui_get_draw_list(ctx)); /* only the last pass is drawn */
    } while (r.again && ++pass < 4);
    W.deadline = r.wake_in >= 0 ? now() + r.wake_in : -1;
    W.stats.last_build_ms = (now() - t0) * 1000.0;

    static const int shapes[5] = { GLFW_ARROW_CURSOR, GLFW_IBEAM_CURSOR, GLFW_POINTING_HAND_CURSOR, GLFW_RESIZE_EW_CURSOR,
                                   GLFW_RESIZE_NS_CURSOR };
    int cur = (int)rui_cursor_hint(ctx);
    if (cur < 0 || cur > 4) cur = 0;
    if (cur != W.cursor) {
        if (!W.cursors[cur]) W.cursors[cur] = glfwCreateStandardCursor(shapes[cur]);
        glfwSetCursor(W.win, W.cursors[cur]);
        W.cursor = cur;
    }
    rui_rect caret;
    bool field = rui_text_input_caret(ctx, &caret);
    if (field) rui__native_ime_position(W.win, (int)(caret.x * W.scale), (int)(caret.y * W.scale), (int)(caret.h * W.scale));
    rui__native_ime_update(W.win, ctx, field);

    if (!W.shot_path[0] && (!changed || !W.visible || IsWindowMinimized())) {
        rui__rl_skip(rui_get_draw_list(ctx));
        return;
    }
    double d0 = now();
    rui__rl_draw(rui_get_draw_list(ctx), &W.stats);
    if (W.shot_path[0]) { W.shot_ok = rui__rl_screenshot(W.shot_path); W.shot_path[0] = 0; }
    EndDrawing(); /* swaps and polls; with vsync the swap waits for the display, without spinning */
    W.stats.frames_drawn++;
    W.stats.last_draw_ms = (now() - d0) * 1000.0;
}

bool rui_window_step(rui_ctx *ctx, rui_build_fn build, void *user) {
    if (!W.open || ctx != W.ctx || W.building) return false;
    if (!W.need_frame && !ATOMIC_GET(&W.woken) && !rui_input_pending(ctx)) {
        W.stats.waits++;
        bool idle = !W.visible || IsWindowMinimized() || W.deadline < 0;
        if (idle) glfwWaitEvents();
        else {
            double left = W.deadline - now();
            if (left > 0) glfwWaitEventsTimeout(left);
            else glfwPollEvents();
        }
        W.stats.wakeups++;
    } else {
        glfwPollEvents();
    }
    if (glfwWindowShouldClose(W.win)) {
        glfwSetWindowShouldClose(W.win, GLFW_FALSE);
        if (W.flags & RUI_WIN_HIDE_ON_CLOSE) rui_window_set_visible(false);
        else W.close_requested = true;
    }
    if (W.close_requested) return false;

    bool timer = W.deadline >= 0 && now() >= W.deadline;
    bool want = W.need_frame || timer || ATOMIC_GET(&W.woken) || rui_input_pending(ctx);
    if (!want) return true;
    /* pace: never build faster than the display refreshes. Input arriving in between stays queued (in order) and is
     * handled by the next frame; without this a burst of wakeups (e.g. 200 events/s from a worker) draws 200 frames
     * per second where the display can show 60. */
    double since = now() - W.last_frame;
    if (W.visible && W.last_frame > 0 && since < W.min_interval) {
        glfwWaitEventsTimeout(W.min_interval - since);
        W.stats.waits++;
        return !W.close_requested;
    }
    ATOMIC_SET(&W.woken, 0);
    W.need_frame = false;
    W.last_frame = now();
    if (!W.visible && W.stats.frames_drawn == 0) {
        /* first frame: draw hidden so glyphs are rasterized at the final scale, then show */
        W.visible = true;
        build_and_draw(ctx, build, user);
        W.visible = false;
        if (!(W.flags & RUI_WIN_START_HIDDEN)) rui_window_set_visible(true);
        W.need_frame = true;
        W.last_frame = 0;
    } else {
        build_and_draw(ctx, build, user);
    }
    return !W.close_requested;
}

void rui_window_run(rui_ctx *ctx, rui_build_fn build, void *user) {
    while (rui_window_step(ctx, build, user)) {}
    rui_window_close(ctx);
}
