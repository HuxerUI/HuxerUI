# HTTP Client Design

The platform-neutral API, shared operation state, Task integration, and Windows, macOS, iOS, Linux, Android, and Web transports are implemented.

## Ownership

HTTP is a built-in Runtime capability rather than a PlatformModule.
Runtime installs one `HttpClient` root service backed by the adapter's private `HttpTransport`.
The shared layer owns request validation, result types, stream state, progress semantics, Task resumption, and cancellation races.
Platform transports own URL loading, TLS, proxies, redirects, native decoding, headers, body delivery, and native cancellation.

`HttpOperation` publishes the response after final headers and backs its body stream. Whole-body reads use the same stream and accumulate directly into their requested result type.

## Public contract

`HttpClient::SendAsync()` returns `Task<HttpResult<HttpResponse>>` after final headers and accepts an optional `std::function<void(HttpProgress)>`.
`HttpResult<T>` is an alias for `Result<T, HttpError>`. After checking `Succeeded()`, callers can access response members with `->`, take the response with `std::move(result).Value()`, or inspect a failure with `Error()`.

`HttpRequest::body` holds one `HttpBody`. Buffered bodies own their bytes and can be replayed by the transport. `HttpBody::FromStream()` stores an asynchronous stream opener and an optional exact byte count. The shared operation takes the opener when it starts transport and supplies data through the upload callback.

`HttpResponse` is move-only and exposes immutable final URL, status, and headers plus an `AsyncInputStream` body.
`ReadBytesAsync()` and `ReadStringAsync()` consume the same stream through EOF. Only one body operation may be outstanding at a time. String reads validate UTF-8.
`ReadAsync(maximum_bytes)` returns at most the caller-selected maximum and uses empty `Bytes` for EOF.
The shared state splits larger platform deliveries at that maximum without requesting another native read until the buffered remainder has been consumed.

HTTP status codes, including 4xx and 5xx, remain responses.
Errors before final headers use `HttpResult<HttpResponse>::Error()`. Errors after headers return `IoError` from the body operation, mapping transport errors to `Io`, timeouts to `Timeout`, unsupported capabilities to `Unsupported`, and an exceeded response limit to `TooLarge`.

Request validation happens synchronously before the lazy Task is returned.
URLs must be absolute HTTP or HTTPS URLs, GET and HEAD reject nonempty bodies, header syntax is validated, and a specified timeout must be positive.

## Progress

`HttpProgress::transferred_bytes` is monotonic for each direction.
Upload progress is the logical request body accepted or handed to the platform, not server acknowledgement.
The shared state clamps native over-reporting to the buffered or declared body size where available.
An early server response is allowed before the logical upload reaches its total.

Download progress advances before each chunk is returned to the consuming body operation.
The bytes are post-platform-delivery bytes: a backend that performs automatic content decoding reports the decoded bytes, while a backend that exposes encoded bytes reports encoded bytes.

`total_bytes` is optional.
A transport supplies it only when native metadata reliably describes the representation delivered to the shared state.
Content length is therefore omitted for chunked responses and when automatic content decoding makes the encoded content length unreliable.
The shared state clears a native total if delivered bytes exceed it.

Transport callbacks may arrive on any thread.
The shared state coalesces pending upload observations and resumes through the Task execution's `UiThreadDispatcher`.
Application progress callbacks and code after every HTTP `co_await` run on the owning Runtime UI thread.
If a progress callback throws, the current Task rethrows that exception and the operation is canceled.

## Shared operation state

`src/io/http_internal.h` defines the only platform boundary:

```cpp
struct HttpTransportResponse {
  std::string url;
  int status_code;
  std::vector<HttpHeader> headers;
  std::optional<std::uint64_t> body_size;
};

struct HttpTransportCallbacks {
  std::function<void(std::uint64_t)> upload_progress;
  std::function<void(HttpTransportResponse)> response;
  std::function<void(Bytes)> body;
  std::function<void()> complete;
  std::function<void(HttpError)> error;
  HttpUploadRead read_upload;
};

class HttpTransportOperation {
public:
  virtual void RequestRead() = 0;
  virtual void Cancel() noexcept = 0;
};

class HttpTransport {
public:
  virtual std::shared_ptr<HttpTransportOperation> Start(HttpRequest request, HttpTransportCallbacks callbacks) = 0;
};
```

