cmake_minimum_required(VERSION 3.20)
project(vcts_rayui VERSION 0.1.0 LANGUAGES C CXX)
include(FetchContent)
if(POLICY CMP0135) # extracted archives get the extraction time, so a changed pin rebuilds
  cmake_policy(SET CMP0135 NEW)
endif()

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
# GLFW the backend builds against.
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
# raylib 5.5 (tag 5.5 = commit c1ab645c), pinned by the SHA-256 of the source archive: a tag can be moved, the hash
# cannot, and an archive avoids git's path-length limit on Windows. raylib publishes no source tarball, so this is
# GitHub's archive of the commit.
FetchContent_Declare(raylib
  URL https://github.com/raysan5/raylib/archive/c1ab645ca298a2801097931d1079b10ff7eb9df8.tar.gz
  URL_HASH SHA256=be3443c3fb97f7cbd18ae3f0ea2a73e6c1486128df33b639dce7e44070fc285d)
if(RAYUI_BACKEND_RAYLIB)
  FetchContent_MakeAvailable(raylib)
else()
  FetchContent_GetProperties(raylib)
  if(NOT raylib_POPULATED)
    FetchContent_Populate(raylib)
  endif()
endif()
set(RAYUI_STB_DIR ${raylib_SOURCE_DIR}/src/external) # stb_image(_write) for the tests' PNG files

# HarfBuzz (Old MIT licence): shaping, variable-font instances and glyph outlines. Compiled as its single-file
# amalgamation with a lean configuration (src/core/rui-hb-config.h); its heap goes through counting hooks. Set
# FETCHCONTENT_SOURCE_DIR_HARFBUZZ to use a local checkout of the same release. Pinned by the SHA-256 of the
# release tarball HarfBuzz publishes (tag 15.2.0 = commit ed51d202). A git clone of it failed on Windows when the
# build folder was deep (cargo's target folder): its test files' names exceed the 260-character path limit.
FetchContent_Declare(harfbuzz
  URL https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz
  URL_HASH SHA256=e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb)
FetchContent_GetProperties(harfbuzz)
if(NOT harfbuzz_POPULATED)
  FetchContent_Populate(harfbuzz)
endif()
add_library(rayui_harfbuzz OBJECT ${harfbuzz_SOURCE_DIR}/src/harfbuzz.cc src/core/hbmem.c)
target_include_directories(rayui_harfbuzz PRIVATE src/core)
target_compile_definitions(rayui_harfbuzz PRIVATE HB_CONFIG_OVERRIDE_H="rui-hb-config.h")
if(NOT WIN32) # pthread mutexes rather than std::mutex, so nothing links libstdc++
  target_compile_definitions(rayui_harfbuzz PRIVATE HAVE_PTHREAD=1)
  find_package(Threads REQUIRED)
  target_link_libraries(rayui_harfbuzz PUBLIC Threads::Threads)
endif()
set_target_properties(rayui_harfbuzz PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
                      POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)
if(MSVC)
  target_compile_options(rayui_harfbuzz PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR- /EHs-c- /utf-8 /bigobj> /W0)
else()
  target_compile_options(rayui_harfbuzz PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-threadsafe-statics>
                         -w -ffunction-sections -fdata-sections $<$<CONFIG:Release,MinSizeRel>:-Os>)
endif()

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
  src/core/emit.c src/core/theme.c src/core/widgets.c src/core/input_widget.c src/core/svg.c src/core/style.c src/core/widgets2.c
  $<TARGET_OBJECTS:rayui_harfbuzz>)
target_include_directories(vcts_rayui_core PUBLIC include PRIVATE src/core)
target_include_directories(vcts_rayui_core SYSTEM PRIVATE ${harfbuzz_SOURCE_DIR}/src) # fetched code: no diagnostics
set_target_properties(vcts_rayui_core PROPERTIES LINKER_LANGUAGE C)
if(MINGW) # HarfBuzz uses libgcc helpers (__popcountdi2): link them in rather than ship libgcc_s_seh-1.dll
  target_link_options(vcts_rayui_core INTERFACE -static-libgcc)
