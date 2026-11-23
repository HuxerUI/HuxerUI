# Semantics and Accessibility Design

Semantics is shared `UiWindow` output declared in `<huxerui/semantics.h>` (re-exported by `<huxerui/huxerui.h>`). Components and applications declare platform-neutral meaning, `UiWindow` resolves the committed `SemanticFrame`, and supported platform bridges project that frame to native accessibility APIs. Renderers never infer semantics from pixels or `PaintCommand`s.

## Ownership and resolution

| Layer | Responsibility |
|---|---|
| Components and Views | Declare platform-neutral semantic properties |
| NodeExtension | Contribute retained state, virtual semantic children, and semantic actions |
| UiWindow (`SemanticTree`) | Resolve hierarchy, monotonic IDs, hard state, geometry, secure-data policy, routes, and immutable `SemanticFrame` |
| Platform accessibility bridge | Retain `SemanticFrame`, expose native objects, translate actions, and emit platform notifications |
| Renderer | Render `RenderScene`; never constructs semantics |

`UiWindow` builds `SemanticFrame` after presentation geometry and text-input session refresh and publishes it in `FrameCommit`. Resolution applies properties in order: built-in component defaults, compatible `NodeExtension` contributions, explicit `Semantics` modifiers left-to-right, and `UiWindow` hard state (enabled state, input focus, multiline/secure flags, editable selection, scroll metrics, clipping, modal isolation, actions, and final geometry). An optional internal author patch preserves an explicit empty `Semantics{}` declaration.

`UiWindow` hard state takes precedence over declarations: applications cannot mark a disabled subtree enabled, publish unowned input focus, or expose a secure `TextField` value. Role never implies behavior: every advertised action must have a valid `UiWindow` route. Visual themes (Material, Huxer Design, or custom) never alter component semantics.

## Public model and identity

`Semantics` is a flat property modifier of optional overrides: `SemanticRole`, localized `StringVariant` fields (`label`, `value`, `placeholder`, `hint`, `state_description`, `error`), non-localized machine `identifier`, optional boolean/enum states (`checked`, `selected`, `expanded`, `busy`, `read_only`, `required`, `invalid`), `heading_level` (1–6), `SemanticRange`, UTF-16 `TextRange` selection, `ScrollMetrics`, `SemanticCollection`/`SemanticCollectionItem`, `SemanticLiveRegion`, `SemanticDescendantPolicy`, and `hidden`.

Validation rejects invalid caller values (non-finite range bounds, `minimum > maximum`, out-of-range `current`, non-positive `step`, zero collection spans, heading levels outside 1–6, invalid virtual-child bounds, invalid custom action labels) with `std::invalid_argument`. Collection indices are zero-based (adapters convert to one-based APIs where needed), and unknown counts stay absent. `hidden = true` excludes the node and its descendants; `SemanticDescendantPolicy::Exclude` keeps the owner and excludes descendants; `Preserve` (default) keeps descendants. There is no automatic descendant merging—composite units declare their label and exclude decorative children.

Accessible names resolve from explicit application `label`, then component semantic label, then `Text` content. Whitespace-only names resolve as absent, and identifiers, paths, or component types are never substituted as names. Value, placeholder, hint, state description, and error stay distinct fields.

`SemanticFrame` owns a nonzero revision, one synthetic root `SemanticNodeId` representing the host view, and a flat owning array of `SemanticNode`s (storing bitmask standard actions, `(id, label)` custom actions, and no pointers to `MountedNode`, `ViewSpec`, `NodeExtension`, or `RenderNode`). Layout-only and decorative nodes are omitted unless they declare meaningful semantics; `ShowOnScreen` is derived only for already-emitted nodes, and child order matches committed tree order. Two-axis scroll containers publish vertical metrics in `scroll` and horizontal metrics in `additional_scroll`. Frames are immutable after publication and reused unchanged when only non-semantic properties (such as colors) change.

