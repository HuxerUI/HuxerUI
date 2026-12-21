# Modifiers, View Handles, and Node Extensions

## Keep the APIs distinct

- `.With(modifiers...)`: `ViewModifier` values, applied left to right. Property modifiers edit declaration `ViewSpec` fields directly without creating wrapper nodes (so `Background`/`Border`/`CornerRadius`/`Shadow`/`Backdrop` always apply outside `Padding`, regardless of order, and duplicate property modifiers overwrite left to right; use parent `Spacing`/`Padding` or an outer container for outer margins). Retained modifiers own a `NodeExtension` that survives compatible reconciliation.
- Custom reusable modifier bundles can implement `ConfigurableModifier` (`void Configure(ModifierContext&) const`, calling `context.Apply(...)` and `context.GetEnvironment<T>()`) without writing a `NodeExtension`.
- `.On<Key>(handler)`: typed event binding (`.OnClick`, `.OnChanged`, `.OnSubmitted` are shorthands).
- `.Key(value)`: reconciliation identity among siblings.
- `.LayoutValue<Key>(value)`: typed immediate parent-child metadata for custom `Layout`s only.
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
| `MultiTapGesture`, `LongPressGesture`, `DragGesture`, `TransformGesture`, `DragSource`, `DropTarget`, `FileDropTarget` | Gestures and drag-and-drop ([gestures-and-drag-drop.md](gestures-and-drag-drop.md)) |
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

## Corner radii and shadows

- `CornerRadius` is a View modifier with constructors (not an aggregate): `CornerRadius(12.0F)`, `CornerRadius(tl, tr, br, bl)`, or `CornerRadius(CornerRadii::Top(16.0F))`.
- `CornerRadii` is plain geometry used in component styles, not a modifier.
- Leave `Shadow::offset` at its zero default unless the design calls for a directional shadow.

## Node extensions

Use a retained modifier with `NodeExtension` only when behavior needs mounted lifetime, frame progression, pointer/key/focus input, final presentation geometry, extra paint, or custom semantics. Prefer simpler mechanisms first: `Indication`/animation/theme for visuals, typed events for output, built-in or custom `Layout`/`VirtualLayout` for geometry, `Lifecycle` for mount/unmount, `TaskScope` for async work, `PlatformModule` for native services, `PlatformView` for native controls.

An app-side modifier spec exposes nested `Extension` with `Extension(ViewNode&, const Spec&)` and `Update(ViewNode&, const Spec&)`:

- `Update`: apply compatible spec changes without resetting unrelated retained state. Make specs equality-comparable so reconciliation skips no-op updates.
- `OnFrame`: advance animation and return `FrameResult` (`needs_frame`, `wake_after` for timed wakeups, optional `presentation_transform`). Schedule frames only while active; returning `needs_frame` does not invalidate cached paint—call protected `InvalidatePaint()` when visual state changes.
- `PrepareGeometry(ViewNode&, TextMeasurer&)`: runs after final transforms and before paint. Borrow `TextMeasurer` synchronously (store metrics, not the measurer) and return exact changed `PaintInvalidation` phases. Text affecting measurement belongs in `Layout`.
- `PaintBehindContent` / `PaintAboveContent`: emit platform-neutral paint in node-local coordinates. Use [mounted coordinate APIs](layout-and-ui.md#mounted-coordinate-spaces) for window geometry.
- Input hooks (`OnInteraction`, hit-test, pointer returning `PointerResult::{Ignored, Observe, Handled, Capture, CancelTarget}`, `HoverHitTest`/`OnHover`/`HoverWhenDisabled`, focus, `OnKey`, Back, nested scroll `OnPreScroll`/`OnPostScroll`/`OnPreFling`/`OnPostFling`/`OnScrollActivity`, plus protected `ShowKeyboard()`/`HideKeyboard()`): implement only owned hooks and full cancel/termination paths. Prefer `ViewEvents::Hover` for app hover. `OnKey` runs after `KeyIntercept` and text input, before `KeyDown`/`KeyUp` (return `true` to consume).
- `BuildSemantics` / `OnSemanticAction`: call `InvalidateSemantics()` when retained semantic state changes; see [SemanticBuilder](text-input-and-semantics.md#semantics) for virtual children.
- `GetTextInputClient` / `GetTextSelectionClient`: only for genuine custom text editors.
- Never retain raw `ViewNode*`, child refs, or borrowed native objects past their callback lifetime.

### Typed output

Call protected `EmitEvent<Key>(...)` to invoke `.On<Key>()` on the owning View (reads current binding, no bubbling, `void` or `std::optional<Result>`, handler exceptions propagate). Call synchronously on the UI thread only from mounted input, semantic actions, or frame updates—never from ctor, `Update`, dtor, hit-test, `PrepareGeometry`, or paint. Pass an `EventEmitter` when an inner node must emit an outer component's event.
