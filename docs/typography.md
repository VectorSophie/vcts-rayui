# Typography

RayUI draws text from the fonts the application supplies, with shaping, variable-font instances and fallback chains,
and keeps the work bounded: shaped runs and glyph bitmaps are cached in fixed-size structures and a steady-state frame
allocates nothing.

![Typography specimen](images/typography-specimen.png)

`examples/specimen.c` produces this page. The segmented control at the top replaces the body face at runtime.

## Pipeline

| Stage | Implementation |
|---|---|
| Fonts | `rui_font_add_file` memory-maps TrueType/OpenType files (glyf, CFF, CFF2; `.ttc` collections by index). A handle names one *instance* of a face; `rui_font_variant` makes more instances from the same bytes. |
| Fallback | Each handle has a fallback handle, forming a chain. A character takes the first font in the chain that has it, as in CSS. Combining marks, joiners and variation selectors stay with the preceding character's font. |
| Itemization | Text is split at line breaks and, past 512 bytes, at spaces into chunks; chunks into runs of one font and script class (Latin and other alphabets, Hangul, kana and Han). |
| Shaping | HarfBuzz 15.2.0 shapes each run: kerning (including GPOS extension lookups), ligatures, mark positioning, Hangul jamo composition, the features of the instance (`tnum`, `ss01`, ...). Optional ligatures are turned off for letter-spaced text, as CSS does. |
| Shaped-run cache | Glyph records (24 bytes: glyph, font, cluster range, advance and offsets in em) in a ring of `rui_config.shape_glyphs` records (default 16384), indexed by a hash of the chunk bytes, font and feature state. A chunk is shaped once for every size and DPI because unhinted positions scale linearly. |
| Layout | Widths, fitting and line breaking walk clusters. Lines break at spaces, before CJK ideographs and kana, and inside a word only when it is wider than the line. Line boxes use the primary font's ascent and descent (typo metrics when the font sets USE_TYPO_METRICS) with the text's line height, half-leading split as in CSS. |
| Rasterization | Outlines come from HarfBuzz with the instance's variations applied (`hb_font_draw_glyph`), are flattened and filled by the same coverage rasterizer as every other shape. Glyphs are placed at quarter-pixel horizontal phases, unhinted, which matches browser grayscale rendering. |
| Atlas | One 8-bit coverage atlas, shelf-packed, keyed by font instance, glyph, size in quarter pixels and phase; it grows to `atlas_max` and is cleared when full. |

## Fonts and instances

```c
rui_font mona = rui_font_add_file(ui, "MonaSans-Variable.ttf", 0);   /* default instance: wght 200 */
rui_font body = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, NULL);
rui_font strong = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 600 }, 1, NULL);
rui_font figures = rui_font_variant(ui, body, NULL, 0, "tnum");
rui_font cjk = rui_font_add_file(ui, "Pretendard-Regular.otf", 0);
rui_font_set_fallback(ui, mona, cjk);           /* variants made later inherit it */
rui_font_set_fallback(ui, cjk, rui_font_add_system_fallback(ui));
```

- Handles are cheap: an instance shares the face's mapped bytes. A context holds up to 64.
- Styles and text styles take an explicit `font`; the theme's four roles (body, strong, mono, display) are defaults.
- `rui_font_set_synthetic` emboldens or slants a face without a bold or italic, such as a CJK system font.
- `rui_font_replace_file` / `_memory` swap the face behind a handle and every variant made from it. Handles, axes,
  features and fallbacks stay; shaped runs and glyphs are dropped.
- `rui_font_get_metrics` reports ascent, descent, line gap, units per em and the number of variation axes.
- Text styles carry `tracking` (letter spacing in em, after each cluster) and `line_height` (a multiple of the size).

WOFF and WOFF2 files are not read: decoding WOFF2 needs Brotli, and the WOFF2 files web projects ship are usually
subsets. Ship the upstream TTF or OTF.

## A3V's typography

