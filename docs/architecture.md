# Architecture

vcts-rayui has three independent parts:

```
 application ──► rayui.h (core)          renderer-independent, no I/O except font files
                   │  rui_draw_list: commands over quads and triangles, one coverage atlas
                   ▼
                 rayui_raylib.h          window lifecycle, event-driven loop, GLFW input, GPU drawing
                 rayui_tray.h            native tray icon, menu, notifications (no GL, own thread)
```

The core does not depend on raylib. It is tested headlessly with a software reference renderer (tests/swr.c), and
another backend could replace the raylib one without changing the API. The tray does not depend on either.

## Frame model

Each frame is a pure function of application state plus retained widget state:

1. **Input resolution** (`rui_begin_frame`). Queued input events are resolved against the hit list of the frame that
   was on screen: the rectangles the user actually saw and clicked. The results are per-widget answers (hovered,
   pressed, clicked, focused, scroll deltas, typed text), so `rui_button()` returns its click immediately when called,
   in the same frame.
2. **Build.** Widget calls append nodes to a flat array in pre-order: boxes, text, sprites, custom-painted boxes and
   images. Strings are copied into a per-frame arena, so the application can pass temporary buffers. Interaction state
   (hover fade, toggle position, scroll, caret, column widths) lives in a fixed open-addressing table keyed by widget
   id. Widgets read their colours and geometry from component styles (below), never from constants.
3. **Layout** (`rui_end_frame`). Four passes over the array, with no recursion: fit widths bottom-up, distribute widths
   top-down (fixed, percent, fit, grow, with fit children shrinking on overflow, which makes text elide or wrap), wrap
   text, fit heights bottom-up, then distribute heights and position top-down. Floating popups are placed against
   their anchor here, flipping above it when there is no room below.
4. **Emit.** The tree becomes draw commands in physical pixels. Rounded rectangles are nine-slices of anti-aliased
   corner sprites, borders are rings, text is glyph quads, and icons and status shapes are rasterized sprites; all of
   these are axis-aligned quads, clipped exactly on the CPU. Custom-painted boxes call the application's paint
   function here, with their final rectangle; paths it draws (lines, polylines, areas, convex shapes) and
   application textures become triangle commands clipped by scissor, and it may insert a callback into the
   backend's own drawing. The visible rectangles of interactive nodes become the next frame's hit list, and nodes
   with a role become the semantic tree.
5. **Compare.** A 64-bit hash of the quads, vertices and commands, atlas generation, size and background decides
   `changed`. An unchanged frame is not drawn at all.

`rui_end_frame` can also return `again`:
- when the layout moved under the pointer (hover now targets something else);
- when a popup opened;
- when queued input was held back for the next frame (one click per frame; see Input).

It is bounded: layout reasons stop after three consecutive passes. Queued input always gets its frames.

### Why the one-frame-old hit list is correct

Clay and Dear ImGui also hit-test against the previous layout. Clay calls it a lag. Here it is the intended semantics,
because the previous layout is what was on screen when the click happened. If a frame moves content under a stationary
pointer, the end-of-frame check asks for another pass, so the screen settles before the loop sleeps.

## Component styles

Tokens (`rui_theme`) are the palette; a style (`rui_style`) is how one kind of component uses it: state colours
(normal, hover, active, selected, disabled, plus an accent part), radius, border, padding, fixed height, gap, font,
size, tracking, icon size, alignment and shadow. `rui_set_theme` derives a full set of styles from the tokens
(`rui_style_default`), reproducing the defaults exactly. A widget asks for the effective style: the innermost style
pushed for that kind (`rui_push_style`, 32 deep, reset each frame), else the global one (`rui_set_style`), unless its
options carry one for that call. The focus ring, scrollbars and popup shadows are styles too.

## Text

Text goes through HarfBuzz: chunks (split at line breaks, and at spaces past 512 bytes), runs of one font and script
along the fallback chain, shaping, and glyph records in em units cached in a ring of fixed size, keyed by the chunk's
bytes and font. A chunk is shaped once for every size and DPI. Measurement and line breaking walk the cached
clusters; glyph outlines come from HarfBuzz with variations applied and are rasterized like every other shape.
[typography.md](typography.md) has the pipeline, the reasons for the library choice and the measurements.

## Rendering

A draw list is a sequence of commands: quads sampling the atlas, triangles sampling the atlas or an application
texture under a scissor rectangle, and backend callbacks. Most frames are a single quad command. Every built-in
element is a textured quad (`rui_quad`: pixel rectangle, atlas texels, RGBA) sampling one atlas:

- **The white block**, a 4×4 opaque square at (0,0), used for solid rectangles.
- **Fill and ring sprites**: a (2r+1)² anti-aliased rounded square per radius, or per radius and border width, drawn
  as nine quads. The corners are copied 1:1 and the edges stretch the middle texel row or column. A radius-6 button
  costs nine quads and one sprite cached for every button.
