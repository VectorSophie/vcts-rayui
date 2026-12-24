/* Typography specimen: the A3V families through RayUI's text pipeline. Weight and width axes of the variable fonts,
 * hierarchy with letter spacing and line height, technical text in the monospace with tabular figures, Korean and
 * Japanese through fallback, symbols, a custom-painted metrics overlay, and runtime replacement of the body face.
 *   specimen [--shot out.png] [--face N]   (N: 0 Mona Sans, 1 Pretendard, 2 the system CJK font) */
#include "rayui.h"
#include "rayui_raylib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    rui_font mona, hubot, martian, chakra, cjk, sys;
    rui_font w[8];             /* Mona 200..900 */
    rui_font body, medium, strong, mono, mono_med, display, brand, score, tnum, wide[3], label;
    int face, face_applied;
    const char *face_path[3];
} spec;

static rui_color col(rui_ctx *c, rui_color_token t) { return rui_get_theme(c)->color[t]; }

static void heading(rui_ctx *c, spec *s, const char *t) {
    rui_spacer(c, rui_fixed(1), rui_fixed(14));
    rui_text(c, t, &(rui_text_style){ .font = s->label, .size = 11, .tracking = 0.06f, .color = col(c, RUI_C_TEXT_FAINT) });
    rui_spacer(c, rui_fixed(1), rui_fixed(6));
}

static void row(rui_ctx *c, const char *caption, rui_font f, float size, float tracking, const char *text) {
    rui_box b = { .dir = RUI_ROW, .w = rui_grow(1), .gap = 16, .align_cross = RUI_ALIGN_CENTER };
    rui_box_begin(c, 0, &b);
    rui_text(c, caption, &(rui_text_style){ .role = RUI_F_MONO, .size = 11, .w = rui_fixed(150), .color = col(c, RUI_C_TEXT_FAINT) });
    rui_text(c, text, &(rui_text_style){ .font = f, .size = size, .tracking = tracking, .w = rui_grow(1), .overflow = RUI_TEXT_ELIDE });
    rui_box_end(c);
}

/* custom painting: baseline, ascent and descent of a 56 px sample, measured from the font */
static void metrics_paint(rui_ctx *c, rui_rect r, void *user) {
    spec *s = user;
    rui_font_metrics m;
    if (!rui_font_get_metrics(c, s->display, 56, &m)) return;
    float base = r.y + 12 + m.ascent;
    rui_color line = col(c, RUI_C_BORDER_STRONG), acc = col(c, RUI_C_ACCENT);
    rui_draw_line(c, r.x, base, r.x + r.w, base, 1, acc);
    rui_draw_line(c, r.x, base - m.ascent, r.x + r.w, base - m.ascent, 1, line);
    rui_draw_line(c, r.x, base - m.descent, r.x + r.w, base - m.descent, 1, line);
    rui_draw_text(c, r.x + 8, r.y + 12, "Hgx 보안", &(rui_text_style){ .font = s->display, .size = 56 });
    char cap[96];
    snprintf(cap, sizeof cap, "ascent %.1f  descent %.1f  upem %.0f", m.ascent, m.descent, m.units_per_em);
    rui_draw_text(c, r.x + r.w - 300, base + 6, cap, &(rui_text_style){ .role = RUI_F_MONO, .size = 11, .color = col(c, RUI_C_TEXT_FAINT) });
}