endif()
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
  # The A3V dashboard's families as upstream variable TTFs (version 2.000, the revision the dashboard's WOFF2 subsets
  # were made from), unmodified, so no Reserved Font Name issue arises. Weights and widths are axis instances.
  set(_mona https://raw.githubusercontent.com/github/mona-sans/0d07d5a501a2d8d4ea456fab73aad6b9fda2060a)
  set(_gf https://raw.githubusercontent.com/google/fonts/ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9/ofl)
  set(_martian https://raw.githubusercontent.com/evilmartians/mono/v1.1.0)
  set(_pretendard https://raw.githubusercontent.com/orioncactus/pretendard/v1.3.9)
  function(rayui_font url name hash) # three tries: raw.githubusercontent.com turns CI runners away now and then
    set(f ${RAYUI_FONT_DIR}/${name})
    foreach(attempt 1 2 3 4)
      if(EXISTS ${f})
        file(SHA256 ${f} got)
        if(got STREQUAL hash)
          return()
        endif()
      endif()
      if(attempt EQUAL 4)
        break()
      elseif(attempt GREATER 1)
        execute_process(COMMAND ${CMAKE_COMMAND} -E sleep 5)
      endif()
      file(DOWNLOAD ${url} ${f} STATUS st)
    endforeach()
    message(FATAL_ERROR "${name}: download failed or its SHA-256 differs from the pin (${url})")
  endfunction()
  rayui_font(${_mona}/googlefonts/variable/MonaSans%5Bwdth,wght%5D.ttf MonaSans-Variable.ttf
             fd6e79634b5ae804a45aac7e2e3c2a325b41291fba59034f4732b0135b8475b3)
  rayui_font(${_mona}/googlefonts/variable/MonaSans-Italic%5Bwdth,wght%5D.ttf MonaSans-Italic-Variable.ttf
             31e7df54477a3cd46677356ada1d2806bcb4c0dbe3b32987783a74a139d8d064)
  rayui_font(${_mona}/OFL.txt MonaSans-OFL.txt 9261dcb61fb5e3c587d50d7a9fdae12bc7422d8822d7ac06b8f34550479575de)
  rayui_font(${_gf}/hubotsans/HubotSans%5Bwdth,wght%5D.ttf HubotSans-Variable.ttf
             229c7682f64b499668d2f47ac803bbde0b5a63225326c8659ea436748ab29965)
  rayui_font(${_gf}/hubotsans/OFL.txt HubotSans-OFL.txt 9593ae8ccefcbd9f3dea9e4da74b421ea04da7f597e8e64250f6419fc6032139)
  rayui_font(${_gf}/chakrapetch/ChakraPetch-SemiBold.ttf ChakraPetch-SemiBold.ttf
             45264de3204ddbd5fb3e14a2402acd5c630d16650ae5fc221d2c52da46a6734b)
  rayui_font(${_gf}/chakrapetch/OFL.txt ChakraPetch-OFL.txt 13831d02389d917d22fcfa6c79f98f8acbf61d230add0e73a4d4dc5f3bfb9e56)
  rayui_font(${_martian}/fonts/variable/MartianMono%5Bwdth,wght%5D.ttf MartianMono-Variable.ttf
             c3467843ec1c2574b05fbcfd7147c7bfbcf63ddca8fc2bcb9d117f1bfb1b22e7)
  rayui_font(${_martian}/OFL.txt MartianMono-OFL.txt ddafd2c3f37ef1d83ef284ca63e159befd3820850c5e9eded14ca52eee92c256)
  rayui_font(${_pretendard}/packages/pretendard/dist/public/static/Pretendard-Regular.otf Pretendard-Regular.otf
             3ffbacde6ab8411f1d2db54bb9b1f0b3ee2a738932033722cf0388c06aed1c93)
  rayui_font(${_pretendard}/LICENSE Pretendard-LICENSE.txt d31ddd9f2bed32fd7e302a205cf2380ba0de6529152d239ef99cfb6f261bfc04)
endif()

if(RAYUI_TESTS)
  enable_testing()
  add_subdirectory(tests)
  add_subdirectory(bench)
endif()
if(RAYUI_EXAMPLES AND RAYUI_BACKEND_RAYLIB)
  add_subdirectory(examples)
endif()
