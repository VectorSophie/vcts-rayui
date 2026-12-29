//! Builds the C library with CMake (raylib 5.5 is fetched, pinned, at configure time) and links it statically.
use std::env;
use std::path::PathBuf;

fn main() {
    let root = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap()).join("../../..");
    let window = env::var_os("CARGO_FEATURE_WINDOW").is_some();
    let tray = env::var_os("CARGO_FEATURE_TRAY").is_some();
    let target = env::var("CARGO_CFG_TARGET_OS").unwrap();
    let onoff = |b: bool| if b { "ON" } else { "OFF" };
    // MSVC: build the C code against the same C runtime as the Rust code (+crt-static means /MT), also inside the
    // fetched raylib and HarfBuzz projects (CMP0091), or the final link mixes MSVCRT and LIBCMT and fails.
    let msvc = env::var("CARGO_CFG_TARGET_ENV").as_deref() == Ok("msvc");
    let crt_static =
        env::var("CARGO_CFG_TARGET_FEATURE").is_ok_and(|f| f.split(',').any(|f| f == "crt-static"));
    let runtime = if crt_static {
        "MultiThreaded"
    } else {
        "MultiThreadedDLL"
    };

    let mut cfg = cmake::Config::new(&root);
    cfg.define("RAYUI_BACKEND_RAYLIB", onoff(window))
        .define("RAYUI_TRAY", onoff(tray))
        .define("RAYUI_EXAMPLES", "OFF")
        .define("RAYUI_TESTS", "OFF")
        .define("RAYUI_FETCH_FONTS", "OFF")
        .profile("Release");
    if msvc {
        cfg.define("CMAKE_POLICY_DEFAULT_CMP0091", "NEW")
            .define("CMAKE_MSVC_RUNTIME_LIBRARY", runtime);
    }
    // offline builds: point the pinned dependencies at local checkouts of the same tags
    for (var, def) in [
        ("RAYUI_HARFBUZZ_DIR", "FETCHCONTENT_SOURCE_DIR_HARFBUZZ"),
        ("RAYUI_RAYLIB_DIR", "FETCHCONTENT_SOURCE_DIR_RAYLIB"),
    ] {
        println!("cargo:rerun-if-env-changed={var}");
        if let Some(dir) = env::var_os(var) {
            cfg.define(def, dir);
        }
    }
    // build the libraries without an install step (the C project has no install rules)
    cfg.build_target(if window {
        "vcts_rayui_raylib"
    } else {
        "vcts_rayui_core"
    });
    let out = cfg.build();
    if tray {
        let mut t = cmake::Config::new(&root);
        if msvc {
            t.define("CMAKE_POLICY_DEFAULT_CMP0091", "NEW")
                .define("CMAKE_MSVC_RUNTIME_LIBRARY", runtime);
        }
        t.define("RAYUI_BACKEND_RAYLIB", onoff(window))
            .define("RAYUI_TRAY", "ON")
            .define("RAYUI_EXAMPLES", "OFF")
            .define("RAYUI_TESTS", "OFF")
            .define("RAYUI_FETCH_FONTS", "OFF")
            .profile("Release")
            .build_target("vcts_rayui_tray")
            .build();
    }
    let build = out.join("build");
    for dir in [
        build.clone(),
        build.join("Release"),
        build.join("_deps/raylib-build/raylib"),
        build.join("_deps/raylib-build/raylib/Release"),
    ] {
        println!("cargo:rustc-link-search=native={}", dir.display());
    }
    if window {
        println!("cargo:rustc-link-lib=static=vcts_rayui_raylib");
    }
    if tray {
        println!("cargo:rustc-link-lib=static=vcts_rayui_tray");
    }
    println!("cargo:rustc-link-lib=static=vcts_rayui_core");
    if window {
        println!("cargo:rustc-link-lib=static=raylib");
    }
    match target.as_str() {
        "windows" => {
            for l in ["opengl32", "gdi32", "winmm", "user32", "shell32", "imm32"] {
                println!("cargo:rustc-link-lib={l}");
            }
        }
        "linux" => {
            if window {
                for l in ["GL", "X11", "dl", "pthread", "rt"] {
                    println!("cargo:rustc-link-lib={l}");
                }
            }
            if tray {
                println!("cargo:rustc-link-lib=dbus-1");
            }
            println!("cargo:rustc-link-lib=pthread"); // HarfBuzz mutexes
            println!("cargo:rustc-link-lib=m");
        }
        "macos" if window => {
            for f in ["OpenGL", "Cocoa", "IOKit", "CoreVideo", "CoreFoundation"] {
                println!("cargo:rustc-link-lib=framework={f}");
            }
        }
        _ => {}
    }
    println!("cargo:rerun-if-changed={}", root.join("src").display());
    println!("cargo:rerun-if-changed={}", root.join("include").display());
    println!(
        "cargo:rerun-if-changed={}",
        root.join("CMakeLists.txt").display()
    );
}
