# Interaction and Indication

Transient interaction state, indication visuals, fills, and retained paint ordering are shared across every mounted node. `UiWindow` owns interaction recognition and ordered press edges; retained indication consumes that state without participating in input recognition. For gesture recognition and pointer arbitration, see [Gesture Recognition and Arbitration](gestures.md).

## Interaction state and ordered events

Public interaction types live in [indication.h](../../include/huxerui/indication.h). `InteractionState` is a coalescing snapshot of a mounted node's transient facts (`enabled`, `hovered`, `focused`, `focus_visible`, and `pressed`). It excludes component-owned controlled values such as selected, checked, text, validation, and progress. Unpressed is not a standalone visual state because an unpressed node can still be hovered, focused, disabled, selected, or checked.

`InteractionEvent` accompanies the snapshot with ordered edges (`Press`, `Release`, `Cancel`), an input source (`Pointer` or `Keyboard`), a Runtime-lifetime-unique `press_id`, and an optional node-local `position`. Keyboard events omit `position`, so keyboard-triggered ripples originate from the center of the resolved indication geometry. Ordered events are delivered even when the aggregate snapshot does not change, such as a second simultaneous pointer press while `pressed` is already `true`.

## Runtime ownership and dispatch

`MountedNode` stores `InteractionState`, `active_press_count` (where `pressed` equals `active_press_count != 0`), `resolved_border`, `resolved_corner_radii`, and an optional `indication_bounds_override`. Declarative `local_enabled` and `applies_disabled_appearance` (which marks the boundary applying disabled subtree opacity) are tracked separately from effective `interaction.enabled`, which reflects the full ancestor chain.

`PointerSession` tracks an interaction owner (`node` and `press_id`) independently from the ordinary pointer-event target. An ordinary click or pointer target starts the interaction when present; otherwise, an extension accepting `Observe` or `Capture` can establish interaction ownership on its node. Pointer sessions and the keyboard activation session retain separate press identities. Multiple simultaneous presses increment `active_press_count`, and every terminal event decrements only its matching `press_id`.

`UiWindow` emits one terminal `Release` or `Cancel` for every accepted `Press`. Scroll arbitration, native cancellation, pointer-ID replacement, disabling, keyboard focus loss, subtree deactivation, and unmount all terminate active presses through the same path. Semantic `Click` activation is decided separately after `Release` when the target's activation rules succeed.

For an ordinary pointer target, `UiWindow` applies each interaction edge in order:

```text
arbitrate input target
  -> commit InteractionState snapshot (UpdateInteraction)
  -> NodeExtension::OnInteraction(node, state, event)
  -> specialized pointer or key callback
  -> semantic Click activation (if release rules succeed)
```

Because an extension can only establish `Observe` or `Capture` while handling its initial pointer event, `UiWindow` publishes that extension-owned `Press` immediately after recognition and follows the same snapshot-before-callback ordering for all subsequent updates. Disabling or deactivating a subtree cancels matching press sessions before publishing the inactive `InteractionState`. Unmount ends ownership and discards transient state immediately without calling an extension after its lifetime ends.

## NodeExtension integration and hover

`NodeExtension::OnInteraction()` in [modifier.h](../../include/huxerui/modifier.h) receives the post-event `InteractionState` and optional `InteractionEvent` whenever the snapshot changes or an ordered edge occurs. It never emits a typed View event or triggers recomposition; extensions invalidate only their retained paint when visible output changes.

Newly mounted or replaced extensions receive their first snapshot only after `RefreshInteractionTree` resolves inherited enabled, focus, focus-visible, and hover state (gated by a private pending-sync flag). Compatible updates read `ViewNode::Interaction()` immediately and preserve retained animation state. Attaching `Indication` to a View without click, pointer handlers, or an accepting gesture does not make it an input target or block targets behind it.

Ordinary node hover follows the deepest interactive hit target and recomputes from the last pointer position after tree or layout changes. Public `ViewEvents::Hover` handlers independently receive `Enter`, `Move`, and `Leave` along the resolved branch without becoming interaction targets. Extension-specific `HoverHitTest()` and `OnHover()` serve behaviors whose active geometry differs from the node surface, such as `Tooltip` and `ScrollBar`.

## VisualFill, Background, Border, and CornerRadii

