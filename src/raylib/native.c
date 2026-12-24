/* Platform calls that need OS headers. Kept out of the files that include raylib.h (raylib's names collide with
 * windows.h). */
#include "rl_internal.h"

#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"

#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <imm.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include "GLFW/glfw3native.h"

bool rui__native_cursor_pos(void *w, int *x, int *y) {
    (void)w;
    POINT p;
    if (!GetCursorPos(&p)) return false;
    *x = p.x; *y = p.y;
    return true;
}

/* Places the IME composition and candidate windows at the caret (GLFW has no IME API). */
void rui__native_ime_position(void *w, int x, int y, int h) {
    static int lx = -1, ly = -1;
    if (x == lx && y == ly) return;
    lx = x; ly = y;
    HWND hwnd = glfwGetWin32Window((GLFWwindow *)w);
    HIMC imc = ImmGetContext(hwnd);
    if (!imc) return;
    COMPOSITIONFORM cf = { CFS_POINT, { x, y }, { 0, 0, 0, 0 } };
    ImmSetCompositionWindow(imc, &cf);
    CANDIDATEFORM cand = { 0, CFS_EXCLUDE, { x, y }, { x, y, x + 1, y + h } };
    ImmSetCandidateWindow(imc, &cand);
    ImmReleaseContext(hwnd, imc);
}

/* ---- inline IME composition --------------------------------------------------------------------------------------
 * GLFW has no WM_IME_* handling: the IME's own composition window shows the text being composed and the result
 * reaches GLFW as WM_CHAR. Subclassing the window (GLFW finds its window through a window property, so a subclass
 * is transparent to it) lets the composition be drawn inside the text field: the IME's composition window is hidden,
 * GCS_COMPSTR becomes rui_input_preedit and GCS_RESULTSTR becomes rui_input_char. Returning 0 from
 * WM_IME_COMPOSITION stops DefWindowProc from also sending the result as WM_IME_CHAR/WM_CHAR. */
static WNDPROC g_prev_proc;
static HWND    g_ime_hwnd;
static rui_ctx *g_ime_ctx;
static int     g_ime_enabled = -1;

static size_t enc8(uint32_t cp, char *o) {
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); o[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* UTF-16 -> codepoints; map[i] = UTF-8 offset of UTF-16 unit i (map[n] = total), out NULL to only emit chars */
static size_t utf16_walk(const wchar_t *w, int n, char *out, size_t cap, int *map, rui_ctx *emit) {
    size_t o = 0;
    for (int i = 0; i < n;) {
        uint32_t cp = w[i];
        int adv = 1;
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < n && w[i + 1] >= 0xDC00 && w[i + 1] < 0xE000) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (uint32_t)(w[i + 1] - 0xDC00);
            adv = 2;
        } else if (cp >= 0xD800 && cp < 0xE000) {
            cp = 0xFFFD;
        }
        if (map) { map[i] = (int)o; if (adv == 2) map[i + 1] = (int)o; }
        if (emit) rui_input_char(emit, cp);
        if (out) {
            char e[4];
            size_t k = enc8(cp, e);
            if (o + k >= cap) { n = i; break; }
            memcpy(out + o, e, k);
        }
        o += enc8(cp, (char[4]){ 0 });
        i += adv;
    }
    if (map) map[n] = (int)o;
    if (out) out[o < cap ? o : cap - 1] = 0;
    return o;
}

static void ime_composition(HWND h, LPARAM lp) {
    HIMC imc = ImmGetContext(h);
    if (!imc) return;
    wchar_t w[256];
    if (lp & GCS_RESULTSTR) {
        LONG bytes = ImmGetCompositionStringW(imc, GCS_RESULTSTR, w, sizeof w);
        if (bytes > 0) utf16_walk(w, (int)(bytes / 2), NULL, 0, NULL, g_ime_ctx);
        rui_input_preedit(g_ime_ctx, "", 0, 0, 0);
    }
    if (lp & GCS_COMPSTR) {
        LONG bytes = ImmGetCompositionStringW(imc, GCS_COMPSTR, w, sizeof w);
        int n = bytes > 0 ? (int)(bytes / 2) : 0;
        char utf8[256 * 3 + 1];
        int map[257];
        utf16_walk(w, n, utf8, sizeof utf8, map, NULL);
        LONG cur = (lp & GCS_CURSORPOS) ? (LOWORD(ImmGetCompositionStringW(imc, GCS_CURSORPOS, NULL, 0))) : n;
        BYTE attr[256];
        LONG an = (lp & GCS_COMPATTR) ? ImmGetCompositionStringW(imc, GCS_COMPATTR, attr, sizeof attr) : 0;
        int ts = -1, te = -1;
        for (int i = 0; i < an && i < n; i++)
            if (attr[i] == ATTR_TARGET_CONVERTED || attr[i] == ATTR_TARGET_NOTCONVERTED) { if (ts < 0) ts = i; te = i + 1; }
        if (cur < 0 || cur > n) cur = n;
        int t0 = ts >= 0 ? map[ts] : 0, t1 = ts >= 0 ? map[te] : 0;
        rui_input_preedit(g_ime_ctx, utf8, map[cur], t0, t1 - t0);
    } else if (!(lp & GCS_RESULTSTR)) {
        rui_input_preedit(g_ime_ctx, "", 0, 0, 0); /* composition cancelled */
    }
    ImmReleaseContext(h, imc);
}

