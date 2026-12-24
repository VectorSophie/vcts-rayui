/* Context lifetime, arenas, ids, retained state, input resolution and frame orchestration. */
#include "internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* ---- allocation ----------------------------------------------------------------------------------------------- */
static void *default_alloc(size_t size, void *user) { (void)user; return malloc(size); }
static void  default_free(void *p, void *user) { (void)user; free(p); }

void *rui__alloc(rui_ctx *ctx, size_t size) {
    void *p = ctx->cfg.alloc(size, ctx->cfg.alloc_user);
    if (p) { memset(p, 0, size); ctx->reserved += size; }
    return p;
}
void rui__free(rui_ctx *ctx, void *p) { if (p) ctx->cfg.free(p, ctx->cfg.alloc_user); }

void *rui__arena_alloc(rui_arena *a, size_t size) {
    size_t at = (a->used + 7u) & ~(size_t)7u;
    if (at + size > a->cap) { a->overflows++; return NULL; }
    a->used = at + size;
    if (a->used > a->high) a->high = a->used;
    return a->base + at;
}

char *rui__arena_strdup(rui_arena *a, const char *s, size_t len) {
    char *d = rui__arena_alloc(a, len + 1);
    if (!d) return NULL;
    memcpy(d, s, len);
    d[len] = 0;
    return d;
}

static uint32_t pow2_at_least(uint32_t v, uint32_t lo) {
    uint32_t p = lo;
    while (p < v && p < 0x40000000u) p <<= 1;
    return p;
}

rui_config rui_config_default(void) {
    rui_config c;
    memset(&c, 0, sizeof c);
    c.frame_arena_bytes = 128 * 1024;
    c.max_nodes = 4096;
    c.max_quads = 16384;
    c.max_vertices = 8192;
    c.max_cmds = 512;
    c.state_slots = 2048;
    c.glyph_slots = 4096;
    c.atlas_min = 512;
    c.atlas_max = 1024;
    c.shape_glyphs = 16384;
    return c;
}

rui_ctx *rui_create(const rui_config *in) {
    rui_config cfg = in ? *in : rui_config_default();
    rui_config def = rui_config_default();
    if (!cfg.frame_arena_bytes) cfg.frame_arena_bytes = def.frame_arena_bytes;
    if (!cfg.max_nodes) cfg.max_nodes = def.max_nodes;
    if (!cfg.max_quads) cfg.max_quads = def.max_quads;
    if (!cfg.max_vertices) cfg.max_vertices = def.max_vertices;
    if (!cfg.max_cmds) cfg.max_cmds = def.max_cmds;
    if (!cfg.state_slots) cfg.state_slots = def.state_slots;
    if (!cfg.glyph_slots) cfg.glyph_slots = def.glyph_slots;
    if (!cfg.atlas_min) cfg.atlas_min = def.atlas_min;
    if (!cfg.atlas_max) cfg.atlas_max = def.atlas_max;
    if (!cfg.alloc || !cfg.free) { cfg.alloc = default_alloc; cfg.free = default_free; }
    cfg.state_slots = pow2_at_least(cfg.state_slots, 64);
    cfg.glyph_slots = pow2_at_least(cfg.glyph_slots, 256);
    cfg.atlas_min = pow2_at_least(cfg.atlas_min, 64);
    cfg.atlas_max = pow2_at_least(RUI_MAX(cfg.atlas_max, cfg.atlas_min), 64);
    if (cfg.atlas_max > 8192) cfg.atlas_max = 8192;
    if (cfg.max_nodes < 16) cfg.max_nodes = 16;
    if (cfg.max_quads < 64) cfg.max_quads = 64;

    rui_ctx *ctx = cfg.alloc(sizeof *ctx, cfg.alloc_user);
    if (!ctx) return NULL;
    memset(ctx, 0, sizeof *ctx);
    ctx->cfg = cfg;
    ctx->reserved = sizeof *ctx;

    bool ok = true;
    for (int i = 0; i < 2; i++) {
        ctx->arena[i].cap = cfg.frame_arena_bytes;
        ctx->arena[i].base = rui__alloc(ctx, cfg.frame_arena_bytes);
        ok = ok && ctx->arena[i].base;
        ctx->hit_cap = cfg.max_nodes;
        ctx->hits[i] = rui__alloc(ctx, sizeof(rui_hit) * cfg.max_nodes);
        ctx->sems[i] = rui__alloc(ctx, sizeof(rui_sem) * cfg.max_nodes);
        ok = ok && ctx->hits[i] && ctx->sems[i];
    }
    ctx->nodes = rui__alloc(ctx, sizeof(rui_node) * cfg.max_nodes);
    ctx->quads = rui__alloc(ctx, sizeof(rui_quad) * cfg.max_quads);
    ctx->verts = rui__alloc(ctx, sizeof(rui_vertex) * cfg.max_vertices);
    /* the application icon store (~300 KiB) is allocated by the first rui_icon_svg call */
    ctx->cmds = rui__alloc(ctx, sizeof(rui_draw_cmd) * cfg.max_cmds);
    ok = ok && ctx->verts && ctx->cmds;
    ctx->states = rui__alloc(ctx, sizeof(rui_state) * cfg.state_slots);
    ctx->states_scratch = rui__alloc(ctx, sizeof(rui_state) * cfg.state_slots);
    ok = ok && ctx->nodes && ctx->quads && ctx->states && ctx->states_scratch;
    ctx->state_mask = cfg.state_slots - 1;
    ok = ok && rui__atlas_init(ctx);
    if (!ok) { rui_destroy(ctx); return NULL; }

    for (uint32_t i = 0; i < RUI_GLYPH_LOOKUP; i++) ctx->glyph_lookup[i].codepoint = 0xFFFFFFFFu;
    ctx->theme = rui_theme_dark();
    rui__styles_derive(ctx);
    ctx->scale = 1;
    ctx->window_focused = true;
    ctx->wake_in = -1;
    return ctx;
}

