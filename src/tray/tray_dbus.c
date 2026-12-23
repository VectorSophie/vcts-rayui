/* Linux tray: StatusNotifierItem + com.canonical.dbusmenu over a private session-bus connection, plus
 * org.freedesktop.Notifications. All D-Bus traffic happens on the tray thread, which sleeps in poll(2) on the bus
 * socket and a self-pipe; the API functions only change shared state under a mutex and poke the pipe. */
#define _GNU_SOURCE
#include "rayui_tray.h"

#include <dbus/dbus.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define QUEUE_CAP 64
#define NOTE_CAP  4
enum { P_TOOLTIP = 1, P_ICON = 2, P_MENU = 4, P_NOTIFY = 8, P_QUIT = 16 };

static const char *SNI_PATH = "/StatusNotifierItem";
static const char *MENU_PATH = "/MenuBar";
static const char *WATCHER = "org.kde.StatusNotifierWatcher";

typedef struct { int id; char *label; unsigned flags; } item;

struct rui_tray {
    pthread_t       thread;
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    int             pipe_fd[2];
    /* shared, under mu */
    rui_tray_event  queue[QUEUE_CAP];
    int             qhead, qcount;
    char           *tooltip;
    uint8_t        *icon_argb; int iw, ih;
    item           *items; int item_count;
    uint32_t        menu_rev;
    unsigned        pending;
    struct { char *title, *body; } notes[NOTE_CAP];
    int             note_count;
    bool            host_present;
    /* tray thread only */
    DBusConnection *conn;
    char            busname[160];
    char           *app_id;
    void          (*wake)(void *);
    void           *wake_user;
};

const char *rui_tray_backend(void) { return "sni"; }

/* ---- shared-state helpers ------------------------------------------------------------------------------------- */
static char *dup_str(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s) + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static void poke(rui_tray *t) {
    char c = 1;
    ssize_t r = write(t->pipe_fd[1], &c, 1);
    (void)r; /* a full pipe already means "wake up" */
}

static void push_event(rui_tray *t, rui_tray_event ev) {
    pthread_mutex_lock(&t->mu);
    if (t->qcount == QUEUE_CAP) { t->qhead = (t->qhead + 1) % QUEUE_CAP; t->qcount--; } /* drop the oldest */
    t->queue[(t->qhead + t->qcount) % QUEUE_CAP] = ev;
    t->qcount++;
    pthread_cond_broadcast(&t->cv);
    pthread_mutex_unlock(&t->mu);
    if (t->wake) t->wake(t->wake_user);
}

static void free_items(item *it, int n) {
    for (int i = 0; i < n; i++) free(it[i].label);
    free(it);
}

static item *copy_items(const rui_tray_item *src, int n) {
    if (n <= 0 || !src) return NULL;
    item *it = calloc((size_t)n, sizeof *it);
    if (!it) return NULL;
    for (int i = 0; i < n; i++) { it[i].id = src[i].id; it[i].flags = src[i].flags; it[i].label = dup_str(src[i].label); }
    return it;
}

static uint8_t *to_argb(const uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0 || w > 1024 || h > 1024) return NULL;
    uint8_t *o = malloc((size_t)w * (size_t)h * 4);
    if (!o) return NULL;
    for (int i = 0; i < w * h; i++) { /* ARGB32 in network byte order */
        o[i * 4 + 0] = rgba[i * 4 + 3]; o[i * 4 + 1] = rgba[i * 4 + 0];
        o[i * 4 + 2] = rgba[i * 4 + 1]; o[i * 4 + 3] = rgba[i * 4 + 2];
    }
    return o;
}

/* ---- marshalling ---------------------------------------------------------------------------------------------- */
static void var_str(DBusMessageIter *it, const char *s) {
    DBusMessageIter v;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "s", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &s);
    dbus_message_iter_close_container(it, &v);
}
static void var_obj(DBusMessageIter *it, const char *s) {
    DBusMessageIter v;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "o", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_OBJECT_PATH, &s);
    dbus_message_iter_close_container(it, &v);
}
static void var_bool(DBusMessageIter *it, bool b) {
    DBusMessageIter v;
    dbus_bool_t x = b;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "b", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_BOOLEAN, &x);
    dbus_message_iter_close_container(it, &v);
}
static void var_i32(DBusMessageIter *it, int32_t i) {
    DBusMessageIter v;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "i", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_INT32, &i);
    dbus_message_iter_close_container(it, &v);
}
static void var_u32(DBusMessageIter *it, uint32_t u) {
    DBusMessageIter v;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "u", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_UINT32, &u);
    dbus_message_iter_close_container(it, &v);
}

