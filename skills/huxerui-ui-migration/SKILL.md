---
name: huxerui-ui-migration
description: Port an existing UI from another framework to HuxerUI, or reproduce a design from Figma, screenshots, or recordings. Use for migration planning, implementation, and comparisons with the source UI.
---

# Migrate a UI to HuxerUI

Start with the requested unit of work, whether it is one control, a screen, a library, or an application. For a review or migration plan, describe the changes and gaps before writing code. For an incremental port, preserve the surrounding project, public interfaces, and working domain logic.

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

- For visual reproduction, preserve measured sizes, typography, assets, and the supplied states. For a functional port, preserve user actions and outcomes. For a native redesign, follow the destination project's conventions where the user allows changes.
- Identify who owns each value, which actions update it, and what survives navigation, reordering, and removal. Keep reusable models and services. Check [official libraries](../huxerui-app-development/references/official-libraries.md) for specialized features and verify target support before proposing a dependency.
- Reuse the project's theme, build system, and resource namespace. When starting from scratch, choose the closest [theme and component styles](../huxerui-app-development/references/theme-animation-presentation.md) for the source. Use `ThemeDefinition::Set(...)` for component overrides such as control borders, `MenuSeparatorMode::BetweenSections` or a compact `SelectStyle::minimum_width`. Changing `ThemeSpec::colors.outline` alone leaves built-in `HuxerTheme` control borders unchanged. Carry over the appearances and breakpoints the product supports.

## Translate behavior across frameworks

- Check [built-in controls](../huxerui-app-development/references/components.md) before rebuilding a composite control. Map a leading icon and label to `Button(icon, label)` and an editor inside a custom surface to `TextField(value).Variant(TextFieldVariant::Plain)`. For partial selection use `Checkbox(label, all_selected).Indeterminate(some_selected && !all_selected)`. If the source cycles through three states, keep that transition logic in the app.
- Separate outer spacing, decoration, and content bounds. HuxerUI property modifiers share a node. A later `Padding` replaces an earlier one, and the background and border cover the outer bounds. Use parent spacing or a separate container when the source has distinct margins or hit areas—never wrap a single child in a braced container of the same C++ type (`Column { inner_column }`, `Row { inner_row }`, or `Stack { inner_stack }`), which invokes the move constructor and overwrites the inner node's modifiers; wrap a single child in a different container such as `Stack { inner }` instead (using `Align(HorizontalAlignment::Stretch, VerticalAlignment::Start)` for auto-height vertical cards inside a scrollable so `VerticalAlignment::Stretch` does not re-measure inner `MainAlign::Center` or `Spacer()` columns with a tight height).
- Map sizing to the parent's actual constraints. `Row` and `Column` default to cross-axis start alignment. Use `CrossAlign(CrossAxisAlignment::Stretch)` for fill and `Grow()` for remaining main-axis space in a bounded parent (inside a stretched `Column`, place a fixed-width control such as `Select` in `Row { control, Spacer() }` so tight cross-axis constraints do not widen it). Keep the default `MainAlign(MainAxisAlignment::Start)` for rows that should hug their contents. Use `Stack {}.With(Frame{.width = w})` for a fixed gap because `Spacer()` grows by default. In a row with trailing actions, a single-line label can use `Text(title).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow())`.
- Keep stable keys for reordered stateful children. Capture `State<T>` handles by value; in retained C++ models or services, always value-initialize `State<T>` fields (`State<T> field{T{}};`) because a default-constructed `State<T>` holds no cell and throws on read or assignment. Equality lets the SDK skip equal writes when `T` supports comparison. Convert distinct `TypedView` branches in ternary expressions explicitly (`cond ? View(a) : View(b)`). For editable text, accept the full `TextEditingValue` so selection and IME composition survive updates.
- Match the source effect's owner and cancellation point. Call `Lifecycle(setup, dependencies...)` directly during composition. Use its cleanup for subscriptions or tasks tied to a changing dependency. See [state and lifecycle](../huxerui-app-development/references/fundamentals.md).
- Preserve the source's scroll and clipping boundaries. Use an anchored popup or a window layer for overlays that must escape a scroll viewport. Keep local decorations with their content.

Build and exercise the migrated portion on the applicable targets. Compare it with the source under matching conditions and report verified behavior, intentional changes, and any untested assumptions.
