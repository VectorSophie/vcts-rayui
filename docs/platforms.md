# Platform support

The status values used below:

- **Verified:** run and checked here, with the test or command named.
- **Built:** compiles warning-free with `-Werror`, but has not been run.
- **Pending:** needs a real desktop session that was not available.

Development happened on a Linux cloud VM (Xvfb, Mesa llvmpipe, a private D-Bus session). Windows was then checked on
one desktop (2026-12): Windows 11 Pro, Korean display language, Intel Iris Xe, 125% scaling, two monitors, MSVC 2022
with `/W4 /WX`. No macOS machine was available.

## Summary

| Area | Linux (X11) | Windows | macOS |
|---|---|---|---|
| Core (layout, text, widgets, input) | Verified: `test_core` (164 checks), `test_text` (50), `test_compose` (54), `test_regress`; sanitizers, valgrind | Verified: MSVC `/W4 /WX` build, `ctest` (6 of 6) on the desktop and in CI | Should build; not tried |
| Text shaping (HarfBuzz), variable fonts | Verified: `test_text`, the specimen, the A3V desktop pages | Verified: the specimen and the A3V desktop pages rendered on the desktop | Not tried |
| raylib backend: window, drawing | Verified on Xvfb + llvmpipe: `test_gpu` (GPU frames equal the software reference for the sample interface, custom paths and a hidden-then-shown window), examples, `bench_window` | Verified: `test_gpu` on Intel Iris Xe (OpenGL 3.3), including `RUI_WIN_START_HIDDEN` and `RUI_WIN_HIDE_ON_CLOSE` | Not tried |
| Event-driven idle | Verified: 0 CPU ticks in 10 s idle | Verified with the A3V desktop app: 31-42 ms of CPU per 10 s with the window shown and nothing happening (process time, not cycle counters) | — |
| Window lifecycle (hidden create, place, prewarm, show; close frees GL) | Verified: 50 open/close cycles in-process | Verified: hidden start, hide on close and show again (A3V desktop app); window creation itself took 3.6-5.7 s for bare raylib on the test machine with the screen locked | — |
| Minimize and restore | Pending: Xvfb has no window manager to iconify with; the loop avoids raylib's minimized wait by design (`FLAG_WINDOW_ALWAYS_RUN`) | Pending | — |
| Tray | Verified against a mock StatusNotifierWatcher/host on a private session bus (`tray_sni`, 20 checks including host restart) | Verified: icon shown, hide on close and show again (5 cycles with the A3V desktop app), session end and an installer's close request reported as `RUI_TRAY_SESSION_END` (`tray_win32`, 7 checks); pending: Explorer restart, DPI change, balloon | Stub (`rui_tray_create` returns NULL) |
| Real tray host (KDE Plasma, GNOME + AppIndicator) | Pending: only the mock host was used | — | — |
| Notifications | Built; sent over org.freedesktop.Notifications, but no notification daemon was running to show it | Built (`NIF_INFO`); pending | — |
| Multi-monitor placement | Logic verified headlessly (`rui_place_near` tests); real monitors pending | Pending | — |
| DPI / scale changes | Fractional scales verified by rendering (`RAYUI_SCALE=1.25`, `2`; `test_theme_and_scale_churn` at 1.0-3.0) | Pending: per-monitor-v2 moves between monitors with different scales | — |
| Unicode, font fallback | Verified: Latin, Hangul (Pretendard), kana and kanji (system Noto CJK via `rui_font_add_system_fallback`) | Verified on a Korean desktop: the chain Malgun Gothic, Yu Gothic, Microsoft YaHei, Segoe UI Symbol (`test_system_fallback_chain`; kanji and symbols that Malgun lacks now draw) | Paths listed, not run |
| Keyboard interaction | Verified headlessly (focus order, activation, menus, lists, text editing) | Same code; pending in a real window | — |
| IME | Committed text and inline composition verified headlessly (`test_ime`); X11: GLFW uses XIMPreeditNothing, so the input method shows the composition in its own window | Built: the window is subclassed for `WM_IME_*`, composition drawn inline, candidate window at the caret, IME associated only while a text field has focus; pending with Korean and Japanese IMEs | — |
| Clipboard | Wired through raylib; verified headlessly with stub hooks | Built | — |
| Wayland | Not built (raylib's bundled GLFW is built for X11 here; runs under XWayland) | — | — |

## Windows validation

`tests/windows/validate.ps1` runs on a Windows 10/11 desktop (not over Remote Desktop) from a Developer PowerShell:

```powershell
powershell -ExecutionPolicy Bypass -File tests\windows\validate.ps1 -A3vDesktop <path>\a3v-desktop.exe -LongMinutes 30 -Manual
```

It builds and tests, measures the bare raylib baseline, `hello`, the gallery and the A3V desktop app the same way
(cold and warm start to a visible window, working set, private bytes, dedicated GPU memory, idle CPU and cycles, CPU
during a pointer sweep), runs 20 open/close cycles, restarts Explorer under the tray example, samples private bytes
over a long run, and asks about what needs a person: keyboard, Korean and Japanese input (including a focus change
mid-composition), mixed-DPI monitors, monitor changes, minimize and restore, sleep and resume, theme change, the tray
menu, and Korean characters in paths. Results go to `.dev\validate\<time>\` as JSON and Markdown.

## Build requirements

- CMake 3.20+, a C11 and a C++11 compiler (GCC, Clang, MSVC 2019+, MinGW-w64). HarfBuzz is compiled as C++ without
  exceptions or RTTI; the library links as C (no libstdc++).
- Network access at configure time: raylib 5.5, HarfBuzz 15.2.0 and the fonts are fetched, pinned and hash-checked.
  Offline: `FETCHCONTENT_SOURCE_DIR_RAYLIB` / `_HARFBUZZ` point at local copies of the same releases (raylib commit
  c1ab645c, HarfBuzz 15.2.0).
- **Linux:** the X11 development packages raylib needs (`libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev
  libxi-dev libgl1-mesa-dev`), plus `libdbus-1-dev` for the tray. Without libdbus the tray builds as a stub.
- **Tray test:** `dbus-daemon` and Python 3 with dbus-python and PyGObject. It is skipped when they are missing.