`SemanticNodeId` is a `UiWindow`-local, nonzero monotonic `uint64_t` never reused for another entity during the window's lifetime. Primary IDs follow compatible `MountedNode`s across reconciliation and keyed movement; virtual child IDs combine owner and extension-local ID. Full virtual-item eviction retires the semantic ID and invalidates routes (saved item-state caches do not preserve semantic IDs).

## NodeExtension contribution and actions

`NodeExtension` provides `BuildSemantics(SemanticBuilder&) const`, `OnSemanticAction(uint64_t local_id, const SemanticAction&)`, and protected `InvalidateSemantics()`. Local ID `0` addresses the mounted owner; nonzero extension-local IDs identify virtual children stably across compatible updates and reordering (for example, meaningful items in a custom `Canvas` chart).

`SemanticBuilder` is valid only during `BuildSemantics()` and cannot be copied or retained:

- `SetOwner(Semantics)` sets dynamic owner properties.
- `AddChild(local_id, local_bounds, semantics, enabled, parent_local_id)` adds a virtual child (combining `enabled` with owner and virtual-ancestor enabled state; disabled children keep stable IDs with `enabled = false` and publish no actions).
- `SetActiveChild(local_id)` projects owner input focus onto one published enabled virtual child without creating a second focus owner.
- `AdoptChild(local_id, child_index)` attaches a direct mounted child's interactive content (by `ViewNode::Children` index, at most once per child) to a virtual item while omitting decorative wrappers.
- `AddAction(local_id, kind)` and `AddCustomAction(local_id, action_id, label)` advertise extension-handled actions using indexed local-ID lookup.

Duplicate local IDs, actions targeting undeclared items, and conflicting routes throw `std::logic_error`.

`SemanticActionKind` defines `Activate`, `Focus`, `SetText`, `SetSelection`, `SetValue`, `Increment`, `Decrement`, `Scroll`, `ShowOnScreen`, `Expand`, `Collapse`, `Dismiss`, `SetSelected`, and `Custom`. `SemanticAction` pairs the kind with a single `std::variant` payload (`std::monostate`, `std::string`, `TextRange`, `double`, `Point`, `uint64_t`, `bool`). Toggle and selection controls (`Checkbox`, `Switch`, `RadioButton`, `Tabs`, segmented and navigation items) use `Activate`; `SetSelected` selects items such as tree rows independently of activation and text selection. Clipboard and undo actions stay on `TextEditingAction`.

`UiWindow::PerformSemanticAction(id, action)` runs on the application thread and validates ID, latest committed action mask, enabled state, payload type and bounds, mounted owner, extension compatibility, and route; mismatched, invalid, or stale actions return `false`.

## Geometry, focus, layers, and text privacy

Node geometry uses host-view logical coordinates after layout and presentation transforms (conservative axis-aligned bounds for transformed nodes). `SemanticNode` publishes full bounds plus `offscreen` computed against the host viewport, ancestor scroll viewports, and rectangular `ClipChildren` intersections; `ShowOnScreen` reads retained `UiWindow` geometry directly.

`UiWindow` input focus, text-input ownership, and platform accessibility focus stay separate. Moving a screen reader cursor never emits `ViewEvents::FocusChanged`, alters keyboard traversal, or opens an IME session; an explicit `Focus` action follows ordinary `UiWindow` focus routing.

Modal isolation derives from the topmost retained `Layer` focus trap, excluding lower layers and application content while allowing higher notification/system layers for live regions. Active menu chains share an internal `SemanticModalGroupToken` so parent menus and open submenus stay in one semantic modal region. `Dialog` and `BottomSheet` declare semantics on their visual surface rather than the viewport barrier and advertise `Dismiss` only when policy allows `on_dismiss_request`/dismissal. Exiting layers immediately stop receiving input, owning focus, and contributing semantics while retaining their modal barrier until removal; semantic construction reads committed mounted `Layer` metadata.

