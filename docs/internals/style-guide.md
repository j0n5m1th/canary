# Canary style guide

The Canary brand, and the palette shared by the board's dashboard and the
public site (`site/`). Canary Yellow is the primary color: it is the bird's
color, the accent for links, buttons and the active state, and the board's
"good/active" signal.

## Brand

- **Name:** Canary. The product is named Canary everywhere user-facing.
- **Mark:** [img/logo.svg](../../img/logo.svg) is the bird alone, transparent
  background. It is the site's favicon and header mark.
- **Lockups:** none are kept in the repo; the bird alone is the only mark.
- **Primary color:** Canary Yellow, `#FFEF00`
  ([Figma reference](https://www.figma.com/colors/canary-yellow/)).
- The firmware's default accent is this color (`kDefaultBase` in
  `src/widgets/accent_color.h`). A robot can override it over NT4 with
  `/Canary/AccentColor`; the darker and lighter shades are derived from
  whichever accent is set (docs/nt4-api.md, "Shades").

## File names

One case per layer, so a name tells you what kind of file you are looking at:

- **Source is snake_case**: every `.c`/`.h`/`.cpp` in `src/`, `tests/`,
  `tools/` and `src/boards/` (`lv_can_status.cpp`, `page_def_json.c`). Class
  names inside stay PascalCase (`LVCanStatus`); the file does not copy them.
- **Built-in page assets are named by their key**: `src/pages/builtin/<Key>.json`
  — a displayed page's key is its label (`Overview.json`, `Pre-Match.json`,
  `SafeAreaCalib.json`), the hidden engineering page's is its lowercase id
  (`diagnostics.json`). They are page content, not code; the file's stem *is*
  the page key, and `scripts/gen-builtin-pages.py` fails if the JSON's `key`
  member disagrees. Table order comes from `src/pages/builtin/pages.json`.

## Palette

