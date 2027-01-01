# HuxerUI Agent Guide

This file defines repository-wide rules for agents and automated contributors. A more specific `AGENTS.md` may override it for files below that directory.

## Authority and workflow

Resolve conflicts in this order:

- The repository owner's explicit instruction for the current task.
- This `AGENTS.md`.
- Current public headers and executable tests.
- README, user guides, and design documents.
- Existing implementation details.

If these sources disagree, report the conflict and agree on the intended contract before editing. Before changing a subsystem, read its public header, implementation, focused tests, and relevant user and design documentation, and reuse an existing abstraction when it already owns the behavior.

HuxerUI's public identity is fixed:

- Namespace: `huxerui`.
- Include prefix: `<huxerui/...>`.
- Umbrella header: `<huxerui/huxerui.h>`.
- CMake targets: `HuxerUI::huxerui` and `HuxerUI::huxerui_static`.
- Composable functions: `[[huxerui::composable]]`.
- Application declaration: `huxerui::Application`.
- Platform application entry: `huxerui::RunApplication()`.

Do not restore an old identity or add legacy aliases without an explicitly approved compatibility policy. When a breaking public API change is approved, migrate headers, implementation, tests, examples, and documentation together and remove the old entry point.

## Collaboration and Git safety

Discuss intended edits before modifying files—describe the affected subsystem, files, public behavior, and key tradeoffs, then wait for confirmation. A direct request such as "implement this" or "do it" authorizes only the described scope. Read-only inspection is allowed beforehand; edits, formatting that modifies files, regeneration, dependency changes, staging, committing, pushing, and other mutations require matching authorization.

Assume the repository owner may edit the worktree concurrently:

- Read each target file immediately before patching it.
- Inspect `git status --short` before and after the work.
- Preserve every pre-existing staged, unstaged, and untracked change.
- Never assume all changes in a dirty file belong to the agent.
- Keep patches narrow and stop to discuss a genuine overlap.
- Do not perform unrelated cleanup or whole-repository formatting.

Never run `git reset --hard`, `git checkout -- <path>`, `git restore <path>`, `git clean`, or equivalent commands to discard owner work. Do not amend, rebase, merge, push, create branches, or create pull requests unless requested.

When asked for a commit message, use English Conventional Commits with a concise lowercase scope when useful, describing the outcome rather than the editing process:

```text
feat(text-field): add line and length limits
fix(android): release pressed state after pointer up
docs(architecture): define node extension lifecycle
refactor(runtime): consolidate platform adapter ownership
```

## Language and formatting

Repository prose, documentation, diagnostics, identifiers, examples, and new comments are English; preserve the language of existing comments during unrelated work. Comments explain non-obvious invariants, lifetimes, platform limitations, or algorithmic reasons—never restate code or add numbered procedural comments, `Step` comments, decorative separators (`// ---`, `// ===`), or generated-sounding narration.

Document public C++ APIs with `///` Doxygen comments. Include a short `@code` / `@endcode` example when it clarifies usage. Self-explanatory operators such as a defaulted `operator==` need no comment.

Group constructors, the destructor, and copy/move assignment operators together in declarations and definitions. Separate functions with a blank line. Within this group, consecutive declarations, `= default` or `= delete` members, and simple one-line definitions need no blank lines unless individually documented.

Omit unused parameter names in function definitions and keep unused-parameter warnings enabled; use private `HUXERUI_UNUSED(name)` only when a parameter name must remain (for example, when another platform branch uses it). Follow each called API's contract for ignored return values, using private `HUXERUI_DISCARD(expression)` when a discard must be explicit (such as `[[nodiscard]]`). Keep one-off helper macros in the implementation file that uses them.

Use `.clang-format` as the baseline for non-DSL code:

- C++ and Objective-C++: two-space indentation, 120-column limit, no tabs.
- Java: four-space indentation, 120-column limit, no tabs.
- Attach opening braces to declarations and control statements.
- Bind pointer and reference markers to the type: `Type* value` and `Type& value`.
- Do not automatically sort includes.

