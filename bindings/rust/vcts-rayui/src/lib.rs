//! Safe Rust wrapper over vcts-rayui, an immediate-mode UI core with a raylib window backend and a native tray.
//!
//! # Ownership, lifetimes and threads
//!
//! - [`Ui`] owns one C context (fonts, styles, retained widget state, caches). It is neither `Send` nor `Sync`: create
//!   it, build frames and run its window on one thread. Dropping it closes its window and frees everything.
//! - Frames are built inside [`Ui::run`] / [`Ui::step`] by a closure that receives a [`Frame`]. Containers take
//!   closures, so every `begin` has its `end`; strings are copied into a per-frame arena that lives until the frame
//!   has been drawn, so the C side never sees a dangling pointer.
//! - Custom painting ([`Frame::custom`]) runs after layout, once the build closure has returned, so paint closures
//!   own their data (`'static`).
//! - [`wake`] is the only call that may come from another thread: it makes the window build a frame.
//! - A panic inside a build closure is caught at the C boundary, the window is asked to close, and the panic resumes
//!   when [`Ui::run`] returns.
//! - The window backend keeps one window per process (raylib's limitation); [`Ui::open_window`] fails if one is open.
use core::ffi::{c_char, c_int, c_void};
use core::marker::PhantomData;
use core::ptr::NonNull;
use std::ffi::CString;
use std::panic::{catch_unwind, resume_unwind, AssertUnwindSafe};
pub use vcts_rayui_sys as sys;

pub use sys::rui_color as Color;
pub use sys::rui_colors as Colors;
pub use sys::rui_rect as Rect;
pub use sys::rui_size as Size;
pub use sys::rui_stats as Stats;
pub use sys::rui_style as Style;
pub use sys::rui_theme as Theme;

/// Colour from `0xRRGGBB`.
pub const fn rgb(hex: u32) -> Color {
    sys::rui_rgb(hex)
}
/// Colour from `0xRRGGBB` and alpha.
pub const fn rgba(hex: u32, a: u8) -> Color {
    Color {
        r: (hex >> 16) as u8,
        g: (hex >> 8) as u8,
        b: hex as u8,
        a,
    }
}
pub const TRANSPARENT: Color = Color {
    r: 0,
    g: 0,
    b: 0,
    a: 0,
};

pub const fn fit() -> Size {
    sys::rui_fit()
}
pub const fn fixed(v: f32) -> Size {
    sys::rui_fixed(v)
}
pub fn grow(w: f32) -> Size {
    sys::rui_grow(w)
}
pub const fn pct(p: f32) -> Size {
    sys::rui_pct(p)
}
/// A size with a lower and upper bound (0: none).
pub fn bounded(mut s: Size, min: f32, max: f32) -> Size {
    s.min = min;
    s.max = max;
    s
}

/// A font handle: one instance of a face, see [`Ui::font_file`] and [`Ui::font_variant`].
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, Default)]
pub struct Font(pub i32);
impl Font {
    /// The theme's font for the role.
    pub const DEFAULT: Font = Font(0);
}

/// An icon id: built-in ([`Icon::CHECK`] ...) or registered with [`Ui::icon_svg`].
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, Default)]
pub struct Icon(pub i32);
impl Icon {
    pub const NONE: Icon = Icon(sys::RUI_ICON_NONE as i32);
    pub const CHECK: Icon = Icon(sys::RUI_ICON_CHECK as i32);
    pub const CLOSE: Icon = Icon(sys::RUI_ICON_CLOSE as i32);
    pub const CHEVRON_RIGHT: Icon = Icon(sys::RUI_ICON_CHEVRON_RIGHT as i32);
    pub const CHEVRON_DOWN: Icon = Icon(sys::RUI_ICON_CHEVRON_DOWN as i32);
    pub const SEARCH: Icon = Icon(sys::RUI_ICON_SEARCH as i32);
    pub const SHIELD: Icon = Icon(sys::RUI_ICON_SHIELD as i32);
    pub const REFRESH: Icon = Icon(sys::RUI_ICON_REFRESH as i32);
    pub const ARROW_LEFT: Icon = Icon(sys::RUI_ICON_ARROW_LEFT as i32);
    pub const ARROW_RIGHT: Icon = Icon(sys::RUI_ICON_ARROW_RIGHT as i32);
    pub const FILE: Icon = Icon(sys::RUI_ICON_FILE as i32);
    pub const FOLDER: Icon = Icon(sys::RUI_ICON_FOLDER as i32);
}

