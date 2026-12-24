//! The README's minimal program. `cargo run --example hello -- <path to MonaSans-Variable.ttf>`
use vcts_rayui::*;

fn main() -> Result<(), Error> {
    let path = std::env::args()
        .nth(1)
        .unwrap_or_else(|| "MonaSans-Variable.ttf".into());
    let mut ui = Ui::new()?;
    let mona = ui.font_file(&path).expect("font");
    let body = ui
        .font_variant(mona, &[(axis::WEIGHT, 400.0)], None)
        .unwrap();
    let mut t = ui.theme();
    t.font[0] = body.0;
    ui.set_theme(&t);
    ui.open_window(&WindowDesc {
        title: "Demo".into(),
        width: 360,
        height: 240,
        ..Default::default()
    })?;
    let (mut count, mut armed) = (0, false);
    ui.run(|f| {
        f.col(
            Boxed::col().w(grow(1.0)).h(grow(1.0)).pad(16.0).gap(8.0),
            |f| {
                f.text("Hello", Text::new().role(Role::Strong).size(15.0));
                if f.button("Count") {
                    count += 1;
                }
                f.label(&format!("pressed {count} times"));
                f.toggle("Armed", &mut armed);
            },
        );
    });
    Ok(())
}
