/* Internal structures shared by the core modules. Not part of the public API. */
#ifndef RAYUI_INTERNAL_H
#define RAYUI_INTERNAL_H

#include "rayui.h"

#include <math.h>
#include <string.h>

#define RUI_MAX_FONTS      64
#define RUI_ID_STACK       32
#define RUI_PARENT_STACK   64
#define RUI_EVENT_QUEUE    512   /* input events between frames; when full, moves go first, buttons and keys last */
#define RUI_FRAME_CHARS    128   /* committed codepoints per frame (raylib keeps 16) */
#define RUI_FRAME_KEYS     32
#define RUI_FRAME_CLICKS   8
#define RUI_POPUP_STACK    8
#define RUI_GLYPH_LOOKUP   4096  /* codepoint -> (font, glyph) cache entries, power of two */
#define RUI_STYLE_STACK        32
#define RUI_MAX_CUSTOM_ICONS   128
#define RUI_ICON_SUBPATHS      64     /* per icon */
#define RUI_ICON_SUBPATH_POOL  2048
#define RUI_ICON_POINT_POOL    16384
#define RUI_ICON_RASTER_PTS    16384  /* polygon scratch when rasterizing a custom icon */
#define RUI_ICON_RASTER_POLYS  2048

typedef struct { float x, y; } rui_pt;

#define RUI_MIN(a, b) ((a) < (b) ? (a) : (b))
#define RUI_MAX(a, b) ((a) > (b) ? (a) : (b))
#define RUI_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* ---- arena ---------------------------------------------------------------------------------------------------- */
typedef struct {
    uint8_t *base;
    size_t   cap, used, high;
    uint32_t overflows;
} rui_arena;

void *rui__arena_alloc(rui_arena *a, size_t size); /* NULL on overflow (counted) */
char *rui__arena_strdup(rui_arena *a, const char *s, size_t len);

/* ---- fonts ---------------------------------------------------------------------------------------------------- */
typedef struct rui_font_slot rui_font_slot; /* defined in text.c (a HarfBuzz font instance) */

/* One shaped glyph. Clusters are byte ranges relative to the shaped chunk; advances and offsets are in em. The first
 * glyph of a cluster carries the cluster's total advance, so measuring and line breaking walk clusters. */
typedef struct {
    uint16_t gid;
    uint8_t  font;        /* internal font index; RUI_GLYPH_NEWLINE for a line break */
    uint8_t  first;       /* first glyph of its cluster */
    uint16_t cluster, cluster_end;
    float    adv, dx, dy, cluster_adv;
} rui_sglyph;
#define RUI_GLYPH_NEWLINE 0xFF

typedef struct { uint64_t key; uint32_t first, count, gen; } rui_shape_entry;

/* Walks the shaped glyphs of a string, shaping it chunk by chunk through the cache. */
typedef struct {
    rui_ctx          *ctx;
    int               font;
    const char       *s;
    size_t            len, pos, chunk, chunk_end;
    const rui_sglyph *g;
    uint32_t          n, i;
    bool              have_chunk, spaced;
} rui_gi;

/* ---- nodes ---------------------------------------------------------------------------------------------------- */
enum { RUI_NODE_BOX, RUI_NODE_TEXT, RUI_NODE_SPRITE, RUI_NODE_SPACER, RUI_NODE_CUSTOM, RUI_NODE_IMAGE };

/* Sprite keys: what the atlas holds. */
enum { RUI_SPR_GLYPH = 1, RUI_SPR_FILL, RUI_SPR_RING, RUI_SPR_SHADOW, RUI_SPR_ICON, RUI_SPR_SHAPE };

