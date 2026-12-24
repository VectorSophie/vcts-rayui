/* vcts-rayui tray: a native status icon with a menu, and system notifications. Independent of rendering: it never
 * loads GL and does not need a window, so a resident process can keep an icon while its UI window is closed.
 *
 * Each tray runs on its own thread, blocked in the OS (poll(2) on the D-Bus socket on Linux, GetMessage on Windows),
 * so an idle tray costs no CPU and a modal tray menu cannot stall the UI thread. Clicks and menu choices are queued;
 * the optional `wake` callback runs on the tray thread after each event (pass rui_window_wake to wake a window loop).
 *
 * Backends: Windows uses Shell_NotifyIconW (re-added after Explorer restarts). Linux uses StatusNotifierItem and
 * com.canonical.dbusmenu over the session bus (KDE Plasma, GNOME with the AppIndicator extension, most other desktops),
 * re-registering when the host restarts. Other platforms build a stub whose create returns NULL. */
#ifndef RAYUI_TRAY_H
#define RAYUI_TRAY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rui_tray rui_tray;

enum { RUI_TRAY_ITEM_SEPARATOR = 1, RUI_TRAY_ITEM_DISABLED = 2, RUI_TRAY_ITEM_CHECKABLE = 4, RUI_TRAY_ITEM_CHECKED = 8 };

typedef struct {
    int         id;      /* > 0, reported back in RUI_TRAY_MENU events */
    const char *label;   /* UTF-8 */
    unsigned    flags;
} rui_tray_item;

typedef struct {
    const char          *app_id;    /* stable, ASCII: used for the D-Bus item id and the Win32 window class */
    const char          *tooltip;   /* UTF-8 */
    const uint8_t       *icon_rgba; /* straight RGBA, row-major; copied */
    int                  icon_w, icon_h;
    const rui_tray_item *items;     /* copied */
    int                  item_count;
    void               (*wake)(void *user); /* called on the tray thread after an event is queued */
    void                *wake_user;
} rui_tray_desc;

typedef enum {
    RUI_TRAY_NONE,
    RUI_TRAY_ACTIVATE,   /* primary click on the icon */
    RUI_TRAY_SECONDARY,  /* middle click (Linux) */
    RUI_TRAY_MENU,       /* menu item chosen: item_id */
    RUI_TRAY_HOST_LOST,  /* the tray host went away; the icon is re-added when it returns */
    RUI_TRAY_HOST_BACK,
    RUI_TRAY_SESSION_END /* Windows: the session is ending, or an installer's Restart Manager asks the application to
                          * close (WM_ENDSESSION, or WM_CLOSE from outside). Quit, then destroy the tray. */
} rui_tray_event_type;

typedef struct {
    rui_tray_event_type type;
    int   item_id;
    int   x, y;          /* screen pixels of the click, when the platform reports it */
    int   icon_x, icon_y, icon_w, icon_h; /* icon rectangle in screen pixels, 0 size when unknown */
} rui_tray_event;

/* NULL when the platform has no tray backend or no session to connect to. */
rui_tray   *rui_tray_create(const rui_tray_desc *desc);
void        rui_tray_destroy(rui_tray *tray);  /* NULL-safe; removes the icon and joins the thread */
bool        rui_tray_poll(rui_tray *tray, rui_tray_event *out);       /* non-blocking */
bool        rui_tray_wait(rui_tray *tray, rui_tray_event *out, double timeout_s); /* < 0 waits indefinitely */
bool        rui_tray_set_tooltip(rui_tray *tray, const char *utf8);
bool        rui_tray_set_icon(rui_tray *tray, const uint8_t *rgba, int w, int h);
bool        rui_tray_set_menu(rui_tray *tray, const rui_tray_item *items, int count);
bool        rui_tray_notify(rui_tray *tray, const char *title, const char *body); /* system notification */
bool        rui_tray_host_present(rui_tray *tray); /* an icon host is currently showing the item */
const char *rui_tray_backend(void);                /* "win32", "sni" or "none" */

#ifdef __cplusplus
}
#endif
#endif
