# Files and Storage

Use `File` for paths the application can already access and `FileReference` for items granted by a picker, file drop, or activation. Static assets bundled with the app belong in [Resources and Images](resources.md).

## Application directories

Call `UseApplication().Directories()` for platform-assigned directories (`data_directory` for durable state, `cache_directory` for reproducible data, `temporary_directory` for disposable session files, and optional read-only `executable_directory`), and `CurrentDirectory()` to query the current working directory:

```cpp
auto application = UseApplication();
File settings = application.Directories().data_directory.Child("settings.json");
File working_directory = application.CurrentDirectory();
```

`Directories()` returns paths captured at startup (copy needed `File` values into async work; custom hosts without directories throw `std::logic_error`).

## Paths and files

`File` stores an absolute UTF-8 path (resolving relative inputs against the current working directory on construction). `Child()` appends one name and `Resolve()` appends a multi-segment relative path lexically; call `Stat()` or `StatAsync()` to query existence, type, or size.

Writes create or truncate files (`AppendString()`/`AppendBytes()` append), `CreateDirectories()` creates missing parents, `ListChildren()` returns unsorted immediate entries including hidden files, `CopyTo()` copies one ordinary file, and `MoveTo()` may fail across filesystems. Pass `overwrite` to replace existing targets, and restrict recursive deletion to application-owned subtrees.

## URI values and local file conversion

`Uri` (`<huxerui/data.h>`) is an immutable RFC 3986 URI: construct directly for trusted input or call `Uri::Parse()` for external text. `Scheme()` and `Path()` are always present; `Authority()`, `Query()`, and `Fragment()` return `std::optional<std::string_view>` so absent and empty components stay distinct:

```cpp
std::optional<Uri> activation_uri = Uri::Parse("huxerui://documents/42?preview");
if (activation_uri.has_value() && activation_uri->Scheme() == "huxerui") {
  ShowDocument(activation_uri->Path());
}
```

`Uri` keeps its validated ASCII form without normalization (percent-encode UTF-8 bytes; raw IRIs are rejected). Convert lexically between local `file:` URIs and `File` via the `File(Uri)` constructor and `File::ToUri()` (POSIX accepts local authorities; Windows also maps non-empty authorities and `localhost` non-drive paths to UNC shares; queries, fragments, user-info, ports, encoded separators, and incompatible forms are rejected). Use `FileReference::AsFile()` before `File::ToUri()` when a reference is path-backed; never synthesize paths from display names, Android content URIs, or browser handles.

## Opening external URIs, files, and folders

Use `ApplicationHandle::ExternalOpenSupport()` to inspect host capabilities (`can_open_uri`, `can_open_file`, `can_reveal_in_file_manager`), and call `OpenUriAsync(Uri)`, `OpenFileAsync(File | FileReference)`, or `RevealInFileManagerAsync(File | FileReference)` from an event handler or `TaskScope`:

```cpp
auto application = UseApplication();
auto tasks = UseTaskScope();
return Text(paragraph).On<TextEvents::LinkActivated>([application, tasks](const TextLinkActivation& link) {
  tasks.Launch([application, uri = link.target]() -> Task<void> {
    co_await application.OpenUriAsync(uri);
  });
});
```

`OpenUriAsync()` rejects non-external or unsafe schemes (`file`, `content`, `javascript`, `data`, `vbscript`, `blob`, `about`) by returning `false`; always use `OpenFileAsync()` for local files or `FileReference` grants (applications must not pass untrusted executables). `RevealInFileManagerAsync()` highlights a file or folder in the system file manager (Windows Explorer, macOS Finder, Linux file manager via GTK 4 `GtkFileLauncher`) and returns `false` on mobile and Web. On Android, `OpenFileAsync()` exposes local `File` entries through a built-in read-only `ContentProvider` and forwards `FileReference` `content://` grants directly; on iOS, `OpenFileAsync()` opens a `UIDocumentInteractionController` document preview. On HarmonyOS, `OpenUriAsync()` also rejects `datashare` URIs. `OpenFileAsync()` grants the receiving application read access to the file URI.

## Reading, writing, and errors

