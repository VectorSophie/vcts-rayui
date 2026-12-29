/* Windows tray: Shell_NotifyIconW (NOTIFYICON_VERSION_4) owned by a hidden window on a dedicated thread.
 * Lessons from limbus-cursors-switcher: re-add on TaskbarCreated (also sent on DPI changes, so NIM_ADD may fail and
 * NIM_MODIFY is the fallback), retry while the shell is not ready, let an elevated copy hear a non-elevated Explorer,
 * call SetForegroundWindow before TrackPopupMenu and post WM_NULL after it. Balloon notifications use NIF_INFO, which
 * Windows 10 and later show as toasts. Built with MSVC and MinGW; runtime behaviour needs a real Windows desktop. */
#ifndef UNICODE
#define UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include "rayui_tray.h"

#include <windows.h>
#include <shellapi.h>
#include <stdlib.h>
#include <string.h>

#define WM_TRAY    (WM_APP + 1)
#define WM_UPDATE  (WM_APP + 2)
#define TIMER_RETRY 1
#define QUEUE_CAP  64
#define NOTE_CAP   4
enum { P_TOOLTIP = 1, P_ICON = 2, P_MENU = 4, P_NOTIFY = 8 };

typedef struct { int id; wchar_t *label; unsigned flags; } item;

struct rui_tray {
    HANDLE           thread, ready, have_event;
    DWORD            thread_id;
    HWND             hwnd;
    CRITICAL_SECTION cs;
    UINT             taskbar_created;
    int              retries;
    bool             added;          /* tray thread only */
    volatile LONG    host_present;   /* read from any thread */
    volatile LONG    closing;        /* rui_tray_destroy posted WM_CLOSE */
    /* shared, under cs */
    rui_tray_event   queue[QUEUE_CAP];
    int              qhead, qcount;
    wchar_t         *tooltip;
    HICON            icon;
    HICON            retired[8];     /* replaced icons: only the tray thread destroys them, after its shell call, */
    int              retired_n;      /* since a NOTIFYICONDATA it copied earlier may still name one */
    item            *items; int item_count;
    unsigned         pending;
    struct { wchar_t *title, *body; } notes[NOTE_CAP];
    int              note_count;
    wchar_t          cls[96];
    void           (*wake)(void *);
    void            *wake_user;
    bool             create_ok;
};

const char *rui_tray_backend(void) { return "win32"; }

static wchar_t *widen(const char *s) {
    if (!s) s = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = malloc(sizeof(wchar_t) * (size_t)(n > 0 ? n : 1));
    if (!w) return NULL;
    if (n <= 0 || !MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) w[0] = 0;
    return w;
}

/* copies at most cap-1 UTF-16 units without splitting a surrogate pair (a cut pair would drop the whole tooltip) */
static void wcopy(wchar_t *dst, size_t cap, const wchar_t *src) {
    size_t n = 0;
    if (src) while (src[n] && n + 1 < cap) n++;
    if (n > 0 && src[n] && src[n - 1] >= 0xD800 && src[n - 1] <= 0xDBFF) n--;
    if (src) memcpy(dst, src, n * sizeof(wchar_t));
    dst[n] = 0;
}

static HICON icon_from_rgba(const uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0 || w > 256 || h > 256) return NULL;
    BITMAPV5HEADER bi;
    memset(&bi, 0, sizeof bi);
    bi.bV5Size = sizeof bi; bi.bV5Width = w; bi.bV5Height = -h; bi.bV5Planes = 1; bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
    void *bits = NULL;
    HDC dc = GetDC(NULL);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!color) return NULL;
    uint8_t *d = bits;
    for (int i = 0; i < w * h; i++) { /* BGRA, premultiplied is not required for icons */
        d[i * 4 + 0] = rgba[i * 4 + 2]; d[i * 4 + 1] = rgba[i * 4 + 1];
        d[i * 4 + 2] = rgba[i * 4 + 0]; d[i * 4 + 3] = rgba[i * 4 + 3];
    }
    static const uint8_t zeros[256 * 256 / 8] = { 0 };
    HBITMAP mask = CreateBitmap(w, h, 1, 1, zeros); /* defined contents; the alpha channel decides visibility */
    ICONINFO ii = { TRUE, 0, 0, mask, color };
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}

static void push_event(rui_tray *t, rui_tray_event ev) {
    EnterCriticalSection(&t->cs);
    if (t->qcount == QUEUE_CAP) { t->qhead = (t->qhead + 1) % QUEUE_CAP; t->qcount--; }
    t->queue[(t->qhead + t->qcount) % QUEUE_CAP] = ev;
    t->qcount++;
    LeaveCriticalSection(&t->cs);
    SetEvent(t->have_event);
    if (t->wake) t->wake(t->wake_user);
}

