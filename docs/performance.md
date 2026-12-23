# Performance

All numbers below were measured on the development machine on 2026-12-23: a cloud VM with a 4-vCPU Intel Xeon, Ubuntu
24.04 and GCC 13.3, using the Release build. The display was Xvfb 1920×1080, and GL was **Mesa llvmpipe 25.2.8**, a
software rasterizer. Window and GPU costs therefore describe software GL, which is the worst case. They are not
comparable to a desktop GPU, and **no number here was measured on Windows**. The memory figures are Linux RSS (VmRSS),
which is not comparable to a Windows working set.

The targets from the brief:

- effectively zero idle CPU;
- under 20 MB of additional UI memory;
- predictable startup and interaction latency.

They are engineering targets. The results below say how far each one is met, and under what conditions.

## Reproducing

```bash
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rel
./build-rel/bench/bench_core --frames 2000                 # headless: build + layout + emit
DISPLAY=:99 ./build-rel/bench/bench_window --cycles 50     # real window
DISPLAY=:99 scripts/soak.sh build-rel 240 200              # long run with input and 200 events/s
```

`bench_core` uses a counting allocator and reports the median, p99 and maximum frame time after 30 warm-up frames.
`bench_window` reads `/proc/self/status` and `getrusage`. `soak.sh` samples the status popup every 10 s while
xdotool drives the pointer, the wheel and clicks.

## Results

### Core: cost of building a frame (headless, no GPU)

| Scene | Median | p99 | Frames that changed | Allocations | Nodes | Quads |
|---|---|---|---|---|---|---|
| sample interface, no input | 0.028 ms | 0.049 ms | 0 / 2000 | 0 | 126 | 678 |
| sample interface, pointer sweep | 0.028 ms | 0.046 ms | 1996 / 2000 | 0 | 126 | 679 |
| sample interface, wheel scrolling | 0.029 ms | 0.052 ms | 2000 / 2000 | 0 | 131 | 658 |
| 40 wrapped paragraphs (Latin and Hangul) | 0.154 ms | 0.229 ms | 130 / 2000 | 0 | 43 | 2931 |
| 1,000,000-row list, scrolling | 0.036 ms | 0.077 ms | 2000 / 2000 | 0 | 88 | 1014 |
| 480 new Hangul glyphs per frame, 1024 px atlas | 3.53 ms | 6.21 ms | 499 / 500 | 1 (atlas growth) | 21 | 480 |

- **Allocations:** after warm-up a frame performs none. The single allocation in the last row is the atlas growing
  from 512 to 1024 px.
- **The million-row list** costs the same as a 40-row one, because only visible rows are built. For contrast, Clay
  lays out every declared element: 849 µs for 2000 rows on the same machine.
- **Glyph churn** is the worst case: every frame rasterizes 480 glyphs never seen before, at about 7 µs each. The
  atlas cleared 83 times in 500 frames and never grew past its 1024 px cap.

### Memory

| What | Value |
|---|---|
| Core context, default config (`rui_stats.bytes_reserved`) | 3.32 MiB |
| Process RSS increase for context + 4 fonts (memory-mapped) | 4.1 MB |
| Core peak under glyph churn | 4.32 MiB |
| Window + GL context + first frames (llvmpipe) | +104 MB |
| RSS after closing the window | 71.6 MB (+64 MB vs. before the window: the GL driver stays loaded) |
| 50 open/close cycles in one process | +1.1 MB from the first cycle |
| Soak, 240 s, 200 events/s, ~42,000 events into a 20,000-entry ring, random input | RSS flat at 113,080 KB from t = 20 s to t = 210 s |

The library's own memory is the core context plus touched font pages: about 4 MB. Nearly all of the window's
100+ MB belongs to llvmpipe. A bare raylib window measured in a separate spike, 3 frames of `DrawText`, sat at
108.8 MB on the same driver. vcts-rayui's window at the same point, fonts and context included, sat at 111.8 MB.
So on this driver the UI adds about 3 MB over raylib itself. GPU drivers have different baselines, which still need
measuring on real hardware.

### CPU and latency

| What | Value |
|---|---|
| Idle window (no input, no animation) | 0 CPU ticks in 10 s (0 ticks in the 5 s after an input burst): the loop sleeps in `glfwWaitEvents` |
| Build an unchanged frame and skip the draw | 0.04-0.1 ms of CPU |
| Changed frame, 900×600, llvmpipe | build 0.05-0.1 ms; draw + present 1.3-2.2 ms (software rasterization) |
| Empty frame on llvmpipe (clear + present) | 0.65 ms |
| Startup: process start to first visible frame | 57-67 ms over 6 runs; window and GL context creation is 45-55 ms of it, first frame 10-11 ms |
| Open/close of the window | 60-70 ms per cycle including a few frames |
| Soak CPU, 200 events/s + pointer input | 14.5 ticks/s (0.145 of one core, most of it llvmpipe) |
| Tray at idle (Linux, private session bus) | 0.032 ms CPU in 10 s; +596 KB RSS for libdbus and the tray thread |

