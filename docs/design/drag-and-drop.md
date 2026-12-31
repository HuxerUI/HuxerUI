# Drag and Drop

`PointerSession` owns typed transfers and can publish a separate system offer. Incoming drags follow the host drop lifecycle and deliver a batch of `FileReference` or `TransferItem` values. For underlying pointer arbitration, see [Gesture Recognition and Arbitration](gestures.md); for scroll transactions, see [Scrolling](scrolling.md); for Layer policies, see [Windowing](windowing.md); for file capabilities, see [Files](files.md).

## Typed in-process drag-and-drop

Public declarations live in [gesture.h](../../include/huxerui/gesture.h): `DragSource`, `DropTarget`, `DragDropScope`, `DropEvent`, `DragDropResult`, `DragSourceEvents`, and `DropEvents<T>`.

`DragSource` is a retained modifier taking an immutable payload value, an optional `std::function<View()>` preview factory, and an optional `DragGesture` configuration. Payloads store as their unqualified value type behind shared immutable ownership (`std::type_index` plus `std::shared_ptr<const void>`), supporting move-only rvalues across View copies. `DropTarget::Accepts<T>([predicate])` matches one exact unqualified non-reference `T` and emits `DropEvents<T>::Entered`, `Moved`, `Exited`, and `Dropped` with `const T&` valid for the callback duration. Target predicates run synchronously during target selection and must be fast and side-effect-free.

```cpp
struct CardTransfer {
  std::uint64_t id = 0;
};

return Row {
  CardView(card)
      .With(DragSource(CardTransfer{card.id}, [card] { return CardPreview(card); })),
  Column {
    Text("Drop here"),
  }
      .With(DropTarget::Accepts<CardTransfer>([column](const CardTransfer& t) {
        return column.CanAccept(t.id);
      }))
      .On<DropEvents<CardTransfer>::Dropped>([=](const CardTransfer& t, const DropEvent&) {
        MoveCard(t.id, column.id);
      }),
};
```

Reorder interactions inside scrollable content typically set `DragGesture::minimum_press_duration` so scrolling can win immediate drags. Do not attach both `DragSource` and `DragGesture` to the same node to observe one physical gesture.

### Session ownership and application scope

`DragSource` contributes a recognizer to the ordered `PointerSession` recognition list, sharing `DragGesture`'s threshold, deadline, movement, and velocity tracking. On acceptance, `PointerSession` stays sole owner and attaches a private `DragDropSession` holding the frozen source snapshot (payload, gesture config, preview factory, source handle, captured source `Environment`), current target handle, preview `LayerId`, and latest `DragEvent`. Independent `PointerSession`s may run concurrent transfers.

Setting `DragSource::Scope(DragDropScope::Application)` allows primary-button mouse drags to cross windows sharing the same `Runtime` when the receiving `DropTarget` also opts into `Application` scope (same-window drops match either scope). Platforms or pointer devices without cross-window transport stay window-local. Cross-window transport carries one local session ID; the receiver evaluates its own hit route, target declarations, edge scrolling, and receiver-local drop coordinates while mounting the preview with the captured source `Environment`. Closing a receiver clears only that receiver; closing the source cancels the session. On AppKit, completion without an explicit cancellation reason reports an unsuccessful `Ended` event. `DragDropResult::released_outside_application` is `true` only when no drop committed and the platform confirms primary-button release outside the application's windows (Windows checks visible non-minimized application windows including window chrome).

### Target selection, reconciliation, and event order

While the source hit route is frozen at recognition for source-local `DragEvent` coordinates, drop targets resolve from the current committed visual tree at each window position so moving, scrolling, mounting, or changing predicates take effect live. Resolution checks the topmost HuxerUI `Layer` before the application tree, excludes the preview Layer, and walks deepest node to root with reverse modifier order on each node. A target is eligible when it participates in layout, accepts pointer events, is enabled, has an invertible presentation transform, contains the pointer under active clips, matches exact `T`, and passes its predicate. At most one target is active at a time; rejected targets allow ancestor fallback.

Compatible source updates apply only to subsequent drags while resolving handlers from the current mounted source node. Compatible target updates refresh type, predicate, and dispatch without replacing the `NodeExtension`; an already-entered target retains its admitting typed dispatch through `Exited` so a type change cannot reinterpret an active payload. After reconciliation, `UiWindow` revalidates active sources (invalid source cancels) and targets (invalid target emits `Exited` if still mounted, allowing reselection).

