# Layout and UI

## Built-in layouts

Choose a built-in layout before writing a custom `Layout`:

| Need | Built-in | Main configuration |
| --- | --- | --- |
| Horizontal / vertical sequence | `Row` / `Column` | `Spacing`, `MainAlign`, `CrossAlign`, child `Grow` |
| Horizontal wrapping | `Flow` | `Spacing` (items + lines), `MainAlign`, `CrossAlign`, child `Grow` |
| Overlaid children | `Stack` | `Align(HorizontalAlignment, VerticalAlignment)` on the `Stack` |
| Flexible empty space | `Spacer` | Default `Grow(1)` |
| Retained page switching | `IndexedPages(pages, index)` | Controlled index; keeps inactive pages mounted |
| Swipeable / animated pages | `Pager(pages, index)` | `.ScrollAxis`, `.Reverse`, `.DragEnabled`, `.OnChanged`, `.OnSettled` |
| Pull-to-refresh wrapper | `RefreshBox(content, refreshing)` | Controlled `bool`; `.OnRefresh(...)` |
| Ordinary scrolling subtree | `ScrollView` | `.ScrollAxis`, `.ScrollBothAxes`, `.FillViewport`, `.Controller`, `ScrollBar()` |
| Large linear / grid data | `VirtualList` / `VirtualGrid` | Item/estimated extent, columns, spans, cache extent, controller |
| Resizable split panes | `SplitLayout` | `.Orientation`, pane `Frame`/`Grow`, `.OnChanged` (write back both `Frame` and `Grow`) |
| Tabbed docking workspace | `DockLayout(items, tree)` | `DockItem`, `DockTree` (`Tabs`/`Split`), `.TabBar`, `.Workspace`, `.OnChanged` |
| App shell chrome | `TopAppBar`, `DrawerLayout` (`StartDrawer`/`EndDrawer`), `WindowTitleBar` | Semantic shells; see [navigation-and-window.md](navigation-and-window.md) |
| Responsive layout switch | `UseViewportClass()` | Share owner state across compact/medium/expanded trees |

- Push siblings apart with `Spacer()` or `MainAlign(MainAxisAlignment::SpaceBetween)`.
- Split bounded main-axis space with `Grow()` / `Grow(factor)` on direct logical children (transparent composition preserves it; does nothing on an unbounded main axis). Use `LayoutPriority` to control which siblings compress first when space tightens.
- Prevent flexible text inside a `Row` from pushing trailing icons or buttons off-screen: combine `.LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow())` on the `Text` (putting `Text` fluent methods before `.With(...)`).
- Use `CrossAlign(CrossAxisAlignment::Stretch)` for equal-height cards in a `Row`. With flexible height, the row fits text wrapped at each card's allocated width. In a `Column`, the allocated heights determine the required width. Stretch preserves the main-axis shares assigned by `Grow()`.
- `MainAlign` values: `Start`, `Center`, `End`, `SpaceBetween`, `SpaceAround`, `SpaceEvenly`. `CrossAlign` / `Stack`'s `Align` values: `Start`, `Center`, `End`, `Stretch`.

```cpp
return Row {
  Text("Account"),
  Spacer(),
  Button("Save"),
}.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Center));
```

## Size, padding, and alignment

- `Frame` sets optional exact/min/max width and height; parent constraints always win. An explicit `width`, `height`, or `max_*` bound on `Frame` caps a control's default themed minimum on that axis (an explicit `min_*` bound replaces it) without scaling inner padding, fonts, or icons. Prefer min/max and `Grow` over fixed viewport sizes.
- `Padding` insets offered content space and adds insets back to measured size. For a single edge, use `Padding(EdgeInsets::Bottom(8.0F))` or the corresponding `Top`, `Right` or `Left` factory. Combine multiple edges in one `EdgeInsets` value in declaration order (`top`, `right`, `bottom`, `left`).
- `Text::Align`, `TextField::Align`, and `.VerticalAlign` position paragraphs inside their text box; they do not position the View. Position Views with parent `MainAlign`/`CrossAlign` or `Stack`'s `Align` modifier.
- Give vertical `Divider` bounded height and give `PlatformView` and `Canvas` bounded constraints (no portable intrinsic size).
- Handle OS bars, cutouts, and desktop chrome with `WindowContentMode` / `SafeAreaPadding` / `WindowTitleBar`, not hardcoded root padding. Place text fields in a scrollable when narrow viewports or IME can cover them; on mobile windows using `WindowOptions{.keyboard_avoidance = KeyboardAvoidance::Overlay}`, attach `.With(AvoidKeyboard{gap})` to bottom bars or floating inputs so they lift above the software keyboard without changing parent layout, and attach `PreventFocusChange{}` to toolbar/accessory buttons so tapping them preserves editor focus and IME.

## Mounted coordinate spaces

Use `ViewNode` geometry in custom layouts and `NodeExtension`s (all in logical DIPs, not physical pixels or screen coords):