void rui_destroy(rui_ctx *ctx) {
    if (!ctx) return;
    rui__fonts_free(ctx);
    rui__atlas_free(ctx);
    for (int i = 0; i < 2; i++) {
        rui__free(ctx, ctx->arena[i].base);
        rui__free(ctx, ctx->hits[i]);
        rui__free(ctx, ctx->sems[i]);
    }
    rui__free(ctx, ctx->nodes);
    rui__free(ctx, ctx->quads);
    rui__free(ctx, ctx->verts);
    rui__free(ctx, ctx->icons);
    rui__free(ctx, ctx->icon_subs);
    rui__free(ctx, ctx->icon_pts);
    rui__free(ctx, ctx->icon_raster_pts);
    rui__free(ctx, ctx->icon_raster_counts);
    rui__free(ctx, ctx->cmds);
    rui__free(ctx, ctx->states);
    rui__free(ctx, ctx->states_scratch);
    ctx->cfg.free(ctx, ctx->cfg.alloc_user);
}

/* ---- hashing and ids ------------------------------------------------------------------------------------------ */
uint32_t rui__hash(const void *data, size_t len, uint32_t seed) {
    const uint8_t *p = data;
    uint32_t h = 2166136261u ^ seed;
    for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 16777619u; }
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12;
    return h ? h : 1;
}

static uint32_t id_seed(rui_ctx *ctx) {
    /* pushes beyond the stack keep counting (so pops balance) but reuse the deepest stored scope */
    return ctx->id_depth ? ctx->id_stack[RUI_MIN(ctx->id_depth, RUI_ID_STACK) - 1] : 0x9e3779b9u;
}

rui_id rui_id_str(rui_ctx *ctx, const char *s) { return rui__hash(s, strlen(s), id_seed(ctx)); }
rui_id rui_id_int(rui_ctx *ctx, int64_t n) { return rui__hash(&n, sizeof n, id_seed(ctx) ^ 0x5bd1e995u); }

void rui_push_id(rui_ctx *ctx, rui_id id) {
    if (ctx->id_depth < RUI_ID_STACK) ctx->id_stack[ctx->id_depth] = id;
    ctx->id_depth++;
}
void rui_pop_id(rui_ctx *ctx) { if (ctx->id_depth > 0) ctx->id_depth--; }

rui_id rui__label_id(rui_ctx *ctx, const char *label, const char **display, size_t *display_len) {
    if (!label) label = "";
    const char *hash = strstr(label, "##");
    if (display) *display = label;
    if (display_len) *display_len = hash ? (size_t)(hash - label) : strlen(label);
    return rui_id_str(ctx, label);
}

/* ---- retained state ------------------------------------------------------------------------------------------- */
rui_state *rui__state_peek(const rui_ctx *ctx, rui_id id) {
    if (!id) return NULL;
    uint32_t i = id & ctx->state_mask;
    for (uint32_t n = 0; n <= ctx->state_mask; n++, i = (i + 1) & ctx->state_mask) {
        rui_state *s = &ctx->states[i];
        if (s->id == id) return s;
        if (!s->id) return NULL;
    }
    return NULL;
}

/* When the table passes 3/4, drop entries not seen this frame or the last one and rebuild without holes. */
static void state_sweep(rui_ctx *ctx) {
    uint32_t slots = ctx->state_mask + 1;
    memcpy(ctx->states_scratch, ctx->states, sizeof(rui_state) * slots);
    memset(ctx->states, 0, sizeof(rui_state) * slots);
    ctx->state_used = 0;
    for (uint32_t k = 0; k < slots; k++) {
        rui_state *s = &ctx->states_scratch[k];
        if (!s->id || s->last_frame + 1 < ctx->frame) continue;
        uint32_t i = s->id & ctx->state_mask;
        while (ctx->states[i].id) i = (i + 1) & ctx->state_mask;
        ctx->states[i] = *s;
        ctx->state_used++;
    }
}

rui_state *rui__state(rui_ctx *ctx, rui_id id) {
    if (!id) return NULL;
    rui_state *s = rui__state_peek(ctx, id);
    if (s) { s->last_frame = ctx->frame; return s; }
    if ((ctx->state_used + 1) * 4 > (ctx->state_mask + 1) * 3) {
        state_sweep(ctx);
        if ((ctx->state_used + 1) * 4 > (ctx->state_mask + 1) * 3) return NULL; /* everything is live: degrade */
    }
    uint32_t i = id & ctx->state_mask;
    while (ctx->states[i].id) i = (i + 1) & ctx->state_mask;
    s = &ctx->states[i];
    memset(s, 0, sizeof *s);
    s->id = id;
    s->last_frame = ctx->frame;
    s->caret = -1;
    s->scroll_to = -1;
    ctx->state_used++;
    return s;
}

float rui__anim(rui_ctx *ctx, float cur, float target) {
    if (cur == target) return cur;
    float ms = ctx->theme.motion_ms;
    if (ms <= 0) return target;
    float step = (float)(ctx->dt * 1000.0 / ms);
    if (step <= 0) step = 0;
    float v = cur < target ? RUI_MIN(target, cur + step) : RUI_MAX(target, cur - step);
    if (v != target) ctx->animating = true;
    return v;
}

