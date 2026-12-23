# Visual system

The owner supplied two reference screenshots. "Encom" is an issue tracker: neutral graphite sidebar, grouped list,
status rings, priority bars, mono issue ids. "Stefan" is a password-manager vault: lighter sidebar, blue selection,
lavender field labels, grouped field panel. The A3V dashboard tokens (`crates/dashboard/src/app.css`) were the third
input. The theme encodes what the three share. Everything else stays a token, so the look can move without touching
widget code.

## What was taken from the references

- **Neutral graphite surfaces, close in value.** The background is `#1B1C1E`, panels `#202124`, group headers and
  inputs `#25262A`, controls `#2A2B2F`. Separation comes from one-pixel hairlines (`#2C2D31`), not shadows or
  gradients.
- **Three text levels.** Primary `#E4E5E7`, secondary `#9A9CA3`, faint `#6C6E76` for ids, timestamps and section
  captions. Both references lean on this hierarchy rather than on size.
- **One accent.** `#3D7EFF` in dark, A3V blue `#005FFC` in light. It is used for the primary action, selection, focus
  and the "on" state, and nothing else.
- **Severity carried by shape and colour.** Ring for informational or idle, diamond for warning, triangle for high,
  square for critical, filled dot for healthy. The rule comes from the A3V dashboard; the Encom status rings showed the
  scale it works at (9-10 px).
- **Restrained geometry.** A 5 px radius on controls and 8 px on panels and popups (Stefan's grouped field panel), with
  no pill shapes except switches. One stroke weight for icons. Shadows only on floating panels.
- **Compact density.** A 13 px body, 32 px rows and 28 px controls by default. A density setting in the gallery offers
  28 or 38 px rows.
- **Monospace for machine text.** Ids, paths and counts use the mono role (Martian Mono in the examples), as A3V does
  for rule ids and the Encom screenshot for issue keys.

## What was deliberately not decided

- **The final accent hue and the light theme's surfaces.** The light preset follows the A3V dashboard's light tokens
  because it was the only light reference.
- **Brand fonts.** The library has four font roles (body, strong, mono, display) and ships no font. The examples
  download Mona Sans and Martian Mono (A3V's brand families, OFL, unmodified static TTFs, so the "Mona Sans" reserved
  name is respected) and Pretendard for Hangul. Inter (the Encom look) would also work; its static TTFs are only
  distributed in a 33 MB archive, which is why the examples do not fetch it.
- **Iconography beyond the 20 working icons** needed by the gallery and popup. The geometry lives in
  `src/core/icons.c` on a 16-unit grid, so a larger set, or a different stroke weight, is a data change.
- **Motion character.** Linear 110 ms fades for hover and press, a slide for switches, eased wheel scrolling.
  `motion_ms = 0` disables all of it.

## Avoided

- **Card grids and large radii.** Panels are flat surfaces with hairlines, not floating cards.
- **Decorative gradients and glow.** The old A3V app's palette (cyan secondary, glow shadows) is what the A3V redesign
  spec called "templated AI-startup dark mode".
- **Hand cursors and hover lifts on buttons.** Desktop convention: the arrow pointer, with an I-beam over text fields.
- **A blinking caret.** It costs two timer wakeups a second while a field has focus.

## Tokens

| Token | Dark | Light | Used for |
|---|---|---|---|
| `RUI_C_BG` | `#1B1C1E` | `#FAFAF9` | window |
| `RUI_C_SURFACE` | `#202124` | `#F3F3F2` | sidebars, panels, popups |
| `RUI_C_SURFACE_ALT` | `#25262A` | `#EDEDEB` | inputs, segmented track, progress track |
| `RUI_C_RAISED` | `#2A2B2F` | `#FFFFFF` | buttons |
| `RUI_C_HOVER` / `PRESSED` | white 14 / 24 alpha | black 10 / 20 alpha | overlays |
| `RUI_C_SELECTED` | `#2C3A55` | `#DCE7FF` | selected rows |
| `RUI_C_BORDER` / `BORDER_STRONG` | `#2C2D31` / `#3A3B40` | `#E5E4E2` / `#D3D2CF` | hairlines / control outlines |
| `RUI_C_TEXT` / `MUTED` / `FAINT` | `#E4E5E7` / `#9A9CA3` / `#6C6E76` | `#1C1B19` / `#5F5D58` / `#8E8C86` | text levels |
| `RUI_C_ACCENT` | `#3D7EFF` | `#005FFC` | primary, selection, on |
| `RUI_C_OK` / `INFO` / `WARN` / `HIGH` / `CRIT` | `#4CB782` / `#6E9BFF` / `#E5B53D` / `#F08A4B` / `#EF5A5A` | `#15803D` / `#2563EB` / `#B7791F` / `#D9480F` / `#C0262D` | status |

Screenshots of the result, rendered by the raylib backend on Xvfb: [status popup](images/status-popup.png),
[at 2x](images/status-popup-2x.png), [buttons](images/gallery-buttons-dark.png),
[status](images/gallery-status-dark.png), [list, light theme](images/gallery-lists-light.png).
