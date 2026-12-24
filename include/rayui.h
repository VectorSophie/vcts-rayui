/* vcts-rayui: a small immediate-mode UI core with retained state.
 *
 * The core is renderer-independent and does no I/O beyond optional font file loading. Each frame the application
 * describes its interface between rui_begin_frame() and rui_end_frame(); the core solves layout, resolves input against
 * what was on screen, and produces a list of textured quads that sample a single glyph/shape atlas. A backend (see
 * rayui_raylib.h) uploads the atlas and draws the quads. When nothing visible changed, rui_end_frame() says so and the
 * backend can skip the frame entirely.
 *
 * Memory: every buffer is allocated in rui_create() from the sizes in rui_config, except the glyph atlas, which grows
 * from atlas_min to atlas_max and then evicts. After warm-up a frame performs no allocation. Capacity overflows are
 * reported in rui_stats and degrade output (nodes or quads are dropped); they never abort.
 *
 * Threading: a rui_ctx belongs to one thread. Nothing here is thread-safe; see rui_window_wake() for cross-thread wakeups.
 *
 * Units: the API is in logical units. The core converts to physical pixels with the scale passed to rui_begin_frame()
 * and snaps edges to whole pixels, so 1-unit hairlines stay one pixel sharp at fractional scales. */
#ifndef RAYUI_H
#define RAYUI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RUI_VERSION_MAJOR 0
#define RUI_VERSION_MINOR 1
#define RUI_VERSION_PATCH 0

typedef struct rui_ctx rui_ctx;
typedef uint32_t rui_id;          /* 0 is never a valid widget id */
typedef int32_t rui_font;         /* font handle; 0 (RUI_NO_FONT) means "none / use the default" */
#define RUI_NO_FONT 0

typedef struct { float x, y, w, h; } rui_rect;
typedef struct { uint8_t r, g, b, a; } rui_color;

#define RUI_RGB(hex)       ((rui_color){ (uint8_t)(((hex) >> 16) & 0xFF), (uint8_t)(((hex) >> 8) & 0xFF), (uint8_t)((hex) & 0xFF), 255 })
#define RUI_RGBA(hex, a_)  ((rui_color){ (uint8_t)(((hex) >> 16) & 0xFF), (uint8_t)(((hex) >> 8) & 0xFF), (uint8_t)((hex) & 0xFF), (uint8_t)((a_) & 0xFF) })

/* ---------------------------------------------------------------------------------------------------------------- */
/* Lifetime                                                                                                         */

typedef struct {
    size_t   frame_arena_bytes; /* per-frame strings and scratch (default 128 KiB) */
    uint32_t max_nodes;         /* layout nodes per frame (default 4096) */
    uint32_t max_quads;         /* output quads per frame (default 16384) */
    uint32_t max_vertices;      /* triangle vertices per frame for custom paths (default 8192) */
    uint32_t max_cmds;          /* draw commands per frame (default 512) */
    uint32_t state_slots;       /* retained per-widget state entries, rounded up to a power of two (default 2048) */
    uint32_t glyph_slots;       /* cached glyph/sprite entries, power of two (default 4096) */
    uint32_t atlas_min;         /* initial atlas edge in pixels (default 512) */
    uint32_t atlas_max;         /* largest atlas edge; when full at this size the atlas is cleared (default 1024) */
    uint32_t shape_glyphs;      /* shaped-text cache, in glyph records of 24 bytes (default 16384); allocated with the
                                   first font */
    void *(*alloc)(size_t size, void *user); /* NULL: malloc/free */
    void  (*free)(void *ptr, void *user);
    void   *alloc_user;
} rui_config;

rui_config rui_config_default(void);
rui_ctx   *rui_create(const rui_config *cfg); /* NULL cfg means defaults. Returns NULL on allocation failure. */
void       rui_destroy(rui_ctx *ctx);         /* NULL-safe; frees everything the context owns, fonts included */

/* ---------------------------------------------------------------------------------------------------------------- */
/* Fonts                                                                                                            */

/* Fonts. Text is shaped with HarfBuzz (kerning, ligatures, marks, Hangul and Indic shaping) and rasterized from the
 * font's outlines, so static and variable TrueType/OpenType (glyf and CFF/CFF2) fonts render as designed. WOFF/WOFF2
 * are not read: ship the TTF/OTF.
 *
 * Registers a font face. A handle names one instance of a face; the first is the face's default instance (for a
 * variable font, the default axis values, which may be a light weight: see rui_font_variant). With copy=false the
 * caller keeps the bytes alive until rui_destroy(). index selects a face inside a .ttc collection (0 otherwise).
 * Returns RUI_NO_FONT if the data is not a font. Up to 64 handles per context. */
rui_font rui_font_add_memory(rui_ctx *ctx, const void *data, size_t size, int index, bool copy);
/* The file is memory-mapped (read-only), not copied: only pages holding glyphs that are drawn become resident, which
 * matters for 15-20 MB CJK fonts. UTF-8 path. */