The callback order is final-response oriented:

- Zero or more upload observations may precede the final response.
- Exactly one final response or pre-header error is published.
- Body callbacks are serialized in response byte order and paced by `RequestRead()`.
- Exactly one completion or post-header error terminates body delivery.
- Intermediate redirect responses and bodies are not published.

`RequestRead()` asks the transport to supply more data; it does not prescribe an exact native read or callback count.
Push transports may deliver already in-flight data after applying backpressure, including while the shared layer is between reads.
A new demand can reenter a body callback or arrive on another thread before that callback returns; the transport must retain it and preserve byte order.
Normal completion follows all body publications; cancellation, timeout, and errors may interrupt delivery.
Terminal operations never start further reads or resume native transfer in response to late demand.

`HttpOperation` protects its shared data with a mutex and invokes platform operations, application callbacks, and coroutine continuations after releasing it.
Transport callbacks hold a weak reference to `HttpOperation`.
`HttpOperation` keeps the transport and its native request alive through EOF, timeout, error, or cancellation.
Body data or completion received before final response metadata terminates the operation with a transport error.
Late and duplicate callbacks are ignored.

Calling `ReadAsync()`, `ReadBytesAsync()`, or `ReadStringAsync()` reserves the single stream-operation slot synchronously before returning its lazy Task.
Destroying an unstarted read Task releases that reservation without canceling the response; canceling a suspended body read cancels the complete HTTP operation.
The asynchronous stream backend owns the single-operation reservation. The HTTP read guard handles transport cancellation while a read is in flight.
During CopyToAsync(), the input reservation also requests source cancellation if the task is destroyed while waiting for output. Discarding an unstarted copy releases both reservations without canceling either endpoint.
EOF is cached and subsequent reads return empty `Bytes`; a failed stream cannot be reused.
Destroying an unfinished `HttpResponse` that owns its body reaches the same idempotent platform cancellation path.

The optional HuxerUI deadline covers request start through stream EOF, including redirects and idle time between reads.
A timeout received after headers is retained until the next `ReadAsync()`.
Task cancellation remains distinct from `HttpError`: it detaches the continuation and does not resume application code.

The shared operation measures read idle time from the start of an empty pending read to the next delivery or terminal event. It counts response data as it arrives from the transport and cancels immediately if the limit is exceeded. Data already accepted and final response metadata remain available.

The upload callback accepts one bounded read at a time. The shared operation dispatches source opening and reads to its original Runtime, verifies declared length, and completes the pending transfer callback when canceled. Native cancellation therefore releases a worker even when the source's coroutine is suspended.

## Platform transports

Windows uses one asynchronous WinHTTP session per Runtime.
It publishes final metadata from `HEADERS_AVAILABLE`. Reads use `WinHttpReadDataEx` without waiting to fill the buffer when available, or `WinHttpQueryDataAvailable` followed by `WinHttpReadData` on older systems. Both paths deliver short events while the connection remains open. The callback context stays alive until `HANDLE_CLOSING`.
Its thread-pool deadline covers the whole stream.
WinHTTP handles redirects and optional gzip or deflate decoding, and download totals are omitted when decoding makes content length unreliable.
Upload demand follows WinHTTP write completion and the in-flight write buffer stays valid through completion or handle closure.

`LinuxHttpWorker` owns one libsoup 3 session on its private GLib network thread.
It opens responses with `soup_session_send_async` and performs one `GInputStream` read per demand.
The GLib deadline and `GCancellable` remain active while a stream is idle.
The distribution-provided libsoup and GLib dependencies remain system packages.
Streamed uploads supply a pollable `GInputStream` so waiting for the application source does not stall the network context.

