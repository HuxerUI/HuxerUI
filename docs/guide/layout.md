# Layout and Scrolling

## Constraints

Parents pass minimum and maximum dimensions in DIPs to each child; a finite maximum bounds that axis. Use `Frame` for preferred and min/max dimensions, `Padding` for inner spacing, and let the parent resolve the final size within its constraints. Give scrolling containers bounded space via their parent or a `Frame` (`VirtualList` needs a bounded scroll axis; `VirtualGrid` needs both axes bounded).

`Frame` modifiers merge field by field. For example, `Button("Save").With(Frame{.height = 28.0F})` can be shorter than the theme's default minimum. Adding `Frame{.min_height = 36.0F}` in either order raises the height to 36 if the parent allows it. A maximum can also narrow the default minimum. Sizing the outer frame leaves padding, fonts, and icons unchanged.

For a single inset, use `Padding(EdgeInsets::Top(8.0F))` or the corresponding `Right`, `Bottom`, or `Left` factory. For multiple edges, use `All`, `Symmetric`, or designated fields in declaration order (`top`, `right`, `bottom`, `left`).

## Built-in layouts

- `Row` and `Column`: linear layouts along one axis (`Spacer` consumes remaining main-axis space).
- `SplitLayout`: controlled resizable panes sized by `Frame` and `Grow`.
- `DockLayout`: retained movable panels in controlled tab groups and splits.
- `Stack` and `Flow`: overlaid children and multi-line wrapping.
- `IndexedPages` and `Pager`: retained peer pages with instant or animated/draggable controlled switching.
- `RefreshBox`: controlled pull-to-refresh around one content subtree.
- `ScrollView`, `VirtualList`, and `VirtualGrid`: ordinary and on-demand virtualized scrolling.

```cpp
return Column {
  Text("Profile", TextRole::Title),
  Row {
    Button("Cancel"),
    Button("Save"),
  }.With(Spacing(8.0F)),
}.With(
    Padding(16.0F),
    Spacing(12.0F),
    CrossAlign(CrossAxisAlignment::Stretch)
);
```

Attach `Grow()` to distribute remaining space in a bounded `Row` or `Column` proportionally by factor (unbounded axes keep natural sizes); `Grow()` propagates through transparent composition and `Environment` boundaries.

With `CrossAlign(CrossAxisAlignment::Stretch)`, a `Row` with flexible height fits text wrapped at each child's allocated width. A `Column` with flexible width likewise uses the widths its children need at their allocated heights. Once `Grow` has divided the remaining space, stretching changes only the cross axis.

### Layout priority

