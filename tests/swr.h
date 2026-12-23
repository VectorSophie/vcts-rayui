/* Software reference renderer: draws a rui_draw_list into an RGBA8 buffer with the same quad semantics as the GPU
 * backend (nearest texel, source-over blending). Used by golden-image tests and the headless benchmarks. */
#ifndef RAYUI_SWR_H
#define RAYUI_SWR_H
#include "rayui.h"

typedef struct { uint8_t *rgba; int w, h; } swr_image;

void swr_render(swr_image *img, const rui_draw_list *dl); /* resizes img->rgba to the draw list's size */
void swr_free(swr_image *img);
int  swr_write_png(const swr_image *img, const char *path);
int  swr_read_png(swr_image *img, const char *path);
#endif
