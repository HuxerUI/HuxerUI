# Theme, Animation, and Presentation

## Theme

`ThemeSpec` groups color, typography, shape, spacing, elevation, motion, interaction (focus ring), semantic brightness, and control density. Built-in boundaries: `HuxerTheme`, `HuxerDarkTheme`, `MaterialTheme`, `MaterialDarkTheme`. Never use `ThemeDefinition{ThemeSpec}` to construct Huxer Design or Material—it omits their component-style mappings.

Customization order: built-in theme → customize built-in `ThemeSpec` tokens → override a complete typed component style → define a new typed style for a custom app component → build a new theme system. Read tokens with `UseTheme()` and avoid hardcoding Material visuals under Huxer Design or custom themes.

## Control density

Both themes default to `ControlDensity::Standard`. For a dense toolbar or inspector, set `spec.control_density = ControlDensity::Compact;` before passing the light or dark `ThemeSpec` to `HuxerTheme` or `MaterialTheme`. This reduces control padding and hit areas while preserving font sizes and page spacing. Custom composables can read `UseTheme().control_density`.

## System appearance

`UseSystemThemeBrightness()` (`<huxerui/environment.h>`) reads and observes the host window's `ThemeBrightness::Light`/`Dark` preference during composition (no state slot, safe to call conditionally, defaults to `Light`). Keep follow-system vs override (`std::optional<ThemeBrightness>`) in app state:

```cpp
auto theme_override = UseState(std::optional<ThemeBrightness>{});
const std::optional<ThemeBrightness>& selected = theme_override;
const ThemeBrightness brightness = selected ? *selected : UseSystemThemeBrightness();
ThemeSpec theme = brightness == ThemeBrightness::Dark
    ? MaterialDarkThemeSpec() : MaterialLightThemeSpec();
return MaterialTheme {
  theme,
  SettingsContent(theme_override),
};
```

- Setting an override unsubscribes from host changes; resetting to `std::nullopt` resubscribes. Share across windows via an app model.
- Changing `ThemeSpec::brightness` alone does not invert the palette—start from `HuxerLightThemeSpec()`, `HuxerDarkThemeSpec()`, `MaterialLightThemeSpec()`, or `MaterialDarkThemeSpec()`, edit tokens, and pass to `HuxerTheme` or `MaterialTheme`.
- Customize tonal pairs (`primary_container`/`on_primary_container`, `tertiary_container`/`on_tertiary_container`) together for light/dark contrast. `ThemeBrightness` is distinct from `SystemBarContentBrightness` (system icon/text contrast).

## Typed component styles

Component styles are typed `Environment` values (verify fields in active SDK headers):

| Area | Styles | Header |
| --- | --- | --- |
| Text & controls | `TextStyle`, `ButtonStyle`, `IconButtonStyle`, `ChipStyle`, `DividerStyle`, `SegmentedButtonStyle`, `TabsStyle`, `BreadcrumbStyle`, `TreeViewStyle`, `SelectStyle`, `TextFieldStyle` (`TextFieldVariantStyle` and `TextFieldLabelPlacement`), `ComboBoxStyle`, `CheckboxStyle`, `RadioButtonStyle`, `SwitchStyle`, `ProgressCircleStyle`, `ProgressBarStyle`, `RefreshBoxStyle`, `SliderStyle`, `SpinBoxStyle`, `DatePickerStyle`, `TimePickerStyle` | `text.h`, `theme.h` |
| Scrolling | `ScrollBarStyle` | `modifier.h` |
| Navigation | `NavigationStyle`, `TopAppBarStyle`, `NavigationBarStyle`, `NavigationPaneStyle`, `DrawerStyle` | `navigation.h` |
| Presentation | `ToastStyle`, `SnackBarStyle`, `TooltipStyle`, `DialogStyle`, `BottomSheetStyle`, `PopupStyle`, `MenuStyle` | `presentation.h` |
| System bars | `SystemBarsAppearance` | `window.h` |