Normal appearance belongs to the component style or an explicit `Background` modifier; indication adds transient hover, press, and focus visuals around it. An opaque pressed fill covers the normal background by painting after it and fading out. Component-specific disabled, selected, checked, and invalid styles live in their owning component styles.

Shared paint values live in [paint.h](../../include/huxerui/paint.h) (`Brush`, `LinearGradient`, `RadialGradient`, `GradientStop`, `ImageFit`, `ImageVariant`, `ImageFill`, `VisualFill`) and [geometry.h](../../include/huxerui/geometry.h) (`CornerRadii`). `VisualFill` stores either one `Brush` (`Color`, `LinearGradient`, `RadialGradient`) or one `ImageFill` (`ImageResource`, `ImageAsset`, or `VectorAsset` with fit, alignment, sampling, tint, and opacity). `ExternalTexture` cannot be used as a `VisualFill` because it carries producer lifetime and independent frame scheduling.

Gradient coordinates use normalized destination bounds and include an identity-by-default affine `Transform2D` applied in normalized space before destination mapping. That transform affects gradient sampling only, leaving geometry, clipping, hit testing, and damage unchanged. Gradient stop offsets must be finite, lie in `[0, 1]`, be nondecreasing (equal offsets create hard transitions), and contain at least two stops.

`ImageResource` stays unresolved in public Theme and modifier values and resolves against the effective resource context during mounted reconciliation before the retained modifier is installed. Platform renderers never resolve resources, and unchanged retained sequences never repeat lookups. Resource-context changes invalidate affected application and layer Views so recomposition resolves current assets before the next paint recording.

`Background` ([modifier.h](../../include/huxerui/modifier.h)) takes a `VisualFill` (constructing directly from `Color` for solid fills), whereas `Foreground` is color-only. `Border` ([modifier.h](../../include/huxerui/modifier.h)) is a color-only outline with finite non-negative per-edge `EdgeInsets widths` (`Border(color, width)`, `Border(color, widths)`, or `Border::Top/Right/Bottom/Left/Horizontal/Vertical`) painted in the foreground above content and clipped children while following the node's resolved corner radii; combining an absent or transparent `Background` with `Border` draws a pure outline, and a zero-width `Border` suppresses an inherited or normal border. `CornerRadius` is the View modifier applying `CornerRadii` geometry without giving `CornerRadii` reconciliation behavior.

`PaintContext::DrawRect`, `FillPath`, and `StrokePath` accept `Brush` directly. Rounded rectangles preserve all four radii and use the rectangle as Brush bounds, and `ImageFill` expands into image or vector commands under a rounded or path clip. Every supported renderer resolves `Brush` inside each geometry command while opacity and blending stay separate presentation concerns.

## Indication composition and state resolution

`Button::Variant()` selects the declaration's defaults function. Before compiling modifiers, that function resolves one typed button style from the theme and applies its surface, disabled overrides and default indication together. Changing variants preserves the mounted button. An explicit `Indication` replaces the default regardless of where `Variant()` appears in the chain.

`Indication` ([indication.h](../../include/huxerui/indication.h)) is both a Theme/style value and a retained View modifier. It contains an `IndicationGeometry` (`layer_size`, `clip_corner_radii`), optional `focus`, `hover`, and `press` `IndicationLayer`s (optional fill, foreground, border, corner radii, shadow, backdrop, `IndicationPlacement`, and `enter`/`exit` `AnimationSpec`s), and an optional color-based `RippleEffect` (`color`, `placement`, `expansion`, `fade_out`, defaulting to linear curves). Passing an empty `Indication{}` disables built-in layers and ripples; component styles wrap it in `std::optional<Indication>` so `std::nullopt` inherits from Theme, a populated value overrides it, and `Indication{}` disables it.

`InteractionScheme` in [theme.h](../../include/huxerui/theme.h) stores the default `Indication`, `FocusRing` (`color`, `width`, and `offset` as the clear gap from the surface boundary to the inner edge of the centered stroke; zero width suppresses the ring), and `disabled_opacity`. Huxer Design uses hover and press layers with an independent keyboard focus ring; Material themes pair focus and hover layers with `RippleEffect` and a secondary-colored 3-unit-wide focus ring offset by 2 units.