`ReadBytes()` and `ReadString()` read whole files (`ReadString()` strips one leading UTF-8 BOM and keeps line endings); async writes take ownership of their buffers across suspension. `IoResult<T>` holds either a value or an `IoError`—check `Succeeded()`, access members with `->`, or move out move-only results via `std::move(result).Value()` (convenience mutations like `WriteString()` and `Delete()` return `bool`).

Prefer async methods for storage I/O: they run in a `Task` and resume on the Runtime thread (on Web, on the browser event loop; canceling suppresses delivery, though an in-flight write may finish):

```cpp
Task<IoResult<std::string>> LoadSettings(File data_directory) {
  co_return co_await data_directory.Child("settings.json").ReadStringAsync();
}
```

## Incremental streams

Use `InputStream` and `OutputStream` to copy or process files without buffering the whole file, calling `Close()` to finalize output (`FileWriteMode::Append` appends instead of truncating):

```cpp
bool CopyFileContents(const File& source, const File& destination) {
  IoResult<InputStream> opened_input = source.OpenRead();
  if (!opened_input.Succeeded()) {
    ReportIoError(opened_input.Error());
    return false;
  }
  IoResult<OutputStream> opened_output = destination.OpenWrite();
  if (!opened_output.Succeeded()) {
    ReportIoError(opened_output.Error());
    return false;
  }

  InputStream input = std::move(opened_input).Value();
  OutputStream output = std::move(opened_output).Value();
  Bytes buffer(64 * 1024);
  auto copied = input.CopyTo(output, buffer);
  if (!copied.Succeeded()) {
    ReportIoError(copied.Error());
    return false;
  }
  auto closed = output.Close();
  if (!closed.Succeeded()) {
    ReportIoError(closed.Error());
    return false;
  }
  return true;
}
```

`AsyncInputStream` and `AsyncOutputStream` offer the same model asynchronously: `ReadAsync(maximum_bytes)` returns owned `Bytes` (empty means EOF only when `Succeeded()`), `CopyToAsync(destination, maximum_read_size)` copies without closing either stream, only one operation may be active per stream, and `CloseAsync()` finalizes output (destroying an unclosed stream aborts without guaranteeing durable writes). Wrap custom sources and sinks with `InputStream::FromReader()`, `AsyncInputStream::FromReader()`, `OutputStream::FromWriter()`, and `AsyncOutputStream::FromWriter()` (supporting close/abort hooks and stop tokens on async callbacks).

## Random-access streams

`File::OpenRandomAccess()` and `FileReference::OpenRandomAccess()` open a move-only synchronous `RandomAccessStream` on the calling thread (wrap blocking opens and I/O in `RunWorker()` on native platforms). Both default to `FileAccessMode::ReadOnly` and `FileOpenMode::OpenExisting`; `WriteOnly`/`ReadWrite` enable writes, while `CreateNew` and `TruncateExisting` require write access (`FileReference` supports only existing-file modes).

`ReadAt(offset, buffer)` reads into a non-empty span (0 means EOF), `WriteAt(offset, data)` writes the full span (zero-extending past EOF), and `Size()` queries current length (`std::nullopt` if unknown, distinct from cached `FileReference::Size()`). Offsets are 64-bit (`TooLarge` if beyond backend limits). Keep operations on one stream serial, call `Close()` after writes (a backend write error invalidates the stream), and note that opened streams retain any underlying reference grant. Android requires seekable descriptors with compatible close semantics; browser selections and persistent Web paths reject writable random access (`Unsupported`). Android C++ code needing a native fd can include `<huxerui/android/jni.h>` and call `android::OpenFileDescriptor(reference, access, mode)` (`ReadOnly`/`ReadWrite` for whole-file content URIs), borrowing `Get()` and calling `Close()` when done.

## Read-only file mappings

Use `File::MapReadOnly()` or `FileReference::MapReadOnly()` for direct access to a stable file without copying all its bytes into a heap buffer. Both calls are synchronous. Open large documents and build indexes on a worker since accessing a page for the first time can block.

```cpp
IoResult<BufferReference> ReadHeader(const FileReference& source) {
  auto mapped = source.MapReadOnly();
  if (!mapped.Succeeded()) {
    return mapped;
  }
  return IoResult<BufferReference>(mapped->Slice(0, std::min<std::size_t>(64, mapped->AsBytes().size())));
}
```

