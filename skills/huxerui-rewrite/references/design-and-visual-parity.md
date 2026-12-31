# Reproduce and verify a design

## Establish a reference

Use Figma dimensions and component variants when available. For screenshots, identify the viewport, capture scale, and whether the image includes system bars or window chrome. Convert physical pixels to logical units using the known scale. If the scale is unknown, derive it from a known dimension and label the estimate.

Use repeated shapes and gaps to infer spacing, radii, and color roles. Preserve measured exceptions. A single screenshot establishes one appearance at one size. Use other supplied frames, recordings, or project requirements to determine responsive behavior, dark mode, and interaction states.

## Reconstruct the layout

- Identify fixed chrome, scrolling content, pinned controls, and overlays. A screenshot of a scrolled page may hide the original header or show a sticky replacement.
- Match the font family and weight before adjusting line height or container padding. `LineHeight::Multiple(factor)` uses the base font size and `LineHeight::AtLeast(height)` uses logical units. Both specify minimums. Taller spans or inline objects can expand a line.
- Check whether a border occupies layout space in the design. HuxerUI paints `Border` above the content without insetting it. Account for any reserved space separately. `TextSpanBackground::outset` also changes paint bounds only.
- Reuse source icons and fonts where available. For packaged artwork and localized content, follow [resource conventions](../../huxerui-app-development/references/resources-files-network.md).

## Verify the requested result

For structural checks, link the CMake target `HuxerUI::testing` and use `huxerui::testing::UiTest` from `<huxerui/testing/ui_test.h>`. After `ui.SetWindowMetrics(...)`, call `ui.Pump()` before inspecting bounds or calling `ui.CaptureSnapshot()`. Check the mounted hierarchy, clipping, selection, and interaction results at the relevant sizes.

A windowless snapshot records structure and drawing intent. Its reference text metrics cannot establish native font fidelity. For pixel comparisons, capture the running app or use `WindowHandle::RenderViewBitmap` on a mounted target with a supported renderer. For offscreen output, set `viewport` to the source's exact logical size (`physical_pixels / source_scale`—for example, `Size{1920.0F, 1009.0F}` for a `1920×1009` 1x desktop screenshot rather than a smaller viewport that magnifies controls relative to the window), create `auto session = UseApplication().CreateOffscreenSession(content, viewport, ResourceConfiguration{.display_scale = 2.0F});`, and check the result of `session.RenderBitmap(2.0F)` before saving the bitmap with `co_await bitmap.SaveAsync(file, ImageEncodeOptions{.format = ImageFormat::Png})`. Audit key landmark `Bounds()` or pixel proportions (shell chrome, card widths, control heights, and font sizes) against the reference, not just overall layout structure.

For a static reference, set `spec.motion.reduced_motion = true` before building `HuxerTheme` or `MaterialTheme` so popups and dialogs appear at full opacity on the first frame. If comparing an animation, keep motion enabled and capture the same phase. In Debug builds set `AppOptions{.show_debug_overlay = false}`. Paint an explicit root `Background` for opaque output. Match scale, locale, theme and content. Use a live window to check platform views, system chrome and keyboard behavior.

For interactive ports, replay representative actions such as changing focus, editing composed text, opening a popup, or reordering a list. Report which states were actually compared and where the source left behavior unspecified.