/* ---- input queue ---------------------------------------------------------------------------------------------- */
/* eviction order when the queue is full: a pointer move is cheapest to lose (only the last position matters), then
 * scrolls and typed text; buttons, keys and focus changes go last, so a click survives any flood */
static int evict_rank(int type) {
    switch (type) {
    case RUI_EV_MOVE: return 0;
    case RUI_EV_SCROLL: return 1;
    case RUI_EV_CHAR: return 2;
    case RUI_EV_BUTTON: return 4; /* a lost press or release would leave a widget held */
    default: return 3;
    }
}

static rui_event *push_event(rui_ctx *ctx, int type) {
    if (ctx->event_count == RUI_EVENT_QUEUE) {
        int want = evict_rank(type);
        uint32_t victim = RUI_EVENT_QUEUE;
        for (int rank = 0; rank <= want && victim == RUI_EVENT_QUEUE; rank++)
            for (uint32_t k = 0; k < ctx->event_count; k++)
                if (evict_rank(ctx->events[k].type) == rank) { victim = k; break; }
        if (victim == RUI_EVENT_QUEUE) return NULL; /* only more important events queued: drop the new one */
        memmove(&ctx->events[victim], &ctx->events[victim + 1], sizeof(rui_event) * (ctx->event_count - victim - 1));
        ctx->event_count--;
    }
    rui_event *e = &ctx->events[ctx->event_count++];
    memset(e, 0, sizeof *e);
    e->type = (uint8_t)type;
    e->px = ctx->in_x;
    e->py = ctx->in_y;
    return e;
}