Android uses `HttpURLConnection` on a bounded Java executor.
Connection setup and each requested body read occupy workers only while work is active; an idle stream does not reserve a worker thread.
Each request retains worker ownership through callback publication, then atomically hands off pending demand or becomes idle.
Worker handles are registered before executor submission, and resource registration shares the terminal-state lock so cancellation also retires resources acquired late.
The in-memory request body uses Java's buffered upload path. Streamed bodies use fixed-length or chunked streaming mode and pull bytes from the application source through JNI on the same bounded executor.
JNI publishes headers, body chunks, progress, and one terminal event through the same native operation handle.

Web uses Fetch and `ReadableStreamDefaultReader`.
`SendAsync()` returns `Unsupported` when the browser cannot expose a readable stream for a response with a body.
`AbortController` and a separate timer remain active through EOF.
Browser CORS, forbidden-header, credential, redirect, and visible-response-header rules are preserved.
Streamed uploads use a Fetch request body with `duplex: "half"` where supported.

iOS and macOS each own a Foundation transport in their platform directory.
Each operation uses an ephemeral `NSURLSession` with a serial delegate queue and publishes body data directly in delegate order.
It holds at most one backpressure suspension after headers or body delivery, and releases that suspension when more data is requested.
Already in-flight callbacks remain deliverable without adding another suspension; native suspend and resume calls are ordered with their state changes under the operation mutex.
A dispatch deadline remains active while the native task is suspended.
The configuration disables persistent cookies and URL caching without weakening App Transport Security or sandbox policy.
Streamed upload tasks read from a bound stream pair. The producer fills the output end on the application thread when space is available.

No transport uses `RunWorker` as a general networking scheduler.
Windows, iOS, macOS, Web, and libsoup use their native asynchronous facilities; Android retains its bounded Java network executor.
These choices do not extend platform lifecycle or grant background execution.
Android and iOS applications need explicit background-task or background-transfer capabilities when work must continue through application suspension.
On macOS, ordinary requests follow the application's process lifetime and system scheduling rather than the mobile suspension contract.

## Redirects and content decoding

The default policy follows redirects permitted by the transport. Native transports strip caller-supplied credentials on cross-origin hops and preserve that decision through the redirect chain. `FollowSameOriginOnly` refuses the hop before issuing it. `Manual` returns the redirect response directly. Web supports the default Fetch redirect policy.

Followed redirects keep intermediate responses out of download progress. Buffered bodies can be replayed under the platform's redirect rules. Streamed bodies are single-use, and any hop that requires a replay fails.

Content decoding also remains platform-managed.
The shared layer does not implement gzip, deflate, Brotli, or another parallel decoder.
This preserves the platform's header and byte-delivery contract and prevents a second body pipeline.

## Deliberate limits

Authentication replay of streamed bodies and resumable uploads require application policy.
Whole-body reads retain their complete result in memory. For bounded consumption, read or copy the body stream in chunks.
Implicit file transfers, background transfer, retry policy, interceptors, WebSocket, certificate pinning, a framework cookie jar, and persistent HTTP caching remain separate capabilities.

## Validation

Shared Runtime tests verify synchronous validation, binary preservation, headers-first completion, caller-selected read bounds, pre- and post-header errors, logical progress, UI-thread callbacks, cancellation, late events, and unsupported adapters.
Windows loopback tests verify WinHTTP request conversion, pull-based body reads, reliable length metadata, deadlines, cancellation, and invalid UTF-8 handling.
Linux loopback tests verify binary bodies, repeated headers, redirects, HTTP statuses, transport failures, deadlines, cancellation races, and transport shutdown.
Android request tests run the production Java class with a controlled connection and JNI callback fixture to verify reentrant and cross-thread demand, byte order, cancellation, deadlines, late resource acquisition, and executor rejection.
Host builds with a JDK and JNI headers register these checks as `HuxerUIAndroidHttpTests`.
macOS loopback tests verify coalesced in-flight delivery, byte order, EOF, and cancellation or deadlines while idle and while awaiting data.
Android and Web builds also validate their language boundary and generated platform artifact; Apple behavior requires macOS or iOS validation because Objective-C++ and Foundation cannot be built on Windows.