All ownership, target, preview, and terminal transitions commit before invoking application callbacks:

- **Accept**: record owner -> cancel competing recognizers and raw target -> create `DragDropSession` and preview -> source `Started` -> target `Entered` (if eligible).
- **Move**: update preview placement -> source `Changed` -> old target `Exited` (if changed) -> new target `Entered` or current target `Moved`.
- **Up**: commit terminal state and close preview -> if target eligible, target `Dropped` (no `Exited`), then source `Ended(dropped = true)`; otherwise emit `Exited` if an active target became ineligible, then source `Ended(dropped = false)`.
- **Cancel / invalid source / device loss / retirement**: commit cancellation and close preview -> current target `Exited` -> source `Canceled`.

### Preview Layer, auto-scroll, and error handling

The preview factory composes inside a dedicated Layer scope with the captured source `Environment` at `Notification` level (below `System`-level `DebugOverlay`), with `PassThrough` pointer policy (excluding it from target hit testing), no focus trap, and hidden semantics. The initial grab point converts to a window-space offset and updates via internal `Positioned` placement without viewport clamping or recomposition on move.

Nested auto-scroll activates only when a compatible target exists along the relevant scroll route and the pointer enters a viewport edge band. Velocity scales continuously with edge penetration and consumes deepest-to-ancestor along the current hit route through the scroll-activity path without creating a `ScrollController`, starting fling momentum, or disabling under reduced motion. Target selection reruns after each consumed scroll frame, and frame requests stop as soon as the pointer exits the edge band or every container reaches its boundary.

`PlatformView` arbitration is unchanged at `Down`, and `PlatformView` is not a `DropTarget`. Drag-and-drop modifiers synthesize no accessibility actions; applications must provide semantic actions or keyboard alternatives for essential operations. An escaping predicate or handler exception quarantines the `PointerSession`, closes the preview, runs single-pass cancellation without masking the original exception, and rethrows.

Implementation lives across [gesture.h](../../include/huxerui/gesture.h), `src/runtime/gesture.cpp`, `src/runtime/gesture_internal.h`, and `src/runtime/runtime_pointer_interaction.cpp`, discovered through private `NodeExtension` capabilities with no concrete component branches in `UiWindow`.

## Outgoing offers

An immutable offer holds either one [TransferItem](../../include/huxerui/transfer.h) or a file batch. `FromContent` shares ownership of the item with the typed payload. `OfferContent` replaces only the host representation. The clipboard and drag adapters reuse the same validation and representation codecs. No system clipboard mutation is involved.

Windows publishes OLE data backed by duplicated global blocks. AppKit writes one pasteboard item and UIKit registers item provider representations. GTK combines providers into a single selection. Android uses one ClipData item. Binary streams share a grantable content URI, so a simultaneous link travels as a typed URI-list stream. Web enables browser drag recognition only on eligible pending sources and populates DataTransfer synchronously during dragstart. The browser owns completion. Only an explicit copy result confirms an external drop.