/* a(iiay) */
static void pixmaps(DBusMessageIter *it, const uint8_t *argb, int w, int h) {
    DBusMessageIter arr, st, bytes;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "(iiay)", &arr);
    if (argb) {
        dbus_message_iter_open_container(&arr, DBUS_TYPE_STRUCT, NULL, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &w);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &h);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &bytes);
        dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &argb, w * h * 4);
        dbus_message_iter_close_container(&st, &bytes);
        dbus_message_iter_close_container(&arr, &st);
    }
    dbus_message_iter_close_container(it, &arr);
}

/* (sa(iiay)ss) */
static void tooltip_value(rui_tray *t, DBusMessageIter *it) {
    DBusMessageIter v, st;
    const char *empty = "", *title = t->tooltip ? t->tooltip : "";
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "(sa(iiay)ss)", &v);
    dbus_message_iter_open_container(&v, DBUS_TYPE_STRUCT, NULL, &st);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &empty);
    pixmaps(&st, NULL, 0, 0);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &title);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &empty);
    dbus_message_iter_close_container(&v, &st);
    dbus_message_iter_close_container(it, &v);
}

/* caller holds mu; returns false for unknown properties */
static bool sni_prop(rui_tray *t, const char *name, DBusMessageIter *it) {
    if (!strcmp(name, "Category")) var_str(it, "ApplicationStatus");
    else if (!strcmp(name, "Id")) var_str(it, t->app_id);
    else if (!strcmp(name, "Title")) var_str(it, t->tooltip ? t->tooltip : t->app_id);
    else if (!strcmp(name, "Status")) var_str(it, "Active");
    else if (!strcmp(name, "WindowId")) var_i32(it, 0);
    else if (!strcmp(name, "IconName") || !strcmp(name, "OverlayIconName") || !strcmp(name, "AttentionIconName") ||
             !strcmp(name, "IconThemePath") || !strcmp(name, "AttentionMovieName")) var_str(it, "");
    else if (!strcmp(name, "IconPixmap")) {
        DBusMessageIter v;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "a(iiay)", &v);
        pixmaps(&v, t->icon_argb, t->iw, t->ih);
        dbus_message_iter_close_container(it, &v);
    } else if (!strcmp(name, "OverlayIconPixmap") || !strcmp(name, "AttentionIconPixmap")) {
        DBusMessageIter v;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "a(iiay)", &v);
        pixmaps(&v, NULL, 0, 0);
        dbus_message_iter_close_container(it, &v);
    } else if (!strcmp(name, "ToolTip")) tooltip_value(t, it);
    else if (!strcmp(name, "ItemIsMenu")) var_bool(it, false);
    else if (!strcmp(name, "Menu")) var_obj(it, MENU_PATH);
    else return false;
    return true;
}

static const char *SNI_PROPS[] = { "Category", "Id", "Title", "Status", "WindowId", "IconName", "IconPixmap",
                                   "OverlayIconName", "AttentionIconName", "ToolTip", "ItemIsMenu", "Menu",
                                   "IconThemePath" };

static bool menu_prop(const char *name, DBusMessageIter *it) {
    if (!strcmp(name, "Version")) var_u32(it, 3);
    else if (!strcmp(name, "TextDirection")) var_str(it, "ltr");
    else if (!strcmp(name, "Status")) var_str(it, "normal");
    else if (!strcmp(name, "IconThemePath")) {
        DBusMessageIter v, a;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "as", &v);
        dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "s", &a);
        dbus_message_iter_close_container(&v, &a);
        dbus_message_iter_close_container(it, &v);
    } else return false;
    return true;
}
static const char *MENU_PROPS[] = { "Version", "TextDirection", "Status", "IconThemePath" };

static void dict_entry(DBusMessageIter *dict, const char *key, void (*val)(DBusMessageIter *, const void *), const void *arg) {
    DBusMessageIter e;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    val(&e, arg);
    dbus_message_iter_close_container(dict, &e);
}
static void v_str(DBusMessageIter *it, const void *a) { var_str(it, a); }
static void v_bool(DBusMessageIter *it, const void *a) { var_bool(it, *(const bool *)a); }
static void v_i32(DBusMessageIter *it, const void *a) { var_i32(it, *(const int32_t *)a); }

