# Selection and Pickers

`Select`, `ComboBox`, `DatePicker`, and `TimePicker` are controlled input components built from shared `Scope`, `Popup`, `TextField`, `Canvas`, `NodeExtension`, `Theme`, `Locale`, and `Semantics` primitives without concrete component branches in `UiWindow`. Public declarations live in [view.h](../../include/huxerui/view.h), [event.h](../../include/huxerui/event.h), [theme.h](../../include/huxerui/theme.h), and [validation.h](../../include/huxerui/validation.h). For text editing and IME behavior, see [Text Input](text-input.md); for Popup layers, see [Windowing](windowing.md); for accessibility, see [Semantics](semantics.md); for resource catalogs, see [Resources](resources.md).

## Select

`Select` is the non-editable finite-choice component. Its constructor takes a non-empty data range (copied into the same internal item-source snapshot used by virtual layouts), a required in-range controlled `std::size_t` selected index, and a View factory; `Label(...)` sets the control's accessible name independently from the selected choice. It emits `SelectEvents::Changed` only when an enabled choice differs from the current controlled index.

Each factory result is a choice root whose ordinary `View::Key` defines item identity (absent key uses positional identity). The choice root must expose a non-empty semantic label, may apply `Enabled`, and cannot declare independent pointer activation or focusable descendants; empty, unlabeled, or conflicting interaction surfaces are rejected during composition and mounting.

### Mounted ownership and popup interaction

`Select` composes as a `Scope` containing a themed trigger, a stable Popup anchor, and a small session shared with its active popup (layer ID, trigger width, selected index, and popup interaction state). Opening attaches one anchored modal `Popup`; compatible recomposition calls `PopupHandle::Update()` to preserve layer ID, focus trap, dismissal policy, placement, and popup scope while replacing data, factory, index, style, events, and captured `Environment`. Unmounting or disabling `Select` while open dismisses the popup immediately.

Only the active choice is focusable inside the popup, so opening moves real `UiWindow` and semantic focus to the selected choice when enabled, or the first enabled choice otherwise (no active target if all choices are disabled). Retained state tracks active mounted item identity alongside index so keyed reordering follows identity while unkeyed data follows position; if the active item disappears or disables, focus falls back to selected, then first enabled, then none. `Up`/`Down` move to the next enabled choice without wrapping, `Home`/`End` jump to enabled edges, the internal `ScrollController` reveals off-screen active items, and `Enter`/`Space` commit.

Pointer, semantic, and keyboard commit share one path that clears and dismisses the popup before emitting `SelectEvents::Changed`, preventing recomposition from updating a closing layer. Picking the current index closes silently, as do `Escape`, Back, outside press, disablement, cancellation, anchor removal, and unmount. Layer focus trapping restores trigger focus on dismissal.

### Semantics and styling

The trigger uses visible focus so restoring logical focus after a pointer selection does not force a keyboard outline. Huxer Design paints the focused border in the foreground and supplies a single outer `FocusRing`. Validation keeps the focused border width in the error color and suppresses the Huxer halo. Material keeps its theme ring.

The trigger publishes `SemanticRole::ComboBox`, its independent label, the selected root's label as a read-only current value, expanded and validation states, and `Activate` plus `Expand`/`Collapse` actions (selected content and indicator are excluded as duplicates). The modal popup takes the active semantic frame with a single-selection `List` of `ListItem`s exposing label, selected, enabled, index, focus (for the active choice), and `Activate`. Platform roles map to UI Automation `ComboBox`, Android `Spinner`, AppKit `PopUpButton`, and a button-compatible UIKit trait. `SelectStyle` (derived by Huxer Design themes, overridden by Material) validates metrics before mounting; `Validation` is presentation-only and never filters choices or mutates the index.

## ComboBox

`ComboBox` is the editable suggestion component composing `TextField` and a non-modal `Popup`. It takes a controlled `TextEditingValue` and a finite suggestion range copied into a declaration snapshot—either string-compatible values or a projected form taking a text projection and a View factory (preserving `View::Key`). Filtering, sorting, async loading, and caching belong to application state; there is no controlled selected index because arbitrary text need not match a suggestion.

