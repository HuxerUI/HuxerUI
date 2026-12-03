# Modifiers, Events, and Keys

## Keep the APIs distinct

- `.With(modifiers...)` accepts public `ViewModifier` values.
- `.On<Key>(handler)` binds a typed event; `.OnClick`, `.OnChanged`, and `.OnSubmitted` are conveniences.
- `.Key(value)` assigns reconciliation identity among siblings.
- Component-specific fluent methods configure only that component and should not be replaced by generic modifiers.

Modifiers apply from left to right. Property modifiers alter declaration data without wrapper nodes. Retained modifiers own a `NodeExtension` that survives compatible reconciliation.

## Built-in modifier catalog

| Modifier | Main effect |
| --- | --- |
| `Enabled`, `Focusable` | Input/focus eligibility and semantics |
| `ViewHandle` | Binds a remembered target for focus, anchored presentation, and scene transitions |
| `Padding`, `Frame` | Measurement and layout constraints |
| `Spacing`, `MainAlign`, `CrossAlign` | Linear and Flow container layout policy |
| `Align` | `Stack` child-placement policy; unrelated to the component-specific `Text::Align` and `TextField::Align` methods |
| `Grow` | Immediate parent-child layout metadata |
| `Backdrop` | [Filters previously painted pixels](canvas-paint-and-images.md#backdrop-filters) within the View's corner shape |
| `Background`, `Border`, `CornerRadius`, `Shadow`, `Foreground`, `Opacity` | Paint/presentation; some affect clipping or presentation bounds as defined by the active SDK |
| `FontSize` | Inherited text styling |
| `ClipChildren` | Descendant clipping without adding a wrapper |
| `ScrollPhysics`, `ScrollBar` | Scroll behavior and scrollbar appearance |
| `Indication` | Focus, hover, press, and ripple visual state |
| `PointerCursor` | Portable mouse or pen cursor declaration; see [gestures-and-drag-drop.md](gestures-and-drag-drop.md) |
| `Offset`, `Scale`, `Rotation`, `Transition` | Presentation animation without changing parent measurement |
| `SafeAreaPadding` | Consumes selected safe-area edges |
| `Semantics` | Accessibility role, label, state, actions, and collection metadata |
| `MultiTapGesture`, `LongPressGesture`, `DragGesture`, `TransformGesture` | Shared gesture recognition and typed events |
| `DragSource`, `DropTarget` | Exact-type in-process drag-and-drop; see [gestures-and-drag-drop.md](gestures-and-drag-drop.md) |
| `Tooltip`, declarative `Dialog` | Presentation integration |

Verify exact fields in the active SDK header. Do not infer a generic modifier from a component-specific style field.

## Mounted View targets

Create a `ViewHandle` with `UseViewHandle()` during composition and bind it to one View with `.With(target)`. Copies share that binding in its original window. Reconciliation can transfer it to a replacement View, and unmounting disconnects it. Duplicate and cross-window bindings are errors.

Pass the same handle to focus, [anchored presentation, or scene transition](theme-animation-presentation.md) APIs as needed. Built-in control defaults or `Focusable{}` determine whether the bound View can receive focus.

```cpp
auto focus = UseViewHandle();
return Column {
  TextField(value).With(focus),
  Button("Edit").OnClick([focus] { focus.RequestFocus(); }),
};
```

Capture the handle in handlers or resumed Tasks and call `RequestFocus()` on the application thread, outside composition. Focus indication is hidden by default. Use `RequestFocus(true)` when the request should show it. Actual focus changes emit `ViewEvents::FocusChanged`.

An unmounted, disabled, non-focusable, or modal-excluded target returns `false` without changing current focus. Requests during focus-change notifications also return `false`. Requests do not queue for a future mount or realize virtual items.

Logical focus is separate from window activation, accessibility focus, and software-keyboard visibility. With `SoftwareKeyboardPolicy::Manual`, capture `UseWindow()` and call `window.ShowKeyboard()` after a successful request when presentation is needed; this also works within one event handler. Keyboard presentation remains subject to platform policy. See [Dialog initial focus](theme-animation-presentation.md#presentation-services) for modal content.

## Corner radii

`CornerRadius` is the View modifier. Construct it with one uniform radius, four radii in top-left, top-right, bottom-right, bottom-left order, or a `CornerRadii` geometry value:

```cpp
CornerRadius(12.0F)
CornerRadius(16.0F, 4.0F, 16.0F, 4.0F)
CornerRadius(CornerRadii::Top(16.0F))
```

`CornerRadii` is plain geometry used directly by component styles and other APIs that request radii; it is not itself a modifier. `CornerRadius` has constructors and is not an aggregate, so do not use designated initialization for it or invent a `RoundedCorners` alias.

Leave `Shadow::offset` at its default zero value unless the visual design explicitly calls for a directional shadow. Omit an explicit zero `offset`, and do not introduce a directional offset merely to represent theme elevation.

## Extension choice

Use built-in property modifiers for declarative configuration, and package reusable app UI as an ordinary component function. Use a retained modifier only when behavior needs mounted lifetime, frames, input, geometry, paint, or semantics. Use an event for semantic output and a stable key only for identity.

Application layouts normally configure `Align`, `Grow`, `Frame`, and related modifiers through `.With(...)`. Apply `Align` to the `Stack` whose children it places, and apply `Grow` to the direct child whose share of remaining main-axis space it controls. When implementing a custom `Layout`, `.LayoutValue<Key>(value)` remains available for uncommon typed metadata consumed only by the immediate parent layout.