An empty file yields an empty buffer. Copies and slices retain the entire mapping and any required grant. Keep a `BufferReference` alive while using the span returned by `AsBytes()`.

Keep the backing file unchanged while any view survives, including views held by undo history or background tasks. Truncating the file or losing access to its storage can fault during a later memory read. For editable sources that may change in place, import a private copy before mapping.

Web, coordinated Apple documents, and Android providers that cannot supply a directly mappable file return `Unsupported`. The SDK never substitutes a whole-file read. Use a stream for incremental access or `ImportToAsync()` to stage a local file on a native platform.

## External files and directories

Retain a `FileReference` while using a granted item (`Name()` may be empty; `Size()` and `ContentType()` are optional; `Type()` reflects selection time). Prefer `ReadBytesAsync()`, `ReadStringAsync()`, `OpenReadAsync()`, `OpenWriteAsync()` (replaces file on `CloseAsync()`), `ImportToAsync()`, `ReplaceWithAsync()`, and `ListChildrenAsync()` (children inherit the parent grant even after the parent is released) for full Web compatibility; synchronous forms work on compatible native providers and return `Unsupported` on Web.

### Remembering access across restarts

Call `RememberAsync(key)` (non-empty case-sensitive UTF-8 key shared across windows) to persist access across launches, `FileReference::RestoreAsync(key)` to restore without prompting, and `FileReference::ForgetAsync(key)` to remove the record:

```cpp
Task<IoResult<FileReference>> RestoreWorkspace() {
  co_return co_await FileReference::RestoreAsync("workspace");
}
```

Run these on the application thread (even before creating a window). Restored references carry fresh metadata and at most the original access: missing keys/targets report `NotFound`, revoked read access reports `PermissionDenied`, and lost write access degrades to read-only (prompt the user to reselect and re-remember under the same key). Supported on Android persistable grants, iOS/macOS security-scoped bookmarks (sandboxed macOS apps require `com.apple.security.files.bookmarks.app-scope` plus user-selected file entitlements), and Web IndexedDB handles (`PermissionDenied` if browser permission expired); temporary copies, browser uploads, Windows, and Linux return `Unsupported` (desktop apps can store ordinary local paths).

### Passing a reference to a platform library

Pass a `FileReference` through `PlatformPayload` without copying bytes or reconstructing paths:

```cpp
PlatformPayload OpenMediaRequest(FileReference source) {
  return PlatformPayload::Object{{"source", std::move(source)}};
}
```

- **Android**: `payload.requireFileReference()` returns `HuxerUIFileReference`; keep it open while using `uri()`, then call idempotent `close()`.
- **iOS and macOS**: `payload.fileReference()` returns `FileReference` with `fileURL` (`NSURL`); ARC retains the C++ access grant.
- **Web**: `payload.requireFileReference()` returns `HuxerUI.FileReference`; call `await reference.getFile()`, then `close()`.