- **Shadow sprites**: a rounded rectangle blurred by three box passes, nine-sliced the same way.
- **Icons and status shapes**: geometry on a 16-unit grid with one stroke weight (1.5 units), round joins and caps,
  rasterized per pixel size by a signed-area accumulation rasterizer (src/core/raster.c). Stroke joints are discs, and
  overlapping polygons of the same winding saturate, so strokes union cleanly.
- **Glyphs**, from HarfBuzz outlines rasterized at the exact pixel size and a quarter-pixel horizontal phase, keyed by
  font instance, glyph, size and phase. Quads land on whole pixels; the atlas is sampled with nearest filtering.
- **Application icons** registered from SVG markup (`rui_icon_svg`), stored as flattened paths and rasterized per size.

The atlas holds 8-bit coverage, packed in shelves. It starts at `atlas_min` (512) and doubles up to `atlas_max` (1024).
Texel coordinates survive the growth, so nothing is invalidated. When it is full at the cap, it is cleared and the
frame's emit pass runs again, so every quad refers to fresh contents. A frame that needs more than the whole atlas
misses some glyphs and counts it, but never loops. The raylib backend uploads only the dirty rows, including those of
frames that were built but not drawn (hidden or minimized window). It samples the
single-channel texture through a GL 3.3 swizzle `(1,1,1,R)`, which halves atlas memory without a shader compile. It
falls back to a luminance-alpha copy on older GL.

The result is one texture and no state changes for the built-in elements: rlgl draws a typical frame in one call.
The sample interface emits about 670 quads. Triangle commands disable raylib's back-face culling while they draw,
because paths come in either winding.

## Memory

| Buffer | Default | Notes |
|---|---|---|
| nodes | 4096 × 280 B | per-frame tree; overflow drops nodes and counts them |
| quads | 16384 × 28 B | overflow drops quads and counts them |
| vertices, commands | 8192 × 20 B, 512 × 72 B | custom paths and textures; overflow drops and counts |
| shaped text | 16384 × 24 B, 4096-slot index | allocated with the first font; a ring, oldest runs retired |
| hit list, semantics | 2 × 4096 × (28 + 32) B | double-buffered: the previous frame stays queryable |
| frame arenas | 2 × 128 KiB | strings; double-buffered so last frame's labels stay valid |
| widget state | 2 × 2048 × 72 B | open addressing; at 75 % full, entries unseen for two frames are dropped |
| sprite cache | 4096 × 24 B | cleared with the atlas |
| atlas | 512² to 1024² × 1 B | the only buffer that grows, bounded by `atlas_max` |
| raster scratch | 256 KiB + 256 KiB | glyph bitmaps and polygon accumulation |

Everything above is allocated in `rui_create()` from `rui_config` (shaped text and the SVG icon store on first use),
through an optional allocator. The defaults reserve 4.4 MiB with fonts loaded. HarfBuzz's own heap (faces, fonts,
shaping plans; about 0.2-0.3 MiB) goes through counting hooks and is reported as `text_heap_bytes`. After warm-up, a frame performs no allocation; a counting-allocator test enforces this over 200 frames with
pointer and wheel input. Font files are memory-mapped read-only, not copied: a 20 MB CJK collection only costs the
pages holding glyphs that are drawn.

Capacity limits degrade instead of failing:
- a full node array drops nodes and counts them;
- a full quad list drops quads;
- a full state table falls back to stateless widgets;
- a full atlas clears itself.

Each case shows up in `rui_stats`.

## Input

Platform input is pushed as ordered events (`rui_input_*`) into a 512-entry queue:

- **Consecutive pointer moves and wheel notches merge.** When the queue is full, moves are evicted first, then scrolls,
  then typed text; buttons and keys go last.
- **Every event carries the pointer position from when it was pushed**, so evicting a move cannot misplace a click.
- **After an event that completes a click or activation, the rest of the queue waits for the next frame** (`again` is
  set). Widgets answer "clicked" once per frame, so this keeps five rapid clicks from merging into one; the test
  suite checks it under a flood of 10,000 moves.
- **Keyboard.** Tab and Shift+Tab move focus in build order within the top layer. Up and Down move inside open menus.
  Enter and Space activate the focused widget. Escape closes the top popup. Lists handle arrows, Page keys, Home and
  End. The focus ring is drawn only when focus came from the keyboard.
- **Text.** Committed codepoints, including IME commits, are queued as events; up to 128 per frame reach text fields,
  compared with raylib's 16. An IME composition (`rui_input_preedit`) is drawn inside the focused field, underlined;
  if focus moves mid-composition the field commits it, as browsers do. The caret rectangle is exposed for placing the
  IME's candidate window. The caret does not blink: a blinking caret would need two timer wakeups a second for as long
  as a field has focus.

## Window loop (raylib backend)

`rui_window_step()` is one iteration:

