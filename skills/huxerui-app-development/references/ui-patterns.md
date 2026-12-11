# UI Patterns and Pitfalls

Practical recipes for building clean, theme-aware, responsive HuxerUI screens.

## Theme tokens and visual hierarchy

Read `UseTheme()` inside composables to style surfaces, spacing, corners, and secondary text—avoid hardcoding RGB colors that break dark mode or custom themes.

- **Color tokens** (`theme.colors`): `background` (page backdrop), `surface` / `surface_container_low` / `surface_container` / `surface_container_high` / `surface_container_highest` (elevated surfaces and cards), `on_surface` (primary text), `on_surface_variant` (secondary/caption text), `outline` (subtle borders/dividers), `primary` / `on_primary` / `primary_container` / `on_primary_container` (accents and selected pills), `secondary_container` / `tertiary_container` (tonal badges), `error` (validation/destructive states).
- **Scale tokens**: `theme.spacing` (`extra_small` 4, `small` 8, `medium` 16, `large` 24, `extra_large` 32), `theme.shapes` (`extra_small` 4, `small` 8, `medium` 12, `large` 16, `extra_large` 28, `full`), `theme.elevation` (`low`, `medium`, `high`), `theme.typography` (`headline_small`, `title_large`, `body_large`, `body_medium`, `body_small`, `label_large`).
- **Text hierarchy**: use `TextRole::Title`, `TextRole::Body`, and `TextRole::Label` first; pair secondary metadata with `Foreground(theme.colors.on_surface_variant)`. When using `.Style(TextStyle{.font = ...})`, always set `.foreground = theme.colors.on_surface` (or another theme color)—`TextStyle::foreground` defaults to dark gray and breaks dark mode if omitted. `TextAlign` uses `Leading`, `Center`, and `Trailing` (not `Left`/`Right`).

```cpp
[[huxerui::composable]]
View InfoCard(const std::string& title, const std::string& subtitle) {
  const ThemeSpec& theme = UseTheme();
  return Column {
    Text(title, TextRole::Title),
    Text(subtitle).With(Foreground(theme.colors.on_surface_variant)),
  }.With(
      Spacing(theme.spacing.extra_small),
      Padding(theme.spacing.medium),
      Background{theme.colors.surface_container},
      Border{.color = theme.colors.outline, .width = 1.0F},
      CornerRadius(theme.shapes.medium)
  );
}
```

## Dynamic lists and conditional children

`ForEach` returns `Views`, which containers (`Column`, `Row`, `Flow`, `Stack`) flatten directly alongside static siblings. For optional children, use a ternary returning `View{}` (empty `View`s are skipped) and attach `.Key(...)` on conditional stateful branches so toggling them does not shift positional identity of later siblings.

```cpp
return Column {
  Text("Tasks", TextRole::Title),
  show_banner.Get() ? View(BannerView().Key("banner")) : View{},
  ForEach(items, [](const TaskItem& item) {
    return TaskRow(item).Key(item.id);
  }),
}.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch));
```

When building many conditional branches, collect into `std::vector<View>` and pass it to `Column(std::move(children))`.

## Common screen skeletons

- **Responsive app shell**: keep `selected_tab` in app/root state and branch on `UseViewportClass()`. Use `Column { TopAppBar(...), content.With(Grow()), NavigationBar(...) }` on `Compact`, and `Row { NavigationPane(...), Column { TopAppBar(...), content.With(Grow()) }.With(Grow()) }` on `Medium`/`Expanded` (or `DrawerLayout` for collapsible sidebars). Use `IndexedPages` when tabs must retain scroll/form state across switches.
- **Scrollable form / settings page**: wrap content in `ScrollView(Column { ... }.With(Padding(theme.spacing.large), Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))).FillViewport().With(Grow(), ScrollBar())` so narrow viewports and mobile IME never clip active `TextField`s. When centering a bounded form under `CrossAlign::Center`, pair `.width = 640.0F` with `.max_width = 640.0F` so loose parent constraints do not shrink-wrap the column while compact viewports still clamp it down.
- **List-detail**: use `SplitLayout` (with persisted `Frame`/`Grow` state) on `Expanded` viewports and a routed `NavigationStack` on `Compact`.
- **Async states**: drive loading (`ProgressCircle()`), empty (concise message + primary action), and error (clear message + retry `Button`) from one app state enum so transitions never overlap or lose focus.

## High-frequency UI pitfalls

- **Capture `State<T>` by value in callbacks**: write `[count] { count += 1; }`, never `[&count]`. `State<T>` is a lightweight handle; capturing the local by reference dangles once composition returns.
- **Give scrollables and canvases bounded constraints**: `ScrollView`, `VirtualList`, `VirtualGrid`, `TreeView`, `Canvas`, and `PlatformView` need a bounded viewport—attach `.With(Grow())` inside `Column`/`Row` or an explicit `Frame`. Never nest unbounded same-axis scrollables accidentally.
- **Budget vertical height on multi-section dashboards**: give middle chart/summary rows an explicit `Frame{.height = ...}` and reserve `Grow()` for the bottom `VirtualList` or scrollable panel—giving an unconstrained `Grow()` to an upper chart pushes lower lists off-screen.
- **Pass `TextEditingValue` to `TextField` / `ComboBox`**: keep `State<TextEditingValue>`, not `State<std::string>`, and write back the full value in `.OnChanged`.
- **Resolve `State<T>` explicitly in deduced contexts**: bind a typed local (`const bool open = is_open;`) or call `.Get()` in ternary expressions, `std::max`/`std::min`, or overloaded templates.
- **Check alignment target**: `Text::Align` / `TextField::Align` align text inside the text box; position Views with parent `MainAlign`, `CrossAlign`, or `Stack`'s `Align`.
- **Verify non-trivial UI**: after implementing or redesigning a screen, add or run a windowless `HuxerUI::testing` (`UiTest`) check for key flows, empty/error states, and dark/compact viewports, or run `huxerui run <platform>` to inspect layout visually.
