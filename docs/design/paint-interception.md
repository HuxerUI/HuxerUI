# Paint Interception

A [retained modifier](view-composition.md#retained-modifiers-and-nodeextension) can inspect or replace a node's recorded paint while preserving layout, mounted state, and child identity. For example, a library can turn a profile into animated placeholders during loading, keep a Cancel button visible, and draw a single rounded block for an entire card.

The SDK owns traversal, recording, and invalidation. The library decides which commands to recognize, how to group them, and how to animate the result. A single control can paint several distinct regions across two drawings, so the design works with `Drawing` and `PaintCommand` without introducing a classification of controls.

## Callback lifetime

[NodeExtension and PaintInterceptContext](../../include/huxerui/modifier.h) define the callbacks and recording operations. [ViewNode](../../include/huxerui/layout.h) provides the target's local geometry and metadata.

`UiWindow` calls `InterceptPaint()` on its owning thread during scene recording, after layout and presentation geometry have settled. `context.Root()` identifies the node declaring the selected interceptor. The `node` argument identifies the current target. The same extension instance can serve many targets.

The context, nodes, and returned references are borrowed for this callback. Use `ViewNode::Cache<T>()` for target-local derived data. Keep paint callbacks free of event emission, state writes, layout changes, and frame scheduling. `ResolvedCornerRadii()` reports the target's resolved outer surface radii, including size-dependent corners. Individual command radii remain available for inner shapes.

## Scope and local overrides

`PaintInterceptScope()` selects **where the callback runs**. `ReplaceSubtree()` decides **what the current target contributes to the scene**.

Each target has at most one active interceptor. Interceptors do not chain. The selected interceptor reads the target's original drawings and owns the replacement output and child traversal decision. This keeps invalidation local to one output and avoids intermediate recordings between modifiers.

| Scope | Current node | Descendants |
|---|---|---|
| `None` | Keep the current selection. | Keep the previous subtree selection. |
| `Self` | Select this extension locally. | Keep the previous subtree selection. |
| `Subtree` | Select this extension locally. | Pass it down until a descendant overrides it. |

Start with the inherited interceptor for both the current node and its children. Apply local extensions in modifier declaration order. The last applicable extension wins independently for each selection. For example, a `Subtree` declaration followed by `Self` on the same node leaves the first extension in charge of the children.

Returning without replacing or reusing output preserves the target's original paint. Earlier interceptors remain inactive, so a local `Subtree` interceptor can restore ordinary drawing throughout a branch, subject to deeper overrides. Calling `ReplaceSubtree()` ends paint traversal at that target, including any nested overrides.

The existing `PaintBehindContent()` and `PaintAboveContent()` callbacks still run in declaration order when their original phase is recorded. Replacing that phase also replaces their contributions.

### Example

The following library-defined modifier replaces only marked branches. A library can use the same typed metadata for an explicit shape or a local opt-out without competing with an unrelated interceptor.

```cpp
struct PreviewBlocks {
  struct Block {
    using Value = bool;
  };

  class Extension;
};

class PreviewBlocks::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const PreviewBlocks&) {}

  void Update(ViewNode&, const PreviewBlocks&) {}

  PaintScope PaintInterceptScope() const noexcept override {
    return PaintScope::Subtree;
  }

  void InterceptPaint(ViewNode& node, PaintInterceptContext& context) const override {
    if (!node.LayoutValueOr<Block>(false)) return;

    context.ReplaceSubtree().DrawRect(node.Bounds(), Color::Rgb(220, 225, 232), node.ResolvedCornerRadii());
  }
};

View ProfilePreview() {
  return Column {
    Row {
      Text("Alex Chen"),
      Text("Shanghai"),
    }.With(CornerRadius(8.0F)).LayoutValue<PreviewBlocks::Block>(true),
    Button("Cancel"),
  }.With(PreviewBlocks{});
}
```

The row becomes one block without recording either label. The button keeps its original paint.

## Original and replacement drawings

The [scene order](rendering.md#retained-render-scene-and-local-coordinates) stays content, children, then foreground. Each target retains its transforms, opacity, and ancestor clips. The runtime continues to apply child clips and scrolling when it visits children.

| Operation | Result |
|---|---|
| `OriginalContent()` | Borrow the original shadow, backdrop, background, behind-content extensions, and component drawing. |
| `OriginalForeground()` | Borrow the original border, above-content extensions, and focus ring. |
| `ReplaceContent()` | Record new content before the children. |
| `ReplaceForeground()` | Record a new foreground after the children. An empty recording also removes the focus ring. |
| `ReplaceSubtree()` | Record one replacement in target-local coordinates and omit the original content, children, and foreground from this scene. |

An original is recorded lazily when requested or needed for an unchanged phase. Repeated reads return the same source within a callback, even after a replacement begins. Reading alone preserves the output. Replacing both phases without reading either can skip both original recordings.

Each replacement accessor opens its phase once and returns the same `PaintContext` on subsequent calls. The runtime calls `Finish()`. The extension balances its own transforms and clips. Combining `ReplaceSubtree()` with either phase replacement is a logic error. Skipped children remain mounted and resume drawing from current inputs when the replacement ends.

### Text geometry

`TextLineBounds()` accepts a source drawing borrowed from this context and the index of a `DrawTextCommand` in `drawing.Commands()`. It returns logical line rectangles in the command's coordinate system, accounting for the displayed paragraph, alignment, and `paragraph_offset`. The caller applies surrounding transform and clip commands when interpreting the rectangles. For `DrawTextRunsCommand` use the recorded `TextRun::bounds` directly.

The runtime reuses prepared [paragraph layouts](text.md#paragraph-and-run-commands), including the visible text after ellipsis. If a command has no prepared layout, the window's text measurer resolves the recorded inputs.

## Invalidation and reuse

Separate the original drawing inputs from the interceptor's output. A moving highlight can change the output without changing any text geometry.

- `IsSourceDirty()` is true on first use, a change of effective interceptor, or invalidation of the target's original paint, local size, resolved surface, or relevant metadata. A library must also compare its own geometry settings before reusing derived shapes.
- Existing `InvalidatePaint()` retains its [content and foreground semantics](rendering.md#nodeextension-invalidation). `InvalidateInterceptedPaint()` asks the runtime to reconsider output for targets served by this extension, leaving their original paint clean. Outside a frame it requests a frame. During a frame the upcoming recording pass consumes it.
- `TryReuse()` retains the current target node's last committed paint result, including the final content and foreground drawings and the decision to visit or skip children. Each target has its own result, even when one interceptor serves an entire subtree. Reuse fails if `IsSourceDirty()` is true. If the effect's inputs still allow reuse, call `TryReuse()` before starting a replacement and return immediately on success.
- A subtree animation advances once in the declaring extension's `OnFrame()`. Use `FrameResult` for timing and respect reduced motion. When a highlight moves, compare its current and previous extent in target-local coordinates. Redraw targets it just left as well as those it enters. Recheck the mapping when the root resizes or the target moves, even at a fixed animation phase.

The scene walk carries the selected interceptor to children. A target skips the callback when the source, interceptor revision, root bounds, and both local-to-window transforms are unchanged. The render node stores just the published drawings. Each phase can borrow a clean original or use temporary storage during the callback. When a replacement ends, the runtime restores current originals on demand and tracks damage to the old and new visible bounds. Virtualized items follow their existing mounting and eviction rules.

## Rendering boundaries

Shared recording applies the same selection to live scenes and [shared transition captures](animation.md#shared-transitions), which can record before the main scene walk. Snapshots and offscreen replay use the committed output and retain their existing unsupported-content rules. Separate presentation layers and window overlays lie outside the intercepted subtree.

Backdrops, platform placements, and [external texture visibility](platform-content.md#externaltexture) follow the commands actually submitted. Removing a placement must hide its host view. Removing one texture occurrence must preserve any other active occurrence. The design introduces no new renderer command.

Paint interception leaves hit testing, focus, IME sessions, and accessibility unchanged. A visually replaced control may still receive input or expose its semantic value. Applications must handle those policies separately. Interception alone cannot guarantee confidential content stays private.