typedef struct {
    int32_t   parent, first, last, next;
    rui_id    id;
    uint8_t   kind, dir, align_main, align_cross;
    uint8_t   role, overflow, text_align, font_role;
    uint32_t  flags;
    rui_size  sw, sh;
    float     gap, pad[4];        /* t r b l */
    rui_color bg, border, color;
    float     border_w, radius;
    rui_color shadow;
    float     shadow_blur, shadow_y;
    uint8_t   border_sides;
    /* text */
    const char *text;
    uint32_t  text_len;
    float     font_size;
    rui_font  font_handle;       /* explicit font, RUI_NO_FONT: the theme font for font_role */
    float     tracking, line_h;  /* em; multiple of size (0: theme) */
    /* sprite */
    uint16_t  sprite_kind, sprite_param;
    /* text input decorations (RUI_NODE_TEXT inside a text field) */
    float     scroll_x;
    int32_t   caret, sel_a, sel_b; /* byte offsets; caret < 0 hides the caret */
    int32_t   pre_a, pre_b, pre_ta, pre_tb; /* IME composition and its target clause (byte ranges; empty: none) */
    /* custom paint / image */
    rui_paint_fn paint;
    void     *paint_user;
    uint64_t  texture;
    int32_t   tex_w, tex_h;
    /* floating */
    rui_rect  anchor;
    uint8_t   placement;          /* 0 point, 1 below/above anchor rect */
    uint8_t   float_layer;        /* popups: explicit overlay depth (0: parent + 1) */
    /* layout results, logical units */
    float     fit_w, fit_h;
    float     acc_main, acc_cross; int32_t acc_n;
    float     x, y, w, h;
    float     content_h;          /* scroll boxes */
    float     scroll;             /* scroll applied to children */
    bool      focus_ring;
    uint8_t   layer, hidden;      /* emit: overlay depth; culled with its clipping ancestor */
    int32_t   clip[4];            /* emit: clip for children, physical pixels x0 y0 x1 y1 */
    const char *label;            /* semantics */
    uint8_t   checked, disabled;
} rui_node;

/* ---- retained state ------------------------------------------------------------------------------------------- */
typedef struct {
    rui_id   id;
    uint32_t last_frame;
    rui_rect rect;               /* logical, last laid-out frame */
    float    hot, act, t;        /* animation values in [0,1] */
    float    scroll, scroll_target, content_h, view_h;
    int32_t  caret, sel_anchor;  /* text input */
    float    scroll_x;
    uint32_t flags;
    int32_t  scroll_to;          /* list: row to reveal, -1 none */
} rui_state;

/* ---- hit list (what was on screen) ---------------------------------------------------------------------------- */
typedef struct {
    rui_id   id;
    rui_rect rect;               /* logical, clipped to visible area */
    uint32_t flags;              /* RUI_BOX_HIT / SCROLL / FOCUSABLE */
    uint16_t layer;              /* 0 main, n = n-th popup */
} rui_hit;

typedef struct { rui_id id; uint8_t role; uint8_t checked, focused, disabled; rui_rect rect; const char *label; } rui_sem;

/* ---- events --------------------------------------------------------------------------------------------------- */
enum { RUI_EV_MOVE, RUI_EV_BUTTON, RUI_EV_SCROLL, RUI_EV_KEY, RUI_EV_CHAR, RUI_EV_LEAVE, RUI_EV_FOCUS };
typedef struct {
    uint8_t type, button, down, repeat;
    int32_t mods;
    float   x, y;                 /* move: position; scroll: delta */
    float   px, py;               /* pointer position when the event was pushed */
    uint32_t key_or_cp;
} rui_event;

/* ---- glyph / sprite cache ------------------------------------------------------------------------------------- */
typedef struct {
    uint64_t key;                 /* 0 = empty */
    uint16_t x, y, w, h;          /* atlas rectangle */
    int16_t  ox, oy;              /* offset of the bitmap from the pen / origin, pixels */
    uint32_t used_frame;
} rui_sprite;

typedef struct { uint16_t y, h, x; } rui_shelf;

typedef struct {
    uint32_t codepoint;           /* 0xFFFFFFFF = empty */
    int16_t  font;                /* font that has the glyph (or the primary when none has it) */
    int32_t  glyph;
    float    advance;             /* font units */
    int16_t  primary;
} rui_glyph_lookup;

