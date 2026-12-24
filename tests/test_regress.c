/* Regression tests for defects found in review. White-box: includes internal.h to inspect nodes, quads and sprites.
 * Each test names the defect it guards against. Run it under the sanitizer build too (CI does). */
#include "internal.h"
#include "sample_ui.h"
#include "test_util.h"
#include "swr.h"

#include <stdlib.h>
#include <string.h>

int t_checks, t_failed;
static double T;
static void begin(rui_ctx *c, float w, float h, float s) { T += 1.0 / 60; rui_begin_frame(c, w, h, s, T); }

static rui_ctx *mk(rui_config *cfg) {
    rui_ctx *c = rui_create(cfg);
    if (!c || !sample_fonts(c, NULL)) { fprintf(stderr, "setup failed\n"); exit(2); }
    return c;
}

/* id scopes deeper than the stack read past it (UBSan: index 39 out of bounds) */
static void id_stack_overflow(void) {
    rui_ctx *c = mk(NULL);
    begin(c, 400, 300, 1);
    for (int i = 0; i < 40; i++) rui_push_id(c, (rui_id)(1234 + i));
    rui_id a = rui_id_str(c, "x");
    for (int i = 0; i < 40; i++) rui_pop_id(c);
    rui_id b = rui_id_str(c, "x");
    CHECK(a != 0 && b != 0 && a != b);
    CHECK(c->id_depth == 0);
    rui_end_frame(c);
    rui_destroy(c);
}

/* text field with an exhausted frame arena measured its caret offsets in "" (ASan: global-buffer-overflow) */
static void input_with_full_arena(void) {
    rui_config cfg = rui_config_default();
    cfg.frame_arena_bytes = 64;
    rui_ctx *c = mk(&cfg);
    char buf[256];
    memset(buf, 'a', 200);
    buf[200] = 0;
    for (int f = 0; f < 4; f++) {
        begin(c, 400, 300, 1);
        if (f == 1) rui_set_focus(c, rui_id_str(c, "in"));
        char filler[100];
        memset(filler, 'z', 99);
        filler[99] = 0;
        rui_text(c, filler, NULL);
        rui_text_input(c, "in", buf, sizeof buf, NULL);
        rui_end_frame(c);
    }
    CHECK(rui_get_stats(c).arena_overflows > 0);
    rui_destroy(c);
}

/* at the node limit the text field wrote its caret onto the previous label */
static void input_at_node_limit(void) {
    rui_config cfg = rui_config_default();
    cfg.max_nodes = 16;
    rui_ctx *c = mk(&cfg);
    char *buf = malloc(4000);
    memset(buf, 'a', 3000);
    buf[3000] = 0;
    for (int f = 0; f < 4; f++) {
        begin(c, 400, 300, 1);
        if (f == 1) rui_set_focus(c, rui_id_str(c, "in"));
        for (int i = 0; i < 14; i++) rui_text(c, "hi", NULL);
        rui_text(c, "x", NULL);
        rui_text_input(c, "in", buf, 4000, NULL);
        for (uint32_t k = 0; k < c->node_count; k++)
            if (c->nodes[k].kind == RUI_NODE_TEXT) CHECKF(c->nodes[k].caret < (int32_t)c->nodes[k].text_len + 1, "node %u caret %d len %u", k, c->nodes[k].caret, c->nodes[k].text_len);
        rui_end_frame(c);
    }
    rui_destroy(c);
    free(buf);
}