`TextField` publishes its role (`TextField` or `SearchField`), label, nonsecure value, placeholder, validation state, read-only, multiline, secure, focus, and nonsecure UTF-16 selection. Editable fields advertise `SetText` (atomic replacement clearing composition and moving caret to end); nonsecure fields advertise `SetSelection` even when read-only. Semantic text edits route through `TextInteraction` into the retained reducer, length limit, undo history, controlled change event, and active-session sync without requiring focus or an active IME session. Secure `TextField` frames never contain plaintext, selection, composition, or protected length; editable secure fields may accept `SetText` but omit `SetSelection`, Copy, and Cut. See [Text Input and TextField](text-input.md).

## Components, virtualization, and PlatformView bridge

| Component | Semantic output |
|---|---|
| Text / Image | `Text` role and content (`Heading` if declared); `Image` is decorative unless labeled |
| Button / IconButton / Chip | One `Button` role with label, enabled/selected state, and `Activate`. An icon requires a label and contributes no separate semantic node. |
| TopAppBar | Title as `Heading`; leading and action controls as siblings |
| Checkbox / RadioButton / Switch | Matching role, label, `checked`, `Activate`. An indeterminate checkbox exposes `Mixed` and retains the controlled boolean for activation. |
| SegmentedButton | Collection of labeled, checked, selected `RadioButton` items with `Activate` |
| Select / ComboBox | `ComboBox` owner (`Select` read-only with selected value; `ComboBox` editable `TextField`), expand/collapse actions, popup `List` of `ListItem`s |
| ProgressCircle / ProgressBar | `ProgressIndicator`, normalized range when determinate or localized `busy` when indeterminate |
| Slider / SplitLayout separator | `Slider` or `Separator` with feasible `range`, `SetValue`, `Increment`, `Decrement` (omitted if unbounded/infeasible) |
| TextField | `TextField`/`SearchField`, value, UTF-16 selection, `SetText`/`SetSelection`, secure redaction |
| Tabs / NavigationBar / NavigationPane | `TabList` of `Tab`s or `Navigation` collection of `Button` items with `selected` and `Activate` |
| ScrollView | `ScrollView`, `ScrollMetrics`, `Scroll`, descendant `ShowOnScreen` |
| Dialog / BottomSheet / Popup | `Dialog` with modal isolation and policy-gated `Dismiss`; `Popup` keeps content semantics |
| Menu | `Menu` collection of labeled/checked/expanded `MenuItem`s (separators excluded, submenus advertise `Expand`/`Collapse`) |
| Toast / SnackBar | Non-modal polite live region on message `Text`; `SnackBar` adds an ordinary `Button` action |
| VirtualList / VirtualGrid | `List`/`Grid` with total logical count and realized items (`ListItem`/`GridCell` fallback for transparent item roots) |
| TreeView | `Tree` owner and hierarchical `TreeItem` snapshots for all expanded logical rows |
| Canvas | No inferred semantics; explicit `Semantics` or virtual children |

`VirtualList`, `VirtualGrid`, and custom `VirtualLayout`s commit collection counts and realized item positions through `VirtualLayoutResult::SetCollectionSemantics()` and 3-argument `Place()`. Only realized items appear in the semantic tree (cached offscreen items keep `offscreen = true` and `ShowOnScreen`); virtualization never eagerly materializes Views for accessibility. `TreeView` publishes all expanded logical rows (`O(V)`) using parent-qualified sibling keys so scrolling does not retire items or invoke row factories, projecting owner focus onto the active row while preserving focus and identity for embedded editors.

A `PlatformView` contributes one `UiWindow`-owned semantic anchor carrying its `PlacePlatformViewCommand` identity. Supported adapters resolve that identity from the same committed frame and substitute the native accessibility root at the anchor's sibling position without duplicating HuxerUI descendants or copying native labels/actions into `UiWindow`. Replacement or removal makes the anchor unavailable and invalidates wrappers before destroying the `PlatformView`.