| Role | Hex | Used on the site for |
| --- | --- | --- |
| Background | `#1b1b1d` | Page background |
| Surface | `#242526` | Navbar / sidebar panels |
| Text — primary | `#e3e3e3` | Headings, nav text |
| Text — secondary | `#999999` | Body paragraph text |
| Accent (Canary Yellow, primary) | `#ffef00` | Links, active nav item, buttons, brand color |
| Accent — darker | `#ccc000` | Pressed / selected state of the accent (the firmware's `c - c/5` shade) |
| Accent — lighter | `#fff233` | Hover / tap-flash state of the accent (the firmware's `c + (255-c)/5` shade) |
| Danger | `#fa383e` | Error states |
| Warning | `#ffba00` | Warning states. Close in hue to Canary Yellow, so never use it beside the accent to mean "good" |
| Info | `#54c7ec` | Info states, focus outlines |
| Divider | `#444950` | Table-of-contents / hairline borders |

## Mapping onto the LVKeyValue dashboard

The dashboard is a column of key/value rows (`ID / USB IP`, `NT4 Status`,
`IsRedAlliance`, etc.) — the closest analog on the site is a
sidebar nav list, where the label is quieter than the active/highlighted
value. That suggests:

| Dashboard element | Color | Rationale |
| --- | --- | --- |
| Screen background | Background `#1b1b1d` | Matches the site's page background |
| Key label (e.g. `"StationNumber"`) | Text — secondary `#999999` | A label is metadata, not the content itself — same relationship as the site's muted body text vs. its headings |
| Value text (string/int/double) | Text — primary `#e3e3e3` | The actual data is the point of the row; give it the brighter of the two text tones |
| Boolean value = `true` | Accent `#ffef00` | The brand's one signature color — reserved for the "good/active" state, same role it plays for an active nav item |
| Boolean value = `false` | Danger `#fa383e` | Site-defined error red, for the "off/inactive" state |

The Tier 1 widget rollout (`LVBarGauge`, `LVRadialGauge`, `LVMatchTime`,
`LVColorView` — see `src/widgets/`) puts the remaining four colors to
use:

| Widget element | Color | Rationale |
| --- | --- | --- |
| Every widget's widget background, including `LVKeyValue`/`LVBooleanBox` | Surface `#242526` | A raised panel giving every widget on the dashboard a consistent look and a clear visual boundary versus its neighbors |
| `LVBarGauge`/`LVRadialGauge`'s empty track | Divider `#444950` | The same hairline/separator role the site uses, repurposed as "not yet filled" |
| `LVRadialGauge`'s value arc | Info `#54c7ec` | A gauge's measurement isn't inherently good/bad at any point along its range, so it gets its own fixed hue instead of accent/warning/danger banding |
| `LVBarGauge`'s indicator / `LVMatchTime`'s countdown text, "caution" band | Warning `#ffba00` | A band between the "good" accent color and the "bad" danger color, e.g. a battery getting low or a match clock running out |


## Typography

Text is sized the way a wearable's is: by physical glyph size, not pixel count. The AMOLED164 is 280x456 px on a 1.64" diagonal, about 326 PPI, the density of an Apple Watch, so wearable HIGs (watchOS, Wear OS, One UI Watch) are the right reference. They agree that about 1.7 mm of em size is an absolute floor for text a user must read, 2.3-2.6 mm is the comfortable body size, and glanceable hero numbers go larger.

| Role | Font | Physical em @ 326 PPI | Used by |
| --- | --- | --- | --- |
| Secondary / label text | Montserrat 20 | 1.56 mm | `lv_theme_canary::key_style()` -- every `LVKeyValue` key, `LVBooleanBox`/`LVColorView`/`LVBarGauge`/`LVRadialGauge`/`LVMatchTime` labels |
| Normal / value text | Montserrat 24 | 1.84 mm | `lv_theme_canary::value_style()` -- every value string/int/double, including its `value_true_style()`/`value_false_style()`/`value_warning_style()` overlays |
| Heading / hero text | Montserrat 28 | 2.15 mm | `LVMatchTime`'s countdown (`lv_match_time.cpp`), the one "glanceable at a distance" number |

Values get a bigger size than labels on purpose: the label is metadata, the value is the point. Nothing asks
for a size between 24 and the 28 px hero tier. The `diagnostics` page is a deliberate exception to the 1.7 mm
floor (a hidden engineering page: every row wraps in the 14 px `compact_text` font). Check any page with
`python scripts/render-preview.py --scene <page>_amoled164[_portrait] out.bmp` (scene names in
`tools/lv_preview/main.cpp`).

## Grid: one cell size everywhere

Every built-in page and every custom page uses the same grid: **8 columns x 4 rows** in landscape and its
transpose, **4 x 8**, in portrait (docs/nt4-api.md, "Standard widget sizes"). Only a page's widget *placement*
varies. Landscape cell size on the AMOLED164 (`PAGE_MANAGER_SAFE_AREA_INSET_PX` inset, a 4 px gap,
`PAGE_MANAGER_GRID_GAP_PX`): **51 x 62 px**; portrait: **62 x 51 px**. `FMS` is still on its own grid. Every
`kLocalKeyValue` row (`LVPolledKeyValue`) defaults to `kKeyLeftValueRight`: right-justified, truncating with `...`
rather than clipping into its neighbor.

## Connecting page

The `Connecting` splash (`lv_connection_splash.{h,cpp}`; the layout and wording
rules are pure code in `lv_connection_splash_format.h`) is shown at boot and
after every NT4 disconnect. Rules:

- Spinner 56 px; the spinner's indicator arc uses the theme style
  `accent_arc_style()` (`lv_theme_canary.h`), so it follows the accent color.
- Title 28 pt (`Connecting` / `Reconnecting`), detail line 16 pt.
- One server row (the one being tried): 20 pt in landscape, 16 pt when stacked
  (portrait). It uses the theme's `selected` style, not a local color, and is
  plain before the USB link is up.
- Text widths wrap, they never clip or end in `...`.
- Landscape lays the spinner/title beside the server row; portrait stacks them.

## Interaction design

Gestures, the page indicator, the swipe animation and the screen's power policy are specified in
[gesture-tuning.md](gesture-tuning.md) and [behavior.md](behavior.md), and described for users in
[user-guide.md](../user-guide.md). Two rules that belong to the look: faults read as **text as well as color**
(a faulted CAN bus shows `ERR` in the danger color, not just a red block), and the CAN widget is five buses
across in landscape and one bus per row in portrait.

## Implementation

`src/widgets/lv_theme_canary.h` defines this palette both as raw `lv_color_t` constants
(`lv_theme_canary::background()`, `::text_primary()`, `::accent()`, ...) and as shared LVGL styles
(`::key_style()`, `::value_style()`, `::screen_style()`, `::card_style()`) attached with `lv_obj_add_style()`
rather than set per object, so one edit here changes every widget. Each style is built lazily on first use.
Build colors with `lv_color_hex(0xRRGGBB)` from the hex codes above; the display is RGB565 and `lv_color_hex()`
does the reduction. LVGL renders with its built-in bitmap Montserrat fonts (see `lv_conf.h` for the sizes
compiled in), no loaded font.
