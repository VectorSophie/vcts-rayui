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
    rui_font mona = rui_font_add_file(ui, "MonaSans-Variable.ttf", 0);
    t.font[RUI_F_BODY] = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
    t.font[RUI_F_STRONG] = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 600 }, 1, NULL);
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
| Font variant (`rui_font_variant`) | ctx | ctx | Shares the face's bytes; a handle per axis/feature set. Up to 64 handles. |
| Styles passed to `rui_set_style`, `rui_push_style`, widget options | caller | any time after the call | Copied. |
| Paint callback `user` pointer (`rui_custom`) | caller | after `rui_end_frame` | The callback runs inside `rui_end_frame`. |
| Application textures (`rui_image`, `rui_draw_image`) | caller | after the frame is drawn | The draw list holds the texture handle. |
| SVG icons (`rui_icon_svg`) | ctx | ctx | Geometry is copied; up to 128 per context. |
| Strings passed to widgets | caller | any time after the call | Copied into the frame arena. |
| `rui_draw_list` | ctx | next `rui_begin_frame` | For backends. |
| Labels in `rui_get_semantics` | ctx | next `rui_begin_frame` | |
| Window | `rui_window_open` | `rui_window_close` | Destroys the GL context. The ctx survives and can open a window again. |
| Text-field buffer | caller | caller | Edited in place, always NUL-terminated, never beyond `cap`. |
| `rui_tray` | `rui_tray_create` | `rui_tray_destroy` | Copies the icon, the menu and the strings. |

Everything a context allocates is allocated in `rui_create`, except:

- the atlas growing from `atlas_min` to `atlas_max`;
- font copies, and the shaped-text cache and HarfBuzz objects, made with the first font;
- the SVG icon store, made by the first `rui_icon_svg`.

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
| `rui_link` | true when activated |
| `rui_tooltip`, `rui_tooltip_ex` | Tooltip for the widget built just before, after a hover delay |
| `rui_details_begin` / `rui_details_end` | true while open (build the content only then) |
| `rui_text_selectable` | Read-only text the user can select (drag, double-click a word) and copy |
| `rui_table_begin` / `rui_table_row_begin` / `rui_table_cell` / `rui_table_row_end` / `rui_table_end` | Visible rows; per-row interaction |
| `rui_custom`, `rui_image` | A box painted by the application, or an application texture |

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

## Tables

```c
static const rui_column cols[] = {
    { "Session", { RUI_SIZE_FIXED, 180 }, RUI_ALIGN_START, .sortable = true, .resizable = true, .min_w = 80 },
    { "Agent",   { RUI_SIZE_GROW, 1 } },
    { "Events",  { RUI_SIZE_FIXED, 80 }, RUI_ALIGN_END, .sortable = true },
};
int first, last;
if (rui_table_begin(ui, "sessions", &(rui_table_opts){ .cols = cols, .ncols = 3, .count = n, .row_height = 32,
                    .selected = &sel, .sort_col = &sort, .sort_desc = &desc, .h = rui_grow(1) }, &first, &last)) {
    for (int i = first; i < last; i++) {
        rui_table_row_begin(ui, i);
        rui_table_cell(ui); rui_text(ui, id[i], NULL);
        rui_table_cell(ui); rui_text(ui, agent[i], NULL);
        rui_table_cell(ui); rui_textf(ui, NULL, "%d", events[i]);
        rui_table_row_end(ui);
    }
    rui_table_end(ui);
}
```

With `row_height` 0 every row is built at its content height (wrapped text, nested details). Sorting is the
application's: the table reports the clicked column in `*sort_col`/`*sort_desc`. Dragged column widths are kept per
table.

## Fonts and text styles

- `rui_font_add_file` / `_memory` register a face; the handle is its default instance. `rui_font_variant` makes more
  instances: variable-font axes (`RUI_AXIS_WEIGHT`, `_WIDTH`, `_SLANT`, `_ITALIC`, `_OPSZ`) and OpenType features
  (`"tnum"`, `"-liga,ss01"`).
- `rui_font_set_fallback` chains fonts for missing characters; `rui_font_add_system_fallback` finds an installed CJK
  font. `rui_font_set_synthetic` emboldens or slants a face that has no bold or italic.
