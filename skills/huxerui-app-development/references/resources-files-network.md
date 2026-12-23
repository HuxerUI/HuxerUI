# Resources, Clipboard, Files, and Network

## Resources

CMake registers resource roots with `huxerui_add_resources(<target> ROOT resources NAMESPACE app)` → `<app_resources.h>` (`app::images::logo`, `app::raw::config_json`, `app::strings::welcome`; density variants share one ID; raw IDs include sanitized extensions). Libraries use their target-derived namespace and flow into apps via `huxerui_use_library` or `target_link_libraries`. For mcpp resource imports see [cpp-modules-and-mcpp.md](cpp-modules-and-mcpp.md). Never open `resources.bin` directly.

- Put defaults in `strings/`, `images/`, and `raw/`. Append a language tag to the directory for overrides (`strings-pt-BR/`, `images-zh/`, `raw-zh-Hant/`). Every merged key needs a default. Fallback is per key.
- Split strings into UTF-8 `.properties` files in any subdirectory. Keys must be unique per root and locale. Catalog paths never affect IDs. Translations may omit or reorder the default placeholders.
- Match image stems and raw paths across locales. Locale wins before `@2x` or `@3x`. Keep the same logical size across densities within a locale and the same raster or vector kind across locales.
- Pass generated `ImageResource` directly to `Image`, icon props, and `VisualFill`. Prefer SVG + `currentColor` for scalable in-UI icons; use raster density variants for raster art.
- AOT SVG subset: paths/shapes, groups, file-local `defs`/`use` (unique IDs), single-path `userSpaceOnUse` `clipPath`, solid and linear/radial gradients (local inheritance, object-bounds/user-space, `gradientTransform`, stop/paint opacity, pad), transforms, root `preserveAspectRatio`, `currentColor`, static visibility, absolute CSS lengths, full strokes/dashes. Rejected (not approximated): text, scripts, external refs/CSS, non-finite/singular gradient transforms, repeat/reflect gradients, masks, filters, embedded images, animation, font-relative units, fractional group opacity, clip unions.
- Composition reads (only when resolved value is needed): `UseString`, `UseImage`, `UseVectorImage`, `UseRawResource`. Outside composition: `UseService<Resources>()` → `GetString`, `GetImage`, `GetVectorImage`, `GetRawResource`, `Configuration()` on the app thread (unobserved; window callbacks use window config/Locale, app work uses Runtime defaults). Outside a `Runtime` (e.g., tools or standalone tests), open a packaged resource folder directly with `Resources::OpenPackage(const File&)`.
- `RawAsset` (from `UseRawResource`/`GetRawResource`) keeps its selected locale payload. Call `ReadBytes(cache = false)` / `ReadString(cache = false)` (`true` caches across copies; `false` reuses any existing cache; run large blocking reads in `RunWorker()`), or stream via `OpenRead()` / `OpenReadAsync()`. Uncached access needs a live Runtime; open/complete-read failures throw resource exceptions, stream ops return `IoResult`.

### Locale and text shaping

`Text`, built-in labels, `TextField`, `Canvas` text (when shaping locale is empty), and pickers inherit the effective `Locale`. `.Shaping(TextShapingOptions{...})` overrides direction or locale without changing resource lookup. Pass the effective locale into `TextMeasurer` calls.

## Clipboard

