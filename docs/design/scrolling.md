# Scrolling and Pull-to-Refresh

Mounted scroll containers own clamped content offsets, nested input transactions, fling momentum, overscroll presentation, and scrollbar metrics. Pull-to-refresh (`RefreshBox`) builds on the same nested overscroll handoff with no `RefreshBox`-specific logic in `UiWindow`. For application usage, see [ScrollView](../guide/layout.md#scrollview) and [RefreshBox](../guide/layout.md#refreshbox); for virtual realization and offset commits, see [Layout and Virtualization](layout.md#virtual-geometry-and-offset-corrections). Public types live in [scroll.h](../../include/huxerui/scroll.h) and [view.h](../../include/huxerui/view.h).

## Mounted offset ownership

A mounted scroll container owns one clamped content offset per enabled axis. Two-axis containers share one viewport and clip while maintaining independent controller connections, momentum, and overscroll per axis. `ScrollMetrics` exposes current offset and extents. A disabled container still accepts programmatic requests from its connected `ScrollController` while rejecting user scrolling and focus reveal.

Ordinary `ScrollView` measures its child with an unbounded maximum along enabled axes; `FillViewport()` raises each enabled-axis minimum to the bounded viewport extent (or preserves the incoming minimum on an unbounded axis), a policy shared by the `Tabs` strip. Ordinary offset updates adjust the retained children transform, whereas virtual layouts update their realized item range and placements. `ScrollBar` retains only its own interaction, visibility, and paint state, deriving thumb geometry from its owner's `ScrollMetrics` and Theme style.

## Platform scroll input

Adapters normalize wheel and touchpad streams into `ScrollInputEvent` ([event.h](../../include/huxerui/event.h)) with a window position, signed content-offset deltas in DIPs, `ScrollInputKind` (`Wheel` or `Touchpad`), `ScrollInputPhase` (`Begin`, `Update`, `End`, `Cancel`, or `Momentum`), optional `release_velocity`, and `platform_momentum`. `Wheel` retains standalone single-update semantics (`ScrollSource::Wheel`), whereas `Touchpad` separates active finger contact (`Begin` / `Update` / `End` / `Cancel`, mapped to `ScrollSource::Touchpad`) from post-release OS inertia (`Momentum`, mapped to `ScrollSource::Momentum`). `UiWindow::HandleScrollInput()` returns the consumed components (`End` and `Cancel` return zero after closing active sessions) so hosts can forward unconsumed deltas.

Dispatch resolves the committed hit route: hitting a `PlatformView` leaves the event to the host; otherwise the deepest enabled node binding `ViewEvents::ScrollInput` receives the complete update once. Returning `true` consumes both axes; returning `false` enters the default nested scroll transaction without contacting ancestor raw handlers.

On `Touchpad` start (`Begin`, or the first `Update` without an open session), `UiWindow` locks the hit route to the deepest enabled scroll container or `ViewEvents::ScrollInput` target so cursor drift across nested scrollables mid-swipe never jumps targets, and immediately stops any active `ScrollMotion` along that route. Active contact emits `ScrollActivity` `Begin` -> `Update` -> `End` (populated with `release_velocity`) or `Cancel` on participating containers, canceling cleanly if a locked target unmounts, loses layout participation, disables, or when discrete `Wheel`, pointer `Down`, or window deactivation/minimization intervenes.

When `platform_momentum` is `false` on `Touchpad` `End` (Linux GTK 4, Windows touchpad-wheel fallback, and synthetic `UiTest` streams), `UiWindow` offers `release_velocity` (from `ScrollInputEvent::release_velocity` such as GTK 4 `::decelerate`, or its ~80 ms weighted recent-sample estimator) through `ApplyPreFling` and starts `ScrollMotion::StartMomentum` (`ScrollSource::Momentum`) on the innermost eligible container. When `platform_momentum` is `true` (macOS AppKit `momentumPhase` and Windows `DIRECTMANIPULATION_INERTIA`), `End` notifies active containers without starting a duplicate internal `ScrollMotion`, and subsequent `ScrollInputPhase::Momentum` updates execute clamped scroll transactions under `ScrollSource::Momentum` until completed or suppressed by pointer `Down`, key press, discrete `Wheel`, or a new `Touchpad` `Begin`.

GTK 4 configures `GtkEventControllerScroll` with `GTK_EVENT_CONTROLLER_SCROLL_BOTH_AXES | GTK_EVENT_CONTROLLER_SCROLL_KINETIC`, preserving `1.0F` DIP surface deltas (`40.0F` DIPs per discrete wheel detent) and pairing `scroll-end` with `decelerate` into one terminal `End` carrying hardware-timed velocity. Win32 polls `DirectManipulation` synchronously during frame commit and paces active `RUNNING` / `INERTIA` frames to VSync (with a 120 Hz idle fallback only while awaiting initial contact transition), suppressing duplicate `IMDT_TOUCHPAD` wheel messages while owning the contact and synthesizing `Touchpad` phases with idle-timer `End` when falling back to `WM_MOUSEWHEEL` / `WM_MOUSEHWHEEL`. AppKit maps `NSEvent.phase` to `Touchpad` contact with `platform_momentum` and `NSEvent.momentumPhase` to `ScrollInputPhase::Momentum`, while Web preserves safe `Wheel` defaults where `WheelEvent` exposes no gesture-phase separation.

## Nested scroll transaction

For each nonzero axis, `UiWindow` selects eligible scroll containers along the committed hit route. On direct touch, reversing direction consumes active overscroll first. Remaining signed delta then flows in four stages:

1. **Pre-scroll**: callbacks on participating scroll containers run outer-to-inner in modifier declaration order.
2. **Clamped offsets**: containers consume delta inner-to-outer within their clamped bounds.
3. **Post-scroll**: callbacks run inner-to-outer in reverse modifier order, receiving both consumed and remaining delta.
4. **Terminal overscroll**: on direct touch, the outermost eligible container can accept remaining delta as overscroll for that direction.

Extension callbacks return the actual amount consumed, which must be finite, match the available sign, and stay within the available magnitude; invalid returns throw `std::logic_error`. In a two-axis transaction, one axis can hit a boundary while the other continues consuming.

## Direct drag, fling, physics, and overscroll

Direct touch, mouse, and pen dragging enters through [PointerSession](gestures.md) arbitration once movement crosses slop. Single-axis recognizers compete in the dominant direction; two-axis containers accept on either axis and dispatch both components along their committed route. Touch can accept at a boundary when overscroll is enabled for that direction, whereas mouse and pen require scroll capacity.

On a fling-eligible release, pre-fling callbacks offer velocity outer-to-inner before starting momentum. The momentum owner integrates velocity through the clamped offset path; upon hitting a boundary, remaining velocity is offered to post-fling callbacks before the nearest compatible ancestor continues it, following the same per-axis sign and magnitude rules.

Primary `Down` stops motion on every axis of each scroll container on the hit route. If a touch interrupts momentum on any axis, its `PointerSession` remains open for competing gestures. When the finger lifts without an owner, the session delivers `Cancel` instead of `Up` before focus, selection, or tap recognition can commit. Stopping overscroll settlement alone does not consume the tap. Mouse and pen releases keep their usual behavior.

`ScrollPhysics` ([scroll.h](../../include/huxerui/scroll.h)) supplies thresholds, decay, resistance, and settlement curves, with a modifier overriding the platform default for that container. Reduced motion stops momentum and clears settling overscroll on the next frame.

Overscroll is a separate presentation translation applied to clipped content—including `PlatformView`s—preserving layout, virtual realization range, clamped `ScrollMetrics`, and semantic scroll position. Leading and trailing eligibility track independently; release and cancellation settle the displacement, and disablement, lost layout participation, or unmount clear active motion immediately.

`ScrollActivity` notifies mounted extensions of axis, source, phase, delta, and current metrics, reporting `ScrollSource::Overscroll` during settlement. At a terminal direct notification, a retained behavior can take over the displacement and apply an equivalent descendant transform in the same commit.

## Programmatic and semantic scrolling

`ScrollController` updates, focus and text-input reveal, scrollbar dragging, drag-and-drop auto-scroll, and semantic scroll actions all mutate clamped offsets through the same path. Direct requests target one container; focus reveal can adjust several ancestors independently using the target's current geometry (in a two-axis container, choosing the nearest offset exposing as much as fits per axis, leaving axes already covering the viewport unchanged).

A `ScrollController` can queue one initial request before first attachment; detached controllers never replay requests from a previous attachment. Single-axis virtual item jumps refine estimated offsets until measured placement agrees, while a newer request or intervening scroll cancels pending alignment. Two-axis virtual layouts provide `ItemBounds()` in content coordinates so each axis controller aligns the same rectangle and layout settles both together.

## RefreshBox

`RefreshBox` ([view.h](../../include/huxerui/view.h)) is a controlled pull-to-refresh container: it validates one non-empty child, emits `RefreshEvents::Requested` once per armed release or semantic Refresh action (never for programmatic state changes), and relies on the application's `refreshing` state to hold or settle presentation.

### Mounted structure and scroll handoff

`RefreshBox` mounts as one scroll-capable node with a private single-child layout that measures the child once under normal constraints, creating no extra `RecomposeScope`, `Layer`, or second `ScrollController`. Compatible updates preserve child state, focus, text editing, scroll offsets, extensions, `PlatformView`s, and `ExternalTexture`s; pull and settle frames update descendant presentation only, without recomposing or relaying out the child.

`RefreshBox` enables only leading vertical overscroll for `ScrollSource::Drag` (wheel and trackpad input never enter refresh). Inner scrollables consume offsets first until reaching their leading boundary. During direct dragging, shared scroll state owns the resisted overscroll offset and pointer capture/cancellation. On release or cancellation, the retained extension clears shared overscroll and seeds its `MotionController` with the identical visual displacement in the same commit so shared overscroll and retained translation are never simultaneously active.

The post-release state machine has four retained modes:

- **Idle**: accepts direct pulls and exposes the semantic Refresh action.
- **Awaiting commit**: emitted one request and awaits the next controlled `refreshing` value.
- **Refreshing**: holds at `RefreshBoxStyle::refresh_distance` and animates the indicator.
- **Settling**: returns displacement to zero before re-entering Idle.

Sub-threshold releases, cancellations, rejected requests, completion, disablement, and reduced motion all converge on the same cleanup path.

### Presentation and semantics

The root clips descendants, paints a foreground indicator reusing `ProgressCircle` geometry, and writes `NodePresentation::children_transform` (which resets before every extension frame so it cannot leak across replacement or unmount). When `RefreshBoxStyle::move_content_on_pull` is `false`, the extension omits retained displacement on descendants and offsets active leading overscroll so descendants stay stationary while the indicator tracks the pull and rests at `refresh_distance`. `RefreshBoxStyle` ([theme.h](../../include/huxerui/theme.h)) owns indicator visuals, trigger and refresh distances, settle motion, and pull resistance/maximum displacement compiled into `ScrollPhysics` (a later explicit `ScrollPhysics` modifier takes declaration-order precedence).

While idle and enabled, the container publishes one localized custom Refresh semantic action emitting `RefreshEvents::Requested`. While `refreshing` is `true`, it reports busy and suppresses the Refresh action; the decorative indicator creates no semantic nodes or announcements. Descendant semantics inherit the same committed presentation translation as rendering and hit testing, with no `RefreshBox` branches in `UiWindow` or platform adapters.
