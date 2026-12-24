# CLAUDE.md

Guidance for working on vcts-rayui.

## Build and test

```bash
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-rel
Xvfb :99 -screen 0 1920x1080x24 &          # GPU and window tests need a display
DISPLAY=:99 ctest --test-dir build-rel --output-on-failure
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DRAYUI_SANITIZE=address,undefined   # sanitizers
cmake -S . -B build-mingw -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DRAYUI_WERROR=ON  # Windows cross build
cd bindings/rust && cargo test && cargo clippy --all-targets -- -D warnings && cargo fmt --check
```

Offline: `-DFETCHCONTENT_SOURCE_DIR_RAYLIB=... -DFETCHCONTENT_SOURCE_DIR_HARFBUZZ=...` (CMake) or `RAYUI_RAYLIB_DIR`,
`RAYUI_HARFBUZZ_DIR` (Cargo). The golden image changes only deliberately: `UPDATE_GOLDEN=1 ./build-rel/tests/test_core`.

## Layout

- `include/`: public headers (the API reference). `src/core/`: renderer-independent core (no raylib). `src/raylib/`:
  window backend. `src/tray/`: tray backends. `bindings/rust/`: `vcts-rayui-sys` (bindgen, regenerate with
  `regen.sh`) and the safe `vcts-rayui` wrapper.
- `tests/swr.c` is a software reference renderer; `test_gpu` compares the GPU against it.
- `docs/`: product documentation; `docs/research.md` holds historical records and measurements.

## Conventions

- C11, `-Wall -Wextra -Wshadow -Wpedantic -Wstrict-prototypes -Wmissing-prototypes` clean on GCC, Clang, MSVC and
  MinGW; cppcheck and clang-tidy (`.clang-tidy`) clean.
- Zero allocations per frame after warm-up; every buffer bounded and counted in `rui_stats`. Overflows drop and
  count, never abort.
- Widgets read colours and geometry from `rui_style`, never constants; new visual parameters go into styles.
- Every defect found gets a test (`tests/test_regress.c`, or the suite it belongs to).
- Windows claims stay "built" until run on a desktop (`tests/windows/validate.ps1`).