static void build(rui_ctx *c, void *user) {
    spec *s = user;
    if (s->face != s->face_applied) { /* runtime replacement: every Mona handle switches face, layout follows */
        if (s->face_path[s->face] && rui_font_replace_file(c, s->mona, s->face_path[s->face], 0)) s->face_applied = s->face;
        else s->face = s->face_applied;
    }
    rui_box root = { .dir = RUI_COL, .w = rui_grow(1), .h = rui_grow(1), .bg = col(c, RUI_C_BG) };
    rui_box_begin(c, 0, &root);
    rui_scroll_begin(c, "page", rui_grow(1), rui_grow(1));
    rui_box page = { .dir = RUI_COL, .w = rui_grow(1), .pad_l = 32, .pad_r = 32, .pad_t = 24, .pad_b = 32, .gap = 4 };
    rui_box_begin(c, 0, &page);

    rui_box top = { .dir = RUI_ROW, .w = rui_grow(1), .align_cross = RUI_ALIGN_CENTER, .gap = 12 };
    rui_box_begin(c, 0, &top);
    rui_text(c, "A3V", &(rui_text_style){ .font = s->brand, .size = 17, .tracking = -0.01f });
    rui_text(c, "Typography specimen", &(rui_text_style){ .font = s->display, .size = 22, .w = rui_grow(1) });
    rui_text(c, "Body face", &(rui_text_style){ .size = 12, .color = col(c, RUI_C_TEXT_MUTED) });
    static const char *const faces[] = { "Mona Sans", "Pretendard", "System CJK" };
    rui_segmented(c, "face", faces, s->face_path[2] ? 3 : 2, &s->face);
    rui_box_end(c);

    heading(c, s, "HIERARCHY");
    row(c, "Hubot 600 w112 17", s->brand, 17, -0.01f, "A3V Protection");
    row(c, "Hubot 600 w108 22", s->display, 22, 0, "Protection is active");
    row(c, "Hubot 600 w108 16", s->display, 16, 0, "Recent decisions");
    row(c, "Mona 600 14", s->strong, 14, 0, "Blocked a write to ~/.zshrc");
    row(c, "Mona 400 14 / 1.45", s->body, 14, 0, "A3V checks what coding agents do on this machine and stops the actions your policy forbids.");
    row(c, "Mona 500 12.5", s->medium, 12.5f, 0, "Policy  Activity  Review  Replay");
    row(c, "Mona 400 12", s->body, 12, 0, "Updated 2 minutes ago");
    rui_box sc = { .dir = RUI_ROW, .w = rui_grow(1), .gap = 16, .align_cross = RUI_ALIGN_END };
    rui_box_begin(c, 0, &sc);
    rui_text(c, "Chakra 600 46 -0.02", &(rui_text_style){ .role = RUI_F_MONO, .size = 11, .w = rui_fixed(150), .color = col(c, RUI_C_TEXT_FAINT) });
    rui_text(c, "94", &(rui_text_style){ .font = s->score, .size = 46, .tracking = -0.02f, .line_height = 1.0f });
    rui_text(c, "/ 100", &(rui_text_style){ .font = s->body, .size = 14, .color = col(c, RUI_C_TEXT_MUTED) });
    rui_box_end(c);

    heading(c, s, "WEIGHT AXIS  Mona Sans wght 200-900");
    for (int i = 0; i < 8; i++) {
        char cap[32];
        snprintf(cap, sizeof cap, "wght %d", 200 + i * 100);
        row(c, cap, s->w[i], 18, 0, "Shadow mode would have blocked 3 actions");
    }
    heading(c, s, "WIDTH AXIS  Hubot Sans wdth 75 / 100 / 125");
    row(c, "wdth 75", s->wide[0], 20, 0, "Evidence retained for 30 days");
    row(c, "wdth 100", s->wide[1], 20, 0, "Evidence retained for 30 days");
    row(c, "wdth 125", s->wide[2], 20, 0, "Evidence retained for 30 days");

    heading(c, s, "TECHNICAL TEXT  Martian Mono 400 w100, Mona tnum");
    row(c, "session", s->mono, 12.3f, 0, "ses_01J9Z4K7Q2 · claude-code · engine 2.5.0 · 901e67d494c2");
    row(c, "path", s->mono, 12.3f, 0, "C:\\Users\\dev\\project\\.claude\\settings.json  →  ~/.config/agent/policy.toml");
    row(c, "json", s->mono, 12.3f, 0, "{\"decision\":\"block\",\"rule\":\"secrets.read\",\"score\":0.94,\"shadow\":\"allow\"}");
    row(c, "Mona proportional", s->body, 14, 0, "1,111.10   9,876.54   0.00   41.07");
    row(c, "Mona tnum", s->tnum, 14, 0, "1,111.10   9,876.54   0.00   41.07");
    row(c, "Martian 500", s->mono_med, 12.3f, 0, "BLOCK  ALLOW  SHADOW  REVIEW");

    heading(c, s, "KOREAN, JAPANESE, MIXED  fallback chain: Mona -> Pretendard -> system");
    rui_text(c, "에이전트가 .env 파일의 API 키를 읽으려 했지만 정책 ‘비밀 정보 보호’에 따라 차단했습니다. 같은 세션에서 "
                "쉘 프로필 수정 시도 2건도 함께 기록되었습니다.",
             &(rui_text_style){ .font = s->body, .size = 14, .line_height = 1.6f, .overflow = RUI_TEXT_WRAP, .w = rui_grow(1) });
    rui_spacer(c, rui_fixed(1), rui_fixed(6));
    rui_text(c, "エージェントがシェルプロファイル（~/.bashrc）を書き換えようとしたため、操作を停止しました。",
             &(rui_text_style){ .font = s->body, .size = 14, .line_height = 1.6f, .overflow = RUI_TEXT_WRAP, .w = rui_grow(1) });
    rui_spacer(c, rui_fixed(1), rui_fixed(6));
    row(c, "mixed", s->body, 14, 0, "Blocked: rm -rf ~/.ssh (정책: 파일 보호) → 검토 대기 · ブロック済み");
    row(c, "symbols", s->body, 14, 0, "→ ← ↑ ↓ ✓ ✕ ⚠ ● ○ ◆ ▲ … · — “quotes” ‘single’ ©");

    heading(c, s, "LETTER SPACING AND LINE HEIGHT");
    row(c, "label +0.06em", s->label, 11, 0.06f, "CHECKS ACTIVE");
    row(c, "brand -0.01em", s->brand, 17, -0.01f, "A3V Protection");
    rui_text(c, "Line height 1.45: decisions are recorded with the rule that matched, the evidence the detector used, and what "
                "shadow mode would have decided, so a block can be explained after the fact.",
             &(rui_text_style){ .font = s->body, .size = 14, .line_height = 1.45f, .overflow = RUI_TEXT_WRAP, .w = rui_fixed(560) });

    heading(c, s, "METRICS  custom-painted from rui_font_get_metrics");
    rui_custom(c, rui_grow(1), rui_fixed(96), metrics_paint, s);

    heading(c, s, "TEXT ENGINE");
    rui_stats st = rui_get_stats(c);
    rui_textf(c, &(rui_text_style){ .role = RUI_F_MONO, .size = 11, .color = col(c, RUI_C_TEXT_MUTED) },
              "atlas %ux%u  sprites %u  shaped %llu hits / %llu misses  HarfBuzz heap %.0f KiB  context %.2f MiB",
              st.atlas_size, st.atlas_size, st.glyphs_cached, (unsigned long long)st.shape_hits,
              (unsigned long long)st.shape_misses, (double)st.text_heap_bytes / 1024.0, (double)st.bytes_reserved / 1048576.0);

    rui_box_end(c);
    rui_scroll_end(c);
    rui_box_end(c);
}

