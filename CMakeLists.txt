cmake_minimum_required(VERSION 3.20)
project(vcts_rayui VERSION 0.1.0 LANGUAGES C)
include(FetchContent)

option(RAYUI_BACKEND_RAYLIB "Build the raylib window/render backend" ON)
option(RAYUI_TRAY "Build the native tray module (Win32, or Linux StatusNotifierItem over libdbus)" ON)
option(RAYUI_EXAMPLES "Build the examples" ON)
option(RAYUI_TESTS "Build tests and benchmarks" ON)
option(RAYUI_FETCH_FONTS "Download the pinned OFL fonts used by tests and examples" ON)
option(RAYUI_WERROR "Treat warnings as errors" OFF)
set(RAYUI_SANITIZE "" CACHE STRING "Sanitizers for our code, e.g. address,undefined")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Pinned upstream sources, fetched at configure time, never vendored. raylib (zlib licence) also provides the
# stb_truetype copy the core compiles privately.
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
set(CUSTOMIZE_BUILD ON CACHE BOOL "" FORCE)
set(USE_AUDIO OFF CACHE BOOL "" FORCE)                 # a UI library has no use for raudio
set(SUPPORT_MODULE_RMODELS OFF CACHE BOOL "" FORCE)
set(SUPPORT_MODULE_RAUDIO OFF CACHE BOOL "" FORCE)
# raylib's built-in F12 screenshot and Ctrl+F12 GIF recording would write files from any application; automation
# events record input. None belongs in a UI library.
set(SUPPORT_SCREEN_CAPTURE OFF CACHE BOOL "" FORCE)
set(SUPPORT_GIF_RECORDING OFF CACHE BOOL "" FORCE)
set(SUPPORT_AUTOMATION_EVENTS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(raylib GIT_REPOSITORY https://github.com/raysan5/raylib.git GIT_TAG 5.5 GIT_SHALLOW TRUE)
if(RAYUI_BACKEND_RAYLIB)
  FetchContent_MakeAvailable(raylib)
else()
  FetchContent_GetProperties(raylib)
  if(NOT raylib_POPULATED)
    FetchContent_Populate(raylib)
  endif()
endif()
set(RAYUI_STB_DIR ${raylib_SOURCE_DIR}/src/external)

function(rayui_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /utf-8 /wd4244 /wd4305 /wd4267)
    target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(RAYUI_WERROR)
      target_compile_options(${target} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wshadow -Wpedantic -Wstrict-prototypes
                           -Wmissing-prototypes -Wno-missing-field-initializers)
    if(RAYUI_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
  if(RAYUI_SANITIZE)
    target_compile_options(${target} PRIVATE -fsanitize=${RAYUI_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_link_options(${target} PRIVATE -fsanitize=${RAYUI_SANITIZE})
  endif()
endfunction()

# ---- core: renderer-independent, no I/O except optional font file reads -------------------------------------------
add_library(vcts_rayui_core STATIC
  src/core/core.c src/core/text.c src/core/atlas.c src/core/raster.c src/core/icons.c src/core/layout.c
  src/core/emit.c src/core/theme.c src/core/widgets.c src/core/input_widget.c src/core/svg.c src/core/style.c src/core/widgets2.c)
target_include_directories(vcts_rayui_core PUBLIC include PRIVATE src/core)
target_include_directories(vcts_rayui_core SYSTEM PRIVATE ${RAYUI_STB_DIR}) # fetched code: no diagnostics
if(NOT MSVC)
  target_link_libraries(vcts_rayui_core PUBLIC m)
endif()
rayui_warnings(vcts_rayui_core)
add_library(vcts::rayui_core ALIAS vcts_rayui_core)

# ---- raylib backend: window lifecycle, event-driven loop, input, drawing ------------------------------------------
if(RAYUI_BACKEND_RAYLIB)
  add_library(vcts_rayui_raylib STATIC src/raylib/backend.c src/raylib/window.c src/raylib/native.c)
  target_include_directories(vcts_rayui_raylib PUBLIC include)
  target_include_directories(vcts_rayui_raylib SYSTEM PRIVATE ${raylib_SOURCE_DIR}/src ${raylib_SOURCE_DIR}/src/external/glfw/include)
  target_link_libraries(vcts_rayui_raylib PUBLIC vcts_rayui_core raylib)
  if(WIN32)
    target_link_libraries(vcts_rayui_raylib PUBLIC imm32)
  elseif(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)  # GLFW loads libX11 at run time; the pointer query links it directly
    target_link_libraries(vcts_rayui_raylib PRIVATE X11::X11)
  endif()
  rayui_warnings(vcts_rayui_raylib)
  add_library(vcts::rayui_raylib ALIAS vcts_rayui_raylib)
endif()

# ---- tray: separate from rendering, never loads GL ---------------------------------------------------------------
if(RAYUI_TRAY)
  if(WIN32)
    add_library(vcts_rayui_tray STATIC src/tray/tray_win32.c)
    target_link_libraries(vcts_rayui_tray PUBLIC shell32 user32 gdi32)
  elseif(APPLE)
    add_library(vcts_rayui_tray STATIC src/tray/tray_none.c)
  else()
    find_package(PkgConfig)
    if(PkgConfig_FOUND)
      pkg_check_modules(DBUS IMPORTED_TARGET dbus-1)
    endif()
    if(DBUS_FOUND)
      add_library(vcts_rayui_tray STATIC src/tray/tray_dbus.c)
      target_link_libraries(vcts_rayui_tray PUBLIC PkgConfig::DBUS)
    else()
      message(STATUS "vcts-rayui: libdbus-1 not found, tray module builds as a stub")
      add_library(vcts_rayui_tray STATIC src/tray/tray_none.c)
    endif()
  endif()
  target_include_directories(vcts_rayui_tray PUBLIC include)
  rayui_warnings(vcts_rayui_tray)
  add_library(vcts::rayui_tray ALIAS vcts_rayui_tray)
endif()

# ---- fonts for tests and examples (SIL OFL 1.1, downloaded unmodified with their licences) ------------------------
set(RAYUI_FONT_DIR ${CMAKE_BINARY_DIR}/fonts)
if(RAYUI_FETCH_FONTS)
  set(_mona https://raw.githubusercontent.com/github/mona-sans/v2.0.27)
  set(_martian https://raw.githubusercontent.com/evilmartians/mono/v1.1.0)
  set(_pretendard https://raw.githubusercontent.com/orioncactus/pretendard/v1.3.9)
  file(DOWNLOAD ${_mona}/fonts/static/ttf/MonaSans-Regular.ttf ${RAYUI_FONT_DIR}/MonaSans-Regular.ttf
       EXPECTED_HASH SHA256=ae4eb31f8cd332260a698b6a4391d5fff079e818c152d31d686ac0e1533cc0fa)
  file(DOWNLOAD ${_mona}/fonts/static/ttf/MonaSans-Medium.ttf ${RAYUI_FONT_DIR}/MonaSans-Medium.ttf
       EXPECTED_HASH SHA256=e5c608f35644eecba539cc37fdaa6cbe04a28ad780f0cfa85637779bdc7ef414)
  file(DOWNLOAD ${_mona}/fonts/static/ttf/MonaSans-SemiBold.ttf ${RAYUI_FONT_DIR}/MonaSans-SemiBold.ttf
       EXPECTED_HASH SHA256=67636cd715fc8637df3d0f215f478af37924fa3f2c9ee0d3ed8f3147211811f2)
  file(DOWNLOAD ${_mona}/LICENSE ${RAYUI_FONT_DIR}/MonaSans-LICENSE.txt
       EXPECTED_HASH SHA256=5a7816a9496347d78b9f9e6a702f07dcec3594b35a3d57f891854ba1d5cd7378)
  file(DOWNLOAD ${_martian}/fonts/ttf/MartianMono-Regular.ttf ${RAYUI_FONT_DIR}/MartianMono-Regular.ttf
       EXPECTED_HASH SHA256=f3c7b249cb661e92bcd2a7cd15147855a1227904690829865e5213110e3b139a)
  file(DOWNLOAD ${_martian}/OFL.txt ${RAYUI_FONT_DIR}/MartianMono-OFL.txt
       EXPECTED_HASH SHA256=ddafd2c3f37ef1d83ef284ca63e159befd3820850c5e9eded14ca52eee92c256)
  file(DOWNLOAD ${_pretendard}/packages/pretendard/dist/public/static/Pretendard-Regular.otf ${RAYUI_FONT_DIR}/Pretendard-Regular.otf
       EXPECTED_HASH SHA256=3ffbacde6ab8411f1d2db54bb9b1f0b3ee2a738932033722cf0388c06aed1c93)
  file(DOWNLOAD ${_pretendard}/LICENSE ${RAYUI_FONT_DIR}/Pretendard-LICENSE.txt
       EXPECTED_HASH SHA256=d31ddd9f2bed32fd7e302a205cf2380ba0de6529152d239ef99cfb6f261bfc04)
endif()

if(RAYUI_TESTS)
  enable_testing()
  add_subdirectory(tests)
  add_subdirectory(bench)
endif()
if(RAYUI_EXAMPLES AND RAYUI_BACKEND_RAYLIB)
  add_subdirectory(examples)
endif()
