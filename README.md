<h1 align="center">vcts-rayui</h1>

<p align="center">A small native UI foundation in C, drawn with raylib.<br>
Immediate-mode API, retained state, event-driven, bounded memory.</p>

<p align="center">
<a href="docs/architecture.md">Architecture</a> ·
<a href="docs/api.md">API guide</a> ·
<a href="docs/performance.md">Performance</a> ·
<a href="docs/platforms.md">Platforms</a> ·
<a href="docs/research.md">Research</a> ·
<a href="docs/a3v-integration.md">A3V integration</a>
</p>

<p align="center"><img src="docs/images/status-popup.png" alt="Status popup example" width="300">
&nbsp;&nbsp;<img src="docs/images/gallery-buttons-dark.png" alt="Gallery, buttons" width="520"></p>

vcts-rayui is part of the VectorSophie infrastructure libraries, alongside vcts-ttylib. The application describes its
interface each frame; the library keeps per-widget state, solves layout, and turns the result into textured quads that
sample one atlas. Building a frame takes tens of microseconds. Drawing happens only when the output changed, and the
window loop sleeps in the operating system until input, a timer or a wake from another thread arrives. A native tray
module, independent of rendering, lets a resident process keep an icon without loading GL.

> **Status:** Phase I foundation, unreleased, under active development. Linux behaviour is verified in a cloud VM
> (Xvfb, Mesa llvmpipe, private D-Bus session). Windows code compiles warning-free but has **not been run on a Windows
> desktop yet**. See [docs/platforms.md](docs/platforms.md) for what is verified, built or pending.

## Contents

| Part | Header | What it provides |
|---|---|---|
| Core | `include/rayui.h` | Layout, text (memory-mapped fonts, fallback chains, subpixel positioning), widgets, input and focus, theme tokens, atlas, draw list, stats, semantic tree. No dependency on raylib; no I/O except font files. |
| raylib backend | `include/rayui_raylib.h` | Window lifecycle, event-driven loop with display-rate pacing, chained GLFW input, GPU drawing, screenshots |
| Tray | `include/rayui_tray.h` | Tray icon, menu and notifications. StatusNotifierItem on Linux, `Shell_NotifyIconW` on Windows, on its own thread. |
| Rust | `bindings/rust/vcts-rayui-sys` | Raw FFI with compile-time layout checks; builds the C library through CMake |

**Widgets:** label, button (default, primary, ghost, danger, icon, disabled, selected), toggle, checkbox, segmented
control, text input, virtualized list, scroll region, popup, menu, status dot and label, badge, progress, separator,
section caption, 20 icons, 5 status shapes.

## Building

Requirements: CMake 3.20+, a C11 compiler and network access at configure time. raylib 5.5 and the example fonts are
fetched, pinned and hash-checked. On Linux, install the X11 development packages raylib needs, plus `libdbus-1-dev`
for the tray:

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

Options:

| Option | Default | Effect |
|---|---|---|
| `RAYUI_BACKEND_RAYLIB` | ON | Build the raylib backend. OFF builds the headless core only. |
| `RAYUI_TRAY` | ON | Build the tray module (a stub where no backend exists) |
| `RAYUI_EXAMPLES`, `RAYUI_TESTS` | ON | Examples; tests and benchmarks |
| `RAYUI_FETCH_FONTS` | ON | Download the OFL fonts the tests and examples use |
| `RAYUI_WERROR` | OFF | Warnings as errors |
| `RAYUI_SANITIZE` | empty | e.g. `address,undefined` |

Windows: build with MSVC, or cross-compile from Linux with `-DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake`.

Consume it from another CMake project with `add_subdirectory` or FetchContent, pinned to a commit, and link
`vcts::rayui_raylib`, `vcts::rayui_tray` or `vcts::rayui_core`.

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
    t.font[RUI_F_BODY] = rui_font_add_file(ui, "MonaSans-Regular.ttf", 0);
    t.font[RUI_F_STRONG] = rui_font_add_file(ui, "MonaSans-SemiBold.ttf", 0);
    rui_set_theme(ui, &t);
    state s = { 0 };
    if (rui_window_open(ui, &(rui_window_desc){ .title = "Demo", .width = 360, .height = 240 }))
        rui_window_run(ui, build, &s);
    rui_destroy(ui);
}
```

The examples in `examples/` (built into `build/examples/`):

- `hello`: the program above.
- `gallery`: every widget in both themes, with a live runtime panel.
- `status_popup`: a tray-resident security flyout with mock events, inspired by A3V. The library itself has no A3V
  logic.

Each one accepts `--shot file.png`. `RAYUI_SCALE=1.25` forces a display scale.

## Design in brief

- **Hybrid immediate mode.** Application state stays the single source of truth. The library keeps animation, scroll,
  caret and the last rectangle per widget id. Clicks are resolved against the frame that was on screen.
- **One atlas, quads only.** Glyphs, anti-aliased corner sprites, icons and a white block for fills share one 8-bit
  coverage texture, and clipping happens on the CPU. A frame is normally one draw call, and an unchanged frame is not
  drawn.
- **Bounded memory.** All buffers are sized up front (3.3 MiB by default). The atlas grows to a cap, then clears.
  Capacity overflows drop work and are counted; they never abort. There are no allocations in steady state.
- **Quiet when idle.** The OS wait has timeouts only while something animates. Frames are paced to the display rate.
  The caret does not blink. The tray thread sleeps in `poll(2)` or `GetMessage`.

Details and the reasoning behind each decision are in [docs/architecture.md](docs/architecture.md) and
[docs/research.md](docs/research.md).

## Performance

Measured on a 4-vCPU Xeon VM with **software GL (Mesa llvmpipe)** under Xvfb. GPU and Windows numbers are pending.
Method and the full tables are in [docs/performance.md](docs/performance.md).

| Measurement | Result |
|---|---|
| Build a frame (sample interface, 126 nodes, 680 quads) | 0.028 ms median, 0 allocations |
| Build a frame of a 1,000,000-row list | 0.036 ms median |
| Idle window | 0 CPU ticks in 10 s |
| Library memory: context + 4 memory-mapped fonts | 4.1 MB RSS (core reserve 3.32 MiB) |
| Startup to first visible frame | 57-67 ms, of which 45-55 ms is window and GL context creation |
| 50 window open/close cycles in one process | +1.1 MB RSS |
| 240 s soak, 200 events/s, random input | RSS flat at 113 MB (almost all llvmpipe), 0.145 of one core |

## Integration status

| Consumer | State |
|---|---|
| A3V desktop (replacing the Tauri app) | Planned. The status-popup example covers phase 1 with mock data; see [docs/a3v-integration.md](docs/a3v-integration.md) |

## Documentation

- [Architecture](docs/architecture.md): frame model, rendering, memory, input, window loop, tray, threading
- [API guide](docs/api.md): lifetimes, ownership, layout, widgets, timers, tray
- [Visual system](docs/visual-system.md): tokens and what was taken from the visual references
- [Performance](docs/performance.md): methodology, results, optimisation log, rejected ideas
- [Platforms](docs/platforms.md): verified, built and pending, per platform, plus a Windows checklist
- [Research](docs/research.md): internal and external references, and the alternatives considered
- [Third-party notices](THIRD_PARTY_NOTICES.md), [Changelog](CHANGELOG.md)

## License

MIT, Copyright (c) 2026 VectorSophie. Third-party components and fonts: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
