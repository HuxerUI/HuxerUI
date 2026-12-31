# Web Platform Design

This document defines the Emscripten/WebAssembly backend: startup, Canvas-session ownership, rendering, `ExternalTexture`, text layout, input, browser IME, resources, `PlatformModule`, `PlatformView`, and threading.

## Ownership and startup

| Layer | Responsibility |
|---|---|
| WebRuntime | Shared services, factory catalog, event-loop dispatch, timers, resources, clipboard |
| WebUiWindow | Per-host composition, layout, focus, interaction, frame requests, text input, `RenderScene`, damage |
| JavaScript session | DOM observers and listeners for one mounted host, addressed by validated numeric session ID |
| WebRenderer | `RenderScene` traversal, Canvas 2D state, damage replay, path/text/image caches |
| `web::VideoFrameTexture` | Main-thread WebCodecs `VideoFrame` validation, cloning, latest-frame ownership, finish state |
| WebPlatformViews | DOM factory lifecycle, Canvas slices, placement, stacking order, hit arbitration, focus sync |
| WebTextLayout / WebTextInput | Canvas text measurement/snapshots; hidden DOM input proxy and command translation |
| BrowserNavigationStack | Route-codec binding, canonical URL sync, and History feedback suppression |

One WebAssembly module owns one `WebRuntime` for the static `Application` declaration (no desktop `main()`) and one `WebUiWindow` per mounted host element. Because Browser History is document-global, at most one mounted `BrowserNavigationStack` may synchronize URLs; mounting a second is rejected. Browser objects never enter shared headers, `ViewSpec`, `MountedNode`, `PaintCommand`, or application state, and JS never holds raw C++ pointers as handles.

The HTML shell renders a sibling splash overlay outside the empty mount host and passes a stable `huxeruiStorageKey` to `createHuxerUIApp` (host configuration outside `AppOptions`). Startup runs in order: instantiate the Emscripten module, mount/restore IDBFS, create data/cache/temp directories, and preload resources; await `document.fonts.ready`; initialize `WebRuntime`, create an isolated composition root and base Canvas inside an empty target `HTMLElement`, and attach `WebUiWindow`; register JS observers/listeners; apply initial CSS-pixel viewport and `ResourceConfiguration`; request the first frame; fade out and remove the splash overlay after the initial animation frame (or mark the overlay failed if loading or mounting throws).

Explicit session disposal cancels animation frames, removes DOM listeners, PlatformViews, Canvas slices, composition root, and hidden inputs, clears renderer caches, ends active text input, retires `WebUiWindow`, and invalidates the session ID while keeping `WebRuntime` until shutdown. A disconnected root stops presenting without destroying application state; replacing a host requires disposal and remount.

`EMSCRIPTEN` selects `cmake/platform/Web.cmake` before other platform branches, linking the framework statically (Emscripten shared/dynamic module modes are unsupported) while running host tools (`hcg`, `hrc`) on the development host.

## Viewport, scheduling, and Canvas rendering

Logical coordinates map 1:1 to CSS pixels; each Canvas backing bitmap uses rounded CSS dimensions multiplied by `devicePixelRatio` (also published to `ResourceConfiguration::display_scale`). `ResizeObserver`, a resolution media query, and window resize listeners rebuild Canvas backing bitmaps, update resource configuration, restore baseline Canvas transform/clip after resize reset, and trigger full repaint.

`WebUiWindow::Now()` reads the browser monotonic performance clock in seconds. `RequestFrameAt()` coalesces immediate frames into one `requestAnimationFrame` and arms a browser timer for future deadlines (requesting RAF when due rather than painting outside the render phase). Document visibility restoration schedules a frame advancing monotonic animations to current time.

`WebRenderer` traverses `RenderScene` in C++ and translates every `PaintCommand` directly to Canvas 2D with balanced save/restore. Partial damage rounds regions outward to device pixels for clearing, background fill, and one compound clip before a single logical scene traversal; full damage clears and replays the surface. Exact offscreen group-opacity compositing is unsupported.

Image decoding is asynchronous: `WebRenderer` copies encoded bytes out of movable WebAssembly memory before creating an `ImageBitmap`, skips drawing until decoded, stores completed bitmaps in a 64 MiB LRU cache (validating session and requesting repaint on completion), and retries failures at bounded delays up to three attempts within a count-bounded negative cache.

## ExternalTexture

Web libraries include `<huxerui/web/external_texture.h>` and construct `web::VideoFrameTexture` with an immutable logical intrinsic size, passed to `Image` as `std::shared_ptr<ExternalTexture>`. `Publish()` accepts an open WebCodecs `VideoFrame` and synchronously clones it so callers may close their original immediately; newer publications close and replace the pending clone (zero-copy is not guaranteed), and `Finish()` idempotently closes publication while preserving the last frame. Because `emscripten::val` is thread-affine, all `VideoFrameTexture` operations are browser-main-thread only.

Canvas2D and WebGL2 producers share `VideoFrameTexture` (WebGL snapshots its Canvas into a `VideoFrame` inside the drawing callback before buffer discard, without `readPixels()`; raw `WebGLTexture` and `GPUTexture` handles are unsupported). At each animation-frame commit, `WebRenderer` advances one acquisition epoch shared across all Canvas slices in a `RenderComposition` (preventing split-frame tearing around PlatformViews), drops caches for inactive textures, clones the latest mailbox frame once per epoch, and maps logical source rectangles through `VideoFrame.displayWidth` and `displayHeight`.

