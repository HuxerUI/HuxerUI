---
name: huxerui-app-development
description: Develop, review, and troubleshoot HuxerUI apps and app-side libraries using the public SDK or mcpp package.
---

# HuxerUI App Development

Use this skill for consumer apps and libraries. For framework development, follow the framework repository's own instructions.

## Identify the build

Treat the active SDK or resolved package revision as the contract for public APIs and build behavior (or the checkout's public headers for a source dependency). Inspect the entry point, target, state ownership, and affected platform config before editing.

Identify project style and build system first:

- **Headers project** (`#include <huxerui/huxerui.h>`, `CMakeLists.txt` and/or `mcpp.toml`): follow [project-workflow.md](references/project-workflow.md) for SDK discovery, scaffolding, ABIs, packaging, and UI tests.
- **C++ modules project** (`import huxerui;`, `mcpp.toml`, `build.mcpp` importing `huxerui.rules`): follow [cpp-modules-and-mcpp.md](references/cpp-modules-and-mcpp.md) (also covers manual prebuilt-SDK mcpp projects).

Keep the project's build system and compatible toolchain. Report build and run results only for platforms actually validated.

Create libraries with `--build-system cmake,mcpp` (the library default) so consumers can include headers or `import` the generated module interface while you maintain only headers. To add module support to an existing headers library, see [Add C++ modules to an existing headers library](references/cpp-modules-and-mcpp.md#add-c-modules-to-an-existing-headers-library). Apps keep one build system (headers with CMake by default).

## Core rules

- Follow the [C++ conventions](references/fundamentals.md#c-conventions) for PImpl naming, member order, and public API documentation.
- Write components as ordinary functions returning `View` by value. Annotate reusable functions that call composition-bound hooks or need an independent recomposition scope with `[[huxerui::composable]]`—place it only on the function definition in a codegen-processed `.cpp`/`.cc`/`.cxx` (or module) unit, never on header or forward declarations. Do not annotate the app root.
- Keep controlled values in app state, including the complete `TextEditingValue` for `TextField`. Use stable semantic `.Key(...)` for dynamic stateful siblings. Read `State<T>` via implicit conversion or `state->member`, sink state and defer reads into leaf `[[huxerui::composable]]` scopes to keep recomposition narrow ([performance-and-recomposition.md](references/performance-and-recomposition.md)); see [State](references/fundamentals.md#state).
- Follow [DSL style](references/fundamentals.md#dsl-style) in all UI code and snippets (remember property modifiers edit `ViewSpec` fields rather than wrapping nodes—`Padding` is always inner padding, never outer margin). Design layouts around the active theme's real control dimensions (`HuxerTheme` compact vs `MaterialTheme` 48–56dp touch metrics in [ui-patterns.md](references/ui-patterns.md)). Prefer built-in layouts, themes, events, modifiers, and services over custom extensions, and prefer official `HuxerUI/Lib-*` libraries ([official-libraries.md](references/official-libraries.md)) over hand-rolling complex widgets, protocols, or native `PlatformModule`/`PlatformView` bridges when an official library already covers the capability. Use generated `ImageResource` values for custom static artwork and SVG for scalable in-UI assets.
- If neither Core nor the catalog covers a feature, search the HuxerUI GitHub organization for relevant `Lib-*` repositories before adding a third-party dependency or implementing it yourself.
- Terminology: use `platform` for platform implementations, windows, objects, capabilities, and bridges; use `system` for OS scheduling, tasks, requests, and assigned IDs. Preserve JNI/NDK, Java `native`, native handles, native libraries, and fixed external names.
- Confirm public renames before editing, then migrate callers, tests, examples, docs, and bindings together. Preserve threading, ownership, and lifetime. Omit unused callback parameter names.
- Verify non-trivial UI changes with windowless `HuxerUI::testing` tests (`UiTest`) or `huxerui run <platform>` across light/dark and compact/wide viewports when available.

## Read by task

- Composition, state, DSL style, tasks, permissions, system tasks: [fundamentals.md](references/fundamentals.md)
- Recomposition granularity, state sinking, virtualization & paint performance: [performance-and-recomposition.md](references/performance-and-recomposition.md)
- UI visual design, `HuxerTheme` vs `MaterialTheme` component sizing specs, screen skeletons, pitfalls: [ui-patterns.md](references/ui-patterns.md)
- Built-in controls (`Text`, `Button`, `Select`, `ComboBox`, `TreeView`, pickers, `TextField`): [components.md](references/components.md)
- Layout, coordinates, scrolling, `VirtualList`/`VirtualGrid`, responsive structure: [layout-and-ui.md](references/layout-and-ui.md)
- Modifiers, `ViewHandle`, `CornerRadius`, retained `NodeExtension`, paint interception: [modifiers.md](references/modifiers.md)
- Gestures, pointer/hover/cursor/intercept, drag-and-drop, offering and receiving files, text, links and images: [gestures-and-drag-drop.md](references/gestures-and-drag-drop.md)
- Themes, system brightness, indication, animation, transitions, overlays: [theme-animation-presentation.md](references/theme-animation-presentation.md)
- Attributed text, selection, custom fonts/layout, controlled editing, semantics: [text-input-and-semantics.md](references/text-input-and-semantics.md)
- Colors, fills, `Canvas`, `Path`, backdrop filters, `ExternalTexture`: [canvas-paint-and-images.md](references/canvas-paint-and-images.md)
- Navigation, windows, custom chrome, menu bar, multi-window, activation, tray, global shortcuts: [navigation-and-window.md](references/navigation-and-window.md)
- Resources, locale/shaping, clipboard, `Bytes`/`Uri`/`File`/streams, `FilePicker`, `HttpClient`: [resources-files-network.md](references/resources-files-network.md)
- Local OS notifications and native templates: [local-notifications.md](references/local-notifications.md)
- Non-visual native services (`PlatformModule`), embedded native controls (`PlatformView`), and platform utilities (`android/jni.h` `OpenFileDescriptor`, `GetPlatformWindow`, `BufferReference`, `windows/installer.h`): [platform-modules.md](references/platform-modules.md), [platform-views.md](references/platform-views.md), [platform-interop.md](references/platform-interop.md)
- Official ecosystem libraries (when to reuse `HuxerUI/Lib-*` instead of building from scratch): [official-libraries.md](references/official-libraries.md)
- Cross-framework UI migration (Compose/Android/ArkUI, SwiftUI/UIKit/AppKit, Flutter, Web/React/Vue/Electron, Qt/ImGui, GPUI/iced/egui, XAML/WinForms, or Figma/screenshots): [../huxerui-ui-migration/SKILL.md](../huxerui-ui-migration/SKILL.md)
- Header and symbol lookup: [api-index.md](references/api-index.md)