/// Widget identity, hashed from strings or integers within the current id scope.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, Default)]
pub struct Id(pub u32);

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Role {
    Body,
    Strong,
    Mono,
    Display,
}
impl Role {
    fn raw(self) -> sys::rui_font_role {
        match self {
            Role::Body => sys::RUI_F_BODY,
            Role::Strong => sys::RUI_F_STRONG,
            Role::Mono => sys::RUI_F_MONO,
            Role::Display => sys::RUI_F_DISPLAY,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Align {
    Start,
    Center,
    End,
}
impl Align {
    fn raw(self) -> u8 {
        match self {
            Align::Start => sys::RUI_ALIGN_START as u8,
            Align::Center => sys::RUI_ALIGN_CENTER as u8,
            Align::End => sys::RUI_ALIGN_END as u8,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Overflow {
    Elide,
    Wrap,
    Clip,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Status {
    Ok,
    Info,
    Low,
    Warn,
    High,
    Crit,
    Idle,
}
impl Status {
    fn raw(self) -> sys::rui_status {
        match self {
            Status::Ok => sys::RUI_STATUS_OK,
            Status::Info => sys::RUI_STATUS_INFO,
            Status::Low => sys::RUI_STATUS_LOW,
            Status::Warn => sys::RUI_STATUS_WARN,
            Status::High => sys::RUI_STATUS_HIGH,
            Status::Crit => sys::RUI_STATUS_CRIT,
            Status::Idle => sys::RUI_STATUS_IDLE,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Shape {
    Dot,
    Ring,
    Square,
    Diamond,
    Triangle,
}

/// Style slots; see `rui_style_id` in `rayui.h`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum StyleId {
    Button = sys::RUI_STYLE_BUTTON,
    ButtonPrimary = sys::RUI_STYLE_BUTTON_PRIMARY,
    ButtonGhost = sys::RUI_STYLE_BUTTON_GHOST,
    ButtonDanger = sys::RUI_STYLE_BUTTON_DANGER,
    Input = sys::RUI_STYLE_INPUT,
    Toggle = sys::RUI_STYLE_TOGGLE,
    Checkbox = sys::RUI_STYLE_CHECKBOX,
    Segmented = sys::RUI_STYLE_SEGMENTED,
    Segment = sys::RUI_STYLE_SEGMENT,
    ListRow = sys::RUI_STYLE_LIST_ROW,
    TableHeader = sys::RUI_STYLE_TABLE_HEADER,
    TableRow = sys::RUI_STYLE_TABLE_ROW,
    Popup = sys::RUI_STYLE_POPUP,
    MenuItem = sys::RUI_STYLE_MENU_ITEM,
    Badge = sys::RUI_STYLE_BADGE,
    Progress = sys::RUI_STYLE_PROGRESS,
    Scrollbar = sys::RUI_STYLE_SCROLLBAR,
    Tooltip = sys::RUI_STYLE_TOOLTIP,
    Link = sys::RUI_STYLE_LINK,
    Details = sys::RUI_STYLE_DETAILS,
    Focus = sys::RUI_STYLE_FOCUS,
    Section = sys::RUI_STYLE_SECTION,
    Separator = sys::RUI_STYLE_SEPARATOR,
    Tab = sys::RUI_STYLE_TAB,
}

/// Colour tokens of a [`Theme`] (`theme.color[Token::Text as usize]`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum Token {
    Bg = sys::RUI_C_BG,
    Surface = sys::RUI_C_SURFACE,
    SurfaceAlt = sys::RUI_C_SURFACE_ALT,
    Border = sys::RUI_C_BORDER,
    BorderStrong = sys::RUI_C_BORDER_STRONG,
    Text = sys::RUI_C_TEXT,
    TextMuted = sys::RUI_C_TEXT_MUTED,
    TextFaint = sys::RUI_C_TEXT_FAINT,
    Accent = sys::RUI_C_ACCENT,
    Hover = sys::RUI_C_HOVER,
}

/// Variable-font axes.
pub mod axis {
    const fn tag(t: &[u8; 4]) -> u32 {
        ((t[0] as u32) << 24) | ((t[1] as u32) << 16) | ((t[2] as u32) << 8) | t[3] as u32
    }
    pub const WEIGHT: u32 = tag(b"wght");
    pub const WIDTH: u32 = tag(b"wdth");
    pub const SLANT: u32 = tag(b"slnt");
    pub const ITALIC: u32 = tag(b"ital");
    pub const OPTICAL_SIZE: u32 = tag(b"opsz");
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Error {
    /// The C context could not be allocated.
    OutOfMemory,
    /// A window is already open in this process.
    WindowOpen,
    /// The window or GL context could not be created.
    NoWindow,
}
impl core::fmt::Display for Error {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(match self {
            Error::OutOfMemory => "out of memory",
            Error::WindowOpen => "a window is already open",
            Error::NoWindow => "could not create a window",
        })
    }
}
impl std::error::Error for Error {}

/* ---- per-frame string and pointer arena: stable addresses until the frame is drawn ------------------------- */

const CHUNK: usize = 64 * 1024;

#[derive(Default)]
struct Arena {
    chunks: Vec<Vec<u8>>,
    cur: usize,
    ptrs: Vec<Vec<*const c_char>>,
    pcur: usize,
}

impl Arena {
    fn reset(&mut self) {
        for c in &mut self.chunks {
            c.clear();
        }
        for p in &mut self.ptrs {
            p.clear();
        }
        self.cur = 0;
        self.pcur = 0;
    }
    /// NUL-terminated copy of `s` (cut at an interior NUL), valid until the next reset.
    fn str(&mut self, s: &str) -> *const c_char {
        let s = s.split('\0').next().unwrap_or("");
        let need = s.len() + 1;
        loop {
            if self.cur == self.chunks.len() {
                self.chunks.push(Vec::with_capacity(need.max(CHUNK)));
            }
            let c = &mut self.chunks[self.cur];
            if c.capacity() - c.len() >= need {
                let at = c.len();
                c.extend_from_slice(s.as_bytes());
                c.push(0);
                // the chunk never reallocates: capacity was checked
                return unsafe { c.as_ptr().add(at) } as *const c_char;
            }
            if c.is_empty() {
                // a string larger than the chunk: replace it with one that fits
                *c = Vec::with_capacity(need);
                continue;
            }
            self.cur += 1;
        }
    }
    fn ptrs(&mut self, items: &[&str]) -> *const *const c_char {
        let n = items.len().max(1);
        let ptrs: Vec<*const c_char> = items.iter().map(|s| self.str(s)).collect();
        loop {
            if self.pcur == self.ptrs.len() {
                self.ptrs.push(Vec::with_capacity(n.max(256)));
            }
            let p = &mut self.ptrs[self.pcur];
            if p.capacity() - p.len() >= n {
                let at = p.len();
                p.extend_from_slice(&ptrs);
                if ptrs.is_empty() {
                    p.push(core::ptr::null());
                }
                return unsafe { p.as_ptr().add(at) };
            }
            if p.is_empty() {
                *p = Vec::with_capacity(n);
                continue;
            }
            self.pcur += 1;
        }
    }
}

type PaintFn = Box<dyn FnMut(&mut Painter<'_>, Rect)>;

/// One UI context. See the crate documentation for ownership and threading.
pub struct Ui {
    ctx: NonNull<sys::rui_ctx>,
    arena: Arena,
    #[allow(clippy::vec_box)]
    // boxed twice on purpose: C holds the inner address, which must not move
    paints: Vec<Box<PaintFn>>,
    keep: Vec<Box<dyn core::any::Any>>, /* per-frame data C reads after the call (table columns) */
    window: bool,
    _not_send: PhantomData<*mut ()>,
}

impl Drop for Ui {
    fn drop(&mut self) {
        unsafe {
            #[cfg(feature = "window")]
            if self.window {
                sys::rui_window_close(self.ctx.as_ptr());
                ui_thread::clear();
            }
            sys::rui_destroy(self.ctx.as_ptr());
        }
    }
}

/// Settings for a new context; zero fields take the C defaults.
#[derive(Clone, Copy, Default, Debug)]
pub struct Config {
    pub frame_arena_bytes: usize,
    pub max_nodes: u32,
    pub max_quads: u32,
    pub state_slots: u32,
    pub atlas_max: u32,
    pub shape_glyphs: u32,
}

impl Ui {
    pub fn new() -> Result<Ui, Error> {
        Ui::with_config(&Config::default())
    }

    pub fn with_config(c: &Config) -> Result<Ui, Error> {
        let mut cfg = unsafe { sys::rui_config_default() };
        if c.frame_arena_bytes > 0 {
            cfg.frame_arena_bytes = c.frame_arena_bytes;
        }
        if c.max_nodes > 0 {
            cfg.max_nodes = c.max_nodes;
        }
        if c.max_quads > 0 {
            cfg.max_quads = c.max_quads;
        }
        if c.state_slots > 0 {
            cfg.state_slots = c.state_slots;
        }
        if c.atlas_max > 0 {
            cfg.atlas_max = c.atlas_max;
        }
        if c.shape_glyphs > 0 {
            cfg.shape_glyphs = c.shape_glyphs;
        }
        let ctx = NonNull::new(unsafe { sys::rui_create(&cfg) }).ok_or(Error::OutOfMemory)?;
        Ok(Ui {
            ctx,
            arena: Arena::default(),
            paints: Vec::new(),
            keep: Vec::new(),
            window: false,
            _not_send: PhantomData,
        })
    }

    fn raw(&self) -> *mut sys::rui_ctx {
        self.ctx.as_ptr()
    }

    /* ---- fonts ---- */

    /// Memory-maps a TrueType/OpenType file. `None` if it is missing or not a font.
    pub fn font_file(&mut self, path: impl AsRef<std::path::Path>) -> Option<Font> {
        let c = CString::new(path.as_ref().to_string_lossy().as_bytes()).ok()?;
        let f = unsafe { sys::rui_font_add_file(self.raw(), c.as_ptr(), 0) };
        (f != 0).then_some(Font(f))
    }
    /// A font from bytes owned by the program for its whole run (e.g. `include_bytes!`).
    pub fn font_static(&mut self, data: &'static [u8]) -> Option<Font> {
        let f = unsafe {
            sys::rui_font_add_memory(
                self.raw(),
                data.as_ptr() as *const c_void,
                data.len(),
                0,
                false,
            )
        };
        (f != 0).then_some(Font(f))
    }
    /// A font from bytes the context copies.
    pub fn font_bytes(&mut self, data: &[u8]) -> Option<Font> {
        let f = unsafe {
            sys::rui_font_add_memory(
                self.raw(),
                data.as_ptr() as *const c_void,
                data.len(),
                0,
                true,
            )
        };
        (f != 0).then_some(Font(f))
    }
    /// An installed CJK-capable system font, if any.
    pub fn font_system_fallback(&mut self) -> Option<Font> {
        let f = unsafe { sys::rui_font_add_system_fallback(self.raw()) };
        (f != 0).then_some(Font(f))
    }
    /// Another instance of `base`: variable-font axes (`(axis::WEIGHT, 600.0)`) and OpenType features ("tnum").
    pub fn font_variant(
        &mut self,
        base: Font,
        axes: &[(u32, f32)],
        features: Option<&str>,
    ) -> Option<Font> {
        let ax: Vec<sys::rui_font_axis> = axes
            .iter()
            .map(|&(tag, value)| sys::rui_font_axis { tag, value })
            .collect();
        let feat = features.and_then(|s| CString::new(s).ok());
        let f = unsafe {
            sys::rui_font_variant(
                self.raw(),
                base.0,
                ax.as_ptr(),
                ax.len() as c_int,
                feat.as_ref().map_or(core::ptr::null(), |c| c.as_ptr()),
            )
        };
        (f != 0).then_some(Font(f))
    }
    pub fn font_set_fallback(&mut self, font: Font, fallback: Font) -> bool {
        unsafe { sys::rui_font_set_fallback(self.raw(), font.0, fallback.0) }
    }
    pub fn font_set_synthetic(&mut self, font: Font, bold: f32, slant: f32) -> bool {
        unsafe { sys::rui_font_set_synthetic(self.raw(), font.0, bold, slant) }
    }
    /// Replaces the face behind `font` and its variants; handles stay valid.
    pub fn font_replace_file(&mut self, font: Font, path: impl AsRef<std::path::Path>) -> bool {
        let Ok(c) = CString::new(path.as_ref().to_string_lossy().as_bytes()) else {
            return false;
        };
        unsafe { sys::rui_font_replace_file(self.raw(), font.0, c.as_ptr(), 0) }
    }

    /* ---- icons, theme, styles ---- */

    /// Registers an SVG icon (stroked paths on a viewBox); `None` if unusable or the store is full.
    pub fn icon_svg(&mut self, svg: &str, stroke_width: f32) -> Option<Icon> {
        let c = CString::new(svg).ok()?;
        let id = unsafe { sys::rui_icon_svg(self.raw(), c.as_ptr(), stroke_width) };
        (id >= 0).then_some(Icon(id))
    }
    pub fn theme(&self) -> Theme {
        unsafe { *sys::rui_get_theme(self.raw()) }
    }
    /// Sets the theme and re-derives every style from it.
    pub fn set_theme(&mut self, t: &Theme) {
        unsafe { sys::rui_set_theme(self.raw(), t) }
    }
    pub fn style(&self, id: StyleId) -> Style {
        unsafe { *sys::rui_get_style(self.raw(), id as sys::rui_style_id) }
    }
    pub fn set_style(&mut self, id: StyleId, s: &Style) {
        unsafe { sys::rui_set_style(self.raw(), id as sys::rui_style_id, s) }
    }
    pub fn stats(&self) -> Stats {
        unsafe { sys::rui_get_stats(self.raw()) }
    }
    /// Forces the next frame to be drawn even if it is identical.
    pub fn invalidate(&mut self) {
        unsafe { sys::rui_invalidate(self.raw()) }
    }

    /* ---- window ---- */

    #[cfg(feature = "window")]
    pub fn open_window(&mut self, desc: &WindowDesc) -> Result<(), Error> {
        if unsafe { sys::rui_window_is_open() } {
            return Err(Error::WindowOpen);
        }
        let title = CString::new(desc.title.as_str()).unwrap_or_default();
        let d = sys::rui_window_desc {
            title: title.as_ptr(),
            width: desc.width,
            height: desc.height,
            min_width: desc.min_width,
            min_height: desc.min_height,
            flags: desc.flags,
            anchor: desc.anchor,
        };
        if !unsafe { sys::rui_window_open(self.raw(), &d) } {
            return Err(Error::NoWindow);
        }
        self.window = true;
        ui_thread::set();
        Ok(())
    }
    #[cfg(feature = "window")]
    pub fn close_window(&mut self) {
        if self.window {
            unsafe { sys::rui_window_close(self.raw()) };
            self.window = false;
            ui_thread::clear();
        }
    }
    #[cfg(feature = "window")]
    pub fn window_open(&self) -> bool {
        self.window && unsafe { sys::rui_window_is_open() }
    }

    #[cfg(feature = "window")]
    /// Runs the window until it is closed, building frames only when something changed.
    pub fn run(&mut self, build: impl FnMut(&mut Frame<'_>)) {
        let mut b = build;
        self.drive(&mut b, |ctx, f, u| unsafe {
            sys::rui_window_run(ctx, f, u);
            true
        });
        // `rui_window_run` closes the window when its loop ends.
        if self.window {
            self.window = false;
            ui_thread::clear();
        }
    }
    #[cfg(feature = "window")]
    /// Waits for the next event or timer, builds and draws one frame if needed. False when the window closed.
    pub fn step(&mut self, build: impl FnMut(&mut Frame<'_>)) -> bool {
        let mut b = build;
        self.drive(&mut b, |ctx, f, u| unsafe {
            sys::rui_window_step(ctx, f, u)
        })
    }
    #[cfg(feature = "window")]
    /// Builds and draws one frame immediately and writes the back buffer to a PNG.
    pub fn screenshot(&mut self, path: &str, build: impl FnMut(&mut Frame<'_>)) -> bool {
        let Ok(p) = CString::new(path) else {
            return false;
        };
        let mut b = build;
        self.drive(&mut b, |ctx, f, u| unsafe {
            sys::rui_window_screenshot(ctx, f, u, p.as_ptr())
        })
    }

    #[cfg(feature = "window")]
    fn drive(
        &mut self,
        build: &mut dyn FnMut(&mut Frame<'_>),
        call: impl FnOnce(*mut sys::rui_ctx, sys::rui_build_fn, *mut c_void) -> bool,
    ) -> bool {
        struct Tramp<'a> {
            ui: *mut Ui,
            build: &'a mut dyn FnMut(&mut Frame<'_>),
            panic: Option<Box<dyn core::any::Any + Send>>,
        }
        unsafe extern "C" fn tramp(_ctx: *mut sys::rui_ctx, user: *mut c_void) {
            let t = &mut *(user as *mut Tramp<'_>);
            if t.panic.is_some() {
                return;
            }
            let ui = &mut *t.ui;
            // Dropping last frame's closures runs user code too: inside the catch,
            // so no panic unwinds into C.
            let r = catch_unwind(AssertUnwindSafe(|| {
                ui.arena.reset();
                ui.paints.clear();
                ui.keep.clear();
                let mut f = Frame { ui };
                (t.build)(&mut f);
            }));
            if let Err(p) = r {
                t.panic = Some(p);
                sys::rui_window_request_close();
            }
        }
        // Only the Ui that opened the window may drive it.
        if !self.window_open() {
            return false;
        }
        let ctx = self.raw();
        let mut t = Tramp {
            ui: self as *mut Ui,
            build,
            panic: None,
        };
        let ok = call(ctx, Some(tramp), &mut t as *mut Tramp<'_> as *mut c_void);
        if let Some(p) = t.panic.take() {
            resume_unwind(p);
        }
        ok
    }

    /// Builds one frame without a window (tests, offscreen rendering). Returns whether it differs from the last.
    pub fn frame(
        &mut self,
        width: f32,
        height: f32,
        scale: f32,
        time: f64,
        build: impl FnOnce(&mut Frame<'_>),
    ) -> bool {
        self.arena.reset();
        self.paints.clear();
        self.keep.clear();
        unsafe { sys::rui_begin_frame(self.raw(), width, height, scale, time) };
        {
            let mut f = Frame { ui: self };
            build(&mut f);
        }
        unsafe { sys::rui_end_frame(self.raw()).changed }
    }
    /// Pointer and key input for [`Ui::frame`] (the window backend feeds these itself).
    pub fn input_mouse(&mut self, x: f32, y: f32, button_down: Option<bool>) {
        unsafe {
            sys::rui_input_mouse_move(self.raw(), x, y);
            if let Some(d) = button_down {
                sys::rui_input_mouse_button(self.raw(), sys::RUI_MOUSE_LEFT as c_int, d);
            }
        }
    }
    /// Labels and roles of the last frame's widgets (accessibility, tests).
    pub fn semantics(&self) -> Vec<(String, Rect)> {
        let mut buf: Vec<sys::rui_node_info> = Vec::with_capacity(1024);
        let n = unsafe { sys::rui_get_semantics(self.raw(), buf.as_mut_ptr(), 1024) } as usize;
        unsafe { buf.set_len(n.min(1024)) };
        buf.iter()
            .map(|i| {
                let label = if i.label.is_null() {
                    String::new()
                } else {
                    unsafe { std::ffi::CStr::from_ptr(i.label) }
                        .to_string_lossy()
                        .into_owned()
                };
                (label, i.rect)
            })
            .collect()
    }
}

/// The thread that opened the window. The window functions below touch state the window loop owns, so they must
/// run on that thread; from another thread they panic instead of racing it. Use [`wake`] from other threads.
#[cfg(feature = "window")]
mod ui_thread {
    use std::sync::Mutex;
    use std::thread::ThreadId;
    static OWNER: Mutex<Option<ThreadId>> = Mutex::new(None);
    fn owner() -> std::sync::MutexGuard<'static, Option<ThreadId>> {
        OWNER.lock().unwrap_or_else(|e| e.into_inner())
    }
    pub fn set() {
        *owner() = Some(std::thread::current().id());
    }
    pub fn clear() {
        *owner() = None;
    }
    pub fn check(what: &str) {
        if let Some(t) = *owner() {
            assert!(
                t == std::thread::current().id(),
                "vcts-rayui: {what} must be called on the thread that opened the window; use wake() from others"
            );
        }
    }
}

#[cfg(feature = "window")]
/// Counters of the window loop: sleeps, frames built and drawn, atlas uploads, and the last frame's build and draw
/// (GPU submission and swap) times.
pub fn window_stats() -> sys::rui_window_stats {
    ui_thread::check("window_stats");
    unsafe { sys::rui_window_get_stats() }
}

#[cfg(feature = "window")]
/// Makes the window build a frame soon. Safe from any thread.
pub fn wake() {
    unsafe { sys::rui_window_wake() }
}
#[cfg(feature = "window")]
/// Asks the running window to close.
pub fn request_close() {
    ui_thread::check("request_close");
    unsafe { sys::rui_window_request_close() }
}
#[cfg(feature = "window")]
pub fn set_window_visible(v: bool) {
    ui_thread::check("set_window_visible");
    unsafe { sys::rui_window_set_visible(v) }
}
#[cfg(feature = "window")]
pub fn window_visible() -> bool {
    ui_thread::check("window_visible");
    unsafe { sys::rui_window_is_visible() }
}
#[cfg(feature = "window")]
/// Brings the window to the front, restoring it if it was minimized.
pub fn focus_window() {
    ui_thread::check("focus_window");
    unsafe { sys::rui_window_focus() }
}
#[cfg(feature = "window")]
pub fn set_window_title(t: &str) {
    ui_thread::check("set_window_title");
    if let Ok(c) = CString::new(t) {
        unsafe { sys::rui_window_set_title(c.as_ptr()) }
    }
}

#[cfg(feature = "window")]
pub mod window_flags {
    pub const RESIZABLE: u32 = super::sys::RUI_WIN_RESIZABLE;
    pub const PLACE_CURSOR: u32 = super::sys::RUI_WIN_PLACE_CURSOR;
    pub const HIDE_ON_BLUR: u32 = super::sys::RUI_WIN_HIDE_ON_BLUR;
    pub const NO_VSYNC: u32 = super::sys::RUI_WIN_NO_VSYNC;
    /// Stays hidden after the first frame (drawn hidden): an application that starts in the tray.
    pub const START_HIDDEN: u32 = super::sys::RUI_WIN_START_HIDDEN;
    /// The title-bar close button hides the window instead of ending the loop; [`super::request_close`] still ends it.
    pub const HIDE_ON_CLOSE: u32 = super::sys::RUI_WIN_HIDE_ON_CLOSE;
}

#[cfg(feature = "window")]
#[derive(Clone, Debug)]
pub struct WindowDesc {
    pub title: String,
    pub width: i32,
    pub height: i32,
    pub min_width: i32,
    pub min_height: i32,
    pub flags: u32,
    pub anchor: Rect,
}
#[cfg(feature = "window")]
impl Default for WindowDesc {
    fn default() -> Self {
        WindowDesc {
            title: String::new(),
            width: 800,
            height: 600,
            min_width: 0,
            min_height: 0,
            flags: window_flags::RESIZABLE,
            anchor: Rect {
                x: 0.0,
                y: 0.0,
                w: 0.0,
                h: 0.0,
            },
        }
    }
}

/* ---- boxes and text styles: plain data with builders ------------------------------------------------------- */

/// A container's layout and decoration (`rui_box`).
#[derive(Clone, Copy)]
pub struct Boxed(pub sys::rui_box);

impl Boxed {
    pub fn col() -> Boxed {
        Boxed(unsafe { core::mem::zeroed() })
    }
    pub fn row() -> Boxed {
        let mut b = Boxed::col();
        b.0.dir = sys::RUI_ROW as u8;
        b
    }
    pub fn w(mut self, s: Size) -> Self {
        self.0.w = s;
        self
    }
    pub fn h(mut self, s: Size) -> Self {
        self.0.h = s;
        self
    }
    pub fn gap(mut self, g: f32) -> Self {
        self.0.gap = g;
        self
    }
    /// Padding: top, right, bottom, left.
    pub fn pad4(mut self, t: f32, r: f32, b: f32, l: f32) -> Self {
        self.0.pad_t = t;
        self.0.pad_r = r;
        self.0.pad_b = b;
        self.0.pad_l = l;
        self
    }
    pub fn pad(self, p: f32) -> Self {
        self.pad4(p, p, p, p)
    }
    pub fn pad_xy(self, x: f32, y: f32) -> Self {
        self.pad4(y, x, y, x)
    }
    pub fn bg(mut self, c: Color) -> Self {
        self.0.bg = c;
        self
    }
    pub fn border(mut self, c: Color, w: f32) -> Self {
        self.0.border = c;
        self.0.border_w = w;
        self
    }
    /// Border on some sides only (`sides::BOTTOM | sides::TOP`).
    pub fn sides(mut self, s: u8) -> Self {
        self.0.border_sides = s;
        self
    }
    pub fn radius(mut self, r: f32) -> Self {
        self.0.radius = r;
        self
    }
    pub fn align(mut self, main: Align, cross: Align) -> Self {
        self.0.align_main = main.raw();
        self.0.align_cross = cross.raw();
        self
    }
    pub fn center_y(mut self) -> Self {
        self.0.align_cross = Align::Center.raw();
        self
    }
    pub fn clip(mut self) -> Self {
        self.0.flags |= sys::RUI_BOX_CLIP;
        self
    }
    pub fn scroll(mut self) -> Self {
        self.0.flags |= sys::RUI_BOX_SCROLL;
        self
    }
    /// Receives pointer interaction ([`Frame::interact`]) and can take focus.
    pub fn hit(mut self) -> Self {
        self.0.flags |= sys::RUI_BOX_HIT | sys::RUI_BOX_FOCUSABLE;
        self
    }
    pub fn shadow(mut self, c: Color, blur: f32, y: f32) -> Self {
        self.0.shadow = c;
        self.0.shadow_blur = blur;
        self.0.shadow_y = y;
        self
    }
}

pub mod sides {
    pub const TOP: u8 = super::sys::RUI_SIDE_TOP as u8;
    pub const RIGHT: u8 = super::sys::RUI_SIDE_RIGHT as u8;
    pub const BOTTOM: u8 = super::sys::RUI_SIDE_BOTTOM as u8;
    pub const LEFT: u8 = super::sys::RUI_SIDE_LEFT as u8;
}

/// Text appearance (`rui_text_style`).
#[derive(Clone, Copy)]
pub struct Text(pub sys::rui_text_style);

impl Default for Text {
    fn default() -> Self {
        Text(unsafe { core::mem::zeroed() })
    }
}

impl Text {
    pub fn new() -> Text {
        Text::default()
    }
    pub fn role(mut self, r: Role) -> Self {
        self.0.role = r.raw();
        self
    }
    pub fn font(mut self, f: Font) -> Self {
        self.0.font = f.0;
        self
    }
    pub fn size(mut self, s: f32) -> Self {
        self.0.size = s;
        self
    }
    pub fn color(mut self, c: Color) -> Self {
        self.0.color = c;
        self
    }
    pub fn tracking(mut self, em: f32) -> Self {
        self.0.tracking = em;
        self
    }
    pub fn line_height(mut self, m: f32) -> Self {
        self.0.line_height = m;
        self
    }
    pub fn w(mut self, s: Size) -> Self {
        self.0.w = s;
        self
    }
    pub fn wrap(mut self) -> Self {
        self.0.overflow = sys::RUI_TEXT_WRAP as u8;
        self.0.w = grow(1.0);
        self
    }
    pub fn overflow(mut self, o: Overflow) -> Self {
        self.0.overflow = match o {
            Overflow::Elide => sys::RUI_TEXT_ELIDE,
            Overflow::Wrap => sys::RUI_TEXT_WRAP,
            Overflow::Clip => sys::RUI_TEXT_CLIP,
        } as u8;
        self
    }
    pub fn align(mut self, a: Align) -> Self {
        self.0.align = a.raw();
        self
    }
}

#[derive(Clone, Copy, Debug, Default)]
pub struct Interaction {
    pub hovered: bool,
    pub pressed: bool,
    pub held: bool,
    pub clicked: bool,
    pub right_clicked: bool,
    pub double_clicked: bool,
    pub focused: bool,
    /// Click, or Enter/Space while focused.
    pub activated: bool,
}
impl From<sys::rui_interaction> for Interaction {
    fn from(i: sys::rui_interaction) -> Self {
        Interaction {
            hovered: i.hovered,
            pressed: i.pressed,
            held: i.held,
            clicked: i.clicked,
            right_clicked: i.right_clicked,
            double_clicked: i.double_clicked,
            focused: i.focused,
            activated: i.activated,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub enum ButtonKind {
    #[default]
    Default,
    Primary,
    Ghost,
    Danger,
}

#[derive(Clone, Copy, Default)]
pub struct Button<'s> {
    pub kind: ButtonKind,
    pub icon: Icon,
    pub w: Option<Size>,
    pub disabled: bool,
    pub selected: bool,
    pub style: Option<&'s Style>,
}

/// A fixed-capacity text buffer for [`Frame::text_input`].
pub struct TextBuf {
    buf: Vec<u8>,
}
impl TextBuf {
    /// Room for `cap - 1` bytes of UTF-8.
    pub fn new(cap: usize) -> TextBuf {
        TextBuf {
            buf: vec![0; cap.max(2)],
        }
    }
    pub fn as_str(&self) -> &str {
        let n = self
            .buf
            .iter()
            .position(|&b| b == 0)
            .unwrap_or(self.buf.len());
        // the C side keeps whole UTF-8 sequences; be safe anyway
        match core::str::from_utf8(&self.buf[..n]) {
            Ok(s) => s,
            Err(e) => core::str::from_utf8(&self.buf[..e.valid_up_to()]).unwrap_or(""),
        }
    }
    pub fn set(&mut self, s: &str) {
        let mut n = s.len().min(self.buf.len() - 1);
        while n > 0 && !s.is_char_boundary(n) {
            n -= 1;
        }
        self.buf[..n].copy_from_slice(&s.as_bytes()[..n]);
        self.buf[n] = 0;
    }
    pub fn clear(&mut self) {
        self.buf[0] = 0;
    }
}

/// A table column (`rui_column`); text is copied per frame.
#[derive(Clone, Copy)]
pub struct Column<'a> {
    pub title: &'a str,
    pub w: Size,
    pub align: Align,
    pub sortable: bool,
    pub resizable: bool,
    pub min_w: f32,
    pub tooltip: Option<&'a str>,
}
impl<'a> Column<'a> {
    pub fn new(title: &'a str, w: Size) -> Self {
        Column {
            title,
            w,
            align: Align::Start,
            sortable: false,
            resizable: false,
            min_w: 0.0,
            tooltip: None,
        }
    }
    pub fn right(mut self) -> Self {
        self.align = Align::End;
        self
    }
    pub fn sortable(mut self) -> Self {
        self.sortable = true;
        self
    }
    pub fn resizable(mut self, min_w: f32) -> Self {
        self.resizable = true;
        self.min_w = min_w;
        self
    }
    pub fn tip(mut self, t: &'a str) -> Self {
        self.tooltip = Some(t);
        self
    }
}

/// Table state the application keeps between frames.
#[derive(Clone, Copy, Debug, Default)]
pub struct TableState {
    pub selected: i32,
    pub sort_col: i32,
    pub sort_desc: bool,
}
impl TableState {
    pub fn new() -> Self {
        TableState {
            selected: -1,
            sort_col: -1,
            sort_desc: false,
        }
    }
}

/* ---- frames ------------------------------------------------------------------------------------------------- */

/// Builds one frame. Obtained inside [`Ui::run`], [`Ui::step`] or [`Ui::frame`].
pub struct Frame<'u> {
    ui: &'u mut Ui,
}

impl<'u> Frame<'u> {
    fn c(&self) -> *mut sys::rui_ctx {
        self.ui.raw()
    }
    fn s(&mut self, s: &str) -> *const c_char {
        self.ui.arena.str(s)
    }

    pub fn theme(&self) -> Theme {
        self.ui.theme()
    }
    /// A colour token of the current theme.
    pub fn color(&self, t: Token) -> Color {
        unsafe { (*sys::rui_get_theme(self.c())).color[t as usize] }
    }
    pub fn style(&self, id: StyleId) -> Style {
        self.ui.style(id)
    }
    /// The frame's logical size and scale.
    pub fn size(&self) -> (f32, f32, f32) {
        let (mut w, mut h, mut s) = (0.0, 0.0, 0.0);
        unsafe { sys::rui_frame_size(self.c(), &mut w, &mut h, &mut s) };
        (w, h, s)
    }

    /* ids */
    pub fn id(&mut self, s: &str) -> Id {
        let p = self.s(s);
        Id(unsafe { sys::rui_id_str(self.c(), p) })
    }
    pub fn id_int(&mut self, n: i64) -> Id {
        Id(unsafe { sys::rui_id_int(self.c(), n) })
    }
    /// Ids created inside `f` are scoped under `id` (repeated components).
    pub fn scope<R>(&mut self, id: Id, f: impl FnOnce(&mut Frame<'_>) -> R) -> R {
        unsafe { sys::rui_push_id(self.c(), id.0) };
        let r = f(self);
        unsafe { sys::rui_pop_id(self.c()) };
        r
    }

    /* containers */
    /// A container; `id` (or [`Id::default`]) names it for [`Frame::rect`] and interaction.
    pub fn boxed<R>(&mut self, id: Id, b: Boxed, f: impl FnOnce(&mut Frame<'_>) -> R) -> R {
        unsafe { sys::rui_box_begin(self.c(), id.0, &b.0) };
        let r = f(self);
        unsafe { sys::rui_box_end(self.c()) };
        r
    }
    pub fn row<R>(&mut self, b: Boxed, f: impl FnOnce(&mut Frame<'_>) -> R) -> R {
        let mut b = b;
        b.0.dir = sys::RUI_ROW as u8;
        self.boxed(Id::default(), b, f)
    }
    pub fn col<R>(&mut self, b: Boxed, f: impl FnOnce(&mut Frame<'_>) -> R) -> R {
        let mut b = b;
        b.0.dir = sys::RUI_COL as u8;
        self.boxed(Id::default(), b, f)
    }
    pub fn spacer(&mut self, w: Size, h: Size) {
        unsafe { sys::rui_spacer(self.c(), w, h) }
    }
    pub fn scroll<R>(
        &mut self,
        id: &str,
        w: Size,
        h: Size,
        f: impl FnOnce(&mut Frame<'_>) -> R,
    ) -> R {
        let p = self.s(id);
        unsafe { sys::rui_scroll_begin(self.c(), p, w, h) };
        let r = f(self);
        unsafe { sys::rui_scroll_end(self.c()) };
        r
    }
    /// Scoped component styles for everything built inside `f`.
    pub fn with_style<R>(
        &mut self,
        id: StyleId,
        s: &Style,
        f: impl FnOnce(&mut Frame<'_>) -> R,
    ) -> R {
        unsafe { sys::rui_push_style(self.c(), id as sys::rui_style_id, s) };
        let r = f(self);
        unsafe { sys::rui_pop_style(self.c()) };
        r
    }
    /// Last frame's rectangle of a widget or named box.
    pub fn rect(&self, id: Id) -> Option<Rect> {
        let mut r = Rect {
            x: 0.0,
            y: 0.0,
            w: 0.0,
            h: 0.0,
        };
        unsafe { sys::rui_get_rect(self.c(), id.0, &mut r) }.then_some(r)
    }
    /// Pointer and keyboard interaction of a box built with [`Boxed::hit`].
    pub fn interact(&mut self, id: Id) -> Interaction {
        unsafe { sys::rui_interact(self.c(), id.0) }.into()
    }

    /* text */
    pub fn text(&mut self, s: &str, t: Text) {
        let p = self.s(s);
        unsafe { sys::rui_text(self.c(), p, &t.0) }
    }
    pub fn label(&mut self, s: &str) {
        let p = self.s(s);
        unsafe { sys::rui_text(self.c(), p, core::ptr::null()) }
    }
    /// Read-only text that can be selected and copied.
    pub fn text_selectable(&mut self, id: &str, s: &str, t: Text) {
        let (i, p) = (self.s(id), self.s(s));
        unsafe { sys::rui_text_selectable(self.c(), i, p, &t.0) }
    }
    pub fn measure(&mut self, s: &str, role: Role, size: f32) -> f32 {
        let p = self.s(s);
        unsafe { sys::rui_measure_text(self.c(), p, role.raw(), size) }
    }

    /* decorations */
    pub fn icon(&mut self, icon: Icon, size: f32, color: Color) {
        unsafe { sys::rui_icon(self.c(), icon.0, size, color) }
    }
    pub fn shape(&mut self, s: Shape, size: f32, color: Color) {
        let k = match s {
            Shape::Dot => sys::RUI_SHAPE_DOT,
            Shape::Ring => sys::RUI_SHAPE_RING,
            Shape::Square => sys::RUI_SHAPE_SQUARE,
            Shape::Diamond => sys::RUI_SHAPE_DIAMOND,
            Shape::Triangle => sys::RUI_SHAPE_TRIANGLE,
        };
        unsafe { sys::rui_shape(self.c(), k, size, color) }
    }
    pub fn status_color(&self, s: Status) -> Color {
        unsafe { sys::rui_status_color(self.c(), s.raw()) }
    }
    pub fn badge(&mut self, text: &str, s: Status) {
        let p = self.s(text);
        unsafe { sys::rui_badge(self.c(), p, s.raw()) }
    }
    pub fn separator(&mut self) {
        unsafe { sys::rui_separator(self.c()) }
    }
    pub fn progress(&mut self, v: f32) {
        unsafe { sys::rui_progress(self.c(), v) }
    }

    /* widgets */
    pub fn button(&mut self, label: &str) -> bool {
        let p = self.s(label);
        unsafe { sys::rui_button(self.c(), p) }
    }
    pub fn button_ex(&mut self, label: &str, o: Button<'_>) -> bool {
        let p = self.s(label);
        let opts = sys::rui_button_opts {
            kind: match o.kind {
                ButtonKind::Default => sys::RUI_BUTTON_DEFAULT,
                ButtonKind::Primary => sys::RUI_BUTTON_PRIMARY,
                ButtonKind::Ghost => sys::RUI_BUTTON_GHOST,
                ButtonKind::Danger => sys::RUI_BUTTON_DANGER,
            } as u8,
            icon: o.icon.0 as sys::rui_icon_kind,
            w: o.w.unwrap_or(fit()),
            disabled: o.disabled,
            selected: o.selected,
            style: o.style.map_or(core::ptr::null(), |s| s as *const Style),
        };
        unsafe { sys::rui_button_ex(self.c(), p, &opts) }
    }
    pub fn link(&mut self, label: &str) -> bool {
        let p = self.s(label);
        unsafe { sys::rui_link(self.c(), p) }
    }
    /// Tooltip for the widget built just before.
    pub fn tooltip(&mut self, text: &str) {
        let p = self.s(text);
        unsafe { sys::rui_tooltip(self.c(), p) }
    }
    pub fn toggle(&mut self, label: &str, v: &mut bool) -> bool {
        let p = self.s(label);
        unsafe { sys::rui_toggle(self.c(), p, v) }
    }
    pub fn checkbox(&mut self, label: &str, v: &mut bool) -> bool {
        let p = self.s(label);
        unsafe { sys::rui_checkbox(self.c(), p, v) }
    }
    pub fn segmented(&mut self, id: &str, labels: &[&str], selected: &mut usize) -> bool {
        let i = self.s(id);
        let arr = self.ui.arena.ptrs(labels);
        let mut sel = *selected as c_int;
        let changed =
            unsafe { sys::rui_segmented(self.c(), i, arr, labels.len() as c_int, &mut sel) };
        *selected = sel.max(0) as usize;
        changed
    }
    pub fn text_input(
        &mut self,
        id: &str,
        buf: &mut TextBuf,
        placeholder: &str,
        w: Option<Size>,
    ) -> bool {
        let (i, ph) = (self.s(id), self.s(placeholder));
        let opts = sys::rui_input_opts {
            placeholder: ph,
            w: w.unwrap_or(grow(1.0)),
            password: false,
            submit_on_enter: false,
            style: core::ptr::null(),
        };
        let cap = buf.buf.len();
        unsafe { sys::rui_text_input(self.c(), i, buf.buf.as_mut_ptr() as *mut c_char, cap, &opts) }
    }
    /// A disclosure section; `content` is built only while it is open.
    pub fn details(&mut self, label: &str, open: &mut bool, content: impl FnOnce(&mut Frame<'_>)) {
        let p = self.s(label);
        if unsafe { sys::rui_details_begin(self.c(), p, open) } {
            content(self);
            unsafe { sys::rui_details_end(self.c()) };
        }
    }
    pub fn focused(&self) -> Id {
        Id(unsafe { sys::rui_focused(self.c()) })
    }
    pub fn set_focus(&mut self, id: Id) {
        unsafe { sys::rui_set_focus(self.c(), id.0) }
    }
    /// A key pressed this frame (consumed).
    pub fn key_pressed(&mut self, key: u32) -> Option<i32> {
        let mut mods: c_int = 0;
        unsafe { sys::rui_key_pressed(self.c(), key as sys::rui_key, &mut mods) }.then_some(mods)
    }
    /// Asks for a frame after `seconds` (timers, polling).
    pub fn wake_in(&mut self, seconds: f64) {
        unsafe { sys::rui_request_wake(self.c(), seconds) }
    }

    /// A table. `rows` is called with the range of rows to build (all of them when `row_height` is 0, only the
    /// visible ones otherwise) and builds each with [`Table::row`].
    #[allow(clippy::too_many_arguments)]
    pub fn table(
        &mut self,
        id: &str,
        cols: &[Column<'_>],
        count: usize,
        row_height: f32,
        h: Option<Size>,
        state: &mut TableState,
        rows: impl FnOnce(&mut Table<'_, 'u>, core::ops::Range<usize>),
    ) {
        let ccols: Vec<sys::rui_column> = cols
            .iter()
            .map(|c| sys::rui_column {
                title: self.ui.arena.str(c.title),
                w: c.w,
                align: c.align.raw(),
                sortable: c.sortable,
                resizable: c.resizable,
                min_w: c.min_w,
                tooltip: c
                    .tooltip
                    .map_or(core::ptr::null(), |t| self.ui.arena.str(t)),
            })
            .collect();
        // C reads the columns for every row: keep them until the frame is drawn
        let boxed = ccols.into_boxed_slice();
        let cols_ptr = boxed.as_ptr();
        self.ui.keep.push(Box::new(boxed));
        let i = self.s(id);
        let mut opts: sys::rui_table_opts = unsafe { core::mem::zeroed() };
        opts.cols = cols_ptr;
        opts.ncols = cols.len() as c_int;
        opts.count = count.min(i32::MAX as usize) as c_int;
        opts.row_height = row_height;
        opts.selected = &mut state.selected;
        opts.sort_col = &mut state.sort_col;
        opts.sort_desc = &mut state.sort_desc;
        opts.w = grow(1.0);
        opts.h = h.unwrap_or(fit());
        let (mut first, mut last): (c_int, c_int) = (0, 0);
        if !unsafe { sys::rui_table_begin(self.c(), i, &opts, &mut first, &mut last) } {
            return;
        }
        {
            let mut t = Table { f: self };
            rows(&mut t, first.max(0) as usize..last.max(0) as usize);
        }
        unsafe { sys::rui_table_end(self.c()) };
    }

    /// Reserves a box painted by `paint` after layout (charts, custom shapes).
    pub fn custom(
        &mut self,
        w: Size,
        h: Size,
        paint: impl FnMut(&mut Painter<'_>, Rect) + 'static,
    ) {
        unsafe extern "C" fn tramp(ctx: *mut sys::rui_ctx, r: sys::rui_rect, user: *mut c_void) {
            let f = &mut *(user as *mut PaintFn);
            let mut p = Painter {
                ctx,
                _l: PhantomData,
            };
            let _ = catch_unwind(AssertUnwindSafe(|| f(&mut p, r)));
        }
        let b: Box<PaintFn> = Box::new(Box::new(paint));
        let stable = &*b as *const PaintFn as *mut PaintFn;
        self.ui.paints.push(b);
        unsafe { sys::rui_custom(self.c(), w, h, Some(tramp), stable as *mut c_void) }
    }
}

/// Rows of a [`Frame::table`].
pub struct Table<'a, 'u> {
    f: &'a mut Frame<'u>,
}
impl<'a, 'u> Table<'a, 'u> {
    /// One row; build its cells with [`Row::cell`]. Returns the row's interaction.
    pub fn row(&mut self, index: usize, cells: impl FnOnce(&mut Row<'_, 'u>)) -> Interaction {
        let i: Interaction = unsafe { sys::rui_table_row_begin(self.f.c(), index as c_int) }.into();
        {
            let mut r = Row { f: self.f };
            cells(&mut r);
        }
        unsafe { sys::rui_table_row_end(self.f.c()) };
        i
    }
}
/// Cells of a table row.
pub struct Row<'a, 'u> {
    f: &'a mut Frame<'u>,
}
impl<'a, 'u> Row<'a, 'u> {
    pub fn cell(&mut self, content: impl FnOnce(&mut Frame<'u>)) {
        unsafe { sys::rui_table_cell(self.f.c()) };
        content(self.f);
    }
}

/// Drawing inside a [`Frame::custom`] box, in logical units.
pub struct Painter<'a> {
    ctx: *mut sys::rui_ctx,
    _l: PhantomData<&'a mut ()>,
}
impl Painter<'_> {
    pub fn rect(&mut self, r: Rect, radius: f32, c: Color) {
        unsafe { sys::rui_draw_rect(self.ctx, r, radius, c) }
    }
    pub fn line(&mut self, x0: f32, y0: f32, x1: f32, y1: f32, width: f32, c: Color) {
        unsafe { sys::rui_draw_line(self.ctx, x0, y0, x1, y1, width, c) }
    }
    /// `xy`: x0, y0, x1, y1, ...
    pub fn polyline(&mut self, xy: &[f32], width: f32, c: Color) {
        unsafe { sys::rui_draw_polyline(self.ctx, xy.as_ptr(), (xy.len() / 2) as c_int, width, c) }
    }
    /// The area between the polyline and `baseline`.
    pub fn area(&mut self, xy: &[f32], baseline: f32, c: Color) {
        unsafe { sys::rui_draw_area(self.ctx, xy.as_ptr(), (xy.len() / 2) as c_int, baseline, c) }
    }
    pub fn convex(&mut self, xy: &[f32], c: Color) {
        unsafe { sys::rui_draw_convex(self.ctx, xy.as_ptr(), (xy.len() / 2) as c_int, c) }
    }
    pub fn text(&mut self, x: f32, y: f32, s: &str, t: Text) {
        if let Ok(c) = CString::new(s) {
            unsafe { sys::rui_draw_text(self.ctx, x, y, c.as_ptr(), &t.0) }
        }
    }
    pub fn icon(&mut self, r: Rect, icon: Icon, c: Color) {
        unsafe { sys::rui_draw_icon(self.ctx, r, icon.0, c) }
    }
}

/* ---- tray ----------------------------------------------------------------------------------------------------- */

#[derive(Clone, Debug)]
pub struct TrayItem {
    pub id: i32,
    pub label: String,
    pub separator: bool,
    pub disabled: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TrayEvent {
    /// Primary click; the icon rectangle in screen pixels when known.
    Activate {
        x: i32,
        y: i32,
    },
    Secondary,
    Menu(i32),
    HostLost,
    HostBack,
    /// Windows: the session is ending, or an installer asks the application to close. Quit, then drop the tray.
    SessionEnd,
}

/// A notification-area icon with a menu. Events are queued by the tray thread; [`Tray::poll`] drains them, and
/// [`wake`] is called when one arrives so a sleeping window loop notices. `Send`: it may be polled from any one
/// thread at a time.
pub struct Tray {
    t: NonNull<sys::rui_tray>,
}
unsafe impl Send for Tray {}

impl Tray {
    /// `icon`: RGBA pixels, `w`x`h`. `None` where there is no tray (no backend or no session).
    pub fn new(
        app_id: &str,
        tooltip: &str,
        icon: &[u8],
        w: i32,
        h: i32,
        items: &[TrayItem],
    ) -> Option<Tray> {
        #[cfg(feature = "window")]
        unsafe extern "C" fn wake_cb(_u: *mut c_void) {
            sys::rui_window_wake();
        }
        #[cfg(feature = "window")]
        let wake: Option<unsafe extern "C" fn(*mut c_void)> = Some(wake_cb);
        #[cfg(not(feature = "window"))]
        let wake: Option<unsafe extern "C" fn(*mut c_void)> = None;
        let need = (w.max(0) as usize)
            .checked_mul(h.max(0) as usize)
            .and_then(|n| n.checked_mul(4))?;
        if icon.len() < need {
            return None;
        }
        let app = CString::new(app_id).ok()?;
        let tip = CString::new(tooltip).ok()?;
        let (labels, citems) = tray_items(items);
        let d = sys::rui_tray_desc {
            app_id: app.as_ptr(),
            tooltip: tip.as_ptr(),
            icon_rgba: icon.as_ptr(),
            icon_w: w,
            icon_h: h,
            items: citems.as_ptr(),
            item_count: citems.len() as c_int,
            wake,
            wake_user: core::ptr::null_mut(),
        };
        let t = unsafe { sys::rui_tray_create(&d) }; // copies everything
        drop(labels);
        NonNull::new(t).map(|t| Tray { t })
    }
    pub fn poll(&mut self) -> Option<TrayEvent> {
        let mut e: sys::rui_tray_event = unsafe { core::mem::zeroed() };
        loop {
            if !unsafe { sys::rui_tray_poll(self.t.as_ptr(), &mut e) } {
                return None;
            }
            match e.type_ {
                sys::RUI_TRAY_ACTIVATE => {
                    // Where the icon is, or where the click was when the host doesn't say.
                    let (x, y) = if e.icon_w > 0 {
                        (e.icon_x, e.icon_y)
                    } else {
                        (e.x, e.y)
                    };
                    return Some(TrayEvent::Activate { x, y });
                }
                sys::RUI_TRAY_SECONDARY => return Some(TrayEvent::Secondary),
                sys::RUI_TRAY_MENU => return Some(TrayEvent::Menu(e.item_id)),
                sys::RUI_TRAY_HOST_LOST => return Some(TrayEvent::HostLost),
                sys::RUI_TRAY_HOST_BACK => return Some(TrayEvent::HostBack),
                sys::RUI_TRAY_SESSION_END => return Some(TrayEvent::SessionEnd),
                _ => continue,
            }
        }
    }
    pub fn set_tooltip(&mut self, s: &str) -> bool {
        CString::new(s)
            .is_ok_and(|c| unsafe { sys::rui_tray_set_tooltip(self.t.as_ptr(), c.as_ptr()) })
    }
    pub fn set_menu(&mut self, items: &[TrayItem]) -> bool {
        let (labels, citems) = tray_items(items);
        let ok = unsafe {
            sys::rui_tray_set_menu(self.t.as_ptr(), citems.as_ptr(), citems.len() as c_int)
        };
        drop(labels);
        ok
    }
    pub fn notify(&mut self, title: &str, body: &str) -> bool {
        match (CString::new(title), CString::new(body)) {
            (Ok(t), Ok(b)) => unsafe {
                sys::rui_tray_notify(self.t.as_ptr(), t.as_ptr(), b.as_ptr())
            },
            _ => false,
        }
    }
}
impl Drop for Tray {
    fn drop(&mut self) {
        unsafe { sys::rui_tray_destroy(self.t.as_ptr()) }
    }
}

fn tray_items(items: &[TrayItem]) -> (Vec<CString>, Vec<sys::rui_tray_item>) {
    let labels: Vec<CString> = items
        .iter()
        .map(|i| CString::new(i.label.as_str()).unwrap_or_default())
        .collect();
    let citems = items
        .iter()
        .zip(&labels)
        .map(|(i, l)| sys::rui_tray_item {
            id: i.id,
            label: l.as_ptr(),
            flags: (if i.separator {
                sys::RUI_TRAY_ITEM_SEPARATOR
            } else {
                0
            }) | (if i.disabled {
                sys::RUI_TRAY_ITEM_DISABLED
            } else {
                0
            }),
        })
        .collect();
    (labels, citems)
}

pub mod keys {
    pub const ESCAPE: u32 = super::sys::RUI_KEY_ESCAPE;
    pub const ENTER: u32 = super::sys::RUI_KEY_ENTER;
    pub const UP: u32 = super::sys::RUI_KEY_UP;
    pub const DOWN: u32 = super::sys::RUI_KEY_DOWN;
    pub const MOD_CTRL: i32 = super::sys::RUI_MOD_CTRL as i32;
}