The A3V dashboard (`crates/dashboard/src/app.css`) uses four families, all under the SIL Open Font License 1.1:

| Role | Family | Use in the dashboard | RayUI instance |
|---|---|---|---|
| Body, UI | Mona Sans 2.000 (wght 200-900, wdth 75-125) | 14 px, line height 1.45; weights 400, 500 (navigation, table headers, chips), 600 (headings), 700, 800 | `rui_font_variant(mona, wght)` |
| Display | Hubot Sans 2.000 (wght 200-900, wdth 75-125) | Page titles 16/20/22 px at width 108; brand 17 px at width 112, -0.01em | `wght 600, wdth 108` / `112` |
| Monospace | Martian Mono 1.1.0 (wght 100-800, wdth 75-112.5) | IDs and code at 0.88em; the dashboard's file is instanced at width 100 | `wght 400, wdth 100` |
| Score | Chakra Petch SemiBold (static) | Score numerals 46 px, -0.02em, line height 1 | the static face |

The dashboard embeds Latin-only WOFF2 subsets, so Korean and Japanese fall back to the operating system's fonts.
RayUI uses the full upstream variable TTFs at the same versions (pinned by commit and SHA-256 in `CMakeLists.txt`),
whose Latin outlines and advances are identical to the dashboard's subsets, plus Pretendard and the system CJK font
as fallbacks. Using unmodified upstream files also keeps the Reserved Font Names ("Mona", "Hubot") out of question:
an instanced or subsetted copy would be a Modified Version.

Two findings from the comparison:

- The variable files' default instance is ExtraLight (wght 200; Hubot also at width 75). A renderer that ignores
  variations, as stb_truetype does, draws all of A3V's text at that weight: measured ink for "Activity" at 14 px was
  47% of the weight-400 instance.
- The static Mona Sans TTFs used before (github/mona-sans v2.0.27, version 2.027) are a later design revision: 93 of
  95 ASCII advances differ from the dashboard's 2.000 by up to 60 units per em.

Mona Sans has the GitHub mark as its `.notdef` glyph. When no font in a chain has a character, RayUI draws a plain
missing-glyph box instead of the primary font's `.notdef`.

## Choice of libraries

| Option | Variable fonts | GPOS kerning | Outlines | Size (x86-64, -Os) | Verdict |
|---|---|---|---|---|---|
| stb_truetype 1.26 (before) | No | Only direct lookup type 2 (none for Mona Sans) | Yes | 39 KB | Wrong weights and spacing for A3V |
| FreeType 2.15 | Yes | No (legacy `kern` only) | Yes, hinted | 122-257 KB | Still needs a shaper; hinting is not wanted |
| kb_text_shape 2.34 | Deltas only | Yes | No | 503 KB | No outlines; not hardened against untrusted fonts |
| HarfBuzz 15.2.0, lean build | Yes | Yes | Yes (`hb-draw`) | 713 KB object, +591 KB linked | Chosen |

HarfBuzz alone covers shaping and variation-applied outlines, so no second font library is needed. It is compiled as
its single-file amalgamation (`src/harfbuzz.cc`) with `src/core/rui-hb-config.h`: no AAT, no legacy APIs, no
subsetter, no file I/O, no colour or bitmap fonts, no math or vertical tables; variations, drawing, CFF/CFF2 and all
OpenType shapers stay. It is built without exceptions or RTTI and with pthread or Win32 mutexes, so the library still
links as C (no libstdc++; MinGW links libgcc statically). Its heap goes through counting hooks
(`rui_stats.text_heap_bytes`). Licence: Old MIT.

## Input methods

| Platform | Composition display | Committed text |
|---|---|---|
| Windows | Inline: the GLFW window is subclassed for `WM_IME_*`; the composition (`GCS_COMPSTR` with cursor and target clause) is drawn inside the field, underlined, the conversion clause heavier. The IME's own composition window is hidden; the candidate list is placed at the caret. | `GCS_RESULTSTR` as characters; the message is not passed on, so the result does not also arrive as `WM_CHAR`. |
| Linux X11 | The input method's own window (GLFW creates its input context with `XIMPreeditNothing`). | Through GLFW's character callback. |
| macOS, Wayland | Not implemented (GLFW 3.4 has no text-input API; raylib applications usually run under XWayland). | Through GLFW. |