- `rui_font_replace_file` / `_memory` swap the face behind a handle and its variants at runtime.
- `rui_text_style` takes a `font` (any handle) or a `role` (the theme's), `size`, `tracking` (em), `line_height`
  (multiple of the size), `color`, overflow and alignment.
- `rui_font_get_metrics` and `rui_measure_text` for custom layout.

See [typography.md](typography.md).

## Component styles

```c
rui_style b = *rui_get_style(ui, RUI_STYLE_BUTTON);  /* start from the effective style */
b.radius = 0; b.height = 28; b.normal.bg = RUI_RGB(0x202020);
rui_set_style(ui, RUI_STYLE_BUTTON, &b);             /* every button from now on */
rui_push_style(ui, RUI_STYLE_BUTTON, &b);            /* or only inside this subtree */
  ...
rui_pop_style(ui);
rui_button_ex(ui, "Apply", &(rui_button_opts){ .style = &b });  /* or only this one */
```

`rui_set_theme` re-derives every style from the tokens, so set styles after the theme. Zeroed fields mean the
theme's value where the header says so (a font of `RUI_NO_FONT`, a size of 0). [customisation.md](customisation.md)
covers each style.

## Custom drawing and widgets

```c
static void spark(rui_ctx *ui, rui_rect r, void *user) {
    const float *v = user;
    float xy[60];
    for (int i = 0; i < 30; i++) { xy[i * 2] = r.x + i * r.w / 29; xy[i * 2 + 1] = r.y + r.h * (1 - v[i]); }
    rui_draw_area(ui, xy, 30, r.y + r.h, RUI_RGBA(0x3D85FF, 30));
    rui_draw_polyline(ui, xy, 30, 1.75f, RUI_RGB(0x3D85FF));
}
rui_custom(ui, rui_grow(1), rui_fixed(96), spark, values);
```

Paint functions run after layout with the box's final rectangle (logical units) and may draw rectangles, outlines,
anti-aliased lines and polylines, filled areas and convex shapes, text, icons, application textures, or insert a
callback into the backend's drawing (`rui_draw_callback`). A custom widget is a box with an id and `RUI_BOX_HIT`:
`rui_interact` gives hover, press, click and keyboard activation; `rui_drag_delta`, `rui_mouse_pos`,
`rui_key_pressed`, `rui_set_cursor` and `rui_get_rect` do the rest.

## Input methods

Backends report an IME composition with `rui_input_preedit(ui, utf8, caret, target_start, target_len)` and committed
text with `rui_input_char`. The focused text field shows the composition inline. After each frame, a backend whose IME
keeps its own copy calls `rui_ime_take_reset` and cancels the composition when it returns true (focus left the field,
which committed the text). The raylib backend does this on Windows.

## Theme

`rui_theme` holds the tokens: 21 colours, 4 default font roles, sizes, spacing, radii and motion length. Styles derive
from them.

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

- **`rui_get_stats`:** nodes, quads, vertices, commands, state slots, glyphs, drops on overflow, atlas size and
  resets, bytes reserved, arena high water, shaped-text cache hits and misses, HarfBuzz heap, frames and frames
  changed.
- **`rui_window_get_stats`:** waits, wakeups, frames built and drawn, atlas uploads, last build and draw time.
- **`rui_get_semantics`:** role, label, state and rectangle of every labelled node. The tests use it to find widgets;
  it is the hook for future accessibility bridges.

## Rust

`bindings/rust/vcts-rayui` wraps the C API with its rules in the types:

- `Ui` owns a context and is neither `Send` nor `Sync`; dropping it closes its window.
- Frames are closures over a `Frame`: containers take closures, so every begin has its end.
- Strings are copied into a per-frame arena that lives until the frame is drawn; paint closures and table columns
  are kept alive for the same time, and paint closures own their data (`'static`).
- A panic in a build closure is caught at the C boundary and resumed after `Ui::run` returns.
- `wake()` is the cross-thread call; `Tray` is `Send`.

`vcts-rayui-sys` is the raw FFI, generated by bindgen with layout tests. The A3V desktop app (`crates/desktop` in A3V)
is a complete program on the wrapper.