void rui_input_mouse_move(rui_ctx *ctx, float x, float y) {
    ctx->in_x = x; ctx->in_y = y;
    if (ctx->event_count && ctx->events[ctx->event_count - 1].type == RUI_EV_MOVE) { /* coalesce consecutive moves */
        ctx->events[ctx->event_count - 1].x = x; ctx->events[ctx->event_count - 1].y = y; return;
    }
    rui_event *e = push_event(ctx, RUI_EV_MOVE);
    if (e) { e->x = x; e->y = y; }
}
void rui_input_mouse_button(rui_ctx *ctx, int button, bool down) {
    if (button < 0 || button > 2) return;
    rui_event *e = push_event(ctx, RUI_EV_BUTTON);
    if (e) { e->button = (uint8_t)button; e->down = down; }
}
void rui_input_mouse_leave(rui_ctx *ctx) { push_event(ctx, RUI_EV_LEAVE); }
void rui_input_scroll(rui_ctx *ctx, float dx, float dy) {
    if (ctx->event_count && ctx->events[ctx->event_count - 1].type == RUI_EV_SCROLL) { /* merge consecutive wheel notches */
        ctx->events[ctx->event_count - 1].x += dx; ctx->events[ctx->event_count - 1].y += dy; return;
    }
    rui_event *e = push_event(ctx, RUI_EV_SCROLL);
    if (e) { e->x = dx; e->y = dy; }
}
void rui_input_key(rui_ctx *ctx, rui_key key, int mods, bool down, bool repeat) {
    if (key <= RUI_KEY_NONE || key >= RUI_KEY_COUNT) return;
    rui_event *e = push_event(ctx, RUI_EV_KEY);
    if (e) { e->key_or_cp = (uint32_t)key; e->mods = mods; e->down = down; e->repeat = repeat; }
}
void rui_input_char(rui_ctx *ctx, uint32_t cp) {
    if (cp < 32 || cp == 127 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return;
    rui_event *e = push_event(ctx, RUI_EV_CHAR);
    if (e) e->key_or_cp = cp;
}
void rui_input_focus(rui_ctx *ctx, bool focused) {
    rui_event *e = push_event(ctx, RUI_EV_FOCUS);
    if (e) e->down = focused;
}
bool rui_input_pending(const rui_ctx *ctx) { return ctx->event_count > 0 || ctx->preedit_dirty; }

void rui_input_preedit(rui_ctx *ctx, const char *utf8, int caret, int ts, int tl) {
    size_t n = utf8 ? strlen(utf8) : 0;
    if (n >= sizeof ctx->preedit) { /* keep whole codepoints */
        n = sizeof ctx->preedit - 1;
        while (n > 0 && ((unsigned char)utf8[n] & 0xC0) == 0x80) n--;
    }
    if (n) memcpy(ctx->preedit, utf8, n);
    ctx->preedit[n] = 0;
    if (n && !ctx->preedit_len) ctx->preedit_owner = ctx->focused;
    ctx->preedit_len = (int32_t)n;
    ctx->preedit_caret = RUI_CLAMP(caret, 0, (int)n);
    ctx->preedit_ta = RUI_CLAMP(ts, 0, (int)n);
    ctx->preedit_tl = RUI_CLAMP(tl, 0, (int)n - ctx->preedit_ta);
    if (!n) ctx->preedit_owner = 0;
    ctx->preedit_dirty = true;
}

bool rui_ime_take_reset(rui_ctx *ctx) {
    bool r = ctx->ime_reset;
    ctx->ime_reset = false;
    return r;
}

void rui_set_clipboard(rui_ctx *ctx, const char *(*get)(void *), void (*set)(void *, const char *), void *user) {
    ctx->clip_get = get; ctx->clip_set = set; ctx->clip_user = user;
}

/* ---- hit testing against the frame on screen ------------------------------------------------------------------ */
static bool in_rect(rui_rect r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static const rui_hit *hit_at(rui_ctx *ctx, float x, float y, uint32_t need) {
    const rui_hit *hits = ctx->hits[!ctx->cur];
    uint32_t n = ctx->hit_count[!ctx->cur];
    int top_layer = ctx->popup_n; /* while a popup is open, nothing below it reacts */
    for (uint32_t i = n; i-- > 0;) {
        const rui_hit *h = &hits[i];
        if ((h->flags & need) && in_rect(h->rect, x, y)) {
            if (top_layer > 0 && h->layer < top_layer) return NULL;
            return h;
        }
    }
    return NULL;
}

static bool popup_contains(rui_ctx *ctx, int layer, float x, float y) {
    if (layer <= 0 || layer > ctx->popup_n) return false;
    rui_state *s = rui__state_peek(ctx, ctx->popups[layer - 1].id);
    return s && in_rect(s->rect, x, y);
}

static void focus_step(rui_ctx *ctx, int dir) {
    const rui_hit *hits = ctx->hits[!ctx->cur];
    uint32_t n = ctx->hit_count[!ctx->cur];
    int layer = ctx->popup_n;
    int count = 0, at = -1;
    for (uint32_t i = 0; i < n; i++)
        if ((hits[i].flags & RUI_BOX_FOCUSABLE) && hits[i].layer == layer) {
            if (hits[i].id == ctx->focused) at = count;
            count++;
        }
    if (!count) return;
    int target = at < 0 ? (dir > 0 ? 0 : count - 1) : ((at + dir) % count + count) % count;
    for (uint32_t i = 0, k = 0; i < n; i++)
        if ((hits[i].flags & RUI_BOX_FOCUSABLE) && hits[i].layer == layer) {
            if ((int)k == target) { ctx->focused = hits[i].id; break; }
            k++;
        }
    ctx->focus_visible = true;
}

static void add_click(rui_id *arr, int *n, rui_id id) { if (*n < RUI_FRAME_CLICKS) arr[(*n)++] = id; }

static void resolve_input(rui_ctx *ctx) {
    ctx->clicked_n = ctx->rclicked_n = 0;
    ctx->dclicked = ctx->activated = ctx->pressed_frame = ctx->right_frame = 0;
    ctx->key_n = ctx->char_n = 0;

    uint32_t consumed = ctx->event_count;
    bool dismissed = false;
    for (uint32_t k = 0; k < ctx->event_count; k++) {
        rui_event *e = &ctx->events[k];
        /* trickle: a click or activation ends this frame's input, so each one is seen by its own frame (widgets
         * report "clicked" once per frame); the rest stays queued and the frame asks to run again */
        if (k > 0 && (ctx->clicked_n || ctx->rclicked_n || ctx->activated || dismissed)) { consumed = k; break; }
        switch (e->type) {
        case RUI_EV_MOVE:
            ctx->mouse_x = e->x; ctx->mouse_y = e->y; ctx->mouse_in = true;
            if (ctx->scroll_drag) {
                rui_state *s = rui__state_peek(ctx, ctx->scroll_drag);
                if (s && s->view_h > 0 && s->content_h > s->view_h) {
                    float track = s->rect.h, thumb = RUI_MAX(24.0f, track * s->view_h / s->content_h);
                    float t = (e->y - ctx->scroll_drag_off - s->rect.y) / RUI_MAX(1.0f, track - thumb);
                    s->scroll_target = s->scroll = RUI_CLAMP(t, 0.0f, 1.0f) * (s->content_h - s->view_h);
                }
            }
            break;
        case RUI_EV_LEAVE: ctx->mouse_in = false; break;
        case RUI_EV_FOCUS:
            ctx->window_focused = e->down;
            if (!e->down) { ctx->active = 0; ctx->scroll_drag = 0; memset(ctx->mouse_down, 0, sizeof ctx->mouse_down); }
            break;
        case RUI_EV_BUTTON: {
            ctx->mouse_x = e->px; ctx->mouse_y = e->py; ctx->mouse_in = true; /* where the pointer was when it clicked */
            ctx->mouse_down[e->button] = e->down;
            if (e->down) {
                if (ctx->popup_n && !popup_contains(ctx, ctx->popup_n, ctx->mouse_x, ctx->mouse_y)) {
                    /* click outside the top popup closes popups until one contains it; the click is consumed */
                    while (ctx->popup_n && !popup_contains(ctx, ctx->popup_n, ctx->mouse_x, ctx->mouse_y)) ctx->popup_n--;
                    ctx->again = true;
                    dismissed = true; /* the rest waits for a frame whose hit list no longer has the popup */
                    break;
                }
                if (e->button == RUI_MOUSE_LEFT) {
                    /* scrollbar grab: the right edge of a scroll box with overflow */
                    const rui_hit *sh = hit_at(ctx, ctx->mouse_x, ctx->mouse_y, RUI_BOX_SCROLL);
                    if (sh) {
                        rui_state *s = rui__state_peek(ctx, sh->id);
                        float bar = 10.0f;
                        if (s && s->content_h > s->view_h && ctx->mouse_x >= s->rect.x + s->rect.w - bar) {
                            float track = s->rect.h, thumb = RUI_MAX(24.0f, track * s->view_h / s->content_h);
                            float ty = s->rect.y + (track - thumb) * (s->scroll / (s->content_h - s->view_h));
                            ctx->scroll_drag = sh->id;
                            ctx->scroll_drag_off = (ctx->mouse_y >= ty && ctx->mouse_y < ty + thumb) ? ctx->mouse_y - ty : thumb * 0.5f;
                            break;
                        }
                    }
                }
                const rui_hit *h = hit_at(ctx, ctx->mouse_x, ctx->mouse_y, RUI_BOX_HIT);
                rui_id id = h ? h->id : 0;
                if (e->button == RUI_MOUSE_LEFT) {
                    ctx->active = id;
                    ctx->pressed_frame = id;
                    if (h && (h->flags & RUI_BOX_FOCUSABLE)) { ctx->focused = id; ctx->focus_visible = false; }
                    else if (!h || !(h->flags & RUI_BOX_FOCUSABLE)) { if (ctx->focused != id) ctx->focused = 0; }
                    if (id && id == ctx->last_click_id && ctx->time - ctx->last_click_time < 0.45) {
                        ctx->dclicked = id; ctx->last_click_id = 0;
                    } else { ctx->last_click_id = id; ctx->last_click_time = ctx->time; }
                } else if (e->button == RUI_MOUSE_RIGHT) {
                    ctx->right_frame = id;
                }
            } else {
                if (e->button == RUI_MOUSE_LEFT) {
                    if (ctx->scroll_drag) { ctx->scroll_drag = 0; break; }
                    const rui_hit *h = hit_at(ctx, ctx->mouse_x, ctx->mouse_y, RUI_BOX_HIT);
                    if (ctx->active && h && h->id == ctx->active) add_click(ctx->clicked, &ctx->clicked_n, ctx->active);
                    ctx->active = 0;
                } else if (e->button == RUI_MOUSE_RIGHT) {
                    const rui_hit *h = hit_at(ctx, ctx->mouse_x, ctx->mouse_y, RUI_BOX_HIT);
                    if (h && h->id == ctx->right_frame) add_click(ctx->rclicked, &ctx->rclicked_n, h->id);
                }
            }
            break;
        }
        case RUI_EV_SCROLL: {
            ctx->mouse_x = e->px; ctx->mouse_y = e->py;
            const rui_hit *h = hit_at(ctx, ctx->mouse_x, ctx->mouse_y, RUI_BOX_SCROLL);
            if (h) {
                rui_state *s = rui__state_peek(ctx, h->id);
                if (s) {
                    float maxs = RUI_MAX(0.0f, s->content_h - s->view_h);
                    s->scroll_target = RUI_CLAMP(s->scroll_target - e->y * ctx->theme.row_height * 3.0f, 0.0f, maxs);
                }
            }
            break;
        }
        case RUI_EV_KEY: {
            if (!e->down) break;
            rui_key key = (rui_key)e->key_or_cp;
            if (key == RUI_KEY_TAB) { focus_step(ctx, (e->mods & RUI_MOD_SHIFT) ? -1 : 1); break; }
            if (key == RUI_KEY_ESCAPE && ctx->popup_n) { ctx->popup_n--; ctx->again = true; break; }
            if (ctx->popup_n && (key == RUI_KEY_DOWN || key == RUI_KEY_UP) && !e->mods) {
                focus_step(ctx, key == RUI_KEY_DOWN ? 1 : -1); break;
            }
            if ((key == RUI_KEY_ENTER || key == RUI_KEY_SPACE) && ctx->focused && !e->repeat) ctx->activated = ctx->focused;
            if (ctx->key_n < RUI_FRAME_KEYS) { ctx->keys[ctx->key_n].key = key; ctx->keys[ctx->key_n].mods = e->mods; ctx->key_n++; }
            break;
        }
        case RUI_EV_CHAR:
            if (ctx->char_n < RUI_FRAME_CHARS) ctx->chars[ctx->char_n++] = e->key_or_cp;
            break;
        default: break;
        }
    }
    if (consumed < ctx->event_count) {
        memmove(ctx->events, ctx->events + consumed, sizeof(rui_event) * (ctx->event_count - consumed));
        ctx->event_count -= consumed;
        ctx->input_left = true;
    } else {
        ctx->event_count = 0;
        ctx->input_left = false;
    }

    const rui_hit *h = ctx->mouse_in ? hit_at(ctx, ctx->mouse_x, ctx->mouse_y, RUI_BOX_HIT) : NULL;
    ctx->hovered = h ? h->id : 0;
    if (ctx->active && ctx->hovered != ctx->active) ctx->hovered = 0; /* while held, only the pressed widget is hot */
    if (ctx->focus_request) { ctx->focused = ctx->focus_request; ctx->focus_request = 0; ctx->focus_visible = true; }
}

bool rui__key_pressed(rui_ctx *ctx, rui_key key, int *mods) {
    for (int i = 0; i < ctx->key_n; i++)
        if (ctx->keys[i].key == key) {
            if (mods) *mods = ctx->keys[i].mods;
            ctx->keys[i].key = RUI_KEY_NONE; /* consumed */
            return true;
        }
    return false;
}

rui_interaction rui_interact(rui_ctx *ctx, rui_id id) {
    rui_interaction r;
    memset(&r, 0, sizeof r);
    if (!id) return r;
    r.hovered = ctx->hovered == id;
    r.held = ctx->active == id;
    r.pressed = ctx->pressed_frame == id;
    for (int i = 0; i < ctx->clicked_n; i++) if (ctx->clicked[i] == id) r.clicked = true;
    for (int i = 0; i < ctx->rclicked_n; i++) if (ctx->rclicked[i] == id) r.right_clicked = true;
    r.double_clicked = ctx->dclicked == id;
    r.focused = ctx->focused == id;
    r.activated = r.clicked || ctx->activated == id;
    return r;
}

rui_id rui_focused(const rui_ctx *ctx) { return ctx->focused; }
void   rui_set_focus(rui_ctx *ctx, rui_id id) { ctx->focus_request = id; if (!id) ctx->focused = 0; }

/* ---- nodes ---------------------------------------------------------------------------------------------------- */
/* The box most recently opened, or NULL when it was dropped (node limit, or nesting deeper than the stack). */
rui_node *rui__current_parent(rui_ctx *ctx) {
    if (ctx->parent_depth <= 0 || ctx->parent_depth > RUI_PARENT_STACK) return NULL;
    int32_t p = ctx->parent_stack[ctx->parent_depth - 1];
    return p >= 0 ? &ctx->nodes[p] : NULL;
}

/* Parent for new nodes: the innermost box that exists (dropped boxes are skipped, so their children attach above). */
static int32_t live_parent(rui_ctx *ctx) {
    for (int d = RUI_MIN(ctx->parent_depth, RUI_PARENT_STACK); d > 0; d--)
        if (ctx->parent_stack[d - 1] >= 0) return ctx->parent_stack[d - 1];
    return ctx->node_count > 0 ? 0 : -1;
}

rui_node *rui__node_push(rui_ctx *ctx, int kind, rui_id id) {
    if (ctx->node_count >= ctx->cfg.max_nodes || ctx->parent_depth >= RUI_PARENT_STACK) { ctx->nodes_dropped++; return NULL; }
    int32_t parent = live_parent(ctx);
    int32_t idx = (int32_t)ctx->node_count++;
    rui_node *n = &ctx->nodes[idx];
    memset(n, 0, sizeof *n);
    n->kind = (uint8_t)kind;
    n->id = id;
    n->parent = parent;
    n->first = n->last = n->next = -1;
    n->caret = -1;
    if (parent >= 0) {
        rui_node *p = &ctx->nodes[parent];
        if (p->last >= 0) ctx->nodes[p->last].next = idx; else p->first = idx;
        p->last = idx;
    }
    return n;
}

static int32_t node_index(rui_ctx *ctx, rui_node *n) { return (int32_t)(n - ctx->nodes); }

void rui_box_begin(rui_ctx *ctx, rui_id id, const rui_box *b) {
    rui_node *n = rui__node_push(ctx, RUI_NODE_BOX, id);
    if (!n) { /* keep begin/end balanced; children attach to the nearest live ancestor */
        if (ctx->parent_depth < RUI_PARENT_STACK) ctx->parent_stack[ctx->parent_depth] = -1;
        ctx->parent_depth++;
        return;
    }
    rui_box def;
    if (!b) { memset(&def, 0, sizeof def); b = &def; }
    n->sw = b->w; n->sh = b->h;
    n->dir = b->dir; n->align_main = b->align_main; n->align_cross = b->align_cross;
    n->gap = b->gap;
    n->pad[0] = b->pad_t; n->pad[1] = b->pad_r; n->pad[2] = b->pad_b; n->pad[3] = b->pad_l;
    n->bg = b->bg; n->border = b->border; n->border_w = b->border_w; n->radius = b->radius;
    n->shadow = b->shadow; n->shadow_blur = b->shadow_blur; n->shadow_y = b->shadow_y;
    n->border_sides = b->border_sides;
    if (id && (b->flags & RUI_BOX_HIT)) ctx->last_item = id;
    if ((b->flags & RUI_BOX_SHADOW) && !n->shadow.a) { /* theme default */
        n->shadow = ctx->theme.color[RUI_C_SHADOW]; n->shadow_blur = 14; n->shadow_y = 4;
    }
    n->flags = b->flags;
    if (n->flags & RUI_BOX_SCROLL) n->flags |= RUI_BOX_CLIP;
    if (n->flags & RUI_BOX_FLOATING) { n->anchor.x = b->anchor_x; n->anchor.y = b->anchor_y; }
    if (id) { /* any box with an id keeps state, so rui_get_rect answers for application boxes too */
        rui_state *s = rui__state(ctx, id);
        if (s && (n->flags & RUI_BOX_SCROLL)) {
            float maxs = RUI_MAX(0.0f, s->content_h - s->view_h);
            s->scroll_target = RUI_CLAMP(s->scroll_target, 0.0f, maxs);
            float d = s->scroll_target - s->scroll;
            if (fabsf(d) < 0.5f || ctx->theme.motion_ms <= 0) s->scroll = s->scroll_target;
            else { /* ease toward the target: a fixed fraction per 1/60 s */
                float k = 1.0f - powf(0.55f, (float)(ctx->dt * 60.0));
                s->scroll += d * RUI_CLAMP(k, 0.05f, 1.0f);
                ctx->animating = true;
            }
            n->scroll = s->scroll;
        }
        if (ctx->focused == id && ctx->focus_visible) n->focus_ring = true;
    }
    if (ctx->parent_depth < RUI_PARENT_STACK) ctx->parent_stack[ctx->parent_depth] = node_index(ctx, n);
    ctx->parent_depth++;
}

void rui_box_end(rui_ctx *ctx) { if (ctx->parent_depth > 1) ctx->parent_depth--; }

void rui_spacer(rui_ctx *ctx, rui_size w, rui_size h) {
    rui_node *n = rui__node_push(ctx, RUI_NODE_SPACER, 0);
    if (n) { n->sw = w; n->sh = h; }
}

bool rui_get_rect(const rui_ctx *ctx, rui_id id, rui_rect *out) {
    rui_state *s = rui__state_peek(ctx, id);
    if (!s || s->last_frame + 1 < ctx->frame || s->rect.w <= 0) return false;
    if (out) *out = s->rect;
    return true;
}

/* ---- theme ---------------------------------------------------------------------------------------------------- */
void rui_set_theme(rui_ctx *ctx, const rui_theme *t) {
    if (!t) return;
    ctx->theme = *t;
    rui__styles_derive(ctx);
    ctx->invalidated = true;
}
const rui_theme *rui_get_theme(const rui_ctx *ctx) { return &ctx->theme; }

/* ---- frame ---------------------------------------------------------------------------------------------------- */
void rui_begin_frame(rui_ctx *ctx, float width, float height, float scale, double time) {
    ctx->frame++;
    ctx->cur ^= 1;
    ctx->arena[ctx->cur].used = 0;
    ctx->arena[ctx->cur].overflows = 0;
    ctx->dt = ctx->frame > 1 ? time - ctx->time : 0;
    if (ctx->dt < 0) ctx->dt = 0;
    if (ctx->dt > 1) ctx->dt = 1;
    ctx->time = time;
    /* sane ranges keep pixel math inside int32 and reject NaN (comparisons with NaN are false) */
    ctx->width = width >= 1.0f && width <= 16384.0f ? width : (width > 16384.0f ? 16384.0f : 1.0f);
    ctx->height = height >= 1.0f && height <= 16384.0f ? height : (height > 16384.0f ? 16384.0f : 1.0f);
    ctx->scale = scale >= 0.25f && scale <= 8.0f ? scale : (scale > 8.0f ? 8.0f : 1.0f);
    ctx->animating = false;
    ctx->wake_in = -1;
    ctx->node_count = 0;
    ctx->nodes_dropped = 0;
    ctx->parent_depth = 0;
    ctx->id_depth = 0;
    ctx->popup_layer = 0;
    ctx->popup_save_n = 0;
    ctx->style_depth = 0;
    ctx->list_depth = 0;
    ctx->caret_valid = false;
    ctx->cursor = RUI_CURSOR_DEFAULT;
    ctx->hit_count[ctx->cur] = 0;
    ctx->sem_count[ctx->cur] = 0;

    ctx->prev_mouse_x = ctx->mouse_x; ctx->prev_mouse_y = ctx->mouse_y;
    ctx->preedit_dirty = false;
    ctx->held_before = ctx->active;
    resolve_input(ctx);
    ctx->again = ctx->input_left;
    if (ctx->hovered != ctx->hover_id) { ctx->hover_id = ctx->hovered; ctx->hover_since = time; }
    ctx->last_item = 0;
    ctx->in_table = false;

    /* root box: the window */
    rui_box root;
    memset(&root, 0, sizeof root);
    root.w = rui_fixed(ctx->width);
    root.h = rui_fixed(ctx->height);
    rui_box_begin(ctx, 0, &root);
}

void rui_request_wake(rui_ctx *ctx, double seconds) {
    if (seconds < 0) return;
    if (ctx->wake_in < 0 || seconds < ctx->wake_in) ctx->wake_in = seconds;
}

void rui_invalidate(rui_ctx *ctx) { ctx->invalidated = true; }

static uint64_t hash_bytes(const void *p, size_t n) {
    const unsigned char *b = p;
    uint64_t h = 0xcbf29ce484222325ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * 0x100000001b3ull; h ^= h >> 29; }
    for (; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

static uint64_t hash_quads(const rui_quad *q, uint32_t n) {
    const unsigned char *b = (const unsigned char *)q;
    size_t words = (size_t)n * sizeof(rui_quad) / 8;
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n;
    for (size_t i = 0; i < words; i++) {
        uint64_t w;
        memcpy(&w, b + i * 8, 8); /* memcpy keeps this free of aliasing UB; compilers emit a plain load */
        h ^= w;
        h *= 0xbf58476d1ce4e5b9ull;
        h ^= h >> 31;
    }
    return h;
}

rui_frame_result rui_end_frame(rui_ctx *ctx) {
    rui_frame_result r;
    memset(&r, 0, sizeof r);
    rui__layout(ctx);
    rui__emit(ctx);

    /* the pointer may now be over something else than what this frame was built for */
    if (ctx->mouse_in && !ctx->active) {
        const rui_hit *hits = ctx->hits[ctx->cur];
        rui_id now = 0;
        for (uint32_t i = ctx->hit_count[ctx->cur]; i-- > 0;)
            if ((hits[i].flags & RUI_BOX_HIT) && in_rect(hits[i].rect, ctx->mouse_x, ctx->mouse_y)) {
                if (ctx->popup_n == 0 || hits[i].layer >= ctx->popup_n) now = hits[i].id;
                break;
            }
        if (now != ctx->hovered) ctx->again = true;
    }

    uint32_t wpx = (uint32_t)lroundf(ctx->width * ctx->scale), hpx = (uint32_t)lroundf(ctx->height * ctx->scale);
    uint64_t h = hash_quads(ctx->quads, ctx->quad_count);
    h ^= hash_bytes(ctx->verts, sizeof(rui_vertex) * ctx->vert_count) * 3u;
    for (uint32_t i = 0; i < ctx->cmd_count; i++) { /* pointers and handles count: a callback's output is unknown */
        const rui_draw_cmd *c = &ctx->cmds[i];
        uint64_t k[6] = { c->kind, c->texture, c->first | (uint64_t)c->count << 32, (uint64_t)(uintptr_t)c->fn,
                          (uint64_t)(uintptr_t)c->user, (uint64_t)(uint32_t)c->clip_x0 | (uint64_t)(uint32_t)c->clip_y1 << 32 };
        h ^= hash_bytes(k, sizeof k) + i;
    }
    h ^= ((uint64_t)ctx->atlas_gen << 48) ^ ((uint64_t)wpx << 24) ^ hpx;
    h ^= (uint64_t)ctx->theme.color[RUI_C_BG].r << 8 ^ (uint64_t)ctx->theme.color[RUI_C_BG].g << 16 ^ ctx->theme.color[RUI_C_BG].b;
    bool atlas_dirty = ctx->dirty_y1 > ctx->dirty_y0;
    /* dirty atlas rows force a present so the backend never skips an upload it will need later */
    r.changed = ctx->invalidated || atlas_dirty || h != ctx->presented_hash || ctx->stats.frames_changed == 0;
    ctx->presented_hash = h;
    ctx->invalidated = false;

    if (ctx->again && !ctx->input_left) ctx->again_streak++; else ctx->again_streak = 0;
    /* bounded: a layout that never settles must not spin; queued input always gets its frames */
    r.again = ctx->input_left || (ctx->again && ctx->again_streak <= 3);
    r.wake_in = ctx->animating ? 1.0 / 60.0 : ctx->wake_in;

    rui_draw_list *dl = &ctx->dl;
    dl->quads = ctx->quads;
    dl->quad_count = ctx->quad_count;
    dl->vertices = ctx->verts;
    dl->vertex_count = ctx->vert_count;
    dl->cmds = ctx->cmds;
    dl->cmd_count = ctx->cmd_count;
    dl->atlas_pixels = ctx->atlas;
    dl->atlas_size = ctx->atlas_size;
    dl->atlas_generation = ctx->atlas_gen;
    dl->dirty_y0 = ctx->dirty_y0;
    dl->dirty_y1 = ctx->dirty_y1;
    ctx->dirty_y0 = ctx->dirty_y1 = 0;
    dl->clear = ctx->theme.color[RUI_C_BG];
    dl->width_px = wpx;
    dl->height_px = hpx;

    rui_stats *st = &ctx->stats;
    st->nodes = ctx->node_count;
    st->quads = ctx->quad_count;
    st->vertices = ctx->vert_count;
    st->cmds = ctx->cmd_count;
    st->state_used = ctx->state_used;
    st->glyphs_cached = ctx->sprite_used;
    st->nodes_dropped = ctx->nodes_dropped;
    st->quads_dropped = ctx->quads_dropped + ctx->verts_dropped + ctx->cmds_dropped;
    st->arena_overflows = ctx->arena[ctx->cur].overflows;
    st->glyph_rasterized = ctx->rasterized;
    st->atlas_resets = ctx->atlas_resets;
    st->atlas_size = ctx->atlas_size;
    st->bytes_reserved = ctx->reserved;
    if (ctx->arena[ctx->cur].high > st->arena_high_water) st->arena_high_water = ctx->arena[ctx->cur].high;
    st->shape_hits = ctx->shape_hits;
    st->shape_misses = ctx->shape_misses;
    st->text_heap_bytes = rui__text_heap_bytes();
    st->frames++;
    if (r.changed) st->frames_changed++;
    return r;
}

const rui_draw_list *rui_get_draw_list(rui_ctx *ctx) { return &ctx->dl; }
rui_stats rui_get_stats(const rui_ctx *ctx) {
    rui_stats s = ctx->stats;
    s.bytes_reserved = ctx->reserved;
    s.atlas_size = ctx->atlas_size;
    s.state_used = ctx->state_used;
    s.glyphs_cached = ctx->sprite_used;
    return s;
}

uint32_t rui_get_semantics(const rui_ctx *ctx, rui_node_info *out, uint32_t max) {
    int which = ctx->cur; /* after rui_end_frame, the frame just completed */
    uint32_t n = ctx->sem_count[which];
    for (uint32_t i = 0; i < n && i < max; i++) {
        const rui_sem *s = &ctx->sems[which][i];
        out[i].id = s->id; out[i].role = s->role; out[i].checked = s->checked; out[i].focused = s->focused;
        out[i].disabled = s->disabled; out[i].rect = s->rect; out[i].label = s->label;
    }
    return n;
}

void rui_textf(rui_ctx *ctx, const rui_text_style *style, const char *fmt, ...) {
    char small[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(small, sizeof small, fmt, ap); /* NOLINT(clang-analyzer-valist.Uninitialized) */
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof small) { rui_text(ctx, small, style); return; }
    char *big = rui__arena_alloc(&ctx->arena[ctx->cur], (size_t)n + 1);
    if (!big) { rui_text(ctx, small, style); return; } /* truncated rather than dropped */
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap); /* NOLINT(clang-analyzer-valist.Uninitialized): va_start just above */
    va_end(ap);
    rui_text(ctx, big, style);
}

/* ---- input state for custom widgets --------------------------------------------------------------------------- */
void rui_mouse_pos(const rui_ctx *ctx, float *x, float *y) { if (x) *x = ctx->mouse_x; if (y) *y = ctx->mouse_y; }
bool rui_mouse_down(const rui_ctx *ctx, int button) { return button >= 0 && button < 3 && ctx->mouse_down[button]; }
bool rui_drag_delta(const rui_ctx *ctx, rui_id id, float *dx, float *dy) {
    if (!id || ctx->active != id || ctx->held_before != id) return false; /* the press frame moves to the press point */
    if (dx) *dx = ctx->mouse_x - ctx->prev_mouse_x;
    if (dy) *dy = ctx->mouse_y - ctx->prev_mouse_y;
    return true;
}
bool rui_key_pressed(rui_ctx *ctx, rui_key key, int *mods) { return rui__key_pressed(ctx, key, mods); }
rui_id rui_hovered(const rui_ctx *ctx) { return ctx->hovered; }
void rui_frame_size(const rui_ctx *ctx, float *w, float *h, float *s) {
    if (w) *w = ctx->width;
    if (h) *h = ctx->height;
    if (s) *s = ctx->scale;
}
void rui_set_cursor(rui_ctx *ctx, rui_cursor c) { ctx->cursor = (uint8_t)c; }