typedef struct { rui_id id; float row_h; int *selected; int count, first, last; const rui_style *row_style; } rui_list_frame;

typedef struct { uint32_t first, count; bool closed, fill; float stroke_w; } rui_icon_subpath;
typedef struct { float vb_x, vb_y, vb_w, vb_h; uint32_t first_sub; int sub_count; } rui_custom_icon;

/* ---- context -------------------------------------------------------------------------------------------------- */
struct rui_ctx {
    rui_config cfg;
    size_t     reserved;

    /* frame data, double-buffered so the previous frame's strings stay valid */
    rui_arena  arena[2];
    int        cur;
    rui_node  *nodes;
    uint32_t   node_count, nodes_dropped;
    int32_t    parent_stack[RUI_PARENT_STACK];
    int        parent_depth;
    rui_id     id_stack[RUI_ID_STACK];
    int        id_depth;

    /* output */
    rui_quad  *quads;
    uint32_t   quad_count, quads_dropped;
    rui_vertex *verts;
    uint32_t   vert_count, verts_dropped;
    rui_draw_cmd *cmds;
    uint32_t   cmd_count, cmds_dropped;
    bool       painting;          /* inside a rui_custom paint callback */
    int32_t    paint_clip[4];     /* its clip, physical pixels */
    uint64_t   presented_hash;
    bool       invalidated;
    rui_draw_list dl;

    /* hit lists: [cur] being built, [!cur] from the frame on screen */
    rui_hit   *hits[2];
    uint32_t   hit_count[2];
    uint32_t   hit_cap;
    rui_sem   *sems[2];
    uint32_t   sem_count[2];

    /* retained state */
    rui_state *states, *states_scratch;
    uint32_t   state_mask, state_used;

    /* fonts and atlas */
    rui_font_slot   *fonts[RUI_MAX_FONTS];
    int              font_count;
    rui_glyph_lookup glyph_lookup[RUI_GLYPH_LOOKUP];
    uint32_t         glyph_lookup_used;
    /* text engine, allocated with the first font (text.c) */
    void            *hb_buffer, *hb_draw;
    rui_sglyph      *shape_glyphs;
    uint32_t         shape_cap, shape_head, shape_gen;
    rui_shape_entry *shape_tab;
    uint32_t         shape_tab_mask, shape_tab_used;
    uint64_t         shape_hits, shape_misses;
    uint32_t         font_gen;    /* bumped when a face is replaced */
    rui_pt          *glyph_pts;   /* outline scratch for rasterizing one glyph */
    int             *glyph_counts;
    rui_sprite *sprites;
    uint32_t    sprite_mask, sprite_used;
    uint8_t    *atlas;            /* 8-bit coverage */
    uint32_t    atlas_size, atlas_gen;
    rui_shelf   shelves[256];
    int         shelf_count;
    uint16_t    shelf_bottom;
    uint32_t    dirty_y0, dirty_y1;
    bool        atlas_full_this_emit;
    uint32_t    atlas_resets;
    uint32_t    last_atlas_reset; /* frame of the last mid-emit reset */
    uint32_t    rasterized;
    uint8_t    *raster_scratch;   /* single-channel scratch for rasterization */
    size_t      raster_scratch_cap;
    float      *raster_acc;       /* coverage accumulation, (RUI_SPRITE_MAX^2 + pad) floats */

    rui_theme  theme;
    rui_style  styles[RUI_STYLE_COUNT];
    struct { rui_style_id id; rui_style style; } style_stack[RUI_STYLE_STACK];
    int        style_depth;

    /* application icons (svg.c) */
    rui_custom_icon  *icons;
    int               icon_count;
    rui_icon_subpath *icon_subs;
    uint32_t          icon_sub_used;
    float            *icon_pts;
    uint32_t          icon_pt_used;
    rui_pt           *icon_raster_pts;
    int              *icon_raster_counts;

