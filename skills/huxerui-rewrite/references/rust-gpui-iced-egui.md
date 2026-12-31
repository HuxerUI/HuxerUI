# Rust UI frameworks

## GPUI

Preserve the ownership relationships between entities, windows, and subscriptions when translating `Render` and `RenderOnce`. Keep the model alive for the intended lifetime of the panel. If the model stays in Rust, define how callbacks and borrowed data cross that boundary.

| GPUI | HuxerUI |
| --- | --- |
| `Entity<T>` and `cx.notify()` | A retained C++ model with value-initialized observable `State<T>` fields (`State<T> field{T{}};`—a default-constructed `State<T>` holds no cell). Read them in the composables that render them. |
| `cx.observe` and `Subscription` | Rely on state reads for rendering. For external subscriptions, register during `Lifecycle` setup and unsubscribe in cleanup. |
| `Global` | Install an application service with `ApplicationContext::Provide` and resolve it with `UseService<T>()`. Use the environment for subtree-specific values. |
| `FocusHandle` | Bind a `UseViewHandle()` result to a focusable target and call `RequestFocus()` on the handle. |
| `KeyContext` and actions | Keep context-dependent commands on the focused control or scope. Reserve `UseWindow().OnShortcut(...)` for window commands. |
| `cx.spawn` and background execution | Launch from an action or a keyed effect with a captured task scope. Await `RunWorker` for blocking work and update observed state back on the application thread. |

### Builder chains

For a `div().flex().flex_col()` sidebar with a header and a small set of rows, map the source theme's resolved padding and gap to the column. If the original uses `h_full()` in a horizontal split, let the parent stretch the sidebar vertically.

```cpp
return Column {
  header,
  ForEach(items, [](const Item& item) {
    return ItemRow(item).Key(item.id);
  }),
}.With(
    Frame{.width = 280.0F},
    Padding(12.0F),
    Spacing(8.0F),
    Background(theme.colors.surface_container_low),
    Border::Right(theme.colors.outline, 1.0F),
    ClipChildren(),
    CrossAlign(CrossAxisAlignment::Stretch)
);
```

- Translate `.hover(...)` and `.active(...)` to interaction feedback with `Indication`. Use `PointerCursor(PointerCursorKind::Hand)` for `.cursor_pointer()` and bind the action with `.OnClick(...)`. When translating `.into_any_element()` conditional branches (`if cond { a } else { b }`) across distinct HuxerUI control types, convert both branches to `View` (`cond ? View(a) : View(b)`).
- Map `uniform_list` to `VirtualList(items, row_factory).ItemExtent(height)`. For variable rows use `EstimatedItemExtent`. Preserve item identity when filters move rows.
- For `canvas(prepaint, paint)`, record drawing in `Canvas`. When the source needs mounted geometry for later interaction, use `NodeExtension::PrepareGeometry`.
- Map workspaces with movable tabs to `DockLayout` and fixed resizable panes to `SplitLayout`. Keep document IDs independent of panel positions.

## iced

Preserve the `Message` and `update` boundary when commands, undo, or tests depend on it. UI callbacks dispatch messages and composables read the resulting model fields. A simple local control can update its owner directly.

For `Task::perform`, deliver completion through the same update path. For periodic `Subscription` work, use a lifecycle dependency for the subscription key and cancel the old task on change. Match the source's behavior when a page remains mounted but inactive.

## egui and Slint

- For egui, use the [Dear ImGui mapping](cpp-qt-imgui.md#dear-imgui) for immediate-mode actions. Translate persistent widget IDs to keys and move repaint requests to the behavior that owns the animation.
- For Slint, map `in` properties to parameters, `in-out` properties to controlled values and events, and callbacks to callable parameters or typed events. A decorated `Rectangle` and its `VerticalLayout` can share a `Column` when their bounds match. Map stretch along the layout axis to `Grow`.