static void item_props(DBusMessageIter *it, const item *m) {
    DBusMessageIter dict;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "{sv}", &dict);
    if (!m) {
        dict_entry(&dict, "children-display", v_str, "submenu");
    } else if (m->flags & RUI_TRAY_ITEM_SEPARATOR) {
        dict_entry(&dict, "type", v_str, "separator");
    } else {
        bool enabled = !(m->flags & RUI_TRAY_ITEM_DISABLED);
        dict_entry(&dict, "label", v_str, m->label ? m->label : "");
        dict_entry(&dict, "enabled", v_bool, &enabled);
        if (m->flags & (RUI_TRAY_ITEM_CHECKABLE | RUI_TRAY_ITEM_CHECKED)) {
            int32_t state = (m->flags & RUI_TRAY_ITEM_CHECKED) ? 1 : 0;
            dict_entry(&dict, "toggle-type", v_str, "checkmark");
            dict_entry(&dict, "toggle-state", v_i32, &state);
        }
    }
    dbus_message_iter_close_container(it, &dict);
}

/* dbusmenu ids must be unique and 0 is the root: separators and items without a positive id get ids above any user id.
 * They are never reported back (separators cannot be clicked). */
#define SYNTH_BASE 0x40000000
static int32_t wire_id(const item *items, const item *m) {
    if (m->id > 0 && m->id < SYNTH_BASE && !(m->flags & RUI_TRAY_ITEM_SEPARATOR)) return m->id;
    return SYNTH_BASE + (int32_t)(m - items);
}

/* (ia{sv}av) for one item with no children */
static void layout_leaf(DBusMessageIter *it, const item *items, const item *m) {
    DBusMessageIter st, kids;
    int32_t id = wire_id(items, m);
    dbus_message_iter_open_container(it, DBUS_TYPE_STRUCT, NULL, &st);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &id);
    item_props(&st, m);
    dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "v", &kids);
    dbus_message_iter_close_container(&st, &kids);
    dbus_message_iter_close_container(it, &st);
}

/* ---- method handlers ------------------------------------------------------------------------------------------ */
static DBusMessage *error_reply(DBusMessage *m, const char *msg) {
    return dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_METHOD, msg);
}

static const char *SNI_XML =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node><interface name=\"org.kde.StatusNotifierItem\">"
    "<property name=\"Category\" type=\"s\" access=\"read\"/><property name=\"Id\" type=\"s\" access=\"read\"/>"
    "<property name=\"Title\" type=\"s\" access=\"read\"/><property name=\"Status\" type=\"s\" access=\"read\"/>"
    "<property name=\"WindowId\" type=\"i\" access=\"read\"/><property name=\"IconName\" type=\"s\" access=\"read\"/>"
    "<property name=\"IconPixmap\" type=\"a(iiay)\" access=\"read\"/>"
    "<property name=\"ToolTip\" type=\"(sa(iiay)ss)\" access=\"read\"/>"
    "<property name=\"ItemIsMenu\" type=\"b\" access=\"read\"/><property name=\"Menu\" type=\"o\" access=\"read\"/>"
    "<method name=\"Activate\"><arg name=\"x\" type=\"i\" direction=\"in\"/><arg name=\"y\" type=\"i\" direction=\"in\"/></method>"
    "<method name=\"SecondaryActivate\"><arg name=\"x\" type=\"i\" direction=\"in\"/><arg name=\"y\" type=\"i\" direction=\"in\"/></method>"
    "<method name=\"ContextMenu\"><arg name=\"x\" type=\"i\" direction=\"in\"/><arg name=\"y\" type=\"i\" direction=\"in\"/></method>"
    "<method name=\"Scroll\"><arg name=\"delta\" type=\"i\" direction=\"in\"/><arg name=\"orientation\" type=\"s\" direction=\"in\"/></method>"
    "<signal name=\"NewIcon\"/><signal name=\"NewToolTip\"/><signal name=\"NewTitle\"/><signal name=\"NewStatus\"><arg type=\"s\"/></signal>"
    "</interface><interface name=\"org.freedesktop.DBus.Properties\"/></node>\n";

static const char *MENU_XML =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node><interface name=\"com.canonical.dbusmenu\">"
    "<property name=\"Version\" type=\"u\" access=\"read\"/><property name=\"Status\" type=\"s\" access=\"read\"/>"
    "<method name=\"GetLayout\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/><arg type=\"as\" direction=\"in\"/>"
    "<arg type=\"u\" direction=\"out\"/><arg type=\"(ia{sv}av)\" direction=\"out\"/></method>"
    "<method name=\"GetGroupProperties\"><arg type=\"ai\" direction=\"in\"/><arg type=\"as\" direction=\"in\"/><arg type=\"a(ia{sv})\" direction=\"out\"/></method>"
    "<method name=\"Event\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/><arg type=\"v\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/></method>"
    "<method name=\"EventGroup\"><arg type=\"a(isvu)\" direction=\"in\"/><arg type=\"ai\" direction=\"out\"/></method>"
    "<method name=\"AboutToShow\"><arg type=\"i\" direction=\"in\"/><arg type=\"b\" direction=\"out\"/></method>"
    "<method name=\"AboutToShowGroup\"><arg type=\"ai\" direction=\"in\"/><arg type=\"ai\" direction=\"out\"/><arg type=\"ai\" direction=\"out\"/></method>"
    "<signal name=\"LayoutUpdated\"><arg type=\"u\"/><arg type=\"i\"/></signal>"
    "</interface><interface name=\"org.freedesktop.DBus.Properties\"/></node>\n";

