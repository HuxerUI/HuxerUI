# Offscreen Rendering

Offscreen rendering mounts an ordinary HuxerUI component without opening a system window, replays recorded paint, and captures mounted content. [Issue #211](https://github.com/HuxerUI/HuxerUI/issues/211)

## Rendering operations

| Caller wants to… | Entry point | What determines the output |
| --- | --- | --- |
| Render a new component once or keep it live | `ApplicationHandle::CreateOffscreenSession()` mounts the component. `OffscreenSession::RenderBitmap()` renders the current frame. | A new mounted tree with its own state and layers. Resizing the viewport can reflow text. Changing only the export scale preserves layout. |
| Render a report preview | `TextMeasurer::Create()` prepares text. `PaintSequence::RenderBitmap()` replays a finished recording into a bitmap. | Caller-supplied page geometry and recorded commands. A prepared paragraph keeps the line breaks and baselines used for pagination. |
| Export a mounted chart or card | `WindowHandle::RenderViewBitmap(view, scale = 1.0F)` | The subtree's committed geometry and paint, rendered against transparency. Its backdrop can sample earlier drawing inside the subtree. |
| Capture client content | `WindowHandle::SnapshotAsync()`, optionally cropped by a window-local `Rect` or a `ViewHandle` belonging to that window | The latest committed client frame when the task runs, at its display density. A view selects its visible bounds in that frame, with any overlapping HuxerUI content included. |

A popup overlapping a chart makes the distinction observable. Exporting the chart alone leaves the popup out. Cropping the window to the chart includes the part of the popup that covers it. Window capture ends at the client area and excludes desktop content and system chrome.

## Session ownership and frames

Each session owns a private `UiWindow` backed by the platform's drawing context attached to the application's existing `Runtime` on its application thread. Use `UiWindow::InitializeWindow()` for the root environment, application resources, hooks, and window-scoped services. The component runs through the existing composition, reconciliation, layout, layer, and paint paths. A session has a logical viewport even when there is no system window. Capabilities that require an actual window, such as presenting a system picker, report their usual unavailable outcome. An integration can supply its own text-input endpoint. [Runtime ownership](architecture.md)

Use the runtime's resource configuration and theme by default. A preview supplies its viewport and can override the resource configuration. Wrap the preview root in a theme to override inherited appearance. With a live session, a state change or animation deadline wakes the existing dispatcher. Coalesce wakeups, call `BuildFrame()` when a consumer requests the due frame, consume the resulting `FrameCommit`, and schedule its next deadline after the commit. `SetFrameCallback()` supplies wakeups to a live consumer. A static tree stays idle. Call `RenderBitmap()` on a temporary session to capture the first committed frame and retire the session at the end of the expression. A live consumer can read pixels or consume drawing commands while the frame is valid. Only consumers that need to keep or transmit a frame pay for retaining resources or encoding output.

Sessions participate in Runtime shutdown and are excluded from the count used by `quit_on_last_window_closed`. Retire the mounted tree and pending callbacks before releasing the backend target. A standalone CLI preview owns the Runtime and event loop for the duration of its request. The existing windowless testing host provides structural captures and a virtual clock. Production rendering uses the platform's real fonts and painter. [Windowless UI testing](ui-testing.md)

## Capturing a single frame

Resolve a handle on its owning application thread. For a subtree, select the committed node, render in its own coordinate space, and preserve its transforms, clips, group opacity, descendants, foreground, and effects. For a window crop, select the latest completed commit when the task runs. Intersect the requested bounds with that commit's client viewport and round outward at its display density. A retained image must belong to the selected commit, or the backend must be able to replay that commit in full. A missing or stale drawing target yields `Unavailable`. Raster output follows the existing straight-alpha sRGB `Bitmap` contract.

`RenderScene::root` and its child pointers are valid only until the next frame build or window retirement. Prefer finishing replay before that boundary, or starting a copy of the presented surface while it still belongs to the selected frame. If capture must continue asynchronously, retain the required immutable resources when selecting the frame. A texture producer can publish again before readback completes. Capture must retain the frame used in the selected draw or read the composed surface that already contains it. Looking up the latest texture at completion can mix two frames. Apply the same rule to separately composed platform views.

The transition helper `CaptureRenderSubtree()` rejects platform views and some transition fragments. Its frozen paint copy drops platform placements and the prepared-text lookup. Snapshot code must preserve these when relevant or report the unsupported content. Keep capture-specific retention on the capture path so ordinary presentation does not clone scenes or read back pixels. [Incremental rendering](incremental-rendering.md) · [Platform content](platform-content.md)

The snapshot APIs return `Task<Result<Bitmap, SnapshotError>>`. Synchronous bitmap replay uses the same result type without a task. Distinguish a missing target, frame, or visible area from unsupported content and backend failure. An unmounted handle or a view from another window cannot select replacement content. Unsupported protected surfaces, uncapturable platform views, or a backend unable to associate content with the selected frame must be reported explicitly. A successful bitmap contains all requested content. Use normal task cancellation for pending work and release retained resources on every exit.

## Worker text and paint replay

`TextMeasurer::Create()` provides a window-independent measurer using the platform font backend. On supported native platforms a worker creates, uses, and releases its measurer and layouts on the same thread. Android and Web require the application thread. A running job can finish after its originating window closes while the application remains alive.

`PaintContext::DrawText(Point, const TextLayout&)` retains the prepared layout with its command in `PaintSequence`. `PaintSequence::RenderBitmap()` uses that layout to preserve the line breaks and baselines used during measurement. An export scale changes pixel density while preserving the recorded geometry. [Text and fonts](text.md) · [Canvas and paint](canvas.md)

Lib-Print owns pagination and print jobs. Vector replay into a caller-owned PDF or print target is a separate design.

## Implementation by backend

Recorded sequences, offscreen sessions, and subtree exports share the internal bitmap replay path. Each renderer reuses its command painter and returns an immutable `Bitmap`. Window capture reads the selected commit's client image or replays its complete client scene. Capture and replay return `UnsupportedContent` when the backend cannot include all requested content.

| Backend | Drawing and capture |
| --- | --- |
| Windows | Direct2D renders into a bitmap target, and DirectWrite prepares text on the measurer's creating thread. The window renderer captures its composed scene bitmap. Separately composed platform views are unsupported. |
| Linux | Pango and Cairo can lay out a report and rasterize its pages without a display. GTK client capture uses the mapped widget's paintable and GSK. Separately composed platform views are unsupported. |
| macOS | Core Graphics replays into a bitmap. Client capture replays the selected commit on the main thread using the window background. Separately composed platform views and live textures are unsupported. |
| iOS | Core Graphics replays into a bitmap. UIKit client capture requires a visible attachment and a draw corresponding to the selected commit on the main thread. |
| Android | A detached drawing host uses the existing Java text and Canvas painters on the application thread. Client capture uses the same replay with the window background. Separately composed platform views, live textures, and backdrop are unsupported in client capture. |
| Web | The browser thread uses a detached canvas for replay. Pass decoded bitmaps for synchronous image replay. Client capture reads the synchronously drawn canvas once it is ready, including after a resize. A tainted canvas or separately hosted DOM elements can produce a capture error. |
| HarmonyOS | The HarmonyOS branch has a separate backend using `OH_Drawing_Canvas`. Its offscreen integration is future work. |

## Remote rendering and A2UI

The producer's `OffscreenSession` owns the mounted component, its state, layout, animation, and hit testing. On a HuxerUI receiver, the integration library can provide a `RemoteView` component that displays the session's frames and forwards input to it. The integration owns encoding and transport. Both output modes use the same committed geometry.

| Output | Producer | Receiver |
| --- | --- | --- |
| Pixels | Render the committed frame at the requested density and read pixels when needed. | Display the image in the view's content area. This works for an IDE preview with no HuxerUI renderer. |
| Drawing commands | Encode the committed drawing order, transforms, clips, opacity, and required resources while the scene is valid. This path can skip rasterizing the whole frame. | Replay the commands with the local renderer. Text must preserve the producer's line breaks and glyph positions. |

The command representation must be versioned and identify the resources used by that frame. C++ scene pointers, prepared text layouts, and live texture handles stay in the producing process. For content the receiver cannot replay, the producer can supply pixels when capture preserves the result, or report unsupported content. The wire format is a separate design. [Incremental rendering](incremental-rendering.md)

The host hit-tests `RemoteView`. A touch starting inside the displayed content is mapped back to the producer's logical viewport using the placement and scale of the frame the user saw. After a resize, discard a new press or cancel an active sequence if its viewport can no longer be matched.

`RemoteView` forwards down, move, up, and cancel in order, preserving each contact's pointer ID even when it moves outside the view during an owned gesture. The producer cancels active contacts on detach or disconnect. The session builds a frame when due before dispatching pointer, scroll, or key input through the existing `UiWindow` routes on its application thread. Its existing controls decide whether a touch becomes a click or a scroll. The receiver owns focus within the host application and decides when to forward keys. [Gesture ownership](gestures.md)

For IME, the producer installs a `PlatformTextInput` endpoint with `SetPlatformTextInput()`. The endpoint relays session notifications and logical viewport geometry. Replacing or disconnecting the endpoint retires its input session and keeps view focus. The receiver hosts the system IME and answers synchronous queries from a local context cache. It sends ordered edits to the producer, which applies them with `SendTextInputCommands()` and reads authoritative context with `QueryTextInputContext()`. The query intersects the requested range with the client's available text, preserving complete Unicode scalars and absolute UTF-16 offsets. The integration owns cache synchronization, transport, and secure-text disclosure. [Text input](text-input.md#platform-input-capability)

A CLI consumer could expose `huxerui preview --entry demo::CardPreview --output card.png` and reuse the project's build, resources, code generation, and watch support. The entry is a compiled zero-argument function returning `View`. A wrapper can supply example data.

Remote components have a different ownership boundary. A worker can own component state and callbacks while the host builds ordinary HuxerUI views, performs layout, and handles input, focus, IME, and accessibility. A2UI supplies component and data updates and receives user actions. Both producers can use the same host component mapping. Their host views can also be mounted in an offscreen session for preview. [Issue #201](https://github.com/HuxerUI/HuxerUI/issues/201) · [A2UI overview](https://a2ui.org/concepts/overview/)

Keep composition independent of the output target. A future worker that emits component data should be able to stop before layout and painting, without opening a graphics device. Keep `ViewSpec`, `RenderScene`, callbacks, and prepared glyphs private to their process. Versioned component descriptions, stable component IDs across updates, property validation, bindings, action routing, and discarding late messages after unmount belong to #201. A local render-node ID or bitmap is insufficient to preserve a focused editor across remote updates.

## Validation cases

- Create and resize a stateful session without opening a system window. Compare logical geometry at 1× and 2× bitmap density. Verify a scaled tap and a canceled press, partial wheel consumption, keyboard focus and activation, idle frame reuse, and Runtime shutdown.
- Install, replace, and disconnect an offscreen text-input endpoint while an editor is focused. Verify stale command rejection, composition followed by commit, and a nonzero UTF-16 slice that preserves emoji at its edges.
- Replay a worker-prepared paragraph to a bitmap. Compare line ranges and baselines with mixed Chinese and English, emoji, a bundled font, and a trailing blank line. Run Linux report replay without a display.
- Compare an isolated chart with a client crop under an overlapping popup, a clipped scroll container, and a transition. Check retired handles and incompatible platform content. Exercise texture frames that the client backend can capture without returning a mixed frame.
