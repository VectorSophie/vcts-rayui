# Platform support

The status values used below:

- **Verified:** run and checked here, with the test or command named.
- **Built:** compiles warning-free with `-Werror`, but has not been run.
- **Pending:** needs a real desktop session that was not available.

Development happened on a Linux cloud VM (Xvfb, Mesa llvmpipe, a private D-Bus session). No Windows or macOS machine
was used. Windows-specific code was built with a MinGW-w64 cross compiler. Wine could not start in the VM, so that
code has not been executed anywhere.

## Summary

| Area | Linux (X11) | Windows | macOS |
|---|---|---|---|
| Core (layout, text, widgets, input) | Verified: `test_core` (164 checks), sanitizers, valgrind | Built (`test_core.exe`, MinGW); MSVC build in CI, not run here | Should build; not tried |
| raylib backend: window, drawing | Verified on Xvfb + llvmpipe: `test_gpu` (GPU frame equals the software reference within 2 levels), examples, `bench_window` | Built | Not tried |
| Event-driven idle | Verified: 0 CPU ticks in 10 s idle | Built; pending measurement (use cycle-accurate counters, see the cursor switcher's method) | — |
| Window lifecycle (hidden create, place, prewarm, show; close frees GL) | Verified: 50 open/close cycles in-process | Built; pending | — |
| Minimize and restore | Pending: Xvfb has no window manager to iconify with; the loop avoids raylib's minimized wait by design (`FLAG_WINDOW_ALWAYS_RUN`) | Pending | — |
| Tray | Verified against a mock StatusNotifierWatcher/host on a private session bus (`tray_sni`, 20 checks including host restart) | Built (`Shell_NotifyIconW`, `TaskbarCreated` recovery); pending: real tray click, Explorer restart, DPI change, balloon | Stub (`rui_tray_create` returns NULL) |
| Real tray host (KDE Plasma, GNOME + AppIndicator) | Pending: only the mock host was used | — | — |
| Notifications | Built; sent over org.freedesktop.Notifications, but no notification daemon was running to show it | Built (`NIF_INFO`); pending | — |
| Multi-monitor placement | Logic verified headlessly (`rui_place_near` tests); real monitors pending | Pending | — |
| DPI / scale changes | Fractional scales verified by rendering (`RAYUI_SCALE=1.25`, `2`; `test_theme_and_scale_churn` at 1.0-3.0) | Pending: per-monitor-v2 moves between monitors with different scales | — |
| Unicode, font fallback | Verified: Latin, Hangul (Pretendard), kana and kanji (system Noto CJK via `rui_font_add_system_fallback`) | Built: YaHei, Yu Gothic, Malgun Gothic paths; UTF-16 file mapping not run | Paths listed, not run |
| Keyboard interaction | Verified headlessly (focus order, activation, menus, lists, text editing) | Same code; pending in a real window | — |
| IME | Committed text verified (headless); X11: GLFW uses XIMPreeditNothing, so the input method places its own window | Built: `ImmSetCompositionWindow` / `ImmSetCandidateWindow` at the caret; pending with Korean/Japanese IMEs | — |
| Clipboard | Wired through raylib; verified headlessly with stub hooks | Built | — |
| Wayland | Not built (raylib's bundled GLFW is built for X11 here; runs under XWayland) | — | — |

## Windows verification checklist

Run on a Windows 10/11 desktop:

1. Build with MSVC (`cmake -S . -B build && cmake --build build --config Release`) and run `ctest`. Also run
   `test_gpu.exe` in an interactive session.
2. `status_popup.exe`:
   - the tray icon appears;
   - a left click opens the flyout next to the icon on the monitor with the taskbar;
   - clicking elsewhere hides it and frees GL. Check in Process Explorer that no `opengl32` or driver DLL module
     remains loaded after the window closes. Expect it to remain: see architecture.md, process model.
3. Restart Explorer (`taskkill /f /im explorer.exe`, then `start explorer`): the icon must return within about 2 s.
4. Move the gallery between monitors with different scales: the logical size must stay the same and text must stay
   sharp.
5. Type with the Korean and Japanese IMEs in a gallery text field: the candidate window should sit at the caret.
6. Measure idle CPU with `QueryProcessCycleTime` over 120 s, as `limbus-cursors-switcher/tests/windows` does.
7. Paths with Korean characters in the font directory: `rui_font_add_file` maps UTF-16 paths.

## Build requirements

- CMake 3.20+, a C11 compiler (GCC, Clang, MSVC 2019+, MinGW-w64).
- Network access at configure time: raylib 5.5 and the fonts are fetched, pinned and hash-checked.
- **Linux:** the X11 development packages raylib needs (`libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev
  libxi-dev libgl1-mesa-dev`), plus `libdbus-1-dev` for the tray. Without libdbus the tray builds as a stub.
- **Tray test:** `dbus-daemon` and Python 3 with dbus-python and PyGObject. It is skipped when they are missing.