Run `clang-format` only when required and limit it to the smallest non-DSL range; never format whole files or UI DSL declarations because it disrupts chained `.With(...)` layout.

Follow local naming:

- Types, concepts, enum values, and public methods: `PascalCase`.
- Prefer `Impl` or a role-specific name for a PImpl. Avoid `State` as a generic implementation name to prevent confusion with `State<T>`.
- Locals, parameters, and data members: `snake_case` (private fields normally have a trailing `_`).
- Local and core constants: `snake_case` (preserve established platform-specific conventions).
- C++ source and header files: lowercase `snake_case`; Java class files follow Java naming.

Markdown prose uses one semantic paragraph or list item per source line; preserve headings, tables, fenced code blocks, and semantic blank lines rather than wrapping to a fixed column width. Do not rename public API, add forwarding layers, or normalize an unrelated subsystem for stylistic uniformity.

## UI DSL and examples

Braced UI containers have one space before `{`, children are indented two spaces, and a chain starts on the same line as the closing brace:

```cpp
return Column {
  Text("Title"),
  Row {
    Button("Cancel"),
    Button("Confirm"),
  }.With(Spacing(8.0F)),
}.With(
    Padding(16.0F),
    CrossAlign(CrossAxisAlignment::Stretch)
);
```

Apply this style to production UI, tests, examples, README, and design snippets:

- Align closing braces and parentheses, and split dense endings such as `}}})))`.
- Keep trailing commas where local style permits and component-specific fluent chains vertical.
- Distinguish `Column { ... }` UI syntax from `Frame{.height = 160.0F}` aggregate initialization.
- Do not add wrappers, lambdas, or temporaries to conceal formatting; normalize only touched blocks.

Example targets use the `example_` prefix and a semantic `snake_case` name. Each new example lives in `examples/<snake_case_name>/`, uses `huxerui_add_example`, has its own `CMakeLists.txt`, and is registered in `examples/CMakeLists.txt`. Each example teaches one primary capability (`example_ui_gallery` remains the compact overview) using public API, controlled state, stable keys for dynamic stateful items, and layouts usable across configured viewports.

## Architecture and ownership

One platform-derived `Runtime` owns application services, event dispatch, ordinary timers, and the frozen platform factory catalog. Each native UI attachment uses one platform-derived `UiWindow` associated with that `Runtime`, owning composition, state observation, reconciliation, mounted nodes, layout, virtualization, interaction, animation, and `RenderScene` generation. Shared algorithms are non-virtual; virtual methods implement genuine native operations (frame scheduling, text services, rendering). Shared declarations contain no OS types or concrete-component branches; do not add forwarding adapter objects between bases and platform subclasses.

Initialize shared application or window state only after derived native facilities are ready. Derived destructors retire shared state before releasing native members; base constructors and destructors must not rely on virtual dispatch to derived facilities. Keep small platform state directly on its owner, using independently retained state only when callbacks or public handles require independent lifetimes.

Install application services and factories through `ApplicationContext` in `AppOptions::application_hooks`; `WindowHook` remains for per-UI services and layers. Application hooks run once per `Runtime` in declaration order, then services and factories freeze before queued work or window initialization begins. Application `State` and all attached UIs run on one application thread; frozen service acquisition may occur on other threads, while service methods retain their own threading rules. Retained capabilities must not silently bind to a replacement `Runtime` after shutdown. Add a platform capability only for a genuine platform service, and fix behavior at the narrowest owning layer.

Public headers live in `include/huxerui`; implementation-only headers live in `src` or their platform directory. Every public header:

- Starts with `#pragma once`.
- Compiles standalone.
- Directly includes every dependency required by its declarations and templates.
- Does not depend on `<huxerui/huxerui.h>`, transitive includes, or private headers.
- Keeps public declarations in `huxerui` and internals in `huxerui::detail`.
- Contains no `using namespace` directive.

