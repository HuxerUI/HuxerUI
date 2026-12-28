# Rendering, Canvas, and Offscreen Capture

This document defines HuxerUI's retained render scene, incremental invalidation, frame transaction, damage tracking, vector `Path`/`Canvas`/backdrop drawing, and offscreen/snapshot capture. Public declarations live in [render_scene.h](../../include/huxerui/render_scene.h), [paint.h](../../include/huxerui/paint.h), [vector.h](../../include/huxerui/vector.h), [bitmap.h](../../include/huxerui/bitmap.h), [window.h](../../include/huxerui/window.h), and [app.h](../../include/huxerui/app.h).

## Retained render scene and local coordinates

```text
State / Environment -> dirty RecomposeScope -> ViewSpec diff -> MountedNode reconciliation
  -> local layout geometry -> retained RenderScene -> platform renderer
```

Layout geometry is always parent-relative (`size` and parent-relative `offset`; local bounds are `(0, 0, size)`), and paint commands are always node-local. Window and screen coordinates are boundary queries through ancestor transform chains (see [Mounted coordinate spaces](../guide/layout.md#mounted-coordinate-spaces)), so moving an ancestor never invalidates descendant measurement or paint.

Each `MountedNode` owns a stable `RenderNode` storing local `offset`, `transform`, `opacity`, `child_clips` stack (supporting nested rounded containers and scroll viewports), `children_transform`, `content` and `foreground` `Drawing`s (each with a recording revision), child pointers, `visible`, and `revision`. Traversal runs in fixed order:

```text
node transform & opacity -> content -> child clips -> children transform -> children -> foreground
```

Renderers composite each node's content, children, and foreground as one opacity group while replaying drawings in their original colors. `RenderNode::visible` is a subtree traversal gate derived from recorded paint bounds (not layout bounds), so unclipped overflow stays visible while effective child clips can cull invisible subtrees. Platform renderers own all native text, brush, path, and image caches and never branch on concrete components or modifiers.

## Layout caching and invalidation

`MeasureNode()` reuses its cached size and placements when measure-clean and incoming constraints, inherited safe-area insets, and title-bar geometry match exactly. Unchanged placement skips descendants; a changed offset advances layout revision for presentation/input without rerecording descendant paint; a changed local size dirties only the node's own content and foreground paint.

`RecomposeScope` owns composition invalidation. `MountedNode` tracks four internal dirty domains (`Layout`, `Paint`, `Presentation`, `Interaction`), populated by reconciling split internal layout, paint, and interaction style groups. Type-erased `LayoutValue` and retained modifier values compare by equality when available and invalidate conservatively otherwise.

- `TextField` text and layout configuration changes dirty ancestor layout; selection and composition-marker changes dirty paint only, with geometry-dependent scroll state prepared before paint.
- `ScrollView` offset updates `children_transform` without rewriting descendant layout or paint (virtual viewports still rerun their virtual policy without remeasuring stable realized items; unplaced subtrees hold pending viewport invalidation until placed again).
- Transform-only and opacity-only presentation changes retain `Drawing`s. Explicit foreground colors and active indication foreground propagate to opted-in content (isolated by activation boundaries), dirtying content recording without remeasurement.

### NodeExtension invalidation

`NodeExtension` calls protected `InvalidatePaint(PaintInvalidation)` (bound to its mounted owner for the extension's lifetime) to dirty content, foreground, or both drawings; outside `BuildFrame()` this also schedules a frame, while during `BuildFrame()` the current recording pass consumes it. `FrameResult` separately handles continuous/delayed wakeups and per-frame local presentation transforms (composed after earlier modifiers and before layout offset; a compatible extension keeps returning its final transform after stopping frame requests).

`PaintBehindContent` records after background and before content; `PaintAboveContent` records after descendants and the resolved border, before the focus ring. `PrepareGeometry()` runs after layout and presentation resolution with a borrowed `TextMeasurer` and final resolved transform so geometry snapshots (such as text layout or anchored-layer coordinates) stay pure during paint.

`InvalidateInterceptedPaint()` advances the selected extension's output revision independently of the original drawings. See [Paint Interception](paint-interception.md) for scope selection, lazy recording, and reuse across frames.

`Select`, `ComboBox`, and `TreeView` paint active and selected backgrounds with the row's resolved surface radii so the highlights follow the same corners as the default hover and press indications.

Outside `BuildFrame()`, invalidation schedules through the platform's absolute monotonic deadline API. `Runtime` never calls platform scheduling reentrantly during `BuildFrame()`; extension deadlines merge into `FrameCommit::next_frame_deadline`, which the platform schedules after presenting damage.

## Frame transaction, PlatformView slices, and damage

Each frame executes as one ordered transaction: apply `State` invalidations -> recompose dirty scopes -> reconcile changed `ViewSpec`s -> advance scroll motion -> measure dirty paths and realize virtual ranges -> commit local sizes/placements -> refresh enabled/focus/interaction -> advance extensions and `PrepareGeometry()` -> update `RenderNode` presentation -> scroll focused text input into view -> refresh text-input session (only when client sync revision, focused layout revision, or transform changed) -> publish immutable `SemanticFrame` -> record dirty content, foreground, and system-overlay `Drawing`s -> compute conservative `DamageRegion` -> publish `FrameCommit` (`RenderFrame` + `SemanticFrame` + optional `next_frame_deadline`) -> present platform damage -> schedule deadline.

`RenderScene` pointers stay valid only until the next frame build or window retirement, whereas `SemanticFrame` is immutable and shareable across frames. `BuildFrame()` mutates runtime state in place and propagates exceptions; built-in hosts use `BuildFrameOrErrorPage()` to isolate composition failures (ending IME with `ClientRemoved`, vs `RuntimeDestroyed` on actual window retirement). Hit testing walks clips, inverse presentation transforms, and reverse-order foreground extensions over the same committed geometry. Independent layer scopes invalidate without repainting the application subtree.

`RenderComposition` slices the scene around `PlatformView` boundaries (at most `N + 1` HuxerUI slices for `N` `PlatformView`s), reusing compatible slices. Insertion, removal, and reordering damage changed boundaries and old/new visible bounds; event-binding updates preserve property revision and clean `Drawing`s. On Windows, removed visible child `HWND`s retire after presenting the replacement surface so the aperture stays filled. `ExternalTexture` draws as an ordinary `PaintCommand` (see [Platform content](platform-content.md)).

Damage tracking compares a lightweight snapshot of the prior committed frame (node IDs, `Drawing` revisions, world transforms, effective clips, child order, transformed bounds — never copying `PaintCommand`s). First frames, viewport resizes, and non-finite/unknown overflow report full viewport damage; static frames report empty damage; paint, presentation, clip, insertion, removal, and stacking changes union old and new conservative bounds (including stroke width and shadow blur overflow) and merge touching/overlapping rectangles. Windows and macOS invalidate conservative platform bounds from `DamageRegion`; macOS and Web intersect stable slice invalidation with `DamageRegion` and redraw full composition on sibling changes; Linux skips invalidation on empty damage while GTK replays the canvas when drawing; Android invalidates and replays the full host surface.

### Raster caching (future work)

Retaining a `Drawing` avoids recording unchanged commands again. A renderer may still spend significant time replaying them when other content changes. A future raster cache could reuse the resulting pixels when a drawing is expensive to replay, stable across frames, and independent of surrounding content.

Start in a platform renderer only when profiling shows that repeated replay is a bottleneck. The renderer would own cached surfaces, admission thresholds, and eviction. Consider a shared policy only if multiple backends demonstrate the same need.

- Identify a drawing by mounted node, content or foreground, and recording revision. Reuse pixels only while resources, raster scale, pixel alignment, and compositing semantics remain compatible. Bypass content with untracked dependencies.
- On a miss, draw the current content without waiting for cache generation. Asynchronous work must own its inputs and discard stale results. Release entries on unmount or renderer teardown. Reuse across remounts would require a separate identity and lifetime contract.
- Bound retained bytes and work in flight. Compare first draw, repeated replay, and invalidation costs against direct rendering, including frame latency, peak memory, and visual fidelity.

## PaintContext, Path, Brush, StrokeStyle, and Canvas

Built-in nodes, `NodeExtension` paint phases, and `Canvas` record commands through `PaintContext`. Recording validates finite geometry/colors/transforms, non-negative dimensions/radii/stroke widths, miter limit `>= 1`, and balanced clip/transform stacks (`std::invalid_argument` on violation), and tracks conservative transformed/clipped local bounds. Arc angles use radians. Paint callbacks must be pure: no mutating layout, scroll, selection, animation, or scheduling state, and no retaining `PaintContext` or querying host coordinates.

`DrawText()` lays out a paragraph in a rectangle (`paragraph_offset` shifts without remeasuring); `DrawText(Point, const TextLayout&)` retains a prepared layout; `DrawTextRun()` / `DrawTextRuns()` replay pre-measured bounds and baseline origins without remeasurement (see [Text](text.md)). Images use `DrawImage` / `DrawImageRect` (see [Resources](resources.md)). Every platform backend must handle every `PaintCommand` variant.

`Path` is a copy-on-write value of contours (`MoveTo`, `LineTo`, quadratic, cubic, endpoint `ArcTo`, `Close`). Extending or closing requires a preceding `MoveTo()`; `Close()` ends the contour; move-only contours contribute no bounds; bounds include curve extrema; equality compares by value with shared-storage fast path. `ArcTo()` takes radii, x-axis rotation in radians, `ArcSize`, and `ArcDirection` in downward-Y coordinates (undersized radii scale proportionally, zero radius produces a line, coincident endpoint is a no-op, complete ellipses need two arcs) and immediately normalizes non-degenerate arcs into at most four cubics with `|sweep| <= pi / 2` (max radial deviation ~0.0273% of radius, exact final endpoint), so renderers receive only cubics (`DrawArcCommand` stays separate). `PathFillRule` (`NonZero`, `EvenOdd`) is per-operation. `Path::Contains()` uses adaptive midpoint De Casteljau subdivision (tolerance `max(0.0001, 4 ULPs)`, flatness half tolerance, max depth 24) and half-open ray crossing with boundaries included and no mutable cache. `Path` has no relative commands, boolean ops, path metrics, or stroke containment.

`Brush` is a closed variant of `Color`, `LinearGradient`, and `RadialGradient`. Gradients carry a finite invertible `Transform2D` sampled via `B * T` against exact `Path` bounds or explicit unclipping `Brush` bounds; radial gradients compose their normalized ellipse mapping before native primitives, and Core Graphics uses a renderer-local path clip for gradient draws. `StrokeStyle` (shared by `DrawLine`, `DrawArc`, `DrawBorder`, `StrokePath`) owns width, cap, join, miter limit, and local-unit dash pattern/offset (alternating paint/skip, odd patterns repeat, empty/all-zero canonicalizes to solid, negative offsets wrap; dashes restart per contour, from line start, arc `start_angle`, or top-left clockwise for borders). Rectangle fills, borders, shadows, and clips retain normalized `CornerRadii` in their commands. Renderers can use platform rounded rectangles or construct paths for unsupported shapes and stroke styles. Outer shadows exclude the original filled outline, including at zero blur. Offset and spread affect only the shadow mask. Spread adjusts each corner of the caster independently before normalization. A renderer that converts the shadow to a path preserves the original outline in `DrawPathShadowCommand::excluded_path` when spread changes the geometry. Backends map `Path` to Direct2D (Windows), Core Graphics (macOS/iOS), `android.graphics.Path` (Android), Cairo (Linux), and Canvas 2D (Web).

`Canvas` is a leaf `View` with no intrinsic size (sized by `Frame`, `Grow`, or constraints) and rectangular hit testing. Its painter receives padding-deflated content size at `(0, 0)` (UiWindow emits a translation only if padding is nonzero) without automatic clipping; node shadow/background paint before the callback, foreground extensions and focus ring paint after. Painter callables are not value-compared, so scope recomposition conservatively rerecords that `Canvas` while static and presentation-only frames reuse its `Drawing`.

## Backdrop filters

The `Backdrop` modifier and `PaintContext::DrawBackdrop()` emit `DrawBackdropCommand`, sampling already-composed pixels in the current drawing slice and replacing the covered region with premultiplied sRGB RGBA under the active clip, transform, and corner radii. `PlatformView` and independently composed textures act as sampling boundaries.

An opacity group inherits the backdrop behind its filters, including their sampling outsets. Each filter sees that backdrop plus earlier paint in the group. Within the inherited region, interpolate the original and completed pixels in premultiplied RGBA by the group opacity. This avoids counting the background twice on translucent targets.

`BackdropShader` holds backend fragment variants (`GlslEs100` baseline Android/Web, `GlslEs300`, `Glsl` 1.50 Linux, `Hlsl` Windows, `Metal` macOS/iOS) sharing one parameter count and layout. The SDK wrapper supplies `HuxerUIBackdropInput` (`position`, `size`, `corner_radii` TL/TR/BR/BL in local logical pixels), `huxerui_parameter()` (constant index in GLSL ES 1.00), `huxerui_sample_backdrop()`, and `huxerui_sample_blurred_backdrop()` (clamped to destination expanded by `BackdropFilter::Sampling::outsets`). `FromSources()` copies shader source and `FromShader()` copies per-draw parameters (reuse the program to animate); backends cache compiled programs and fall back to Gaussian blur or original pixels when shader execution or readable capture is unavailable.

An internal per-slice batch planner groups compatible backdrop effects when intervening writes cannot affect later samples, and damage intersecting a capture footprint propagates to the filter output even when its own `Drawing` stays clean.

On Android API 31 and later, a hardware Canvas can replay Gaussian-only slices with positive uniform scale and translation directly through HWUI. Ordinary paint is recorded in bounded `RenderNode` display lists. Each batch references the preceding content inside its sample bounds and applies a `RenderEffect` in the same window draw. Stable display lists can be reused across frames, while filter inputs are rebuilt from the current slice. Opacity applies once to each completed group.

Earlier Android versions, custom GLSL filters, and unsupported transforms retain the existing GPU atlas for eligible base slices and bitmap replay where a readable Canvas is required. Independently composed textures and platform views remain sampling boundaries. Linux uses Cairo image storage for readable backdrop ranges (falling back inside external-texture opacity groups). Web runs Canvas 2D Gaussian blur independently and initializes WebGL 2 lazily for custom shaders.

For Gaussian-only slices, HarmonyOS records drawing ranges once per frame with `RecordCmd`. A window blur replays intersecting earlier ranges into a bounded `SaveLayer` with an image filter. Bitmap targets read the current pixels within the sample bounds. If recording or replay fails, the affected range keeps its ordinary content and group opacity without the filter. When the final blur needs an earlier filter's output, an opaque group with a representable transform and clip can use an ArkUI backdrop node between two drawing slices. Its mask limits output after sampling the expanded input. Hosted views, intersecting clip boundaries and fractional opacity keep filtering on the canvas.

For a slice containing custom shaders, the same HarmonyOS painter draws ordinary ranges and clip masks into a Native Drawing atlas. OpenGL ES composes them in order, taking one bounded copy of the current background per compatible batch. A window submits the complete slice to an ArkUI texture XComponent. The capture queue and the output window receive separate descriptors for the same GPU completion fence. Only bitmap export reads the result back to the CPU.

A bounded cache retains private copies of stable ranges and masks. A change in drawing or ancestor revisions invalidates the affected pixels. A complete, unclipped background can move by translation without invalidating its local pixels. External textures and final shader output are never reused across frames. Resizing, changing display scale, suspending the window or losing the surface retires the working set.

## Offscreen rendering, snapshots, and remote sessions

| Goal | Entry point | Semantics |
| --- | --- | --- |
| Live or one-shot offscreen mount | `ApplicationHandle::CreateOffscreenSession()`, `OffscreenSession::RenderBitmap()` | Private `UiWindow` on app thread via `InitializeWindow()` with logical viewport, state, and layers; excluded from `quit_on_last_window_closed`, retired at `Runtime` shutdown. `SetFrameCallback()` coalesces live wakeups; export scale changes preserve layout. |
| One-shot drawing | `Bitmap::Render(size, painter)`, `Bitmap::Render(size, scale, painter)` | Validates the output before invoking the `CanvasPainter` once in logical coordinates. Records directly into a temporary `RenderNode`, finishes the recording, and shares the replay path and thread requirements of `Drawing::RenderBitmap()`. |
| Worker text and paint replay | `TextMeasurer::Create()`, `Drawing::RenderBitmap()` | Replays recorded commands and prepared `TextLayout`s at export scale preserving line breaks and baselines. Native workers own measurer/layouts on their creating thread; Android and Web require the app thread. Survives originating window close while app lives. |
| Isolated subtree export | `WindowHandle::RenderViewBitmap(view, scale = 1.0F)` | Renders one committed subtree against transparency in its own coordinate space, excluding overlapping popups. |
| Client-area capture | `WindowHandle::SnapshotAsync()` (optional window-local `Rect` or `ViewHandle`) | Captures latest committed client frame at display density (rounded outward), including overlapping HuxerUI popups and excluding desktop/system chrome. |

Handles resolve on their owning application thread. Capture APIs return `Task<Result<Bitmap, SnapshotError>>` (straight-alpha sRGB `Bitmap`; synchronous replay returns `Result` directly), distinguishing missing/stale targets (`Unavailable`), `UnsupportedContent`, and backend errors. Unmounted handles or views from another window never match replacement content. Capture must finish before the next frame build/retirement or retain frame-matched immutable resources at selection time so live textures or `PlatformView` updates never mix two frames; unlike `CaptureRenderSubtree()`, snapshot code preserves prepared text and platform placements or returns `UnsupportedContent`.

Backend capture support: Windows uses Direct2D bitmap targets and DirectWrite (composed scene bitmap; `PlatformView`s unsupported); Linux supports display-free Pango/Cairo replay and GTK paintable/GSK capture (`PlatformView`s unsupported); macOS uses Core Graphics main-thread replay (`PlatformView`s and live textures unsupported); iOS uses Core Graphics replay and visible main-thread UIKit capture; Android uses a detached Java Canvas/text host on the app thread (`PlatformView`s, live textures, and backdrop unsupported in client capture); Web uses a detached browser-thread Canvas 2D (pass decoded bitmaps for sync replay; tainted canvas or hosted DOM elements fail).

For remote rendering, an `OffscreenSession` owns component state, layout, animation, and hit testing while an integration's `RemoteView` displays raster pixels or versioned drawing commands (keeping C++ scene pointers, prepared layouts, and live texture handles process-local). `RemoteView` maps pointer contacts back to the committed logical viewport (preserving pointer IDs outside bounds during owned gestures and canceling on detach, disconnect, or invalidated resize). IME relays through `SetPlatformTextInput()`, `SendTextInputCommands()`, and `QueryTextInputContext()` (which clamps UTF-16 ranges to available text preserving complete Unicode scalars; replacing/disconnecting the endpoint retires the IME session while keeping view focus). Composition stays target-independent so worker-driven remote component protocols can emit component data without opening a graphics device.
