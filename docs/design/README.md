# Design Documents

These documents record the current implementation's ownership, invariants, platform boundaries, and extension contracts. Public API declarations live under `include/huxerui/`.

## Runtime, layout, and rendering

- [Architecture](architecture.md): `Runtime`, `UiWindow`, installation hooks, top-level windows, and source boundaries.
- [View Composition and Environment](view-composition.md): `ViewSpec` compilation, reconciliation, `NodeExtension` contracts, `Environment`, and error boundaries.
- [Composable Code Generation](composable-codegen.md): `[[huxerui::composable]]` transformation, lexical checks, and build integration.
- [Layout and Virtualization](layout.md): constraints, measurement, virtual item lifetime, `TreeView`, `SplitLayout`, and `DockLayout`.
- [Rendering and Canvas](rendering.md): retained `RenderScene`, incremental invalidation, damage tracking, `Canvas`/`Path`, backdrop filters, and offscreen rendering.
- [Paint Interception](paint-interception.md) covers on-demand access to original drawings, subtree overrides, and reuse of replacement paint.
- [UI Testing](ui-testing.md): windowless `UiTestSession`, deterministic frame pumping, structural captures, and smoke carriers.

## Interaction, motion, and navigation

- [Interaction and Indication](interaction-indication.md): `InteractionState`, press/release/cancel ownership, fills, indication layers, and paint order.
- [Gesture Recognition and Arbitration](gestures.md): `PointerSession`, gesture competition, `PointerIntercept`, hover, cursors, and cancellation.
- [Drag and Drop](drag-and-drop.md): in-process typed `DragSource`/`DropTarget`, application-scoped drags, external file and content offers, target arbitration and deferred delivery.
- [Scrolling and RefreshBox](scrolling.md): offset ownership, nested scroll transactions, direct drag/fling, overscroll, and `RefreshBox` handoff.
- [Animation and Scene Transitions](animation.md): timing curves, controllers, `Transition`, frozen scenes, and [shared transitions](animation.md#shared-transitions).
- [Navigation and Paging](navigation.md): `NavigationStack`, typed routes, Back dispatch, bars/drawers, `IndexedPages`, and `Pager`.
- [Selection and Pickers](selection-and-pickers.md): `Select`, `ComboBox`, `DatePicker`, and `TimePicker`.

## Application, windowing, and services

- [Application Activation and Lifecycle](application.md): startup, activation events, lifecycle states, directories, clipboard, and platform delivery.
- [Windowing and System Tray](windowing.md): presentation layers, window insets, desktop chrome, fullscreen, window commands, and system tray.
- [Platform Content Integration](platform-content.md): `PlatformRegistry`, `PlatformModule`, `PlatformView`, `ExternalTexture`, and binary payloads.
- [Tasks and System Tasks](tasks.md): structured concurrency (`Task`, `TaskScope`, workers) and OS-managed `BackgroundTask`, `ContinuedTask`, and `OngoingTask`.
- [Application Permissions](permissions.md): typed authorization requests, capabilities, and platform mappings.
- [Local Notifications](local-notifications.md): authorization, scheduling, templates, activation delivery, and platform boundaries.
- [Text and Fonts](text.md): font resolution, measurement, platform caches, attributed paragraphs, links, and streaming.
- [Text Input and TextField](text-input.md): `TextEditingValue`, IME sessions, editing reducer, keyboard/clipboard, and platform adapters.
- [Resources, Images, and Localization](resources.md): `hrc` packages, runtime resolution, locale/variant fallback, images, and renderer caches.
- [Semantics and Accessibility](semantics.md): `SemanticFrame`, resolution precedence, actions, privacy rules, and platform accessibility bridges.
- [Files, Storage, and URI](files.md): application storage, external files, pickers, and RFC 3986 / local-file URI conversion.
- [HTTP Client](http.md): request validation, streaming, progress, cancellation, and platform transports.

## SDK, build systems, and platforms

- [SDK, CLI, Platform Shell, and Library](sdk-cli.md): SDK layout, project scaffolding, `doctor`/`setup`, watch mode, packaging, and library integration.
- [CMake Build System](cmake-architecture.md): module layering, `DEFER`/`file(GENERATE)` execution phases, CLI handshake files, and custom target properties.
- [mcpp Build System](mcpp-build-system.md): C++ modules, `huxerui.rules`, dual-mode libraries, platform toolchains, and packaging.
- [Build System Integration](../../buildtools/specs/build-system-integration.md): cross-build-system contract checked by the [conformance suite](../../buildtools/cts/README.md).
- [Web Platform](web.md): browser lifecycle, Canvas 2D rendering, input, IME, storage, `PlatformView`, and platform limits.

See the [documentation index](../README.md) for user guides and contributor workflows.