Applications with their own backend call `rui_input_preedit(ctx, utf8, caret, target_start, target_len)` and
`rui_input_char`. When focus leaves a field mid-composition the field commits the composition itself, as browsers
do, and `rui_ime_take_reset` tells the backend to cancel the IME's copy. On Windows the IME is associated with the
window only while a text field has focus, so keyboard shortcuts typed elsewhere are not composed.

The Windows code compiles under MinGW with `-Werror`; it has not yet been exercised with the Korean and Japanese
IMEs on a Windows desktop (see `platforms.md`).

## Measurements

Linux x86-64, GCC 13, `-O2`, headless core, the sample interface (`bench_core`, `tests/sample_ui.c`) at 900x600.
"Before" is commit 772da80 (stb_truetype, static Mona Sans 2.027); "after" is the HarfBuzz pipeline with the variable
fonts.

| | Before | After |
|---|---|---|
| Code size of a minimal program (stripped, `--gc-sections`) | 178 KB | 770 KB |
| `hello.exe`, MinGW, stripped | about 1.27 MB | 1.97 MB |
| Context creation | 0.38 ms | 0.18 ms (application icon store now allocated on first use) |
| Loading the four sample fonts | 0.04 ms | 0.09 ms |
| First frame (shaping plans, glyph rasterization) | 0.52 ms | 1.05 ms |
| First frame after a DPI change to 2x | 0.67 ms | 0.73 ms |
| Idle frame, unchanged (median) | 0.032 ms | 0.039 ms |
| Wrapped text, 40 paragraphs (median) | 0.173 ms | 0.252 ms |
| Million-row list while scrolling 6 rows per frame (median) | 0.046 ms | 0.128 ms (18 new strings shaped per frame) |
| Glyph churn, 480 new Hangul syllables per frame in a 1024 atlas | 3.47 ms | 2.07 ms |
| Context memory (`bytes_reserved`) | 3.77 MiB | 4.30 MiB (shape cache 0.47 MiB, outline scratch 0.07 MiB) |
| HarfBuzz heap after the specimen page | — | 0.28 MiB |
| Atlas for the sample interface | 512x512 (256 KiB), 390 entries | 512x512, 410 entries |
| Steady-state allocations per frame | 0 | 0 (RayUI and HarfBuzz) |

Shaped-run cache behaviour on the sample interface: 171 lookups per frame, all hits; a scrolling list shapes only
the rows that come into view. A stream of new strings keeps working inside the fixed ring (tested with 24 000
distinct strings: no growth in `bytes_reserved`, fewer than 200 HarfBuzz allocations in total).

## Known limitations

- **Bidirectional text** is not laid out: right-to-left runs are shaped and drawn in logical order.
- **Kerning across a chunk boundary** is lost when a word runs past 512 bytes without a space.
- **Glyphs larger than 256 px** (`RUI_SPRITE_MAX`) are not drawn.
- **Line breaking** is a simple rule set, not UAX #14 (no hyphenation, no kinsoku shori for Japanese punctuation).
- **Emoji and colour fonts** are not drawn in colour (`HB_NO_COLOR`); monochrome outlines are used if the font has them.
- **Hinting** is not applied. Output matches browsers' unhinted grayscale rendering, not ClearType-style LCD text.
- **Accessibility**: the node tree carries roles, labels and states (`rui_get_semantics`). It is not yet exposed to
  screen readers. The plan is AccessKit's Windows adapter (UI Automation), fed from the semantics list, through the
  Rust wrapper or the 362 KB C DLL; the Linux AT-SPI adapter (about 2 MB) is deferred.
