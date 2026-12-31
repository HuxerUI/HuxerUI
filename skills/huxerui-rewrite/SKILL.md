---
name: huxerui-rewrite
description: Rewrite or port an application, screen, control, or library from another framework (Compose/Android/ArkUI, SwiftUI/UIKit/AppKit, Flutter, React/Vue/Svelte/Web/Electron/Tauri/React Native, Qt/QML/ImGui, GPUI/iced/egui/Slint, or XAML/WPF/WinUI/Avalonia/MAUI/WinForms) into HuxerUI, or rebuild software from Figma, screenshots, or recordings.
---

# Rewrite in HuxerUI

Start with the requested unit of work, whether it is a full application rewrite, a screen, one control, or a library. For a review or rewrite plan, describe the architecture, changes, and gaps before writing code. For an incremental port, preserve the surrounding project, public interfaces, and working domain logic.

## Pick the relevant guide

Read the guide for the source stack. Use the design guide for visual references or a final comparison.

- [Jetpack Compose, Android Views/XML, and HarmonyOS ArkUI](references/compose-android-arkui.md)
- [SwiftUI, UIKit, and AppKit](references/apple-swiftui-uikit-appkit.md)
- [Flutter](references/flutter.md)
- [React, Vue, Svelte, HTML/CSS, Tailwind, Electron, Tauri, React Native, and Mini-Programs](references/web-react-vue-rn.md)
- [Qt Widgets, QML, and Dear ImGui](references/cpp-qt-imgui.md)
- [Rust GPUI, iced, egui, and Slint](references/rust-gpui-iced-egui.md)
- [XAML, WPF, WinUI, Avalonia, MAUI, and WinForms](references/dotnet-xaml-winforms.md)
- [Figma, screenshots, recordings, and visual verification](references/design-and-visual-parity.md)

For HuxerUI project setup, codegen, and API details, use [huxerui-app-development](../huxerui-app-development/SKILL.md) when available. Check the public headers of the project's resolved SDK or source dependency, especially when an example targets another version.

## Decide what to preserve