static LRESULT CALLBACK ime_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (g_ime_ctx) {
        switch (m) {
        case WM_IME_SETCONTEXT:
            if (wp) lp &= ~(LPARAM)ISC_SHOWUICOMPOSITIONWINDOW; /* we draw the composition; keep the candidate list */
            break;
        case WM_IME_STARTCOMPOSITION:
            return 0;
        case WM_IME_COMPOSITION:
            ime_composition(h, lp);
            glfwPostEmptyEvent();
            return 0;
        case WM_IME_ENDCOMPOSITION:
            rui_input_preedit(g_ime_ctx, "", 0, 0, 0);
            glfwPostEmptyEvent();
            return 0;
        default:
            break;
        }
    }
    return CallWindowProcW(g_prev_proc, h, m, wp, lp);
}

void rui__native_ime_attach(void *w, rui_ctx *ctx) {
    HWND hwnd = glfwGetWin32Window((GLFWwindow *)w);
    if (!hwnd || g_prev_proc) return;
    g_ime_ctx = ctx;
    g_ime_hwnd = hwnd;
    g_ime_enabled = -1;
    g_prev_proc = (WNDPROC)SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)ime_proc);
}

void rui__native_ime_detach(void *w) {
    (void)w;
    if (!g_prev_proc || !g_ime_hwnd) return;
    if ((WNDPROC)GetWindowLongPtrW(g_ime_hwnd, GWLP_WNDPROC) == ime_proc) /* nobody subclassed after us */
        SetWindowLongPtrW(g_ime_hwnd, GWLP_WNDPROC, (LONG_PTR)g_prev_proc);
    ImmAssociateContextEx(g_ime_hwnd, NULL, IACE_DEFAULT);
    g_prev_proc = NULL; g_ime_hwnd = NULL; g_ime_ctx = NULL;
}

void rui__native_ime_update(void *w, rui_ctx *ctx, bool field) {
    HWND hwnd = glfwGetWin32Window((GLFWwindow *)w);
    if (!hwnd) return;
    if (rui_ime_take_reset(ctx)) { /* the field already committed the composition: drop the IME's copy */
        HIMC imc = ImmGetContext(hwnd);
        if (imc) { ImmNotifyIME(imc, NI_COMPOSITIONSTR, CPS_CANCEL, 0); ImmReleaseContext(hwnd, imc); }
    }
    /* The IME only while a text field has focus, so shortcuts typed elsewhere are not composed. */
    if ((int)field != g_ime_enabled) {
        ImmAssociateContextEx(hwnd, NULL, field ? IACE_DEFAULT : 0);
        g_ime_enabled = field;
    }
}

#elif defined(__linux__) && !defined(RAYUI_NO_X11)
#include <X11/Xlib.h>
#define GLFW_EXPOSE_NATIVE_X11
#include "GLFW/glfw3native.h"

bool rui__native_cursor_pos(void *w, int *x, int *y) {
    (void)w;
    if (glfwGetPlatform() != GLFW_PLATFORM_X11) return false;
    Display *d = glfwGetX11Display();
    if (!d) return false;
    Window root, child;
    int rx, ry, wx, wy;
    unsigned mask;
    if (!XQueryPointer(d, DefaultRootWindow(d), &root, &child, &rx, &ry, &wx, &wy, &mask)) return false;
    *x = rx; *y = ry;
    return true;
}

/* GLFW's X11 input context uses XIMPreeditNothing: the input method shows the composition in its own window and
 * GLFW delivers committed text, so there is no inline preedit on X11 (see docs/typography.md). */
void rui__native_ime_position(void *w, int x, int y, int h) { (void)w; (void)x; (void)y; (void)h; }
void rui__native_ime_attach(void *w, rui_ctx *ctx) { (void)w; (void)ctx; }
void rui__native_ime_detach(void *w) { (void)w; }
void rui__native_ime_update(void *w, rui_ctx *ctx, bool field) { (void)w; (void)field; rui_ime_take_reset(ctx); }

#else
bool rui__native_cursor_pos(void *w, int *x, int *y) { (void)w; (void)x; (void)y; return false; }
void rui__native_ime_position(void *w, int x, int y, int h) { (void)w; (void)x; (void)y; (void)h; }
void rui__native_ime_attach(void *w, rui_ctx *ctx) { (void)w; (void)ctx; }
void rui__native_ime_detach(void *w) { (void)w; }
void rui__native_ime_update(void *w, rui_ctx *ctx, bool field) { (void)w; (void)field; rui_ime_take_reset(ctx); }
#endif