static DBusMessage *props_reply(rui_tray *t, DBusMessage *m, bool is_menu) {
    const char *iface = NULL, *name = NULL;
    DBusMessage *r = NULL;
    DBusMessageIter it;
    if (dbus_message_is_method_call(m, DBUS_INTERFACE_PROPERTIES, "Get")) {
        if (!dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID)) return NULL;
        r = dbus_message_new_method_return(m);
        dbus_message_iter_init_append(r, &it);
        pthread_mutex_lock(&t->mu);
        bool ok = is_menu ? menu_prop(name, &it) : sni_prop(t, name, &it);
        pthread_mutex_unlock(&t->mu);
        if (!ok) { dbus_message_unref(r); return dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_PROPERTY, name); }
        return r;
    }
    if (dbus_message_is_method_call(m, DBUS_INTERFACE_PROPERTIES, "GetAll")) {
        r = dbus_message_new_method_return(m);
        DBusMessageIter dict, e;
        dbus_message_iter_init_append(r, &it);
        dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
        pthread_mutex_lock(&t->mu);
        const char **names = is_menu ? MENU_PROPS : SNI_PROPS;
        size_t n = is_menu ? sizeof MENU_PROPS / sizeof *MENU_PROPS : sizeof SNI_PROPS / sizeof *SNI_PROPS;
        for (size_t i = 0; i < n; i++) {
            dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
            dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &names[i]);
            if (is_menu) menu_prop(names[i], &e); else sni_prop(t, names[i], &e);
            dbus_message_iter_close_container(&dict, &e);
        }
        pthread_mutex_unlock(&t->mu);
        dbus_message_iter_close_container(&it, &dict);
        return r;
    }
    return NULL;
}