- For visual reproduction, extract exact dimensions, font sizes, fixed-versus-flexible sizing, section order, and verbatim copy from the source stylesheets, layouts, or frames before coding—never eyeball metrics, replace fixed-width items with `Grow()` shares, reorder sections, or invent text. For a functional port, preserve user actions and outcomes. For a native redesign, follow the destination project's conventions where the user allows changes.
- Identify who owns each value, which actions update it, and what survives navigation, reordering, and removal. Keep reusable models and services. Check [official libraries](../huxerui-app-development/references/official-libraries.md) for specialized features and verify target support before proposing a dependency.
- Reuse the project's theme, build system, and resource namespace. When starting from scratch, choose the closest [theme and component styles](../huxerui-app-development/references/theme-animation-presentation.md) for the source. Carry over the appearances and breakpoints the product supports.
- For a dense desktop workbench, try [`ControlDensity::Compact`](../huxerui-app-development/references/theme-animation-presentation.md#control-density) first (`Compact` preserves `ThemeSpec::typography` and `spacing`, so align `typography` tokens when the source uses smaller desktop type). Compare control sizes and hit areas with the source before overriding individual dimensions with `*Style` or explicit `Frame` sizes.
- Use `ThemeDefinition::Set(...)` for component overrides such as control borders or `MenuSeparatorMode::BetweenSections`. In `HuxerTheme`, `colors.outline` sets the enabled `Outlined` button border. Check the relevant control style before assuming other borders use the same token.

## Translate behavior across frameworks

- Check [built-in controls](../huxerui-app-development/references/components.md) before rebuilding a composite control. Map a leading icon and label to `Button(icon, label)` and an editor inside a custom surface to `TextField(value).Variant(TextFieldVariant::Plain)`. For partial selection use `Checkbox(label, all_selected).Indeterminate(some_selected && !all_selected)`. If the source cycles through three states, keep that transition logic in the app.
- Separate outer spacing, decoration, and content bounds. HuxerUI property modifiers share a node. A later `Padding` replaces an earlier one, and the background and border cover the outer bounds. Use parent spacing or a separate container for distinct margins or hit areas.
- A single child of the same C++ type in `Column { inner_column }`, `Row { inner_row }` or `Stack { inner_stack }` invokes copy or move construction. To create a separate wrapper around a column, use `Stack { inner_column }`. Choose `Align(HorizontalAlignment::Stretch, VerticalAlignment::Start)` for a full-width card that keeps its natural height.
- Match the parent's [layout constraints](../huxerui-app-development/references/layout-and-ui.md#built-in-layouts). `Row` and `Column` default to cross-axis start alignment. For equal-height cards with wrapping text, give the cards `Grow()` in a bounded-width `Row` with `CrossAlign(CrossAxisAlignment::Stretch)` and flexible height. Inside a stretched `Column`, use `Row { control, Spacer() }` to keep a control at its preferred width.
- To hug content, keep `MainAlign(MainAxisAlignment::Start)` and avoid growing children. For a fixed gap use `Stack {}.With(Frame{.width = w})` because `Spacer()` grows by default. For a single-line label beside trailing actions use `Text(title).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow())`.
- Keep stable keys for reordered stateful children. Capture `State<T>` handles by value; in retained C++ models or services, always value-initialize `State<T>` fields (`State<T> field{T{}};`) because a default-constructed `State<T>` holds no cell and throws on read or assignment. Equality lets the SDK skip equal writes when `T` supports comparison. Convert distinct `TypedView` branches in ternary expressions explicitly (`cond ? View(a) : View(b)`). For editable text, accept the full `TextEditingValue` so selection and IME composition survive updates.
- Match the source effect's owner and cancellation point. Call `Lifecycle(setup, dependencies...)` directly during composition. Use its cleanup for subscriptions or tasks tied to a changing dependency. See [state and lifecycle](../huxerui-app-development/references/fundamentals.md).
- Preserve the source's scroll and clipping boundaries. Use an anchored popup or a window layer for overlays that must escape a scroll viewport. Keep local decorations with their content.

## Translate application capabilities

- Map network clients (`fetch`, `axios`, `OkHttp`, `URLSession`, `Dio`, `QNetworkAccessManager`, `reqwest`) to `HttpClient` ([resources, files, and HTTP](../huxerui-app-development/references/resources-files-network.md)) or a specialized [official library](../huxerui-app-development/references/official-libraries.md).
- Map local preferences, caches, and databases (`localStorage`, `IndexedDB`, `SharedPreferences`, `DataStore`, `Room`, `UserDefaults`, `QSettings`, SQLite) to `UseApplication().Directories().data_directory`, `File` streams, `Lib-KV`, or `Lib-SQLite`, preserving existing schemas or import paths when required.
- Map background threads, isolates, workers, and scheduled jobs (`Web Worker`, `Isolate`, Kotlin coroutines, Swift tasks, `QThread`, `tokio::spawn`) to `UseTaskScope()`, `UseApplicationTaskScope()`, `RunWorker()`, `WorkerSequence`, and `SystemTask` ([tasks and system tasks](../huxerui-app-development/references/fundamentals.md#lifecycle-and-tasks)), updating `State<T>` back on the application thread.
- Map desktop and mobile shell integrations (Electron/Tauri IPC, custom title bars, multi-window management, menu bars, system tray, global shortcuts, file pickers, drag-and-drop, clipboard, permissions, and notifications) to [windowing and navigation](../huxerui-app-development/references/navigation-and-window.md), [external drag-and-drop](../huxerui-app-development/references/gestures-and-drag-drop.md), [local notifications](../huxerui-app-development/references/local-notifications.md), or `PlatformModule` / `PlatformView` bridges when genuine host interop remains.

Build and exercise the rewritten application or component on the applicable targets. Compare it with the source under matching conditions and report verified behavior, intentional changes, and any untested assumptions.