Use forward declarations only when a complete type is unnecessary, and keep include order stable: matching module header, standard library, public HuxerUI headers, then private quoted headers. Do not add a public header per trivial control or grow `view.h` with unrelated services, platform types, or rendering machinery. New cross-platform public headers update `<huxerui/huxerui.h>`, public header checks, packaging metadata when applicable, and public documentation; platform-specific public headers remain explicit includes and update their available-host header checks, packaging metadata, and documentation.

Organize shared implementation under `src/runtime`, `src/components`, `src/text`, `src/graphics`, `src/resources`, `src/application`, and `src/io`. Keep private headers beside their subsystem, use paths relative to `src` for cross-directory private includes, keep `src/internal_access.h` at the shared root, and retain existing build targets. Use focused `*_internal.h` headers for shared internal contracts: declaration and component construction in `view_internal.h`, retained nodes in `mounted_node_internal.h`, and Runtime state/coordination in `ui_window_internal.h`. Runtime may include `mounted_node_internal.h` and `mounted_node_internal.h` may include `view_internal.h`; reverse dependencies are forbidden.

## Public API and state

A component is an ordinary function returning `View`; the application root already owns a scope. Mark a reusable function `[[huxerui::composable]]` when it directly calls a composition-bound `UseXxx()` facility or needs an independent local recomposition lifetime. Place the attribute only on the definition in a codegen-processed source or module unit. Leave header and forward declarations unannotated. A custom hook named `UseXxx()` may return a non-`View` value and share its composable caller's active scope—do not wrap it in a `View`-producing composable solely because it calls another hook.

`UseState` identity belongs to the current `RecomposeScope`, source location, and occurrence at that location; reordered dynamic content requires stable child scopes or keys. `UseEnvironment`, `UseTheme`, and `UseEvents` do not allocate ordered state slots. State reads subscribe the current scope and writes invalidate subscribed scopes. Unkeyed siblings reconcile by position; dynamic siblings that insert, remove, or reorder stateful content use stable semantic keys unique among the parent's children.

Pass `State<T>` by value and update it via assignment or supported mutation operators. Do not add another setter convention. Prefer implicit reads and `state->member` for read-only access. In examples, avoid `state.Get()` and bind a typed local value or reference when deduction or overload resolution requires `T`.

`View` is a transient copy-on-write value; retained mutable state belongs in mounted runtime objects, not `ViewSpec`. Keep the generic `View` surface centered on:

```cpp
view.With(modifiers...);
view.On<EventKey>(handler);
view.LayoutValue<Key>(value);
view.Key(stable_key);
```

Put required component values in constructors and component-only semantics in strongly typed rvalue-qualified fluent methods. Keep controllers, events, keys, and reusable node modifiers distinct; reserve `.With(...)` for modifiers and do not add parallel options or generic property systems.

Choose the narrowest existing extension mechanism and do not add another host, registry, callback convention, context store, or plugin abstraction when one fits:

- Ordinary or composable function for composition.
- Built-in `View` type for a new primitive semantic or rendering node.
- `Layout<Derived>` or `VirtualLayout<Derived>` for layout policy.
- Property modifier for reusable data applied to `ViewSpec`.
- Retained modifier and `NodeExtension` for per-node lifecycle behavior.
- Typed event for semantic output.
- Environment or Theme for inherited values.
- Root service and `LayerController` for per-window presentation.
- `PaintCommand` for a new platform-neutral drawing primitive.

User-owned text, checked state, selection, progress, and declarative visibility are controlled values: components emit requested changes and owners supply the next authoritative value. Transient hover, pressed, animation, momentum, caret, and IME bookkeeping may remain mounted state.

Validate public configuration at the earliest correct layer, throwing `std::invalid_argument` for caller input and `std::logic_error` for framework invariant failures, with English diagnostics beginning with `HuxerUI`.

## Extension invariants

Typed events use the event key type as identity; `OnClick`, `OnChanged`, and `OnSubmitted` delegate to built-in typed keys without parallel dispatch. Do not reintroduce owner types or callback parameters where component events already fit.

