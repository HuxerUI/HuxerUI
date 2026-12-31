# Built-in Components

Decision catalog; verify exact signatures in the active SDK headers.

## Content primitives

| Component | Contract |
| --- | --- |
| `Text` | Takes `StringVariant` or `AttributedText` + optional `TextRole`. Call `.Style(TextStyle)`, `.Shaping(TextShapingOptions)`, `.Align(TextAlign)`, `.VerticalAlign(TextVerticalAlign)`, `.LineLimit(...)`, `.Overflow(TextOverflow::Clip\|Ellipsis\|StartEllipsis\|MiddleEllipsis)` **before** `.With(...)` (`Text` inherits `View`, not `TypedView`). `Text::Format(...)`. See [text-input-and-semantics.md](text-input-and-semantics.md#text-and-selection). |
| `Image` | Takes `ImageVariant` or `std::shared_ptr<ExternalTexture>`. Pass generated `ImageResource` directly; configure `.Fit`, `.Align`, `.Sampling`, `.Tint`. |
| `Canvas` | Takes `CanvasPainter` for dynamic/generated drawing only—not static icons, ordinary `Text`, layout, or standard controls. |
| `Divider` | Horizontal by default; `Axis::Vertical` requires bounded height. |
| `SelectionArea` | Selection across static `Text`, or virtualized documents via `.Source(snapshot)` + `Text::SelectionBlock(id)`. |

For containers, scrolling, virtualization, and responsive shells see [layout-and-ui.md](layout-and-ui.md).

## Actions and choices

Constructors accepting `State<T>` only read the current value; bind `.OnChanged(...)` for every controlled control.

| Component | Controlled value & events |
| --- | --- |
| `Button(label)` / `Button(icon, label)` | One `.OnClick(...)` action. Disable with `.With(Enabled{false})`. A leading icon requires a non-empty label. The active style controls `icon_size` and `icon_spacing`. |
| `IconButton(icon, semantic_label)` | Non-empty accessible label required; `.OnClick(...)`. |
| `Chip(label[, selected])` | Optional controlled selection; `.OnChanged(bool)`; icon overloads available. |
| `Checkbox([label,] checked)` | `.Indeterminate(mixed)` shows a dash and exposes `Mixed`. Activation still proposes `!checked` through `.OnChanged(bool)`. Derive both flags from the selection. |
| `Switch([label,] checked)` | Controlled `bool` with `.OnChanged(bool)`. |
| `RadioButton([label,] selected)` | Controlled `bool`; group exclusivity is app-owned. |
| `SegmentedButton(items, selected_index)` | Controlled index; icon-only items require a semantic label. |
| `Select(items, selected_index, content)` | Finite non-empty range; `.OnChanged(std::size_t)`. |
| `ComboBox(value, suggestions[, text, content])` | Controlled `TextEditingValue` + app-owned suggestions; `.OnChanged`, `.OnSelected`, `.OnSubmitted`. |
| `TreeView(roots, factory, item_info)` | Controlled expansion + optional single selection; `.OnExpandedChanged`, `.OnSelectionChanged`, `.OnActivated`. |
| `Tabs(items, selected_index)` | Controlled index; `TabItem::Enabled` disables a tab; page content is separately owned. |
| `Breadcrumb(items)` | Controlled trail (`BreadcrumbItem` with optional icon / `IconOnly` / `.Enabled`); `.MaxVisibleItems`, `.Separator`/`.SeparatorIcon`, `.Label`, `.OnSelected(std::size_t)` (auto-collapses into overflow menu). |
| `Slider(value)` | Controlled `float`; `.Range`, optional `.Step`, `.OnChanged`. |
| `RangeSlider(start, end)` | Controlled non-crossing `float` interval reusing `SliderStyle`; `.Range`, `.Step`, `.MinSeparation`, `.StartLabel`/`.EndLabel`, `.OnStarted`/`.OnChanged`/`.OnCommitted`/`.OnCanceled`. |
| `SpinBox(value)` | Controlled `double`; `.Label`, `.Range`/`.Minimum`/`.Maximum`, `.Step`, `.PageStep`, `.Decimals`, `.Prefix`/`.Suffix`, `.ButtonPlacement` (`Compact`\|`Split`\|`Hidden`), `.Wrap`, `.WheelStep`, `.Validation`, `.OnChanged`, `.OnCommitted`. |
| `DatePicker(value)` | Controlled `std::chrono::year_month_day`; `.OnChanged`. |
| `TimePicker(value)` | Controlled `std::chrono::minutes` in `[0, 1440)`; `.OnChanged`. |
| `TextField(TextEditingValue)` | Controlled complete `TextEditingValue`; `.OnChanged`, `.OnSubmitted`. |
| `ProgressCircle` / `ProgressBar` | Default ctor = indeterminate; `float` ctor = determinate. |

Both button constructors default to `ButtonVariant::Filled`. Use `Button("Cancel").Variant(ButtonVariant::Outlined)` for a secondary action. The last `.Variant(...)` selects the [base style](theme-animation-presentation.md#typed-component-styles) before local modifiers, even if `.With(...)` comes first. Both built-in themes keep `Outlined` and `Text` buttons unfilled when disabled.

## Select

- Copies its input range (temporary ranges are safe). Empty range or out-of-range index throws `std::invalid_argument`.
- Content factory builds both the trigger and popup choices; keep it pure/declarative and return a non-empty root `View` with a non-empty semantic label (`Text` provides one; composite roots need `Semantics{.label = ...}`).
- Configure `.Label(...)`, `.Validation(...)`, and `Enabled{false}` on disabled choice roots. Choice roots cannot contain nested pointer or focus targets.
- Apply stable `.Key(...)` on factory results if choices insert, remove, or reorder while open.

## ComboBox

- Keep the complete `TextEditingValue` controlled and derive filtered suggestions in app state (no second selected index). Supports the single-line, non-secure, editable subset of `TextInputConfiguration` (use `Select` for read-only finite choices).
- Simple string ranges work directly; for rich items pass a text projection and View factory. Add stable `.Key(...)` when suggestions reorder/insert/remove.
- `.OnChanged(const TextEditingValue&)` handles direct edits; `.OnSelected(std::size_t, const TextEditingValue&)` delivers accepted replacements (without also emitting Changed); `.OnSubmitted()` fires when submitted with no active suggestion.
- `.EmptyContent(...)` shows non-interactive loading/empty content (without it, empty suggestions keep the popup closed). Suggestion and empty roots may use `Enabled{false}` but cannot contain nested pointer/focus controls.
- Alt+Up/Down is owned by `ComboBox`. `ComboBox::TrailingIcon(...)` replaces the decorative indicator only (no action target).

## TreeView

- `TreeView<Node>(roots, factory, item_info)` takes a root snapshot (`std::vector<Node>`), `View(const Node&)` factory, and `TreeItemInfo(const Node&)` provider. `TreeItemInfo` fields: `label` (nonempty `StringVariant`), `enabled`, `expandable`, `expanded` (`true` requires `expandable`), and `selected` (`std::optional<bool>`; absent = nonselectable; at most one selected item in the expanded snapshot).
- Supply synchronous children via `.Children([](const Node&) -> std::vector<Node> { ... })`; handle `.OnExpandedChanged([](const Node&, bool expanded) { ... })`, `.OnSelectionChanged([](const Node&) { ... })`, and `.OnActivated([](const Node&) { ... })` (independent of expand/select).
- Apply stable `.Key(...)` on row roots when siblings insert/remove/reorder (unique per parent). Run async loading from a `TaskScope` above virtual rows so `.Children(...)` returns promptly.
- Requires bounded vertical constraints and fixed row height (`.ItemExtent(...)` or `TreeViewStyle`). Optional `.ItemSpacing(...)`, `.ItemInset(...)`, `.CacheExtent`, `.Disclosure(...)` (`View(bool)` or `View(const Node&, bool)`), `.DisclosureIcon(...)`, `.ShowDisclosure(bool)` (or `TreeViewStyle::show_disclosure`), `.ShowIndentGuides(bool = true)` (or `TreeViewStyle::show_indent_guides`), `.ShowFocusIndicator(bool)` (or `TreeViewStyle::show_focus_indicator`), `.ExpandOnSingleClick(bool = true)`, `.Controller`, `.Style`.

## DatePicker and TimePicker

Inline controls (not native dialogs; wrap with `UseDialog()` if needed). Both take `.Label(...)`, require `.OnChanged`, and follow `Locale` (labels, direction, week start, 12/24h). Neither owns a timezone or instant conversion—resolve zoned instants and DST gaps/ambiguities in app code. Style via `DatePickerStyle` / `TimePickerStyle`.

- `DatePicker`: inclusive `.Range`, `.Minimum`, `.Maximum` (controlled value must be valid and in range), `.DisabledDates` (limits proposals without mutating state), `.Validation`.
- `TimePicker`: `std::chrono::minutes` in `[0, 1440)`, `.Step` must divide 60 (`1..60`) and controlled value must align, `.DisabledTimes` for availability/overnight rules (no `Range`/`Minimum`/`Maximum`).

## TextField details

Configure `.Label`, `.Placeholder`, icons, `.Variant` (`Filled`, `Outlined`, `Standard`, `Plain`), `.LineLimits` (`TextFieldLineLimits::SingleLine()`, `MultiLine(min[, max])`), `.MaxLength`, `.Validation`, `.Secure`, `.Shaping(TextShapingOptions)`, `.Align(TextAlign)`, `.VerticalAlign(TextVerticalAlign)`, and `.InputConfiguration`. Alignment positions the editable paragraph inside its text box, not the `TextField` View itself. `TrailingIcon(icon)` is decorative; `TrailingIcon(icon, semantic_label)` creates an independent action target handled by `.OnTrailingIconClick(...)`. See [text-input-and-semantics.md](text-input-and-semantics.md).

Use `.Variant(TextFieldVariant::Plain)` when the parent draws the field surface. The editor has no themed padding or minimum height. `.Label(...)` supplies the accessible name without taking space. Placeholders, icons and validation messages still appear. Provide a visible focus cue on the parent and add explicit `Padding` where needed.

```cpp
auto query = UseState(TextEditingValue{});
return TextField(query)
    .Label("Search")
    .Placeholder("Type a query")
    .OnChanged([query](const TextEditingValue& value) { query = value; })
    .OnSubmitted([query] { RunSearch(query->text); });
```
