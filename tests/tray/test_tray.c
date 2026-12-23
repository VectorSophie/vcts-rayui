/* Linux tray backend against mock_host.py on a private session bus (see run_tray_test.sh). The C side reacts to the
 * host: it expects an activation at (10,20) and the "Quit" menu entry, sees the host restart, and answers a second
 * activation by changing its tooltip. */
#include "rayui_tray.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static atomic_int wakes;
static void on_wake(void *u) { (void)u; atomic_fetch_add(&wakes, 1); }

int main(void) {
    uint8_t icon[16 * 16 * 4];
    for (int i = 0; i < 16 * 16; i++) { icon[i * 4] = 255; icon[i * 4 + 1] = 0; icon[i * 4 + 2] = 0; icon[i * 4 + 3] = 255; }
    rui_tray_item items[] = {
        { 1, "Open", 0 }, { 0, NULL, RUI_TRAY_ITEM_SEPARATOR }, { 3, "Quit 종료", 0 }, { 4, "Pause", RUI_TRAY_ITEM_CHECKED },
    };
    rui_tray_desc d = { "rayui-test", "Test tray ✓", icon, 16, 16, items, 4, on_wake, NULL };
    rui_tray *t = rui_tray_create(&d);
    if (!t) { printf("CHECK create FAIL no session bus\n"); return 1; }
    printf("CHECK create ok (backend %s)\n", rui_tray_backend());
    int fails = 0, activations = 0;
    bool got_menu = false, lost = false, back = false;
    rui_tray_event ev;
    while (rui_tray_wait(t, &ev, 6.0)) {
        if (ev.type == RUI_TRAY_ACTIVATE) {
            activations++;
            if (activations == 1 && !(ev.x == 10 && ev.y == 20)) { printf("CHECK activate_pos FAIL %d,%d\n", ev.x, ev.y); fails++; }
            if (activations == 2) { rui_tray_set_tooltip(t, "Updated"); rui_tray_notify(t, "rayui", "notification body"); }
        } else if (ev.type == RUI_TRAY_MENU) {
            if (ev.item_id != 3) { printf("CHECK menu_id FAIL %d\n", ev.item_id); fails++; }
            got_menu = true;
        } else if (ev.type == RUI_TRAY_HOST_LOST) lost = true;
        else if (ev.type == RUI_TRAY_HOST_BACK) back = true;
        if (activations == 2 && got_menu && lost && back) break;
    }
    printf("CHECK c_activations %s %d\n", activations == 2 ? "ok" : "FAIL", activations);
    printf("CHECK c_menu %s\n", got_menu ? "ok" : "FAIL");
    printf("CHECK c_host_lost_back %s %d %d\n", lost && back ? "ok" : "FAIL", lost, back);
    printf("CHECK c_wake_callback %s %d\n", atomic_load(&wakes) >= 4 ? "ok" : "FAIL", atomic_load(&wakes));
    fails += !(activations == 2) + !got_menu + !(lost && back) + !(atomic_load(&wakes) >= 4);
    /* give the host time to read the updated tooltip before the item disappears */
    rui_tray_wait(t, &ev, 1.0);
    rui_tray_destroy(t);
    printf("CHECK destroy ok\n");
    return fails ? 1 : 0;
}
