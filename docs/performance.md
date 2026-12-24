# Performance

Measured on 2026-12-24 on a cloud VM: 4-vCPU Intel Xeon, Linux, GCC 13, Release build. The display was Xvfb
1920×1080 and GL was **Mesa llvmpipe**, a software rasterizer, so drawing costs describe software GL, the worst case.
Memory figures are Linux RSS and private (anonymous) memory. **No number here was measured on Windows or on a GPU**;
`tests/windows/validate.ps1` collects the same figures on a Windows desktop.

## Reproducing

```bash
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rel
./build-rel/bench/bench_core --frames 1000                       # headless: build, layout, shaping, emit
DISPLAY=:99 ./build-rel/bench/bench_window --idle-seconds 10 --cycles 20
DISPLAY=:99 RAYUI_BUILD=build-rel python3 bench/measure_linux.py # footprint and CPU against bare raylib
```

`bench_core` uses a counting allocator and reports the median, p99 and maximum frame time after 30 warm-up frames,
plus shaped-text cache misses and hits per frame. `bench_window` reads `/proc/self/status` and `getrusage`.
`measure_linux.py` samples each program from outside under the same conditions.

## Building frames (headless)

| Scene | Median | p99 | Allocations | Notes |
|---|---|---|---|---|
| Sample interface, idle (126 nodes, 669 quads) | 0.039 ms | 0.060 ms | 0 | 171 shaped-text lookups per frame, all hits |
| Sample interface, pointer sweep | 0.039 ms | 0.059 ms | 0 | |
| Sample interface, scrolling | 0.041 ms | 0.064 ms | 0 | 1.6 new strings shaped per frame |
| 40 wrapped paragraphs | 0.243 ms | 0.281 ms | 0 | |
| 1,000,000-row list, scrolling 6 rows per frame | 0.136 ms | 0.212 ms | 0 | 18 new strings shaped per frame |
| 480 new Hangul syllables per frame, 1024 atlas | 2.138 ms | 3.603 ms | 1 | Forces an atlas reset every frame |

The A3V desktop app builds its Activity page in 0.19 ms and a 1500-event session page (paginated) in 0.9 ms.

## Window

| Measurement | Result |
|---|---|
| Startup to the first visible frame | 50 ms: 39 ms creating the window and GL context, 10 ms to the first frame |
| Idle, 10 s with a 1 Hz timer | 5.2 ms of CPU; 9 frames built, 1 drawn |
| A changing frame | 0.08 ms build, 1.4 ms draw and present (llvmpipe) |
| An unchanged frame | 0.054 ms of CPU, not drawn |
| 20 open/close cycles in one process | +0.7 MB resident; 138 ms per cycle |
| Context reserve with four variable fonts | 4.37 MiB, plus 0.16 MiB HarfBuzz heap |

## Against a bare raylib window

`bench/bare_raylib.c` draws one line of text, either in the usual 60 fps loop or with raylib's event waiting. Each
program ran for 3 s, then idled for 20 s, then had the pointer swept across it for 10 s at 60 moves per second.

| Program | Resident | Private | Idle CPU | CPU during the sweep |
|---|---|---|---|---|
| bare raylib, 60 fps loop | 107.8 MiB | 39.0 MiB | 21.7% | 25.3% |
| bare raylib, event waiting | 107.3 MiB | 38.5 MiB | 0.0% | 18.1% |
| RayUI `hello` | 106.5 MiB | 40.1 MiB | 0.0% | 0.2% (nothing changes) |
| RayUI `gallery` | 110.8 MiB | 41.7 MiB | 0.0% | 21.1% |
| A3V desktop, Activity page | 120.5 MiB | 44.9 MiB | 0.05% | 67.0% |

Most of the resident memory is Mesa's software rasterizer. During the sweep, RayUI redraws only when a hover changes
what is drawn; a drawn frame costs about 0.2 ms to build and about 4 ms for llvmpipe to fill and present 1280×820
pixels on four threads, the same per-frame cost as the bare 60 fps loop. On a GPU that part is a fraction of a
millisecond.

## Text

Before and after the move from stb_truetype to HarfBuzz, with the corresponding fonts (static Mona Sans 2.027 before,
the variable 2.000 files after):

| | stb_truetype | HarfBuzz |
|---|---|---|
| Code, minimal program (stripped, `--gc-sections`) | 178 KB | 770 KB |
| First frame of the sample interface | 0.52 ms | 1.05 ms |
| Idle frame | 0.032 ms | 0.039 ms |
| Context reserve | 3.77 MiB | 4.30 MiB |

[typography.md](typography.md#measurements) has the full comparison.

## Correctness tooling run on this code

| Tool | Result |
|---|---|
| AddressSanitizer + UBSan + LeakSanitizer (core, text, composition, regression, tray and GPU tests) | clean |
| valgrind memcheck (core tests; the Rust wrapper's tests) | 0 errors, 0 definite leaks |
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
