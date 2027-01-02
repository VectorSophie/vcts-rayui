# Contributing to vcts-rayui

## Build and test

Requirements, Linux packages and build options are in the README's [Building](README.md#building) section: CMake
3.20+, a C11 and a C++11 compiler, raylib's X11 packages and `libdbus-1-dev`. raylib, HarfBuzz and the test fonts are
fetched at configure time and pinned by SHA-256. No Rust toolchain is pinned; CI uses stable.

On Linux, the commands CI runs (Ninja, warnings as errors):

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DRAYUI_WERROR=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build
xvfb-run -a -s "-screen 0 1920x1080x24" ctest --test-dir build --output-on-failure
```

The GPU, window and tray tests need a display (Xvfb) and D-Bus; CI installs `xvfb xauth dbus dbus-x11 python3-dbus
python3-gi` for them. The golden image changes only deliberately; [CLAUDE.md](CLAUDE.md) says how to regenerate it.

Static analysis, sanitizers, the Windows cross build (needs the C and C++ MinGW-w64 compilers; Ubuntu's `mingw-w64`
package has both) and the Rust bindings:

```bash
cppcheck --enable=warning,performance,portability --error-exitcode=1 --inline-suppr --std=c11 -q \
  -Iinclude -Isrc/core --suppress=missingIncludeSystem -D__linux__ src/core src/tray/tray_dbus.c src/raylib
clang-tidy -p build --quiet --warnings-as-errors='*' src/core/*.c src/raylib/*.c src/tray/tray_dbus.c

cmake -S . -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DRAYUI_SANITIZE=address,undefined -DRAYUI_WERROR=ON
cmake --build build-asan
ASAN_OPTIONS=detect_leaks=1 xvfb-run -a -s "-screen 0 1920x1080x24" ctest --test-dir build-asan --output-on-failure

cmake -S . -B build-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release -DRAYUI_WERROR=ON
cmake --build build-mingw

cd bindings/rust
cargo test
cargo clippy --all-targets -- -D warnings
cargo fmt --check
```

These were run at e928e63 on Ubuntu 24.04 with GCC 13.3, CMake 3.28, clang-tidy 18, cppcheck 2.13, MinGW-w64 GCC 13
and Rust 1.100.1. All pass except `cargo fmt --check`, which currently fails at e928e63 on one hunk in `Tray::poll`
(`bindings/rust/vcts-rayui/src/lib.rs`), so the `rust` job is red on `master`; pull request #2 applies the formatting.
The MSVC build (the `windows` job below) was not run here.

## Checks that must pass

The `ci` workflow (`.github/workflows/ci.yml`) runs on every push and pull request. Its jobs:

- `linux`: the build with warnings as errors, ctest under Xvfb, cppcheck and clang-tidy (the benchmarks in this job
  are informational).
- `sanitizers`: AddressSanitizer and UBSan build and ctest.
- `windows`: MSVC build and the headless suites (`core`, `text`, `compose`, `regress`) on `windows-2025`.
- `mingw-cross`: the MinGW cross build with warnings as errors.
- `rust`: `cargo test`, `cargo clippy -D warnings` and `cargo fmt --check` in `bindings/rust`.

The conventions the checks do not catch (zero allocations per frame, styles instead of constants, a test for every
defect) are in [CLAUDE.md](CLAUDE.md#conventions).

## Proposing a change

Work on a branch and open a pull request against `master`, describing what changed and how you tested it. The
maintainer reviews pull requests and merges them; there is no other reviewer.

Commits made with a coding agent end with an `Assisted-by: <tool>` trailer; do not add `Co-authored-by` lines for
tools.

Contributions are accepted under the repository's licence, MIT.
