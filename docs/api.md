# API guide

The headers are the reference. Every public function has a comment there:

- [include/rayui.h](../include/rayui.h): core
- [include/rayui_raylib.h](../include/rayui_raylib.h): window backend
- [include/rayui_tray.h](../include/rayui_tray.h): tray

This page covers how the pieces fit together, and the rules on lifetimes and ownership.

## Minimal program

```c
#include "rayui_raylib.h"

typedef struct { bool armed; int count; } state;

static void build(rui_ctx *ui, void *user) {
    state *s = user;
    rui_box_begin(ui, 0, &(rui_box){ .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1),
                                      .pad_t = 16, .pad_l = 16, .gap = 8 });
    rui_text(ui, "Hello", &(rui_text_style){ .role = RUI_F_STRONG, .size = 15 });
    if (rui_button(ui, "Count")) s->count++;
    rui_textf(ui, NULL, "pressed %d times", s->count);
    rui_toggle(ui, "Armed", &s->armed);
    rui_box_end(ui);
}

int main(void) {
    rui_ctx *ui = rui_create(NULL);
    rui_theme t = rui_theme_dark();
    t.font[RUI_F_BODY] = rui_font_add_file(ui, "MonaSans-Regular.ttf", 0);
    t.font[RUI_F_STRONG] = rui_font_add_file(ui, "MonaSans-SemiBold.ttf", 0);
    rui_set_theme(ui, &t);
    state s = { 0 };
    if (rui_window_open(ui, &(rui_window_desc){ .title = "Demo", .width = 360, .height = 240 }))
        rui_window_run(ui, build, &s);   /* returns after the window is closed */
    rui_destroy(ui);
}
```

## Lifetimes and ownership

| Object | Created by | Destroyed by | Notes |
|---|---|---|---|
| `rui_ctx` | `rui_create` | `rui_destroy` | Owns all buffers, fonts and the atlas. One thread. |
| Font from `rui_font_add_file` | ctx | ctx | The file is mapped read-only. Do not truncate it while the context lives. |
| Font from `rui_font_add_memory(..., copy=false)` | caller's bytes | caller, after `rui_destroy` | With `copy=true`, the context keeps a copy. |
| Strings passed to widgets | caller | any time after the call | Copied into the frame arena. |
| `rui_draw_list` | ctx | next `rui_begin_frame` | For backends. |
| Labels in `rui_get_semantics` | ctx | next `rui_begin_frame` | |
| Window | `rui_window_open` | `rui_window_close` | Destroys the GL context. The ctx survives and can open a window again. |
| Text-field buffer | caller | caller | Edited in place, always NUL-terminated, never beyond `cap`. |
| `rui_tray` | `rui_tray_create` | `rui_tray_destroy` | Copies the icon, the menu and the strings. |

Everything a context allocates is allocated in `rui_create`, except two things:

- the atlas growing from `atlas_min` to `atlas_max`;
- font copies.

Pass `alloc`/`free` in `rui_config` to route allocations elsewhere. If an allocation fails, `rui_create` returns NULL,
and font loading returns `RUI_NO_FONT`. A failure never crashes.

## The frame

With the raylib backend, `rui_window_step` or `rui_window_run` does this for you. With your own backend:

```c
rui_begin_frame(ui, width, height, scale, seconds);  /* resolves queued input */
build(ui);                                           /* your widget calls */
rui_frame_result r = rui_end_frame(ui);              /* layout, emit, compare */
if (r.changed) draw(rui_get_draw_list(ui));          /* quads + coverage atlas */
if (r.again)   run another frame now;
else if (r.wake_in >= 0) wait at most r.wake_in seconds;
else           wait for input;
```

Push input with `rui_input_*` as it arrives, any number of events between frames. Coordinates are in logical units:
pixels divided by the scale.

## Ids

A widget's id is a hash of its label and the enclosing id scope. Rules:

- **Hidden suffix.** Text after `##` is part of the id but is not displayed (`"Delete##row42"`).
- **Repeated labels.** Two widgets with the same label in the same scope share state. Push a scope with
  `rui_push_id(ui, rui_id_int(ui, index))`, or use `##`.
- **Lists and popups.** List rows and popups push their own scope, so rows and menu items can reuse labels.

## Layout

Containers are boxes. Each lays its children out in a row or a column:

```c
rui_box_begin(ui, id, &(rui_box){
    .dir = RUI_ROW, .w = rui_grow(1), .h = rui_fixed(40),
    .gap = 8, .pad_l = 12, .pad_r = 12, .align_cross = RUI_ALIGN_CENTER,
    .bg = theme->color[RUI_C_SURFACE], .radius = 8, .border = theme->color[RUI_C_BORDER], .border_w = 1,
});
  ...children...
rui_box_end(ui);
```