rui_font rui_font_add_file(rui_ctx *ctx, const char *path, int index);
/* Adds the installed system fonts that cover CJK scripts and symbols, as a chain of up to four, and returns its head
 * (RUI_NO_FONT if none is found). Windows: the font for the user's language first (Malgun Gothic, Yu Gothic, Microsoft
 * YaHei or JhengHei), then the others and Segoe UI Symbol; Linux: Noto Sans CJK, WenQuanYi, IPA, Droid Sans Fallback,
 * DejaVu Sans; macOS: Apple SD Gothic Neo, Hiragino, PingFang, Apple Symbols. Fonts are memory-mapped, so an unused
 * entry costs no resident memory. Chain it last with rui_font_set_fallback so bundled fonts stay preferred. */
rui_font rui_font_add_system_fallback(rui_ctx *ctx);
/* Glyphs missing from `font` are looked up in `fallback`, then in its fallback, and so on (cycles are ignored). */
bool     rui_font_set_fallback(rui_ctx *ctx, rui_font font, rui_font fallback);

/* Variable-font axes (and OpenType features) as a new handle sharing the face's data: one handle per weight, width
 * or feature set the application uses. Axes not listed keep their default; values are clamped by the font. Features
 * use CSS/HarfBuzz syntax, comma-separated, e.g. "tnum" or "-liga,ss01" (NULL: the font's defaults). The variant
 * starts with the base handle's fallback. Works on static fonts too (features only). */
typedef struct { uint32_t tag; float value; } rui_font_axis;
#define RUI_TAG(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))
#define RUI_AXIS_WEIGHT RUI_TAG('w', 'g', 'h', 't')
#define RUI_AXIS_WIDTH  RUI_TAG('w', 'd', 't', 'h')
#define RUI_AXIS_SLANT  RUI_TAG('s', 'l', 'n', 't')
#define RUI_AXIS_ITALIC RUI_TAG('i', 't', 'a', 'l')
#define RUI_AXIS_OPSZ   RUI_TAG('o', 'p', 's', 'z')
rui_font rui_font_variant(rui_ctx *ctx, rui_font base, const rui_font_axis *axes, int naxes, const char *features);
/* Synthetic emboldening (in em, e.g. 0.02) and slant (horizontal shear, e.g. 0.2) for faces without a bold or
 * italic, such as a CJK system fallback. 0 and 0 turn them off. */
bool     rui_font_set_synthetic(rui_ctx *ctx, rui_font font, float bold, float slant);
/* Replaces the face behind `font`, and behind every variant made from the same face, keeping handles, axes, features
 * and fallbacks. Cached glyphs and shaped text are dropped. Same ownership rules as rui_font_add_memory. */
bool     rui_font_replace_memory(rui_ctx *ctx, rui_font font, const void *data, size_t size, int index, bool copy);
bool     rui_font_replace_file(rui_ctx *ctx, rui_font font, const char *path, int index);

typedef struct {
    float ascent, descent;  /* above and below the baseline, in pixels at `size` (descent negative) */
    float line_gap;
    float units_per_em;
    int   axis_count;       /* variation axes of the face (0: static) */
} rui_font_metrics;
bool     rui_font_get_metrics(rui_ctx *ctx, rui_font font, float size, rui_font_metrics *out);
/* Whether `font` itself (not its fallbacks) has a glyph for the codepoint. */
bool     rui_font_has_glyph(rui_ctx *ctx, rui_font font, uint32_t codepoint);
/* Whether `font` or a font along its fallback chain has a glyph for the codepoint (what text will actually draw). */
bool     rui_font_covers(rui_ctx *ctx, rui_font font, uint32_t codepoint);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Theme: typed design tokens. Widgets read only these values; change them between frames to restyle everything.   */

typedef enum {
    RUI_C_BG,            /* window background */
    RUI_C_SURFACE,       /* panels, sidebars */
    RUI_C_SURFACE_ALT,   /* group headers, inputs */
    RUI_C_RAISED,        /* buttons */
    RUI_C_HOVER,         /* row/button hover overlay */
    RUI_C_PRESSED,
    RUI_C_SELECTED,      /* selected row background */
    RUI_C_BORDER,        /* hairlines */
    RUI_C_BORDER_STRONG, /* control outlines */
    RUI_C_TEXT,
    RUI_C_TEXT_MUTED,    /* secondary text */
    RUI_C_TEXT_FAINT,    /* section labels, disabled */
    RUI_C_ACCENT,
    RUI_C_ACCENT_TEXT,   /* text on accent */
    RUI_C_FOCUS,         /* keyboard focus ring */
    RUI_C_OK,
    RUI_C_INFO,
    RUI_C_WARN,
    RUI_C_HIGH,
    RUI_C_CRIT,
    RUI_C_SHADOW,
    RUI_C_COUNT
} rui_color_token;

typedef enum { RUI_F_BODY, RUI_F_STRONG, RUI_F_MONO, RUI_F_DISPLAY, RUI_F_COUNT } rui_font_role;

