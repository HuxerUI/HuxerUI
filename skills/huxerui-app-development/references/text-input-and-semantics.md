# Text, Input, and Semantics

## Text and selection

- `Font::System`, `Font::Monospace`, and `Font::Named` select platform families (`Named` does not load bundled files). Set app typography via `ThemeSpec::typography`, paragraph overrides via `Text::Style(TextStyle)` and `Text::LineHeight(LineHeight)` (`LineHeight::Normal()`, `Multiple(factor)` relative to base `Font::Size()`, `AtLeast(height)` with half-leading), and inline overrides via `TextSpanStyle` (`font`, `font_family`, `font_size`, `font_weight`, `font_slant`, `foreground`, `background` as `TextSpanBackground` with optional `border_color`, `border_width`, `corner_radius`, and visual `outset`, plus `decoration`).
- Build `AttributedText` from `TextSpan` fragments, validated style/link ranges (`FromRanges`, `WithStyles`, `TextStyleRange`, `TextLinkRange`), or inline placeholders (`WithInlineObjects`, `TextInlineObject` with optional `plain_text` used by `AttributedText::CopyText` and `SelectionArea` copy; queried via `TextLayout::InlineObjectRect` or `ViewNode::TextGeometry()` on a mounted `Text` View during `NodeExtension::PrepareGeometry`) over UTF-8 text. Ranges use paragraph-local **UTF-16 offsets** and must not split surrogate pairs. Alignment, wrapping, line height, direction, and shaping locale are paragraph-wide. Handle `TextEvents::LinkActivated` for navigation (links do not auto-open).
- `SelectionArea` enables selection and Copy across static `Text`. Because `SelectionArea` inherits `View` directly, call `.Source(snapshot)` **before** `.With(...)`. For virtualized documents, subclass `TextSelectionSource` (`Count()`, `IdAt(index)` → `TextBlockId`, `IndexOf(id)` → `std::optional<std::size_t>`, `BlockAt(index)` → `TextSelectionBlock{.text, .separator}`), pass an immutable snapshot via `.Source(snapshot)`, and tag each complete paragraph with `Text::SelectionBlock(id)` (separate from `.Key(id)`). Unbound decorative `Text` is excluded. Keep lookups pure/O(1) without I/O or mounted-node access, share unchanged blocks across snapshots, and batch streaming `State` updates on the app thread. Removing a selected endpoint clears selection; appending does not extend it.

### Custom fonts and sizing

- Single face: `Font::FromResource(RawResource)`, `FromFile(File)`, `FromBytes(Bytes)`. Multi-weight/slant family: `FontFamily::FromResources`, `FromFiles`, `FromBytes` + `Font::FromFamily(family, size)` (or assign `TypographyScheme::family`). Input is static single-face TTF/OTF under `resources/raw`.
- Resource loading requires the app thread and `Runtime`; file/byte factories work on workers. Retain the immutable `FontFamily` instead of reloading during composition. Web refreshes metrics asynchronously after font decode.
- `Font::Size()` is the logical baseline (Linux scales by GTK text DPI `size * DPI / 96`; never multiply by `ResourceConfiguration::display_scale`). Use `UseTextMeasurer()` for custom geometry and leave room for scaled text.

### Custom text layout

Call `UseTextMeasurer().CreateTextLayout(text, style, width, options)` (or construct a standalone `TextMeasurer::Create()` outside composition; pass shaping locale; keep immutable layout on its UI thread, recreate on input change). `TextMeasurer` also provides `Metrics()`, `MeasureRun()`, and `MeasureText()`. Draw with `PaintContext::DrawText(origin, layout)` and match that origin with `HitTest()`, `CaretRect()`, `RangeRects()`, `Lines()`, `PreviousCaretOffset()`, and `NextCaretOffset()` (paragraph-relative logical coords, UTF-16 offsets).

## Controlled editing

Store the complete `TextEditingValue` (text + `TextSelection` + optional composition)—never only `std::string`. Let HuxerUI translate UTF-8, UTF-16, scalar, and grapheme boundaries:

```cpp
auto value = UseState(TextEditingValue::FromText(""));

return TextField(value)
    .Label("Email")
    .InputConfiguration({.type = TextInputType::Email, .action = TextInputAction::Next})
    .OnChanged([value](TextEditingValue next) {
      value = std::move(next);
    });
```

- Configure `TextFieldLineLimits`, `MaxLength`, `Secure()` (never log/echo secure values), `TextInputConfiguration` (`TextInputType`, capitalization, action, multiline, secure, autocorrect, read-only, `keyboard_policy` `SoftwareKeyboardPolicy::{Automatic, Manual}`), `.Shaping(TextShapingOptions)` ([locale and shaping](resources-files-network.md#locale-and-text-shaping)), and `.OnSubmitted` for semantic completion.
- Validation: `ValidationResult`, `Required`, `EmailAddress`, `Validate(value, rules...)` (stops at first invalid). Reports domain state; never filters edits.
- `TrailingIcon(icon)` is decorative; `TrailingIcon(icon, semantic_label)` + `.OnTrailingIconClick(...)` adds an independent action (keep label synced with state).

## Semantics

Built-in controls supply default semantics; attach `.With(Semantics{...})` only to add missing meaning (always label icon-only actions and match disabled/checked/selected/expanded/value/range/text state). Provide collection/item metadata for custom virtual layouts.

In `NodeExtension::BuildSemantics` (call `InvalidateSemantics()` on state changes):

- `SemanticBuilder::AddChild(local_id, local_bounds, semantics, enabled, parent_local_id)`: virtual parts of a self-drawn control (stable nonzero unique IDs, owner-local DIPs, `0` = owner parent, parent declared before child). Add actions via `AddAction` / `AddCustomAction`.
- `SetActiveChild(local_id)` marks the focused virtual part (`0` clears). `AdoptChild(local_id, child_index)` attaches an already mounted interactive direct child beneath a virtual item (do not add hidden Views for accessibility).
- Effective availability combines owner `Enabled` and virtual ancestors; semantic state does not disable input handlers.
- Accessibility trees map to native systems on Windows, macOS, Android, and iOS; Linux and Web HuxerUI content have no mapping (Web DOM `PlatformView` keeps browser accessibility).
