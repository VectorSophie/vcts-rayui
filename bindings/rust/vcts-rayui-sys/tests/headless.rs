//! Builds frames without a window: context lifetime, a button activated by synthetic input, stats and frame skipping.
use core::ptr;
use vcts_rayui_sys::*;

fn frame(ctx: *mut rui_ctx, t: &mut f64, clicked: &mut u32) -> rui_frame_result {
    *t += 1.0 / 60.0;
    unsafe {
        rui_begin_frame(ctx, 300.0, 200.0, 1.0, *t);
        let mut b: rui_box = core::mem::zeroed();
        b.dir = RUI_COL as u8;
        b.pad_l = 10.0;
        b.pad_t = 10.0;
        rui_box_begin(ctx, 0, &b);
        if rui_button(ctx, b"Press\0".as_ptr().cast()) {
            *clicked += 1;
        }
        rui_box_end(ctx);
        rui_end_frame(ctx)
    }
}

#[test]
fn button_click_and_frame_skip() {
    unsafe {
        let ctx = rui_create(ptr::null());
        assert!(!ctx.is_null());
        let (mut t, mut clicked) = (0.0, 0u32);
        let first = frame(ctx, &mut t, &mut clicked);
        assert!(first.changed);
        for _ in 0..4 {
            frame(ctx, &mut t, &mut clicked);
        }
        let idle = frame(ctx, &mut t, &mut clicked);
        assert!(
            !idle.changed,
            "an unchanged frame must not ask for a redraw"
        );

        let mut r = rui_rect {
            x: 0.0,
            y: 0.0,
            w: 0.0,
            h: 0.0,
        };
        let id = rui_id_str(ctx, b"Press\0".as_ptr().cast());
        assert!(rui_get_rect(ctx, id, &mut r));
        rui_input_mouse_move(ctx, r.x + 2.0, r.y + 2.0);
        rui_input_mouse_button(ctx, RUI_MOUSE_LEFT as i32, true);
        rui_input_mouse_button(ctx, RUI_MOUSE_LEFT as i32, false);
        frame(ctx, &mut t, &mut clicked);
        assert_eq!(clicked, 1);

        let st = rui_get_stats(ctx);
        assert!(st.nodes > 0 && st.quads > 0);
        assert!(st.bytes_reserved > 1 << 20);
        rui_destroy(ctx);
    }
}

#[test]
fn size_helpers_match_c() {
    assert_eq!(rui_fixed(12.0).kind, RUI_SIZE_FIXED as u8);
    assert_eq!(rui_grow(0.0).value, 1.0);
    assert_eq!(rui_rgb(0x3D7EFF).b, 0xFF);
}