typedef struct {
    rui_color color[RUI_C_COUNT];
    rui_font  font[RUI_F_COUNT];
    float     text_size;      /* body text size, logical units */
    float     small_size;     /* captions, section labels */
    float     title_size;
    float     line_height;    /* multiplier of the font size */
    float     row_height;     /* list rows, menu items */
    float     control_height; /* buttons, inputs */
    float     pad;            /* default inner padding */
    float     gap;            /* default spacing between siblings */
    float     radius;         /* controls */
    float     radius_panel;   /* popups, grouped panels */
    float     icon_size;
    float     motion_ms;      /* transition length; 0 disables all animation */
} rui_theme;

/* Component styles. Tokens are the palette; a style is how one kind of component uses it. rui_set_theme derives
 * every style from the theme's tokens (rui_style_default), after which any style can be replaced globally
 * (rui_set_style), for a subtree (rui_push_style/rui_pop_style) or for one call (the `style` field of a widget's
 * options). A zeroed field means "the theme's value" where noted. */
typedef struct { rui_color bg, fg, border; } rui_colors; /* alpha 0: not drawn */

typedef struct {
    rui_colors normal, hover, active, selected, disabled;
    rui_colors accent;      /* secondary part: switch track when on, checkbox fill, progress fill, scrollbar thumb */
    float      radius, border_w;
    float      pad_x, pad_y;
    float      height;      /* fixed height of the control, 0: fit content */
    float      gap;         /* between icon, label and other parts */
    rui_font   font;        /* RUI_NO_FONT: the theme font for font_role */
    uint8_t    font_role;
    uint8_t    align;       /* rui_align of the content along the main axis */
    float      font_size;   /* 0: theme text_size */
    float      tracking;    /* letter spacing, em */
    float      icon_size;   /* 0: theme icon_size */
    float      shadow_blur, shadow_y; /* floating panels; 0 blur: no shadow */
    rui_color  shadow;
    rui_color  label;       /* a toggle's or checkbox's label text; alpha 0: the theme text colour */
} rui_style;

typedef enum {
    RUI_STYLE_BUTTON, RUI_STYLE_BUTTON_PRIMARY, RUI_STYLE_BUTTON_GHOST, RUI_STYLE_BUTTON_DANGER,
    RUI_STYLE_INPUT, RUI_STYLE_TOGGLE, RUI_STYLE_CHECKBOX, RUI_STYLE_SEGMENTED, RUI_STYLE_SEGMENT,
    RUI_STYLE_LIST_ROW, RUI_STYLE_TABLE_HEADER, RUI_STYLE_TABLE_ROW, RUI_STYLE_POPUP, RUI_STYLE_MENU_ITEM,
    RUI_STYLE_BADGE, RUI_STYLE_PROGRESS, RUI_STYLE_SCROLLBAR, RUI_STYLE_TOOLTIP, RUI_STYLE_LINK,
    RUI_STYLE_DETAILS, RUI_STYLE_FOCUS, RUI_STYLE_SECTION, RUI_STYLE_SEPARATOR, RUI_STYLE_TAB,
    RUI_STYLE_COUNT
} rui_style_id;

/* Presets are starting points. Fonts in a preset are RUI_NO_FONT; assign them after loading fonts. */
rui_theme  rui_theme_dark(void);  /* neutral graphite, desktop-utility density */
rui_theme  rui_theme_light(void);
void       rui_set_theme(rui_ctx *ctx, const rui_theme *theme); /* also re-derives every style */
const rui_theme *rui_get_theme(const rui_ctx *ctx);

rui_style        rui_style_default(const rui_theme *theme, rui_style_id id);
void             rui_set_style(rui_ctx *ctx, rui_style_id id, const rui_style *style);
const rui_style *rui_get_style(const rui_ctx *ctx, rui_style_id id); /* effective: innermost pushed, else global */
void             rui_push_style(rui_ctx *ctx, rui_style_id id, const rui_style *style); /* copied; up to 32 deep */
void             rui_pop_style(rui_ctx *ctx);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Input. Push events as they arrive (any number per frame, in order); they are consumed by the next frame.         */

typedef enum {
    RUI_KEY_NONE, RUI_KEY_TAB, RUI_KEY_ENTER, RUI_KEY_ESCAPE, RUI_KEY_SPACE, RUI_KEY_BACKSPACE, RUI_KEY_DELETE,
    RUI_KEY_LEFT, RUI_KEY_RIGHT, RUI_KEY_UP, RUI_KEY_DOWN, RUI_KEY_HOME, RUI_KEY_END, RUI_KEY_PAGE_UP,
    RUI_KEY_PAGE_DOWN, RUI_KEY_A, RUI_KEY_C, RUI_KEY_V, RUI_KEY_X, RUI_KEY_COUNT
} rui_key;

enum { RUI_MOD_SHIFT = 1, RUI_MOD_CTRL = 2, RUI_MOD_ALT = 4, RUI_MOD_SUPER = 8 };
enum { RUI_MOUSE_LEFT = 0, RUI_MOUSE_RIGHT = 1, RUI_MOUSE_MIDDLE = 2 };

