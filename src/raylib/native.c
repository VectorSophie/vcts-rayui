/* Platform calls that need OS headers. Kept out of the files that include raylib.h (raylib's names collide with
 * windows.h). */
#include "rl_internal.h"

#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"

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

/* GLFW's X11 input context uses XIMPreeditNothing: the input method places its own window. */
void rui__native_ime_position(void *w, int x, int y, int h) { (void)w; (void)x; (void)y; (void)h; }

#else
bool rui__native_cursor_pos(void *w, int *x, int *y) { (void)w; (void)x; (void)y; return false; }
void rui__native_ime_position(void *w, int x, int y, int h) { (void)w; (void)x; (void)y; (void)h; }
#endif
