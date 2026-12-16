# Gesture Recognition and Arbitration

Pointer interception, repeated taps, long presses, single-pointer drags, multi-pointer transforms, scrolling, and retained pointer extensions share one ownership and arbitration pipeline in `UiWindow`. Mounted interaction facts and indication visuals are defined in [Interaction and Indication](interaction-indication.md), scroll transactions in [Scrolling](scrolling.md), typed drag-and-drop in [Drag and Drop](drag-and-drop.md), and native view hosting in [Platform Content](platform-content.md#platformview-composition-input-and-semantics).

## Single pointer path

Every physical pointer sequence enters one shared arbitration pipeline:

```text
platform pointer event
  -> PlatformView or HuxerUI initial ownership (committed RenderComposition at Down)
  -> committed HuxerUI hit route
  -> PointerSession
       ├─ raw ViewEvents::Pointer (Down / Move / Up / Cancel while pending)
       └─ ownership resolution -> single owner
            (PointerIntercept / Click / Drag / LongPress / Transform / Scroll / DragSource / NodeExtension)
```

The committed `RenderComposition` decides initial ownership on `Down`. If a `PlatformView` wins `Down`, the native hierarchy owns the complete sequence and `UiWindow` creates no `PointerSession`. If HuxerUI wins `Down`, `UiWindow` owns the complete sequence and no `PlatformView` receives it. Ownership never transfers across the `PlatformView` boundary after `Down`. Platform adapters maintain host-level delivery until physical `Up`, `Cancel`, capture loss, or device loss; shared Runtime alone selects the gesture owner.

While recognition is pending, `ViewEvents::Pointer` (`Event<void(const PointerEvent&)>` in [event.h](../../include/huxerui/event.h)) reports the raw physical stream to the deepest ordinary pointer target. It cannot stop propagation, claim ownership, or capture a pointer; when any competing recognizer accepts, the raw target receives one `Cancel` update and no further events. Hover, `ScrollInputEvent` (wheel/trackpad deltas), and `TransformInputEvent` (OS-recognized desktop trackpad pinch/rotation gestures) do not represent owned Down-to-Up pointer sequences and operate outside `PointerSession` recognition.

## Pointer buttons and chords

`PointerButton` ([event.h](../../include/huxerui/event.h)) is a flag enum with `Primary`, `Secondary`, `Middle`, `Back`, and `Forward`. `Primary` and `Secondary` reflect system handedness roles rather than physical left/right buttons; touch contacts and pen tips use `Primary`, and pen barrel buttons use `Secondary`. Each `PointerEvent` carries `changed_button` (added or removed on `Down`/`Up`, `None` on `Move`/`Cancel`) and `pressed_buttons` (complete post-event mask, tested via `IsButtonPressed()`). Button state is tracked per pointer ID.

The first mouse button `Down` creates a `PointerSession`, and the final `Up` leaving `pressed_buttons == None` completes it. Additional button `Down`/`Up` updates follow that session's committed hit route. Raw `ViewEvents::Pointer` and `ViewEvents::PointerIntercept` receive complete chords.

Built-in activation, gestures, scrolling, text selection, and retained component interactions accept only unchorded `Primary` sequences. Pressing a second button cancels their pending or accepted state and quarantines standard recognition until all buttons release, while an accepted `PointerIntercept` keeps receiving chord updates. Secondary context-menu recognition is also unchorded; `Middle`, `Back`, and `Forward` have no built-in semantic actions.

## PointerSession and ownership resolution

`UiWindow` retains one `PointerSession` per HuxerUI-owned pointer containing its committed hit route, optional raw target, ordered recognitions, optional owner, fixed-capacity movement samples, and a quarantine bit. Each recognizer returns `Continue`, `Accept`, or `Reject` on an update; rejected recognitions deactivate, and at most one owner is recorded per session. Multi-pointer recognizers (`TransformGesture`) are referenced by multiple sessions, and `UiWindow` resolves all participating sessions atomically before publishing output.

Recognitions are collected along the committed hit route from deepest mounted node to root. On each node, `ViewEvents::PointerIntercept` runs first, followed by retained-modifier recognitions in reverse declaration order, followed by built-in Tap or Scroll recognition. The first recognition to return `Accept` owns the sequence.

Immediate recognizers resolve before raw `Down` is published, so a `PointerIntercept` returning `true` or a `NodeExtension` returning `Capture`/consumed on `Down` claims ownership without emitting a spurious raw `Down`/`Cancel` pair. Otherwise `UiWindow` installs the pending `PointerSession` before emitting raw `Down` so a handler that dismisses a `Layer` can safely quarantine that session.

Ownership acceptance commits state before invoking application or framework callbacks:

```text
record owner
  -> reject remaining recognitions
  -> cancel raw target and previous pressed interaction
  -> publish owner output
```

An escaping exception therefore cannot leave dual owners or pending recognitions behind. Once accepted, the owner receives `Move`, `Up`, and `Cancel` outside its original bounds. Focus and pressed interaction are session side effects. Mouse and pen focus occur on primary `Down`. Touch normally defers focus until a confirmed tap or text selection long press and cancels it when scrolling wins.

The innermost explicit `PreventFocusChange` on the hit route controls automatic pointer focus. A protected press skips focus resolution entirely, including clearing focus when there is no focusable target. A deferred focus change also checks the current route before committing, since movement or recomposition may have changed the policy. The modifier does not consume the event or create a hit target.

## Pointer interception

`ViewEvents::PointerIntercept` (`Event<bool(const PointerEvent&)>` in [event.h](../../include/huxerui/event.h)) allows application code to observe a physical pointer sequence and synchronously claim ownership:

```cpp
return content.On<ViewEvents::PointerIntercept>([](const PointerEvent& event) {
  return ShouldTakePointer(event);
});
```

An enabled interceptor participates in press hit testing even when it is the only binding. The raw pointer and click targets are resolved independently on that same route. The same press target takes precedence over title bar dragging and a `PlatformView` behind it. Within the shared View tree, an interceptor alone does not affect wheel, trackpad transform, cursor, or hover hit testing.

Returning `false` on `Down` or `Move` keeps recognition pending. The first candidate returning `true` becomes sole owner before later candidates see that update. After acceptance, the node's current binding receives `Move`, `Up`, and `Cancel` out of bounds and later return values are ignored. Pending interceptors that saw the sequence receive `Cancel` once if another recognizer wins. Removal, disablement, incompatible replacement, or unmount never transfers ownership. Because interception advances only on `PointerEvent` dispatch, stationary deadline recognition uses retained recognizers (`LongPressGesture` or delayed `DragGesture`).

## Click, repeated taps, and context-menu requests

`ViewEvents::Click` is semantic activation shared by pointer taps, keyboard activation, and accessibility `Invoke`. An internal tap recognizer attaches to the deepest eligible node declaring `Click`, `MultiTapGesture`, or both. It stays pending through movement and accepts on `Up` when release hit rules pass; if a descendant disqualifies at release, resolution continues up the committed route to an eligible ancestor. Raw `Up` fires before tap output.

A successful tap feeds both semantic `Click` and retained `MultiTapGesture` (`count >= 2`, in [gesture.h](../../include/huxerui/gesture.h)) on the same node without delaying or suppressing `Click`. `MultiTapGesture` emits `MultiTapEvents::Recognized` when successive taps complete on the same mounted modifier identity with a compatible pointer device kind within configured distance and interval thresholds. Competing owners, cancellation, disablement, or deactivation reset incomplete tap accumulation.

`ViewEvents::ContextMenuRequested` (`Event<void(Point)>`, window-local logical position) resolves an unchorded `Secondary` tap for the deepest enabled bound node on the committed route (nodes with only this binding are hit-eligible for `Secondary`), or fires on the Context Menu key and `Shift+F10` at the focused View's presentation-bounds center. Binding presence claims the request with no parent fallback; movement outside release rules, chords, `PointerIntercept`, cancel, disable, or removal reject it. Touch `LongPressGesture` is not converted into `ContextMenuRequested`. Applications place menus with `MenuHandle::ShowAt()`. `PlatformView` keeps native context menus, and Web suppresses pointer-initiated browser context menus only when HuxerUI claims the request.

## Built-in gesture modifiers

Public gesture modifiers, event keys, payloads, and `GestureSettings` are declared in [gesture.h](../../include/huxerui/gesture.h) and attached via `.With(...)` / `.On<...>(...)`:

- **`LongPressGesture`** (`LongPressEvents::Started`, `Ended`, `Canceled`): tracks one pointer within movement tolerance until its deadline, scheduled directly by `UiWindow` without per-frame polling. Exceeding movement tolerance before the deadline rejects silently; reaching the deadline accepts and emits `Started`, `Up` emits `Ended`, and mounted abnormal termination emits `Canceled`.
- **`DragGesture`** (`DragEvents::Started`, `Changed`, `Ended`, `Canceled`): recognizes a single pointer across an optional `axis` (free 2D or `Horizontal`/`Vertical`) after crossing `minimum_distance`. Acceptance emits `Started` followed by `Changed` with accumulated translation from `Down` in the same dispatch; `Ended` reports terminal `velocity` in logical pixels per second (consumers own fling physics; there is no separate `FlingGesture`). A nonzero `minimum_press_duration` implements long-press-then-drag, rejecting pre-deadline movement beyond tolerance and emitting zero-translation `Started` at the deadline.
- **`TransformGesture`** (`TransformEvents::Started`, `Changed`, `Ended`, `Canceled`): recognizes incremental `pan`, multiplicative `scale` (root-mean-square spread around centroid), and clockwise `rotation` in radians (downward Y) from either two or more same-device-kind pointers on the same mounted modifier or OS-recognized desktop trackpad gestures delivered through `UiWindow::HandleTransformInput(TransformInputEvent)` (`device_kind == PointerDeviceKind::Trackpad`, `pointer_count == 0`). For multi-pointer input, the first pointer leaves recognition pending so single-pointer gestures can still win; a second pointer accepts immediately and atomically owns both sessions without stealing an already-accepted single-pointer owner, adding or removing pointers while at least two stay active rebases geometry with an identity `Changed`, and dropping below two emits `Ended` and quarantines the remaining pointer. For trackpad input (`macOS` AppKit `magnifyWithEvent:`/`rotateWithEvent:`, `Linux` GTK 4 `GtkGestureZoom`/`GtkGestureRotate`, `Windows` DirectManipulation Precision Touchpad zoom, and `Web` Safari `gesture*` / `ctrlKey` pinch-wheel with fallback to `ScrollInput`), `Begin` locks the deepest enabled `TransformGesture` target (yielding to `PlatformView`) with a frozen node-to-window transform, emits identity `Started`, delivers all non-identity deltas through `Changed`, and completes with identity `Ended` or `Canceled` (terminating cleanly on disablement, modifier removal, layer dismissal, unmount, or escaping exceptions).

```cpp
return Canvas(content)
    .With(TransformGesture{})
    .On<TransformEvents::Changed>([=](const TransformEvent& event) {
      offset += event.pan;
      scale *= event.scale;
      rotation += event.rotation;
    });
```

## Coordinates and settings

Recognizers snapshot the owning node's coordinate transform at creation and use it for the entire gesture, so moving or transforming the target in response to deltas does not feed back into later node-local coordinates. Gesture events expose both frozen node-local and current window-local logical coordinates (distances in logical pixels, velocities in logical pixels per second, rotation in radians).

`GestureSettings` ([gesture.h](../../include/huxerui/gesture.h)) is a single Runtime-level configuration supplying shared defaults (`pointer_slop`, `multi_tap_slop`, `multi_tap_interval`, `long_press_duration`). Platform `UiWindow` subclasses populate available system values (such as macOS's double-click interval) and use shared fallbacks elsewhere. Individual modifiers override only their optional fields, and each new recognizer snapshots its effective settings when created so compatible modifier updates do not reinterpret an active sequence.

## Scrolling, retained extensions, and text selection

Each compatible scroll branch contributes one internal recognizer that walks the session's committed route through the transaction in [Scrolling](scrolling.md). After movement crosses slop, the deepest container able to consume movement (or touch boundary with terminal overscroll enabled) accepts. Descendant `DragGesture` and ancestor scroll recognizers compete purely by route order and thresholds; a delayed drag rejects pre-deadline movement, allowing scrolling to win.

`NodeExtension::OnPointer` ([modifier.h](../../include/huxerui/modifier.h)) participates independently for each pointer. On `Down`, `Capture` or `Handled` claims the sequence, `Observe` stays pending, and `Ignored` rejects further delivery for that pointer. `CancelTarget` claims ownership and cancels the raw target. When a parent `TransformGesture` takes ownership, each pending observation receives one `Cancel` before the transform starts. This ends the observation even if the finger remains on the screen.

Immediate controls (`DrawerLayout`, `BottomSheet`, `ScrollBar`) use `OnPointer` directly, while deadline-based behaviors such as `Tooltip` touch long press use the internal recognizer path.

`TextSelectionOverlay` is the sole pre-route arbitration entry because its committed handles and action menu are not mounted View nodes. When `Down` hits overlay geometry, it becomes the direct `PointerSession` owner, blocking underlying targets and sharing standard owner cancellation. Editor selection contributes private recognizers from the mounted text-selection capability to manage grapheme-aware ranges and IME coordination.

## Hover and pointer cursors

`ViewEvents::Hover` ([event.h](../../include/huxerui/event.h)) reports `Enter`, `Move`, and `Leave` for mouse and pen pointers (touch never emits hover). `UiWindow` tracks one hover pointer identity, device kind, latest window position, and matched branch as a projection of the ordinary pointer hit route. Exact duplicate host positions suppress `Move`, and `UiWindow` re-evaluates the retained position after frame presentation geometry settles so layout, transform, clip, layer dismissal, or unmount changes emit `Enter` and `Leave` without synthetic movement.

Hover-only Views participate in hover routing without blocking `Click` or raw pointer targets behind them, and disabled Views participate because hover describes pointer presence. Nested bound Views each receive local coordinates, with `Enter`/`Move` delivered root-to-deepest and `Leave` deepest-to-root. Hover-capable `NodeExtension`s share the resolved branch (`HoverHitTest()` and `HoverWhenDisabled()` own custom geometry and disabled affordances; `Tooltip` restarts stationary hover delay and dismisses hover-owned surfaces on `Move`). Hitting a `PlatformView`, exiting the window, or cancelling pointer input emits `Leave` and clears hover state.

`PointerCursor` ([modifier.h](../../include/huxerui/modifier.h)) is a property modifier storing an optional `PointerCursorKind` in `ViewProperties`. Cursor resolution scans the committed hit route (extended with cursor-bearing nodes, including disabled nodes) deepest-to-root without consuming input or blocking siblings behind cursor-only overlays. An explicit `PointerCursorKind::Default` stops ancestor fallback; hitting a `PlatformView` resolves the HuxerUI surface to `Default` so the native hierarchy owns the cursor. `UiWindow` resolves cursor state on mouse/pen input and after `BuildFrame()` presentation settles, restores `Default` on cancel, ignores touch, and forwards the resolved kind through `UiWindow::SetPointerCursor()`.

## Layers, cancellation, and quarantine

`LayerStack` entries are mounted nodes in the root tree, so reverse child hit testing naturally visits frontmost layers before application content. Layer pointer policies determine hit-route contributions: `PassThrough` contributes nothing, `Content` contributes hit layer geometry, and `Barrier` contributes a full-viewport barrier target behind layer content. `PlatformView` inside a layer follows the same exclusive `Down` arbitration.

Layer dismissal deactivates input before exit transitions finish, synchronously terminating and quarantining every active `PointerSession` whose route intersects the dismissed subtree (emitting raw `Cancel` and accepted `Canceled` to still-mounted targets). Remaining physical events cannot fall through to underlying content or a `PlatformView`.

Disablement, subtree deactivation, modifier removal, incompatible replacement, or unmount terminates recognition: mounted accepted modifiers receive `Canceled`, whereas unmounted modifiers are destroyed with no callback. Compatible reconciliation preserves recognizer identity and current bindings while retaining the active recognizer's snapshotted thresholds. `UiWindow` retirement discards sessions before unmounting nodes without invoking callbacks.

Whenever a HuxerUI owner disappears mid-sequence (including layer dismissal, unmount, `TransformGesture` dropping below two pointers, or an escaping handler exception), the `PointerSession` enters **quarantine**:

```text
clear raw target, interaction, recognitions, and owner
  -> retain PointerSession with quarantine flag set
  -> ignore remaining Move events
  -> remove session on physical Up or Cancel
```

Quarantine prevents a mid-flight physical sequence from retargeting newly mounted HuxerUI nodes or a `PlatformView`. Because ownership and terminal state commit before invoking mounted `Canceled` handlers, an escaping exception cannot leave a stale owner or duplicate cancellation.

## Accessibility and implementation ownership

Gesture modifiers do not synthesize accessibility semantics because physical motion does not convey domain intent. Applications must expose semantic actions or equivalent accessible controls for essential operations driven by `MultiTapGesture`, `LongPressGesture`, `DragGesture`, or `TransformGesture`.

Implementation responsibilities are split across [gesture.h](../../include/huxerui/gesture.h) (public modifiers, events, `GestureSettings`), `src/runtime/gesture.cpp` (retained modifiers and private recognizers), `src/runtime/gesture_internal.h` (private recognizer contract), and `src/runtime/runtime_pointer_interaction.cpp` (`PointerSession`, raw delivery, arbitration, hover/cursor resolution, and quarantine). `UiWindow` dispatches private recognizer capabilities without branching on concrete gesture or component types.