void rui_input_mouse_move(rui_ctx *ctx, float x, float y);        /* logical units */
void rui_input_mouse_button(rui_ctx *ctx, int button, bool down);
void rui_input_mouse_leave(rui_ctx *ctx);
void rui_input_scroll(rui_ctx *ctx, float dx, float dy);          /* wheel notches; positive dy scrolls up */
void rui_input_key(rui_ctx *ctx, rui_key key, int mods, bool down, bool repeat);
void rui_input_char(rui_ctx *ctx, uint32_t codepoint);            /* committed text, including IME commits */
/* IME composition (preedit) for the focused text field, shown inline and underlined until committed with
 * rui_input_char. Offsets are bytes into utf8: the composition caret and the clause being converted (target_len 0:
 * none). An empty string ends the composition. If focus leaves the field mid-composition the field commits the
 * text itself, as browsers do, and rui_ime_take_reset() then tells the backend to cancel the IME's copy. */
void rui_input_preedit(rui_ctx *ctx, const char *utf8, int caret, int target_start, int target_len);
bool rui_ime_take_reset(rui_ctx *ctx);
void rui_input_focus(rui_ctx *ctx, bool focused);                 /* window focus */
bool rui_input_pending(const rui_ctx *ctx);                       /* events queued since the last frame */

/* Clipboard hooks used by text fields. get returns a UTF-8 string valid until the next call, or NULL. */
void rui_set_clipboard(rui_ctx *ctx, const char *(*get)(void *user), void (*set)(void *user, const char *utf8),
                       void *user);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Frame                                                                                                            */

typedef struct {
    bool   changed;       /* the quad list differs from the last presented one: draw and present */
    bool   again;         /* layout moved under the pointer or the atlas was rebuilt: run another frame now */
    double wake_in;       /* seconds until an animation or timer needs a frame; negative means wait for input */
} rui_frame_result;

/* width/height in logical units, scale = physical pixels per unit, time in seconds from any monotonic clock. */
void             rui_begin_frame(rui_ctx *ctx, float width, float height, float scale, double time);
rui_frame_result rui_end_frame(rui_ctx *ctx);
/* Asks for another frame after `seconds` (e.g. a clock in the UI). Cleared every frame; call it each frame you need it. */
void             rui_request_wake(rui_ctx *ctx, double seconds);
/* Forces the next frame to report changed=true (e.g. after the backend lost its surface). */
void             rui_invalidate(rui_ctx *ctx);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Output                                                                                                           */

typedef struct {
    float    x0, y0, x1, y1;  /* physical pixels */
    uint16_t u0, v0, u1, v1;  /* atlas texels */
    uint32_t color;           /* 0xAABBGGRR (bytes r,g,b,a in memory on little-endian) */
} rui_quad;

typedef struct {
    float    x, y;            /* physical pixels */
    float    u, v;            /* texels of the command's texture */
    uint32_t color;
} rui_vertex;

typedef enum {
    RUI_CMD_QUADS,      /* quads[first .. first+count), already clipped on the CPU */
    RUI_CMD_TRIANGLES,  /* vertices[first .. first+count), three per triangle; scissor to the clip rectangle */
    RUI_CMD_CALLBACK    /* call fn; the backend flushes, scissors to clip and restores its state afterwards */
} rui_cmd_kind;

typedef struct rui_draw_cmd rui_draw_cmd;
typedef void (*rui_backend_fn)(const rui_draw_cmd *cmd, void *user);

struct rui_draw_cmd {
    uint8_t        kind;              /* rui_cmd_kind */
    uint64_t       texture;           /* 0: the atlas; otherwise an application texture handle (backend-defined) */
    uint32_t       tex_w, tex_h;      /* texel size of an application texture */
    uint32_t       first, count;
    int32_t        clip_x0, clip_y0, clip_x1, clip_y1; /* physical pixels */
    float          x, y, w, h;        /* callback: target rectangle, physical pixels */
    rui_backend_fn fn;
    void          *user;
};

typedef struct {
    const rui_draw_cmd *cmds;         /* draw these in order */
    uint32_t        cmd_count;
    const rui_quad *quads;
    uint32_t        quad_count;
    const rui_vertex *vertices;
    uint32_t        vertex_count;
    /* Atlas: one byte of coverage per texel. Draw it as white with coverage as alpha (the raylib backend uses a
     * texture swizzle; elsewhere expand to luminance-alpha). */
    const uint8_t  *atlas_pixels;
    uint32_t        atlas_size;       /* square edge in texels */
    uint32_t        atlas_generation; /* changes when the atlas is resized or cleared: re-upload all of it */
    uint32_t        dirty_y0, dirty_y1; /* rows changed since the last frame (full width), empty when equal */
    rui_color       clear;            /* theme background */
    uint32_t        width_px, height_px;
} rui_draw_list;

const rui_draw_list *rui_get_draw_list(rui_ctx *ctx); /* valid until the next rui_begin_frame() */