static void fill_nid(rui_tray *t, NOTIFYICONDATAW *nid) {
    memset(nid, 0, sizeof *nid);
    nid->cbSize = sizeof *nid;
    nid->hWnd = t->hwnd;
    nid->uID = 1;
    nid->uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nid->uCallbackMessage = WM_TRAY;
    nid->hIcon = t->icon ? t->icon : LoadIcon(NULL, IDI_APPLICATION);
    wcopy(nid->szTip, sizeof nid->szTip / sizeof nid->szTip[0], t->tooltip);
}

static bool add_icon(rui_tray *t) {
    NOTIFYICONDATAW nid;
    EnterCriticalSection(&t->cs);
    fill_nid(t, &nid);
    LeaveCriticalSection(&t->cs);
    BOOL ok = Shell_NotifyIconW(NIM_ADD, &nid);
    if (!ok) ok = Shell_NotifyIconW(NIM_MODIFY, &nid); /* TaskbarCreated also arrives on DPI changes */
    if (ok) { nid.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &nid); }
    t->added = ok != 0;
    return t->added;
}

static void icon_rect(rui_tray *t, rui_tray_event *ev) {
    NOTIFYICONIDENTIFIER id;
    memset(&id, 0, sizeof id);
    id.cbSize = sizeof id; id.hWnd = t->hwnd; id.uID = 1;
    RECT r;
    if (Shell_NotifyIconGetRect(&id, &r) == S_OK) {
        ev->icon_x = r.left; ev->icon_y = r.top; ev->icon_w = r.right - r.left; ev->icon_h = r.bottom - r.top;
    }
}

static void show_menu(rui_tray *t, int x, int y) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    EnterCriticalSection(&t->cs);
    for (int i = 0; i < t->item_count; i++) {
        const item *it = &t->items[i];
        if (it->flags & RUI_TRAY_ITEM_SEPARATOR) { AppendMenuW(m, MF_SEPARATOR, 0, NULL); continue; }
        UINT f = MF_STRING;
        if (it->flags & RUI_TRAY_ITEM_DISABLED) f |= MF_GRAYED;
        if (it->flags & RUI_TRAY_ITEM_CHECKED) f |= MF_CHECKED;
        AppendMenuW(m, f, (UINT_PTR)it->id, it->label);
    }
    LeaveCriticalSection(&t->cs);
    SetForegroundWindow(t->hwnd); /* documented requirement, otherwise the menu does not close on outside clicks */
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, x, y, 0, t->hwnd, NULL);
    PostMessageW(t->hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd > 0) {
        rui_tray_event ev;
        memset(&ev, 0, sizeof ev);
        ev.type = RUI_TRAY_MENU; ev.item_id = cmd; ev.x = x; ev.y = y;
        push_event(t, ev);
    }
}

