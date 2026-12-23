# Gestures and Drag-and-Drop

Use recognizers in `<huxerui/gesture.h>` instead of building gesture state machines from raw pointer events. Use `.OnClick(...)` for ordinary activation (also covers keyboard and accessibility).

## Typed gestures

- `MultiTapGesture`: emits `MultiTapEvents::Recognized` after configured tap count.
- `LongPressGesture`: emits `LongPressEvents::Started`, `Ended`, `Canceled`.
- `DragGesture`: emits `DragEvents::Started`, `Changed`, `Ended`, `Canceled`; optional axis, distance, or positive `minimum_press_duration` (press-then-drag inside scroll views).
- `TransformGesture`: emits `TransformEvents::Started`, `Changed`, `Ended`, `Canceled` for both 2+ compatible touch/pointer contacts and desktop trackpad pinch/rotation gestures (do not add platform-specific trackpad monitors when `TransformGesture` fits).

Coordinates are logical pixels; local coordinates use the transform captured at recognition start. Always handle `Canceled` to clean up accepted state. Do not combine raw pointer handling with a built-in recognizer on the same physical operation, or combine `DragGesture` and `DragSource` on one node. Thresholds default to platform `GestureSettings`; override per gesture only when needed. All built-in gestures, Click, scrolling, and retained pointer behavior share one `PointerSession` ownership model (one accepted recognizer cancels competitors and raw delivery).

## Pointer events and context menus

`PointerEvent` fields: `type` (`Down`, `Move`, `Up`, `Cancel`), `pointer_id`, window-logical `position`, `device_kind` (`Mouse`, `Touch`, `Pen`, `Trackpad`), `changed_button`, `pressed_buttons`, `modifiers` (`KeyModifiers`), plus `IsButtonPressed(mask)`. `PointerButton` flags (`Primary`, `Secondary`, `Middle`, `Back`, `Forward`) follow system roles, not physical left/right. Raw events carry no click count (use `MultiTapGesture`).

- `ViewEvents::Pointer`: void notification on the deepest eligible raw target; no capture, bubbling, or ownership. Receives `Cancel` if another recognizer accepts after `Down`. Built-in Click/selection/gestures/scroll recognize only unchorded `Primary`; `Middle`/`Back`/`Forward` stay available to raw `Pointer` and `PointerIntercept`.
- `ViewEvents::ScrollInput` receives a `const ScrollInputEvent&` before nested scrolling. Return `true` to consume both axes. `Wheel` updates hit-test independently. `Gesture` and any following system `Momentum` retain their initial target across phases. Use `event.kind` and `event.phase` instead of guessing the device from delta size.
- `ViewEvents::BackRequested` (`Event<void()>`) handles platform Back requests on focused subtrees.
- `ViewEvents::ContextMenuRequested(Point)`: invoked on unchorded `Secondary` release (window-logical position) or Context Menu key / Shift+F10 (nearest enabled binding on focused route, View center). Binding presence claims the request. `PlatformView` keeps native context menus; Web keeps the browser menu outside bound HuxerUI content.

```cpp
return std::move(content).On<ViewEvents::ContextMenuRequested>([menu](Point position) {
  menu.ShowAt(position, {MenuItem("Refresh", Refresh)});
});
```

## Hover and pointer cursors

Bind `ViewEvents::Hover(const HoverEvent&)` for mouse/pen presence (`HoverEventType::Enter`/`Move`/`Leave`, local `position`, window-logical `window_position`):

- Touch produces no Hover; disabled Views are eligible; nested bound Views each get independent containment (no bubbling); hover-only overlays are not pointer targets; `PlatformView` owns native hover.
- Duplicate positions skip `Move`; geometry changes may emit `Enter`/`Leave` under a stationary pointer. For hover delays, restart a lifecycle-bound `TaskHandle` with `Delay(...)` (resumes on UI thread).

### Pointer cursors

Attach `.With(PointerCursor(PointerCursorKind::...))` (property modifier) to the narrowest region: deepest declaration wins (`PointerCursorKind::Default` stops ancestor inheritance), disabled Views are eligible, `State`-driven updates apply even while stationary, `PlatformView` owns its cursor, and platforms without pointer cursors may ignore it.

## Pointer interception

Bind `ViewEvents::PointerIntercept` (`Event<bool(const PointerEvent&)>`) only for synchronous ownership decisions driven by pointer updates (use `LongPressGesture` or delayed `DragGesture` for stationary deadlines):

- Evaluated deepest-to-root; first `true` becomes sole `PointerSession` owner, cancels any active raw target, and receives subsequent `Move`/`Up`/`Cancel` outside its bounds (later return values ignored).
- Compatible recomposition keeps ownership on the mounted View. May continue owning multi-button chords (adding a button cancels standard recognizers). `PlatformView` ownership is decided at initial `Down` and never transfers across the native boundary.

## Multi-pointer transform and drag velocity

`TransformEvent` delivers incremental values (`pan` delta, multiplicative `scale` with identity `1.0F`, clockwise radian `rotation`, `centroid`, `window_centroid`, `pointer_count`, `device_kind`). Accumulate in app state (`offset += event.pan`, `scale *= event.scale`, `angle += event.rotation`); `Point` supports `+`, `-`, `*`, `/` and compound forms. Multi-pointer count changes can emit identity `Changed` rebasing events; desktop trackpad pinch/rotation reports `device_kind == PointerDeviceKind::Trackpad` and `pointer_count == 0`.