Direct editing emits `ComboBoxEvents::Changed` with the proposed `TextEditingValue`. Accepting an enabled suggestion emits `ComboBoxEvents::Selected` with its zero-based index and a complete `TextEditingValue::FromText()` proposal without also emitting `Changed` (even if the text matches). Pressing `Enter` without an active suggestion emits `ComboBoxEvents::Submitted`. `ComboBoxEvents::ExpandedChanged(bool)` fires when operational popup ownership starts or ends (always before `Selected` or `Submitted`, independent of exit animation).

### Ownership, focus, and IME priority

`ComboBox` is a `Scope` whose visible child is an ordinary `TextField`, leaving `TextField` sole owner of text reduction, working-value acknowledgement, selection, composition, caret, history, validation presentation, and native IME sessions. A retained field extension owns a small session shared with the active popup, where the optional popup `LayerId` is the sole expanded-state authority; all open/close paths funnel through one transition helper so overlapping dismissals never emit duplicate `ExpandedChanged` events. Compatible updates use `PopupHandle::Update()`; unmount, focus loss, and disablement dismiss silently. The default dropdown indicator and `TrailingIcon(...)` render through `TextField`'s decorative trailing-icon path.

The popup does not trap or steal focus: keyboard focus and the native IME session stay on `TextField` while the popup tracks an optional active suggestion. `Up`/`Down` move across enabled suggestions without wrapping and reveal via `ScrollController`; `Enter` accepts an active suggestion or submits; `Escape`, outside press, focus loss, disablement, and unmount dismiss silently.

Active IME composition takes priority: while `TextEditingValue` has an active composition, `ComboBox` leaves arrows, `Enter`, and `Escape` to `TextField` and never commits or cancels composition itself. `Shift`-, `Control`-, and `Meta`-modified keys stay editor input; `Alt` modifies only `Up`/`Down` to open or close the popup. Explicit dismissal records the current query revision so delayed async results do not immediately reopen the popup until a direct edit, a new focus cycle, or a confirmed tap on the focused editor (selection changes and drags keep it dismissed). Empty suggestions keep the popup closed unless `EmptyContent` is provided. Suggestion and empty-state roots cannot declare independent pointer activation or focusable descendants, and commit validates popup generation so pointer sequences cannot accept a replaced declaration.

### Semantics and styling

`TextField`'s semantic node is enriched to `SemanticRole::ComboBox` with editable, expanded, `Expand`/`Collapse`, and all standard `TextField` value/selection/`SetText`/`SetSelection` metadata; the popup publishes a `List` of `ListItem`s (excluding decorative descendants). Platform bridges distinguish editable `ComboBox` from `Select` via `read_only` and `SetText`: UI Automation `ComboBox` (`Value` + `ExpandCollapse`), Android editable auto-complete class, AppKit `ComboBox`, and UIKit text-input responder. `TextFieldStyle` owns field styling and `ComboBoxStyle` owns popup styling (validated before mount); `Validation` is presentation-only.

## DatePicker and TimePicker

`DatePicker` and `TimePicker` are inline, localized, self-drawn pickers built as a `Scope` composing an optional label, a fixed-size `Canvas` with one compatible `NodeExtension`, and optional validation text. Neither creates a `NodeKind`, `UiWindow` branch, or native picker abstraction.

### Controlled values, availability, and browsing state

`DatePicker` takes a proleptic Gregorian `std::chrono::year_month_day` satisfying `ok()` and emits `DatePickerEvents::Changed`; inclusive `Range`/`Minimum`/`Maximum` constrain the controlled value. `TimePicker` takes `std::chrono::minutes` in `[0min, 1440min)` (no time zone) and emits `TimePickerEvents::Changed`; `Step` must be positive, `<= 60`, and divide `60` evenly, with the controlled value aligned to `Step`. `TimePicker` has no public range because valid windows can wrap midnight or be disjoint. `State` overloads read once at declaration time (no two-way binding). Invalid configuration throws `std::invalid_argument` with a `HuxerUI` diagnostic.

`DisabledDates` and `DisabledTimes` are pure availability predicates that suppress pointer, keyboard, and semantic proposals without rejecting the current controlled value or synthesizing validation errors, keeping business availability separate from `ValidationResult`.

Retained extensions own transient browsing state only:

