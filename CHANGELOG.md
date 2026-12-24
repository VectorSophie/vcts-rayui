# Changelog

All notable changes to this project are documented here. No release has been published; consumers should pin a
commit.

## [Unreleased]

### Phase II-IV (branch `phase-2`)

#### Added
- **Text**: HarfBuzz 15.2.0 shaping (kerning including GPOS extension lookups, ligatures, marks, Hangul jamo,
  OpenType features), variable-font instances and features as separate handles (`rui_font_variant`), synthetic bold
  and slant, runtime face replacement, font metrics, per-text font, tracking and line height, CSS-like font choice
  along fallback chains, a fixed-size shaped-run cache, a missing-glyph box instead of the font's `.notdef`.
- **Input methods**: inline composition (`rui_input_preedit`, `rui_ime_take_reset`); on Windows the window is
  subclassed for `WM_IME_*` and the IME is associated only while a text field has focus.
- **Component styles** (`rui_style`, `rui_set_style`, `rui_push_style`/`rui_pop_style`, per-call `style` options):
  every widget's colours and geometry, including focus ring, scrollbar, popup shadow and toggle/checkbox labels.
- **Drawing**: a command-based draw list (quads, triangles, backend callbacks), custom-painted boxes (`rui_custom`)
  with rectangles, lines, polylines, areas, convex shapes, text, icons and textures, application textures, SVG icons
  (`rui_icon_svg`), per-side borders and explicit box shadows.
- **Widgets**: tables (sortable, resizable, virtualized or auto-height), links, tooltips, disclosure sections,
  selectable and copyable text.
- **Custom widgets**: pointer position and buttons, per-widget drag deltas, key queries, cursor requests (pointer,
  resize), frame size; any box with an id reports its rectangle.
- **Rust**: the safe `vcts-rayui` wrapper crate.
- **Examples and tests**: `specimen` (typography), `looks` (two styles of one interface), `test_text`,
  `test_compose`, GPU comparisons for custom paths and hidden windows, the Windows validation harness, a bare raylib
  baseline and a Linux footprint script.

#### Changed
- stb_truetype is no longer used; the tests and examples use the variable TTFs of Mona Sans, Hubot Sans and Martian
  Mono (2.000 / 1.1.0) and Chakra Petch. The golden image changed by kerning.
- Font handles are 1-based (`RUI_NO_FONT` is 0), so zeroed styles mean "the default".
- MinGW builds link libgcc statically; the library still links as C.

#### Fixed
- Custom paths were invisible on the GPU (raylib culls clockwise triangles).
- Atlas rows changed by frames that were built but not drawn were never uploaded (missing glyphs after switching
  pages in a hidden or unchanged window).
- `rui_draw_text` ignored the style's font, tracking and line height.

### Phase I

#### Added
- **Core** (`rayui.h`): an immediate-mode API over retained per-widget state, a four-pass flat layout
  (fit/grow/percent/fixed, wrapping, eliding, floating popups), and a bounded single-channel glyph and shape atlas
  with nine-slice rounded rectangles, shadows, icons and status shapes. Output is CPU-clipped quads; frames whose output
  did not change are reported unchanged. Zero allocations in steady state.
- **Text** (replaced in Phase II): stb_truetype fonts memory-mapped from disk, fallback chains, system CJK fallback discovery, subpixel glyph
  positioning, UTF-8 throughout, word and CJK line breaking.
- **Widgets**: label, button (default, primary, ghost, danger, icon, disabled, selected), toggle, checkbox, segmented
  control, single-line text input (selection, clipboard, password), virtualized list with keyboard selection, scroll
  region, popup, menu with check items, status dot and label, badge, progress (determinate and indeterminate),
  separator, section caption.
- **Input**: an ordered event queue with priority eviction, click trickling, keyboard focus traversal, an IME caret
  rectangle, and a semantic tree for tests and future accessibility bridges.
- **raylib backend** (`rayui_raylib.h`): an event-driven loop (OS wait with timeouts, cross-thread wake, display-rate
  pacing), chained GLFW callbacks, a hidden-create/place/prewarm/show lifecycle, per-monitor scale, close that frees
  the GL context, and native IME placement on Windows.
- **Tray** (`rayui_tray.h`): StatusNotifierItem and dbusmenu over libdbus on Linux, `Shell_NotifyIconW` on Windows,
  notifications, host-restart recovery, its own thread.
- **Examples**: hello, gallery, tray-resident status popup (mock security data), sample window.
- **Tests and tooling**: headless core tests including a golden image, a tray test against a mock host on a private
  session bus, a GPU-versus-software-reference test, benchmarks, a soak script, sanitizer builds, a MinGW
  cross-compile toolchain, clang-tidy configuration, and the Rust FFI crate.