/* nine-slice quads must sample inside their sprite: shadows at scale 4 and radii beyond the sprite limit did not */
static void check_quads_inside_atlas(rui_ctx *c, const char *what) {
    for (uint32_t i = 0; i < c->quad_count; i++) {
        const rui_quad *q = &c->quads[i];
        CHECKF(q->u1 <= c->atlas_size && q->v1 <= c->atlas_size && q->u0 <= q->u1 && q->v0 <= q->v1,
               "%s: quad %u samples u %u..%u v %u..%u in a %u atlas", what, i, q->u0, q->u1, q->v0, q->v1, c->atlas_size);
    }
}
static int sprite_extent_ok(rui_ctx *c, unsigned kind) {
    /* every quad that starts inside a sprite of this kind must end inside it */
    int bad = 0;
    for (uint32_t s = 0; s <= c->sprite_mask; s++) {
        const rui_sprite *sp = &c->sprites[s];
        if (!sp->key || (sp->key >> 60) != kind) continue;
        for (uint32_t i = 0; i < c->quad_count; i++) {
            const rui_quad *q = &c->quads[i];
            if (q->u0 >= sp->x && q->u0 < sp->x + sp->w && q->v0 >= sp->y && q->v0 < sp->y + sp->h)
                if (q->u1 > sp->x + sp->w || q->v1 > sp->y + sp->h) bad++;
        }
    }
    return bad;
}
static void nine_slice_bounds(void) {
    rui_ctx *c = mk(NULL);
    begin(c, 400, 300, 4);
    rui_box b;
    memset(&b, 0, sizeof b);
    b.w = rui_fixed(100); b.h = rui_fixed(80); b.flags = RUI_BOX_SHADOW; b.radius = 2; b.bg = (rui_color){ 255, 255, 255, 255 };
    rui_box_begin(c, 0, &b); rui_box_end(c);
    rui_end_frame(c);
    check_quads_inside_atlas(c, "shadow at scale 4");
    CHECK(sprite_extent_ok(c, RUI_SPR_SHADOW) == 0);
    begin(c, 400, 300, 1);
    memset(&b, 0, sizeof b);
    b.w = rui_fixed(390); b.h = rui_fixed(290); b.radius = 140; b.bg = (rui_color){ 255, 255, 255, 255 };
    b.border = (rui_color){ 0, 0, 0, 255 }; b.border_w = 90;
    rui_box_begin(c, 0, &b); rui_box_end(c);
    rui_end_frame(c);
    check_quads_inside_atlas(c, "radius 140");
    CHECK(sprite_extent_ok(c, RUI_SPR_FILL) == 0);
    CHECK(sprite_extent_ok(c, RUI_SPR_RING) == 0);
    rui_destroy(c);
}

/* lead bytes F5..FF must decode as U+FFFD */
static void utf8_invalid_leads(void) {
    const char a[] = "\xF8\x88\x80\x80", b[] = "\xFF\xBF\xBF", d[] = "\xF4\x8F\xBF\xBF";
    size_t i = 0;
    CHECK(rui__utf8_decode(a, 4, &i) == 0xFFFD);
    i = 0;
    CHECK(rui__utf8_decode(b, 3, &i) == 0xFFFD);
    i = 0;
    CHECK(rui__utf8_decode(d, 4, &i) == 0x10FFFF);
}

/* lists nested deeper than 4 unbalanced the box stack */
static void deep_list_nesting(void) {
    rui_ctx *c = mk(NULL);
    begin(c, 400, 300, 1);
    int f, l;
    char name[16];
    for (int d = 0; d < 6; d++) {
        snprintf(name, sizeof name, "l%d", d);
        rui_list_begin(c, name, &(rui_list_opts){ .count = 3, .row_height = 20, .h = rui_fixed(100) }, &f, &l);
        rui_list_row_begin(c, 0);
    }
    for (int d = 0; d < 6; d++) { rui_list_row_end(c); rui_list_end(c); }
    CHECKF(c->parent_depth == 1, "depth %d after balanced nesting", c->parent_depth);
    rui_end_frame(c);
    rui_destroy(c);
}

/* a dropped box left a stale parent: later widgets wrote their role onto an unrelated node */
static void dropped_box_parent(void) {
    rui_config cfg = rui_config_default();
    cfg.max_nodes = 16;
    rui_ctx *c = mk(&cfg);
    begin(c, 400, 300, 1);
    rui_box_begin(c, rui_id_str(c, "keep"), &(rui_box){ .flags = RUI_BOX_HIT });
    rui_box_end(c);
    for (int i = 0; i < 20; i++) rui_text(c, "fill", NULL);
    rui_button(c, "late"); /* dropped: must not label "keep" */
    for (uint32_t k = 0; k < c->node_count; k++) CHECK(c->nodes[k].role != RUI_ROLE_BUTTON);
    rui_end_frame(c);
    rui_destroy(c);
}