- **`DatePicker`**: displayed month, active keyboard date, 20-year grid mode, hover, and pointer capture. Receiving a different controlled date resets displayed month and active date; recomposition with the same date preserves browsing; changing the range clamps browsing and repairs active date silently without closing a still-valid year grid.
- **`TimePicker`**: active hour/minute dial, direct-digit entry buffer, pointer capture, measured dial-label rectangles, and per-drag duplicate-proposal suppression. Receiving a different controlled time keeps the active dial stable while updating selection geometry.

### Locale resolution

The inherited `Locale` selects month/weekday/header/period strings from built-in `huxerui` properties catalogs (covering all framework languages and regional variants with stand-alone months, compact weekdays, compact AM/PM forms, and Korean wide `오전`/`오후`, checked against CLDR 48 data with the Unicode license shipped in the resource package). Explicit territory codes apply CLDR 48 first-weekday and 12h/24h hour-cycle rules (including `fr-CA` and `ku-SY` overrides), year-first/month-first ordering, and LTR/RTL calendar columns; regionless tags use bounded language defaults without full likely-subtag expansion or Unicode locale-extension overrides. Locale changes update resolved labels through ordinary recomposition without mutating controlled values.

### Calendar and clock interaction

`DatePicker` renders previous/title/next header actions, a weekday row starting on the locale's first weekday, and a 6×7 day grid (adjacent-month cells stay visible under the same range and disabled predicates). Activating the title opens a 20-year grid; selecting a year updates only the displayed year and returns to the day grid without emitting `Changed`. Keyboard navigation moves by visual day (`Left`/`Right`), week (`Up`/`Down`), locale week edges (`Home`/`End`), month (`PageUp`/`PageDown`), and year (`Shift+PageUp`/`PageDown`), skipping disabled dates and stopping at range bounds (`Enter`/`Space` propose; `Escape` exits the year grid). Month paging keeps the closest selectable day in the target month; if none exists, the active date stays inside the month and range while activation is blocked.

`TimePicker` renders an `HH:MM` header, optional AM/PM toggle (12-hour mode), and circular dial (12h: single ring with 12 at top; 24h: outer ring 1–12 and inner ring 13–23/00; minute dial: 60 logical positions with labels every 5 minutes, pointer angle quantized to `Step`). An hour is available when at least one step-aligned minute in it is enabled; choosing an hour preserves the current minute or selects the nearest available step-aligned minute in that hour, and pointer release on the hour dial advances to minutes. AM/PM switches to the matching 12-hour position in the target period under the same rule; if unavailable, the period button is disabled in paint, input, and semantics. Period presses commit only on release inside the same button, rechecking availability at release. Arrow keys step and wrap while skipping disabled candidates, `Home`/`End` pick first/last available times, digits edit the active segment (quantizing minutes to `Step`), `Enter`/`Space` switch segments, and `Escape` clears digit entry and returns to the hour dial.

### Painting, measurement, and semantics

Both pickers emit platform-neutral `PaintCommand`s only (line chevrons; circles, line hand, and text for the clock). `TimePicker` measures dial-label rectangles in `NodeExtension::PrepareGeometry()` using the borrowed `TextMeasurer` (never retained), reusing measurements across unchanged frames and refreshing on config updates because availability predicates are not equality-comparable. Preferred width is `max(dial_diameter, complete_header_width)` shared across painting, hit testing, and semantics; AM/PM buttons clip to one shared `CornerRadii` group with a shared `Border` and divider; invalid pickers always draw an error outline at least 1 DIP wide even when the theme omits an outer surface border. `DatePickerStyle` and `TimePickerStyle` validate geometry before composition (Material aligns with Material Components time-picker tokens; Huxer Design uses compact dimensions and circular day selection).

Each picker exposes one focusable semantic grid named by `Label` or the localized built-in field label, with its formatted controlled value and separate validation state. `DatePicker` publishes virtual button semantics for header actions and 20 year cells plus virtual grid cells for the 42 days; `TimePicker` publishes virtual buttons for header segments, periods, all hours, and every step-aligned minute position, plus owner increment, decrement, and set-value actions obeying `Step` and `DisabledTimes`. `UiWindow` intersects virtual availability with the host's enabled state, preserving disabled candidate identities while removing executable actions.