State layers resolve in strict priority order: `disabled`, `pressed`, `hovered`, `focus-visible`, `normal`. Disabled nodes expose no transient layers and clear active state layers and ripples immediately. When pressed without a `press` layer, resolution can fall through to `hover` or `focus`; a present but empty `press` layer suppresses lower-priority layers to support ripple-only press feedback. Any absent `border` or `corner_radii` on the selected layer inherits the normal surface value, never a lower-priority interaction layer.

`FocusRing` is orthogonal to state layers and renders on any enabled `focus_visible` node, including a custom `Focusable` View without `Indication` and a keyboard-focused `SelectionArea`. Resolved `border` and `corner_radii` replace the normal surface values completely so thinning or suppressing a border never exposes a second outline underneath. The resolved corner radii apply uniformly to the normal background, state fill, border, bounded ripple, focus ring, and `ClipChildren` descendant clip without altering measurement, layout bounds, or pointer hit testing.

`IndicationGeometry` constrains only state fills and bounded ripples. An empty `layer_size` uses the node bounds, while an explicit size centers inside the node without changing layout (supporting compact targets on `IconButton`, `Checkbox`, or `Switch`). A dynamic `indication_bounds_override` published during geometry preparation takes precedence over `layer_size`. Empty `clip_corner_radii` follows resolved surface radii; explicit radii normalize to the resolved indication bounds before command recording.

Entering a state runs its `enter` animation, returning to normal runs the departing state's `exit` animation, and transitioning between non-normal states runs the target's `enter` animation. Border color, all four border edge widths, and all four corner radii interpolate independently from their currently presented values; state fill transitions animate opacity or crossfade between retained immutable source and target fills without per-frame resource lookup. Active ripples are ordered press visuals that can outlive `Release` or `Cancel`. Reduced motion resolves animations through the standard policy, normally snapping to target. Visual fills, geometry, ripples, and focus rings validate finite values, ranges, gradient ordering, non-empty assets, and animation specs eagerly when consumed by a View.

## Frame flow, paint ordering, and invalidation

Interaction never mutates a `Drawing` directly. `UiWindow` executes each frame in fixed stages:

```text
compose and reconcile Views
  -> measure and layout dirty nodes
  -> RefreshInteractionTree (resolve enabled, focus, focus-visible, hover)
  -> advance retained extensions and indication animations
  -> resolve presentation and NodeExtension::PrepareGeometry
  -> publish resolved_border, resolved_corner_radii, indication_bounds_override
  -> record dirty content and foreground drawings
  -> compute damage and commit RenderScene
```

`NodeExtension` ([modifier.h](../../include/huxerui/modifier.h)) participates through `PrepareGeometry(ViewNode&, TextMeasurer&)`, `PaintBehindContent()`, and `PaintAboveContent()`, signaling retained paint dirtiness via `InvalidatePaint(PaintInvalidation)` (`None`, `Content`, `Foreground`, `Both`; default `Foreground`). `RenderNode` splits recording across its two `Drawing`s:

```text
Content drawing:
  shadow
  normal background (resolved surface radii)
  BehindContent extensions (indication fill and ripple in indication geometry)
  node content

Children (clipped to resolved surface radii when ClipChildren is set)

Foreground drawing:
  resolved border (resolved surface radii)
  AboveContent extensions (indication fill and ripple in indication geometry)
  focus ring (resolved surface radii)
```

`IndicationExtension` owns animation controllers, active ripples, fill crossfades, and the presented border, corner radii and shadow. Backdrop overrides switch without interpolating filters and affect the surface before its background is painted. Changing a `BehindContent` visual dirties `Content`; changing an `AboveContent` visual or declarative border dirties `Foreground`; animated surface transitions (`border`, `corner_radii`, `shadow`) and cross-placement transitions dirty `Both`. Each active ripple captures its placement on `Press`, so later Theme or modifier updates affect only subsequent ripples. Changes to rounded descendant clips record damage for both previous and current transformed clip bounds.

## Custom indication and text selection overlay

Custom indication visuals suppress built-in layers with `Indication{}` and attach a custom `NodeExtension` that consumes `OnInteraction`, advances animation in `OnFrame`, and records paint in `PaintBehindContent` or `PaintAboveContent`. Unbounded effects and masked image/gradient/vector reveals follow this extension path; built-in ripples stay color-based and clipped to indication geometry.

The text-selection action toolbar is not a normal `MountedNode` subtree. It maintains overlay-local `InteractionState` per action and feeds the same private indication contract used by mounted nodes.