| API | Meaning |
| --- | --- |
| `Bounds()` | Node-local rect at `(0, 0)`, including `Padding`. |
| `ContentBounds()` | `Bounds()` inset by resolved `Padding` (including consumed `SafeAreaPadding`); may have nonzero origin, clamps to zero, excludes `Border`. |
| `ResolvedCornerRadii()` | Current outer corner radii fitted to `Bounds()`, including size-dependent corners. |
| `LayoutOffset()` | Parent-local layout origin before presentation transforms. |
| `PresentationBounds()` | Axis-aligned full-node bounds in window DIPs after transforms (unclipped). |
| `LocalToWindow(pt)` / `WindowToLocal(pt)` | Transform point; inverse returns empty optional if singular. |
| `LocalToWindowBounds(rect)` | Window-axis-aligned bounds of all 4 transformed corners (unclipped). |
| `TextGeometry()` | Mounted `Text` node's `std::optional<TextParagraphGeometry>` (node-local `Origin`, `ContentBounds`, `IsElided`, `Lines`, `RangeRects`, `InlineObjectRect`, `HitTest`, `CaretRect`, mapping source offsets across `Padding`, `TextVerticalAlign`, and `LineLimit`/ellipsis). |

The current frame's final transform is ready in `NodeExtension::PrepareGeometry`. Paint commands stay node-local. `Layout` already receives content constraints and places children relative to the content origin—do not reapply the owning node's `Padding`.

## Scrolling

`ScrollView`, `VirtualList`, and `VirtualGrid` need a bounded viewport and scroll vertically by default (use `.ScrollAxis(Axis::Horizontal)` for horizontal). Attach `.With(ScrollBar())` (or `ScrollBar{style}`) for a visible indicator. Avoid accidental same-axis nested scrolling. `ScrollPhysics` overrides only specified fields. For example, `.With(ScrollPhysics{.overscroll = OverscrollMode::Disabled})` preserves platform fling decay.

- `UseScrollController([initial_offset])` creates a retained `ScrollController` attached via `.Controller(...)` (or `.Controller(Axis, controller)` on two-axis `ScrollView` / `VirtualLayout::EnableBothAxes()`). `ScrollTo`, `ScrollBy`, and `ScrollToItem` (with `ScrollAlignment::{Start, Center, End}`) return `bool` (check for disconnected controller or unresolved item). Inspect live state via `IsConnected()`, `Metrics()` (`ScrollMetrics`: `axis`, `offset`, `maximum_offset`, `viewport_extent`, `content_extent`), `Offset()`, `MaxOffset()`, `ViewportExtent()`, and `ContentExtent()`. Observe scroll lifecycle events (`ScrollActivity`: `source`, `phase`, `axis`, `delta`, `metrics`) via scroll event handlers.
- Dynamic virtual items: attach stable `.Key(...)` to stateful items, pass fixed extents only when actually fixed (otherwise estimated extents), and let the virtual layout own item lifetime.
- `VirtualGrid` supports `GridColumns::Fixed(count)`, `GridColumns::Adaptive(min_width)`, per-item spans, row extents/estimates, row/column spacing, and cache extent.

```cpp
return VirtualList(records, [](const Record& record) {
  return RecordRow(record).Key(record.id);
}).EstimatedItemExtent(56.0F).With(Grow(), ScrollBar());
```

## Resizable panes and docking

- `SplitLayout { pane_a, pane_b }.Orientation(Axis::Horizontal).OnChanged([](const std::vector<SplitChange>& changes) { ... })`: panes use `Frame` and `Grow`; write back both `change.frame` and `change.grow` for each `change.index`.
- `DockLayout(items, tree).OnChanged(...)`: pair `DockItem(id, title, content)` with an immutable `DockTree` (`DockTree::Tabs(...)`, `DockTree::Split(axis, children).With(Frame{...}, Grow(...))`, `.Select()`, `.Remove()`, `.Dock()`). Keep `DockItem` declarations for retained panel content; use `.Workspace(workspace_id, layout_id)` + `DockEvents::TransferRequested` for multi-window transfers.

## Responsive navigation surfaces

Use `UseViewportClass()` to switch between `NavigationBar(items, selected_index)` (bottom compact), `NavigationPane(items, selected_index, expanded)` (side compact/expanded—attach `CrossAlign(CrossAxisAlignment::Stretch)` on its enclosing desktop `Row` so the rail background fills full window height), or `DrawerLayout` while sharing controlled destination state. `NavigationItem` supports icon, label, selected icon, and enabled state—**`NavigationBar` and compact `NavigationPane(..., false)` require an icon on every item** (label-only items throw at runtime). `TopAppBar(title, std::optional<View> leading = std::nullopt, std::vector<View> actions = {})` passes `std::nullopt` for `leading` when providing only trailing actions. Routed page stacks live in `NavigationStack` ([navigation-and-window.md](navigation-and-window.md)).

`NavigationBarStyle::label_mode` accepts `NavigationBarLabelMode::All` (default), `SelectedOnly`, or `None`. Keep non-blank destination labels for screen readers even when showing icons only.

## Custom layout boundary

Use `Layout<Derived>` for custom child geometry and `VirtualLayout<Derived>` for on-demand items. Package reusable UI in a component function.

In an ordinary layout, measure each participating child through `LayoutContext` and place it once. Constrain the parent size before returning the `LayoutResult`. `result.Place(child, offset)` keeps the last measured size. `result.Place(child, offset, size)` applies a finite, nonnegative outer size including padding at placement time. If wrapping affects parent size or sibling offsets, measure at the assigned width first. Preserve `Placement::size` when translating another layout's placements.