[Dragging files out](../guide/files.md#dragging-files-out) uses the existing source recognizer and `WindowDrag` transport. `FromFiles` aliases the immutable entry vector as the typed payload. `OfferFiles` retains a separate batch. No host receives the typed payload. Local sessions use their original typed route, including the source and target scope checks. A committed local drop wins over the host's subsequent copy notification.

The source freezes entries at recognition. UIKit can lift a pending or recognized touch into the same session. Once the host takes ownership, its terminal event completes the drag even if touch delivery was canceled. Failure to start transport leaves the local route available.

`FilePromiseWriter` posts requests to the application task scope so a view can unmount during an export. AppKit supplies each destination directly. Other hosts share one lazy staging file per item across concurrent reads, including a cached failure. Cancellation or failure releases waiting readers. Only SDK-created staging directories are removed by the writer.

Windows advertises paths through `CF_HDROP` or descriptors and indexed file streams through OLE. A synchronous stream request pumps only application task messages while waiting. Linux publishes a GDK file list or generates a URI list on demand. UIKit retains item providers. Android publishes read-only URIs and permits waiting for a writer only off the UI thread. Windows and Android bound synchronous waits to five minutes. Linux retains staged URIs for five minutes after delivery and Android retains accepted publications for five minutes after the drag ends to allow delayed opens.

HarmonyOS publishes a UDMF record per item through an ArkUI drag action. During a promised file drag, HuxerUI disables data prefetch on its own drop nodes so a typed drop cannot invoke the writer. The system loader waits off the application thread for up to five minutes per batch. Accepted exports retain their staging files for five minutes after the drag ends.

## External drops

[External drop targets](../../include/huxerui/external_drop.h) receive [content](../guide/components.md#dragging-content-between-applications) or [files and directories](../guide/files.md#receiving-dropped-files).

### Routing, validation, and deferred delivery

`FileDropTarget` and `ContentDropTarget` expose one private `NodeExtension` capability with different filters. `UiWindow` forwards normalized host drag input in window DIPs to `ExternalDropReceiver`, which selects one target along the committed pointer hit route (deepest node first, reverse modifier order on a node), respecting Layer order, clipping, enabled state, and presentation transforms. Coordinates convert to target-local DIPs without fabricating a pointer ID. `PlatformView` regions keep native ownership rather than falling through to an ancestor target.

External drag hover is not a `PointerSession` (no HuxerUI source, gesture recognition, capture, or preview); it shares only route traversal and edge auto-scroll (deepest-to-ancestor under `ScrollSource::DragDrop`, no momentum). Stationary hover re-evaluates after layout and scrolling.

Hover rejects only offers known ineligible from advertised metadata. `Entered`, `Moved`, and `Exited` cover hover only; every entered target receives `Exited` when hover ends, including at physical drop, unless its mounted identity has disappeared.

At physical drop, `ExternalDropReceiver` freezes the selected extension identity, target-local and window coordinates, and acceptance options before ending hover and auto-scroll. The adapter captures native access synchronously within the host callback. Content preparation reads the requested representations and preserves item boundaries. Every item must supply at least one selected representation. A single GTK URI list can describe files or web links. For that offer only, freeze one candidate of each kind before reading the list once. Resolution never repeats hit testing. Failure never starts a second read.

File preparation retains `FileReference` values asynchronously when required. Final validation checks the nonempty batch against the frozen count and entry type, then applies suffix and MIME filters to top-level files only. It never enumerates directories or retargets a rejected drop to an ancestor. A file-only target reports `IsDirectory` for a directory, a directory-only target reports `NotDirectory` for an ordinary file, and other kinds, count violations and filter mismatches report `Unsupported`. Completion is always deferred to the UI thread—even when native preparation finishes synchronously—and emits either `Dropped` (`std::vector<FileReference>`) or `Failed` (`IoError`), never both.

One host surface holds at most one active hover session alongside multiple concurrent pending deliveries; a newer hover or drop never cancels an older accepted delivery. Compatible recomposition keeps pending deliveries using current event bindings and the options frozen at drop; post-drop hover-eligibility changes do not reject accepted deliveries. Unmounting, incompatible replacement, or `UiWindow` retirement cancels pending deliveries without invoking stale handlers. State commits before callbacks, and exceptions cannot escape native callback boundaries.

### Native access

Host adapters negotiate `Copy` only. File targets use the existing [file backends](files.md) to create read-only references in source order. Children retain the access owner independently of the parent reference. Preparation fails as a unit if any entry cannot be retained. Later I/O remains subject to the provider and the lifetime of the grant.

- **Windows** registers an OLE `IDropTarget` per host `HWND` and captures paths from `CF_HDROP`. The file worker determines each entry's type.
- **macOS** captures access to AppKit file URLs before returning from the drag callback and retains it through the shared reference backend.
- **Linux** reads a GTK file list asynchronously and requires a local path for every entry. The drop controller finishes each accepted native operation once.
- **Android (API 24+)** shares one temporary grant per batch, bounded by the granting `Activity`. `HuxerUIActivity` wires it automatically. Embedded hosts configure `HuxerUIView.setFileDropPermissionRequester` to return an `AutoCloseable` lease and clear it during teardown. Directories require a readable document tree. A grant limited to one directory document may cover its listing URI while excluding the child documents.
- **HarmonyOS** captures UDMF data during the ArkUI drop callback and decodes requested content on a worker. File drops stay pending while the host opens the granted files or folders. The receiver retains read-only descriptors without persisting the grant.
- **iOS** requests in-place access to folders. A provider's temporary directory disappears after its callback, so the receiver rejects it with `Unsupported`. Temporary ordinary files are copied into reference-owned storage before the callback returns.
- **Web** captures file snapshots and requests directory handles synchronously inside the drop event, then resolves the batch asynchronously. A directory requires a readable `FileSystemDirectoryHandle`. Browsers without `getAsFileSystemHandle()` can still deliver identifiable ordinary files.