Sizes:

- `rui_fixed(v)`: exactly v units.
- `rui_fit()`: as large as the content. This is the default.
- `rui_grow(w)`: share the remaining space by weight.
- `rui_pct(p)`: a fraction of the parent's inner size.

On overflow, fit children shrink in proportion. Text then elides with "…" (the default), wraps
(`RUI_TEXT_WRAP`) or clips. A box with `RUI_BOX_SCROLL` scrolls vertically, with the wheel or by dragging the
scrollbar.

## Widgets

| Function | Returns |
|---|---|
| `rui_button`, `rui_button_ex` (default, primary, ghost, danger; icon; disabled; selected) | true when activated (click, or Enter/Space when focused) |
| `rui_toggle`, `rui_checkbox` | true when the value changed |
| `rui_segmented` | true when the selection changed |
| `rui_text_input` | true when the text changed, or Enter with `submit_on_enter` |
| `rui_list_begin` / `rui_list_row_begin` / `rui_list_row_end` / `rui_list_end` | Visible row range; per-row interaction |
| `rui_scroll_begin` / `rui_scroll_end` | |
| `rui_popup_open*`, `rui_popup_begin` / `rui_popup_end`, `rui_menu_item`, `rui_menu_check` | `rui_menu_*` return true when chosen |
| `rui_status_dot`, `rui_status_label`, `rui_badge`, `rui_progress` | |
| `rui_text`, `rui_textf`, `rui_icon`, `rui_shape`, `rui_separator`, `rui_section`, `rui_spacer` | |

A virtualized list builds only what is visible:

```c
int first, last;
rui_list_begin(ui, "events", &(rui_list_opts){ .count = n, .row_height = 40, .selected = &sel }, &first, &last);
for (int i = first; i < last; i++) {
    rui_list_row_begin(ui, i);
    rui_status_dot(ui, severity[i]);
    rui_text(ui, title[i], &(rui_text_style){ .w = rui_grow(1) });
    rui_list_row_end(ui);
}
rui_list_end(ui);
```

## Theme

`rui_theme` holds every visual decision: 21 colour tokens, 4 font roles, sizes, spacing, radii and motion length.
Widgets read nothing else.

- **Presets.** `rui_theme_dark()` and `rui_theme_light()` are starting points.
- **Reduced motion.** Set `motion_ms = 0` to turn all animation off.
- **Restyling.** `rui_set_theme` forces a redraw.

## Timers and animation

- **Animations** (hover fades, toggle slides, smooth scrolling) make `rui_end_frame` return `wake_in` of 1/60 s
  while they run. Otherwise it returns negative: the loop sleeps until input.
- **Timers.** For content that changes over time, such as a clock or relative timestamps, call
  `rui_request_wake(ui, seconds)` each frame you need it.
- **Other threads.** To show new data from another thread, update your state (with your own lock), then call
  `rui_window_wake()`.

## Tray

```c
rui_tray_item items[] = { { 1, "Open", 0 }, { 0, NULL, RUI_TRAY_ITEM_SEPARATOR }, { 2, "Quit", 0 } };
rui_tray *tray = rui_tray_create(&(rui_tray_desc){
    .app_id = "my-app", .tooltip = "My app", .icon_rgba = px, .icon_w = 32, .icon_h = 32,
    .items = items, .item_count = 3, .wake = (void (*)(void *))rui_window_wake });
rui_tray_event ev;
while (rui_tray_wait(tray, &ev, -1)) {      /* or rui_tray_poll() inside a window loop */
    if (ev.type == RUI_TRAY_ACTIVATE) open_or_show_window(ev);
    if (ev.type == RUI_TRAY_MENU && ev.item_id == 2) break;
}
rui_tray_destroy(tray);
```

`rui_tray_create` returns NULL when there is no backend or no session bus. Fall back to a normal window then.
`rui_tray_host_present` tells you whether an icon host is showing the item right now. The status popup example shows
the whole resident pattern.

## Diagnostics

- **`rui_get_stats`:** nodes, quads, state slots, glyphs, drops on overflow, atlas size and resets, bytes reserved,
  arena high water, frames and frames changed.
- **`rui_window_get_stats`:** waits, wakeups, frames built and drawn, atlas uploads, last build and draw time.
- **`rui_get_semantics`:** role, label, state and rectangle of every labelled node. The tests use it to find widgets;
  it is the hook for future accessibility bridges.