Attach `LayoutPriority` to children of a bounded `Row` or `Column` so higher-priority items keep their measured size when space is tight (children without an explicit priority default to `0.0F`). Pair priority with overflow handling (`LineLimit`, wrapping) on lower-priority items while keeping `Grow()` for distributing extra space. Custom layouts read the same metadata via `child.LayoutValueOr<LayoutPriority>(0.0F)`. See [Linear allocation](../design/layout.md#linear-allocation).

```cpp
return Row {
  Text(title).LineLimit(1).Overflow(TextOverflow::Ellipsis),
  Button("Open").With(LayoutPriority(1.0F)),
}.With(Spacing(8.0F));
```

## Resizable panes

`SplitLayout` arranges children horizontally by default (use `.Orientation(Axis::Vertical)` for vertical splits) and ignores empty `Views` groups. Give each pane a `Frame` for preferred/min/max bounds, a `Grow` factor (`Grow(0.0F)` for fixed panes, positive values to share leftover space), and a stable `.Key(...)` when panes can be added, removed, or reordered:

```cpp
auto frames = UseState(std::vector<Frame>{
    {.width = 240.0F, .min_width = 160.0F, .max_width = 480.0F},
    {.min_width = 240.0F},
});
auto grows = UseState(std::vector<Grow>{Grow(0.0F), Grow()});
return SplitLayout {
  Text("Sidebar").With(frames->at(0), grows->at(0)).Key("sidebar"),
  Text("Content").With(frames->at(1), grows->at(1)).Key("content"),
}.OnChanged([=](const std::vector<SplitChange>& changes) {
  std::vector<Frame> next_frames = frames;
  std::vector<Grow> next_grows = grows;
  for (const auto& change : changes) {
    next_frames[change.index] = change.frame;
    next_grows[change.index] = change.grow;
  }
  frames = std::move(next_frames);
  grows = std::move(next_grows);
});
```

Give `SplitLayout` a bounded main axis to enable dragging, keyboard, and accessibility resizing. Apply every `SplitChange`'s `frame` and `grow` together since resizing can switch a pane's sizing mode. See [resizable Library panes in UI Gallery](../../examples/ui_gallery/library.cpp) and [Shared sizing and resize proposals](../design/layout.md#shared-sizing-and-resize-proposals).

`SplitLayout` and `DockLayout` use the same `DividerStyle` as `Divider`. Both built-in themes use one-DIP lines. Adjustable separators use the theme's primary color at 55% of its opacity on hover and at its full opacity during a drag. Override the resting color and thickness locally with a theme.

```cpp
return Theme {
  ThemeDefinition{}.Set(DividerStyle{.color = Color::Rgb(60, 64, 72), .thickness = 2.0F}),
  DockLayout(items, tree).OnChanged([tree](DockTree next) { tree = std::move(next); }),
};
```

Use `.ShowSeparators(false)` to remove the lines and their layout space regardless of the theme. On a `DockLayout`, this applies to every split in its tree. Changing or hiding the lines leaves the resize hit area, keyboard adjustment, and accessibility actions available.

## Docking workspaces

Declare each panel once as a `DockItem(id, title, view)` and store workspace structure in a controlled `DockTree` sized with the same `Frame` and `Grow` rules:

```cpp
const auto tree = UseState(DockTree::Split(Axis::Horizontal, {
    DockTree::Tabs({"files", "search"}).With(Frame{.width = 240.0F, .min_width = 160.0F}),
    DockTree::Tabs({"editor"}).With(Grow()),
}));
return DockLayout(
    {
        DockItem("files", "Files", FilesPanel()),
        DockItem("search", "Search", SearchPanel()),
        DockItem("editor", "Editor", EditorPanel()).Closable(false),
    },
    tree
).OnChanged([tree](DockTree next) { tree = std::move(next); });
```

Users can reorder tabs, dock onto panel edges to split, or use the tab context menu (right-click, Context Menu key, or Shift+F10); every edit proposes a new `DockTree` through `OnChanged()`. Programmatic commands use `tree->Select()`, `Remove()`, `Dock(id, target, placement)`, and `DockTree::Tabs()` (when reopening into an empty tree). Removing a panel ID from `DockTree` hides it while preserving its mounted state as long as its `DockItem` stays declared; removing the `DockItem` unmounts it.

### Custom tab bars

Override a group's tab bar with `DockLayout::TabBar()`, returning `bar.DefaultBar()` for the built-in bar or `View{}` to hide it. Copy `item.id` before capturing it in callbacks, and bind drag/drop targets with `BindTabDrag()` and `BindTabDrop()` (custom bars handle click, close, keyboard, and accessibility while docking moves still emit `OnChanged()`):

```cpp
return DockLayout(items, tree)
    .TabBar([tree](const DockTabBarContext& bar) {
      return Row {
        ForEach(bar.Items(), [&](const DockTabBarItem& item) {
          const std::string id(item.id);
          View label = Chip(item.title, id == bar.Selected())
              .OnClick([tree, id] { tree = tree->Select(id); });
          return bar.BindTabDrop(id, Row {
            bar.BindTabDrag(id, std::move(label)),
            item.closable ? Button("×").OnClick([tree, id] { tree = tree->Remove(id); }) : View{},
          }).Key(id);
        }),
      }.With(Spacing(4.0F));
    })
    .OnChanged([tree](DockTree next) { tree = std::move(next); });
```

### Moving panels between windows

Give each participating `DockLayout` a shared workspace ID and unique layout ID, and handle `DockEvents::TransferRequested` and `DockEvents::DetachRequested`:

```cpp
return DockLayout(std::move(items), tree)
    .Workspace("editor", layout_id)
    .OnChanged(apply_tree)
    .On<DockEvents::TransferRequested>(move_panel)
    .On<DockEvents::DetachRequested>(open_panel_window);
```

On transfer, remove the panel from the source tree, insert it into the destination tree with `DockTree::Dock()` (or `DockTree::Tabs()` if `request.target` is empty), and move its `DockItem` declaration in one state update while keeping document drafts in shared application state. Desktop backends support cross-window drag transfers; Windows also emits `DetachRequested` when dropping outside the app (open the new window before updating trees). Menu actions can open new windows with `OpenWindow()` on desktop or `OpenWindowAsync()` on multi-scene iOS. See [examples/dock_layout/main.cpp](../../examples/dock_layout/main.cpp) and [Split and docking layouts](../design/layout.md#split-and-docking-layouts).

## Mounted coordinate spaces

On `ViewNode`, `Bounds()` is the node-local rectangle including padding, `ContentBounds()` excludes padding, `LayoutOffset()` is parent-relative, and `PresentationBounds()` is the transformed axis-aligned bound in window DIPs. Convert points and rects with `LocalToWindow()`, `WindowToLocal()` (returns `std::nullopt` if non-invertible), and `LocalToWindowBounds()`. The current frame's final transform is ready in `NodeExtension::PrepareGeometry()`; paint commands stay node-local. Enable **Layout guides** in the debug overlay (`AppOptions::show_debug_overlay`) to inspect padding, gaps, alignment, and clip bounds.

## Responsive composition

Read `UseViewportClass()` (`Compact`, `Medium`, `Expanded`) to choose layouts for different screen widths:

```cpp
[[huxerui::composable]]
View ResponsiveContent() {
  const ViewportClass viewport = UseViewportClass();
  return viewport == ViewportClass::Compact
      ? CompactContent()
      : ExpandedContent();
}
```

## Window insets

For edge-to-edge windows, apply `SafeAreaPadding` (with optional edge flags so descendants can consume other edges) where controls need safe-area insets; it adds to `Padding`. See [Window metrics, safe area, and system bars](../design/windowing.md#window-metrics-safe-area-and-system-bars).

## ScrollView

`ScrollView` clips and scrolls one content subtree vertically by default. Use `.ScrollAxis(Axis::Horizontal)` or `.ScrollBothAxes()` for other directions, `.With(ScrollBar())` for interactive scrollbars, `.FillViewport()` to stretch short content to the viewport (for example, bottom-aligning a short chat transcript with `MainAlign(MainAxisAlignment::End)`), and `.With(ScrollPhysics{...})` to override platform fling/overscroll defaults:

```cpp
auto horizontal = UseScrollController();
auto vertical = UseScrollController();

return ScrollView(content)
    .ScrollBothAxes()
    .Controller(Axis::Horizontal, horizontal)
    .Controller(Axis::Vertical, vertical)
    .With(
        ScrollBar(),
        ScrollPhysics{.overscroll = OverscrollMode::Disabled}
    );
```

Only specified fields change. The example disables overscroll while keeping platform fling behavior. Multiple `ScrollPhysics` modifiers apply in order. Use `.decay = ScrollDecay::Spline()` for velocity-dependent travel or `.decay = ScrollDecay::Exponential(4.0F)` for a fixed decay rate. System-supplied momentum keeps its own curve.

`OverscrollMode::DragOnly` lets a touch pull past the edge and eases back on release. `Bounce` adds progressive resistance and a spring return, including when a fling reaches the end of a nested scroll chain. Neither changes `ScrollController::Offset()` beyond its valid range.

For nested scrolling, give the inner scroll view a bounded viewport, such as `.With(Frame{.height = 220.0F})`. When it reaches an edge, the outer scroll view can consume the remaining movement on that axis. Give each view its own controller to observe their offsets independently.

A tap that stops inertial scrolling does not activate an item or move the text cursor. The same touch can still start a drag, long press, or pinch. In custom controls, defer tap actions until `Up` and clear pending work on `Cancel`.

Handle `ViewEvents::ScrollInput` to inspect input before default scrolling. Return `true` to consume both axes or `false` to let the scroll containers handle them. `ScrollInputKind::Wheel` delivers standalone updates. A recognized `Gesture` retains its initial target through release and any system-supplied `Momentum`. Check `event.phase` for `Begin`, `Update`, `End`, or `Cancel`. Touch dragging uses pointer events. See [Scrolling](../design/scrolling.md#platform-scroll-input).

## RefreshBox

`RefreshBox` turns an unconsumed downward touch pull at the leading vertical boundary (or the accessibility Refresh action) into a controlled `OnRefresh()` callback while keeping child identity, scroll offsets, focus, and native views intact:

```cpp
return RefreshBox(
    ScrollView {
      MessageList(messages),
    },
    refreshing
).OnRefresh([=] {
  refreshing = true;
  tasks.Launch([=]() -> Task<void> {
    co_await ReloadMessages();
    refreshing = false;
  });
});
```

Programmatic changes to `refreshing` update presentation without emitting `OnRefresh()`. Customize indicator and `move_content_on_pull` behavior via `RefreshBoxStyle` on the active `Theme`. See [RefreshBox](../design/scrolling.md#refreshbox).

## IndexedPages and Pager

Use `IndexedPages` for instant switching between retained peer pages, or `Pager` for animated controlled transitions and direct one-page dragging:

```cpp
return Pager(
    {
        OverviewPage(),
        ActivityPage(),
        SettingsPage(),
    },
    selected_page
)
    .ScrollAxis(Axis::Horizontal)
    .OnChanged([selected_page](std::size_t index) {
      selected_page = index;
    });
```

`Pager` is strictly controlled: `OnChanged(std::size_t)` proposes a new index (not emitted for programmatic changes), while `OnSettled(std::size_t)` fires when a transition or rebound finishes settling (including retargeting, canceled drags returning to the same index, and reduced motion, but not initial mount). Use `DragEnabled(false)` to allow only programmatic/accessibility paging, and `Reverse()` for explicit direction inversion. A continuous scroll gesture along the paging axis can turn one page. Standalone wheel updates and inertia do not turn pages. To reject a proposed page change, leave the selected index unchanged. The [Gallery photo viewer](../../examples/ui_gallery/library.cpp) disables page dragging while zoomed.

## ScrollController

Call `UseScrollController()` once per bound axis (each axis needs a distinct controller) and attach it with `.Controller(controller)` or `.Controller(axis, controller)`. Observe `Metrics()` in composition for offset, viewport extent, content extent, and max offset, and drive movement with `ScrollTo()`, `ScrollBy()`, or `ScrollToItem()` (even on disabled containers, such as mirrored views).

## VirtualList and VirtualGrid

Use `VirtualList` for long sequences, passing a range (snapshotted) or a count plus factory. Always attach a stable `.Key(...)` to returned roots when items can reorder, delegate item-local hooks to a composable row function, keep factories side-effect-free, and own long-lived tasks above the list:

```cpp
return VirtualList(records, [](const Record& record) {
  return RecordRow(record).Key(record.id);
}).EstimatedItemExtent(48.0F).With(Spacing(4.0F));
```

Configure `VirtualList` with `ScrollAxis(Axis::Horizontal)`, `ItemExtent()` (fixed), `EstimatedItemExtent()` (variable), and `CacheExtent()` (offscreen mount margin). Use `VirtualGrid` in a bounded viewport with `GridColumns::Fixed()` or `GridColumns::Adaptive()`, `RowExtent()` or `EstimatedRowExtent()`, and `ItemSpans()`. The [Gallery photo library](../../examples/ui_gallery/library.cpp) switches between list and grid views and uses a controller to jump through 10,000 items.

For a horizontal strip, set the axis and give the list a bounded height. Replace `ItemExtent(160.0F)` with `EstimatedItemExtent(160.0F)` for tiles of varying widths. For a grid with a featured tile, supply one column span per item:

```cpp
auto strip = VirtualList(photos, tile)
    .ScrollAxis(Axis::Horizontal)
    .ItemExtent(160.0F)
    .With(Frame{.height = 120.0F});

std::vector<std::size_t> spans(photos.size(), 1);
if (!spans.empty()) spans.front() = 2;
auto grid = VirtualGrid(photos, tile)
    .Columns(GridColumns::Fixed(3))
    .RowExtent(132.0F)
    .ItemSpans(std::move(spans));
```

## Custom layout

Derive from `Layout<Derived>` to arrange ordinary children. Measure each participating child with `context.Measure()` and place it once relative to the content origin. The incoming constraints already exclude the container's padding. Use `LayoutValue<Key>` for typed child metadata and keep borrowed references within `Measure()`.

`result.Place(child, offset)` keeps the child's last measured size. Use `result.Place(child, offset, size)` to fix both outer dimensions, including the child's padding. Each dimension must be finite and nonnegative. The child keeps its measured `LayoutSize()` until placement, so measure it at its assigned width first if wrapping affects the parent height.

This row measures each child at its natural width, then stretches shorter children to the row height while preserving their widths.

```cpp
class EqualHeightRow final : public Layout<EqualHeightRow> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    Size content{};
    for (ViewNode& child : node.Children()) {
      const Size size = context.Measure(child, constraints.Loose());
      content.width += size.width;
      content.height = std::max(content.height, size.height);
    }

    LayoutResult result;
    const Size row = constraints.Constrain(content);
    float x = 0.0F;
    for (ViewNode& child : node.Children()) {
      const Size size = child.LayoutSize();
      if (size.height == row.height) {
        result.Place(child, {x, 0.0F});
      } else {
        result.Place(child, {x, 0.0F}, {size.width, row.height});
      }
      x += size.width;
    }
    result.SetSize(row);
    return result;
  }
};
```

When adapting the result of another layout such as `Row::Measure()`, preserve each `Placement::size` when translating offsets. Only the placements in the returned result take effect.

## Custom virtual layouts

Derive from `VirtualLayout<Derived>` to realize items on demand: inspect `context.Viewport()`, request needed indices with `Item()`, measure and place them in content coordinates, and set both `SetSize()` (viewport) and `SetContentSize()` (full logical extent). Single-axis layouts default to vertical; call `SetAxis()` for horizontal and implement `ScrollOffsetForItem()` for `ScrollToItem()`.

For two-axis virtualization, call `EnableBothAxes()` in the constructor and implement `static std::optional<Rect> ItemBounds(ViewNode&, std::size_t)` to support jumping to unrealized items. Use `SetScrollOffset(float)` or `SetScrollOffset(Axis, float)` to adjust offsets when item sizes change, deriving anchors from committed controller metrics. See [examples/virtual_table/main.cpp](../../examples/virtual_table/main.cpp) and [Layout, Virtualization, and Panes](../design/layout.md).