typedef struct {
    uint32_t nodes, quads, vertices, cmds, state_used, glyphs_cached;
    uint32_t nodes_dropped, quads_dropped, arena_overflows; /* capacity misses this frame */
    uint32_t glyph_rasterized;     /* glyphs or sprites rasterized this frame */
    uint32_t atlas_resets;         /* total since creation */
    uint32_t atlas_size;
    uint32_t layout_passes;        /* 1 normally, 2 when an emit had to restart after an atlas reset */
    size_t   bytes_reserved;       /* everything the context allocated */
    size_t   arena_high_water;     /* largest per-frame arena use seen */
    uint64_t shape_hits, shape_misses; /* shaped-text cache, since creation */
    size_t   text_heap_bytes;      /* HarfBuzz heap (faces, fonts, shaping plans): process-wide */
    uint64_t frames, frames_changed;
} rui_stats;

rui_stats rui_get_stats(const rui_ctx *ctx);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Ids. Widget ids derive from their label (text after "##" is id-only and not displayed, as in "Open##recent")    */
/* combined with the enclosing scope. Push a scope around repeated content.                                        */

rui_id rui_id_str(rui_ctx *ctx, const char *s);
rui_id rui_id_int(rui_ctx *ctx, int64_t n);
void   rui_push_id(rui_ctx *ctx, rui_id id);
void   rui_pop_id(rui_ctx *ctx);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Layout. Boxes nest; each lays its children out in a row or a column.                                           */

typedef enum { RUI_SIZE_FIT, RUI_SIZE_FIXED, RUI_SIZE_GROW, RUI_SIZE_PCT } rui_size_kind;
typedef struct { uint8_t kind; float value, min, max; } rui_size; /* max 0 means unbounded */

static inline rui_size rui_fit(void)        { rui_size s = { RUI_SIZE_FIT, 0, 0, 0 }; return s; }
static inline rui_size rui_fixed(float v)   { rui_size s = { RUI_SIZE_FIXED, v, 0, 0 }; return s; }
static inline rui_size rui_grow(float w)    { rui_size s = { RUI_SIZE_GROW, w > 0 ? w : 1, 0, 0 }; return s; }
static inline rui_size rui_pct(float p)     { rui_size s = { RUI_SIZE_PCT, p, 0, 0 }; return s; }

typedef enum { RUI_COL = 0, RUI_ROW = 1 } rui_dir;
enum { RUI_SIDE_TOP = 1, RUI_SIDE_RIGHT = 2, RUI_SIDE_BOTTOM = 4, RUI_SIDE_LEFT = 8 };
typedef enum { RUI_ALIGN_START = 0, RUI_ALIGN_CENTER, RUI_ALIGN_END } rui_align;

enum {
    RUI_BOX_CLIP      = 1 << 0, /* clip children to the padding box */
    RUI_BOX_SCROLL    = 1 << 1, /* vertical scrolling (implies clip) */
    RUI_BOX_HIT       = 1 << 2, /* receives pointer interaction (see rui_box_interact) */
    RUI_BOX_FOCUSABLE = 1 << 3, /* takes part in Tab order */
    RUI_BOX_FLOATING  = 1 << 4, /* overlay layer, positioned by `anchor`; see rui_popup_begin */
    RUI_BOX_SHADOW    = 1 << 5  /* soft drop shadow (floating panels) */
};

typedef struct {
    rui_size  w, h;
    uint8_t   dir;          /* rui_dir */
    uint8_t   align_main;   /* along dir */
    uint8_t   align_cross;
    float     gap;
    float     pad_t, pad_r, pad_b, pad_l;
    rui_color bg, border;   /* alpha 0 means none */
    uint8_t   border_sides; /* RUI_SIDE_* mask; 0 means all four (square corners only for partial borders) */
    float     border_w;     /* logical; at least one pixel when set */
    float     radius;
    uint32_t  flags;
    float     anchor_x, anchor_y; /* RUI_BOX_FLOATING: position in window units */
    rui_color shadow;             /* drop shadow (alpha 0: none, or the theme shadow with RUI_BOX_SHADOW) */
    float     shadow_blur, shadow_y;
} rui_box;

void     rui_box_begin(rui_ctx *ctx, rui_id id, const rui_box *box); /* id may be 0 for anonymous containers */
void     rui_box_end(rui_ctx *ctx);
void     rui_spacer(rui_ctx *ctx, rui_size w, rui_size h);
/* Last frame's rectangle of a widget or of any box built with an id, in logical units. False if it was not on screen. */
bool     rui_get_rect(const rui_ctx *ctx, rui_id id, rui_rect *out);

/* Pointer interaction for a RUI_BOX_HIT box, resolved against the frame that was on screen. */
typedef struct {
    bool hovered, pressed, held, clicked, right_clicked, double_clicked, focused, activated; /* activated: click or Enter/Space when focused */
} rui_interaction;
rui_interaction rui_interact(rui_ctx *ctx, rui_id id);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Text                                                                                                             */

typedef enum { RUI_TEXT_ELIDE = 0, RUI_TEXT_WRAP, RUI_TEXT_CLIP } rui_text_overflow;

typedef struct {
    rui_font_role role;
    rui_font      font;   /* explicit font (any loaded family/weight); RUI_NO_FONT: the theme font for `role` */
    float         tracking;    /* letter spacing, em (CSS letter-spacing) */
    float         line_height; /* multiple of size; 0: theme line_height */
    float         size;   /* 0: theme text_size */
    rui_color     color;  /* alpha 0: theme RUI_C_TEXT */
    uint8_t       overflow;
    uint8_t       align;  /* rui_align, horizontal */
    rui_size      w;      /* default fit */
} rui_text_style;