static DBusHandlerResult sni_handler(DBusConnection *c, DBusMessage *m, void *data) {
    rui_tray *t = data;
    DBusMessage *r = NULL;
    int32_t x = 0, y = 0;
    if (dbus_message_is_method_call(m, "org.freedesktop.DBus.Introspectable", "Introspect")) {
        r = dbus_message_new_method_return(m);
        dbus_message_append_args(r, DBUS_TYPE_STRING, &SNI_XML, DBUS_TYPE_INVALID);
    } else if ((r = props_reply(t, m, false))) {
    } else if (dbus_message_is_method_call(m, "org.kde.StatusNotifierItem", "Activate") ||
               dbus_message_is_method_call(m, "org.kde.StatusNotifierItem", "SecondaryActivate") ||
               dbus_message_is_method_call(m, "org.kde.StatusNotifierItem", "ContextMenu")) {
        dbus_message_get_args(m, NULL, DBUS_TYPE_INT32, &x, DBUS_TYPE_INT32, &y, DBUS_TYPE_INVALID);
        rui_tray_event ev;
        memset(&ev, 0, sizeof ev);
        ev.x = x; ev.y = y; ev.icon_x = x; ev.icon_y = y;
        if (dbus_message_has_member(m, "Activate")) ev.type = RUI_TRAY_ACTIVATE;
        else if (dbus_message_has_member(m, "SecondaryActivate")) ev.type = RUI_TRAY_SECONDARY;
        /* ContextMenu: hosts normally render our dbusmenu themselves; nothing to queue */
        if (ev.type) push_event(t, ev);
        r = dbus_message_new_method_return(m);
    } else if (dbus_message_is_method_call(m, "org.kde.StatusNotifierItem", "Scroll")) {
        r = dbus_message_new_method_return(m);
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (r) { dbus_connection_send(c, r, NULL); dbus_message_unref(r); }
    return DBUS_HANDLER_RESULT_HANDLED;
}

static void menu_event(rui_tray *t, int32_t id, const char *event) {
    if (strcmp(event, "clicked") != 0 || id <= 0 || id >= SYNTH_BASE) return;
    bool known = false;
    pthread_mutex_lock(&t->mu);
    for (int i = 0; i < t->item_count; i++)
        if (t->items[i].id == id && !(t->items[i].flags & (RUI_TRAY_ITEM_SEPARATOR | RUI_TRAY_ITEM_DISABLED))) known = true;
    pthread_mutex_unlock(&t->mu);
    if (!known) return;
    rui_tray_event ev;
    memset(&ev, 0, sizeof ev);
    ev.type = RUI_TRAY_MENU;
    ev.item_id = id;
    push_event(t, ev);
}

static DBusHandlerResult menu_handler(DBusConnection *c, DBusMessage *m, void *data) {
    rui_tray *t = data;
    DBusMessage *r = NULL;
    DBusMessageIter it, sub, st;
    const char *I = "com.canonical.dbusmenu";
    if (dbus_message_is_method_call(m, "org.freedesktop.DBus.Introspectable", "Introspect")) {
        r = dbus_message_new_method_return(m);
        dbus_message_append_args(r, DBUS_TYPE_STRING, &MENU_XML, DBUS_TYPE_INVALID);
    } else if ((r = props_reply(t, m, true))) {
    } else if (dbus_message_is_method_call(m, I, "GetLayout")) {
        int32_t parent = 0;
        dbus_message_iter_init(m, &it);
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_INT32) dbus_message_iter_get_basic(&it, &parent);
        r = dbus_message_new_method_return(m);
        dbus_message_iter_init_append(r, &it);
        pthread_mutex_lock(&t->mu);
        uint32_t rev = t->menu_rev;
        dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &rev);
        DBusMessageIter kids;
        int32_t root = parent;
        dbus_message_iter_open_container(&it, DBUS_TYPE_STRUCT, NULL, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &root);
        const item *self = NULL;
        for (int i = 0; i < t->item_count; i++) if (parent && wire_id(t->items, &t->items[i]) == parent) self = &t->items[i];
        item_props(&st, self);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "v", &kids);
        if (parent == 0)
            for (int i = 0; i < t->item_count; i++) {
                DBusMessageIter v;
                dbus_message_iter_open_container(&kids, DBUS_TYPE_VARIANT, "(ia{sv}av)", &v);
                layout_leaf(&v, t->items, &t->items[i]);
                dbus_message_iter_close_container(&kids, &v);
            }
        dbus_message_iter_close_container(&st, &kids);
        dbus_message_iter_close_container(&it, &st);
        pthread_mutex_unlock(&t->mu);
    } else if (dbus_message_is_method_call(m, I, "GetGroupProperties")) {
        int32_t *ids = NULL;
        int nids = 0;
        dbus_message_iter_init(m, &it);
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&it, &sub);
            dbus_message_iter_get_fixed_array(&sub, &ids, &nids);
        }
        r = dbus_message_new_method_return(m);
        DBusMessageIter out, arr;
        dbus_message_iter_init_append(r, &out);
        dbus_message_iter_open_container(&out, DBUS_TYPE_ARRAY, "(ia{sv})", &arr);
        pthread_mutex_lock(&t->mu);
        for (int i = 0; i < t->item_count; i++) {
            int32_t id = wire_id(t->items, &t->items[i]);
            bool want = nids == 0;
            for (int k = 0; k < nids; k++) if (ids[k] == id) want = true;
            if (!want) continue;
            DBusMessageIter e;
            dbus_message_iter_open_container(&arr, DBUS_TYPE_STRUCT, NULL, &e);
            dbus_message_iter_append_basic(&e, DBUS_TYPE_INT32, &id);
            item_props(&e, &t->items[i]);
            dbus_message_iter_close_container(&arr, &e);
        }
        pthread_mutex_unlock(&t->mu);
        dbus_message_iter_close_container(&out, &arr);
    } else if (dbus_message_is_method_call(m, I, "Event")) {
        int32_t id = 0;
        const char *ev = "";
        dbus_message_iter_init(m, &it);
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_INT32) dbus_message_iter_get_basic(&it, &id);
        if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) dbus_message_iter_get_basic(&it, &ev);
        menu_event(t, id, ev);
        r = dbus_message_new_method_return(m);
    } else if (dbus_message_is_method_call(m, I, "EventGroup")) {
        dbus_message_iter_init(m, &it);
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&it, &sub);
            while (dbus_message_iter_get_arg_type(&sub) == DBUS_TYPE_STRUCT) {
                int32_t id = 0;
                const char *ev = "";
                dbus_message_iter_recurse(&sub, &st);
                if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_INT32) dbus_message_iter_get_basic(&st, &id);
                if (dbus_message_iter_next(&st) && dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_STRING) dbus_message_iter_get_basic(&st, &ev);
                menu_event(t, id, ev);
                dbus_message_iter_next(&sub);
            }
        }
        r = dbus_message_new_method_return(m);
        DBusMessageIter out, a;
        dbus_message_iter_init_append(r, &out);
        dbus_message_iter_open_container(&out, DBUS_TYPE_ARRAY, "i", &a);
        dbus_message_iter_close_container(&out, &a);
    } else if (dbus_message_is_method_call(m, I, "AboutToShow")) {
        dbus_bool_t no = FALSE;
        r = dbus_message_new_method_return(m);
        dbus_message_append_args(r, DBUS_TYPE_BOOLEAN, &no, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(m, I, "AboutToShowGroup")) {
        r = dbus_message_new_method_return(m);
        DBusMessageIter out, a;
        dbus_message_iter_init_append(r, &out);
        for (int k = 0; k < 2; k++) {
            dbus_message_iter_open_container(&out, DBUS_TYPE_ARRAY, "i", &a);
            dbus_message_iter_close_container(&out, &a);
        }
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (!r) r = error_reply(m, "bad arguments");
    dbus_connection_send(c, r, NULL);
    dbus_message_unref(r);
    return DBUS_HANDLER_RESULT_HANDLED;
}

/* NameOwnerChanged for the watcher: the tray host restarted or went away */
static DBusHandlerResult filter(DBusConnection *c, DBusMessage *m, void *data);

static void register_with_watcher(rui_tray *t) {
    DBusMessage *call = dbus_message_new_method_call(WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem");
    const char *name = t->busname;
    dbus_message_append_args(call, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    dbus_message_set_no_reply(call, TRUE);
    dbus_connection_send(t->conn, call, NULL);
    dbus_message_unref(call);
}

static DBusHandlerResult filter(DBusConnection *c, DBusMessage *m, void *data) {
    (void)c;
    rui_tray *t = data;
    if (dbus_message_is_signal(m, DBUS_INTERFACE_DBUS, "NameOwnerChanged")) {
        const char *name = NULL, *old_owner = NULL, *new_owner = NULL;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner, DBUS_TYPE_STRING,
                                  &new_owner, DBUS_TYPE_INVALID) && !strcmp(name, WATCHER)) {
            rui_tray_event ev;
            memset(&ev, 0, sizeof ev);
            bool present = new_owner && *new_owner;
            pthread_mutex_lock(&t->mu);
            t->host_present = present;
            pthread_mutex_unlock(&t->mu);
            if (present) register_with_watcher(t);
            ev.type = present ? RUI_TRAY_HOST_BACK : RUI_TRAY_HOST_LOST;
            push_event(t, ev);
        }
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void emit_signal(rui_tray *t, const char *path, const char *iface, const char *name) {
    DBusMessage *s = dbus_message_new_signal(path, iface, name);
    if (!strcmp(name, "LayoutUpdated")) {
        pthread_mutex_lock(&t->mu);
        uint32_t rev = t->menu_rev;
        pthread_mutex_unlock(&t->mu);
        int32_t parent = 0;
        dbus_message_append_args(s, DBUS_TYPE_UINT32, &rev, DBUS_TYPE_INT32, &parent, DBUS_TYPE_INVALID);
    }
    dbus_connection_send(t->conn, s, NULL);
    dbus_message_unref(s);
}

static void send_notification(rui_tray *t, const char *title, const char *body) {
    DBusMessage *call = dbus_message_new_method_call("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                                     "org.freedesktop.Notifications", "Notify");
    DBusMessageIter it, a;
    const char *app = t->app_id, *icon = "";
    uint32_t replaces = 0;
    int32_t timeout = -1;
    dbus_message_iter_init_append(call, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &app);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &replaces);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &icon);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &title);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &body);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &a);
    dbus_message_iter_close_container(&it, &a);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &a);
    dbus_message_iter_close_container(&it, &a);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &timeout);
    dbus_message_set_no_reply(call, TRUE);
    dbus_connection_send(t->conn, call, NULL);
    dbus_message_unref(call);
}

