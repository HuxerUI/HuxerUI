# UI Patterns, Theme Specifications, and Visual Polish

Practical rules for building crisp, cohesive, theme-aware, responsive HuxerUI interfaces that look deliberate rather than prototype-grade.

## Choosing between `HuxerTheme` and `MaterialTheme`

Choose the theme family and [control density](theme-animation-presentation.md#control-density) independently. Prefer standard sizing for touch input and consider compact sizing for mouse and keyboard work. `ViewportClass::Compact` describes a narrow window and does not change control density.

- **`HuxerTheme` / `HuxerDarkTheme`** provide softly rounded surfaces, subtle shadows, and glass on floating surfaces by default. Prefer `SurfaceStyle` for reusable container appearance.
- **`MaterialTheme` / `MaterialDarkTheme`**: Material 3 touch-first ergonomics (48dp touch targets, 56dp `TextField`, pill `Button`, 28dp dialogs/sheets, tonal container hierarchy, ripple + built-in overlay motion). Best for mobile apps, consumer apps, settings, and cross-platform forms.

## Built-in theme metrics reference

The tables below use `ControlDensity::Standard` and logical pixels (dp). There is no built-in `Card` or `Badge` primitive in Core—compose cards and badges with `Column`/`Row` + `Background` + `CornerRadius` + `Border`/`Shadow` + `Padding` using `UseTheme()` tokens.

### Core `ThemeSpec` scales

| Token group | `HuxerTheme` / `HuxerDarkTheme` | `MaterialTheme` / `MaterialDarkTheme` |
| --- | --- | --- |
| `typography` | 24 / 17 / 15 / 13.5 / 13.5 / 12 for headline, title, large body, medium body, label and small body | 24 / 22 / 16 / 14 / 14 / 12 |
| `spacing` | 4 / 8 / 16 / 24 / 32 | Identical (4 / 8 / 16 / 24 / 32) |
| `shapes` | 6 / 8 / 10 / 14 / 18 / full | `extra_small` 4, `small` 8, `medium` 12, **`large` 16**, `extra_large` 28, `full` 10000 |
| `elevation` | 2 / 12 / 24 | `low` 1, `medium` 3, `high` 6 (rendered at ×4 → 4 / 12 / 24 blur px) |
| `motion` | 0.12s / 0.22s / 0.34s | `fast` 0.10s, `normal` 0.20s, `slow` 0.35s |
| `interactions` | 2dp primary focus ring, disabled opacity 0.42 | `focus_ring` 3dp `secondary`, `disabled_opacity` 0.38, `RippleEffect` |

### Default component heights, hit areas, and radii

A fixed height below the themed minimum can clip text or padding. Let controls size to their contents or adjust the typed style. With `ControlDensity::Compact`, default minimums shrink to `Button` 30 (`12×4` padding, `8×4` for `Text`), `TextField`/`Select`/`SpinBox`/`Tabs` 32 (`Select` min width 104, `10×4` padding), `IconButton` 28 (icon 18), `Chip` 26, `Checkbox`/`RadioButton` 24 hit size, `Switch` 36×20 (Material 40×24), and `Select`/`ComboBox`/`Menu`/`TreeView` item height 28, leaving `typography` and `spacing` unchanged. For a search box or message composer with its own surface, use a [plain editor](components.md#textfield-details) in either theme.

| Component | `HuxerTheme` defaults | `MaterialTheme` defaults |
| --- | --- | --- |
| `Button` | Content size plus 20×10 padding (12×10 for `Text`), radius 10 | Min 58×40, padding 24×8 (12×8 for `Text`), radius 20, 14dp Medium |
| `IconButton` | icon 20, hit 38, feedback 36 | `icon=24`, `hit=48`, `state=40`, `r=24` |
| `TextField` | Default `Outlined` has min height 40 plus the label above. `Standard` and `Filled` use 44. | Default `Filled` uses 16×16 padding, 16dp text and 24dp icons. `Filled`, `Outlined` and `Standard` have min height 56. |
| `Checkbox` / `RadioButton` | box 20, hit 36, feedback 34 | `box=18/20`, **`hit=48`**, `state=40`, `label_gap=8` |
| `Switch` | track 44×24, min hit height 36 | `track=52×32`, **`hit_h=48`**, `r=16` |
| `Slider` / `RangeSlider` | 200×36, track 6, resting thumb 18×18 | `160×48`, `track_h=16`, `thumb=4×44` |
| `SpinBox` | Outlined, min height 40, button 28, split 36 | `Filled`, `Compact`, `min_h=44`, `btn_w=28` (`Split` 38) |
| `Select` / `ComboBox` | Select min 140×40, item min height 38, popup max height 320 | `Select min=120×48`, `item_min_h=40`, `popup_max_h=320` |
| `Chip` / `SegmentedButton` | Chip min height 34, segment min height 31, track padding 3 | `Chip min_h=32, r=8`; `Segmented min_h=40, r=20` |
| `Tabs` | min height 40, content indicator 3, divider 1 | `min_h=48`, `expand=true`, `ind_h=3` (`Content`), 1dp divider |
| `Breadcrumb` | min height 32, padding 10×6, radius 8 | `min_h=32`, `pad=10×6`, `r=8`, `max_item_w=220` |
| `TopAppBar` | height 62, title 22 Bold | `height=64`, `title=22 Regular` |
| `NavigationBar` | height 62, indicator 56×32, icon 20 | `height=80`, `ind=64×32 (r=full)`, `icon=24` |
| `NavigationPane` | compact width 72, expanded ≥240, item height 40 | `compact_w=80`, `expanded>=256`, `item_h=56` |
| `DrawerLayout` | preferred width 276, min 240, radius 20 | `pref_w=360`, `min_w=240`, `r=28` |
| `ProgressBar` / `ProgressCircle` | 240×6.5 / 32×32, stroke 3.2 | `240×4` / `40×40` (`stroke=4`) |
| `TreeView` / `RefreshBox` | row 34, indent 20 / refresh container 38 | Same `TreeView`; `RefreshBox=40` |
| `DatePicker` / `TimePicker` | cell 36 / dial 232, header 68 | `cell=40, r=28` / `dial=256, header_h=80` |
| `Dialog` / `BottomSheet` | dialog max width 480, padding 26, radius 20 / sheet top radius 22 | `Dialog 280..560, pad=24, r=28`; `Sheet r=Top 28`, `32×4` handle |
| `Popup` / `Menu` / `Toast` / `SnackBar` | menu item min height 38, animated surfaces | `Menu item_h=48, sep=None`; built-in `scale+fade` / `slide+fade` |

## Visual hierarchy, spacing, and typography polish

Read `UseTheme()` inside composables to style surfaces, spacing, corners, and text—never hardcode light-mode RGBs (`Color::White()`, `#333333`) that break dark mode.

- **Three-step surface hierarchy (`theme.colors`)**: page backdrop `background` → primary cards/sections `surface_container_low` or `surface_container` → elevated controls/nested pills/popovers `surface_container_high` or `surface_container_highest`. Separate adjacent same-tone regions with `Border(theme.colors.outline, 1.0F)`, per-edge `Border::Bottom(theme.colors.outline, 1.0F)`, or a `Divider()`. Full `ColorScheme` token set: `primary`, `on_primary`, `primary_container`, `on_primary_container`, `secondary`, `on_secondary`, `secondary_container`, `on_secondary_container`, `tertiary_container`, `on_tertiary_container`, `background`, `surface`, `surface_container_low`, `surface_container`, `surface_container_high`, `surface_container_highest`, `on_surface`, `on_surface_variant`, `outline`, `inverse_surface`, `inverse_on_surface`, `scrim`, `error` (there are no `on_error`, `error_container`, `on_error_container`, or `outline_variant` tokens). For a translucent accent, use `theme.colors.primary.WithAlpha(0.12F)`.
- **8pt spacing rhythm (`theme.spacing`)**: use `extra_small` (4dp) for tight label+caption pairs, `small` (8dp) for related controls/button groups, `medium` (16dp) for card padding and sibling cards, `large` (24dp) for page margins and major section breaks. Keep sibling cards' corner radius and padding consistent across a screen.
- **Typography contrast & readability**:
  - Use `TextRole::Title`, `TextRole::Body`, and `TextRole::Label` first; pair secondary descriptions/timestamps with `Foreground(theme.colors.on_surface_variant)`.
  - When passing `.Style(TextStyle{.font = ...})`, **always set `.foreground`** (e.g., `theme.colors.on_surface`)—`TextStyle::foreground` defaults to dark gray and becomes unreadable in dark mode if omitted.
  - Use `Font::Monospace` for numeric metrics, IDs, code, and timestamps so values align cleanly.
  - Constrain wide-screen reading/form columns (`Frame{.width = 680.0F, .max_width = 680.0F}` under centered alignment) instead of stretching single-column forms across 1920px monitors.
- Reserve the default filled `Button` for the **primary action**. Use `ButtonVariant::Tonal` for a softer fill, `Outlined` for a border or `Text` for a low-emphasis action. Use `theme.colors.error` for destructive actions and confirm irreversible operations with `UseDialog()`.
- **Composed card & badge recipes**: under `HuxerTheme`, favor `surface_container` + 1dp `outline` border + `theme.shapes.small`/`medium`; under `MaterialTheme`, favor tonal `surface_container` + `theme.shapes.medium`/`large` (optional subtle `Shadow` or `outline` border).

```cpp
[[huxerui::composable]]
View InfoCard(const std::string& title, const std::string& subtitle, const std::string& badge) {
  const ThemeSpec& theme = UseTheme();
  return Column {
    Row {
      Text(title, TextRole::Title)
          .LineLimit(1)
          .Overflow(TextOverflow::Ellipsis)
          .With(Grow()),
      Text(badge, TextRole::Label).With(
          Padding(EdgeInsets::Symmetric(8.0F, 2.0F)),
          Foreground(theme.colors.on_primary_container),
          Background{theme.colors.primary_container},
          CornerRadius(theme.shapes.small)
      ),
    }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center)),
    Text(subtitle).With(Foreground(theme.colors.on_surface_variant)),
  }.With(
      Spacing(theme.spacing.extra_small),
      Padding(theme.spacing.medium),
      Background{theme.colors.surface_container},
      Border(theme.colors.outline, 1.0F),
      CornerRadius(theme.shapes.medium),
      CrossAlign(CrossAxisAlignment::Stretch)
  );
}
```

## Dynamic lists and conditional children

`ForEach` returns `Views`, which containers (`Column`, `Row`, `Flow`, `Stack`) flatten directly alongside static siblings. For optional children, use a ternary returning `View{}` (empty `View`s are skipped) and attach `.Key(...)` on conditional stateful branches so toggling them does not shift positional identity of later siblings.

```cpp
return Column {
  Text("Tasks", TextRole::Title),
  show_banner ? View(BannerView().Key("banner")) : View{},
  ForEach(items, [](const TaskItem& item) {
    return TaskRow(item).Key(item.id);
  }),
}.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch));
```

When building many conditional branches, collect into `std::vector<View>` and pass it to `Column(std::move(children))`.

## Common screen skeletons

- **Responsive app shell**: keep `selected_tab` in app/root state and branch on `UseViewportClass()`. Use `Column { TopAppBar(...), content.With(Grow()), NavigationBar(...) }.With(CrossAlign(CrossAxisAlignment::Stretch))` on `Compact`, and `Row { NavigationPane(...), Column { TopAppBar(...), content.With(Grow()) }.With(CrossAlign(CrossAxisAlignment::Stretch), Grow()) }.With(CrossAlign(CrossAxisAlignment::Stretch))` on `Medium`/`Expanded` (stretching the outer `Row` ensures `NavigationPane` fills full window height instead of leaving a bare gap underneath; or use `DrawerLayout` for collapsible sidebars). Use `IndexedPages` when tabs must retain scroll/form state across switches.
- **Scrollable form / settings page**: wrap content in `ScrollView(Column { ... }.With(Padding(theme.spacing.large), Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))).FillViewport().With(Grow(), ScrollBar())` so narrow viewports and mobile IME never clip active `TextField`s. For centered forms on wide screens, pair `.width = 640.0F` with `.max_width = 640.0F` so loose parent constraints do not shrink-wrap while compact viewports still clamp it down.
- **Mobile chat / editor with bottom composer**: use `WindowOptions{.keyboard_avoidance = KeyboardAvoidance::Overlay}` + `.With(AvoidKeyboard{})` on the floating bottom input/accessory bar (or `Resize` mode with `ScrollView` + `SafeAreaPadding`), and attach `PreventFocusChange{}` to formatting/accessory toolbar buttons so tapping them never dismisses the active keyboard or steals `TextField` focus.
- **List-detail / workbench**: use `SplitLayout` (persisting both `Frame` and `Grow`) or `DockLayout` on `Expanded` viewports and a routed `NavigationStack` on `Compact`.
- **Complete async states**: drive loading (`ProgressCircle()`), empty (concise title + guidance + primary `Button`), and error (actionable message + retry `Button`) from one app state enum so states never overlap or jump abruptly.

## High-frequency UI pitfalls

- **Property modifiers do not wrap nodes (and avoid `Column { inner_column }`)**: `.With(Padding(16.0F), Background{c})` and `.With(Background{c}, Padding(16.0F))` both paint `Background` outside `Padding`—do not expect Compose/SwiftUI outer-margin ordering; use parent `Spacing`/`Padding` or an outer container for outer margins. Never wrap a single `Column` in `Column { inner_column }` (or `Row { inner_row }`), which invokes the C++ move constructor and overwrites the inner node's modifiers; use `Stack { inner }` for single-child wrappers.
- **Size rows and columns to their contents.** Keep the default `MainAlign(MainAxisAlignment::Start)` and avoid growing children. Other alignments expand to the bounded main-axis maximum. `Spacer()` defaults to `Grow(1.0F)`. For a fixed gap in a row, use `Stack {}.With(Frame{.width = w})` or `Spacer().With(Grow(0.0F), Frame{.width = w})`.
- **Capture `State<T>` by value in callbacks**: write `[count] { count += 1; }`, never `[&count]`. `State<T>` is a lightweight handle; capturing the local by reference dangles once composition returns.
- **Sink `State<T>` reads into leaf composables**: pass `State<T>` handles downward instead of reading high-frequency state in the page root ([performance-and-recomposition.md](performance-and-recomposition.md)).
- **Give scrollables and canvases bounded constraints**: `ScrollView`, `VirtualList`, `VirtualGrid`, `TreeView`, `Canvas`, and `PlatformView` need a bounded viewport—attach `.With(Grow())` inside `Column`/`Row` or an explicit `Frame`. Never nest unbounded same-axis scrollables accidentally.
- **Prevent text from pushing buttons out of a `Row`**: on flexible `Text` inside a `Row`, combine `.LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow())` (remember `Text` fluent methods come **before** `.With(...)`).
- **Budget vertical height on multi-section dashboards**: give middle chart/summary rows an explicit `Frame{.height = ...}` and reserve `Grow()` for the bottom `VirtualList` or scrollable panel—giving an unconstrained `Grow()` to an upper chart pushes lower lists off-screen.
- **Pass `TextEditingValue` to `TextField` / `ComboBox`**: keep `State<TextEditingValue>`, not `State<std::string>`, and write back the full value in `.OnChanged`.
- **Use a typed local for template deduction** when mixing `State<T>` and `T`, e.g. `const int value = count;` before `std::max(value, 0)`.
- **Check alignment target**: `Text::Align` / `TextField::Align` align text inside the text box (`TextAlign::Leading`/`Center`/`Trailing`, not `Left`/`Right`); position Views with parent `MainAlign`, `CrossAlign`, or `Stack`'s `Align`.
- **Verify light/dark and compact/wide**: after building a non-trivial screen, check both `Light` and `Dark` themes (no hardcoded dark text or bright white surfaces) and both compact mobile and wide desktop viewports via windowless `HuxerUI::testing` (`UiTest`) or `huxerui run <platform>`.
