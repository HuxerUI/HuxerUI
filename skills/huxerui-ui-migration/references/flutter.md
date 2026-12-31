# Flutter

## Widget boundaries

A `GestureDetector`, `MouseRegion`, `ClipRRect`, and decorated `Container` around the same `Row` can often share a single HuxerUI node. For a 72-unit tile that fills the remaining width of a parent row, keep the decoration, clipping and pointer target together.

```cpp
return Row {
  Content(),
}.With(
    Frame{.height = 72.0F},
    Padding(EdgeInsets::Symmetric(16.0F, 12.0F)),
    Background(theme.colors.surface_container),
    Border(theme.colors.outline, 1.0F),
    CornerRadius(12.0F),
    ClipChildren(),
    PointerCursor(PointerCursorKind::Hand),
    CrossAlign(CrossAxisAlignment::Center),
    theme.interactions.indication,
    Grow()
).OnClick(on_select);
```

Leave `Container.margin` on the parent or an outer layout. Keep separate nodes when the gesture region extends beyond the clipped decoration, or when inner and outer boxes use different constraints.

Map `FilledButton` to `Button(label)`, `FilledButton.tonal` to `.Variant(ButtonVariant::Tonal)`, `OutlinedButton` to `.Variant(ButtonVariant::Outlined)` and `TextButton` to `.Variant(ButtonVariant::Text)`. For disabled actions, use `.With(Enabled{false})` so the theme supplies the disabled appearance.

## Flex, scrolling, and pages

| Flutter | HuxerUI |
| --- | --- |
| `Row`, `Column` | Add `CrossAlign(CrossAxisAlignment::Center)` to preserve Flutter's default centering. |
| `Expanded(flex: k)`, `Flexible(fit: FlexFit.loose)` | Use `Grow(weight)` on the flex child for an allocated share. For loose fit, preserve intrinsic sizing and constrain the maximum as needed. |
| `Wrap` | `Flow` uses one `Spacing(gap)` for both item and run spacing. For unequal gaps, account for the difference in item layout or use a custom layout. |
| `Stack`, `Positioned` | `Align(h, v)` is a `Stack`-wide modifier applied to all children of that `Stack` (not per-child like Flutter's `Align` or `Positioned`); for multi-corner overlays, compose `Column`/`Row` with `Spacer()` or nest single-anchor `Stack`s. Use `Offset` for presentation-only translation or a custom layout when positions determine measured size. |
| `Scaffold(drawer / endDrawer)` | `DrawerLayout` promotes drawers to persistent inline panels on wide desktop viewports (`>= 720dp` default) even while closed; raise `DrawerStyle::minimum_content_width` or mount conditionally when preserving Flutter's modal-only drawer behavior. |
| `ListView.builder`, `ListView.separated` | Use `VirtualList(items, row_factory)` with `ItemExtent` or `EstimatedItemExtent`. Include separator space in the row measurement. |
| `GridView.builder` | `VirtualGrid(items, cell_factory).Columns(GridColumns::Fixed(n))` preserves column count. `GridColumns::Adaptive(min_width)` takes a **minimum** width. Check breakpoints when converting a maximum-extent delegate. |
| `CustomScrollView` with slivers | A fixed header can sit above a bounded virtual list. For a collapsing header, coordinate nested scroll via `NodeExtension::OnPreScroll` and `OnPostScroll`. |
| `RefreshIndicator` | `RefreshBox(content, refreshing).OnRefresh(...)` requests refresh. Keep `refreshing` true until completion. |
| `TabBarView`, `PageView`, `IndexedStack` | Share the selected index with `Tabs`. Choose `Pager` for swiping or `IndexedPages` for retained, inactive pages. |

## Text, painting, and motion

- For `TextEditingController`, preserve `TextEditingValue::text`, `selection` (including `selection.affinity`), and `composition`. Bind `TextField` to the value and write back each complete edit.
- For a `RichText` code badge, `TextSpanBackground` paints a rounded background without reserving space. For a `WidgetSpan` with its own width and baseline, annotate a `U+FFFC` with `TextInlineObject` and supply `plain_text` for copying. An extension on the `Text` can query `ViewNode::TextGeometry()` during `PrepareGeometry` and draw the object in `PaintAboveContent`. Supply interaction separately for interactive spans.
- Map `CustomPainter` to `Canvas` for standalone drawing, or a node extension for painting behind or above an existing view. For `BackdropFilter` use `Backdrop(BackdropFilter::GaussianBlur(sigma))` on the intended sampling region.
- Match `Hero` tags with `SharedElement` or `SharedBounds` in a shared transition. For implicit animations, compare the original layout changes with the presentation-only effects of animated opacity, scale, and translation.

## Stateful widgets and stores

Map `initState` and `dispose` to `Lifecycle(setup)` with a cleanup callback. Include the inputs that should recreate a subscription as dependencies. Model `ScrollController` with `UseScrollController()`, focus requests with a bound `UseViewHandle()`, `MouseRegion` hover transitions with `ViewEvents::Hover` (`HoverEvent`), and `Focus(onFocusChange)` with `ViewEvents::FocusChanged` (`bool`).

Keep Riverpod or Bloc ownership boundaries. A store shared across windows can be installed with `ApplicationContext::Provide` and read through `UseService<T>()` (value-initializing every `State<T>` member as `State<T> field{T{}};` so it allocates a cell). A subtree provider can carry a shared model via `ProvideEnvironment`. Preserve loading, error, and data transitions and match the task lifetime to the owner.