See [PlatformPayload and HUXP binary envelope](../design/platform-content.md#platformpayload-and-huxp-binary-envelope) for bridge lifetime details.

### Creating a reference in a platform library

On Android, `HuxerUIFileReference.fromUri(context, uri)` creates a read-only reference for a readable `content://` file (not a directory; run off the UI thread when blocking; throws `IllegalArgumentException`, `SecurityException`, or `IOException`; never takes or revokes persistent grants) for return via `PlatformPayload.fileReference(reference)`.

On iOS, `+[HUXFileReference copyFromFileURL:error:]` (Swift: `try FileReference.copy(from: url)`) synchronously copies a readable ordinary file into SDK temporary storage with bounded memory before a provider's temporary URL expires. The read-only copy stays alive while a `FileReference`, stream, or mapping retains it. Retaining `fileURL` or `AsFile()` alone does not keep the copy alive.

### Direct local-path access

`AsFile()` returns `std::optional<File>` without I/O for path-backed desktop and iOS selections (`std::nullopt` for Android content URIs and Web handles). Because `File` is a plain path without security-scope ownership, `CanWrite()` enforcement, or temporary-file retention, keep the `FileReference` alive throughout path-based work (and release it on Windows when you no longer want open handles blocking ancestor renames):

```cpp
Task<bool> WriteProjectSettings(FileReference project, std::string json) {
  auto directory = project.AsFile();
  if (!directory) {
    co_return false;
  }
  co_return co_await directory->Child("settings.json").WriteStringAsync(std::move(json));
}
```

HarmonyOS can remember read access to document-picker items on devices and providers that support persistent file authorization. Declare `ohos.permission.FILE_ACCESS_PERSIST` in the application module. Check the [HarmonyOS setup](../../platform/ohos/README.md) for the device and permission requirements.

## FilePicker

Acquire the window picker via `UseService<FilePicker>()`, check `CanOpenFiles()`, `CanOpenDirectories()`, or `CanSaveFiles()`, and call `OpenFileAsync()`, `OpenFilesAsync()`, `OpenDirectoryAsync(writable = false)`, or `SaveFileAsync()`. `FilePickerFilter` combines dotless extensions and exact/wildcard MIME hints (`image/*`) with a display name—still validate file bytes separately. On a writable directory, `CanWrite()` indicates child creation, not guaranteed overwrite of every child. On Web, invoke pickers directly from a user action (directory picking requires `showDirectoryPicker()`, and source/destination require separate gestures); on embedded Android hosts, see [Android Activity results](platforms.md#window-owned-java-modules-and-activity-results).

`SaveFileAsync(source, options)` copies a prepared local file and returns a `SaveFileResult`. Check `saved` for export success. Dismissal or failure leaves it false and `destination` empty. A successful export can still have no retained access, for example when an iOS provider only confirms the copy.

For Save As, replace the document's previous target on success, even when the new target is unavailable. This prevents a later Save from overwriting the original document. Keep the reference alive and check `CanWrite()` before writing back. Use [RememberAsync()](#remembering-access-across-restarts) separately if access should survive a restart.

```cpp
// current_file is the document's std::optional<FileReference>.
if (!save_as && current_file && current_file->CanWrite()) {
  co_return co_await current_file->ReplaceWithAsync(prepared);
}

auto result = co_await picker->SaveFileAsync(prepared, {.suggested_name = "report.txt"});
if (result.saved) {
  current_file = std::move(result.destination);
}
co_return result.saved;
```

On HarmonyOS, check `CanOpenDirectories()` before offering directory selection. An ordinary file selected on HarmonyOS can be written in place when `CanWrite()` reports that the provider granted access.

## Dragging files out

Use `DragSource::FromFiles(files)` from `<huxerui/gesture.h>` to offer a nonempty vector of `File`, `FileReference`, or `FilePromise` values for copying. A local `DropTarget` receives that exact vector type, even for one entry. A directory counts as one entry and the SDK never walks or archives its contents.

Use `OfferFiles` to give an existing typed drag a separate system representation. To offer a title, link or image instead, see [Dragging content between applications](components.md#dragging-content-between-applications). For example, a document can move by ID inside the app and export a text snapshot to a file manager.

```cpp
return Text("Drag draft").With(
    DragSource(document_id).OfferFiles({FilePromise{
        .name = "draft.txt",
        .mime_type = "text/plain",
        .write = [snapshot](File destination) -> Task<IoResult<void>> {
          if (co_await destination.WriteStringAsync(snapshot)) co_return IoResult<void>::Success();
          co_return IoResult<void>::Failure({IoErrorCode::Io, "Could not export the draft"});
        },
    }})
);
```

A plain `DragSource(file)` stays private to the app. `OfferFiles` replaces any previous system offer and preserves the typed payload, preview and scope. Opt both ends into `DragDropScope::Application` for cross-window mouse transfers. Use [FileDropTarget](#receiving-dropped-files) for incoming files from other apps.

A promise describes one ordinary file. Supply a single filename and an optional concrete MIME type. The system can request data during hover, more than once, or after the source view disappears. Capture a durable snapshot, stream large exports into the supplied `File`, and close the output before reporting success. The task starts on the application thread, so use async I/O or move blocking work to a worker. Never retain or delete the destination. A typed drop alone never invokes the writer.

`DragSourceEvents::Ended` reports `dropped` for both typed and system acceptance. `dropped_externally` identifies a system copy and does not guarantee that the receiver has finished reading. Keep the original even on success. If the host cannot offer the batch, typed dragging remains available.

| Host | System copy |
| --- | --- |
| Windows, macOS, Linux | Existing local paths, including folders, and deferred files. References need a local projection. Linux receivers must be able to read the offered URIs. |
| iOS | A system lift offers file representations to apps that accept the supplied types, including folders where supported. |
| Android 24+ | Read-only content URIs for ordinary files, promises and transferable documents. Only shareable document tree roots can represent folders. Local folders, subtrees and mixed tree and document grants are unsupported. |
| HarmonyOS | Local files and folders, references with a shareable URI, and deferred files. A picked folder can be shared at its root when the provider permits it. |
| Android 23, Web | Typed transfers only. Provide a save or download action for exporting. |

## Receiving dropped files

For a shared drop zone, declare the preferred target last when both file and [content](components.md#dragging-content-between-applications) representations are usable.

Attach `FileDropTarget` (`<huxerui/external_drop.h>`) with `.With(...)`. The default accepts ordinary files. Set `entry_type` to `FileType::Directory` to receive folders alone, or to `std::nullopt` to accept both files and folders in the same drop.

```cpp
return Text("Drop text files or folders here")
    .With(FileDropTarget::Accepts({
        .extensions = {"txt", "md"},
        .content_types = {"text/*"},
        .entry_type = std::nullopt,
    }))
    .On<FileDropEvents::Dropped>([](const std::vector<FileReference>& entries, const ExternalDropEvent&) {
      for (const auto& entry : entries) {
        if (entry.Type() == FileType::Directory) {
          OpenFolder(entry);
        } else {
          OpenTextFile(entry);
        }
      }
    });
```

Every top-level entry must match. `allows_multiple = false` limits the drop to one entry, even when that entry is a folder with many children. For example, use `FileDropTarget::Accepts({.allows_multiple = false, .entry_type = FileType::Directory})` to open one workspace.

Dotless extensions (including compound suffixes such as `tar.gz`) and MIME patterns (`image/*`, `*/*`) are alternatives with ASCII case-insensitive matching. They apply only to top-level files. A directory-only target with either filter, or a target requesting `FileType::Other`, throws `std::invalid_argument` at construction.

Use `Entered`, `Moved`, and `Exited` for hover feedback. The optional predicate in `Accepts(options, predicate)` receives provisional `ExternalDropOffer` metadata and must stay fast and free of side effects. Release ends hover immediately. After preparation, the UI thread receives either `Dropped` for the whole batch or `Failed` with an `IoError` and the drop coordinates. Unmounting cancels pending delivery.

Copy a read-only `FileReference` to keep it past the callback. The [Files example](../../examples/files/main.cpp) calls `ListChildrenAsync()` when a folder is expanded. Dropping a folder does not import its contents or persist access. Keep a picker action available for keyboard and touch users and for sources unable to grant directory access. See [Native access](../design/drag-and-drop.md#native-access).

## Copying directory contents

Under a writable directory `FileReference`, `CreateDirectory()`/`CreateDirectoryAsync()` creates or reuses a child directory, and `CopyFileFromAsync(source, name, overwrite)` streams a `File` or file `FileReference` into a child (names must be valid UTF-8 single segments excluding empty, `.`, `..`, NUL, `/`, `\`, throwing immediately on invalid input).

`CopyDirectoryContentsToAsync(destination, overwrite = false)` recursively copies a source directory's contents directly into an existing `File` directory or writable directory `FileReference` (merging existing directories, including empty directories and hidden files, failing with `AlreadyExists` when `overwrite` is `false` or on file/directory conflicts). Success returns `DirectoryCopySummary` (files, created directories, bytes); failure returns `IoError` with stage and escaped relative path without rolling back completed files. Keep source and destination disjoint (links, cycles, and overlaps are rejected; cross-tree Android copies require the same provider and API 29+). See the [folder copy controls in Files](../../examples/files/main.cpp).

## Web storage

Web `data_directory` and `cache_directory` use browser-managed persistent storage subject to quota policies: reads may be synchronous, while writes and `CloseAsync()` must use async APIs so completion reflects browser synchronization. Temporary files and local copies live in memory, and browser-selected items stay separate `FileReference`s. See [File and Application Storage Design](../design/files.md).