static rui_font var(rui_ctx *c, rui_font base, float wght, float wdth) {
    rui_font_axis ax[2] = { { RUI_AXIS_WEIGHT, wght }, { RUI_AXIS_WIDTH, wdth } };
    return rui_font_variant(c, base, ax, wdth > 0 ? 2 : 1, NULL);
}

int main(int argc, char **argv) {
    const char *shot = NULL;
    spec s;
    memset(&s, 0, sizeof s);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
        else if (!strcmp(argv[i], "--face") && i + 1 < argc) s.face = atoi(argv[++i]) % 3;
    }
    rui_ctx *c = rui_create(NULL);
    if (!c) return 1;
    s.mona = rui_font_add_file(c, RAYUI_FONT_DIR "/MonaSans-Variable.ttf", 0);
    s.hubot = rui_font_add_file(c, RAYUI_FONT_DIR "/HubotSans-Variable.ttf", 0);
    s.martian = rui_font_add_file(c, RAYUI_FONT_DIR "/MartianMono-Variable.ttf", 0);
    s.chakra = rui_font_add_file(c, RAYUI_FONT_DIR "/ChakraPetch-SemiBold.ttf", 0);
    s.cjk = rui_font_add_file(c, RAYUI_FONT_DIR "/Pretendard-Regular.otf", 0);
    if (s.mona == RUI_NO_FONT || s.hubot == RUI_NO_FONT || s.martian == RUI_NO_FONT || s.chakra == RUI_NO_FONT) {
        fprintf(stderr, "fonts missing in %s\n", RAYUI_FONT_DIR);
        return 1;
    }
    s.sys = rui_font_add_system_fallback(c); /* Han and anything Pretendard lacks */
    if (s.cjk != RUI_NO_FONT && s.sys != RUI_NO_FONT) rui_font_set_fallback(c, s.cjk, s.sys);
    rui_font fb = s.cjk != RUI_NO_FONT ? s.cjk : s.sys;
    if (fb != RUI_NO_FONT) rui_font_set_fallback(c, s.mona, fb); /* variants inherit the base's fallback */
    if (fb != RUI_NO_FONT) rui_font_set_fallback(c, s.hubot, fb);
    if (fb != RUI_NO_FONT) rui_font_set_fallback(c, s.martian, fb);
    for (int i = 0; i < 8; i++) s.w[i] = var(c, s.mona, (float)(200 + i * 100), 0);
    s.body = s.w[2]; s.medium = var(c, s.mona, 500, 0); s.strong = s.w[4]; s.label = s.medium;
    s.tnum = rui_font_variant(c, s.body, NULL, 0, "tnum");
    s.display = var(c, s.hubot, 600, 108); s.brand = var(c, s.hubot, 600, 112);
    for (int i = 0; i < 3; i++) s.wide[i] = var(c, s.hubot, 600, 75.0f + 25.0f * (float)i);
    s.mono = var(c, s.martian, 400, 100); s.mono_med = var(c, s.martian, 500, 100);
    s.score = s.chakra;
    if (fb != RUI_NO_FONT) rui_font_set_fallback(c, s.chakra, s.mono);
    s.face_path[0] = RAYUI_FONT_DIR "/MonaSans-Variable.ttf";
    s.face_path[1] = RAYUI_FONT_DIR "/Pretendard-Regular.otf";
    s.face_path[2] = NULL;
#if defined(_WIN32)
    s.face_path[2] = "C:\\Windows\\Fonts\\malgun.ttf";
#elif defined(__linux__)
    s.face_path[2] = "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc";
#endif
    { FILE *f = s.face_path[2] ? fopen(s.face_path[2], "rb") : NULL; if (f) fclose(f); else s.face_path[2] = NULL; }
    if (s.face == 2 && !s.face_path[2]) s.face = 0;
    rui_theme t = rui_theme_dark();
    t.font[RUI_F_BODY] = s.body; t.font[RUI_F_STRONG] = s.strong; t.font[RUI_F_MONO] = s.mono; t.font[RUI_F_DISPLAY] = s.display;
    rui_set_theme(c, &t);
    if (!rui_window_open(c, &(rui_window_desc){ .title = "RayUI typography specimen", .width = 1100, .height = shot ? 1720 : 900 })) return 1;
    int rc = 0;
    if (shot) { if (!rui_window_screenshot(c, build, &s, shot)) { fprintf(stderr, "screenshot failed\n"); rc = 1; } }
    else rui_window_run(c, build, &s);
    rui_window_close(c);
    rui_destroy(c);
    return rc;
}