Layouts measure children only through their context, obey parent constraints, return constrained sizes and valid placements, and never retain child references across reconciliation. Runtime owns child reconciliation, keyed state, clipping, hit testing, scrolling, and virtual-item cleanup. `LayoutValue<Key>` carries semantic parent-child metadata; keep distinct keys when one value type represents multiple meanings.

Property modifiers apply left to right without creating wrapper nodes. Retained modifiers preserve declaration order and reconcile compatible `NodeExtension` instances by descriptor and position. `NodeExtension` attaches per-node behavior through the public `ViewNode` interface (not as a general plugin host): update compatible configuration without resetting retained state, never retain raw node references, request frame timing only through `FrameResult`, and call protected `InvalidatePaint()` on paint-visible retained state changes (scheduling alone does not invalidate a `Drawing`). Runtime dispatches lifecycle capabilities without concrete modifier or component checks.

Presentation modifiers affect drawing, descendants, clipping, foreground extensions, and pointer hit testing without changing measurement or parent layout; honor reduced motion and avoid per-frame state recomposition.

`PaintCommand`s hold platform-neutral immutable drawing data only. Adding a command updates its variant, type-safe `Drawing` API, command tests, public rendering documentation, and every supported renderer. Balance clip and transform commands on all paths and handle every variant explicitly.

Environment provides typed hierarchical propagation, Theme is its visual specialization, and root services own per-window capabilities. Use layers only for content outside the application tree while preserving captured Environment, modal focus, and restoration.

Input behavior remains shared: platform adapters convert host pointer, key, scroll, clipboard, and text-input operations without duplicating component state machines. `TextField` is controlled by complete `TextEditingValue`, preserving selection, affinity, composition, session identity, revision semantics, secure-data policy, and the distinctions among UTF-8 bytes, UTF-16 units, Unicode scalars, and grapheme clusters; validation reports application-owned domain state and does not filter edits.

## Platform constraints

Treat supported platforms as an open-ended set; shared contracts must not encode a closed platform list. On Apple platforms, keep UIKit and AppKit UI, text-input, and frame-scheduling work on the main thread, preserve ARC-compatible ownership, balance Core Foundation / Core Graphics `Create`/`Copy` objects, and convert coordinates at the host boundary.

### Android

Android C++ host code lives under `platform/android/huxerui/src/main/cpp`; Java host code lives under `platform/android/huxerui/src/main/java/org/huxerui`. JNI changes update C++ signatures, Java declarations, cached IDs, and call sites together; validate handles and session IDs, manage local and global references, preserve pending exceptions, and keep View work on the UI thread. Minimum Android API is 23 (guard newer APIs or obtain approval before raising it).

### iOS

iOS configuration lives in `cmake/platform/IOS.cmake`; register UIKit sources and frameworks there. Minimum deployment target is iOS 15.

### macOS

macOS configuration lives in `cmake/platform/MacOS.cmake`; register AppKit sources and frameworks there. Minimum deployment target is macOS 12.

### Windows

Windows configuration lives in `cmake/platform/Windows.cmake`. The backend targets Windows 10+ by default; `HUXERUI_WINDOWS_7_COMPAT=ON` supports Windows 7 SP1 with Platform Update via dynamic Win32 API resolution and capability-based rendering fallbacks (Windows 7 without Platform Update is unsupported). Keep shared layout in DIPs and convert pixels, screen coordinates, DPI, UTF-16, and IME geometry at the boundary; check `HRESULT`s, handles, COM lifetime, clipboard ownership, and resource recreation, preferring RAII and `ComPtr`.

### Linux

Linux configuration lives in `cmake/platform/Linux.cmake` and sources under `platform/linux/`. GTK 4.14+ owns windows, the event loop, input controllers, clipboard, backend selection, and GSK presentation; Pango owns text layout; Cairo nodes replay ordinary `PaintCommand`s while GDK texture nodes compose `ExternalTexture` frames in the same GTK Snapshot. GTK 4, libepoxy, GIO, and libsoup 3 resolve via `pkg-config` as distribution-owned dependencies.

