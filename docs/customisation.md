# Customisation

The library ships restrained defaults so a program looks reasonable before it decides anything. Every visual choice
can be changed without changing the library: tokens, component styles, fonts, and drawing of your own.

![Defaults and an application's own styles](images/looks.png)

`examples/looks.c` draws the same panel twice: with the defaults, and inside a scope that replaces every style the
panel uses.

## Tokens

`rui_theme` holds the palette (21 colours: background, surfaces, borders, three text levels, accent, focus, status
colours, shadow), the four default font roles (body, strong, mono, display), the body, small and title sizes, line
height, row and control heights, padding, gap, the two radii, the icon size and the motion length. Start from
`rui_theme_dark()` or `rui_theme_light()`, change what you need, and call `rui_set_theme`: it re-derives every
component style from the tokens.

## Component styles

Each kind of component has a `rui_style`:

| Field | Meaning |
|---|---|
| `normal`, `hover`, `active`, `selected`, `disabled` | Background, foreground and border colours per state (alpha 0: not drawn) |
| `accent` | A secondary part: switch track and knob when on, checkbox fill, progress fill, scrollbar thumb, input selection |
| `radius`, `border_w` | Corners and border |
| `pad_x`, `pad_y`, `height`, `gap` | Geometry (`height` 0: fit the content) |
| `font`, `font_role`, `font_size`, `tracking` | Text (`RUI_NO_FONT` and 0 mean the theme's) |
| `icon_size`, `align` | Icon size; content alignment along the main axis |
| `shadow`, `shadow_blur`, `shadow_y` | Drop shadow (popups, tooltips) |
| `label` | A toggle's or checkbox's label colour |

| Style id | Component |
|---|---|
| `BUTTON`, `BUTTON_PRIMARY`, `BUTTON_GHOST`, `BUTTON_DANGER` | Buttons by kind |
| `INPUT` | Text fields (accent: selection; `accent.fg`: placeholder) |
| `TOGGLE`, `CHECKBOX` | Switch track and knob; checkbox box and check |
| `SEGMENTED`, `SEGMENT` | The group, and each option |
| `LIST_ROW`, `TABLE_HEADER`, `TABLE_ROW` | Rows and headers |
| `POPUP`, `MENU_ITEM`, `TOOLTIP` | Floating panels and their items |
| `BADGE`, `PROGRESS`, `SCROLLBAR` | Status and progress |
| `LINK`, `DETAILS`, `SECTION`, `SEPARATOR`, `FOCUS` | Links, disclosure summaries, captions, rules, the focus ring |

Three scopes, innermost first:

```c
/* one call */
rui_style danger = *rui_get_style(ui, RUI_STYLE_BUTTON_DANGER);
danger.radius = 0;
rui_button_ex(ui, "Delete", &(rui_button_opts){ .kind = RUI_BUTTON_DANGER, .style = &danger });

/* a subtree: every table row built inside */
rui_style dense = *rui_get_style(ui, RUI_STYLE_TABLE_ROW);
dense.pad_y = 4;
rui_push_style(ui, RUI_STYLE_TABLE_ROW, &dense);
build_log_table(ui);
rui_pop_style(ui);

/* everywhere, until the theme is set again */
rui_style link = *rui_get_style(ui, RUI_STYLE_LINK);
link.border_w = 0; /* no underline on hover */
rui_set_style(ui, RUI_STYLE_LINK, &link);
```

Pushed styles are copied and popped automatically at the end of the frame if left on the stack.

## Fonts and text

Load any TrueType or OpenType file and make as many instances as the design uses:

```c
rui_font mona = rui_font_add_file(ui, "MonaSans-Variable.ttf", 0);
rui_font label = rui_font_variant(ui, mona, (rui_font_axis[]){ { RUI_AXIS_WEIGHT, 500 }, { RUI_AXIS_WIDTH, 90 } }, 2, NULL);
rui_font figures = rui_font_variant(ui, mona, &(rui_font_axis){ RUI_AXIS_WEIGHT, 400 }, 1, "tnum");
rui_text(ui, "CHECKS ACTIVE", &(rui_text_style){ .font = label, .size = 11, .tracking = 0.06f });
```

Styles take a font too, so a whole component kind can use a different family. Fallback chains cover other scripts;
`rui_font_replace_file` swaps a face at runtime (a user font setting). [typography.md](typography.md) describes the
pipeline.

## Boxes

Containers carry their own decoration: background, border (all sides or `border_sides`), radius, padding, gap,
alignment, clipping, scrolling, and a drop shadow (`shadow`, `shadow_blur`, `shadow_y`). Layout sizes are fixed, fit,
grow by weight, or a percentage, with optional minimum and maximum.

## Your own widgets

A widget is a box with an id. `RUI_BOX_HIT` makes it interactive and `RUI_BOX_FOCUSABLE` puts it in the Tab order:

```c
rui_id id = rui_id_str(ui, "swatch");
rui_interaction in = rui_interact(ui, id);   /* resolved against the frame that was on screen */
rui_box_begin(ui, id, &(rui_box){ .w = rui_fixed(24), .h = rui_fixed(24), .radius = 12, .bg = colour,
                                  .border = in.hovered ? ring : (rui_color){ 0 }, .border_w = 2,
                                  .flags = RUI_BOX_HIT | RUI_BOX_FOCUSABLE });
rui_box_end(ui);
if (in.activated) pick(colour);
```

Also available: `rui_drag_delta` (movement while the widget is held), `rui_mouse_pos`, `rui_mouse_down`,
`rui_key_pressed`, `rui_hovered`, `rui_set_cursor` (text, pointer, resize), `rui_get_rect` (any box with an id),
`rui_frame_size` (for narrow layouts), and retained per-id state through the widgets that need it.

## Drawing

`rui_custom` reserves a box and calls a paint function after layout with the box's rectangle:

| Call | Draws |
|---|---|
| `rui_draw_rect`, `rui_draw_rect_lines` | Filled or outlined rectangles with rounded corners |
| `rui_draw_line`, `rui_draw_polyline` | Anti-aliased lines with mitred joints |
| `rui_draw_area`, `rui_draw_convex` | A filled area under a polyline; a convex polygon |
| `rui_draw_text`, `rui_draw_icon` | Text in any style; an icon in any colour |
| `rui_draw_image`, `rui_image` | Part of an application texture; a texture as a layout leaf |
| `rui_draw_callback` | A callback into the backend's own drawing (with raylib: any raylib call), clipped to the box |

Everything is clipped to the box. Paths and textures become triangle commands; the rest stays in the single quad
batch.

## Icons

Built-in icons cover common controls. `rui_icon_svg` registers application icons from SVG markup (paths with every
command, rectangles, circles, ellipses, lines, polylines and polygons; stroke or fill), drawn with round caps and
joins at any size and colour, so an application keeps its own icon set.