/* ---- thread --------------------------------------------------------------------------------------------------- */
static void *tray_main(void *arg) {
    rui_tray *t = arg;
    int fd = -1;
    dbus_connection_get_unix_fd(t->conn, &fd);
    for (;;) {
        while (dbus_connection_dispatch(t->conn) == DBUS_DISPATCH_DATA_REMAINS) {}
        dbus_connection_flush(t->conn);
        /* flushing can read incoming messages into libdbus's queue; never block while some are waiting there */
        int timeout = dbus_connection_get_dispatch_status(t->conn) == DBUS_DISPATCH_DATA_REMAINS ? 0 : -1;
        struct pollfd p[2] = { { fd, POLLIN, 0 }, { t->pipe_fd[0], POLLIN, 0 } };
        int n = poll(p, 2, timeout);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) break;
        if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            if (!dbus_connection_read_write(t->conn, 0) || !dbus_connection_get_is_connected(t->conn)) {
                /* the session bus went away: say so, so a caller blocked in rui_tray_wait(-1) wakes up */
                pthread_mutex_lock(&t->mu);
                t->host_present = false;
                pthread_mutex_unlock(&t->mu);
                rui_tray_event ev;
                memset(&ev, 0, sizeof ev);
                ev.type = RUI_TRAY_HOST_LOST;
                push_event(t, ev);
                break;
            }
        }
        if (p[1].revents & POLLIN) {
            char buf[64];
            while (read(t->pipe_fd[0], buf, sizeof buf) > 0) {}
            pthread_mutex_lock(&t->mu);
            unsigned pend = t->pending;
            t->pending = 0;
            int nn = t->note_count;
            struct { char *title, *body; } notes[NOTE_CAP];
            memcpy(notes, t->notes, sizeof notes);
            t->note_count = 0;
            pthread_mutex_unlock(&t->mu);
            if (pend & P_QUIT) {
                for (int i = 0; i < nn; i++) { free(notes[i].title); free(notes[i].body); }
                break;
            }
            if (pend & P_TOOLTIP) { emit_signal(t, SNI_PATH, "org.kde.StatusNotifierItem", "NewToolTip");
                                    emit_signal(t, SNI_PATH, "org.kde.StatusNotifierItem", "NewTitle"); }
            if (pend & P_ICON) emit_signal(t, SNI_PATH, "org.kde.StatusNotifierItem", "NewIcon");
            if (pend & P_MENU) emit_signal(t, MENU_PATH, "com.canonical.dbusmenu", "LayoutUpdated");
            for (int i = 0; i < nn; i++) {
                send_notification(t, notes[i].title, notes[i].body);
                free(notes[i].title); free(notes[i].body);
            }
        }
    }
    dbus_connection_flush(t->conn);
    return NULL;
}

