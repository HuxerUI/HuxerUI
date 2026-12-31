# View Composition and Environment

This document defines the boundary between immediate `View` declaration, deferred `Scope` execution, `Environment` propagation, local `ViewSpec` compilation, and `MountedNode` reconciliation. Public declarations live in [view.h](../../include/huxerui/view.h), [environment.h](../../include/huxerui/environment.h), [theme.h](../../include/huxerui/theme.h), [state.h](../../include/huxerui/state.h), and [modifier.h](../../include/huxerui/modifier.h).

## Execution model and ViewSpec boundary

The UI DSL executes immediately as ordinary C++ and returns transient copy-on-write `View` values wrapping private `ViewSpec` declarations. Application callbacks attached to declarations do not run during construction. Only functions marked `[[huxerui::composable]]` (or explicit `Scope(factory)` calls) defer execution until `Runtime` mounts or recomposes their `RecomposeScope` under an active `Composer` and effective `Environment`.

```text
View DSL -> ViewSpec -> Runtime tree update
                           |- execute or recompose scopes
                           |- propagate Environment
                           |- compile ViewSpec values
                           `- reconcile MountedNode
                         -> measure -> layout -> paint -> RenderScene
```

Tree update interleaves these steps according to tree structure, with no separate global compose pass or second resolved tree. When `Runtime` encounters a `Scope`, it executes the factory to obtain an unresolved `ViewSpec` tree and reconciles it in the active `Environment`; when it encounters an `Environment` boundary, it switches to that boundary's mounted `Environment` before compiling and reconciling descendants.

`ViewSpec` is independent of the `Environment` active at construction time and can be created outside any `Composer` or reconciled under multiple nested Themes without copying or mutation. It stores authored declaration inputs: view kind, key, children, scope factory, canvas painter, layout descriptor, virtual source, `PlatformView` declaration, typed event/activation bindings, retained modifier declarations, layout values, enabled/focusable/pointer policies, raw component inputs (`StringVariant`, image sources, component config), and ordered generic property modifiers. It stores no captured `Environment`, resolved Theme defaults, localized strings, selected image assets, resolved default indications, reduced-motion flags, layout results, paint records, interaction state, or animation state.

## Local ViewSpec compilation

Mount and reconciliation pass the effective `std::shared_ptr<const Environment>` to `CompileViewSpec`, which computes final values for one node before mutating its `MountedNode`. Generic `ViewProperties` resolve in fixed precedence:

```text
generic initial values
  -> component Theme/default projection (parameterized by component-specific fluent declarations)
  -> ordered .With(...) property modifiers (left to right)