- Surface types: `VisualFill` (color/gradient/image fill), `Border` / `std::optional<Border>`, and `CornerRadii` (plain geometry, distinct from the `CornerRadius` modifier in [modifiers.md](modifiers.md#borders-corner-radii-and-shadows)). Use `Color` for text, icons, indicators, dividers, scrims, and tracks. Preserve `TimePickerStyle`'s distinct active-field, AM/PM, and dial selection roles.
- `ThemeDefinition::Set(value)` replaces a complete style, including layout fields. The theme does not reapply density to overrides. To preserve the active theme and sizing, copy the resolved style inside the themed subtree with `auto style = UseEnvironment<ButtonStyle>();` before editing it. `ButtonStyle::Default()` returns Huxer Design light defaults at standard density. Each `SurfaceStyle` preserves unspecified fields when resolving states or applying it in `.With(...)`. Chips also support `selected` and `disabled_selected`.
- Each `ButtonStyleFor<Variant>` has its own theme entry. `ButtonStyle` applies to filled buttons only. Use `TonalButtonStyle`, `OutlinedButtonStyle` or `TextButtonStyle` for the other variants. Read the active style with `UseEnvironment<OutlinedButtonStyle>()` before editing `normal` or `disabled`.
- Huxer Design is the default. Use `HuxerThemeDefinition(tokens, {.glass = false})` for opaque floating surfaces. Customize `DialogStyle::surface`, `MenuStyle::surface` or `SelectStyle::popup_surface` for local changes.
  - App-wide override: start from `MaterialThemeDefinition(tokens)` / `MaterialDarkThemeDefinition()` or `HuxerThemeDefinition(tokens)` / `HuxerDarkThemeDefinition()`, call `.Set(...)`, wrap in `Theme { definition, AppContent() }`.
  - Local subtree override: create an empty `ThemeDefinition overrides; overrides.Set(style);` and wrap in `Theme { overrides, Subtree() }` (inherits outer `ThemeSpec` and all unset styles). Never chain `.With(...)` or `.On<...>()` onto `Theme { ... }` itself—attach modifiers to the inner View.

For exact default heights, hit areas, and corner radii of `HuxerTheme` vs `MaterialTheme`, see [Built-in theme metrics reference](ui-patterns.md#built-in-theme-metrics-reference).

## Indication

`Indication` controls transient focus, hover, press, and ripple layers (`IndicationLayer` with `fill`, `foreground`, `border`, `corner_radii`, `shadow`, `backdrop`, `placement` and `enter`/`exit` specs, plus `RippleEffect`, `FocusRing`, `IndicationGeometry`); normal backgrounds/borders belong in component styles. Keep focus visible and disabled states clear.

## Animation

- Specs: `SnapSpec`, `TweenSpec`, `SpringSpec`, `KeyframeSpec`, `AnimationPlayback` (delay, iterations, restart/reverse).
- Use `Offset({dx, dy})` for immediate translation or `Offset(AnimateTo(target, TweenSpec{}))` for an animated `Point` target. Like `Opacity`, `Scale`, `Rotation` and `ViewMotion`, these leave parent layout unchanged.
- Both built-in themes enable motion by default. Set `spec.motion.reduced_motion = true` before constructing the theme to skip overlay transitions and move selection indicators immediately. Indeterminate progress stays still and the focused caret stays visible. Message dismissal timers still run.
- Drive retained animation with `MotionController` and `FrameInfo`. Custom timing loops should stop requesting animation frames under `FrameInfo::reduced_motion`. Avoid per-frame `State` writes.
- Configure overlay entry and exit with `PresentationMotion` and `PresentationEffect`. Override timing on individual tracks or set `scrim_motion` for dialogs, sheets and drawers. Share pure effects returning `TransitionSample` (opacity and transform only) between `ViewMotion` and `PresentationEffect`.
- Scene transitions (`UseSceneTransition()`): `RunFromView(view_handle, spec, mutation)`, `RunAt(window_point, spec, mutation)`, or `RunFromCurrentInteraction(spec, mutation)` inside synchronous Click/component/Menu/key/accessibility callbacks (throws `std::logic_error` outside that callback; async work captures geometry and calls `RunAt`). Custom effects are copied, equality-comparable values with pure `TransitionFrame Evaluate(const TransitionContext&) const` returning `TransitionSample` + `ClipShape` factories.

```cpp
Button("Next").OnClick([transition, page] {
  transition.RunFromCurrentInteraction(
      Transition{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
      [page] { page += 1; }
  );
});
```

- Page transitions: attach `.With(PageTransition{push, pop, replace})` to a `NavigationStack` page root (overrides `NavigationStyle::motion`; empty = immediate; `Transition::Reversed()` swaps samples and draw order).
- Shared transitions (`<huxerui/animation.h>`): attach `.With(SharedElement(key))` (same content) or `.With(SharedBounds(key))` (crossfade inside moving bounds), plus optional `BoundsTransform(value)` (`Rect Evaluate(Rect, Rect, float) const`). `NavigationStack` pairs pages automatically; local mutations use `UseSharedTransition()`, `container.With(handle.Scope())`, and `handle.Run(AnimationSpec, sync_mutation)`. Keys must be unique per side and never match both ancestor and descendant. Local scopes block input during playback; missing, ancestor-clipped, native, external-texture, or unsupported-transform content skips pairing.

## Presentation services

- `UseToast()`: passive timed messages (`toast.Show(text, ToastOptions{.duration = 2.0})`—`duration` is `double` seconds, not `std::chrono`).
- `UseSnackBar()`: single window-scoped actionable banner (`snack_bar.Show("Item deleted", "Undo", RestoreItem)`); newer calls atomically replace the current request.
- `UseDialog()`: modal dialogs—standard 1-button `dialogs.Show(title, msg, positive, on_pos)` and 2-button `dialogs.Show(title, msg, positive, negative, on_pos, on_neg)`, or custom `DialogFactory` taking `DialogContext` with `.Dismiss()`, plus `DialogHandle::Update(...)`. Custom factory dialogs do **not** auto-wrap in a themed card (style the surface with `Background`, `Padding`, `CornerRadius`, `Frame`, `Shadow`) and should call a `[[huxerui::composable]]` function when using `UseState`. Set `DialogOptions::initial_focus` to a bound [ViewHandle](modifiers.md#mounted-view-targets) inside the dialog for one focus attempt (falls back to first eligible control; closing restores prior focus).
- `UseBottomSheet()`: bottom modal sheet (`BottomSheetOptions`, `BottomSheetContext`).
- `UsePopup()`: `Show(target, factory, options)` tracks a bound `ViewHandle` across layout/scroll/transforms (factory receives `PopupContext` with `.Dismiss()`); `ShowAtAnchor(target, local_bounds, ...)` + `UpdateAnchor(id, local_bounds)` tracks a node-local rect (`false` if stale or wrong mode); `ShowAt(window_point, ...)` uses fixed window DIPs; `Update(...)` updates live content. Configure `PopupOptions` (`placement` `AnchorPlacement{AnchorSide, AnchorAlignment}`, `gap`, `viewport_margin`, `offset`, `dismiss_on_outside_press`, `retain_anchor_focus` so non-focusable popup clicks keep focus on an anchored editor) and `PopupStyle::motion` (`std::optional<PresentationMotion>` with distinct enter and exit effects. `MaterialTheme` enables subtle scale+fade by default).
- `UseMenu()`: anchored menus (`menu.Show(target, {MenuItem("Rename", RenameItem), MenuItem("Delete", DeleteItem)})` or `ShowAt(window_point, ...)`; `MenuOptions` supports `width`, `max_height`, `placement`, `gap`, `viewport_margin`, and `MenuStyle::maximum_height` sets an optional theme-wide height cap with automatic vertical scrolling on overflow; `MenuItem` also supports `Checked`, `IconTint`, `Enabled`, and `MenuItem(TextEditingAction)`).
- `Tooltip`: modifier for hover, focus, and long-press help.

Layers render outside the main tree but capture live `Environment` (following theme updates and retaining last values if the provider unmounts). Handles are window-bound and cannot present from an app task without a live window context. Style via `ToastStyle`, `SnackBarStyle`, `DialogStyle`, `BottomSheetStyle`, `PopupStyle`, `MenuStyle`, `TooltipStyle` (all support `PresentationMotion`). For custom app-level layers outside the main tree (such as persistent global banners or HUD overlays), acquire `LayerController` via `WindowContext::Layers()` (`<huxerui/layer.h>`): `Attach(LayerOptions, content)` / `Update(id, ...)` / `Dismiss(id)` with `LayerLevel::{Presentation, Notification, System}`, `LayerPointerPolicy::{PassThrough, Content, Barrier}`, and `LayerCancelPolicy::{PassThrough, Consume, Dismiss}`.