`UseApplication().Clipboard()` returns `std::shared_ptr<Clipboard>` (use `->`, e.g. `UseApplication().Clipboard()->WriteText(text)`): `SupportsSynchronousText()`, `ReadText()`, `ReadTextAsync()`, `ReadImageAsync()`, `WriteText()`, `WriteItem`/`WriteItemAsync`, `ReadItemAsync`, `WriteFiles`, `ReadFilesAsync`. Use `TransferItem` for plain text, HTML, a link, encoded pixels and custom MIME bytes. Use `FromAttributedText()` and `ToAttributedText()` for styled text. `ReadItemAsync()` requests text and HTML. Explicit `TransferFormats` select only the requested fields, e.g. `ReadItemAsync({.uri = true})`. Share the same item with [external drag and drop](gestures-and-drag-drop.md#external-content). On Web, start `WriteItemAsync()` and reads directly inside the user action before scheduling the Task.

## Files, directories, and streams

- `Bytes` (`<huxerui/data.h>`): owned binary buffer; use `std::span<const std::byte>` for borrowed input.
- `Uri` (`<huxerui/data.h>`): immutable RFC 3986 URI (throwing ctor for trusted input, `Uri::Parse()` for external text; `Scheme()`, `Path()`, optional `Authority()`/`Query()`/`Fragment()`, lexical equality, no raw IRIs).
- `File`: sync/async stat, read, write, append, list, create, delete, copy, move. Byte reads return `IoResult<Bytes>` (`Result<Bytes, IoError>`; check `.Succeeded()`, access payload members directly via `->`, use `std::move(result).Value()` or `.Value()` only when extracting/moving the whole payload or reading scalars, and `.Error()` on failure); sync writes borrow a span; async writes take `Bytes` by value. `File(Uri)` / `File::ToUri()` convert local `file:` URIs only.
- `UseApplication().Directories()` returns captured `AppDirectories` (data, cache, temp, optional executable; no I/O, usable outside composition and after Runtime destruction; throws `std::logic_error` if unsupported). `ApplicationHandle::CurrentDirectory()` queries live process cwd (not a storage root).
- External opening (`ApplicationHandle::ExternalOpenSupport()`, `OpenUriAsync(Uri)`, `OpenFileAsync(File | FileReference)`, `RevealInFileManagerAsync(File | FileReference)`): returns `Task<bool>`; `OpenUriAsync` blocks `file`/`content`/`javascript`/`data`/`vbscript`/`blob`/`about` schemes by returning `false` (use `OpenFileAsync` for local files or `FileReference`); `RevealInFileManagerAsync` is desktop-only (Windows/macOS/Linux); on Web only `OpenUriAsync` is supported (requires user gesture for popups).

### Streams

`<huxerui/stream.h>`: move-only `InputStream`, `OutputStream`, `AsyncInputStream`, `AsyncOutputStream`, `RandomAccessStream` (`ReadAt`, `WriteAt`, `Size`, `Close`), `IoError` (`IoErrorCode`), `IoResult`. Wrap custom sources/sinks via `FromReader`/`FromWriter`. Sync `Read(span)` returns count (`0` = EOF); sync `Write(span)` borrows; async `ReadAsync(max_bytes)` returns `Bytes`; `WriteAsync(Bytes)` takes ownership. Open via `OpenRead`/`OpenWrite`/`OpenReadAsync`/`OpenWriteAsync`/`OpenRandomAccess` (Web `FileReference` reports `Unsupported` for sync opens). `CopyTo`/`CopyToAsync` do not close destination—call `Close()`/`CloseAsync()` and check its result. One pending op per endpoint; cancellation leaves partial output; canceling an HTTP body copy stops transport.

### References and local paths

- `FileReference::AsFile()` returns optional local `File` for path-backed selections (not Android document URIs or Web handles) without retaining grants, temporary files, or coordination. Keep the `FileReference` alive during path use (on Windows, release all sharing refs and pending ops before rename restrictions lift). Use `ImportToAsync(...)` / `ReplaceWithAsync(...)` to copy between local files and document references cleanly, or `android::OpenFileDescriptor(...)` (`<huxerui/android/jni.h>`, [platform-interop.md](platform-interop.md#android-jni-and-file-descriptor-helpers-huxeruiandroidjnih)) when a native Android library needs a seekable POSIX fd without copying first.
- `Name()`, `Type()`, `Size()`, `ContentType()`, `CanWrite()` are captured metadata; treat `Name()` as untrusted. `ListChildrenAsync()` returns child references that outlive the parent without upgrading its grant.
- Persistent grants: `reference.RememberAsync(key)`, `FileReference::RestoreAsync(key)`, `FileReference::ForgetAsync(key)` (work from an app task scope, shared across windows; handle `Unsupported`, `NotFound`, `PermissionDenied`; recheck `CanWrite()`).

### Native file references

- **Android**: `HuxerUIFileReference.fromUri(context, uri)` creates a read-only reference for an already readable `content://` URI (native lib must be loaded; checks metadata/access synchronously—offload if blocking; does not take/release persistent grants; pass via `PlatformPayload.fileReference(ref)` and close the Java wrapper).
- **iOS**: `+[HUXFileReference copyFromFileURL:error:]` (Swift: `try FileReference.copy(from: url)`) synchronously copies while the source URL is valid (background queue ok) into a read-only SDK-owned temp file retained until all references, streams, and pending ops release (`fileURL` / `AsFile()` alone do not retain it).

## File picker

Acquire per-window `UseService<FilePicker>()` in a live window context and launch from a user action (Web directory pickers require live transient user activation without prior async suspension):

- `OpenFileAsync` / `OpenFilesAsync` return selected references. Check `CanOpenFiles`, `CanSaveFiles`, and `CanOpenDirectories(writable)` before presentation.
- `SaveFileAsync(File, SaveFileOptions)` → `SaveFileResult`. Check `saved` for export success. On successful Save As, replace the previous target with the optional `destination`. Check `CanWrite()` before `ReplaceWithAsync()`.
- `OpenDirectoryAsync(writable = false)` selects an existing directory without silently downgrading writable grants (`CanWrite()` reflects child creation).
- Writable directory ops: `CreateDirectoryAsync(name)`, `CopyFileFromAsync(source, name, overwrite)`, native sync `CreateDirectory(name)` / `ListChildren()` (single path segments only).
- `CopyDirectoryContentsToAsync(destination, overwrite = false)` → `IoResult<DirectoryCopySummary>`: merges contents into an existing local `File` dir or writable directory reference (no extra root folder, rejects links/cycles/overlaps, no rollback).
- For dragged external files use [gestures-and-drag-drop.md](gestures-and-drag-drop.md#external-file-reception).

## HTTP

Use `UseService<HttpClient>()` or construct `HttpClient` directly on the app thread after Runtime init begins (stays bound to its original Runtime, never rebinds).

- Build `HttpRequest` with `HttpMethod` (or `custom_method`), headers (`HttpHeader`), `body` (bytes/text or `HttpBody::FromStream()`), and optional `timeout`, `read_idle_timeout`, `max_response_bytes`, `redirect_policy` (`HttpRedirectPolicy::{Follow, FollowSameOriginOnly, Manual}`), and `proxy` (`HttpProxy`). Optional `HttpProgress` callback runs on the app thread.
- `SendAsync()` returns `HttpResult<HttpResponse>` once final headers arrive (check `Succeeded()`; HTTP status codes are responses, not transport errors). Consume the body one op at a time with `ReadBytesAsync()`, `ReadStringAsync()`, or `Body()` (post-header failures report through `IoResult`). For downloads, copy `Body()` to an async output stream and close it.

## Task lifetime

Call async File and HTTP methods directly from a `TaskScope` (`UseTaskScope()` for component lifetime, `UseApplicationTaskScope()` to survive window close—no window Environment or pickers). After `co_await`, continuations resume on the app thread: update `State` directly (do not use `TaskScope::Post()`, and do not call composition hooks). Use `RunWorker()` only for app-owned sync CPU/blocking work; see [fundamentals.md](fundamentals.md#lifecycle-and-tasks) and [callback integration](fundamentals.md#callback-integration).
