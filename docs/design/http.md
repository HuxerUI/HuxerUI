# HTTP Client Design

The platform-neutral API, shared operation state, Task integration, and Windows, macOS, iOS, Linux, Android, and Web transports are implemented.

## Ownership

HTTP is a built-in Runtime capability rather than a PlatformModule.
Runtime installs one `HttpClient` root service backed by the adapter's private `HttpTransport`.
The shared layer owns request validation, result types, stream state, progress semantics, buffering for `SendAsync()`, Task resumption, and cancellation races.
Platform transports own URL loading, TLS, proxies, redirects, native decoding, headers, body delivery, and native cancellation.

Both public request forms use `HttpOperation`.
`SendStreamAsync()` returns the response stream after final headers, while `SendAsync()` reads that same stream into `HttpResponse::body`.
There is no buffered transport completion path beside the streaming path and no second registry, callback model, or data channel.

## Public contract

`HttpClient::SendAsync()` returns `Task<HttpResult<HttpResponse>>` and retains the complete final response body.
`HttpClient::SendStreamAsync()` returns `Task<HttpResult<HttpResponseStream>>` after final headers and before body EOF.
Both accept `std::function<void(HttpProgress)>`.
`HttpResult<T>` is an alias for `Result<T, HttpError>`; callers use `Succeeded()`, `Value()`, and `Error()`.

`HttpResponseStream` is move-only and exposes immutable final URL, status, and headers plus an `AsyncInputStream` body.
Only one read or copy operation may be outstanding on that body.
`ReadAsync(maximum_bytes)` returns at most the caller-selected maximum and uses empty `Bytes` for EOF.
The shared state splits larger platform deliveries at that maximum without requesting another native read until the buffered remainder has been consumed.

HTTP status codes, including 4xx and 5xx, remain responses.
Errors before final headers use `HttpResult<HttpResponseStream>::Error()`; errors after headers return `IoResult<Bytes>` from the body operation, mapping transport errors to `Io`, timeouts to `Timeout`, and unsupported capabilities to `Unsupported`.
`SendAsync()` maps either transport phase to `HttpResult<HttpResponse>::Error()` because its buffered result is not published until EOF.

Request validation happens synchronously before the lazy Task is returned.
URLs must be absolute HTTP or HTTPS URLs, effective GET and HEAD requests reject nonempty bodies (including when supplied via `custom_method`), `custom_method` must be a non-empty RFC 9110 HTTP token without whitespace or control characters, `proxy_url` must be empty unless `proxy_mode` is `HttpProxyMode::Custom` (and when custom must be a valid `http://`, `socks://`, `socks5://`, or `socks5h://` `host:port` URL without credentials, path, query, or fragment), header syntax is validated, and a specified timeout must be positive.
Custom methods override `HttpRequest::method` and allow request bodies for non-GET/HEAD verbs such as WebDAV `PROPFIND` or `MKCOL`.
When a platform transport cannot honor a requested proxy mode, proxy scheme, redirect policy, or custom method, it reports `HttpErrorCode::Unsupported` before issuing the network request rather than silently falling back to a direct connection.

## Progress

`HttpProgress::transferred_bytes` is monotonic for each direction.
Upload progress is the logical request body accepted or handed to the platform, not server acknowledgement.
The shared state clamps redirect replays and native over-reporting to the request body size.
An early server response is allowed before the logical upload reaches its total.

Download progress advances immediately before a chunk is returned to `ReadAsync()`.
The buffered `SendAsync()` path uses those same reads, so its progress counts the exact bytes appended to `HttpResponse::body`.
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
};

class HttpTransportOperation {
public:
  virtual void RequestRead() = 0;
  virtual void Cancel() noexcept = 0;
};

