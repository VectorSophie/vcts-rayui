/* Stub tray for platforms without a backend (macOS for now, Linux without libdbus). */
#include "rayui_tray.h"

#include <stddef.h>

const char *rui_tray_backend(void) { return "none"; }
rui_tray *rui_tray_create(const rui_tray_desc *d) { (void)d; return NULL; }
void rui_tray_destroy(rui_tray *t) { (void)t; }
bool rui_tray_poll(rui_tray *t, rui_tray_event *e) { (void)t; (void)e; return false; }
bool rui_tray_wait(rui_tray *t, rui_tray_event *e, double s) { (void)t; (void)e; (void)s; return false; }
bool rui_tray_set_tooltip(rui_tray *t, const char *s) { (void)t; (void)s; return false; }
bool rui_tray_set_icon(rui_tray *t, const uint8_t *p, int w, int h) { (void)t; (void)p; (void)w; (void)h; return false; }
bool rui_tray_set_menu(rui_tray *t, const rui_tray_item *i, int n) { (void)t; (void)i; (void)n; return false; }
bool rui_tray_notify(rui_tray *t, const char *a, const char *b) { (void)t; (void)a; (void)b; return false; }
bool rui_tray_host_present(rui_tray *t) { (void)t; return false; }