Include `linux_internal.h` before any huxerui header in Linux sources. Keep shared layout in DIPs and convert GDK scale and IME geometry at the GTK host boundary. Use `GMainContext` for frame scheduling and UI-thread dispatch, and `GtkIMContext` for composition and surrounding text. `linux::GlTexture` copies mutable producer textures into HuxerUI-owned immutable GPU snapshots and manages GDK construction, synchronization, and release; `linux::GdkTexture` is the advanced direct-publication path for already-immutable textures such as DMA-BUF imports. Never add X11, Wayland, EGL, or window-manager protocol logic to shared Runtime code. Bounded nested GLib loops are permitted only when a synchronous shared interface (such as clipboard or portals) requires them, and must include cancellation and a timeout.

### HarmonyOS

HarmonyOS platform configuration lives in `cmake/platform/OHOS.cmake`. The Hvigor project under `platform/ohos/` contains the `huxerui` HAR and `example_runner` HAP modules. The `huxerui` module owns the ArkTS host and the C++ sources under `src/main/cpp`. The HAR supplies `UIAbility` lifecycle and `ContentSlot` hosting, and the application target links the C++ backend and Node-API registration into its shared library. The C++ backend owns the Runtime and UiWindow on the ArkUI thread. Recreate platform drawing resources when the surface changes while retaining the mounted UI on the same attachment. Keep coordinates in logical units in UiWindow and convert at the ArkUI boundary.

HarmonyOS requires version 6.0.2 (API 22) or later. The desktop SDK includes the HAR and static libraries for `arm64-v8a` and `x86_64`. Keep local SDK paths, signing material, and provisioning profiles out of tracked files.

`ohos_adapter.cpp` owns the application and surface lifecycle. `ohos_renderer.cpp` replays PaintCommands, and `ohos_text_layout.cpp` owns Native Drawing typography and maps normalized line ranges and glyph advances to the source's UTF-16 grapheme boundaries. Use the system ICU bidi API when mapping the typography's logical advances into visual order.

Keep input method callbacks and picker presentation in the ArkTS host. Translate editing requests into the shared UTF-16 session protocol on the application thread and suppress secure surrounding text. Retain system-selected file descriptors across picker dismissal and keep provider grants out of public path values.

Keep HTTP and system-service calls in the ArkTS host and route results to the originating Runtime. PlatformView placement uses the shared render composition and interleaves ArkUI nodes with raster slices. Producer threads publish immutable software texture frames through the shared ExternalTexture scheduling contract.

Add equivalent focused guidance when a new backend gains repository-owned implementation.

## Build and validation

Use C++20 with extensions disabled, preserving `-Wall -Wextra -Wpedantic` and MSVC `/W4 /permissive-`. Shared C++ files under `src/` belong to the core object target; platform sources and libraries are selected through `cmake/platform/*.cmake`. Consumers link public targets and never include `src` or depend on source-checkout platform paths.

Enable `[[huxerui::composable]]` transformation with `huxerui_enable_codegen(target)` after all sources are added; marked definitions belong in `.cpp`, `.cc`, or `.cxx`, and never annotate the app root. Host tools in `tools/prebuilt/<host>/<architecture>` run on the development host, not the target. Changes to composable syntax, transformation, source discovery, generated code, or entry points update codegen tests, Runtime tests, CMake, documentation, and required host tools together; never edit generated files.

Place tests by ownership under `tests/unit`, `tests/runtime`, `tests/platform`, or `tests/codegen`. Build-system conformance projects live under `buildtools/cts/projects`, each with one set of sources, one native declaration per build system, and expected facts that never name an integration. Tests verify public outcomes and invariants—covering mount, compatible recomposition, replacement, unmount, keyed movement, Cancel/disabled input paths, deterministic animation time, and exception categories where relevant.