void  rui_text(rui_ctx *ctx, const char *utf8, const rui_text_style *style); /* NULL style: body text */
void  rui_textf(rui_ctx *ctx, const rui_text_style *style, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;
float rui_measure_text(rui_ctx *ctx, const char *utf8, rui_font_role role, float size); /* logical width */

/* ---------------------------------------------------------------------------------------------------------------- */
/* Custom painting. rui_custom reserves a box; after layout, `paint` is called with its final rectangle and may use the
 * rui_draw_* functions (only valid inside a paint callback; logical units, clipped to the box's visible area). The
 * callback can run more than once per frame and must not change application state. For interaction, put the custom
 * box inside a box with RUI_BOX_HIT and use rui_interact. */

typedef void (*rui_paint_fn)(rui_ctx *ctx, rui_rect rect, void *user);

void rui_custom(rui_ctx *ctx, rui_size w, rui_size h, rui_paint_fn paint, void *user);
void rui_draw_rect(rui_ctx *ctx, rui_rect r, float radius, rui_color color);
void rui_draw_rect_lines(rui_ctx *ctx, rui_rect r, float radius, float width, rui_color color);
void rui_draw_line(rui_ctx *ctx, float x0, float y0, float x1, float y1, float width, rui_color color);
/* Anti-aliased polyline through n points (xy pairs). Joints are mitred (bevelled when very sharp). */
void rui_draw_polyline(rui_ctx *ctx, const float *xy, int n, float width, rui_color color);
/* Area between a polyline (x increasing) and a horizontal baseline, e.g. under a chart line. */
void rui_draw_area(rui_ctx *ctx, const float *xy, int n, float baseline, rui_color color);
/* Anti-aliased convex polygon. */
void rui_draw_convex(rui_ctx *ctx, const float *xy, int n, rui_color color);
void rui_draw_text(rui_ctx *ctx, float x, float y, const char *utf8, const rui_text_style *style); /* y: top of line */
void rui_draw_icon(rui_ctx *ctx, rui_rect r, int icon, rui_color color);
/* An application texture (handle meaning is the backend's; see rui_rl_texture). src in texels; tint multiplies. */
void rui_draw_image(rui_ctx *ctx, rui_rect r, uint64_t texture, int tex_w, int tex_h, rui_rect src, rui_color tint);
/* Raw backend drawing inside r (e.g. raylib calls); fn runs during the backend's draw, in order with the rest. */
void rui_draw_callback(rui_ctx *ctx, rui_rect r, rui_backend_fn fn, void *user);

/* An application texture as a layout leaf, scaled to the box. */
void rui_image(rui_ctx *ctx, uint64_t texture, int tex_w, int tex_h, rui_size w, rui_size h);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Icons and shapes: anti-aliased, rasterized once per pixel size into the atlas.                                  */

typedef enum {
    RUI_ICON_NONE, RUI_ICON_CHECK, RUI_ICON_CLOSE, RUI_ICON_CHEVRON_RIGHT, RUI_ICON_CHEVRON_DOWN, RUI_ICON_PLUS,
    RUI_ICON_SEARCH, RUI_ICON_SHIELD, RUI_ICON_BELL, RUI_ICON_GEAR, RUI_ICON_PAUSE, RUI_ICON_PLAY, RUI_ICON_DOTS,
    RUI_ICON_ARROW_LEFT, RUI_ICON_ARROW_RIGHT, RUI_ICON_REFRESH, RUI_ICON_FILE, RUI_ICON_FOLDER, RUI_ICON_EYE,
    RUI_ICON_LOCK, RUI_ICON_LIST, RUI_ICON_COUNT
} rui_icon_kind;

typedef enum {
    RUI_SHAPE_DOT, RUI_SHAPE_RING, RUI_SHAPE_SQUARE, RUI_SHAPE_DIAMOND, RUI_SHAPE_TRIANGLE, RUI_SHAPE_COUNT
} rui_shape_kind;

void rui_icon(rui_ctx *ctx, int icon, float size, rui_color color); /* size 0: theme icon_size */
/* Registers an application icon from SVG markup and returns its id (use it wherever an icon is taken), or -1 when
 * the markup is unusable or the store is full. Supported: viewBox; path (all commands, absolute and relative), rect
 * (rx), circle, ellipse, line, polyline, polygon; fill, stroke and stroke-width attributes on the root or elements.
 * Unfilled shapes are stroked with round caps and joins; stroke_width (viewBox units) applies when the markup gives
 * none. Up to 128 icons per context; geometry is copied, the string can be freed. */
int  rui_icon_svg(rui_ctx *ctx, const char *svg, float stroke_width);
void rui_shape(rui_ctx *ctx, rui_shape_kind shape, float size, rui_color color);

/* ---------------------------------------------------------------------------------------------------------------- */
/* Widgets                                                                                                          */

typedef enum { RUI_BUTTON_DEFAULT, RUI_BUTTON_PRIMARY, RUI_BUTTON_GHOST, RUI_BUTTON_DANGER } rui_button_kind;

typedef struct {
    uint8_t       kind;   /* rui_button_kind */
    rui_icon_kind icon;
    rui_size      w;      /* default fit */
    bool          disabled;
    bool          selected; /* navigation rows: the current item */
    const rui_style *style; /* NULL: the style for `kind` */
} rui_button_opts;

bool rui_button(rui_ctx *ctx, const char *label);
bool rui_button_ex(rui_ctx *ctx, const char *label, const rui_button_opts *opts);
bool rui_toggle(rui_ctx *ctx, const char *label, bool *value);   /* switch; returns true when changed */
bool rui_checkbox(rui_ctx *ctx, const char *label, bool *value);
/* Segmented control: one of n options; returns true when *selected changed. Arrow keys move when focused. */
bool rui_segmented(rui_ctx *ctx, const char *id_label, const char *const *labels, int n, int *selected);
void rui_separator(rui_ctx *ctx);
void rui_section(rui_ctx *ctx, const char *label);              /* small uppercase-free caption with spacing */

/* Status: a shape plus colour, so severity never depends on colour alone. */
typedef enum { RUI_STATUS_OK, RUI_STATUS_INFO, RUI_STATUS_LOW, RUI_STATUS_WARN, RUI_STATUS_HIGH, RUI_STATUS_CRIT,
               RUI_STATUS_IDLE } rui_status;
void rui_status_dot(rui_ctx *ctx, rui_status status);
void rui_status_label(rui_ctx *ctx, rui_status status, const char *label);
void rui_badge(rui_ctx *ctx, const char *text, rui_status status);
rui_color rui_status_color(const rui_ctx *ctx, rui_status status);

/* Progress: value in [0,1], or negative for indeterminate (animates). */
void rui_progress(rui_ctx *ctx, float value);

/* Single-line text input editing a caller-owned NUL-terminated UTF-8 buffer. Returns true when the text changed. */
typedef struct { const char *placeholder; rui_size w; bool password; bool submit_on_enter; const rui_style *style; } rui_input_opts;
bool rui_text_input(rui_ctx *ctx, const char *id_label, char *buf, size_t cap, const rui_input_opts *opts);
/* Caret rectangle of the focused text input (logical units), for placing a native IME window. */
bool rui_text_input_caret(const rui_ctx *ctx, rui_rect *out);

/* Scrollable region. h is usually rui_grow(1) or rui_fixed(). */
void rui_scroll_begin(rui_ctx *ctx, const char *id_label, rui_size w, rui_size h);
void rui_scroll_end(rui_ctx *ctx);

/* Virtualized list: only rows in [*first, *last) are built. Each visible row must be wrapped in
 * rui_list_row_begin/end. Keyboard (Up/Down/Home/End/PageUp/PageDown) moves *selected when the list has focus. */
typedef struct {
    int     count;
    float   row_height;       /* 0: theme row_height */
    int    *selected;         /* optional, -1 for none */
    rui_size w, h;
    const rui_style *row_style; /* NULL: RUI_STYLE_LIST_ROW */
} rui_list_opts;
void            rui_list_begin(rui_ctx *ctx, const char *id_label, const rui_list_opts *opts, int *first, int *last);
rui_interaction rui_list_row_begin(rui_ctx *ctx, int index);
void            rui_list_row_end(rui_ctx *ctx);
void            rui_list_end(rui_ctx *ctx);
/* Scrolls so that row `index` is visible on the next frame. */
void            rui_list_scroll_to(rui_ctx *ctx, const char *id_label, int index);

/* Popups and menus live on an overlay layer above the main tree. Open one with rui_popup_open; it closes on Escape,
 * on a click outside it, or with rui_popup_close. Placement keeps it inside the window, flipping above the anchor
 * when there is no room below. Popup names are window-wide (not scoped by rui_push_id), so a popup can be opened from
 * inside a list row or another popup and begun anywhere. A popup opened from inside another popup's body stacks on
 * top of it; opened elsewhere, it replaces the open ones. */
void rui_popup_open(rui_ctx *ctx, const char *id_label, rui_rect anchor); /* anchor in logical units */
void rui_popup_open_at_widget(rui_ctx *ctx, const char *id_label, rui_id widget);
bool rui_popup_is_open(rui_ctx *ctx, const char *id_label);
bool rui_popup_begin(rui_ctx *ctx, const char *id_label, rui_size w);   /* false when closed: skip the content */
void rui_popup_end(rui_ctx *ctx);
void rui_popup_close(rui_ctx *ctx);                                     /* closes the innermost open popup */

bool rui_menu_item(rui_ctx *ctx, const char *label, const char *shortcut); /* inside a popup; closes it when chosen */
bool rui_menu_check(rui_ctx *ctx, const char *label, bool *value);

/* Pointer shape the interface wants (the backend applies it). */
typedef enum { RUI_CURSOR_DEFAULT, RUI_CURSOR_TEXT, RUI_CURSOR_POINTER, RUI_CURSOR_RESIZE_H, RUI_CURSOR_RESIZE_V } rui_cursor;
rui_cursor rui_cursor_hint(const rui_ctx *ctx);
void       rui_set_cursor(rui_ctx *ctx, rui_cursor cursor); /* for this frame (custom widgets) */

/* Input state for custom widgets. Positions in logical units. */
void   rui_mouse_pos(const rui_ctx *ctx, float *x, float *y);
bool   rui_mouse_down(const rui_ctx *ctx, int button);
/* While `id` is held (pressed on it, button still down): pointer movement since the previous frame. */
bool   rui_drag_delta(const rui_ctx *ctx, rui_id id, float *dx, float *dy);
/* A key press this frame, consumed so widgets after it do not see it. */
bool   rui_key_pressed(rui_ctx *ctx, rui_key key, int *mods);
rui_id rui_hovered(const rui_ctx *ctx);
/* The frame's logical size and scale, e.g. for a narrow layout. */
void   rui_frame_size(const rui_ctx *ctx, float *width, float *height, float *scale);

/* Links: text that acts like a button (breadcrumbs, links to detail pages). True when activated. */
bool rui_link(rui_ctx *ctx, const char *label);

/* Tooltip for the widget built just before (the last box with an id and RUI_BOX_HIT): shown after the pointer has
 * rested on it for `delay` seconds (0: 0.5 s), near the pointer, above everything else. */
void rui_tooltip(rui_ctx *ctx, const char *text);
void rui_tooltip_ex(rui_ctx *ctx, const char *text, float delay);

/* Disclosure: a clickable summary row; returns true when open, then build the content and call rui_details_end
 * (only when it returned true). `open` is application-owned. */
bool rui_details_begin(rui_ctx *ctx, const char *label, bool *open);
void rui_details_end(rui_ctx *ctx);

/* Read-only text that can be selected with the pointer and copied (Ctrl+C, or Ctrl+A then Ctrl+C when focused). */
void rui_text_selectable(rui_ctx *ctx, const char *id_label, const char *utf8, const rui_text_style *style);

/* Tables. Columns size like boxes (fixed, grow or percent; fit is treated as grow); resizable columns become fixed
 * when dragged and keep their width per table. With row_height > 0 rows are virtualized (only visible rows are
 * built: use first/last); with 0 every row is built at its content height. Cells: call rui_table_cell before each
 * cell's content. */
typedef struct {
    const char *title;
    rui_size    w;
    uint8_t     align;     /* rui_align of header text; content alignment is the cell's own */
    bool        sortable;
    bool        resizable;
    float       min_w;
    const char *tooltip;
} rui_column;

typedef struct {
    const rui_column *cols;
    int         ncols;     /* up to 16 */
    int         count;
    float       row_height;
    int        *selected;  /* optional, -1 none; arrow keys move it when the table has focus */
    int        *sort_col;  /* optional: header clicks set it (-1 none) and toggle *sort_desc */
    bool       *sort_desc;
    rui_size    w, h;      /* default: grow width, fit height (fixed or grow height scrolls) */
    bool        no_header;
    const rui_style *header_style, *row_style;
} rui_table_opts;

bool            rui_table_begin(rui_ctx *ctx, const char *id_label, const rui_table_opts *opts, int *first, int *last);
rui_interaction rui_table_row_begin(rui_ctx *ctx, int index);
void            rui_table_cell(rui_ctx *ctx);
void            rui_table_row_end(rui_ctx *ctx);
void            rui_table_end(rui_ctx *ctx);

/* Keyboard focus. Tab and Shift+Tab move between focusable widgets in build order. */
rui_id rui_focused(const rui_ctx *ctx);
void   rui_set_focus(rui_ctx *ctx, rui_id id);

/* Window placement helper: places a w x h popup next to `anchor` (e.g. a tray icon) inside `work` (the monitor work
 * area), preferring above/below as the anchor's position on the screen suggests. All rectangles in the same units. */
rui_rect rui_place_near(rui_rect anchor, float w, float h, rui_rect work, float margin);

/* Semantic tree of the last frame (role, label, rectangle, state): for tests and future accessibility bridges. */
typedef enum { RUI_ROLE_NONE, RUI_ROLE_TEXT, RUI_ROLE_BUTTON, RUI_ROLE_TOGGLE, RUI_ROLE_CHECKBOX, RUI_ROLE_LIST,
               RUI_ROLE_ROW, RUI_ROLE_MENU, RUI_ROLE_MENU_ITEM, RUI_ROLE_INPUT, RUI_ROLE_STATUS,
               RUI_ROLE_PROGRESS, RUI_ROLE_SCROLL } rui_role;
typedef struct { rui_id id; uint8_t role; bool checked, focused, disabled; rui_rect rect; const char *label; } rui_node_info;
/* Copies up to max entries of the last completed frame; returns the total available. Labels valid until next frame. */
uint32_t rui_get_semantics(const rui_ctx *ctx, rui_node_info *out, uint32_t max);

#ifdef __cplusplus
}
#endif
#endif /* RAYUI_H */
