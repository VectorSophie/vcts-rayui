/* A representative interface used by golden tests and benchmarks: sidebar, grouped list, controls, popup. */
#ifndef RAYUI_SAMPLE_UI_H
#define RAYUI_SAMPLE_UI_H
#include "rayui.h"

typedef struct {
    int   selected;
    bool  toggle_a, toggle_b, check;
    char  search[64];
    int   rows;          /* rows in the virtualized list */
    int   clicks;
} sample_state;

void sample_state_init(sample_state *s, int rows);
/* Loads fonts from dir (NULL: RAYUI_FONT_DIR). Returns false if the fonts are missing. */
bool sample_fonts(rui_ctx *ctx, const char *dir);
void sample_ui(rui_ctx *ctx, sample_state *s);
#endif
