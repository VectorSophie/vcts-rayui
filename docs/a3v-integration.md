# Path to replacing the A3V desktop app

A3V's desktop app (`A3V-app`) is Tauri 2 with React 18:
- a 1080×700 decorated window with Dashboard, Scan, Vaccine and Bench pages;
- a tray with "Show A3V" and "Quit";
- the a3v crates linked in process.

It was last changed in May 2026 and lags a3v 2.5.0-rc.1. Reading it turned up these defects:
- `run_bench` is not registered as a command;
- `vaccine_stop` leaves the guard running;
- severities are compared case-sensitively;
- Inter is fetched from Google Fonts with no CSP.

No resource measurements of it exist. A WebView2 app normally runs several processes; measure its private memory and
idle CPU on Windows before quoting a comparison.

vcts-rayui contains no A3V logic. `examples/status_popup.c` shows the shape of an A3V front end using mock data: the
`VaccineEvent` kinds, three event severities and the score labels.

## Recommended structure

```
a3v (Rust)                         vcts-rayui (C, via bindings/rust)
├── a3v tray   resident, no GL ──► rayui_tray: icon, menu, notifications on critical events
│     │ spawns on click
│     ▼
├── a3v ui     child process  ──► rayui core + raylib backend: flyout or full window
│     data: in-process crates (as A3V-app does today) or the dashboard's loopback SSE /api/events
└── existing CLI, guard, dashboard unchanged
```

- **Tray process without GL.** This is limbus-cursors-switcher's model. The resident footprint stays small, and closing
  the UI returns all graphics memory, because the UI process exits. In-process open/close also works (see
  [architecture.md](architecture.md), "Process model"), but the GL driver stays loaded.
- **Data.** The UI can link `a3v-vaccine` and `a3v-core` directly, as the Tauri app does, or consume
  `GET /api/events` (SSE, event name `vaccine`, JSON `VaccineEvent`) from the dashboard. The SSE route keeps the UI
  binary free of the security crates.
- **Notifications.** `rui_tray_notify` on `critical` events. The Tauri app registers its notification plugin but never
  calls it.

## Phases

1. **Status flyout and tray.** Replaces the tray plus the Vaccine page's live feed. Everything it needs exists now:
   - tray with menu and icon recovery;
   - flyout placed at the tray icon rectangle;
   - virtualized event list, severity shapes, segmented filter, toggle, progress, buttons, menus;
   - event-driven idle, and frame pacing for bursty events.

   It still needs a Rust wrapper for the widgets the flyout uses (the `-sys` crate covers the C API), and a
   real-Windows check of the tray (platforms.md checklist).
2. **Main window: Dashboard and Vaccine.** Stat panels, recent events and the workspace picker. This phase needs:
   - a native folder dialog (Win32 `IFileOpenDialog`; portal or zenity on Linux), not yet in the library;
   - tooltips.
3. **Scan and Bench.** Per-agent scores and per-category ASR. This phase needs:
   - a table with columns and sorting, built on the virtual list;
   - a simple bar chart, which can be drawn with boxes.

   Add these only when this phase starts: each new widget should come from an actual screen.
4. **Retire the Tauri app.** Do this once phases 1 to 3 match its features and the Windows verification list in
   [platforms.md](platforms.md) has passed on a real desktop.

## Fonts

The A3V brand uses Hubot Sans (display), Mona Sans (text), Martian Mono (ids) and Chakra Petch (score numerals), all
OFL. The repository ships WOFF2 variable fonts, which stb_truetype cannot read. Use the upstream static TTF
instances, unmodified. That respects the "Mona"/"Hubot" reserved font names, which a converted or subset copy would
have to drop. The examples already download Mona Sans and Martian Mono this way, pinned by tag and SHA-256.

## Rust

`bindings/rust` contains the `vcts-rayui-sys` crate: `extern "C"` declarations for the core, window and tray APIs. Its
`build.rs` builds the C library with CMake, which fetches raylib 5.5. The crate includes a headless test that creates a
context, builds a frame with a button and checks the stats. A safe wrapper should follow the API's own model: borrow a
`&mut Ui` inside a build closure, reuse one buffer for NUL-terminating labels so frames stay allocation-free, and
expose `rui_frame_result` as is.