Reuse the existing compatible build directory and host toolchain without deleting owner-managed output or switching compiler, generator, ABI, or binary format. Validate the current host by default; build other platforms when requested or when changes affect their adapter, configuration, packaged artifact, or a shared boundary. Audit platform-scoped changes across shared CMake, CLI, packaging, public headers, and Runtime; test every affected platform available locally, report unavailable platforms, and never treat a platform guard as proof of isolation. Treat a confirmed host-specific test limitation as unavailable validation rather than a regression, running the closest valid target instead of retrying an incompatible toolchain or assertion.

Scale validation depth to the affected contract:

- Documentation: current API names, links, snippets, fences, and formatting.
- Public header or shared API: header checks, common tests, affected examples, current-host build, and affected platform builds when required.
- Component or Runtime: focused tests, full common tests, and affected platform integration.
- Layout or virtualization: geometry, constraints, state restoration, and common tests.
- Modifier or `NodeExtension`: reconciliation, scheduling, input, paint order, and animation.
- `PaintCommand`: command tests, every renderer audit, and every available platform build.
- Text input or `TextLayout`: reducer, `TextField`, Runtime session, platform adapter, common, and affected platform tests.
- Codegen: transform, generated Runtime behavior, common build, and required host tools.
- CMake or packaging: an incremental build plus a separate clean configure and build.

Finish with `git diff --check` and `git status --short`. Report important files, exact validation outcomes, unavailable platforms, remaining limitations, and whether anything was staged or committed; never claim an unexecuted target, architecture, platform, or test passed.

## C++20/23 modules and the mcpp build

CMake builds the framework and applications for all supported platforms. HarmonyOS uses CMake with Hvigor. On Android and iOS, the standard Gradle and Xcode shells consume the core built by either CMake or mcpp. The mcpp files `mcpp.toml`, `build.mcpp`, `buildtools/mcpp/`, `modules/`, and `templates/` are independent of CMake's build configuration.

- Keep the public API available through both `import huxerui;` and `#include <huxerui/huxerui.h>`; run `huxerui-module-gen` to update `modules/huxerui.cppm` when public exports change.
- `hcg` expands `HUXERUI_SCOPE` so generated scope code works in module units; in handwritten module code, spell explicit scopes with exported `Scope` and `View` APIs.
- Use imports in generated mcpp applications, preserve the template's language mode, and add `import std;` in units that instantiate HuxerUI templates or use standard-library declarations.
- Keep framework source selection, defines, and link dependencies aligned across platforms built by both systems, verifying with `huxerui-build-check`.
- `mcpp test` builds the same unit-test sources as `tests/unit/CMakeLists.txt` against the mcpp-built framework; keep both suites on the shared sources.

See [mcpp Build System Design](docs/design/mcpp-build-system.md) for framework integration and language-mode rationale, and [C++ Modules and mcpp](docs/guide/cpp-modules.md) for application work.

## Documentation

Documentation has distinct ownership:

- `README.md`: concise landing page with installation, first-use, platform, and documentation entry points.
- `docs/guide/`: current public SDK behavior for application developers.
- `docs/development/`: repository builds, validation, and SDK packaging.
- `docs/design/`: internal architecture, ownership, invariants, and unsupported boundaries.
- `buildtools/mcpp/README.md`, `buildtools/mcpp/examples/`, and `modules/README.md`: operational guides for the mcpp build (design rationale lives in `docs/design/mcpp-build-system.md`).
- `buildtools/specs/`: the Build System Integration Contract implemented by every build-system integration, verified by `buildtools/cts/README.md`.

Public API or behavior changes update the owning user and design documents; update `README.md` only when the overview, installation, first-use flow, supported platforms, or top-level doc links change. Separate current behavior from explicitly marked future work, and never retain implementation logs, completed migration sequences, superseded proposals, or historical status inventories. When adding, moving, or removing documents, update `docs/README.md` and the relevant section index in the same change.

Core subsystem contracts live in [Architecture](docs/design/architecture.md), [Text Input and TextField](docs/design/text-input.md), [Composable Code Generation](docs/design/composable-codegen.md), and [SDK, CLI, Platform Shell, and Library](docs/design/sdk-cli.md).