## Platform mapping and threading

Platform bridges retain the latest immutable `SemanticFrame` and cache native objects by `SemanticNodeId`, never retaining `MountedNode` or `NodeExtension` pointers:

- **Windows**: UI Automation fragment root with `SemanticNodeId`-keyed providers whose COM pattern set is fixed at creation (recreating the provider on pattern-shape change while keeping `RuntimeId`). Maps `Invoke`, `Toggle`, `Value`, `RangeValue`, `Selection`, `SelectionItem`, `ExpandCollapse`, `ScrollItem`, and `Scroll` (`TextField` uses `Value` rather than `TextPattern`; secure fields reject `Value` reads; read-only `ComboBox` exposes `Value` without `SetText`; `Tree`/`TreeItem` expose independent `Invoke` and `SelectionItem`; `SplitLayout` uses separator control type; `PlatformView` bridges its child HWND/fragment root). Off-thread UIA reads query the retained `SemanticFrame`; actions marshal to the HWND thread.
- **macOS**: AppKit retains `NSAccessibilityElement` children with roles (`Tree`/`TreeItem` -> outline/row, `SplitLayout` -> splitter), mixed checked state, diffed structure/title/value/focus notifications, and `NSView` `PlatformView` substitution. Keyboard focus stays distinct from the VoiceOver cursor; all calls run on the main thread while `NSTextInputClient` owns IME.
- **Android**: `HuxerUIView` exposes virtual descendants via `AccessibilityNodeProvider`, decoding a versioned binary snapshot on revision change into immutable Java nodes so read queries avoid JNI and actions return through `PerformSemanticAction()` on the UI thread. Root maps to `HOST_VIEW_ID` and non-root IDs map 1:1 to positive 32-bit virtual IDs (rejecting `jint` overflow); custom action IDs map to provider-local IDs. `PlatformView`s insert their real `PlatformViewContainer` in sibling order and claim touch exploration; `SplitLayout` maps to adjustable `SeekBar`; `Tree` maps to expandable list with `ACTION_SELECT`/`ACTION_CLEAR_SELECTION` -> `SetSelected`.
- **iOS**: `HuxerUIView` (`UIAccessibilityContainer`, non-element, non-text-input) retains private UIKit elements by `SemanticNodeId`, uses minimal structural containers (`ScrollView` stays transparent), maps traits (toggle trait or button+checked fallback; adjustable for `Slider`/`SplitLayout`; nested containers and VoiceOver custom actions for `Tree`/`TreeItem`), substitutes `PlatformView` `UIView`s (committing PlatformViews before accessibility and paint), and exposes the private `UITextInput` proxy via `accessibilityTextInputResponder` on iOS 18.1+ only when focused. VoiceOver focus stays UIKit-owned; layout, page-scroll, and live-region notifications diff committed frames conservatively.
- **HarmonyOS**: The XComponent exposes the committed `SemanticFrame` through an ArkUI accessibility provider. ArkUI adds the host offset to local pixel bounds and exposes embedded PlatformViews as separate subtrees subject to modal visibility. The provider keeps screen-reader focus separate from input focus and omits secure text and selection. Binder callbacks dispatch to the application thread and cancel pending work on timeout or detachment. ArkUI has no dedicated action for absolute range assignment, dismissal, or custom actions.
- **Linux and Web**: Do not project `SemanticFrame` into AT-SPI or semantic DOM (outside backend scope). Web excludes its Canvas and hidden input elements from browser accessibility while DOM `PlatformView`s retain native browser accessibility.

Semantic tree construction and action dispatch run on the application thread without calling platform accessibility APIs during `BuildFrame()`. Semantic dirtiness is tracked separately from paint dirtiness (`InvalidateSemantics()` does not imply paint or layout invalidation), and platform actions arriving during frame construction are queued or marshaled so they cannot re-enter `BuildFrame()`.