`DragEvent` provides origin, local/window positions, `delta`, `translation`, and recent `velocity` (logical px/s)—feed terminal velocity into retained motion (there is no separate fling gesture).

## Typed in-process drag-and-drop

- Attach `DragSource(payload[, preview_factory])` (uses `DragGesture`; preview renders in a non-interactive layer; call `.Scope(DragDropScope::Application)` to allow cross-window mouse drops inside the same app, default `DragDropScope::Window`) and bind `DragSourceEvents::Ended(DragDropResult)` (`dropped`, `dropped_externally`, `released_outside_application`) / `Canceled`.
- Attach `DropTarget::Accepts<T>([predicate])` (exact unqualified `T`; quick side-effect-free predicate; call `.Scope(DragDropScope::Application)` to receive cross-window drags) and bind `DropEvents<T>::Entered`, `Moved`, `Exited`, `Dropped`. Mutate app state in `Dropped` (payload reference is borrowed for the callback only).
- Compatible targets inside scrollables enable edge auto-scroll. Typed payloads stay in the app and target HuxerUI nodes. Provide keyboard/semantic alternatives for essential actions.

## External content

- Use `DragSource::FromContent(item)` to publish one `TransferItem` and keep the same value for a typed `DropTarget::Accepts<TransferItem>()`. Use `DragSource(id).OfferContent(item)` for a private typed payload. The last `OfferContent` or `OfferFiles` wins. Local typed routing takes precedence.
- Attach `ContentDropTarget::Accepts()` for plain text and HTML, or `ContentDropTarget::Accepts({.formats = {.image = true}, .allows_multiple = false})` for one image. Explicit `TransferFormats` select only requested fields. Each item must have at least one of them. Use `uri` for a link and file APIs for paths and provider grants.
- Bind `ContentDropEvents::Dropped` with `(const std::vector<TransferItem>&, const ExternalDropEvent&)`. Copy retained values and check optionals. Hover and failure signatures match the [file events](#external-file-reception) below. Validate external links and HTML before use.
- For mixed offers, the deepest eligible target wins, then the last eligible modifier on that node. Never count on delivery to both targets or on retry after failure. Keep hover predicates synchronous and free of I/O.
- Supply plain text alongside HTML on Android. Cross-app drags require Android 24+. Web drag-out supports text, HTML, links and browser-permitted UTF-8 custom strings. Accept image data only when actually offered. Keep a paste alternative.

## Offering files to other apps

- Use `DragSource::FromFiles(files)` to offer copies of existing files or folders. The local target accepts the exact vector type, such as `DropTarget::Accepts<std::vector<FileReference>>()`. Use `DragSource(id).OfferFiles(files)` to keep an independent typed payload. Plain typed drags never publish files.
- Pass a nonempty vector of one kind, `File`, `FileReference`, or `FilePromise`. For a generated file, provide a single `name`, optional `mime_type`, and `write(File destination) -> Task<IoResult<void>>`. Capture durable input, write asynchronously on demand and close before success. Requests can outlive the source view. Never retain the path.
- `dropped_externally` reports host acceptance only. Keep the original. Offer a save action when sharing is unavailable, especially on Web and Android 23. Android 24+ requires transferable URI grants for document folders and supports only tree roots. Other hosts need paths for existing entries.

## External file reception

Use `FileDropTarget` (`<huxerui/external_drop.h>`) for files and directories dragged from other apps.

- Attach `.With(FileDropTarget::Accepts(options[, predicate]))` and bind `FileDropEvents::{Entered, Moved, Exited, Dropped, Failed}`—every callback receives a trailing `const ExternalDropEvent&` (`position`, `window_position`):
  - `Entered` / `Moved` / `Exited`: `(const ExternalDropOffer&, const ExternalDropEvent&)`
  - `Dropped`: `(const std::vector<FileReference>&, const ExternalDropEvent&)`
  - `Failed`: `(const IoError&, const ExternalDropEvent&)`
- `FileDropOptions::entry_type` defaults to `FileType::File`. Use `.entry_type = FileType::Directory` for folders alone or `.entry_type = std::nullopt` for mixed drops. Inspect `FileReference::Type()` and enumerate folders on demand with `ListChildrenAsync()`.
- The whole batch must match. `allows_multiple = false` permits one top-level entry. `extensions` and `content_types` are alternatives for top-level files only. Omit both on directory-only targets. Descendants need their own application-side filtering.
- Optional predicate receives `ExternalDropOffer` (`item_count`, `content_types`; provisional, quick, no I/O or permission calls).
- Physical drop emits `Exited` before deferred `Dropped` or `Failed`; copy `FileReference`s to retain access. Unmount cancels pending delivery; coordinates reflect the physical drop point.
- Copy-only, read-only references (see [resources-files-network.md](resources-files-network.md#references-and-local-paths)). `PlatformView` owns its drops. Android requires API 24 and a host lease (`HuxerUIActivity` wires it; custom hosts use `HuxerUIView.setFileDropPermissionRequester`). Keep a `FilePicker` fallback, especially `OpenDirectoryAsync()` when a source cannot grant continued access to a directory.