/* ---- API ------------------------------------------------------------------------------------------------------ */
rui_tray *rui_tray_create(const rui_tray_desc *d) {
    if (!d) return NULL;
    dbus_threads_init_default();
    DBusError err;
    dbus_error_init(&err);
    DBusConnection *conn = dbus_bus_get_private(DBUS_BUS_SESSION, &err);
    if (!conn) { dbus_error_free(&err); return NULL; }
    dbus_connection_set_exit_on_disconnect(conn, FALSE);

    rui_tray *t = calloc(1, sizeof *t);
    if (!t || pipe2(t->pipe_fd, O_NONBLOCK | O_CLOEXEC) != 0) {
        free(t);
        dbus_connection_close(conn);
        dbus_connection_unref(conn);
        return NULL;
    }
    pthread_mutex_init(&t->mu, NULL);
    pthread_cond_init(&t->cv, NULL);
    t->conn = conn;
    t->app_id = dup_str(d->app_id && *d->app_id ? d->app_id : "rayui");
    t->tooltip = dup_str(d->tooltip);
    t->icon_argb = to_argb(d->icon_rgba, d->icon_w, d->icon_h);
    t->iw = t->icon_argb ? d->icon_w : 0;
    t->ih = t->icon_argb ? d->icon_h : 0;
    t->items = copy_items(d->items, d->item_count);
    t->item_count = t->items ? d->item_count : 0;
    t->menu_rev = 1;
    t->wake = d->wake;
    t->wake_user = d->wake_user;

    static int counter;
    snprintf(t->busname, sizeof t->busname, "org.kde.StatusNotifierItem-%d-%d", (int)getpid(), ++counter);
    dbus_bus_request_name(conn, t->busname, DBUS_NAME_FLAG_DO_NOT_QUEUE, &err);
    if (dbus_error_is_set(&err)) dbus_error_free(&err);
    static const DBusObjectPathVTable sni_vt = { NULL, sni_handler, NULL, NULL, NULL, NULL };
    static const DBusObjectPathVTable menu_vt = { NULL, menu_handler, NULL, NULL, NULL, NULL };
    dbus_connection_register_object_path(conn, SNI_PATH, &sni_vt, t);
    dbus_connection_register_object_path(conn, MENU_PATH, &menu_vt, t);
    dbus_connection_add_filter(conn, filter, t, NULL);
    dbus_bus_add_match(conn, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                             "member='NameOwnerChanged',arg0='org.kde.StatusNotifierWatcher'", NULL);
    t->host_present = dbus_bus_name_has_owner(conn, WATCHER, NULL);
    if (t->host_present) register_with_watcher(t);
    dbus_connection_flush(conn);

    if (pthread_create(&t->thread, NULL, tray_main, t) != 0) {
        t->thread = 0;
        rui_tray_destroy(t);
        return NULL;
    }
    return t;
}