## Text layout and drawing

`WebTextLayout` implements the synchronous `TextLayoutBackend` contract using one renderer-owned Canvas measurement context, materializing immutable C++ snapshots with UTF-16 offsets, line records, `Intl.Segmenter` grapheme boundaries, and shaped-prefix advances. Paragraph drawing caches layouts up to 256 entries and ~8 MiB keyed by text, effective font ranges, layout options, and logical width (paint-only changes reuse geometry; secure editing uses an uncached layout). Custom font load completion clears caches and invalidates geometry ([Text Platform Caches](text.md#platform-caches)).

Web uses this Canvas fallback without a dedicated paragraph engine: it supports attributed styles, wrapping, links, whole-paragraph direction, and basic selection, but does not match native engines for mixed bidirectional layout, full Unicode line breaking, cross-style ligatures, or cross-run contextual shaping.

## Pointer, wheel, keyboard, and clipboard

Pointer Events provide mouse, touch, and pen input (pressure, timestamp, and pointer modifiers are outside the shared `PointerEvent` contract). Accepted pointer down captures the pointer to the composition root, and pointer cancel maps to shared Cancel. `PointerCursorKind` sets the composition root's CSS cursor, while DOM PlatformView containers reset `cursor: auto`.

Wheel deltas normalize pixel, line, and page units into logical pixels; `preventDefault()` runs only when `Runtime` reports consumption. The composition root uses `touch-action: none` (embedded-page touch handoff and browser-managed touch panning inside scrollable PlatformViews are unsupported).

Keyboard events on the focusable composition root (and non-composing keys on the active hidden input control, without inferred character text) map browser `code`, repeat, and modifiers to `KeyEvent` and control `preventDefault()` from `Runtime`'s consumption result. A PlatformView subtree owns keys until Tab reaches its boundary, returning traversal to `Runtime`.

`KeyModifiers::Primary()` reads `navigator.userAgentData.platform` when available and falls back to `navigator.platform`. Apple hosts select Meta (Command). Other or unidentified hosts select Control. The adapter forwards the actual modifier flags unchanged.

`WebRuntime` provides async `PlatformClipboard` through `Task`, initiating browser clipboard access during the triggering user gesture (requires a secure context; synchronous clipboard service calls are unavailable; trusted copy/cut/paste events on the hidden input handle browser-managed text editing).

## Browser text input and IME

`WebTextInput` lazily creates and reuses one visually hidden, focusable DOM `input` and one `textarea` across single-line and multiline sessions, mapping `TextInputConfiguration` to `type`, `inputmode`, `enterkeyhint`, `autocapitalize`, and `autocomplete` (read-only fields never start an editable session). The active control is positioned near `Runtime`'s caret geometry for IME candidate windows and refreshed on state or geometry changes.

`input`, selection, and composition events translate into ordered `TextInputCommandBatch` values resynchronized against the controlled value without double-applying text. `WebTextInput` tags sessions with a session ID and restart token so deferred callbacks from disposed or restarted sessions are ignored. Touch scrolling over a `TextField` does not focus the hidden input; on confirmed tap, `Runtime` starts the session synchronously inside the trusted pointer event so mobile keyboards open on the first tap.

## Resources, PlatformModule, and PlatformView

The ES module preloads resources into the virtual filesystem before `Runtime` creation ([Resources](resources.md#runtime-resource-ownership)), samples initial locale from `navigator.language`, and manages IDBFS/MEMFS application storage as defined in [Files and Application Storage](files.md#web-application-storage).

`PlatformModule` libraries register a direct C++ factory or `web::JavaScriptPlatformModuleFactory<Module, Options>` inside `AppOptions::application_hooks`. Data crosses the JS boundary as immutable HUXP `Module.HuxerUI.PlatformPayload` values (no callbacks, promises, or DOM objects). Platform results and events always invoke typed application callbacks asynchronously after stack unwind, and closing an instance invalidates pending calls and event routes.

`PlatformView` libraries register a direct C++ factory or `web::JavaScriptPlatformViewFactory<Properties, Controller>` returning a detached `HTMLElement` plus `dispose`, optional `update`, and optional `invoke`. `WebPlatformViews` places the base Canvas, additional transparent Canvas slices, and clipped PlatformView containers as absolutely positioned siblings inside one isolated CSS stacking context matching committed `RenderComposition` order (DOM updates happen only on commit; scenes without PlatformViews keep one Canvas). Capture-phase pointer hit-testing asks `Runtime` for the topmost target so transparent slices never block PlatformView input. Supported geometry covers axis-aligned bounds, translation, rectangular overflow clipping, visibility, and sibling ordering; browser top-layer APIs and stacking-context escapes are unsupported.

## Accessibility, threading, and failures

`UiWindow` still produces `SemanticFrame` ([Semantics](semantics.md)), but Web does not project it into semantic DOM. Canvas and hidden text-input elements are excluded from browser accessibility, while DOM PlatformViews retain native browser accessibility.

The Web backend is strictly single-threaded on the browser main thread (no Emscripten pthreads, `SharedArrayBuffer`, or `OffscreenCanvas`). C++ exceptions never cross into JavaScript: exported entry points catch failures and preserve HuxerUI diagnostics—mount rejects, fatal session dispatch disposes the failed session, text-input errors stay contained, and stale session IDs are ignored. `QueryProcessMetrics()` returns empty.
