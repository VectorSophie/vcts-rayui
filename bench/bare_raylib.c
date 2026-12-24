/* Bare raylib baseline for footprint and CPU comparisons (bench/measure_linux.py, tests/windows/validate.ps1): a
 * window that draws one line of text. "loop": the usual 60 fps loop; "wait":
 * raylib's EnableEventWaiting (redraws only on input). */
#include "raylib.h"
#include <string.h>
int main(int argc, char **argv) {
    int wait = argc > 1 && !strcmp(argv[1], "wait");
    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1280, 820, "bare raylib");
    SetTargetFPS(60);
    if (wait) EnableEventWaiting();
    while (!WindowShouldClose()) {
        BeginDrawing();
        ClearBackground(RAYWHITE);
        DrawText("bare raylib baseline", 20, 20, 20, DARKGRAY);
        EndDrawing();
    }
    CloseWindow();
}