void rui_tray_destroy(rui_tray *t) {
    if (!t) return;
    if (t->thread) {
        pthread_mutex_lock(&t->mu);
        t->pending |= P_QUIT;
        pthread_mutex_unlock(&t->mu);
        poke(t);
        pthread_join(t->thread, NULL);
    }
    if (t->conn) {
        dbus_connection_unregister_object_path(t->conn, SNI_PATH);
        dbus_connection_unregister_object_path(t->conn, MENU_PATH);
        dbus_connection_remove_filter(t->conn, filter, t);
        dbus_bus_release_name(t->conn, t->busname, NULL);
        dbus_connection_flush(t->conn);
        dbus_connection_close(t->conn);
        dbus_connection_unref(t->conn);
    }
    close(t->pipe_fd[0]);
    close(t->pipe_fd[1]);
    for (int i = 0; i < t->note_count; i++) { free(t->notes[i].title); free(t->notes[i].body); }
    free(t->tooltip);
    free(t->icon_argb);
    free(t->app_id);
    free_items(t->items, t->item_count);
    pthread_mutex_destroy(&t->mu);
    pthread_cond_destroy(&t->cv);
    free(t);
}

bool rui_tray_poll(rui_tray *t, rui_tray_event *out) { return rui_tray_wait(t, out, 0); }

bool rui_tray_wait(rui_tray *t, rui_tray_event *out, double timeout_s) {
    if (!t || !out) return false;
    pthread_mutex_lock(&t->mu);
    if (t->qcount == 0 && timeout_s != 0) {
        if (timeout_s < 0) {
            while (t->qcount == 0) pthread_cond_wait(&t->cv, &t->mu);
        } else {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            double s = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9 + timeout_s;
            ts.tv_sec = (time_t)s;
            ts.tv_nsec = (long)((s - (double)ts.tv_sec) * 1e9);
            while (t->qcount == 0) if (pthread_cond_timedwait(&t->cv, &t->mu, &ts) != 0) break;
        }
    }
    bool got = t->qcount > 0;
    if (got) { *out = t->queue[t->qhead]; t->qhead = (t->qhead + 1) % QUEUE_CAP; t->qcount--; }
    pthread_mutex_unlock(&t->mu);
    return got;
}

bool rui_tray_set_tooltip(rui_tray *t, const char *s) {
    if (!t) return false;
    char *n = dup_str(s);
    if (!n) return false;
    pthread_mutex_lock(&t->mu);
    free(t->tooltip);
    t->tooltip = n;
    t->pending |= P_TOOLTIP;
    pthread_mutex_unlock(&t->mu);
    poke(t);
    return true;
}

bool rui_tray_set_icon(rui_tray *t, const uint8_t *rgba, int w, int h) {
    if (!t) return false;
    uint8_t *n = to_argb(rgba, w, h);
    if (!n) return false;
    pthread_mutex_lock(&t->mu);
    free(t->icon_argb);
    t->icon_argb = n; t->iw = w; t->ih = h;
    t->pending |= P_ICON;
    pthread_mutex_unlock(&t->mu);
    poke(t);
    return true;
}

bool rui_tray_set_menu(rui_tray *t, const rui_tray_item *items, int count) {
    if (!t) return false;
    item *n = copy_items(items, count);
    if (count > 0 && !n) return false;
    pthread_mutex_lock(&t->mu);
    free_items(t->items, t->item_count);
    t->items = n; t->item_count = n ? count : 0;
    t->menu_rev++;
    t->pending |= P_MENU;
    pthread_mutex_unlock(&t->mu);
    poke(t);
    return true;
}

bool rui_tray_notify(rui_tray *t, const char *title, const char *body) {
    if (!t) return false;
    pthread_mutex_lock(&t->mu);
    bool ok = t->note_count < NOTE_CAP;
    if (ok) { t->notes[t->note_count].title = dup_str(title); t->notes[t->note_count].body = dup_str(body); t->note_count++; }
    t->pending |= P_NOTIFY;
    pthread_mutex_unlock(&t->mu);
    poke(t);
    return ok;
}

bool rui_tray_host_present(rui_tray *t) {
    if (!t) return false;
    pthread_mutex_lock(&t->mu);
    bool p = t->host_present;
    pthread_mutex_unlock(&t->mu);
    return p;
}
