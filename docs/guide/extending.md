# Extending HuxerUI

Choose the narrowest extension point for the behavior you need: composition, layout, retained node extensions, root services, platform modules, or custom drawing.

## Custom components

A custom component is an ordinary function returning `View`. Annotate its definition in a codegen-processed source (or module) unit with `[[huxerui::composable]]` only when it directly calls a composition-bound `UseXxx()` hook or needs its own local recomposition scope (leave header and forward declarations unannotated):

```cpp
[[huxerui::composable]]
View FavoriteButton() {
  auto selected = UseState(false);
  return IconButton(star_icon, "Favorite").OnClick([selected] {
    selected = !selected;
  });
}
```

Define custom typed events by deriving from `Event<Result(Arguments...)>` (`void` for notifications, value result only for synchronous decisions); `UseEvents().Emit<Key>(...)` returns `void` or `std::optional<Result>`.

## Custom layouts

Implement [Custom layout](layout.md#custom-layout) for ordinary children or [Custom virtual layouts](layout.md#custom-virtual-layouts) for on-demand item realization; both operate on `UiWindow`-owned `ViewNode`s.

## Modifiers and NodeExtension

A custom modifier may implement `void Configure(ModifierContext&) const` to compose existing modifiers on the same View (called during mount/reconciliation after theme and component defaults, applying each `context.Apply(...)` at the modifier's position in `.With(...)` and observing inherited values with `context.GetEnvironment<T>()`):

```cpp
struct CardSurface {
  void Configure(ModifierContext& context) const {
    const auto& theme = context.GetEnvironment<ThemeSpec>();
    context.Apply(Padding(12.0F), CornerRadius(8.0F), Background(theme.colors.surface));
  }
};

// Attach with .With(CardSurface{}).
```

The same modifier type can also declare an `Extension` subclassing `NodeExtension` (applied after `Configure()`'s modifiers; an explicit `Indication` replaces the View's default indication regardless of `.OnClick()` order). Update compatible configuration without dropping retained state, request frames via `FrameResult`, and call `InvalidatePaint()` when paint-visible retained state changes.

Return a finite `FrameResult::presentation_transform` from `OnFrame()` (including the final value when stopping) to transform the View and descendants in modifier order with `Offset`/`Scale`/`Rotation` without relayout—paint, hit testing, and accessibility all honor it while reusing recorded paint commands.

Call protected `EmitEvent<Key>(...)` from UI-thread mounted callbacks (input, semantic actions, frame updates—never during construction, update, destruction, hit testing, geometry preparation, or paint recording) to invoke the latest `.On<Key>()` handler on that node synchronously without bubbling:

```cpp
struct Submitted : Event<void()> {};

struct SubmitOnEnter {
  class Extension;
  bool operator==(const SubmitOnEnter&) const = default;
};

class SubmitOnEnter::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const SubmitOnEnter&) {}
  void Update(ViewNode&, const SubmitOnEnter&) {}

  bool OnKey(ViewNode&, const KeyEvent& event) override {
    if (event.type != KeyEventType::Down || event.key != Key::Enter) {
      return false;
    }
    EmitEvent<Submitted>();
    return true;
  }
};

View App() {
  auto submitted = UseState(false);
  return Text(submitted ? "Submitted" : "Press Enter")
      .With(Focusable{}, SubmitOnEnter{})
      .On<Submitted>([submitted] { submitted = true; });
}
```

Do not retain the extension in deferred callbacks; pass `UseEvents()` when an internal child emits an outer component's event, and pass handles such as `PopupHandle`/`DialogHandle` as direct dependencies.

`PrepareGeometry(ViewNode&, TextMeasurer&)` runs after layout/presentation geometry settles and before paint recording: compute text metrics or `TextLayout` (use `Layout` instead when text affects measurement), convert local-to-window coordinates for window services like `Popup`, and return the changed `PaintInvalidation` phases (`ViewNode::Bounds()` returns full bounds; `ContentBounds()` excludes resolved `Padding`; paint callbacks always draw in node-local coordinates).

To replace recorded paint, override `PaintInterceptScope()` with `PaintScope::Self` or `PaintScope::Subtree` and implement `InterceptPaint(ViewNode&, PaintInterceptContext&)`. Read only the original drawings you need. Use `ReplaceContent()` or `ReplaceForeground()` for one phase, or `ReplaceSubtree()` to draw a whole branch as one block. The last applicable interceptor wins. Layout, hit testing, focus, and accessibility stay unchanged.

For animation, cache derived geometry on the target with `ViewNode::Cache<T>()` and check `IsSourceDirty()` along with your own settings. Call `InvalidateInterceptedPaint()` when the effect changes. If the current target can keep its last paint result, call `TryReuse()` before starting a replacement and return on success. See the [marked branch example](../design/paint-interception.md#example) and [invalidation rules](../design/paint-interception.md#invalidation-and-reuse).

Self-drawn controls can publish virtual accessibility children in `BuildSemantics(SemanticBuilder&)` with `AddChild(local_id, bounds, semantics, enabled)`, `AddAction`, and `AddCustomAction` (keeping `local_id` stable, matching actual input availability, and calling `InvalidateSemantics()` on changes). Custom editors expose their `TextInputClient` via `GetTextInputClient()` on a focusable node, optionally returning `SoftwareKeyboardPolicy::Manual` and calling protected `ShowKeyboard()`/`HideKeyboard()` from UI-thread input or focus callbacks.

## Paint commands

Use `Canvas` and existing `PaintCommand` variants for custom drawing; adding a new platform-neutral command is a framework change requiring updates to the command variant, paint API, tests, rendering docs, and every renderer.

## Root services

Install shared application services and platform factories via `AppOptions::application_hooks`, and per-window services or layers via `window_hooks` (clipboard, files, and HTTP live on application services/handles).

## PlatformModule

`PlatformModule` exposes a typed nonvisual native service to shared code: the C++ facade owns typed requests, results, and events, while the platform side owns OS objects and UI-thread delivery. `PlatformPayload` carries valid UTF-8 strings, owned `Bytes` (read via `std::span<const std::byte>` from `AsBytes()`), and live `FileReference` capabilities (received as retained `HuxerUIFileReference` on Android, `FileReference` on Apple, and `HuxerUI.FileReference` on Web without copying bytes or synthesizing paths).

On iOS and macOS, libraries can write the platform side in Objective-C or Swift via the `HuxerUIPlatform` Clang module, registering factories from an Objective-C++ `ApplicationHook` and wrapping `PlatformChannel` in the `create` callback (`connect`/`disconnect` belong to `PlatformView` controllers). iOS uses `ios::ObjectiveCPlatformModuleFactory` (`HUXPlatformModuleFactory`) for application services and `ios::ObjectiveCWindowPlatformModuleFactory` (`HUXUIKitWindowPlatformModuleFactory`, receiving its `UIViewController`) for window services—each open creates a new instance—while direct Objective-C++ uses `ios::WindowPlatformModuleFactory` or a `Runtime&` callable; macOS uses `macos::ObjectiveCPlatformModuleFactory` with its `NSWindow`.

### iOS native presentation

Window modules presenting native UIKit sheets or pickers obtain `HUXGetPresentationCoordinator(viewController)` (Swift: `presentationCoordinator(for:)`) once from their factory's `UIViewController` and enqueue work via `enqueueWithStart:failure:` (`enqueue(start:failure:)`) on the main thread, sharing a per-window FIFO queue with `FilePicker` (inactive windows pause, closed windows fail, and unmanaged modal controllers fail as busy).

The starter installs native UI synchronously on the main thread and returns an `HUXPlatformCancellation` (or `nil` only if it already called `finished` synchronously). Call `finished` once UI is actually dismissed—after programmatic dismiss completion, inside `presentationControllerDidDismiss` for interactive dismissal, or on startup failure—independently of subsequent file loading/copying. Canceling a queued request skips its starter; canceling an active request invokes native cancellation once and holds the slot until `finished`. Window teardown closes the coordinator permanently without rebinding. Use a UI `TaskScope` for window pickers, cancel provider loading separately, and guard application tasks that outlive a window-bound `PlatformChannel` when using `AwaitCallback`.

Use `PlatformView` only when a native visual control must participate in HuxerUI layout and ordering, and `ExternalTexture` when a producer supplies image frames.

On HarmonyOS, register a C++ factory from `<huxerui/ohos/platform_registry.h>`. The factory owns its unparented ArkUI node and its event bindings. HuxerUI attaches the node in scene order and clips it to the effective rectangular viewport.

## Platform backends

Adding or modifying a backend is framework work: the platform `Runtime` owns application services, event dispatch, and timers, while `UiWindow` owns host events, text services, accessibility, frame scheduling, and rendering of the shared committed scene. See [Architecture Design](../design/architecture.md).