    /* frame inputs */
    float      width, height, scale;
    double     time, dt;
    uint32_t   frame;
    double     wake_in;
    bool       animating;
    bool       again;
    int        again_streak;

    /* input */
    rui_event  events[RUI_EVENT_QUEUE];
    uint32_t   event_count;
    bool       input_left;        /* events kept for the next frame (trickled after a click) */
    float      mouse_x, mouse_y;
    float      in_x, in_y;        /* latest pointer position pushed (events carry it, so evicted moves lose nothing) */
    float      prev_mouse_x, prev_mouse_y; /* at the previous frame, for drag deltas */
    rui_id     held_before;       /* the widget held when the frame started: drags count from the next frame */
    rui_id     last_item;         /* last box with an id and RUI_BOX_HIT (tooltips) */
    rui_id     hover_id;          /* hovered widget and since when, for tooltip delays */
    double     hover_since;
    /* tables */
    struct { rui_id id; float w[16]; uint16_t fixed_mask; } table_store[16];
    int        table_store_n;
    struct { rui_id id; int ncols, col, count; float row_h; int *selected; const rui_column *cols; const rui_style *row_style;
             rui_size colw[16]; bool open_cell; int first, last; } table;
    bool       in_table;
    bool       mouse_in;
    bool       mouse_down[3];
    bool       window_focused;
    rui_id     hovered, active, focused, pressed_frame, right_frame;
    rui_id     clicked[RUI_FRAME_CLICKS]; int clicked_n;
    rui_id     rclicked[RUI_FRAME_CLICKS]; int rclicked_n;
    rui_id     dclicked;
    rui_id     activated;
    rui_id     last_click_id; double last_click_time;
    bool       focus_visible;     /* focus came from the keyboard: draw the ring */
    rui_id     focus_request;
    struct { rui_key key; int mods; } keys[RUI_FRAME_KEYS];
    int        key_n;
    uint32_t   chars[RUI_FRAME_CHARS];
    int        char_n;
    rui_id     scroll_drag;       /* scrollbar being dragged */
    float      scroll_drag_off;

    /* popups */
    struct { rui_id id; rui_rect anchor; uint32_t opened_frame; } popups[RUI_POPUP_STACK];
    int        popup_n;
    int        popup_layer;       /* during build: depth of popup being built */
    int        popup_save[RUI_POPUP_STACK], popup_save_n;
    rui_list_frame lists[4];
    int        list_depth;
    bool       popup_close_request;

    /* text input */
    rui_id     caret_owner;
    uint8_t    cursor;
    rui_rect   caret_rect;
    char       preedit[256];
    int32_t    preedit_len, preedit_caret, preedit_ta, preedit_tl;
    rui_id     preedit_owner;     /* the field that was focused when the composition began */
    bool       ime_reset, preedit_dirty;
    bool       caret_valid;

    const char *(*clip_get)(void *);
    void        (*clip_set)(void *, const char *);
    void        *clip_user;

    rui_stats  stats;
};

/* core.c */
void      *rui__alloc(rui_ctx *ctx, size_t size);
void       rui__free(rui_ctx *ctx, void *p);
rui_state *rui__state(rui_ctx *ctx, rui_id id);          /* get or create; NULL only when the table is exhausted */
rui_state *rui__state_peek(const rui_ctx *ctx, rui_id id); /* existing only */
float      rui__anim(rui_ctx *ctx, float cur, float target);
rui_node  *rui__node_push(rui_ctx *ctx, int kind, rui_id id); /* appended to the current parent; NULL when dropped */
rui_node  *rui__current_parent(rui_ctx *ctx);
bool       rui__key_pressed(rui_ctx *ctx, rui_key key, int *mods);
uint32_t   rui__hash(const void *data, size_t len, uint32_t seed);
rui_id     rui__label_id(rui_ctx *ctx, const char *label, const char **display, size_t *display_len);

