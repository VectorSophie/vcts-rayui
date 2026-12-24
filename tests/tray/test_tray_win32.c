/* Win32 tray: the application is told to quit when the session ends or an installer's Restart Manager closes it
 * (WM_ENDSESSION), or when anything outside the library closes the tray window; rui_tray_destroy still tears it
 * down. Without this an upgrade found the tray application holding its executable. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "rayui_tray.h"
#include "test_util.h"

#include <stdio.h>

int t_checks, t_failed;

static int next_event(rui_tray *t, rui_tray_event *e) {
    for (int i = 0; i < 100; i++) { /* 1 s: the tray thread handles the message */
        if (rui_tray_poll(t, e) && e->type != RUI_TRAY_HOST_BACK && e->type != RUI_TRAY_HOST_LOST) return 1;
        Sleep(10);
    }
    return 0;
}

int main(void) {
    static const uint8_t px[4 * 16 * 16] = { 0 };
    rui_tray_desc d = { "test-session-end", "test", px, 16, 16, NULL, 0, NULL, NULL };
    rui_tray *t = rui_tray_create(&d);
    if (!t) { printf("SKIP: no tray\n"); return 77; }
    HWND w = FindWindowW(L"rayui-tray-test-session-end", NULL);
    CHECK(w != NULL);
    rui_tray_event e;
    CHECK(SendMessageW(w, WM_QUERYENDSESSION, 0, ENDSESSION_CLOSEAPP) == TRUE);
    SendMessageW(w, WM_ENDSESSION, FALSE, 0); /* the session continues: nothing to do */
    CHECK(!next_event(t, &e));
    SendMessageW(w, WM_ENDSESSION, TRUE, ENDSESSION_CLOSEAPP);
    CHECKF(next_event(t, &e) && e.type == RUI_TRAY_SESSION_END, "no session-end event after WM_ENDSESSION");
    SendMessageW(w, WM_CLOSE, 0, 0);
    CHECKF(next_event(t, &e) && e.type == RUI_TRAY_SESSION_END, "no session-end event after WM_CLOSE");
    CHECKF(IsWindow(w), "an outside WM_CLOSE destroyed the tray window");
    rui_tray_destroy(t);
    CHECKF(!IsWindow(w), "rui_tray_destroy left the window");
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
