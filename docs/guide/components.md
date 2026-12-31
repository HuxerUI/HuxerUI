# Components and Input

Components are controlled declarations that emit typed events: application state owns the current values, while mounted behavior keeps transient interaction state such as hover, press, caret, and IME composition.

## Text, images, and drawing

`Text` accepts string literals, `StringResource`, formatted values, `AttributedText`, and `State<T>`. Use `TextRole` for theme typography or pass a `TextStyle`, `LineHeight(LineHeight::Multiple(1.5F))` (or `LineHeight::AtLeast(height)`) for half-leading paragraph spacing, `Align(TextAlign::...)` for horizontal alignment, and `VerticalAlign(TextVerticalAlign::...)` to place the paragraph inside extra frame height without changing intrinsic measurement. `Text`, built-in labels, and `TextField` inherit `Locale` for shaping; call `Shaping(TextShapingOptions{...})` to override direction or shaping locale locally without affecting resource lookup:

```cpp
return Text("مرحبا")
    .Shaping({.direction = TextDirection::RightToLeft, .locale = "ar"});
```

Canvas `DrawText`, `DrawTextRun`, and `DrawTextRuns` inherit the Canvas node's `Locale` only for entries with an empty shaping locale. Positioned text runs reject Unicode mandatory line breaks, and Windows applies the same check to `MeasureRun()`. `TextMeasurer` does not read `Environment`, so pass a locale directly when custom measurement needs one. On Windows, paragraphs and positioned runs use color glyphs when the font provides them and all foreground colors in that paragraph or run are opaque.

### Line limits and overflow

`Text::LineLimit(maximum)` caps displayed lines: `1` disables wrapping, and larger values cap wrapped paragraphs within the width provided by the parent layout or width modifier. Visible lines determine natural height:

```cpp
return Text(file_name)
    .LineLimit(1)
    .Overflow(TextOverflow::MiddleEllipsis)
    .With(Frame{.width = 160.0F});
```

`TextOverflow::Clip` is the default, `Ellipsis` truncates the end of the last visible line, and `StartEllipsis`/`MiddleEllipsis` require `LineLimit(1)` on the first source line. Ellipses are drawn when they fit and cut at extended grapheme boundaries while keeping the original paragraph direction, full accessible label, and original UTF-16 ranges for selection and visible links; Tab traversal skips fully omitted links.

### Attributed paragraphs and links

Use `AttributedText` (an immutable shared value, not a tree of span Views) for mixed character styles inside one `Text`:

```cpp
const AttributedText paragraph{
  TextSpan("Read "),
  TextSpan("the guide").Style({.font_weight = FontWeight::Bold})
                       .Link(Uri("https://example.com/guide")),
  TextSpan(" before continuing."),
};
return Text(paragraph).On<TextEvents::LinkActivated>([](const TextLinkActivation& link) {
  OpenApplicationRoute(link.target);
});
```

`TextSpanStyle` optionally overrides `font`, `font_family` (preserving effective size, weight, and slant), `font_size`, `font_weight`, `font_slant`, `foreground`, `background` (`TextSpanBackground`, initialized as `TextSpanBackground{color}` or configured with `border_color`, `border_width`, `corner_radius`, and visual `outset`), and `decoration` (`TextDecoration::None` clears inherited decoration); alignment, wrapping, line height, direction, and shaping locale stay paragraph-wide. Inline capsule backgrounds hug the span's typographic ascent and descent around each line's baseline and merge across adjacent spans sharing the same `TextSpanBackground` without changing glyph advances. For pre-assembled text, `AttributedText::FromRanges(body, styles, links)` accepts ordered, non-overlapping UTF-16 ranges (invalid UTF-8, out-of-bounds ranges, and split surrogate pairs throw `std::invalid_argument`), and `WithStyles(styles)` swaps visual ranges while sharing the body and links. Localize complete sentences before assembling attributed text instead of translating isolated fragments.

Links inherit Theme primary color and underline unless overridden, and activate through pointer click, Tab/Shift-Tab + Enter, or platform accessibility actions via `TextEvents::LinkActivated` (HuxerUI never opens URIs automatically). Dragging, long press, scrolling, cancellation, and disabled input suppress activation, and focus indication uses the Theme focus ring.

### Custom fonts

