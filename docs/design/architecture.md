# Architecture

HuxerUI separates application lifetime, mounted window lifetime, and platform hosting. Shared code owns declarations, composition, layout, interaction, and scene construction. Platform-derived `Runtime` and `UiWindow` subclasses implement host operations such as event loops, frame scheduling, text services, and rendering.

## Runtime and UiWindow ownership

`Runtime` owns application services, the frozen platform factory catalog, application dispatch, and ordinary timers. Each attached `UiWindow` owns a root `Environment`, window services, the mounted application tree, the layer stack, and its frame transaction. One application thread runs shared UI work, and each window schedules and commits its own frames.

| Owner | Responsibility |
| --- | --- |
| `Runtime` | Application installation, service and factory lifetime, dispatcher, and shutdown |
| `UiWindow` | Window installation, composition, mounted identity, layout, focus, input routing, frame commit, and retirement |
| `PointerInteraction` | Physical pointer ownership, gesture arbitration, hover, and typed drag and drop |
| `TextInteraction` | IME session identity, editing commands, selection interaction, and the editing overlay |
| `ExternalDropReceiver` | External hover, selection of one file or content receiver and deferred delivery |
| `SemanticTree` | Committed semantic identities, hierarchy, and action dispatch |
| `SceneTransitionService` | Retained visual transition state and frozen scenes |

The window collaborators are private parts of `UiWindow` coordination. `UiWindow::State` supplies the shared mounted-tree context while each collaborator retains its own transient state. Operations that change focus, request a frame, or invalidate content route through `UiWindow`, and callbacks preserve stable identities and re-resolve mounted references after calling application code.

## Application and window installation

The static `Application` declaration ([app.h](../../include/huxerui/app.h)) stores a root factory and immutable `AppOptions`. `Runtime` runs `application_hooks` once, in declaration order, after platform facilities and built-in services are ready. Hooks share the installing service table and factory catalog, which freeze before queued application work or window initialization begins; application installation can run without an attached window. An installation failure retires partial state, prevents later hooks and window initialization, and propagates the original exception.

Each `UiWindow` ([window.h](../../include/huxerui/window.h)) installs a fresh root `Environment` and built-in window services, then runs its `window_hooks` before first composition. Application and window contexts are borrowed only during their hooks, and a failed window installation unwinds that attachment. Attaching another window repeats window installation against the existing `Runtime` and frozen catalog. Application services belong to `Runtime`, window services and layers belong to their originating `UiWindow`, duplicate service types and factory names are rejected, and retained handles preserve attachment provenance. See [Application](application.md) and [Windowing](windowing.md).

## Top-level window ownership and dispatch

The platform runner or embedding host owns the event loop. Desktop `OpenWindow()` creates and initializes a top-level window before presenting it, with native facilities ready before shared initialization admits callbacks. `OpenWindowAsync()` requests an iOS scene or a HarmonyOS child window in the existing application Runtime. Externally attached windows stay owned by their host.

Accepting closure of an owned desktop window stops new callbacks, and `Runtime` defers teardown until active UI calls, native callback tails, and nested loops return. Window retirement tears down mounted work, layers, and services before the host releases native facilities. An iOS scene may temporarily detach while its window session stays open. See [Multiple windows](../guide/core-concepts.md#multiple-windows) for public handle semantics.

Removing the last owned window applies `quit_on_last_window_closed`. Explicit `Quit` uses the same deferred retirement boundary and bypasses window close interception. Attached windows and their work retire before application tasks and services.

## Composition and mounted behavior

`View` ([view.h](../../include/huxerui/view.h)) is a transient copy-on-write handle over declaration data. Reconciliation maps compatible declarations onto mounted nodes and retained extensions; each `RecomposeScope` owns its `State` and lifecycle identity, which keyed movement preserves across compatible reconciliation. The mounted tree supplies layout, hit testing, paint, and semantics.

Generic view configuration separates four channels: `With()` applies ordered modifiers, `On<EventKey>()` binds typed events, `LayoutValue<Key>()` attaches parent-child metadata, and `Key()` provides sibling identity. Property modifiers fold into one declaration in order, while retained modifiers reconcile per-node `NodeExtension` instances operating through a callback-scoped `ViewNode`. Third-party layouts, gestures, input clients, and visuals use these same mechanisms.

`Environment` values are typed and inherited, `Theme` is an `Environment` boundary, and scopes subscribe to the exact typed entries they read. Exact window metrics feed layout constraints, while `UseViewportClass()` invalidates subscribers only on breakpoint crossings. See [View composition](view-composition.md) and [Tasks](tasks.md).

## Frame lifecycle

Each frame updates dirty composition, reconciles mounted state, measures and places affected subtrees, resolves presentation geometry, and records changed `Drawing`s while reusing clean layout and paint results. Hit testing, carets, layers, and semantic bounds consume the resolved window geometry.

A `FrameCommit` ([render_scene.h](../../include/huxerui/render_scene.h)) publishes one `RenderFrame` and one immutable `SemanticFrame`. Platform renderers consume committed data at the host boundary. Built-in hosts call `BuildFrameOrErrorPage()` to isolate composition failures into a built-in error page, whereas `BuildFrame()` propagates the original exception to callers owning error policy. See [Rendering](rendering.md) and [Semantics](semantics.md).

## Platform content integration

Application hooks register typed factories in the frozen catalog. `PlatformModule` instances own library-managed nonvisual lifetimes, `PlatformView` embeds an interactive host view in scene order, and `ExternalTexture` supplies live visual frames through the renderer. See [Platform content](platform-content.md).

## Source boundaries

Public headers live under `include/huxerui`. Shared implementations live under `src/runtime`, `src/application`, `src/components`, `src/text`, `src/graphics`, `src/resources`, and `src/io`, and platform backends live under `platform/`. Shared runtime contracts carry only platform-neutral data.

Internal header dependencies are strictly layered from coordination down to declarations: `ui_window_internal.h` may include `mounted_node_internal.h`, which may include `view_internal.h`; reverse includes are disallowed. Cross-module friendship to public types routes through `detail::InternalAccess`, which owns no state or dispatch.

## Subsystem contracts

- [Layout and virtualization](layout.md) and [Scrolling](scrolling.md): measurement, split/docking panes, virtual item lifetime, and scroll input.
- [Gestures](gestures.md), [Interaction indication](interaction-indication.md), and [Drag and drop](drag-and-drop.md): pointer arbitration, retained feedback, and typed transfers.
- [Text](text.md) and [Text input](text-input.md): glyph geometry, editable clients, and IME integration.
- [Windowing](windowing.md) and [Navigation](navigation.md): layer lifetime, focus, Back routing, and page transitions.
- [Animation](animation.md): timing, motion, and frozen rendering.
- [SDK and CLI](sdk-cli.md) and [mcpp build system](mcpp-build-system.md): builds, packaging, and library integration.
