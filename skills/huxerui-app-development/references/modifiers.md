# Modifiers, View Handles, and Node Extensions

## Keep the APIs distinct

- `.With(modifiers...)`: `ViewModifier` values, applied left to right. Property modifiers edit declaration `ViewSpec` fields directly without creating wrapper nodes (so `Background`/`Border`/`CornerRadius`/`Shadow`/`Backdrop` always apply outside `Padding`, regardless of order, and duplicate property modifiers overwrite left to right; use parent `Spacing`/`Padding` or an outer container for outer margins). Retained modifiers own a `NodeExtension` that survives compatible reconciliation.
- Custom reusable modifier bundles can implement `ConfigurableModifier` (`void Configure(ModifierContext&) const`, calling `context.Apply(...)` and `context.GetEnvironment<T>()`) without writing a `NodeExtension`.
- `.On<Key>(handler)`: typed event binding (`.OnClick`, `.OnChanged`, `.OnSubmitted` are shorthands).
- `.Key(value)`: reconciliation identity among siblings.
- `.LayoutValue<Key>(value)` attaches typed metadata for the parent layout. A [paint interceptor](#paint-interception) can also read a marker directly from the target node.
- Component-specific fluent methods configure only that component.

## Built-in modifier catalog

| Modifier | Effect |
| --- | --- |
| `Enabled`, `Focusable`, `PreventFocusChange` | Input/focus eligibility and semantics (`PreventFocusChange{}` keeps existing focus and IME active when tapping toolbar/accessory buttons; `PreventFocusChange{false}` restores normal focus inside a protected subtree) |
| `ViewHandle` | Binds a remembered target for focus, anchored overlays, snapshots, scene transitions |
| `Padding`, `Frame`, `SafeAreaPadding`, `AvoidKeyboard` | Measurement, constraints, safe-area edge consumption, and overlay software-keyboard lift (`AvoidKeyboard{gap}` works in `KeyboardAvoidance::Overlay` windows without changing layout) |
| `Spacing`, `MainAlign`, `CrossAlign`, `Align`, `Grow`, `LayoutPriority` | Container and child layout (`Align` is `Stack`-only, distinct from `Text::Align`; `LayoutPriority` controls compression order) |
| `Backdrop` | [Backdrop filter](canvas-paint-and-images.md#backdrop-filters) within corner shape |
| `Background`, `Border`, `CornerRadius`, `Shadow`, `Foreground`, `InheritForeground`, `Opacity`, `ClipChildren` | Visual decoration and clipping (`InheritForeground{}` lets descendants pick up interactive `IndicationLayer::foreground`; `ClipChildren()` is a zero-arg tag, not `ClipChildren(bool)`) |
| `FontSize` | Sets text font size on the modified View (per-View, not inherited) |
| `ScrollPhysics`, `ScrollBar` | Scroll physics and scrollbar presentation |
| `Indication` | Focus, hover, press, ripple visual state |
| `PointerCursor` | Portable mouse/pen cursor ([gestures-and-drag-drop.md](gestures-and-drag-drop.md#pointer-cursors)) |
| `Offset`, `Scale`, `Rotation`, `ViewMotion`, `PageTransition`, `SharedElement`, `SharedBounds`, `SharedTransitionScope` | Presentation and shared/page transition modifiers without changing parent measurement |
| `WindowDragRegion`, `SystemBarsAppearance` | Native window drag area (custom/none chrome) and system bar appearance |
| `Semantics` | Accessibility role, label, state, actions, collection metadata |
| `MultiTapGesture`, `LongPressGesture`, `DragGesture`, `TransformGesture`, `DragSource`, `DropTarget`, `FileDropTarget`, `ContentDropTarget` | Gestures and drag-and-drop ([gestures-and-drag-drop.md](gestures-and-drag-drop.md)) |
| `Tooltip`, declarative `Dialog` | Presentation integration |

## Mounted View targets

Create a `ViewHandle` with `UseViewHandle()` during composition and bind it to one View with `.With(target)`. Copies share that binding in its window; unmounting disconnects it; duplicate or cross-window bindings throw.

```cpp
auto focus = UseViewHandle();
return Column {
  TextField(value).With(focus),
  Button("Edit").OnClick([focus] { focus.RequestFocus(); }),
};
```

- Call `RequestFocus()` (`RequestFocus(true)` to show focus indication) on the app thread outside composition. Actual focus changes emit `ViewEvents::FocusChanged`.
- Returns `false` without changing focus if unmounted, disabled, non-focusable, modal-excluded, or called reentrantly inside a focus notification. Does not queue for future mounts or realize virtual items.
- Logical focus is separate from software-keyboard visibility: under `SoftwareKeyboardPolicy::Manual`, call `UseWindow().ShowKeyboard()` after a successful request.
- Pass the same `ViewHandle` to [anchored Popup/Menu, Dialog initial focus, or SceneTransition](theme-animation-presentation.md).

## Borders, corner radii, and shadows

- `Border` has constructors and per-edge factories (not an aggregate): `Border(color)` (1dp all sides), `Border(color, width)`, `Border(color, EdgeInsets)`, and `Border::Top` / `Right` / `Bottom` / `Left` / `Horizontal` / `Vertical(color, width = 1.0F)`. Borders paint in the foreground above content and clipped children without insetting layout.
- `CornerRadius` is a View modifier with constructors (not an aggregate): `CornerRadius(12.0F)`, `CornerRadius(tl, tr, br, bl)`, or `CornerRadius(CornerRadii::Top(16.0F))`.
- `CornerRadii` is plain geometry used in component styles, not a modifier.
- Leave `Shadow::offset` at its zero default unless the design calls for a directional shadow.

## Node extensions

Use a retained modifier with `NodeExtension` only when behavior needs mounted lifetime, frame progression, pointer/key/focus input, final presentation geometry, extra paint, paint interception, or custom semantics. Prefer simpler mechanisms first: `Indication`/animation/theme for visuals, typed events for output, built-in or custom `Layout`/`VirtualLayout` for geometry, `Lifecycle` for mount/unmount, `TaskScope` for async work, `PlatformModule` for native services, `PlatformView` for native controls.

An app-side modifier spec exposes nested `Extension` with `Extension(ViewNode&, const Spec&)` and `Update(ViewNode&, const Spec&)`:

- `Update`: apply compatible spec changes without resetting unrelated retained state. Make specs equality-comparable so reconciliation skips no-op updates.
- In `OnFrame`, advance animation and return `FrameResult` (`needs_frame`, `wake_after` for timed wakeups, optional `presentation_transform`). Schedule frames only while active and [invalidate the affected paint](performance-and-recomposition.md#animation-paint-and-gpu-efficiency) separately.
- `PrepareGeometry(ViewNode&, TextMeasurer&)`: runs after final transforms and before paint. Borrow `TextMeasurer` synchronously (store metrics, not the measurer) and return exact changed `PaintInvalidation` phases. Text affecting measurement belongs in `Layout`.
- `PaintBehindContent` / `PaintAboveContent`: emit platform-neutral paint in node-local coordinates. Use [mounted coordinate APIs](layout-and-ui.md#mounted-coordinate-spaces) for window geometry.
- Input hooks (`OnInteraction`, hit-test, pointer returning `PointerResult::{Ignored, Observe, Handled, Capture, CancelTarget}`, `HoverHitTest`/`OnHover`/`HoverWhenDisabled`, focus, `OnKey`, Back, nested scroll `OnPreScroll`/`OnPostScroll`/`OnPreFling`/`OnPostFling`/`OnScrollActivity`, plus protected `ShowKeyboard()`/`HideKeyboard()`): implement only owned hooks and full cancel/termination paths. Prefer `ViewEvents::Hover` for app hover. `OnKey` runs after `KeyIntercept` and text input, before `KeyDown`/`KeyUp` (return `true` to consume).
- `BuildSemantics` / `OnSemanticAction`: call `InvalidateSemantics()` when retained semantic state changes; see [SemanticBuilder](text-input-and-semantics.md#semantics) for virtual children.
- `GetTextInputClient` / `GetTextSelectionClient`: only for genuine custom text editors.
- Never retain raw `ViewNode*`, child refs, or borrowed native objects past their callback lifetime.

### Paint interception

Use `PaintBehindContent()` and `PaintAboveContent()` to add drawing to the declaring node. Use `InterceptPaint()` to inspect or replace a target's existing drawing after layout. The target is the `ViewNode&` argument. `context.Root()` is the node declaring the interceptor.

- Return `PaintScope::Self` or `PaintScope::Subtree` from `PaintInterceptScope()`. The last applicable interceptor wins for each target. A local `Self` overrides only that node, and `None` leaves the selection unchanged. Interceptors never chain.
- Borrow `OriginalContent()` and `OriginalForeground()` only as needed during the callback. For a `DrawTextCommand`, `TextLineBounds(drawing, index)` returns displayed line rectangles before surrounding transforms and clips.
- `ReplaceContent()` draws before children and `ReplaceForeground()` draws after them. Untouched phases keep their originals. Use `ReplaceSubtree()` alone to draw one replacement and skip descendant painting, including nested interceptors. Balance clips and transforms. The SDK finishes the recording.
- Cache derived geometry in the target's `Cache<T>()`. Rebuild it when `IsSourceDirty()` is true or your geometry settings change. Advance a subtree animation once in the declaring extension's `OnFrame()` and call `InvalidateInterceptedPaint()` when the effect changes.
- If the effect still looks the same on this target, call `TryReuse()` before starting a replacement. On success, return immediately to keep this node's last committed paint result, including whether to draw its children.

Apply `.With(PreviewBlocks{})` to a container and `.LayoutValue<PreviewBlocks::Block>(true)` to each branch that should appear as a single rounded block.

```cpp
struct PreviewBlocks {
  struct Block {
    using Value = bool;
  };

  struct Extension final : NodeExtension {
    Extension(ViewNode&, const PreviewBlocks&) {}

    void Update(ViewNode&, const PreviewBlocks&) {}

    PaintScope PaintInterceptScope() const noexcept override { return PaintScope::Subtree; }

    void InterceptPaint(ViewNode& node, PaintInterceptContext& context) const override {
      if (!node.LayoutValueOr<Block>(false) || context.TryReuse()) return;
      context.ReplaceSubtree().DrawRect(node.Bounds(), Color::Rgb(220, 225, 232), node.ResolvedCornerRadii());
    }
  };
};
```

Replaced nodes keep their layout and mounted state. Handle hit testing, focus, IME, and accessibility separately. Visually hidden controls can still receive input and expose semantic values.

### Typed output

Call protected `EmitEvent<Key>(...)` to invoke `.On<Key>()` on the owning View (reads current binding, no bubbling, `void` or `std::optional<Result>`, handler exceptions propagate). Call synchronously on the UI thread only from mounted input, semantic actions, or frame updates—never from ctor, `Update`, dtor, hit-test, `PrepareGeometry`, or paint. Pass an `EventEmitter` when an inner node must emit an outer component's event.
