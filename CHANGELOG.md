# Changelog

All notable changes to this project are documented here. No release has been published; consumers should pin a
commit.

## [Unreleased]

### Added
- **Core** (`rayui.h`): an immediate-mode API over retained per-widget state, a four-pass flat layout
  (fit/grow/percent/fixed, wrapping, eliding, floating popups), and a bounded single-channel glyph and shape atlas
  with nine-slice rounded rectangles, shadows, icons and status shapes. Output is CPU-clipped quads; frames whose output
  did not change are reported unchanged. Zero allocations in steady state.
- **Text**: stb_truetype fonts memory-mapped from disk, fallback chains, system CJK fallback discovery, subpixel glyph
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