static void apply_pending(rui_tray *t) {
    EnterCriticalSection(&t->cs);
    unsigned pend = t->pending;
    t->pending = 0;
    int nn = t->note_count;
    struct { wchar_t *title, *body; } notes[NOTE_CAP];
    memcpy(notes, t->notes, sizeof notes);
    t->note_count = 0;
    NOTIFYICONDATAW nid;
    fill_nid(t, &nid);
    LeaveCriticalSection(&t->cs);
    if ((pend & (P_TOOLTIP | P_ICON)) && t->added) Shell_NotifyIconW(NIM_MODIFY, &nid);
    EnterCriticalSection(&t->cs);
    HICON retired[8];
    int rn = t->retired_n;
    memcpy(retired, t->retired, sizeof retired);
    t->retired_n = 0;
    LeaveCriticalSection(&t->cs);
    for (int i = 0; i < rn; i++) DestroyIcon(retired[i]);
    for (int i = 0; i < nn; i++) {
        NOTIFYICONDATAW b = nid;
        b.uFlags = NIF_INFO;
        b.dwInfoFlags = NIIF_INFO;
        wcopy(b.szInfoTitle, sizeof b.szInfoTitle / sizeof b.szInfoTitle[0], notes[i].title);
        wcopy(b.szInfo, sizeof b.szInfo / sizeof b.szInfo[0], notes[i].body);
        if (t->added) Shell_NotifyIconW(NIM_MODIFY, &b);
        free(notes[i].title); free(notes[i].body);
    }
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    rui_tray *t = (rui_tray *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!t) return DefWindowProcW(hwnd, msg, wp, lp);
    if (msg == t->taskbar_created) {
        rui_tray_event ev;
        memset(&ev, 0, sizeof ev);
        if (!add_icon(t)) { t->retries = 0; SetTimer(hwnd, TIMER_RETRY, 2000, NULL); }
        else { InterlockedExchange(&t->host_present, 1); ev.type = RUI_TRAY_HOST_BACK; push_event(t, ev); }
        return 0;
    }
    switch (msg) {
    case WM_TIMER:
        if (wp == TIMER_RETRY) {
            if (add_icon(t) || ++t->retries >= 30) {
                KillTimer(hwnd, TIMER_RETRY);
                if (t->added) {
                    InterlockedExchange(&t->host_present, 1);
                    rui_tray_event ev;
                    memset(&ev, 0, sizeof ev);
                    ev.type = RUI_TRAY_HOST_BACK;
                    push_event(t, ev);
                }
            }
        }
        return 0;
    case WM_UPDATE: apply_pending(t); return 0;
    case WM_TRAY: {
        UINT ev_code = LOWORD(lp);
        int x = (short)LOWORD(wp), y = (short)HIWORD(wp); /* NOTIFYICON_VERSION_4: anchor point in wParam */
        rui_tray_event ev;
        memset(&ev, 0, sizeof ev);
        ev.x = x; ev.y = y;
        /* version 4 also delivers WM_LBUTTONUP/WM_RBUTTONUP before NIN_SELECT/WM_CONTEXTMENU: handling both would
         * activate twice and open the menu twice */
        if (ev_code == NIN_SELECT || ev_code == NIN_KEYSELECT) {
            ev.type = RUI_TRAY_ACTIVATE;
            icon_rect(t, &ev);
            AllowSetForegroundWindow(ASFW_ANY); /* the UI may be another process (limbus-cursors-switcher model) */
            push_event(t, ev);
        } else if (ev_code == WM_CONTEXTMENU) {
            show_menu(t, x, y);
        } else if (ev_code == WM_MBUTTONUP) {
            ev.type = RUI_TRAY_SECONDARY;
            push_event(t, ev);
        }
        return 0;
    }
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION: /* wParam TRUE: the session ends, or Restart Manager closes the application */
    case WM_CLOSE:
        if (msg == WM_CLOSE && InterlockedCompareExchange(&t->closing, 0, 0)) { DestroyWindow(hwnd); return 0; }
        if (msg == WM_CLOSE || wp) {
            /* asked from outside: the application decides to quit and destroys the tray itself */
            rui_tray_event ev;
            memset(&ev, 0, sizeof ev);
            ev.type = RUI_TRAY_SESSION_END;
            push_event(t, ev);
        }
        return 0;
    case WM_DESTROY: {
        NOTIFYICONDATAW nid;
        memset(&nid, 0, sizeof nid);
        nid.cbSize = sizeof nid; nid.hWnd = hwnd; nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        PostQuitMessage(0);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static DWORD WINAPI tray_main(LPVOID arg) {
    rui_tray *t = arg;
    HINSTANCE inst = GetModuleHandleW(NULL);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc; wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = t->cls;
    RegisterClassExW(&wc);
    /* a hidden top-level window, not message-only: it must receive the TaskbarCreated broadcast */
    t->hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, t->cls, t->cls, WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (t->hwnd) {
        SetWindowLongPtrW(t->hwnd, GWLP_USERDATA, (LONG_PTR)t);
        t->taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
        ChangeWindowMessageFilterEx(t->hwnd, t->taskbar_created, MSGFLT_ALLOW, NULL);
        ChangeWindowMessageFilterEx(t->hwnd, WM_TRAY, MSGFLT_ALLOW, NULL);
        if (!add_icon(t)) SetTimer(t->hwnd, TIMER_RETRY, 2000, NULL);
        InterlockedExchange(&t->host_present, t->added ? 1 : 0);
        t->create_ok = true;
    }
    SetEvent(t->ready);
    if (!t->hwnd) { UnregisterClassW(t->cls, inst); return 1; }
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    UnregisterClassW(t->cls, inst);
    return 0;
}

static item *copy_items(const rui_tray_item *src, int n) {
    if (n <= 0 || !src) return NULL;
    item *it = calloc((size_t)n, sizeof *it);
    if (!it) return NULL;
    for (int i = 0; i < n; i++) { it[i].id = src[i].id; it[i].flags = src[i].flags; it[i].label = widen(src[i].label); }
    return it;
}
static void free_items(item *it, int n) { for (int i = 0; i < n; i++) free(it[i].label); free(it); }

rui_tray *rui_tray_create(const rui_tray_desc *d) {
    if (!d) return NULL;
    rui_tray *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    InitializeCriticalSection(&t->cs);
    t->tooltip = widen(d->tooltip);
    t->icon = icon_from_rgba(d->icon_rgba, d->icon_w, d->icon_h);
    t->items = copy_items(d->items, d->item_count);
    t->item_count = t->items ? d->item_count : 0;
    t->wake = d->wake;
    t->wake_user = d->wake_user;
    wchar_t *app = widen(d->app_id && *d->app_id ? d->app_id : "rayui");
    wcopy(t->cls, 64, L"rayui-tray-");
    if (app) { size_t k = wcslen(t->cls); wcopy(t->cls + k, sizeof t->cls / sizeof t->cls[0] - k, app); free(app); }
    t->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    t->have_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    t->thread = CreateThread(NULL, 0, tray_main, t, 0, &t->thread_id);
    if (!t->thread) { rui_tray_destroy(t); return NULL; }
    WaitForSingleObject(t->ready, INFINITE);
    if (!t->create_ok) { rui_tray_destroy(t); return NULL; }
    return t;
}

void rui_tray_destroy(rui_tray *t) {
    if (!t) return;
    if (t->thread) {
        InterlockedExchange(&t->closing, 1);
        if (t->hwnd) PostMessageW(t->hwnd, WM_CLOSE, 0, 0);
        else PostThreadMessageW(t->thread_id, WM_QUIT, 0, 0);
        WaitForSingleObject(t->thread, INFINITE);
        CloseHandle(t->thread);
    }
    if (t->ready) CloseHandle(t->ready);
    if (t->have_event) CloseHandle(t->have_event);
    if (t->icon) DestroyIcon(t->icon);
    for (int i = 0; i < t->retired_n; i++) DestroyIcon(t->retired[i]);
    for (int i = 0; i < t->note_count; i++) { free(t->notes[i].title); free(t->notes[i].body); }
    free(t->tooltip);
    free_items(t->items, t->item_count);
    DeleteCriticalSection(&t->cs);
    free(t);
}

bool rui_tray_poll(rui_tray *t, rui_tray_event *out) { return rui_tray_wait(t, out, 0); }

bool rui_tray_wait(rui_tray *t, rui_tray_event *out, double timeout_s) {
    if (!t || !out) return false;
    ULONGLONG deadline = timeout_s > 0 ? GetTickCount64() + (ULONGLONG)(timeout_s * 1000.0) : 0;
    for (;;) {
        EnterCriticalSection(&t->cs);
        bool got = t->qcount > 0;
        if (got) { *out = t->queue[t->qhead]; t->qhead = (t->qhead + 1) % QUEUE_CAP; t->qcount--; }
        LeaveCriticalSection(&t->cs);
        if (got || timeout_s == 0) return got;
        /* the event is auto-reset and may be left signalled by pushes already drained: loop until the deadline */
        DWORD ms = INFINITE;
        if (timeout_s > 0) {
            ULONGLONG now = GetTickCount64();
            if (now >= deadline) return false;
            ms = (DWORD)(deadline - now);
        }
        WaitForSingleObject(t->have_event, ms);
    }
}

static bool post_update(rui_tray *t) { return t->hwnd && PostMessageW(t->hwnd, WM_UPDATE, 0, 0); }

bool rui_tray_set_tooltip(rui_tray *t, const char *s) {
    if (!t) return false;
    wchar_t *w = widen(s);
    if (!w) return false;
    EnterCriticalSection(&t->cs);
    free(t->tooltip); t->tooltip = w; t->pending |= P_TOOLTIP;
    LeaveCriticalSection(&t->cs);
    return post_update(t);
}

bool rui_tray_set_icon(rui_tray *t, const uint8_t *rgba, int w, int h) {
    if (!t) return false;
    HICON icon = icon_from_rgba(rgba, w, h);
    if (!icon) return false;
    EnterCriticalSection(&t->cs);
    bool room = t->retired_n < 8; /* the thread hasn't caught up with 8 changes: refuse this one */
    if (room) { t->retired[t->retired_n++] = t->icon; t->icon = icon; t->pending |= P_ICON; }
    LeaveCriticalSection(&t->cs);
    if (!room) { DestroyIcon(icon); return false; }
    return post_update(t);
}

bool rui_tray_set_menu(rui_tray *t, const rui_tray_item *items, int count) {
    if (!t) return false;
    item *n = copy_items(items, count);
    if (count > 0 && !n) return false;
    EnterCriticalSection(&t->cs);
    free_items(t->items, t->item_count);
    t->items = n; t->item_count = n ? count : 0;
    LeaveCriticalSection(&t->cs);
    return true; /* the menu is built when it opens */
}

bool rui_tray_notify(rui_tray *t, const char *title, const char *body) {
    if (!t) return false;
    EnterCriticalSection(&t->cs);
    bool ok = t->note_count < NOTE_CAP;
    if (ok) { t->notes[t->note_count].title = widen(title); t->notes[t->note_count].body = widen(body); t->note_count++; }
    t->pending |= P_NOTIFY;
    LeaveCriticalSection(&t->cs);
    return post_update(t) && ok;
}

bool rui_tray_host_present(rui_tray *t) { return t && InterlockedCompareExchange(&t->host_present, 0, 0) != 0; }
