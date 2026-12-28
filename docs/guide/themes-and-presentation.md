# Themes and Presentation

## Theme providers

HuxerUI uses Huxer Design by default. Huxer Design and Material 3 both provide light and dark themes. Theme providers are transparent `Environment` boundaries supplying colors, typography, component styles, motion, and presentation policy to their subtree without adding layout geometry:

```cpp
return MaterialTheme {
  Content(),
};
```

```cpp
return HuxerDarkTheme {
  Content(),
};
```

Without an explicit theme, scroll bars and page transitions use the same defaults as `HuxerTheme`. The scroll bar is 3.5 logical pixels wide, and the full-width page slide takes 220 ms in either direction. Explicit scroll bar styles and page transitions take precedence.

`HuxerTheme` opens menus from their anchors, lifts dialogs into place and slides sheets and drawers from the edge. `ThemeSpec::motion` provides the `enter` and `exit` curves and the `gentle` and `responsive` springs.

Both built-in themes enable motion by default. Set `spec.motion.reduced_motion = true` before creating the theme to skip presentation transitions and move selection indicators immediately. Indeterminate progress indicators stay still and the focused text caret stays visible even with custom animation timings. Tabs still scroll to reveal a selected item, and messages keep their dismissal timers.

`MenuStyle`, `SelectStyle`, `ComboBoxStyle`, and `TreeViewStyle` use `item_corner_radii` for row highlights and interaction feedback. Huxer Design uses an 8 DIP radius and neutral hover and press colors. The popup surface and the field that opens it keep their own corner radii.

Pass a customized `ThemeSpec` to override tokens while keeping the chosen theme system, or set `TypographyScheme::family` to apply a custom font family across theme-derived styles while keeping sizes independent:

```cpp
auto family = FontFamily::FromResources({
  app::raw::brand_regular_ttf,
  app::raw::brand_bold_ttf,
});
auto theme = MaterialLightThemeSpec();
theme.typography.family = family;
theme.typography.body_medium = 16.0F;
return MaterialTheme {
  std::move(theme),
  Content(),
};
```