/* closing an inner popup reset the layer to 0, so the outer popup's later open/close acted on the wrong depth */
typedef struct { int phase; } pstate;
static void build_popups(rui_ctx *c, void *u) {
    pstate *s = u;
    if (s->phase == 0) { rui_popup_open(c, "outer", (rui_rect){ 10, 10, 10, 10 }); }
    if (rui_popup_begin(c, "outer", rui_fixed(150))) {
        if (s->phase == 1) rui_popup_open(c, "inner", (rui_rect){ 20, 20, 10, 10 });
        if (rui_popup_begin(c, "inner", rui_fixed(120))) { rui_text(c, "inner", NULL); rui_popup_end(c); }
        if (s->phase == 2) rui_popup_open(c, "second", (rui_rect){ 30, 30, 10, 10 }); /* from the outer body: replaces inner */
        rui_popup_end(c);
    }
    if (rui_popup_begin(c, "second", rui_fixed(120))) { rui_text(c, "second", NULL); rui_popup_end(c); }
}
static void nested_popup_layers(void) {
    rui_ctx *c = mk(NULL);
    pstate s = { 0 };
    for (s.phase = 0; s.phase < 3; s.phase++) { begin(c, 400, 300, 1); build_popups(c, &s); rui_end_frame(c); }
    CHECKF(c->popup_n == 2 && rui_popup_is_open(c, "outer") && rui_popup_is_open(c, "second"), "popup_n %d", c->popup_n);
    rui_destroy(c);
}

/* absurd sizes and scales must not overflow pixel math */
static void absurd_sizes(void) {
    rui_ctx *c = mk(NULL);
    const float scales[] = { 0.0f, -1.0f, 1e9f, NAN };
    for (int i = 0; i < 4; i++) {
        begin(c, i == 2 ? 1e12f : 400, i == 3 ? NAN : 300, scales[i]);
        rui_box_begin(c, 0, &(rui_box){ .w = rui_fixed(1e20f), .h = rui_fixed(50), .bg = (rui_color){ 1, 2, 3, 255 }, .radius = 1e9f });
        rui_text(c, "x", NULL);
        rui_box_end(c);
        rui_end_frame(c);
        check_quads_inside_atlas(c, "absurd");
    }
    rui_destroy(c);
}

/* a flood of keys must not evict a queued click */
static void keys_do_not_evict_clicks(void) {
    rui_ctx *c = mk(NULL);
    rui_input_mouse_move(c, 5, 5);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, true);
    rui_input_mouse_button(c, RUI_MOUSE_LEFT, false);
    for (int i = 0; i < 2000; i++) rui_input_key(c, RUI_KEY_DOWN, 0, true, false);
    int buttons = 0;
    for (uint32_t k = 0; k < c->event_count; k++) buttons += c->events[k].type == RUI_EV_BUTTON;
    CHECKF(buttons == 2, "%d button events kept", buttons);
    rui_destroy(c);
}

/* the reference renderer blended pixels on an edge shared by two triangles twice, so translucent areas built from
 * several triangles showed seams the GPU does not draw (found comparing against a real GPU on Windows) */
static void seam_paint(rui_ctx *c, rui_rect r, void *u) {
    (void)u;
    float area[8] = { r.x, r.y + 40, r.x + 40, r.y + 10, r.x + 80, r.y + 30, r.x + 120, r.y };
    rui_draw_area(c, area, 4, r.y + 80, (rui_color){ 220, 60, 60, 160 });
}
static void reference_has_no_seams(void) {
    rui_ctx *c = mk(NULL);
    begin(c, 200, 120, 1);
    rui_custom(c, rui_fixed(160), rui_fixed(100), seam_paint, NULL);
    rui_end_frame(c);
    swr_image img = { 0 };
    swr_render(&img, rui_get_draw_list(c));
    const uint8_t *row = img.rgba + (size_t)70 * (size_t)img.w * 4; /* a row below every vertex: fully inside */
    int odd = 0;
    for (int x = 4; x < 116; x++) odd += memcmp(row + x * 4, row + 4 * 4, 3) != 0;
    CHECKF(odd == 0, "%d pixels of a uniform area differ from their neighbours", odd);
    swr_free(&img);
    rui_destroy(c);
}

int main(void) {
    RUN(id_stack_overflow);
    RUN(input_with_full_arena);
    RUN(input_at_node_limit);
    RUN(nine_slice_bounds);
    RUN(utf8_invalid_leads);
    RUN(deep_list_nesting);
    RUN(dropped_box_parent);
    RUN(nested_popup_layers);
    RUN(absurd_sizes);
    RUN(keys_do_not_evict_clicks);
    RUN(reference_has_no_seams);
    printf("%d checks, %d failed\n", t_checks, t_failed);
    return t_failed ? 1 : 0;
}