1. **Sleep in the OS.** If nothing needs a frame, it blocks in `glfwWaitEvents()`; with an animation or timer
   deadline, in `glfwWaitEventsTimeout()`. `rui_window_wake()` (any thread) posts `glfwPostEmptyEvent()`.
2. **Chained callbacks.** GLFW callbacks are chained, so raylib's own handlers still run. Input becomes rui events in
   arrival order, including input that arrives while the loop sleeps.
3. **Pacing.** Frames are never built faster than the monitor refreshes. In a soak test with 200 mock events per
   second, this cut CPU by 2.6×.
4. **Settle.** The core is run until `again` clears (at most four passes). The frame is drawn only if it changed, the
   window is visible and it is not minimized.

**Window lifecycle:** open creates the window hidden, places it on the target monitor (primary, pointer, or next to an
anchor such as a tray icon) at that monitor's scale, draws once unseen so glyphs are rasterized at the final size,
then shows it. Escape no longer closes the window: raylib's default exit key is disabled.

**Scale:** the window uses physical pixels and a logical size, without `FLAG_WINDOW_HIGHDPI` (its mouse scaling is
wrong at 125 % on Windows, a limbus-cursors-switcher finding). When a content-scale change arrives, the window resizes
to keep its logical size, and glyphs re-rasterize at the new pixel size.

**raylib settings:** the window is created with `FLAG_WINDOW_ALWAYS_RUN`, so raylib never blocks inside `EndDrawing`
while minimized; this loop does its own waiting. raylib's F12 screenshot, Ctrl+F12 GIF recording and
automation-event recording are compiled out. Window options raylib keeps from an earlier window (it ORs config flags
into global state) are cleared again after `InitWindow`.

**Close:** destroys the window and GL context and frees the texture. On glibc it also calls `malloc_trim`, because the
GL driver frees tens of megabytes that glibc would otherwise keep.

### Process model for resident applications

A tray application should keep GL out of its resident state, as limbus-cursors-switcher does. vcts-rayui supports
two models:

- **One process.** The tray thread runs permanently. A click opens the window (about 60 ms on llvmpipe), and closing
  it frees the GL context. Measured: RSS returns to within about 1 MB of the previous cycle on each open/close (50
  cycles: +1.1 MB). It stays above the pre-window level, because the GL driver libraries remain loaded.
- **Two processes.** A resident tray process with no GL starts the UI as a child process. This is the only way to
  return to the exact pre-window footprint. The cursor switcher measured 2.7 MB private / 12.9 MB working set for its
  tray process on Windows. The library leaves this choice to the application. `examples/status_popup` demonstrates
  the one-process model.

## Tray

Each tray runs on its own thread, blocked in the OS: `poll(2)` on the session-bus socket and a self-pipe on Linux,
`GetMessage` on Windows. An idle tray therefore costs no CPU, and a modal Windows tray menu cannot stall the UI thread.
API calls only change shared state under a mutex and poke the thread. Events (activate, menu choice, host lost or back)
are queued; an optional `wake` callback runs after each one. Pass `rui_window_wake` to wake a sleeping window loop.

- **Linux.** StatusNotifierItem with com.canonical.dbusmenu over a private libdbus connection. It re-registers when
  the StatusNotifierWatcher reappears (the equivalent of an Explorer restart). Notifications go to
  org.freedesktop.Notifications.
- **Windows.** `Shell_NotifyIconW` with `NOTIFYICON_VERSION_4`, owned by a hidden top-level window that receives the
  `TaskbarCreated` broadcast. It retries every 2 s while the shell is not ready, falls back to `NIM_MODIFY` (the
  broadcast also arrives on DPI changes), and opens the menu after `SetForegroundWindow`. Click events report the icon
  rectangle for anchoring the popup. Notifications use `NIF_INFO`.

## Threading

A `rui_ctx` belongs to one thread. `rui_window_wake()` is the only function meant to be called from other threads.
Tray functions are thread-safe. The window API is a singleton, because raylib supports one window per process.
HarfBuzz is built with its own mutexes, so separate contexts on separate threads are safe. The Rust wrapper encodes
this: `Ui` is neither `Send` nor `Sync`, `wake()` is a free function, and `Tray` is `Send`.

## Limits

- **Bidirectional text** is not laid out (right-to-left runs are drawn in logical order).
- **Accessibility.** There is no UI Automation or AT-SPI bridge yet. The semantic tree (role, label, state, rectangle
  per node) is the integration point; the plan is in [typography.md](typography.md#known-limitations).
- **Inline IME composition** exists on Windows only; X11 keeps the input method's own window, and macOS and Wayland
  have none (GLFW limitations).
- **Multiple windows.** A raylib limitation. Use popups within the window, or a second process.
- **Variable-height virtualization.** Virtualized lists and tables need a fixed row height; pages with many
  variable-height rows paginate (as the A3V desktop session page does).
