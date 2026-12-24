//! Headless frames through the safe wrapper: fonts and variants, containers, tables, custom painting, text
//! buffers, strings that must outlive the build closure, and panics.
use std::cell::Cell;
use std::rc::Rc;
use vcts_rayui::*;

fn font_dir() -> std::path::PathBuf {
    std::path::PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../build-rel/fonts")
}

fn ui_with_fonts() -> Option<(Ui, Font)> {
    let mut ui = Ui::new().unwrap();
    let mona = ui.font_file(font_dir().join("MonaSans-Variable.ttf"))?;
    let body = ui
        .font_variant(mona, &[(axis::WEIGHT, 400.0)], None)
        .unwrap();
    let mut t = ui.theme();
    t.font[0] = body.0;
    ui.set_theme(&t);
    Some((ui, body))
}

#[test]
fn builds_frames_with_tables_painting_and_inputs() {
    let Some((mut ui, body)) = ui_with_fonts() else {
        eprintln!("fonts not built; skipping");
        return;
    };
    let bold = ui
        .font_variant(body, &[(axis::WEIGHT, 700.0)], Some("tnum"))
        .unwrap();
    assert_ne!(bold, body);
    let painted = Rc::new(Cell::new(0));
    let mut state = TableState::new();
    let mut buf = TextBuf::new(64);
    buf.set("needle");
    let mut open = true;
    let mut seg = 1usize;
    let long = "x".repeat(100_000); // larger than an arena chunk
    for frame in 0..3 {
        let p = painted.clone();
        let data = [0.0f32, 10.0, 50.0, 2.0, 100.0, 30.0];
        ui.frame(800.0, 600.0, 1.0, frame as f64 / 60.0, |f| {
            f.col(
                Boxed::col().w(grow(1.0)).h(grow(1.0)).pad(8.0).gap(4.0),
                |f| {
                    f.text("Protection", Text::new().font(bold).size(20.0));
                    f.text(&long, Text::new().w(fixed(300.0)));
                    f.text_input("filter", &mut buf, "Filter", None);
                    f.segmented("view", &["All", "Blocked", "Held"], &mut seg);
                    f.details("why", &mut open, |f| f.label("No sign."));
                    let cols = [
                        Column::new("Session", fixed(160.0)).sortable(),
                        Column::new("Events", grow(1.0)).right(),
                    ];
                    f.table(
                        "t",
                        &cols,
                        1000,
                        28.0,
                        Some(fixed(200.0)),
                        &mut state,
                        |t, range| {
                            for i in range {
                                let label = format!("ses_{i:04}");
                                t.row(i, |r| {
                                    r.cell(|f| f.text(&label, Text::new().role(Role::Mono)));
                                    r.cell(|f| f.label(&i.to_string()));
                                });
                            }
                        },
                    );
                    f.custom(fixed(120.0), fixed(40.0), move |pt, r| {
                        p.set(p.get() + 1);
                        let xy: Vec<f32> = data
                            .chunks(2)
                            .flat_map(|c| [r.x + c[0], r.y + c[1]])
                            .collect();
                        pt.polyline(&xy, 1.5, rgb(0x3d85ff));
                    });
                },
            );
        });
    }
    assert!(painted.get() >= 1, "paint closure ran");
    // labels set during the build are read after it: the arena kept them alive
    let sem = ui.semantics();
    assert!(
        sem.iter().any(|(l, _)| l == "Blocked"),
        "{:?}",
        sem.iter().map(|s| &s.0).collect::<Vec<_>>()
    );
    assert!(sem.iter().any(|(l, _)| l == "ses_0003"));
    assert_eq!(buf.as_str(), "needle");
    let st = ui.stats();
    assert!(st.vertices > 0 && st.nodes > 20);
}

#[test]
fn a_panic_in_a_headless_build_propagates_and_the_context_survives() {
    let mut ui = Ui::new().unwrap();
    let r = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        ui.frame(100.0, 100.0, 1.0, 0.0, |f| {
            f.col(Boxed::col(), |_| panic!("boom"));
        })
    }));
    assert!(r.is_err());
    // the next frame starts clean (the C core resets its parent stack each frame)
    ui.frame(100.0, 100.0, 1.0, 0.1, |f| f.label("ok"));
}

#[test]
fn text_buffers_keep_whole_characters() {
    let mut b = TextBuf::new(6);
    b.set("한글"); // 6 bytes: only one character fits with the NUL
    assert_eq!(b.as_str(), "한");
    b.clear();
    assert_eq!(b.as_str(), "");
}
