# HTTP Client Design

HTTP is a built-in `Runtime` capability declared in `<huxerui/http.h>` with implementations for Windows, macOS, iOS, Linux, Android, and Web. `Runtime` installs one `HttpClient` root service backed by the platform adapter's private `HttpTransport`.

## Ownership and public contract

The shared layer owns request validation, result types, stream state, progress reporting, `Task` resumption, and cancellation synchronization. Platform transports own URL loading, TLS, proxies, redirects, native content decoding, headers, body delivery, and native cancellation.

`HttpClient::SendAsync()` validates requests synchronously before returning a lazy `Task<HttpResult<HttpResponse>>` (`Result<T, HttpError>`) that resolves after final headers and accepts an optional `std::function<void(HttpProgress)>`. Validation requires absolute `http` or `https` URLs, rejects non-empty bodies on `GET` and `HEAD`, checks header syntax, and requires positive timeouts when specified.

`HttpRequest::body` holds one `HttpBody`: buffered bodies own replayable bytes, while `HttpBody::FromStream()` stores an async stream opener and optional exact byte count taken by the operation on start. `HttpResponse` is move-only and exposes immutable final URL, status code, headers, and an `AsyncInputStream` body. `ReadBytesAsync()` and `ReadStringAsync()` (with UTF-8 validation) drain the stream through EOF; `ReadAsync(maximum_bytes)` caps returned chunks (empty `Bytes` signals EOF) by splitting oversized platform deliveries locally before requesting another read. Only one body operation may be active at a time.

HTTP 4xx and 5xx responses are valid responses. Pre-header failures return `HttpError`; post-header body failures return `IoError` (`Io` for transport errors, `Timeout`, `Unsupported`, and `TooLarge` when a response limit is exceeded).

## Progress and threading

`HttpProgress::transferred_bytes` is monotonic per direction. Upload progress tracks logical bytes handed to the platform (clamped to buffered or declared size; early server responses may arrive before upload completes). Download progress advances before returning each chunk and counts post-platform-delivery bytes (decoded bytes when the backend auto-decodes, otherwise encoded bytes). `total_bytes` is provided only when native metadata reliably matches the delivered representation (omitted for chunked or decoded responses and cleared if delivered bytes exceed it).

Transport callbacks may fire on any thread. The shared operation coalesces upload observations and resumes application code and progress callbacks on the owning `Runtime` UI thread via `UiThreadDispatcher`. If a progress callback throws, the active `Task` rethrows that exception and cancels the operation.

## Shared operation state and transport boundary

`src/io/http_internal.h` defines the sole platform boundary: `HttpTransport::Start(HttpRequest, HttpTransportCallbacks)` returns a shared `HttpTransportOperation` (`RequestRead()`, `Cancel()`), and callbacks report `upload_progress`, `response`, `body`, `complete`, `error`, and pull-based `read_upload`.

Callback ordering is final-response oriented: zero or more upload observations, exactly one final response or pre-header error (intermediate redirect responses are suppressed), serialized `body` chunks paced by `RequestRead()`, and one terminal `complete` or post-header `error`. Push transports may deliver already in-flight chunks after applying backpressure and must preserve byte order when `RequestRead()` arrives reentrantly or cross-thread; terminal operations ignore late demand.

`HttpOperation` protects state with a mutex released before invoking platform calls, user callbacks, or coroutine continuations, holds strong ownership of the transport until terminal state, and hands weak references to transport callbacks. Body data or completion before headers fails the operation with a transport error; late or duplicate events are ignored.

Calling `ReadAsync()`, `ReadBytesAsync()`, or `ReadStringAsync()` reserves the single stream-operation slot synchronously. Destroying an unstarted read `Task` releases the slot without canceling the response, whereas canceling an in-flight read or destroying an unfinished `HttpResponse` cancels the HTTP operation (during `CopyToAsync()`, destroying the task while waiting on output cancels the input source too). EOF is cached; failed streams cannot be reused.

The optional overall deadline spans request start through stream EOF, including redirects and idle time (a post-header timeout surfaces on the next `ReadAsync()`). Read idle time runs from an empty pending read to the next delivery or terminal event. Response size limits count bytes as they arrive and cancel immediately on overflow while preserving accepted data and final headers. Task cancellation stays distinct from `HttpError` by detaching the continuation without resuming user code. Streamed upload reads run one bounded chunk at a time on the original `Runtime`, validate declared length, and complete pending transfer callbacks on cancellation so workers never stall on suspended coroutines.

## Platform transports

No transport uses `RunWorker` as a networking scheduler, and ordinary requests do not grant background execution across mobile app suspension (Android and iOS require explicit platform background capabilities):

- **Windows**: One async WinHTTP session per `Runtime`. Publishes final metadata on `HEADERS_AVAILABLE`, reads with `WinHttpReadDataEx` (or `WinHttpQueryDataAvailable` + `WinHttpReadData` on older systems) without blocking to fill buffers, keeps callback context alive until `HANDLE_CLOSING`, enforces a thread-pool overall deadline, and paces streamed uploads on write completion.
- **Linux**: `LinuxHttpWorker` runs one libsoup 3 session on a private GLib network thread (`soup_session_send_async` with per-demand `GInputStream` reads, active `GCancellable`/deadline while idle, and a pollable `GInputStream` for streamed uploads).
- **Android**: `HttpURLConnection` on a bounded Java executor that occupies workers only during active setup or reads (never while idle). Handles register before submission under the terminal-state lock so late resources retire on cancel; streamed uploads pull bytes via JNI in fixed-length or chunked mode.
- **HarmonyOS** uses one Remote Communication Kit session per request. The Runtime deadline spans redirects and pending reads. When a body chunk arrives before a read, the transport returns a promise to pause delivery until it hands the chunk to the reader. Cancellation releases pending download and upload callbacks.
- **Web**: Fetch with `ReadableStreamDefaultReader` (`Unsupported` if the browser cannot expose a body stream), `AbortController` and a separate timer through EOF, preserving browser CORS, forbidden-header, credential, redirect, and visible-header rules; streamed uploads use `duplex: "half"` where supported.
- **macOS and iOS**: Per-operation ephemeral `NSURLSession` with a serial delegate queue (persistent cookies and URL caching disabled, preserving ATS and sandbox policy), at-most-one backpressure suspension synchronized with state under mutex, a dispatch deadline active while suspended, and a bound stream pair fed on the application thread for streamed uploads.

## Redirects, decoding, and limits

The default redirect policy follows transport-permitted redirects; native transports strip caller-supplied credentials on cross-origin hops across the chain. `FollowSameOriginOnly` rejects cross-origin hops before issuing them, `Manual` returns the redirect response directly, and Web uses Fetch's default redirect policy. Buffered bodies replay per platform redirect rules; streamed bodies are single-use and fail on any hop requiring replay.

Content decoding stays platform-managed with no parallel shared decompressor. Whole-body reads buffer the entire payload in memory; use chunked reads or stream copies for bounded memory. Authentication replay of streamed bodies, resumable uploads, retry policies, interceptors, WebSocket, certificate pinning, cookie jars, and persistent HTTP caching are separate capabilities outside `HttpClient`.