class HttpTransport {
public:
  virtual std::shared_ptr<HttpTransportOperation>
  Start(HttpRequest request, bool require_incremental_response, HttpTransportCallbacks callbacks) = 0;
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

Calling `ReadAsync()` reserves the single stream-operation slot synchronously before returning its lazy Task.
Destroying an unstarted read Task releases that reservation without canceling the response; canceling a suspended body read cancels the complete HTTP operation.
The asynchronous stream backend owns the single-operation reservation. The HTTP read guard handles transport cancellation while a read is in flight.
During CopyToAsync(), the input reservation also requests source cancellation if the task is destroyed while waiting for output. Discarding an unstarted copy releases both reservations without canceling either endpoint.
EOF is cached and subsequent reads return empty `Bytes`; a failed stream cannot be reused.
Destroying an unfinished `HttpResponseStream` reaches the same idempotent platform cancellation path.

The optional HuxerUI deadline covers request start through stream EOF, including redirects and idle time between reads.
A timeout received after headers is retained until the next `ReadAsync()`.
Task cancellation remains distinct from `HttpError`: it detaches the continuation and does not resume application code.

## Platform transports

Windows uses one asynchronous WinHTTP session per Runtime for `HttpProxyMode::System`, and per-request sessions for `HttpProxyMode::Direct` (`WINHTTP_ACCESS_TYPE_NO_PROXY`) and HTTP `HttpProxyMode::Custom` (`WINHTTP_ACCESS_TYPE_NAMED_PROXY`).
Because WinHTTP does not natively support SOCKS proxies, `socks://` and `socks5://` custom proxies fail before opening a connection with `HttpErrorCode::Unsupported`.
`WinHttpOpenRequest` receives the normalized uppercase effective method, including custom verbs such as `PROPFIND` and `MKCOL`.
It publishes final metadata from `HEADERS_AVAILABLE`, performs one `WinHttpReadData` per requested native read, and keeps callback context alive until `HANDLE_CLOSING`.
`HttpRedirectPolicy::Manual` sets `WINHTTP_OPTION_REDIRECT_POLICY_NEVER` so 3xx responses are returned directly; `Follow` and `FollowSameOriginOnly` inspect `WINHTTP_CALLBACK_STATUS_REDIRECT` to strip sensitive credential headers (`Authorization`, `Proxy-Authorization`, `Cookie`) across origins, refuse cross-origin redirects that would forward a non-empty body, and block cross-origin hops under `FollowSameOriginOnly`.
Its thread-pool deadline covers the whole stream.
WinHTTP handles optional gzip or deflate decoding, and download totals are omitted when decoding makes content length unreliable.

`LinuxHttpWorker` owns one libsoup 3 session on its private GLib network thread for `HttpProxyMode::System`.
`HttpProxyMode::Direct` and `HttpProxyMode::Custom` create a lightweight per-request `SoupSession` configured with a `GSimpleProxyResolver` (`direct://` or the normalized proxy URI) so the shared session's system proxy configuration is never mutated; SOCKS proxy schemes verify `g_proxy_get_default_for_protocol` availability before connecting and report `HttpErrorCode::Unsupported` when unavailable.
`soup_message_new` sends the normalized effective method, including custom verbs such as `PROPFIND` and `MKCOL`.
Messages set `SOUP_MESSAGE_NO_REDIRECT` and handle redirects explicitly in a bounded hop loop (up to 20 hops) sharing one `GCancellable` and total deadline, returning 3xx responses directly in `Manual` mode, stripping sensitive credential headers on cross-origin hops in `Follow` mode, refusing cross-origin hops that would forward a non-empty body, and blocking cross-origin hops in `FollowSameOriginOnly` mode.
It opens responses with `soup_session_send_async` and performs one `GInputStream` read per demand.
The GLib deadline and `GCancellable` remain active while a stream is idle.
The distribution-provided libsoup and GLib dependencies remain system packages.

Android uses `HttpURLConnection` on a bounded Java executor for standard methods supported by `HttpURLConnection` (`GET`, `HEAD`, `POST`, `PUT`, `DELETE`, `OPTIONS`), with `setInstanceFollowRedirects(false)` and an explicit bounded redirect loop (up to 5 hops) that enforces the redirect policy and cross-origin credential and body rules.
`HttpProxyMode::System` uses `openConnection()`, `HttpProxyMode::Direct` uses `openConnection(Proxy.NO_PROXY)`, and `HttpProxyMode::Custom` uses an HTTP or SOCKS `java.net.Proxy`.
For methods rejected by `HttpURLConnection.setRequestMethod` (including `PATCH`, `PROPFIND`, `MKCOL`, and other custom RFC 9110 verbs), `HuxerUIHttpRequest` uses an HTTP/1.1 `Socket` / `SSLSocket` transport branch backed by `HttpsURLConnection.getDefaultSSLSocketFactory()` and `HttpsURLConnection.getDefaultHostnameVerifier()` (preserving default Android TLS certificate and hostname verification), supporting `http://` and `https://`, HTTP `CONNECT` tunnels and SOCKS proxies, `Content-Length` and `Transfer-Encoding: chunked` decoding, bounded pull-based reads, total deadlines, and cancellation via socket closure.
Connection setup and each requested body read occupy workers only while work is active; an idle stream does not reserve a worker thread.
Each request retains worker ownership through callback publication, then atomically hands off pending demand or becomes idle.
Worker handles are registered before executor submission, and resource registration shares the terminal-state lock so cancellation also retires resources acquired late.
JNI publishes headers, body chunks, progress, and one terminal event (including `Unsupported`) through the same native operation handle.

Web uses Fetch and `ReadableStreamDefaultReader` when available.
Because browser Fetch cannot bypass or override the browser's proxy configuration and cannot inspect cross-origin redirect targets, `HttpProxyMode::Direct`, `HttpProxyMode::Custom`, `HttpRedirectPolicy::FollowSameOriginOnly`, and Fetch-forbidden methods (`CONNECT`, `TRACE`, `TRACK`) return `HttpErrorCode::Unsupported` before starting a request.
Other valid custom methods such as `PROPFIND` and `MKCOL` are forwarded directly to Fetch, subject to browser CORS preflight and security rules.
`HttpRedirectPolicy::Manual` maps to Fetch `redirect: "manual"`; when the browser returns an `opaqueredirect` response, HuxerUI publishes status `0`, empty headers, and an empty body cleanly for both `SendAsync()` and `SendStreamAsync()`.
`SendStreamAsync()` returns `Unsupported` before headers when the browser cannot expose a readable body stream.
The internal buffered `SendAsync()` path may fall back to `Response.arrayBuffer()` on such a browser without creating another public result path.
`AbortController` and a separate timer remain active through EOF.
Browser CORS, forbidden-header, credential, redirect, and visible-response-header rules are preserved.

iOS and macOS each own a Foundation transport in their platform directory.
Each operation uses an ephemeral `NSURLSession` with a serial delegate queue and publishes body data directly in delegate order.
`NSMutableURLRequest.HTTPMethod` receives the normalized effective method, including custom verbs such as `PROPFIND` and `MKCOL`.
`HttpProxyMode::Direct` and `HttpProxyMode::Custom` (HTTP and SOCKS) configure `NSURLSessionConfiguration.connectionProxyDictionary` on that per-request ephemeral configuration using CFNetwork proxy keys (`HTTPEnable`, `HTTPSEnable`, `SOCKSEnable`, `ProxyAutoConfigEnable`, `ProxyAutoDiscoveryEnable`) without mutating shared sessions or referencing iOS-unavailable CFNetwork symbol macros.
`URLSession:task:willPerformHTTPRedirection:newRequest:completionHandler:` enforces `HttpRedirectPolicy`, returning 3xx responses when `Manual`, stripping sensitive credential headers across origins under `Follow`, refusing cross-origin redirects that would forward a non-empty body, and blocking cross-origin hops under `FollowSameOriginOnly`.
It holds at most one backpressure suspension after headers or body delivery, and releases that suspension when more data is requested.
Already in-flight callbacks remain deliverable without adding another suspension; native suspend and resume calls are ordered with their state changes under the operation mutex.
A dispatch deadline remains active while the native task is suspended.
The configuration disables persistent cookies and URL caching without weakening App Transport Security or sandbox policy.

No transport uses `RunWorker` as a general networking scheduler.
Windows, iOS, macOS, Web, and libsoup use their native asynchronous facilities; Android retains its bounded Java network executor.
These choices do not extend platform lifecycle or grant background execution.
Android and iOS applications need explicit background-task or background-transfer capabilities when work must continue through application suspension.
On macOS, ordinary requests follow the application's process lifetime and system scheduling rather than the mobile suspension contract.

## Redirects, proxies, and content decoding

`HttpRequest::redirect_policy` selects `HttpRedirectPolicy::Follow` (default), `HttpRedirectPolicy::FollowSameOriginOnly`, or `HttpRedirectPolicy::Manual`.
When redirects are followed automatically, only the final URL, status, headers, and body are exposed and intermediate redirect bodies do not contribute download progress.
When `Manual` is selected, 3xx responses are returned as normal `HttpResponse` or `HttpResponseStream` values with their headers (including `Location`, subject to Fetch opaque-redirect restrictions on Web).
Origin comparison compares lowercase scheme, lowercase host, and effective port (80 for HTTP, 443 for HTTPS).
On cross-origin redirects under `Follow`, native transports strip `Authorization`, `Proxy-Authorization`, and `Cookie` headers for that hop and all subsequent hops, and refuse with `HttpErrorCode::Transport` when a redirect (such as 307/308 or a non-POST 301/302) would forward a non-empty request body across origins.
Under `FollowSameOriginOnly`, cross-origin redirects fail with `HttpErrorCode::Transport` (and Web returns `HttpErrorCode::Unsupported`).
The request timeout includes redirect handling, and upload progress remains a logical-body count even when a transport replays the body on same-origin redirects.

`HttpRequest::proxy_mode` selects `HttpProxyMode::System` (default), `HttpProxyMode::Direct`, or `HttpProxyMode::Custom` with `HttpRequest::proxy_url`.
Supported proxy URL schemes are `http://`, `socks://`, `socks5://`, and `socks5h://` (normalized to `socks5://` where applicable) in `<scheme>://<host>:<port>` form without credentials, path, query, or fragment.
Platform support boundaries:

| Platform | Custom verbs (`PROPFIND`/`MKCOL`) | `Direct` proxy | `Custom` HTTP proxy | `Custom` SOCKS/SOCKS5 proxy | `FollowSameOriginOnly` | `Manual` redirect |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| Windows (WinHTTP) | Supported | Supported | Supported | `Unsupported` | Supported | Supported (3xx + `Location`) |
| Linux (libsoup 3) | Supported | Supported | Supported | Supported (when GIO SOCKS proxy is available; else `Unsupported`) | Supported | Supported (3xx + `Location`) |
| macOS (NSURLSession) | Supported | Supported | Supported | Supported | Supported | Supported (3xx + `Location`) |
| iOS (NSURLSession) | Supported | Supported | Supported | Supported | Supported | Supported (3xx + `Location`) |
| Android (HttpURLConnection + Socket/SSLSocket) | Supported | Supported | Supported (HTTP + CONNECT) | Supported | Supported | Supported (3xx + `Location`) |
| Web (Fetch) | Supported except `CONNECT`/`TRACE`/`TRACK` (`Unsupported`) | `Unsupported` | `Unsupported` | `Unsupported` | `Unsupported` | Supported (`redirect: "manual"`, opaque redirect -> status `0`) |

Content decoding also remains platform-managed.
The shared layer does not implement gzip, deflate, Brotli, or another parallel decoder.
This preserves the platform's header and byte-delivery contract and prevents a second body pipeline.

## Deliberate limits

Request bodies remain owned in-memory `Bytes`; streaming and resumable uploads are not part of this contract.
`SendAsync()` remains intended for ordinary API responses that fit in memory, while `SendStreamAsync()` allows bounded consumption without implying a file destination.
Implicit file transfers, background transfer, retry policy, interceptors, WebSocket, certificate pinning, a framework cookie jar, and persistent HTTP caching remain separate capabilities.

## Validation

Shared Runtime tests verify synchronous validation (including custom method tokens, effective GET/HEAD body rejection, custom proxy URLs, and invalid enum values), binary preservation, headers-first completion, caller-selected read bounds, pre- and post-header errors, logical progress, UI-thread callbacks, cancellation, late events, and unsupported adapters.
Windows loopback tests verify WinHTTP request conversion, custom verbs (`PROPFIND`/`MKCOL`), manual redirects, `Direct` and explicit HTTP proxies, `Unsupported` for SOCKS proxies, cross-origin `Authorization` stripping, pull-based body reads, reliable length metadata, deadlines, cancellation, and invalid UTF-8 handling.
Linux loopback tests verify binary bodies, custom verbs (`PROPFIND`/`MKCOL`), manual redirects, `Direct` bypassing environment proxies, explicit HTTP and SOCKS5 proxies, cross-origin `Authorization` stripping and cross-origin body refusal, `FollowSameOriginOnly`, repeated headers, redirects, HTTP statuses, transport failures, deadlines, cancellation races, and transport shutdown.
Android request tests run the production Java class against both loopback `ServerSocket` fixtures and controlled mock connections via JNI to verify `PROPFIND`/`MKCOL`, chunked responses, `Direct` and explicit HTTP/SOCKS5 proxies, manual redirects, cross-origin `Authorization` stripping and body refusal, reentrant and cross-thread demand, byte order, cancellation, deadlines, late resource acquisition, and executor rejection.
Host builds with a JDK and JNI headers register these checks as `HuxerUIAndroidHttpTests`.
macOS loopback tests verify custom verbs (`PROPFIND`/`MKCOL`), manual redirects, `Direct` and explicit HTTP proxies, cross-origin `Authorization` stripping, coalesced in-flight delivery, byte order, EOF, and cancellation or deadlines while idle and while awaiting data.
Android and Web builds also validate their language boundary and generated platform artifact; Apple behavior requires macOS or iOS validation and Windows behavior requires a Windows build environment.
