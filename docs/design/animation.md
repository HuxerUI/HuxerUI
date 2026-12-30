# Animation and Scene Transitions

Retained motion covers animated scalar values, synchronized presentation properties, component motion, extensible scene and page transitions, and shared-element transitions. All animation advances during `UiWindow` frame construction so platform renderers never invent timing, interpolate framework state, or trigger per-frame recomposition. Ordinary View insertion/removal animation and layout animation are outside this subsystem. For navigation page configuration, see [Navigation](navigation.md#page-transition-customization).

The subsystem is structured in four layers:

```text
TimingCurve and AnimationSpec   (immutable motion descriptions)
  -> MotionController           (retained scalar executor)
  -> Animated<T> / ViewMotion   (presentation projection without recomposition)
  -> component motion, Transition scene/page transitions, shared transitions
```

## Timing and playback

Public animation types live in [animation.h](../../include/huxerui/animation.h). `TimingCurve` accepts named `Easing` curves (`Linear`, `EaseIn`, `EaseOut`, `EaseInOut`) or an explicit `CubicBezierCurve` whose control points must be finite with `x` coordinates in `[0, 1]`.

`AnimationSpec` supports four motion models:

- `SnapSpec`: immediate completion.
- `TweenSpec`: non-negative duration and `TimingCurve`. A zero-duration tween resolves after its optional delay and rejects repetition.
- `KeyframeSpec`: ordered `ProgressKeyframe` entries over one duration with strictly increasing fractions starting at `0` and ending at `1`; each keyframe owns the curve to the next.
- `SpringSpec`: stiffness and damping ratio evaluated analytically as a damped oscillator rather than frame-rate-dependent Euler integration; retargeting preserves velocity.

`AnimationPlayback` configures `delay`, optional `iterations` (`std::nullopt` means unbounded), and `RepeatMode` (`Restart` or `Reverse`). Tween and keyframe specs support repetition; `SpringSpec` allows only one iteration because repeating a physically settled oscillator has no single velocity-reset policy.

## MotionController and synchronized ViewMotion

`MotionController` ([animation.h](../../include/huxerui/animation.h)) is the public retained scalar executor used by built-in and custom `NodeExtension`s. It exposes current value, requested target, velocity, and running state. `Set()` snaps to a new target, `Seek()` sets value and velocity for gesture handoff or predictive interaction, `AnimateTo()` retargets from current state, and `Advance(frame)` returns whether the visible value changed along with frame-scheduling hints (`needs_frame`, `wake_after`). Completing a reversed iteration can leave the visible value at its origin without altering the requested target, so an unchanged declarative target does not restart completed motion.

`UiWindow` resolves `FrameInfo::reduced_motion` for each node before running extensions. `Advance(frame)` snaps active controllers to their targets under reduced motion. Selection indicators that discover their target in `PrepareGeometry()` use `Set()` in that case because `OnFrame()` has already run. Extensions that manage their own timing must also stop scheduling animation frames or blink deadlines.

`Animated<T>` pairs a declarative target with `AnimationSpec` and `AnimationPlayback` for built-in presentation modifiers (geometry values use independent scalar controllers internally).

`ViewMotion` is a retained modifier that projects one shared progress clock onto opacity, offset, scale, and rotation (applied in fixed rotation, scale, offset order) without animating layout, paint structure, or clipping:

```cpp
return content.With(
    ViewMotion{AnimateTo(selected ? 1.0F : 0.0F, TweenSpec{0.2, Easing::EaseOut})}
        .Opacity(0.6F, 1.0F)
        .Offset({-8.0F, 0.0F}, {})
        .Scale(0.96F, 1.0F)
);
```

Like other presentation modifiers, `ViewMotion` affects content, descendants, foreground drawing, clipping, and hit testing without changing measurement or placement.

## Presentation motion

`ViewMotion` and `PresentationEffect` sample the same transform and opacity tracks. Clamping applies to final opacity and scale, so a spring can overshoot the destination. A custom single-view effect returns `TransitionSample` without a clip or fragments. Evaluation runs under the same read-only rules as scene effects.

A retained layer advances a shared clock before its content samples that frame. A property with its own timing or an independent scrim uses an extra controller. The scrim and content share a single opacity group for an ordinary fade. Otherwise the scrim is painted separately so a fast fade does not dim the moving surface. Bottom sheets and drawers keep their size-dependent translation and gesture handling.

Reversing during playback retargets from the current values along the active path to avoid switching between different hidden endpoints mid-frame. After settling, the next direction uses its own geometry. Exit completes only when all active clocks have settled. The layer retains its existing input and focus policy until removal. Reduced motion resolves all clocks in the same frame.

## Scene transitions

`SceneTransitionHandle` (acquired via `UseSceneTransition()`) animates between two committed window composites around an explicit synchronous state mutation:

```cpp
auto scene_transition = UseSceneTransition();

return Button("Dark theme").OnClick([scene_transition, dark] {
  scene_transition.RunFromCurrentInteraction(
      Transition{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
      [dark] { dark = !dark; }
  );
});
```

Requests come in four forms: `Run()` (no origin), `RunFromView()` (captures a mounted `ViewHandle`'s presentation center before mutation), `RunAt()` (explicit window-local logical `Point`), and `RunFromCurrentInteraction()` (reads `UiWindow`'s dynamic synchronous input-dispatch origin). Pointer dispatch records the exact window-local pointer position inherited by nested semantic activations, whereas keyboard and accessibility activation supply the activated View's presentation-bounds center. The origin is scoped to synchronous dispatch, restored across nesting and exceptions, and cleared on exit; calling `RunFromCurrentInteraction()` outside that scope (such as in an async continuation) throws `std::logic_error`.

`SceneTransitionService` executes requests in sequence:

```text
freeze committed composite -> run synchronous mutation -> build/commit new tree
  -> composite frozen outgoing + live incoming via progress -> release frozen scene
```

The new tree owns input, focus, text input, text selection, semantics, resources, and window appearance immediately; the frozen old scene is visual-only. Whole-scene transitions are one-shot (optional delay, no repetition) and reject undamped/non-settling springs or invalid timing with `std::invalid_argument` before mutation. Starting a new request freezes the currently committed composite and replaces the active transition without queuing; repeated interruptions can carry earlier composite structure with no constant-memory guarantee. Recursive scene requests from a mutation or effect evaluation throw `std::logic_error`. Mutation exceptions propagate without rolling back prior writes. Reduced motion runs the mutation and skips capture and animation. Viewport changes that invalidate frozen logical coordinates end the transition, and disconnecting the service releases active data and rejects later handle calls.

`FrozenScene` is a private deep copy of the committed `RenderNode` hierarchy and `Drawing`s with independent node IDs and shared immutable image/vector resources; it holds no mounted nodes, scopes, handlers, semantics, IME clients, or platform objects. `DrawExternalTextureCommand` keeps its producer reference and displays current frames. `PlacePlatformViewCommand` is excluded from `FrozenScene`: removed `PlatformView`s disappear immediately, and when the live scene contains a `PlatformView`, effects fall back to fading the frozen scene above the unmodified live scene because native views do not participate in arbitrary group opacity or circular clipping. Active scene transitions report full damage until completion, after which normal incremental damage resumes.

Scene transitions and Navigation are independent owners. Placing a navigation mutation inside a scene transition runs both clocks independently; specify an immediate `PageTransition{}` when only scene-level motion is wanted.

## Extensible transitions

`Transition` ([animation.h](../../include/huxerui/animation.h)) describes one outgoing/incoming visual effect paired with an `AnimationSpec` and optional non-negative delay. Default-constructed `Transition{}` completes immediately. Effect types must be copyable and equality-comparable and are privately type-erased. Non-settling springs and invalid timing throw `std::invalid_argument` before execution starts.

### Effect evaluation and ClipShape

Custom effects implement `TransitionFrame Evaluate(const TransitionContext&) const` and optionally `void Paint(PaintContext&, const TransitionContext&) const`:

```cpp
struct LiftTransition {
  float distance = 32.0F;

  TransitionFrame Evaluate(const TransitionContext& context) const {
    const float progress = std::clamp(context.progress, 0.0F, 1.0F);
    TransitionFrame frame;
    frame.outgoing.opacity = 1.0F - progress;
    frame.incoming.opacity = progress;
    frame.incoming.transform.translate_y = distance * (1.0F - progress);
    return frame;
  }

  bool operator==(const LiftTransition&) const = default;
};
```

`TransitionContext` provides `progress`, container-local logical `bounds` (stack bounds for navigation, viewport for scenes), and optional container-local `origin`. `TransitionFrame` returns `outgoing` and `incoming` `TransitionSample`s (`transform`, `opacity`, optional `clip`, optional `fragments`) and `TransitionOrder` (`OutgoingAbove` or `IncomingAbove`). On each side, `transform` applies in container coordinates before `clip`, and the owner's outer clip always enforces its boundary.

`Evaluate()` and `Paint()` must be pure and deterministic: they may not call composition hooks, mutate `State`, retain node/window references, or rely on invocation counts. `Paint()` records decoration above both sides, clipped to the container, using the exact stored sample context and a balanced drawing stack. Gesture progress stays in `[0, 1]`, while springs and curves can overshoot; finite opacity clamps to `[0, 1]`, whereas non-finite values or invalid clips throw `std::invalid_argument` before render commit (never rolling back accepted state mutations or committing partial frames). Effects must join the stable outgoing presentation at `0` and incoming at `1`; completion is controlled by executor settling rather than merely crossing `1`.

`ClipShape` ([vector.h](../../include/huxerui/vector.h)) constructs validated clipping geometry via `Rectangle`, `RoundedRectangle`, `Circle`, and `FromPath` (default `PathFillRule::NonZero`, optional `EvenOdd`), throwing `std::invalid_argument` on non-finite values or negative extents/radii. An absent `std::optional<ClipShape>` adds no clip; an empty shape clips all content. Shared rendering converts `ClipShape` to `RenderClip` (`PushClipCommand` / `PushPathClipCommand`) without exposing renderer internals to effects.

Built-in effects (`FadeTransition`, `SlideTransition`, `ScaleFadeTransition`, `CircularRevealTransition`) use this same evaluation path and cover 2D affine transforms, group opacity, rect/path clips, and draw order. `Transition::Reversed()` (with an optional replacement `AnimationSpec`) evaluates the original effect at `1 - progress`, swaps outgoing and incoming samples (including fragments), reverses `TransitionOrder`, and passes reversed progress to `Paint()` while keeping decoration above both sides.

### Fragment composition

A non-empty `TransitionSample::fragments` vector replaces the single-source fast path with flat `TransitionFragment` regions drawn in declaration order. Each fragment applies its `source_clip` in container coordinates before its fragment `transform`, followed by the side's common `transform` and final `clip`; opacities multiply. Regions need not partition or cover the source.

`FragmentRenderGroup` privately caches cloned `RenderNode`s with independent instance IDs (never sharing one `RenderNode*` across distinct transforms, since damage and backend caches key on node identity) and refreshes copied `Drawing`s only when source revisions change. Source pages stay mounted once without duplicating composition or native view lifecycles. During Navigation sampling, if a fragmented side contains a `PlatformView`, the operation falls back to a fade without decoration before presentation, geometry, input, and semantics settle.

Internally, `NodePresentation` holds intersecting `ClipShape`s, fragment descriptors, and a private sibling `z_index` (used by Navigation to stack transition participants; shared by render order and reverse-order hit testing). Implementation lives across `src/runtime/animation.cpp`, `src/runtime/transition.cpp`, `src/runtime/transition_internal.h`, and `src/graphics/path.cpp`.

## Shared transitions

`SharedElement(key)` animates one retained visual between source and destination bounds; `SharedBounds(key)` crossfades two distinct visuals inside the moving rectangle. Both are retained modifiers in [animation.h](../../include/huxerui/animation.h) whose keys accept signed integers, unsigned integers, enums, and strings in an identity domain separate from `View::Key` (signed and unsigned keys stay distinct).

### Operation scope and matching

Navigation pairs marked descendants across outgoing and incoming pages during `Push`, `Pop`, and `Replace`, driven by the page clock and predictive progress. Local shared transitions pair committed descendants inside a stable mounted container before and after an explicit mutation:

```cpp
auto transition = UseSharedTransition();
auto expanded = UseState(false);

return Column {
  Button("Toggle").OnClick([transition, expanded] {
    transition.Run(TweenSpec{0.45, Easing::EaseInOut}, [expanded] { expanded = !expanded; });
  }),
  Stack {
    Image(product.image).With(
        Frame{expanded ? 200.0F : 96.0F, expanded ? 200.0F : 96.0F},
        SharedElement(product.id)
    ),
  }.With(Frame{.height = 240.0F}, transition.Scope()),
};
```

`SharedTransitionHandle::Scope()` attaches to at most one mounted View whose identity must survive the mutation (the scope owner itself is not a candidate). `Run()` requires a connected scope on its UI thread, a valid one-shot `AnimationSpec`, and a non-empty synchronous mutation. Timing validates before mutation; endpoints and bounds outputs validate after destination layout. Recursive local or scene transition requests from a mutation or evaluator throw `std::logic_error`. `SnapSpec` and reduced motion run the mutation and skip capture and playback.

Key uniqueness is scoped to the operation range (one per navigation page, or one before and after a local mutation). Duplicate keys, mismatched marker kinds (`SharedElement` vs `SharedBounds`), or nested matched ancestor/descendant regions throw `std::invalid_argument`. Nested local scopes are transparent to matching, independent scopes may reuse keys concurrently, an active outer operation ends inner shared sessions (inner `Run()` still executes its mutation), and multiple scopes on one node grant outer precedence to the later declaration. Nested `NavigationStack`s are hard matching boundaries even inside an outer local scope. Matching runs once after layout, before render suppression and page-fragment capture; unmatched local nodes adopt the new state immediately, and replaced source nodes unmount normally while their paint snapshots survive.

### Bounds evaluation and reversal

Bounds are axis-aligned rectangles in container-local logical coordinates excluding page-effect transforms, opacity, and clips. Default interpolation is linear; `.BoundsTransform(effect)` accepts a pure, copyable, equality-comparable value providing `Rect Evaluate(Rect from, Rect to, float progress) const` that preserves exact endpoints at `0` and `1` and yields finite non-negative dimensions. Progress may overshoot; crossfade opacity clamps to `[0, 1]`.

`Push` and `Replace` prefer the destination's bounds transform and `SharedElement` content; `Pop` prefers the departing page's configuration and content and samples swapped rectangles at `1 - progress` so predictive seeking and cancellation retrace the same path. When the preferred side omits a custom bounds transform, the opposite side supplies it. Local `SharedElement` displays the committed source visual; `SharedBounds` blends both sides. Pair draw order follows destination paint order for local, `Push`, and `Replace`, and departing paint order for `Pop`.

### Shared retention and fallback

The private `SharedTransitionSession` (`transition_internal.h`, `shared_transition.cpp`) holds pair metadata, immutable subtree captures, and synthetic render wrappers with independent node IDs; Navigation or local `SharedTransitionCoordinator` drives progress. `UiWindow` invokes `PrepareSharedTransitions` after layout and presentation geometry settle, before input/semantics publication and scene assembly.

Captures reuse normal content and foreground recording, suppressing real source/destination painting before page fragments copy their sources. Final draw order inside the container clip is: page content and fragments, shared visuals (unaffected by page transforms), `Transition::Paint` decoration, then window layers. Navigation pages stay non-interactive during transitions; local scopes exclude content interaction without applying disabled styling while external controls stay usable.

| Condition | Behavior |
| --- | --- |
| Missing counterpart, empty/unavailable paint, unrealized virtual item | Skip pair and keep ordinary drawing |
| `PlatformView`, `ExternalTexture`, or nested fragment rendering inside marked subtree | Skip pair (native views and producer pixels are not frozen) |
| Rotation, skew, mirrored transform, or partial ancestor clip | Skip pair; rectangular ancestor clips must contain the full region |
| Rounded or path ancestor clip | Rounded uses conservative inner rectangle; path makes descendants ineligible |
| Own node clip | Retained with captured content |
| Unrequested target geometry/content change, keyed child reorder/replace, or navigation participant replacement | End affected pair and restore surviving originals |
| Owner coordinate space, viewport, or visibility change | Release shared visuals (navigation may finish its page effect) |
| Completion, failure, scope removal, or `UiWindow` retirement | Clear published overlay links and release retained paint data |

Subtrees capture once per operation (text scales or crossfades without glyph morphing or re-wrapping). Consecutive local `Run()` calls freeze each committed shared composite as the next source, while same-frame mutations coalesce intermediate visuals; retargeting does not guarantee velocity continuity or bounded memory across repeated interruptions.
