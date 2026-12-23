/* Shared between the raylib backend files. Not public. */
#ifndef RAYUI_RL_INTERNAL_H
#define RAYUI_RL_INTERNAL_H
#include "rayui_raylib.h"

void rui__rl_draw(const rui_draw_list *dl, rui_window_stats *st); /* BeginDrawing + quads; caller calls EndDrawing */
void rui__rl_release(void);  /* frees GPU resources (before CloseWindow) */
void rui__rl_reset(void);    /* forget GPU state after a new window/context */
bool rui__rl_screenshot(const char *path); /* the current back buffer, at framebuffer size */

/* native.c: platform calls that need OS headers, kept away from raylib.h */
bool rui__native_cursor_pos(void *glfw_window, int *x, int *y); /* pointer in screen pixels */
void rui__native_ime_position(void *glfw_window, int x, int y, int h); /* caret in window pixels */
#endif