/* text.c */
uint32_t rui__utf8_decode(const char *s, size_t len, size_t *i);
size_t   rui__utf8_encode(uint32_t cp, char out[4]);
rui_font rui__role_font(const rui_ctx *ctx, int role);  /* internal index (0-based, -1 none) */
int      rui__font_index(const rui_ctx *ctx, rui_font handle, int role);
/* Width of s[0..len) shaped as one string; track: letter spacing in em added after each cluster. */
float    rui__measure(rui_ctx *ctx, rui_font font, float size, float track, const char *s, size_t len);
void     rui__gi_init(rui_gi *it, rui_ctx *ctx, int font, float track, const char *s, size_t len);
const rui_sglyph *rui__gi_next(rui_gi *it, size_t *at, size_t *end); /* NULL at the end; at/end: cluster bytes */
void     rui__atlas_reset(rui_ctx *ctx);
size_t   rui__text_heap_bytes(void);
void     rui__font_vmetrics(rui_ctx *ctx, rui_font font, float size, float *ascent, float *descent);
const rui_glyph_lookup *rui__lookup_glyph(rui_ctx *ctx, rui_font font, uint32_t cp);
void     rui__fonts_free(rui_ctx *ctx);
/* Byte offset where text of `max_w` ends (whole codepoints). */
size_t   rui__fit_bytes(rui_ctx *ctx, rui_font font, float size, float track, const char *s, size_t len, float max_w);
/* Next line of word-wrapped text starting at `start`; returns the byte end of the line and sets *next to the start of
 * the following line (skipping the break). */
size_t   rui__wrap_line(rui_ctx *ctx, rui_font font, float size, float track, const char *s, size_t len, size_t start,
                        float max_w, size_t *next);

/* atlas.c */
bool              rui__atlas_init(rui_ctx *ctx);
void              rui__atlas_free(rui_ctx *ctx);
const rui_sprite *rui__glyph_sprite(rui_ctx *ctx, int font, int glyph, float size_px, int phase); /* phase: x offset in quarter pixels */
const rui_sprite *rui__fill_sprite(rui_ctx *ctx, int radius_px);
const rui_sprite *rui__ring_sprite(rui_ctx *ctx, int radius_px, int width_px);
const rui_sprite *rui__shadow_sprite(rui_ctx *ctx, int radius_px, int blur_px);
const rui_sprite *rui__icon_sprite(rui_ctx *ctx, int icon, int size_px);
const rui_sprite *rui__shape_sprite(rui_ctx *ctx, int shape, int size_px);
void              rui__atlas_frame_begin(rui_ctx *ctx);

/* icons.c: outline geometry for icons and shapes in a 0..16 design grid. Returns vertex count written. */
int rui__icon_polys(int icon, rui_pt *pts, int *counts, int max_pts, int max_polys, float size_px);
int rui__shape_polys(int shape, rui_pt *pts, int *counts, int max_pts, int max_polys, float size_px);
int rui__custom_icon_polys(rui_ctx *ctx, int icon, rui_pt *pts, int *counts, int max_pts, int max_polys, float size_px);

/* raster.c: anti-aliased polygon fill (non-zero winding union) into an 8-bit coverage buffer. */
void rui__raster_polys(float *acc, uint8_t *dst, int w, int h, const rui_pt *pts, const int *counts, int npolys);
#define RUI_SPRITE_MAX 256 /* largest rasterized shape/icon/shadow edge in pixels */

typedef struct { int32_t x0, y0, x1, y1; } rui_irect;
void rui__image_quad(rui_ctx *ctx, rui_irect clip, float x0, float y0, float x1, float y1, uint64_t tex, int tw, int th,
                     float u0, float v0, float u1, float v1, uint32_t color);

/* style.c */
void       rui__styles_derive(rui_ctx *ctx);
rui_colors rui__style_colors(const rui_style *s, float hot, float act, bool selected, bool disabled);

/* layout.c */
void rui__layout(rui_ctx *ctx);

/* emit.c */
void rui__emit(rui_ctx *ctx);

#endif