`FontFamily` is a reusable immutable family, and `Font` adds logical `Size()` (independent of device pixels; Linux scales every family with GTK text DPI, see [Linux](platforms.md#linux)), weight, and slant alongside the system, monospace, and installed-name factories. Load application fonts from raw resources, files, or owned bytes:

```cpp
auto family = FontFamily::FromResources({app::raw::brand_regular_ttf, app::raw::brand_bold_ttf});
auto title = Font::FromFamily(family, 24.0F).WithWeight(FontWeight::Bold);
auto body = title.WithSize(16.0F).WithWeight(FontWeight::Regular);
auto replacement = body.WithFamily(FontFamily::Monospace());

auto disk_family = FontFamily::FromFiles({File("/absolute/path/Regular.ttf"), File("/absolute/path/Bold.ttf")});
auto memory_family = FontFamily::FromBytes({std::move(regular_bytes), std::move(bold_bytes)});

auto single_resource = Font::FromResource(app::raw::brand_regular_ttf, 16.0F);
auto single_file = Font::FromFile(File("/absolute/path/Regular.ttf"), 16.0F);
auto single_bytes = Font::FromBytes(std::move(font_bytes), 16.0F);
return Text("Custom font").Style(TextStyle{title, Color::Black()});
```

Use `FontFamily` when bundling multiple faces or sharing a font through [theme typography](themes-and-presentation.md). Custom families accept static single-face TTF/OTF files of the same typographic family and width with distinct weight/slant pairs, matching slant then nearest weight per CSS Fonts rules without synthesizing missing bold/italic faces; missing glyphs use native fallback, while collections, variable fonts, WOFF, and custom fallback chains are unsupported.

`FromResources` uses the current Runtime's `Resources` service on the application thread (no window or composition required), while file and byte factories work off-thread and copy inputs into owned snapshots. Because `FromFiles` reads synchronously, use `File::ReadBytesAsync()` with `FontFamily::FromBytes()` when blocking is unacceptable. Invalid data throws `std::invalid_argument`, file read errors throw `std::runtime_error`, missing resources or unavailable context throw `std::logic_error`, and native decode rejection logs a diagnostic and falls back to a system font. On Web, fallback renders while bytes decode, then measurement, wrapping, paint, selection, and `TextField` geometry update automatically; on Web and Linux, `UseTextMeasurer()` subscribes composition to font readiness and DPI changes, while previously returned measurements stay snapshots.

### Custom text layout

Call `UseTextMeasurer().CreateTextLayout(text, style, width, options)` on the UI thread when custom drawing and hit testing need shared paragraph geometry, recreating it during composition or `NodeExtension::PrepareGeometry()` when inputs change (pass the effective shaping locale directly when needed). `Lines()`, `HitTest()`, `CaretRect()`, `RangeRects()`, `LineIndex()`, `PreviousCaretOffset()`, and `NextCaretOffset()` operate in origin-relative coordinates and UTF-16 offsets; pass the same origin to `PaintContext::DrawText(origin, layout)`.

To reserve space for an inline formula or graphic, insert `U+FFFC` and annotate its UTF-16 offset with `AttributedText::WithInlineObjects()` (`width`, `ascent`, `descent`, and optional `plain_text` used by `AttributedText::CopyText()` and `SelectionArea` copy, omitting raw `U+FFFC` when empty). The placeholder participates in line breaking and baseline alignment, `DrawText` leaves it blank, and `layout.InlineObjectRect(offset)` (or `node.TextGeometry()->InlineObjectRect(offset)` inside a `NodeExtension::PrepareGeometry()` attached directly to a `Text` View) gives its drawing and hit-test box:

```cpp
const auto paragraph = AttributedText("中文👩‍💻\uFFFC继续")
    .WithInlineObjects({{.offset = 7, .width = 36.0F, .ascent = 24.0F, .descent = 12.0F, .plain_text = "1/2"}});
const auto layout = measurer.CreateTextLayout(paragraph, style, width);
```

Here the emoji spans UTF-16 offsets 2–7 and the inline object spans 7–8; recreate the layout when object dimensions change. See the [custom editor example](../../examples/custom_editor/main.cpp) for a multi-paragraph rich editor with toolbar styling, cross-paragraph undo/redo, and a single `TextInputClient` session.

### Selection and virtualized text

Wrap static content in `SelectionArea` to enable Copy, Select All, mouse drag, double-click, Shift-click, touch long press, and handles across descendant `Text` nodes without starting an IME session (nested areas are independent; copied paragraphs join with newlines). On touch devices, tapping outside selection controls clears selection without consuming button or link taps; scrolling hides controls temporarily and restores an open menu when selected text returns to view (unless dismissed via Copy or Back), while removing a selected endpoint block ends both selection and its menu.

Virtualized documents supply a shared immutable `TextSelectionSource` (`Count()`, `IdAt(index)`, `IndexOf(id)`, `BlockAt(index)` returning attributed text and inter-block copy separator) derived from the same snapshot as the visible rows:

```cpp
return SelectionArea(
    VirtualList(snapshot->Count(), [snapshot](std::size_t index) {
      const auto id = snapshot->IdAt(index);
      return Text(snapshot->BlockAt(index).text).SelectionBlock(id).Key(id);
    })
).Source(snapshot);
```

`SelectionBlock(id)` identifies one complete logical paragraph independently of sibling-local `Key`, allowing one mounted `Text` per bound block with matching body (unbound decorative `Text` is skipped in explicit-source mode). Keep source methods pure (no Views, I/O, markup parsing, or mounted-node dependencies). Select All sets endpoints lazily, Copy reads only selected blocks (including unmounted ones) without a trailing separator, and dragging near viewport edges scrolls into newly realized blocks. Publish updated snapshots through `State`: stable IDs survive reorders, style edits keep selection, appended text does not grow selection, and removed endpoints clear it.

For streaming output, keep generation outside virtual rows, share completed blocks, observe the changing tail in its own composable scope, and batch updates instead of queuing per-token callbacks; see the [streaming example](../../examples/streaming_text/main.cpp). Web's Canvas renderer supports styles, wrapping, links, and basic selection, without full parity for mixed bidi, cross-span ligatures, or contextual shaping across runs. See [Text Design](../design/text.md) for layout and shaping contracts.

### Images and custom drawing

`Color::Rgb(r, g, b, alpha)` takes byte channels and normalized alpha. `color.WithAlpha(0.5F)` returns a copy with the same RGB channels and an alpha of 0.5, regardless of its previous alpha. `Color::Rgba32(0xRRGGBBAA)` and `Color::Argb32(0xAARRGGBB)` specify the byte order of a packed color.

```cpp
const Color rgba_accent = Color::Rgba32(0x6750A4FFU);
const Color argb_accent = Color::Argb32(0xFF6750A4U);
```

See [Resources and Images](resources.md#display-and-draw-images) for loading, displaying, and drawing images and live textures.

`Canvas` and `Path` record platform-neutral drawing replayed by every renderer. Use `DrawRect()` for filled rectangles, `DrawBorder()` for rectangle strokes, `StrokeStyle` (width, caps, joins, miter limit, local-unit `dash_pattern` and `dash_offset`) for stroked primitives, `Path::ArcTo()` for connected elliptical arcs, and `Brush` (`Color`, `LinearGradient`, or elliptical radial gradient in Path bounds or shared Brush bounds with optional normalized-space affine `transform`):

```cpp
return Canvas([](PaintContext& paint, Size size) {
  paint.DrawLine({0.0F, size.height * 0.5F}, {size.width, size.height * 0.5F}, Color::Black(),
                 StrokeStyle{.width = 2.0F, .cap = StrokeCap::Round, .dash_pattern = {8.0F, 4.0F}});

  Path sector;
  sector.MoveTo({24.0F, 24.0F})
      .LineTo({44.0F, 24.0F})
      .ArcTo({20.0F, 12.0F}, 0.0F, ArcSize::Large, ArcDirection::Clockwise, {8.0F, 36.0F})
      .Close();

  const LinearGradient highlight{
      .start = {0.0F, 0.0F},
      .end = {1.0F, 1.0F},
      .stops = {{0.0F, Color::Rgb(103, 80, 164)}, {1.0F, Color::Rgb(208, 188, 255)}},
      .transform = {0.0F, 1.0F, -1.0F, 0.0F, 1.0F, 0.0F},
  };
  paint.FillPath(sector, highlight);
  paint.StrokePath(sector, highlight, StrokeStyle{.width = 3.0F, .join = StrokeJoin::Round});
});
```

Use `Path::Contains(point, fill_rule)` for fill-area hit testing matching the painted fill rule (including boundary points and implicit contour closure; stroke width is excluded). Empty dash patterns draw solid lines, odd-length patterns repeat to form an even cycle, each `Path` contour restarts dashing, and `DrawLine`/`DrawArc`/`DrawBorder` use deterministic starting points. See [Rendering Design](../design/rendering.md) for paint command details.

## Buttons and selection controls

- `Button("Save")` and `Button(icon, "Save")` emit `OnClick`. The icon and label form a single action. Use `IconButton(icon, "Save")` to show only the icon and keep the accessible name.
- Buttons default to `ButtonVariant::Filled`. Choose `.Variant(ButtonVariant::Tonal)` for a softer fill, `Outlined` for a border or `Text` for a low-emphasis action. Both built-in themes keep outlined and text buttons unfilled when disabled. See [component styles](themes-and-presentation.md#component-styles) for per-variant overrides.
- `Checkbox`, `RadioButton`, and `Switch` take a controlled `bool` and emit `OnChanged`. For a select-all header, use `Checkbox("Select all", all_selected).Indeterminate(some_selected && !all_selected)`. The dash indicates a mixed selection. Activation always proposes `!all_selected`, and the owner recomputes both inputs.
- `Chip` takes an optional icon and controlled selected state; `SegmentedButton` and `Select` take items and a controlled selected index.
- `ComboBox` takes a controlled `TextEditingValue` and an application-supplied suggestion range.
- `DatePicker` takes a controlled `std::chrono::year_month_day`; `TimePicker` takes controlled minutes since midnight.
- `Slider` takes a controlled value with optional `Range` and `Step`; `RangeSlider` takes controlled `start` and `end` floats with optional `Range`, `Step`, `MinSeparation`, `StartLabel`/`EndLabel`, and the same `OnStarted`/`OnChanged`/`OnCommitted`/`OnCanceled` lifecycle while reusing `SliderStyle`; `ProgressCircle` and `ProgressBar` support determinate and indeterminate states.
- `SpinBox` takes a controlled `double` with optional `Range`/`Minimum`/`Maximum`, `Step`, `PageStep`, `Decimals`, `Prefix`/`Suffix`, `ButtonPlacement` (`Compact`, `Split`, `Hidden`), `Wrap`, and `WheelStep`; it emits `OnChanged` and `OnCommitted` while keeping in-progress text drafts mounted until Enter, blur, or step actions commit (Escape reverts).
- `Breadcrumb` renders a controlled hierarchical trail of `BreadcrumbItem` values (supporting icons, icon-only items with semantic labels, and per-item `Enabled`), automatically collapses intermediate ancestors into an anchored `UseMenu()` overflow trigger when bounded width or `MaxVisibleItems` is exceeded, keeps the trailing current item non-interactive, and emits `OnSelected(std::size_t)` with original zero-based indices.

```cpp
[[huxerui::composable]]
View Controls() {
  auto enabled = UseState(false);
  auto volume = UseState(0.5F);

  return Column {
    Switch("Enabled", enabled).OnChanged([enabled](bool value) {
      enabled = value;
    }),
    Slider(volume)
        .Range(0.0F, 1.0F)
        .Step(0.05F)
        .OnChanged([volume](float value) {
          volume = value;
        }),
  }.With(Spacing(12.0F));
}
```

Apply `Enabled{false}` where supported to keep a control visible while suppressing activation and value-change events.

### Slider adjustment events

`OnStarted(float)` reports the clamped controlled value before an adjustment, `OnChanged(float)` proposes clamped step-snapped values during dragging, and `OnCommitted(float)` reports the final proposal on release (a click at the current value emits Started and Committed without Changed). Ordinary controlled writebacks or theme recompositions do not restart or override an active pointer drag, and no other pointer, keyboard, or accessibility adjustment can interrupt an active drag.

Each effective keyboard `KeyDown` (including repeats) or accessibility adjustment emits Started, Changed, and Committed atomically; `KeyUp` and boundary no-ops emit nothing. `OnCanceled()` ends an active pointer drag on pointer cancel, capture loss, Escape, disabling, or range/step change without emitting Committed or rollback Changed—capture preview origin in `OnStarted`, preview in `OnChanged`, commit in `OnCommitted`, discard in `OnCanceled`, and clean up preview state if the owner unmounts the slider.

## TreeView

`TreeView<Node>(roots, factory, item_info)` takes a vector snapshot of application values or handles (no model base class or global ID map) and an item-info callback providing accessible label, enabled state, expansion, and optional selection:

```cpp
return TreeView<Node>(roots, [](const Node& node) {
  return FileRow(node).Key(node->key);
}, [selected](const Node& node) {
  const Node& current = selected;
  return TreeItemInfo{
      .label = node->name,
      .expandable = node->is_directory,
      .expanded = node->expanded,
      .selected = current == node,
  };
}).Children([](const Node& node) -> std::vector<Node> {
  return node->children;
}).OnExpandedChanged([tasks](const Node& node, bool expanded) {
  node->expanded = expanded;
  if (expanded) {
    EnsureChildrenLoaded(tasks, node);
  }
}).OnSelectionChanged([selected](const Node& node, bool value) {
  if (value) {
    selected = node;
  } else if (const Node& current = selected; current == node) {
    selected = Node{};
  }
}).OnActivated([](const Node& node) {
  OpenFile(node);
}).Label("Project files")
    .ItemExtent(32.0F)
    .CacheExtent(128.0F)
    .Controller(scroll)
    .With(Frame{.height = 320.0F});
```

See the [folder browser in Files](../../examples/files/main.cpp) for a complete implementation with handle-based nodes and async child loading. `expanded` and `selected` are controlled (programmatic updates emit no events); omitting `selected` makes a row nonselectable, while a `bool` enables single selection (selecting a new row emits one event without a separate clear event, and collapsing preserves descendant data and selection).

`expandable` may be `true` while `Children` is empty (e.g., during async loading); `Children` runs synchronously only for expanded items. Start loading from `OnExpandedChanged` or app lifecycle (including for initially expanded items), keep async tasks above virtual rows since row eviction cancels row `TaskScope`s, and copy owning `Node` handles because event references are borrowed. Place `.Key(...)` on the factory's root View (unique among siblings), make complex row bodies `[[huxerui::composable]]` so they execute only when realized, and note that scrolling never reruns `factory` or `Children`.

`TreeView` requires a bounded vertical viewport and fixed-height rows configured by `ItemExtent` or `TreeViewStyle` (per-tree via `Style(...)` or inherited via `ThemeDefinition::Set(TreeViewStyle)`), with optional `ItemSpacing(...)` and `ItemInset(...)` (or `TreeViewStyle::{item_spacing,item_inset}`) for inter-row gaps and horizontal highlight margins. `DisclosureIcon(...)` replaces the right-facing indicator and rotates 90° clockwise when expanded (vector icons follow foreground color; raster icons keep their own colors), `Disclosure(...)` supplies a lazy custom `View(bool expanded)` or `View(const Node&, bool expanded)` for realized expandable rows while keeping leaf alignment and disclosure click handling, `ShowDisclosure(false)` (or `TreeViewStyle::show_disclosure = false`) removes the leading disclosure column across the tree, `ShowIndentGuides()` (or `TreeViewStyle::show_indent_guides = true`) draws continuous vertical hierarchy guide lines, and `ShowFocusIndicator(false)` (or `TreeViewStyle::show_focus_indicator = false`) hides the leading vertical focus bar on the active row while preserving row background highlights. Row clicks select, disclosure clicks toggle expansion, mouse/pen double-click toggles branches and activates leaves by default (`ExpandOnSingleClick()` switches mouse/pen branch clicks to toggle expansion on single click while keeping leaf double-click activation), touch tap selects and toggles branches, Enter activates, and Up/Down/Home/End/Left/Right/Space navigate without intercepting nested controls.

## Keyboard events

`KeyEvent::key` identifies a portable physical/logical key independently of keyboard layout (distinguishing keypad keys, left/right modifiers, punctuation, international keys, and function keys). Use `text` only when the layout-resolved UTF-8 character matters (it may be empty, is always empty on release, and never replaces `TextField` input).

Bind `ViewEvents::KeyDown` and `ViewEvents::KeyUp` for focused-View handling after built-in control behavior, returning `true` to suppress defaults (focus traversal, activation, context menus, host defaults) or `false` to allow them. Bind `ViewEvents::KeyIntercept` for shortcuts or parent policies that run from the active focus-scope root down to the focused View before built-in handlers, stopping at the first `true` without bubbling back:

```cpp
return page.On<ViewEvents::KeyIntercept>([](const KeyEvent& event) {
  if (event.type == KeyEventType::Down && event.modifiers.control && event.key == Key::S) {
    Save();
    return true;
  }
  return false;
});
```

Prefer `OnClick` for ordinary control activation instead of duplicating built-in control key handling.

### Pointer focus

Apply `PreventFocusChange{}` to an action or a toolbar to keep the current editor focused while using its controls. The buttons still receive clicks, and the editor keeps its selection, composition, and input session. Opt a nested search field back into normal pointer focus handling with `PreventFocusChange(false)`.

```cpp
return Row {
  Button("Undo").OnClick(undo),
  Button("Redo").OnClick(redo),
  TextField(query).OnChanged(update_query).With(PreventFocusChange(false)),
}.With(PreventFocusChange{});
```

The closest explicit declaration on the pointer hit route wins. The modifier does not make empty space interactive or change Tab traversal and explicit focus requests. Use `Focusable(false)` to exclude a control from focus traversal and requests. That setting alone still allows a press to clear the current focus.

### Programmatic focus

Create a `ViewHandle` with `UseViewHandle()` during composition and attach it with `.With(target)` to a focusable control or a View with `Focusable{}`. Call `RequestFocus(bool show_indication = false)` on the application thread from an event handler or resumed `Task`; it synchronously returns `true` when the mounted target accepts (or already holds) logical focus, emitting `ViewEvents::FocusChanged` on actual changes. Active editors keep their current focus visibility while typing, whereas Tab/Shift-Tab shows focus indication:

```cpp
[[huxerui::composable]]
View SearchForm(State<TextEditingValue> query) {
  auto search = UseViewHandle();
  auto window = UseWindow();
  return Column {
    TextField(query)
        .Label("Search")
        .InputConfiguration({.keyboard_policy = SoftwareKeyboardPolicy::Manual})
        .With(search),
    Button("Edit search").OnClick([search, window] {
      if (search.RequestFocus()) window.ShowKeyboard();
    }),
  };
}
```

A `ViewHandle` belongs to its original window and binds at most one mounted View at a time (preserved across compatible recomposition and keyed moves, detached on unmount). `RequestFocus()` returns `false` when the target is unmounted, unrealized in a virtual list, disabled, non-focusable, outside the active modal scope, inside a focus-change callback, or in a retired window; calling it during composition, from another thread, across windows, or double-binding the handle throws `std::logic_error`. Logical focus does not activate an OS window or move accessibility focus.

Set `DialogOptions::initial_focus` to choose a Dialog's first focus target (tried once on mount before falling back to the first eligible control, without reapplying on updates or nested Dialog dismissal):

```cpp
[[huxerui::composable]]
View EditName(State<TextEditingValue> name) {
  auto field = UseViewHandle();
  auto dialogs = UseDialog();
  return Button("Edit name").OnClick([dialogs, field, name] {
    dialogs.Show([field, name] {
      return TextField(name).Label("Name").With(field);
    }, {.initial_focus = field});
  });
}
```

## Select

`Select` is a controlled picker for a finite, non-empty item range, taking a selected index and emitting `OnChanged(std::size_t)`:

```cpp
[[huxerui::composable]]
View DensityPicker() {
  auto selected = UseState<std::size_t>(1);
  const std::vector<std::string> options{"Compact", "Comfortable", "Spacious"};

  return Select(options, selected, [](const std::string& option) {
    return Text(option).Key(option);
  }).Label("Density")
    .OnChanged([selected](std::size_t index) {
      selected = index;
    });
}
```

The factory builds both the trigger and popup rows: its root View must have a non-empty semantic label (`Text` provides one; composite roots need `Semantics{.label = ...}`), cannot nest interactive controls, and accepts `Enabled{false}` for disabled items and `.Key(...)` for dynamic lists. `Label(...)` sets the control's accessible name, `Validation` shows domain state, and empty ranges or out-of-range indices throw `std::invalid_argument`. Up/Down, Home/End, and Enter/Space navigate enabled items; Escape, Back, outside press, disabling, or re-selecting the active item closes the popup without emitting `OnChanged`. `OnExpandedChanged(bool)` reports opening (`true`) and closing start (`false`, emitted before `OnChanged` on a new selection). See [Selection and Pickers Design](../design/selection-and-pickers.md#select).

## ComboBox

`ComboBox` pairs `TextField`'s controlled `TextEditingValue` with an anchored popup driven by an application-owned suggestion range (filtering, debouncing, and remote loading stay in application code):

```cpp
struct CitySuggestion {
  std::string name;
  std::string region;
};

[[huxerui::composable]]
View CityPicker(const std::vector<CitySuggestion>& suggestions) {
  auto query = UseState(TextEditingValue::FromText(""));

  return ComboBox(
             query, suggestions, [](const CitySuggestion& city) { return city.name; },
             [](const CitySuggestion& city) {
               return Column {
                 Text(city.name),
                 Text(city.region, TextRole::Label),
               }.Key(city.name);
             }
         )
      .Label("City")
      .Placeholder("Search cities")
      .OnChanged([query](const TextEditingValue& value) mutable {
        query = value;
      })
      .OnSelected([query](std::size_t, const TextEditingValue& value) mutable {
        query = value;
      });
}
```

Use the string-range constructor for plain text suggestions or the projected constructor above for custom rows (both copy the supplied range, so temporary vectors are safe; apply `.Key(...)` for dynamic lists and `Enabled{false}` to skip disabled items; rows and `EmptyContent(...)` cannot contain nested focusable or pointer targets). `OnChanged` reports direct/IME edits, `OnSelected` reports an accepted suggestion without also emitting `OnChanged`, `OnSubmitted` fires on Enter/action without an active suggestion, and `OnExpandedChanged(bool)` observes popup open/close (collapse fires before selection or submission).

Focus and IME stay on the field while the popup is open: Up/Down navigate enabled items (paused during active IME composition), Enter accepts, Escape closes, Alt+Up/Down toggle the popup, and Shift/Ctrl/Meta-modified keys stay text editing. Empty ranges keep the popup closed unless `EmptyContent(...)` is supplied; explicit dismissal suppresses reopening for the current query until the user taps the field/dropdown icon, edits, or refocuses (late-arriving suggestions still appear). `TextFieldStyle` styles the editor, `ComboBoxStyle` styles the popup, and `TrailingIcon(...)` replaces the decorative dropdown icon. See [Selection and Pickers Design](../design/selection-and-pickers.md#combobox).

## DatePicker and TimePicker

`DatePicker` and `TimePicker` are inline controlled editors using `std::chrono::year_month_day` and `std::chrono::minutes` (minutes since midnight in `[0, 1440)`):

```cpp
[[huxerui::composable]]
View ScheduleFields() {
  using namespace std::chrono;
  auto date = UseState(year_month_day{year{2026}, September, day{4}});
  auto time = UseState(minutes{13 * 60 + 30});

  return Row {
    DatePicker(date)
        .Range(
            year_month_day{year{2026}, January, day{1}},
            year_month_day{year{2026}, December, day{31}}
        )
        .DisabledDates([](year_month_day value) {
          const weekday day_of_week{sys_days{value}};
          return day_of_week == Saturday || day_of_week == Sunday;
        })
        .Label("Travel date")
        .OnChanged([date](year_month_day value) { date = value; }),
    TimePicker(time)
        .Step(minutes{5})
        .DisabledTimes([](minutes value) { return value >= hours{12} && value < hours{13}; })
        .Label("Departure time")
        .OnChanged([time](minutes value) { time = value; }),
  }.With(Spacing(16.0F));
}
```

For `DatePicker`, `Minimum`, `Maximum`, and `Range` set inclusive bounds; the controlled date must be valid and within range, while `DisabledDates` blocks user proposals (use `Validation` for domain feedback). It shows a fixed six-week grid (including selectable adjacent-month cells) and a year grid via its title. For `TimePicker`, `Step` defaults to 1 minute, must divide 60 minutes evenly, and must align with the controlled value; `DisabledTimes` expresses availability windows (including overnight or split shifts) instead of a `Range` method.

Effective `Locale` drives calendar names, first weekday, reading direction, and 12- vs 24-hour dials (single ring for 12h, dual hour rings for 24h, 60-position minute dial). Both support full pointer, touch, keyboard, and accessibility navigation emitting `OnChanged`, without owning time zones, native pickers, or dialog confirm/cancel state. `DatePickerStyle` and `TimePickerStyle` customize surfaces (`VisualFill`, `Border`, `CornerRadii`), with `TimePickerStyle` separating active field (`selected_field_*`), inactive field (`field_background`, `header_style`), AM/PM period (`selected_period_*`, `period_*`), and dial handle (`selected_background`/`selected_foreground`). See [Selection and Pickers Design](../design/selection-and-pickers.md#datepicker-and-timepicker).

## Tabs and indexed pages

`Tabs` is a controlled destination selector that emits `OnChanged(std::size_t)` without owning page content:

```cpp
Tabs({"Overview", "Activity", "Settings"}, selected).OnChanged([selected](std::size_t index) {
  selected = index;
});
```

Pair it with `IndexedPages` when peer tabs must keep mounted state across switches, or `NavigationStack` for push/pop history.

## Application navigation

`NavigationBar` arranges destinations horizontally, while `NavigationPane` arranges them vertically with optional persistent labels (`expanded = true`):

```cpp
const std::vector<NavigationItem> destinations{
    NavigationItem(home_icon, "Home"),
    NavigationItem(search_icon, "Search"),
};

return NavigationPane(destinations, selected, true).OnChanged([selected](std::size_t index) {
  selected = index;
});
```

Both built-in themes show all `NavigationBar` labels by default (`NavigationBarLabelMode::All`). Set `NavigationBarStyle::label_mode` to `NavigationBarLabelMode::SelectedOnly` to show just the selected label or `NavigationBarLabelMode::None` for centered icons only. Supply an icon and a non-blank label for every destination so screen readers can announce it in every mode.

`DrawerLayout` pairs main content with controlled `StartDrawer` and/or `EndDrawer`, switching responsively between persistent and modal presentation from viewport width (passing an empty `StartDrawer(View{})` or `EndDrawer(View{})` omits that panel cleanly). `TopAppBar` displays a title, optional leading content, and actions; wire its button to open a drawer in application code.

## NavigationStack

The factory form retains mounted state for covered pages, while the typed-route form takes a controlled `NavigationPath<Route>` and a resolver function (route values are application data that can also encode Web URL history or activation links). Nested stacks resolve their nearest controller, so capture an outer controller when replacing a higher-level flow.

Attach `PageTransition` to a page root to override Push/Pop/Replace effects (see [Page transitions](themes-and-presentation.md#page-transitions)), and use `SharedElement`/`SharedBounds` (or `UseSharedTransition` locally) to animate matching content across pages (see [Shared elements and local changes](themes-and-presentation.md#shared-elements-and-local-changes) and [Navigation Design](../design/navigation.md)).

## Gestures

Built-in controls and scrolling share the gesture arbitration system. Custom Views can attach click, multi-tap, long-press, drag, and multi-pointer or desktop trackpad transform recognizers:

```cpp
return Canvas(content)
    .With(TransformGesture{})
    .On<TransformEvents::Changed>([=](const TransformEvent& event) {
      offset += event.pan;
      scale *= event.scale;
      rotation += event.rotation;
    });
```

`TransformEvent` reports incremental pan, scale, and clockwise rotation around the centroid from both multi-touch pointers and desktop trackpad pinch/rotation gestures (`device_kind == PointerDeviceKind::Trackpad`, `pointer_count == 0`), with logical coordinates and explicit cancellation; avoid duplicating built-in recognizers with raw pointer state machines or platform gesture hooks.

For raw pointer input, `PointerEvent::changed_button` identifies the added or removed button. `pressed_buttons` and `IsButtonPressed()` report active chords. Only the primary button drives built-in clicks, selection, drag, and scroll. `ViewEvents::Pointer` observes raw Down/Move/Up/Cancel on the deepest target.

Bind `ViewEvents::PointerIntercept` directly to a View such as a `Canvas` to claim a pointer sequence. Return `true` to take ownership or `false` to keep observing while other handlers on the same hit route compete. A child that returns `false` still allows its parent to handle the click. This does not pass the press through to a sibling behind the child.

When a `NodeExtension` tracks multiple touches, return `PointerResult::Observe` on each `Down` you track and remove that `pointer_id` on `Up` or `Cancel`. Returning `Ignored` on `Down` ends observation for that pointer immediately.

Bind `ViewEvents::ContextMenuRequested` for context actions (receiving window-local position for secondary-button clicks or focused center for Context Menu / Shift+F10) without blocking primary clicks or scrolling behind the View.

Use `ViewEvents::Hover` for mouse/pen presence without claiming pointer ownership (`position` is View-local, `window_position` is window-local; delivered directly without bubbling; disabled Views still receive it; touch never emits it; `PlatformView` owns native hover):

```cpp
return content.On<ViewEvents::Hover>([hovered](const HoverEvent& event) {
  switch (event.type) {
  case HoverEventType::Enter:
  case HoverEventType::Move:
    hovered = true;
    break;
  case HoverEventType::Leave:
    hovered = false;
    break;
  }
});
```

Duplicate pointer positions skip redundant `Move` events, while layout or presentation changes still resolve `Enter`/`Leave` under a stationary cursor. For delayed hover affordances, restart a lifecycle-bound `TaskHandle` awaiting `Delay(500ms)` on Enter/Move (updating `State` directly on the UI thread) and cancel it on Leave.

Attach `PointerCursor(PointerCursorKind::...)` to declare a portable cursor without a pointer handler (the deepest declaration wins, `PointerCursorKind::Default` resets inherited cursors, `State` updates it cleanly, `PlatformView` owns native cursors, and touch-only hosts ignore it):

```cpp
return Canvas(painter).With(PointerCursor(PointerCursorKind::Crosshair));
```

Use `DragSource` and exact-type `DropTarget` for in-process value transfers (`DropEvents<T>::Dropped` mutates data; optional preview renders in a non-interactive Layer preserving grab offset; use long-press `DragGesture` inside scrollable containers):

```cpp
return CardView(card)
    .With(DragSource(CardTransfer{card.id}))
    .On<DragSourceEvents::Ended>([](const DragDropResult& result) {
      ReportDropResult(result.dropped);
    });
```

Call `Scope(DragDropScope::Application)` on both `DragSource` and `DropTarget` for primary-button cross-window dragging on Windows, macOS, and Linux (`DragDropResult::released_outside_application` reports confirmed outside releases where supported, such as Windows). To offer copies to the OS, use [DragSource::FromFiles or OfferFiles](files.md#dragging-files-out). For incoming files, use [FileDropTarget](files.md#receiving-dropped-files). See [Gestures Design](../design/gestures.md) and [Drag and Drop Design](../design/drag-and-drop.md).

### Dragging content between applications

Use a [TransferItem](../../include/huxerui/transfer.h) for alternative representations of one selection. A browser link can carry its title, a URL, and HTML. A receiver can use whichever representation it understands. Use [file drops](files.md#receiving-dropped-files) for access to a file or directory.

```cpp
TransferItem link{
    .text = "HuxerUI",
    .uri = Uri("https://github.com/HuxerUI/HuxerUI"),
};
return Row {
  Text("Drag this link").With(DragSource::FromContent(link)),
  Text("Drop text or a link")
      .With(ContentDropTarget::Accepts({.formats = {.text = true, .uri = true}}))
      .On<ContentDropEvents::Dropped>([](const std::vector<TransferItem>& items, const ExternalDropEvent& event) {
        for (const auto& item : items) {
          if (item.uri) InsertLink(*item.uri, event.position);
          else if (item.text) InsertText(*item.text, event.position);
        }
      }),
};
```

`FromContent(item)` also delivers a `TransferItem` to a local `DropTarget::Accepts<TransferItem>()`. Use `DragSource(id).OfferContent(item)` to keep an existing typed payload private. The last `OfferContent` or `OfferFiles` replaces the external offer. An in-app drag follows typed routing only. External transfers are copies. A positive `dropped_externally` confirms host acceptance, even if the destination later fails to read the data.

`ContentDropTarget::Accepts()` requests plain text and HTML. Explicit `TransferFormats` select only the named formats. Use `.image = true` for encoded pixels, `.uri = true` for a link, and `.custom_mime_types = {"application/vnd.example.selection"}` for opaque bytes. Each delivered item has at least one requested representation. Check the optionals before use. A link never triggers a network fetch. Treat external HTML, URLs and custom bytes as untrusted input.

`ContentDropTarget` and `FileDropTarget` share one hit route. The deepest eligible node wins. On one node the last eligible modifier wins. For example, declare the file target last to prefer file references when the source also offers image data. The optional predicate receives provisional `ExternalDropOffer` metadata and must perform no I/O. Use `allows_multiple = false` for one logical item. A batch succeeds as a whole or fails once, with no second attempt on another target.

Use `ContentDropEvents::Entered`, `Moved`, and `Exited` for hover feedback. Physical release ends hover before deferred `Dropped` or `Failed`. Both carry the original `ExternalDropEvent` coordinates. Copy values you need after the callback. Removing the target cancels delivery.

Provide a paste or import action alongside dragging. Windows, macOS, Linux, iOS, Android 24+ and HarmonyOS negotiate the representations the source and destination support. Android needs a plain alternative for HTML and a readable provider grant for binary content. Android 23 keeps typed in-app drags. Web can publish text, HTML, links and browser-permitted UTF-8 custom strings in a native drag. Binary and file drag-out are unavailable on Web. Incoming PNG and JPEG files can supply image data. A page may offer only an image URL or HTML. Some browsers cannot confirm an external copy at drag end.

See the [print studio example](../../examples/gestures/main.cpp) for typed poster moves with an external text offer and a separate content receiver.

## TextField

`TextField` is controlled by a complete `TextEditingValue` preserving text, selection, affinity, and active IME composition:

```cpp
[[huxerui::composable]]
View NameField() {
  auto value = UseState(TextEditingValue{""});

  return TextField(value)
      .Label("Name")
      .Placeholder("Enter your name")
      .Variant(TextFieldVariant::Outlined)
      .OnChanged([value](TextEditingValue next) {
        value = next;
      });
}
```

Choose `Standard`, `Filled`, or `Outlined` for a themed surface. Use `.Variant(TextFieldVariant::Plain)` inside a custom search bar, message composer, or table cell. The editor sizes to its contents and has no themed padding, minimum height, background, border, or focus shadow. Its label remains accessible, and placeholders and validation messages still appear. Supply a visible focus cue on the surrounding control and use `Padding` or `Frame` for extra room.

`ComboBox` forwards this variant to its editor. A plain `SpinBox` omits its outer surface and visual label while retaining its step buttons and `SpinBoxStyle` dimensions.

Configure fields with `LeadingIcon`, `TrailingIcon(icon)` (decorative) or `TrailingIcon(icon, semantic_label)` + `OnTrailingIconClick` (interactive), `LineLimits` (default `TextFieldLineLimits::SingleLine()`), `MaxLength`, `Secure`, `InputConfiguration`, `Validation`, `Align(TextAlign::...)`, and `VerticalAlign(TextVerticalAlign::...)` (default `Center` single-line, `Top` multiline). `OnChanged` emits the requested `TextEditingValue`, and `OnSubmitted` reports submission.

### Software keyboard

`TextField` and `ComboBox` request the software keyboard when starting a session or tapping a focused editor. Set `.InputConfiguration({.keyboard_policy = SoftwareKeyboardPolicy::Manual})` to control presentation yourself while still permitting focus, caret placement, and selection. Android, iOS, and HarmonyOS resize the layout viewport for bottom-docked keyboards by default. On Android API 30+, the viewport follows the keyboard as it opens and closes. To keep the page fixed and lift only a toolbar or input row, set `WindowOptions::keyboard_avoidance = KeyboardAvoidance::Overlay`, place the bar as a sibling outside clipped panels or scroll regions, and pair `AvoidKeyboard{.gap = ...}` with `PreventFocusChange{}` on non-editing toolbar controls so actions preserve the active editor session.

For custom layout, `UseWindow().KeyboardBounds()` returns the keyboard occlusion rectangle in window logical coordinates and subscribes composition to updates (standard Android Activities support bottom-docked keyboards from API 23 with `adjustResize`). Call `window.ShowKeyboard()` or `window.HideKeyboard()` on the application thread from an event handler using a captured `UseWindow()` handle; hiding preserves focus, session, and selection, and Web browsers may require `ShowKeyboard()` to run inside a user gesture.

## Validation and secure input

`Validation` reports domain state without filtering user edits. `Secure(true)` redacts field text from semantics and platform accessibility while keeping native editing intact:

```cpp
[[huxerui::composable]]
View PasswordField(State<TextEditingValue> password, ImageVariant visibility_icon) {
  auto visible = UseState(false);

  return TextField(password)
      .Label("Password")
      .TrailingIcon(visibility_icon, visible ? "Hide password" : "Show password")
      .Secure(!visible)
      .OnTrailingIconClick([visible] { visible = !visible; })
      .OnChanged([password](TextEditingValue next) mutable { password = std::move(next); });
}
```

## Selection and clipboard

Static selection, `TextField` editing, clipboard operations, and IME adapters share one Runtime editing model (application strings are UTF-8; platform boundaries translate UTF-16 or native conventions). Acquire the Runtime's clipboard via `UseApplication().Clipboard()` during composition and capture it in event handlers:

```cpp
const auto clipboard = UseApplication().Clipboard();

return Button("Copy").OnClick([clipboard] {
  clipboard->WriteText("HuxerUI");
});
```

Check `SupportsSynchronousText()` before calling synchronous `ReadText()`/`WriteText()` (the clipboard stops working once its owning Runtime retires). Publish multi-representation entries atomically with `WriteItem()` or `WriteItemAsync()` using `TransferItem` (plain text, HTML fragment, link, encoded image, and MIME-keyed `custom_formats`; use `TransferItem::FromAttributedText()` for styled text, and always include a plain-text `text` fallback when writing HTML, which Android requires):

```cpp
auto item = TransferItem::FromAttributedText(AttributedText("Selected text"));
item.custom_formats.emplace("application/vnd.example.selection", serialized_selection);
const bool copied = clipboard->WriteItem(std::move(item));
```

`ReadItemAsync()` reads plain text and HTML by default (explicit `TransferFormats` opt into each field, including links, images and custom MIME types; `ToAttributedText()` converts HTML or falls back to plain text; `ReadTextAsync()` and `ReadImageAsync()` fetch a single kind). `WriteFiles()` and `ReadFilesAsync()` exchange ordered read-only file lists on desktop, Android (local files and readable content URIs), iOS (local files and file URLs/provider copies), and HarmonyOS (file URIs with pasteboard authorization for reads); use `TransferItem::image` for pixel data. On Web, start `WriteItemAsync()` or async reads inside a user action in a secure context (plain text, HTML, PNG, and web-namespaced custom formats are supported; file lists are unsupported).

Custom editors can override `TextSelectionClient::GetTextEditingActionStatus()` and `PerformTextEditingAction()` (`Handle`, `Disabled`, or `UseDefault`) to unify keyboard shortcuts and touch selection menus—wait for a successful clipboard write before deleting Cut text, and re-verify editor/selection identity after async work. See [Text Input and TextField Design](../design/text-input.md) for editing invariants and platform protocols.