```

Retaining the authored property-modifier sequence lets explicit `false`, `0`, transparent colors, empty insets, and default-looking enums override component defaults without per-field override masks. Each primitive factory supplies its own internal default-projection callback so shared reconciliation contains no concrete-control switches. `.LayoutValue<Key>()` is a separate parent-child metadata and component-layout channel; a component's default projection may populate Theme-derived layout config while leaving unrelated layout values untouched.

`CompileViewSpec` runs one ordered modifier-compilation pass. Each type-erased `ModifierDescriptor` may supply a compile hook that updates `ViewProperties`, replaces a retained modifier's resource inputs with resolved values (`TextField` strings/icons, `Checkbox` checkmarks, `Indication` resources), or both; ordinary retained modifiers pass through unchanged. `AddDefaultIndication()` records a semantic request resolved under the effective `Environment`, while an explicit indication overrides it.

Reconciliation mutates the `MountedNode` only after local compilation succeeds, so a compilation exception leaves the failing node's committed values intact. Resource-bearing retained modifiers therefore validate and resolve resources before `NodeExtension` create/update runs, while validation depending on retained interaction state stays inside the extension.

Comparing compiled final values projects only real differences into dirty domains (layout, content paint, foreground paint, semantics, and compatible `NodeExtension` updates). When two Environments resolve a node to equal final values, the node stays clean. Compilation runs only on mount and compatible reconciliation, never on animation or paint-only frames.

## Retained modifiers and NodeExtension

Property modifiers fold left to right on one declaration without creating wrapper nodes. `Frame` merges only its supplied axes and bounds; measurement intersects them with parent constraints, resolves preferred outer size, and deflates for `Padding`.

Retained modifiers reconcile by descriptor and relative declaration position, updating compatible `NodeExtension` instances in place. Frame callbacks and original paint phases run in declaration order, while extension hit testing walks in reverse order. [Paint interception](paint-interception.md#scope-and-local-overrides) selects a single extension per target. Each extension accesses its owner only through a callback-scoped `ViewNode` and must not retain raw node pointers; custom child measurement and placement use `Layout` or `VirtualLayout`.

`NodeExtension::EmitEvent()` dispatches through the mounted node's typed binding, which `UiWindow` attaches after construction and before mounted callbacks, replaces in place on compatible reconciliation, and retires before releasing the extension. Value-returning events yield `std::optional<R>`. Emission is valid only during mounted input, semantic action, or frame callbacks on the owning thread; component scopes emit across their boundary with `UseEvents()`. During `PrepareGeometry()`, extensions receive a borrowed `TextMeasurer` and the resolved node transform to prepare snapshots for paint and hit testing. See [Rendering](rendering.md#nodeextension-invalidation) and [Gestures](gestures.md).

## Environment boundaries and dependency tracking

`ProvideEnvironment` and `Theme` use an internal transparent boundary node holding one content child, one local `Environment` declaration, and one stable mounted `std::shared_ptr<Environment>`. The boundary has no `RecomposeScope`, state slots, paint, semantics, hit-test surface, or layout geometry, so providers accept direct `View` content without needing a factory:

```cpp
return ProvideEnvironment(
    GreetingLocale{"fr"},
    Column {
      Text(strings::greeting),
      GreetingDetails(),
    }
);
```

A public `Environment` value is a transient typed bag with no parent or runtime identity; copying it copies values and type-erased equality operations, not the mounted parent or subscriber set. `UiWindow` mounts the declaration into one stable `std::shared_ptr<Environment>`, wires its parent, and keeps that object identity across compatible reconciliations. `EnvironmentValue` requires copy construction, `Default()`, and `operator==`; compatible reconciliation compares only entries changed in the local declaration. Root services are immutable startup entries and do not require equality.

`UseEnvironment<T>()` walks from the mounted `Environment` toward the root, observes the `T` entry at every visited boundary, and stops at the first local value (or returns `T::Default()` after observing all absent entries along the path). Observed entries stay allocated if their local value is removed so dependency identity stays stable; observing absent entries exposes newly inserted nearer overrides, while stopping at the first present entry shields readers from shadowed outer changes.

`StateCellBase` and `Environment` entries share one `CompositionDependency` subscriber mechanism recorded on `RecomposeScope`. The declaring `Composer` stays active during child reconciliation and `ViewSpec` compilation so ambient reads during direct-child compilation subscribe the nearest real `RecomposeScope`, while a nested `Scope` pushes its own `Composer` for its subtree.

Updates to a mounted `Environment` run in a node-local transaction: staged parent and entry changes suppress notifications while the boundary itself compiles. Failure rolls back staged values and discards pending notifications; success commits before descendant reconciliation and invalidates subscribers other than the currently composing scope. A later descendant failure does not roll back the committed `Environment` or earlier reconciled siblings — the failing node keeps its prior mounted values, no partial `FrameCommit` is published, and the dirty scope can converge on a later frame.

Root viewport class (`UseViewportClass()`, computed from `AppOptions::viewport_breakpoints`, notifying only on breakpoint crossings), system brightness (`UseSystemThemeBrightness()`, seeded from the host before window hooks, independent of `ThemeSpec::brightness`, with subscriptions stopping at window retirement), locale, accessibility preferences, and root services enter through the root `Environment`. `AppResources` owns `ResourceConfiguration` and its own `CompositionDependency`. Exact window size and safe-area insets flow through layout constraints rather than raw `Environment` dependencies. Parent layout metadata (`Grow`, `LayoutPriority`) crosses `Scope` and `Environment` boundaries as defined in [Parent layout metadata](layout.md#parent-layout-metadata).

## Theme, resources, layers, and composables

`MaterialTheme`, `HuxerTheme`, their dark variants, and generic `Theme` are `Environment` boundaries with direct `View` content. An explicit `ThemeSpec` defines a complete token and style boundary, while a `ThemeDefinition` carrying component overrides inherits unspecified tokens and styles. The default light styles and explicit Huxer Design themes use the same component factories. Surface overrides resolve before transient indication layers. Built-in controls project the effective `Theme` during `CompileViewSpec`; reusable components that call `UseTheme()` directly must be composable.

The built-in style factories resolve [control density](../guide/themes-and-presentation.md#control-density) from `ThemeSpec` when generating styles, including Huxer Design fallbacks. A local typed style replaces the generated value without a second density adjustment. Layout, hit testing, and painting all consume the resulting geometry.

`Text(StringResource)` retains a `StringVariant` (resource ID plus formatting arguments), and `Image(ImageResource)` and resource-backed `VisualFill` retain raw image sources. `CompileViewSpec` resolves strings and selects density/platform image variants through `AppResources` caches. `UseString()` performs immediate lookup inside a composable context.

Presentation services capture the caller's `std::shared_ptr<Environment>` and pair each layer `View` with it. Layer content subscribes through its own `Scope` to the exact `Environment` and resource dependencies it reads; if the originating provider unmounts while the layer stays open, shared ownership keeps that `Environment` and its last committed parent chain alive until close. `TextSelection` overlays use the focused node's effective `Environment`; window controls and debug overlays use the root `Environment` unless a presentation handle captures a narrower boundary. See [Windowing](windowing.md) and [Virtual item lifecycle](layout.md#virtual-item-lifecycle).

Reusable functions that directly call composition-bound `UseXxx()` facilities (`UseState`, `UseEnvironment`, `UseTheme`, `UseEvents`, `Lifecycle`, `UseTaskScope`, root-service hooks, `UseString`) require `[[huxerui::composable]]` or explicit `Scope(factory)`. The application root already runs in an implicit `RecomposeScope`. Custom `UseXxx()` hooks share their caller's active scope and may return non-`View` values. The `hcg` transformer lexically rejects direct unqualified and namespace-qualified `UseXxx()` calls outside composables, hooks, and same-translation-unit roots; aliases, function pointers, and macros fall back to runtime `Composer` checks. See [Composable code generation](composable-codegen.md).

## Error handling

Calling `UseXxx()` without an active `Composer` throws `std::logic_error`, and missing or duplicate virtual item keys throw `std::logic_error`. Invalid public `Theme`, resource, or `View` configuration throws `std::invalid_argument` (including modifier combinations validated during `CompileViewSpec` in `BuildFrame()`).

`UiWindow::BuildFrame()` discards pending lifecycle setup and propagates the original exception. Built-in hosts instead call `UiWindow::BuildFrameOrErrorPage()`, which converts escaped errors during root, `Scope`, layer, or virtual-item composition, compilation, mounting, or restoration into one internal failure signal. A custom `Measure()` that catches `std::exception` or `...` preserves the signal on a bare `throw;`, whereas throwing a new exception enters the layout error path; catch recoverable virtual-item factory errors inside the factory to inspect their original type.

When `BuildFrameOrErrorPage()` catches a composition failure, the window stops admitting input and retires its content (ending IME, canceling composition tasks, discarding pending lifecycle setup, running committed cleanup, and disconnecting old layers and texture routes) while keeping the window shell open. A built-in error view using a fresh `Environment` and system fonts supplies the next full-damage render and semantic commit, and the host defers drawing until that commit replaces all borrowed scene routes. Other windows and application-owned work keep running. Application/window installation, ordinary layout and paint, lifecycle setup, events, tasks, native rendering, allocation failures, and errors while building the error page follow their own error boundaries.
