# Jetpack Compose, Android Views, and HarmonyOS ArkUI

## Jetpack Compose

A stateless `@Composable` that just builds children can become an ordinary `View` function. Give a reusable function that calls hooks or needs its own recomposition scope a `[[huxerui::composable]]` definition. The application root already has a scope. Pass an eager content slot as a `View` and a lazy slot as a factory when the destination API controls when it runs.

### Modifier order and sizing

For `padding(horizontal = 16.dp, vertical = 8.dp).background(...).clickable { ... }.padding(16.dp)`, keep the outer gap outside the hit target. In a composable with a theme, content factory, and click handler, use an outer layout when the parent cannot supply that gap.

```cpp
return Stack {
  Content().With(
      Padding(16.0F),
      Background(theme.colors.surface_container),
      Border(theme.colors.outline, 1.0F),
      CornerRadius(12.0F),
      ClipChildren(),
      theme.interactions.indication
  ).OnClick(on_open),
}.With(Padding(EdgeInsets::Symmetric(16.0F, 8.0F)));
```

| Compose | HuxerUI |
| --- | --- |
| `Row` with spaced, vertically centered items | `Row { ... }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center))` |
| `weight(1f)`, `fillMaxWidth()` | `Grow()` for a row child's share of remaining width. For children filling a column's width, set `CrossAlign(CrossAxisAlignment::Stretch)` on the column. |
| `Box(contentAlignment = Alignment.Center)` | `Stack { ... }.With(Align(HorizontalAlignment::Center, VerticalAlignment::Center))` |
| `Image(Modifier.clip(CircleShape))` | `ClipChildren()` clips descendants only. Use `Stack { Image(photo).Fit(ImageFit::Cover) }.With(Frame{.width = side, .height = side}, Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch), CornerRadius(side * 0.5F), ClipChildren())`. |
| `FontWeight.Normal` | `FontWeight::Regular` (400) |
| `FlowRow` | `Flow { ... }.With(Spacing(8.0F))` uses one gap for both axes. Use a custom layout for independent gaps. |
| `drawBehind`, `drawWithContent` | Use `NodeExtension::PaintBehindContent` or `PaintAboveContent` for decoration, and paint interception for replacement. |
| `offset`, `scale`, `rotate`, `alpha` | `Offset({dx, dy})`, `Scale(factor)`, `Rotation(degrees)`, `Opacity(alpha)` affect presentation. |
| `LazyColumn`, `LazyRow` | `VirtualList(items, row_factory).EstimatedItemExtent(56.0F)`, adding `.ScrollAxis(Axis::Horizontal)` for a row |
| `LazyVerticalGrid` | `VirtualGrid(items, cell_factory).Columns(GridColumns::Fixed(n))` or `.Columns(GridColumns::Adaptive(min_width))`. Use `RowExtent` or `EstimatedRowExtent` for grid rows. |
| `HorizontalPager`, `VerticalPager` | `Pager(pages, selected_index).OnChanged(...)` with `.ScrollAxis(Axis::Vertical)` for vertical paging |
| `PullToRefreshBox` | `RefreshBox(content, refreshing).OnRefresh(...)` with the owner controlling `refreshing` |
| `Scaffold`, `NavHost` | Place bars around a flexible body and use `NavigationStack` with `UseNavigation<Route>()` for typed routes. |
| Icon-only `NavigationBarItem` | Keep each `NavigationItem` label for accessibility and set `NavigationBarStyle::label_mode` to `NavigationBarLabelMode::None`. |

### State and effects

Map `remember { mutableStateOf(...) }` to `UseState(...)` and `mutableStateListOf` to `UseStateList<T>()`. Lift state that must survive removal of a screen or virtual item. For `CompositionLocalProvider`, use `ProvideEnvironment(value, content)` and read it inside the subtree with `UseEnvironment<T>()`.

For `LaunchedEffect(userId)`, launch the task inside the lifecycle setup so ordinary recomposition does not restart it. Cancel the old request on a key change or unmount.

```cpp
auto tasks = UseTaskScope();
Lifecycle([tasks, user_id] {
  auto handle = tasks.Launch([user_id]() -> Task<void> {
    co_await LoadProfileAsync(user_id);
  });
  return [handle] { handle.Cancel(); };
}, user_id);
return Content();
```

For `DisposableEffect`, return the unsubscribe callable from setup. A setup with no cleanup can return `void`.

## Android Views and XML

- Translate `ConstraintLayout` chains into rows or columns, with `Grow(weight)` for weighted children. Use a `Stack` for overlapping regions. Retain a custom layout when sibling measurements determine placement.
- Move `RecyclerView` identity from adapter positions to stable item IDs. Keep selection and editing state outside recycled rows if they must survive scrolling offscreen.
- Map `dp` to logical units. Check `sp` typography at the user's font scale. Account for safe areas and keyboard resizing only once. With `KeyboardAvoidance::Overlay`, use `AvoidKeyboard` on the accessory bar and `PreventFocusChange{}` on non-editing actions.
- Convert supported VectorDrawable paths to SVG under `resources/images/`. Map `values/strings.xml` and `values-zh/strings.xml` to `resources/strings/common.properties` and `resources/strings-zh/common.properties`. Convert `%1$s` to `{0}` and `%2$s` to `{1}`. Use `Text::Format(app::strings::welcome, name)` for deferred formatting or `UseString(StringVariant::Format(app::strings::welcome, name))` during composition.
- For durable application settings, use `UseApplication().Directories().data_directory`. Preserve existing preference keys and plan an import if deployed installations must keep their data.

## HarmonyOS ArkUI

| ArkTS construct | HuxerUI mapping |
| --- | --- |
| `@Entry`, `@Component` | Application root and reusable view functions |
| `@State`, `@Prop`, `@Link` | Local `UseState`, value parameter, or a shared state handle or controlled value with a change callback |
| `@Provide`, `@Consume` | `ProvideEnvironment` and `UseEnvironment<T>()` |
| `@Watch` | Handle an action where the value changes, or use `Lifecycle(setup, dependency)` if initial setup and cleanup are also needed. |
| `Column({ space: 12 })` | `Column { ... }.With(Spacing(12.0F), CrossAlign(CrossAxisAlignment::Center))` preserves centered children. |
| `LazyForEach`, `Swiper` | A keyed virtual item factory and a controlled `Pager` |
| `$r('app.string.title')`, `$r('app.media.logo')` | Generated `app::strings::title` and `app::images::logo` |

Treat ArkUI as the source of the UI. Verify the destination SDK's supported platforms separately before promising a HarmonyOS build.