This assumes `raw/brand_regular.ttf` and `raw/brand_bold.ttf` in the resource directory. Create file/byte families once and reuse them (resource families are cached by `Resources`); explicit `TextStyle::font` and full span `Font` overrides keep their own family, while size/weight/slant overrides preserve the inherited one (see [custom fonts](components.md#custom-fonts)). `ColorScheme::primary_container`/`on_primary_container` and `tertiary_container`/`on_tertiary_container` (used by Material TimePicker's AM/PM selector) define tonal surfaces—customize each container and its foreground together to keep readable contrast.

## Control density

Both themes use `ControlDensity::Standard` on every platform. For a toolbar, inspector, or other workspace used with a mouse and keyboard, set `ThemeSpec::control_density` before building the theme.

```cpp
auto theme = MaterialLightThemeSpec();
theme.control_density = ControlDensity::Compact;
return MaterialTheme {
  std::move(theme),
  Inspector(),
};
```

Use the same field with `HuxerTheme` and either dark palette. The [theme example](../../examples/theme/main.cpp) switches both previews together. Custom composables can read `UseTheme().control_density`.

Compact sizing adjusts buttons, chips, segmented buttons, tabs, selection controls, text fields, selects, combo boxes, spin boxes, menu items, and tree rows. It preserves font sizes and page spacing. Labels, validation messages, and multiline input may increase the measured height. Local styles and explicit [frame constraints](layout.md#constraints) still apply.

Smaller controls also have smaller hit areas. Keep standard sizing for touch-oriented panels. Window width and display scale do not select a density.

## System light and dark appearance

`UseSystemThemeBrightness()` reads and observes the current window host's `ThemeBrightness` (`Light` or `Dark`, defaulting to `Light` when unavailable and respecting per-window overrides). It allocates no ordered state slot and may be called conditionally, but throws `std::logic_error` outside composition. `UseTheme().brightness` reports the inherited HuxerUI theme independently (setting `brightness` alone does not recolor a palette, and default `Theme`/`HuxerTheme`/`MaterialTheme` stay light). Combine an optional user override with the system preference:

```cpp
View App() {
  auto theme_override = UseState(std::optional<ThemeBrightness>{});
  const std::optional<ThemeBrightness>& selected = theme_override;
  const auto brightness = selected ? *selected : UseSystemThemeBrightness();
  auto theme = brightness == ThemeBrightness::Dark
      ? MaterialDarkThemeSpec() : MaterialLightThemeSpec();
  return MaterialTheme {
    std::move(theme),
    SettingsPage(theme_override),
  };
}
```

When `theme_override` holds a value, the scope unsubscribes from system changes until reset to `std::nullopt`. Host sources are Apple effective appearance/trait collection, Android `uiMode` (with Force Dark disabled on `HuxerUIView`), Windows `UISettings`, Linux desktop portal color-scheme (read asynchronously, starting as `Light`), and Web `prefers-color-scheme`. Native title bars and embedded platform controls stay host-owned. Open presentation layers keep their captured live `Environment` and update themed surfaces on the same frame while preserving layer IDs, content state, focus, timeouts, and in-progress dismissals (retaining the last values if their provider unmounts).

`TextFieldStyle::label_placement` controls the visual label except in `TextFieldVariant::Plain`, which always uses a hidden label. Huxer Design uses `TextFieldLabelPlacement::Above` with an outlined editor. Material uses `Floating`. Choose `Hidden` to keep the accessible name while hiding the visual label. The optional `TextFieldVariantStyle::focused_shadow` is drawn only when the field is enabled, focused, and valid.

`SelectStyle::focused_border` sets the inner outline for visible focus. `SelectStyle::focus_ring` overrides the theme's outer ring. Huxer Design gives the trigger the same outline and subtle halo as an outlined text field. An invalid trigger keeps its error color.

`TabsStyle::indicator`, `SwitchStyle::checked_track`, `SliderStyle::active_track`, and `ProgressBarStyle::indicator` accept solid colors or gradients as a `Brush`. Use `TabsStyle::indicator_motion` and `SwitchStyle::motion` to select a tween, spring, or immediate transition.

## Huxer Design materials

Floating surfaces such as menus, dialogs, drop-down lists, and floating bars use glass by default. Ordinary cards, buttons, and scrolling lists do not need a backdrop filter. To use opaque floating surfaces, pass the material option when building the theme.

```cpp
return Theme {
  HuxerThemeDefinition(HuxerLightThemeSpec(), {.glass = false}),
  AppContent(),
};
```

Use `HuxerDarkThemeSpec()` for dark colors. The option affects the generated Huxer Design styles only. An explicit `Backdrop` or custom surface keeps its own filter.

## Component styles

Built-in components resolve typed styles (geometry, colors, typography, indication, motion) from the closest `Theme`. Surface fills use `VisualFill` (solid color, gradient, image asset, or image resource), rectangular outlines use `Border` (uniform `Border(color, width)`, per-edge `Border(color, EdgeInsets)`, `Border::Left/Bottom/...`, or `std::optional<Border>` when omitted by default), and shapes use `CornerRadii` (including asymmetric forms like `CornerRadii::Top(16.0F)`, applied on Views via the `CornerRadius` modifier):

```cpp
ButtonStyle style = ButtonStyle::Default();
style.normal.background = LinearGradient{
    .stops = {{0.0F, Color::Rgb(75, 92, 255)}, {1.0F, Color::Rgb(142, 68, 255)}},
};
style.normal.corner_radii = CornerRadii{16.0F, 4.0F, 16.0F, 4.0F};

ThemeDefinition definition;
definition.Set(style);
```

Each `ButtonStyleFor<Variant>` specialization has its own theme entry. `ButtonStyle` is the alias for `ButtonStyleFor<ButtonVariant::Filled>` and applies when no variant is specified. The other aliases are `TonalButtonStyle`, `OutlinedButtonStyle` and `TextButtonStyle`. The last `Variant()` call selects the base style before local modifiers run, even when `.With(...)` comes first.

For example, copy the active outlined style during composition to change its border while preserving the theme's feedback and disabled appearance. The filled button continues to inherit its style.

```cpp
auto outlined = UseEnvironment<OutlinedButtonStyle>();
outlined.normal.border = Border{UseTheme().colors.primary};
return Theme {
  ThemeDefinition{}.Set(std::move(outlined)),
  Row {
    Button("Cancel").Variant(ButtonVariant::Outlined),
    Button("Save"),
  }.With(Spacing(8.0F)),
};
```

Use `SurfaceStyle` directly in `.With(...)` or as part of a component style. It groups `background`, `foreground`, `border`, `corner_radii`, `shadow`, and `backdrop`. Omitted properties preserve earlier values. Use a zero-width border, transparent shadow, or zero-radius blur to remove the corresponding effect.

`Shadow`, `PaintContext::DrawShadow()` and `DrawPathShadow()` draw outside the original shape, keeping translucent surfaces clear. `offset` moves the shadow and `spread` expands or shrinks a rectangular shadow before blur. A zero blur radius produces a hard edge. Rectangle fill, border, shadow, and clip commands expose all four normalized radii in `corner_radii`, in clockwise order from the top left.

Buttons and icon buttons use `normal` and `disabled`. `ButtonStyle::icon_size` and `icon_spacing` size the leading icon and its gap to the label. Vector icons follow the label foreground, and raster icons retain their colors. Chips apply `normal`, then `selected` when selected. At the disabled boundary they also apply `disabled`, followed by `disabled_selected` for selected chips. A surface foreground overrides the label color. Container styles such as `DialogStyle` and `MenuStyle` use `surface`. `SelectStyle` and `ComboBoxStyle` use `popup_surface` for their choices.

`ThemeDefinition::Set` replaces the entire typed style. To change just a few fields in a theme, start from the active style inside its subtree.

## Interaction indication

Interactive controls derive visual feedback (state layer, border, content tint, focus ring, or ripple) from shared interaction state (hovered, focused, pressed, dragged, selected, disabled) without changing layout. Normal appearance belongs in the component style; `Indication` covers only transient feedback and can be customized or disabled per View.

The highest-priority configured state wins in press, hover, visible-focus order. Each `IndicationLayer` has its own fill placement and enter and exit timing. The fill overlays the surface. Border, corners, and shadow can animate. Foreground and backdrop overrides switch immediately. The backdrop always samples behind the entire View, so it is visible through a translucent background. A separate `FocusRing` preserves keyboard feedback.

Use `IndicationLayer::foreground` on a clickable container together with `Foreground(...)` and `InheritForeground{}` on descendant `Text` and vector `Image` Views to recolor multi-part actions together:

```cpp
return Row {
  Image(back_icon).With(InheritForeground{}),
  Text("Back").With(InheritForeground{}),
}.With(
    Foreground(normal_color),
    Indication{.press = IndicationLayer{.foreground = pressed_color}}
).OnClick(go_back);
```

Active layers resolve in press, hover, then visible-focus order, falling back to `Foreground` (inheritable from any ancestor) or the child's own style/tint. An explicit `Indication` replaces default state layers and ripples, and nested interactive targets use their own indication. See [Interaction and Indication Design](../design/interaction-indication.md).

## Backdrop filters

Attach `Backdrop` to filter pixels already painted behind a View (using the View's resolved corner radii, before background fill, border, and content). Pair it with a translucent `Background` to tint the result and keep text readable when no background pixels are available:

```cpp
toolbar.With(
    Backdrop(BackdropFilter::GaussianBlur(8.0F)),
    Background(Color::Rgb(255, 255, 255, 0.24F)),
    CornerRadius(16.0F)
);
```

Gaussian sigma is in logical pixels. `PaintContext::DrawBackdrop(rect, filter, radii)` applies the same filter inside a `Canvas`. Filters can sample behind an opacity group throughout a fade. Sampling stops at `PlatformView` and independently composed surfaces. Libraries can define custom effects with `BackdropShader::FromSources()`. See [Backdrop filters](../design/rendering.md#backdrop-filters).

HarmonyOS supports Gaussian blur and custom shaders in windows and offscreen bitmaps. It tries `GlslEs300` first, then `GlslEs100`. If neither variant can run, the filter uses its declared Gaussian blur or leaves the original pixels unchanged.

## Animation

Use `.With(Offset({12.0F, -4.0F}))` for immediate translation or `.With(Offset(AnimateTo(target, TweenSpec{})))` to animate changes to a `Point` target. Both preserve the original layout.

Use `ViewMotion` for a single View driven by one progress value. Use `PresentationMotion` to define separate hidden endpoints for an overlay. Each `PresentationEffect` animates between its hidden values and the unmodified visible content. An optional timing on a property overrides the shared timing for that property.

```cpp
DialogStyle dialog = DialogStyle::Default();
dialog.motion = PresentationMotion{
    .enter = PresentationEffect{SpringSpec{}}
                 .Opacity(0.0F, TweenSpec{0.12})
                 .Offset({0.0F, 8.0F})
                 .Scale(0.94F),
    .exit = PresentationEffect{TweenSpec{0.15}}.Opacity(0.0F).Scale(0.98F),
};
dialog.scrim_motion = ScrimMotion{TweenSpec{0.18}, TweenSpec{0.14}};
```

`DialogStyle`, `BottomSheetStyle` and `DrawerMotion` accept optional `scrim_motion`. Without an override the scrim follows the primary progress. `BottomSheetStyle::hidden_opacity` controls fading separately from travel. Use `1.0F` to slide an opaque sheet. Closing keeps the existing input barrier until all exit animations finish.

A copyable, equality-comparable effect with `TransitionSample Evaluate(const TransitionContext&) const` works in both `ViewMotion{progress, effect}` and `PresentationEffect{effect, animation}`. Return only transform and opacity, with identity at progress one for presentations. Do not mix a custom effect with property tracks. For two scenes or pages use `Transition` and return a `TransitionFrame` instead.

Retained animations update mounted presentation state without recomposing every frame, sharing frame scheduling and reduced-motion policy across `MotionController`, theme transitions, and scene transitions. `Transition` pairs a copyable, equality-comparable effect (`FadeTransition`, `SlideTransition`, `ScaleFadeTransition`, `CircularRevealTransition`, or a custom type), an `AnimationSpec`, and an optional delay in seconds; default `Transition` is immediate, and transitions reject repeats and undamped springs (`MotionController` supports broader playback).

Scene transitions animate outgoing and incoming content on one progress clock. Inside a synchronous component event, call `RunFromCurrentInteraction` to anchor a circular reveal at the pointer or keyboard/accessibility activation center:

```cpp
Button("Next").OnClick([transition, page] {
  transition.RunFromCurrentInteraction(
      Transition{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
      [page] { page += 1; }
  );
});
```

Use `RunAt` with retained geometry for async work, and `RunFromView` with a `ViewHandle` when the reveal belongs to a stable View. Under reduced motion, the runtime takes the reduced or immediate path automatically while still running mutations. In [UI Gallery’s Motion studio](../../examples/ui_gallery/motion.cpp), replay an entrance or use the palette button beside it to apply the [selected effect](../../examples/ui_gallery/effects.cpp) to a window-wide theme change.

### Custom effects

Implement `Evaluate(const TransitionContext&) const` returning a `TransitionFrame` (outgoing/incoming `TransitionSample`s and drawing order; include `<algorithm>` for `std::clamp`):

```cpp
struct LiftTransition {
  float distance = 32.0F;

  TransitionFrame Evaluate(const TransitionContext& context) const {
    const float progress = std::clamp(context.progress, 0.0F, 1.0F);
    auto frame = FadeTransition{}.Evaluate(context);
    frame.incoming.transform.translate_y = distance * (1.0F - progress);
    frame.incoming.clip = ClipShape::Rectangle(context.bounds);
    return frame;
  }

  bool operator==(const LiftTransition&) const = default;
};
```

`Evaluate` must be pure (no hooks, state mutations, or nested transitions), match the stable outgoing presentation at `0` and incoming presentation at `1`, and handle finite spring overshoot gracefully (the executor owns completion). `ClipShape` offers `Rectangle`, `RoundedRectangle`, `Circle`, and `FromPath`; transforms apply in container-local logical coordinates before clipping. Use `TransitionOrder::OutgoingAbove` to paint departing content on top, `Reversed()` / `Reversed(animation)` to swap sides and run at `1 - progress`, and `IsImmediate()` to test for zero-duration specs.

### Fragments and synchronized decoration

Populate a side's `fragments` to animate separate slices of the same page or scene without duplicating state or handlers (painted first to last; each `TransitionFragment::source_clip` clips in container-local coordinates before `fragment.transform`, then the sample's common transform, opacity, and clip apply):

```cpp
TransitionFrame frame;
frame.order = TransitionOrder::OutgoingAbove;
frame.outgoing.fragments = {
  TransitionFragment{
      .source_clip = ClipShape::Rectangle({0.0F, 0.0F, 160.0F, 240.0F}),
      .transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, -40.0F, 0.0F},
  },
  TransitionFragment{
      .source_clip = ClipShape::Rectangle({160.0F, 0.0F, 160.0F, 240.0F}),
      .transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, 40.0F, 0.0F},
  },
};
```

An effect may also define `void Paint(PaintContext&, const TransitionContext&) const` (include `<huxerui/paint.h>`) to draw synchronized decoration clipped to the transition container above both sides (`Transition::Paint()` forwards it, and `Reversed()` passes `1 - progress`). Keep `Paint` pure, balance every pushed clip and transform, do not retain or finish the context, and compute particles deterministically from `progress` with fixed seeds instead of integrating state across frames.

Fragments replay retained render commands (more fragments increase render cost), cannot replicate native `PlatformView`s (Navigation falls back to a decoration-free fade when a fragmented page contains one), and keep `ExternalTexture` producer-backed pixels live.

### Page transitions

Attach `PageTransition` to the page root (including a transparent `Scope` or `Environment` boundary) to override `NavigationStyle::motion` (`PageTransition{}` disables all three):

```cpp
const Transition enter{LiftTransition{}, TweenSpec{0.28}};
return Column {
  Text("Product details"),
}.With(PageTransition{
    .push = enter,
    .pop = enter.Reversed(TweenSpec{0.22}),
    .replace = Transition{FadeTransition{}, TweenSpec{0.18}},
});
```

Push uses the incoming page's `push`, Pop uses the departing page's `pop`, and Replace uses the incoming page's `replace`. The chosen spec freezes per operation, predictive Back scrubs its progress, page interaction pauses during playback while Back gestures stay active, and fragments add no hit-test or accessibility duplicates. Page effects receive no implicit interaction origin (use `context.bounds` or captured origin data). `SharedElement`/`SharedBounds` follow the same clock.

Scene and page transitions compose if a scene mutation navigates (use an immediate page transition to keep only the scene effect). Scene transitions replace active visual work, reject recursive calls, keep committed state writes if a mutation throws, skip visual retention under reduced motion, fall back to a frozen-scene fade for `PlatformView`s, and can increase retained memory under rapid interruption.

### Shared elements and local changes

From `<huxerui/animation.h>` (or the umbrella header), use `SharedElement(key)` for the same visual moving between two locations and `SharedBounds(key)` for different visuals that should move and crossfade together:

```cpp
Image(product.image).With(SharedElement(product.id));
Column {
  Text(product.name),
  Text(product.description),
}.With(SharedBounds("product-summary"));
```

`NavigationStack` pairs keys between participating pages automatically. For in-page changes, attach a stable `UseSharedTransition()` `Scope()` to one View and wrap synchronous state updates in `Run()`:

```cpp
auto expanded = UseState(false);
auto shared = UseSharedTransition();
return Column {
  Button("Expand").OnClick([shared, expanded] {
    shared.Run(TweenSpec{0.5, Easing::EaseInOut}, [expanded] { expanded = !expanded; });
  }),
  Stack {
    Image(product.image).With(
        Frame{expanded ? 200.0F : 96.0F, expanded ? 200.0F : 96.0F},
        SharedElement(product.id)
    ),
  }.With(Frame{.height = 240.0F}, shared.Scope()),
};
```

Inside `Scope()`, unmatched content updates immediately while shared descendants animate and interaction pauses (place retarget controls outside `Scope()`; re-invoking `Run()` retargets from the last committed visual without velocity continuity, and every mutation runs even under reduced motion). Shared keys are separate from `View::Key` (strings and signed/unsigned integers are distinct), must be unique per side with matching marker kind, and cannot mark both an ancestor and its descendant; outer active operations include nested local scopes, while nested `NavigationStack`s stay separate.

Customize motion paths with a copyable, equality-comparable bounds transform whose pure `Evaluate(Rect from, Rect to, float p)` matches both endpoints exactly and returns finite, non-negative bounds even under overshoot (Pop traverses in reverse):

```cpp
struct ArcBounds {
  float lift = 24.0F;
  Rect Evaluate(Rect from, Rect to, float p) const {
    return {
        from.x + (to.x - from.x) * p,
        from.y + (to.y - from.y) * p - lift * 4.0F * p * (1.0F - p),
        from.width + (to.width - from.width) * p,
        from.height + (to.height - from.height) * p,
    };
  }
  bool operator==(const ArcBounds&) const = default;
};

Image(product.image).With(SharedElement(product.id).BoundsTransform(ArcBounds{}));
```

`SharedElement` paints one visual (source locally, destination on Push/Replace, departing page on Pop), while `SharedBounds` crossfades; text scales/crossfades with retained paint instead of reflowing. Prepare images and scroll positions beforehand: missing, unrealized, ancestor-clipped, rotated/skewed, fragmented, `PlatformView`, and `ExternalTexture` subtrees fall back to ordinary drawing, and target geometry/content or scope visibility changes release the active pair. Shared visuals draw above page fragments and below effect decoration. See the [Reading Room navigation example](../../examples/navigation/main.cpp) and [Shared transitions](../design/animation.md#shared-transitions).

## Tooltips

Attach `Tooltip` to any anchor View for short contextual help; the presentation service and theme own delay, placement, and dismissal. Hover delay restarts on pointer motion over the anchor and hides on move, while keyboard focus maintains its own visible Tooltip independently.

## Toast and SnackBar

Use `Toast` for passive, non-interactive notifications (each returns an id for dismissal), and `UseSnackBar()` when feedback needs an optional action:

```cpp
auto snack_bar = UseSnackBar();

return Button("Delete")
    .OnClick([snack_bar] {
      DeleteItem();
      snack_bar.Show("Item deleted", "Undo", [snack_bar] {
        RestoreItem();
        snack_bar.Show("Item restored");
      });
    });
```

Only one `SnackBar` is active per window (a new call atomically replaces the previous one, and invoking its action dismisses it first). The default 4-second timeout pauses while hovered, focused, pressed, or inactive; pass `SnackBarOptions{std::nullopt}` for indefinite display.

## Dialog and BottomSheet

`Dialog` and `BottomSheet` are modal root services whose View factories capture the caller's `Environment`. The service owns modality, focus trapping, scrim interaction, animation, and focus restoration, while application code owns controlled state and action results.

Use `UseDialog().Show(...)` for a command. To drive a dialog from state, attach a `Dialog` modifier and update the same state on both explicit and system dismissal:

```cpp
auto visible = UseState(false);
return Button("Details").OnClick([visible] { visible = true; }).With(Dialog{
    .visible = visible,
    .content = [visible] {
      return Button("Close").OnClick([visible] { visible = false; });
    },
    .dismiss_on_outside_press = true,
    .dismiss_on_cancel = true,
    .on_dismiss_request = [visible] { visible = false; },
});
```

`BottomSheetStyle::settle_motion` controls how a sheet returns to rest when a drag ends without dismissal. Leaving it unset reuses `enter`. Huxer Design uses a timed slide for entry and a spring for the return.

## Popup and Menu

Huxer Design draws a separator only between groups marked with `MenuSection{}`. Set `MenuStyle::separator_mode` to `MenuSeparatorMode::BetweenItems` for a line between every pair of items or `MenuSeparatorMode::None` to hide separators.

In-window menus align labels across sections and reserve a leading icon column only when an item has an icon. Check marks appear to the right of shortcuts, before any submenu arrow. Use `Checked(false)` for an unchecked item to keep the same spacing when its state changes.

`Popup` provides anchored non-modal layers with typed placement, dismissal policy, and optional `PopupStyle::motion` enter/exit transitions; `Menu` builds on it with items, sections, keyboard navigation, semantic roles, and submenus. Bind a `ViewHandle` with `.With(target)` and call `popup.Show(target, ...)` / `menu.Show(target, ...)` to track the View's bounds, `popup.ShowAtAnchor(target, rect, ...)` to track a node-local rectangle (updateable in place with `PopupHandle::UpdateAnchor`), or `ShowAt` for fixed window coordinates such as context menus. Menus bound their height to `MenuOptions::max_height`, `MenuStyle::maximum_height`, and the available viewport safe area, scrolling vertically when items overflow. Open popups follow a handle across reconciliation and close if it unmounts. `PopupHandle::Update` swaps the content factory and captured `Environment` while preserving layer ID, anchor, policy, and active transition progress; `PopupOptions::retain_anchor_focus` lets non-focusable popup content accept pointer clicks without ending an anchor editor's focus session. Menu icons accept `ImageVariant` and follow menu content tint unless their source provides its own colors.

## Menu bar

Declare one `MenuBar(menus)` per window composition using top-level `MenuItem` submenus and `MenuSection` groupings (share definitions across windows via ordinary C++ functions):

```cpp
return Column {
  WindowTitleBar {
    MenuBar({
        MenuItem("File", {MenuItem("Save", SaveDocument).Shortcut(Key::S, KeyModifiers::Primary())}),
        MenuItem("Edit", {MenuItem(TextEditingAction::Copy), MenuItem(TextEditingAction::Paste)}),
        MenuItem("Help", {MenuItem("Documentation", OpenDocumentation)}).Role(MenuRole::Help),
    }),
    Text("Editor"),
  },
  EditorContent(),
};
```

In macOS top-level windows, `MenuBar` publishes to the system menu bar and returns an empty `View`—apply `Theme` and layout modifiers to a containing View such as `WindowTitleBar` instead of wrapping `MenuBar` directly (which fails `Theme`'s non-empty child check). `AppOptions::menu_bar` is macOS-only: a `MenuRole::Application` submenu stays visible alongside active window menus, other app menus appear when no window menu is active (including with all windows closed), and `MenuRole::Window`/`Help` map to AppKit's standard menus. In-window menu headings are transparent until hovered or opened and show the theme's focus ring during keyboard navigation. On Windows, Linux, and embedded/offscreen hosts, place `MenuBar` below the system title bar or inside `WindowTitleBar`.

`Shortcut()` binds an exact active key combination (duplicates with active menu items or `OnShortcut()` are an error; macOS system menus require an AppKit key equivalent). In-window menus render shortcut labels in `body_small` using `MenuStyle::shortcut_foreground` (a muted `on_surface_variant`) and `MenuStyle::shortcut_spacing`. Focused controls still handle keys first, unmodified `F10` toggles in-window menu bars after app shortcuts, and `TextEditingAction` items act on the editor or selection active when opened. See [the Window Chrome example](../../examples/window_chrome/main.cpp) for command icons, `MenuSection{}`, `MenuSeparatorMode::BetweenSections`, and macOS app-menu window creation.

## Layer ordering

Root services enforce a fixed stack order: application content, non-modal presentation, modal presentation, selection UI, and debug UI. Layers keep the `Environment` captured at presentation time and share the existing Runtime; always use the public services instead of mutating layers directly. See [Architecture Design](../design/architecture.md) and [Animation and Scene Transitions](../design/animation.md).
