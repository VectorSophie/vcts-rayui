# vcts-rayui

A small native UI library in C. The application describes its interface each frame; the library keeps per-widget
state, lays the frame out, shapes its text and turns it into a draw list. A raylib backend opens the window and draws
the list, and a separate tray module keeps a notification-area icon without loading GL. Frames are built only when
input, a timer or another thread asks for one, and drawn only when they changed.

It is infrastructure, not a design system: colours, type, geometry, spacing and states are application settings, and
custom drawing sits next to the built-in widgets.

![The same widgets with the library defaults and with an application's own styles](docs/images/looks.png)

The left panel uses the default styles; the right one is the same code inside a scope that replaces every style it
uses (`examples/looks.c`). [A3V's desktop dashboard](https://github.com/VectorSophie/A3V) (`crates/desktop`) is the first
application built on it.

## Contents

| Part | Header | Provides |
|---|---|---|
| Core | `include/rayui.h` | Layout, text (HarfBuzz shaping, variable fonts, fallback chains), widgets, component styles, custom painting, input and focus, IME composition, atlas, draw list, statistics, semantic tree. Renderer-independent; no I/O beyond font files. |
| raylib backend | `include/rayui_raylib.h` | Window lifecycle, event-driven loop paced to the display, input, GPU drawing, screenshots, inline IME on Windows |
| Tray | `include/rayui_tray.h` | Icon, menu and notifications on their own thread: StatusNotifierItem on Linux, `Shell_NotifyIconW` on Windows |
| Rust | `bindings/rust/vcts-rayui`, `vcts-rayui-sys` | A safe wrapper (ownership, lifetimes and threading enforced by types) over raw FFI with layout checks |

Widgets: text, selectable text, button (four kinds, icon, disabled, selected), link, toggle, checkbox, segmented
control, text input, table (sortable, resizable, virtualized or auto-height rows), virtualized list, scroll region,
disclosure, tooltip, popup and menu, status dot and label, badge, progress, separator, section caption, built-in and
SVG icons, status shapes.

## Building

CMake 3.20+, a C11 and a C++11 compiler (HarfBuzz is compiled as C++; the library links as C). raylib 5.5, HarfBuzz
15.2.0 and the test fonts are fetched at configure time, each pinned by SHA-256. On Linux, install raylib's X11
packages and `libdbus-1-dev` for the tray:

```bash
sudo apt-get install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev libdbus-1-dev
```

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build
```

```bash
ctest --test-dir build --output-on-failure
```

| Option | Default | Effect |
|---|---|---|
| `RAYUI_BACKEND_RAYLIB` | ON | The raylib backend; OFF builds the headless core only |
| `RAYUI_TRAY` | ON | The tray module (a stub where no backend exists) |
| `RAYUI_EXAMPLES`, `RAYUI_TESTS` | ON | Examples; tests and benchmarks |
| `RAYUI_FETCH_FONTS` | ON | Download the OFL fonts the tests and examples use |
| `RAYUI_WERROR`, `RAYUI_SANITIZE` | OFF, empty | Warnings as errors; e.g. `address,undefined` |

Offline builds: `-DFETCHCONTENT_SOURCE_DIR_RAYLIB=<dir> -DFETCHCONTENT_SOURCE_DIR_HARFBUZZ=<dir>` with checkouts of the
same tags. Windows: MSVC, or MinGW from Linux with `-DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake`.

From another CMake project, use `add_subdirectory` or FetchContent pinned to a commit and link `vcts::rayui_raylib`,
`vcts::rayui_tray` or `vcts::rayui_core`. From Rust, depend on `vcts-rayui` by git revision; its build script runs
CMake (`RAYUI_RAYLIB_DIR`, `RAYUI_HARFBUZZ_DIR` for offline builds).

## Example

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
        rui_window_run(ui, build, &s); /* returns when the window is closed */
    rui_destroy(ui);
}
```

The same in Rust:

```rust
use vcts_rayui::*;

fn main() -> Result<(), Error> {
    let mut ui = Ui::new()?;
    let mona = ui.font_file("MonaSans-Variable.ttf").expect("font");
    let body = ui.font_variant(mona, &[(axis::WEIGHT, 400.0)], None).unwrap();
    let mut t = ui.theme();
    t.font[0] = body.0;
    ui.set_theme(&t);
    ui.open_window(&WindowDesc { title: "Demo".into(), width: 360, height: 240, ..Default::default() })?;
    let (mut count, mut armed) = (0, false);
    ui.run(|f| {
        f.col(Boxed::col().w(grow(1.0)).h(grow(1.0)).pad(16.0).gap(8.0), |f| {
            f.text("Hello", Text::new().role(Role::Strong).size(15.0));
            if f.button("Count") {
                count += 1;
            }
            f.label(&format!("pressed {count} times"));
            f.toggle("Armed", &mut armed);
        });
    });
    Ok(())
}
```

Examples (`build/examples/`, each with `--shot file.png`): `hello`, `gallery` (every widget, both themes),
`specimen` (typography), `looks` (two styles of one interface), `status_popup` (a tray-resident flyout).

## Customising

| Level | How |
|---|---|
| Tokens | `rui_theme`: colours, the four default font roles, sizes, line height, radii, spacing, motion. `rui_set_theme` re-derives every component style. |
| Component styles | `rui_style` per kind of component (button kinds, input, toggle, table header and row, link, tooltip, focus ring, scrollbar, ...): state colours, radius, border, padding, height, gap, font, size, tracking, alignment, shadow. Replace one globally (`rui_set_style`), for a subtree (`rui_push_style`/`rui_pop_style`) or for one call (the `style` field of a widget's options). |
| Fonts | Any TrueType/OpenType file; variable-font instances and OpenType features as separate handles (`rui_font_variant`); per-text font, size, tracking and line height; fallback chains for other scripts; runtime face replacement. |
| Custom widgets | Boxes with ids receive pointer, drag and keyboard interaction (`rui_interact`, `rui_drag_delta`, `rui_key_pressed`) and report their rectangles (`rui_get_rect`). |
| Custom drawing | `rui_custom` reserves a box and paints it after layout: rectangles, anti-aliased lines, polylines, areas, convex shapes, text, icons, application textures, or a callback into the application's own raylib drawing. |
| Icons | `rui_icon_svg` registers stroke or fill icons from SVG markup. |

[docs/customisation.md](docs/customisation.md) shows each with code.

## Platforms

| | Linux (X11, XWayland) | Windows 10/11 | macOS |
|---|---|---|---|
| Core, text, widgets | Tested (sanitizers, valgrind, GPU vs software reference) | Builds (MSVC, MinGW); headless suites in CI | Not built |
| Window and input | Tested under Xvfb with Mesa | Builds; desktop validation pending | Not built |
| Tray | Tested against a StatusNotifierItem host | Builds; Explorer-restart recovery implemented | None |
| Input methods | The input method's own composition window | Inline composition (WM_IME_*); untested with real IMEs | None |

Details, and the Windows validation harness (`tests/windows/validate.ps1`), are in [docs/platforms.md](docs/platforms.md).

## Performance

Linux, 4 vCPU Xeon, Mesa llvmpipe (software GL) under Xvfb; release build. Methods and the full results are in
[docs/performance.md](docs/performance.md); Windows and GPU numbers are pending.

| Measurement | Result |
|---|---|
| Building a frame of the sample interface (126 nodes, 670 quads, shaped text) | 0.039 ms median, 0 allocations |
| Building a frame of a 1,000,000-row list while scrolling 6 rows per frame | 0.136 ms median |
| Startup to the first visible frame | 50 ms (39 ms of it creating the window and GL context) |
| Idle window | 0.0% CPU; 5 ms of CPU in 10 s with a 1 Hz timer |
| Private memory over a bare raylib window (same conditions) | +1.6 MiB (`hello`), +6 MiB (A3V desktop app) |
| Library memory with four variable fonts | 4.37 MiB reserved by the context, 0.16 MiB HarfBuzz heap |
| Code size (stripped, `--gc-sections`) | about 770 KB, of which HarfBuzz about 590 KB |
| 20 window open/close cycles in one process | +0.7 MB resident |

## Documentation

- [Architecture](docs/architecture.md): frame model, layout, text, rendering, memory, input, window loop, tray, threads
- [API guide](docs/api.md): lifetimes and ownership, layout, text and fonts, widgets, styles, custom drawing, Rust
- [Customisation](docs/customisation.md): tokens, styles, fonts, custom widgets and drawing
- [Typography](docs/typography.md): the text pipeline, library choice, input methods, measurements
- [Performance](docs/performance.md) and [Platforms](docs/platforms.md)
- [Research records](docs/research.md): references and the alternatives considered
- [Third-party notices](THIRD_PARTY_NOTICES.md), [Changelog](CHANGELOG.md)
- [Contributing](CONTRIBUTING.md): build, checks, pull requests

## Licence

MIT, Copyright (c) 2026 VectorSophie. Third-party components and fonts: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