## Optimisation log

Each change was kept or rejected on a measurement.

1. **Skip unchanged frames** (design, from vcts-ttylib). Hash the quad list and present only when it changes. During
   pointer moves that do not change what is drawn, a frame costs about 0.04 ms instead of a full draw (1.4 ms on
   llvmpipe).
2. **One atlas, CPU clipping, no scissor.** raylib flushes its batch on every scissor change and splits it on every
   texture change. A typical frame here is one draw call.
3. **Virtualized lists.** Cost is proportional to visible rows: a million rows costs 0.036 ms per frame.
4. **Memory-mapped fonts.** The 1.5 MB Pretendard and a 20 MB Noto CJK collection cost only the pages that are read,
   not their file size.
5. **Heap trim after closing the window** (glibc). The GL driver frees tens of megabytes on teardown that glibc keeps.
   After 30 open/close cycles RSS was 115 MB with 13 MB of growth; with `malloc_trim(0)` it was 71-75 MB with 0.6 MB
   of growth. valgrind attributes only 448 bytes (definitely lost over 4 cycles) to unsymbolized Mesa code, and
   nothing to vcts-rayui.
6. **Single-channel atlas.** It halves atlas memory on CPU and GPU (512 KiB → 256 KiB each at the default size), and
   the default cap moved from 2048 to 1024, so the worst case went from 16 MiB to 2 MiB. The first implementation
   used a custom fragment shader. That added 34 ms to the first frame (shader compile on llvmpipe), so it was
   replaced with a GL 3.3 texture swizzle. First frame back at 10-11 ms.
7. **Frame pacing to the monitor refresh rate.** A worker posting 200 wakeups a second had caused 200 redraws a
   second. Soak CPU fell from about 38 to 14.5 ticks/s, a 2.6× reduction, with memory unchanged. Added latency is at
   most one frame.
8. **Input eviction by priority and trickling.** This is a correctness fix found by a stress test: a flood of
   10,000 events between two frames lost every click. Clicks and keys are now kept, events carry their pointer
   position, and one click is handled per frame.

### Considered and rejected

- **Partial redraw (damage rectangles with a persistent FBO).** On llvmpipe the empty frame (clear + present) costs
  0.65 ms of the full frame's 1.36 ms, so at most about 0.7 ms per frame could be saved, and only on software GL. The
  FBO blit would cost roughly what the clear costs. On a GPU the full redraw of about 700 quads is already a fraction
  of a millisecond. Not worth the complexity in Phase I.
- **A custom shader for the atlas.** See item 6: the swizzle gives the same memory saving without the startup cost.
- **A text-measurement cache (as in Clay).** Measurement is a hash lookup per codepoint, and 40 wrapped paragraphs
  take 0.15 ms per frame with every paragraph measured three times. Not a bottleneck yet.
- **Smaller node records.** At 240 bytes a node is larger than it needs to be (the text-field fields could move to a
  side table), but 4096 nodes are under 1 MiB and the sample interface uses 130. Saving about 0.4 MiB was not worth
  the added indirection.

## Correctness tooling run on this code

| Tool | Result |
|---|---|
| AddressSanitizer + UBSan + LeakSanitizer (core tests, tray test, GPU test, gallery and popup screenshots) | clean |
| valgrind memcheck (core tests) | 0 errors, 0 leaks |
| valgrind memcheck (window open/close ×4) | 448 B lost inside the Mesa driver, nothing in vcts-rayui |
| cppcheck 2.13 (warning, performance, portability) | clean after fixes |
| clang-tidy 18 (clang-analyzer, bugprone; see .clang-tidy) | clean after fixes; one documented false positive |
| `-Wall -Wextra -Wshadow -Wpedantic -Wstrict-prototypes -Wmissing-prototypes -Werror` | clean on GCC 13 (Linux) and MinGW-w64 GCC (Windows cross build) |
| Independent code review (two reviewers: core; backend and tray) | 17 confirmed defects, all fixed; the core ones are reproduced in `tests/test_regress.c` |

Findings fixed along the way:
- an aliasing read in the frame hash;
- a compound literal in a ternary, which cppcheck could not parse;
- a leak on an example's error path;
- clicks dropped under input floods.
