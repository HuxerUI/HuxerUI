# HTTP Client

HuxerUI provides `HttpClient` as a per-window root service backed by each platform's networking stack.
Requests use `Task`, and continuations and progress callbacks run on the owning Runtime UI thread.

## Buffered requests

`SendAsync()` is the compact API for an ordinary request whose complete response should be retained in memory:

```cpp
Bytes Utf8Bytes(std::string_view text) {
  const auto bytes = std::as_bytes(std::span<const char>(text.data(), text.size()));
  return Bytes(bytes.begin(), bytes.end());
}

Task<HttpResult<HttpResponse>> CreateItem(const std::shared_ptr<HttpClient>& http) {
  co_return co_await http->SendAsync({
      .url = "https://api.example.com/items",
      .method = HttpMethod::Post,
      .headers = {{"Content-Type", "application/json; charset=utf-8"}},
      .body = Utf8Bytes(R"({"name":"example"})"),
  });
}
```

`HttpResult<T>::Succeeded()` distinguishes a received HTTP response from a transport error.
Status codes such as 404 and 500 are valid responses and remain available through `Value()`.
Timeouts, transport failures, and unsupported adapters produce `HttpError`.

HTTP bodies use `Bytes` because their content is binary regardless of `Content-Type`.
The HTTP layer preserves empty bodies, embedded null bytes, and byte sequences that are not valid UTF-8.
It does not infer an encoding, parse JSON, or decode application response formats.

## Custom HTTP methods

Standard methods use `HttpRequest::method` (`HttpMethod`).
For protocol extensions such as WebDAV (`PROPFIND`, `MKCOL`, `COPY`, `MOVE`, `LOCK`, `UNLOCK`), set `HttpRequest::custom_method` to a non-empty RFC 9110 HTTP token:

```cpp
Task<HttpResult<HttpResponse>> ListWebDavCollection(const std::shared_ptr<HttpClient>& http) {
  co_return co_await http->SendAsync({
      .url = "https://dav.example.com/files/",
      .headers = {{"Depth", "1"}, {"Content-Type", "application/xml; charset=utf-8"}},
      .body = Utf8Bytes(R"(<?xml version="1.0" encoding="utf-8"?><D:propfind xmlns:D="DAV:"><D:allprop/></D:propfind>)"),
      .custom_method = "PROPFIND",
  });
}
```

When `custom_method` is set, it overrides `method` and is normalized to uppercase ASCII by each platform transport.
Non-empty request bodies are allowed for all effective methods except `GET` and `HEAD`.
Invalid tokens (empty strings, whitespace, control characters, or non-token delimiters) throw `std::invalid_argument` synchronously before a Task is returned.
On Web, Fetch-forbidden methods (`CONNECT`, `TRACE`, `TRACK`) fail with `HttpErrorCode::Unsupported`; other valid custom methods are forwarded to Fetch subject to browser CORS rules.

## Proxy control

`HttpRequest::proxy_mode` controls proxy routing per request without mutating global client or process settings:

- `HttpProxyMode::System` (default): follows the platform's system or environment proxy settings.
- `HttpProxyMode::Direct`: forces a direct connection bypassing system and environment proxies.
- `HttpProxyMode::Custom`: routes the request through `HttpRequest::proxy_url`.

`HttpRequest::proxy_url` must be empty when `proxy_mode` is `System` or `Direct`.
When `proxy_mode` is `Custom`, `proxy_url` is validated synchronously and must use `<scheme>://<host>:<port>` (with bracketed IPv6 literals such as `http://[::1]:8080`) using `http://`, `socks://`, `socks5://`, or `socks5h://`, with a port in `1..65535` and no embedded credentials, path, query, or fragment.

Platform proxy boundaries are strict: when a backend cannot honor a requested proxy mode or scheme, it returns `HttpErrorCode::Unsupported` before connecting instead of falling back to a direct connection:

- Windows (WinHTTP): supports `System`, `Direct`, and `http://` custom proxies; SOCKS custom proxies return `HttpErrorCode::Unsupported`.
- Linux (libsoup 3): supports `System`, `Direct`, `http://`, and `socks://` / `socks5://` custom proxies (returning `HttpErrorCode::Unsupported` if GIO has no SOCKS proxy provider).
- macOS and iOS (`NSURLSession`): support `System`, `Direct`, `http://`, and `socks://` / `socks5://` custom proxies via per-request ephemeral session proxy dictionaries.
- Android (`HttpURLConnection` and HTTP/1.1 `Socket`/`SSLSocket`): supports `System`, `Direct`, `http://` (including HTTPS `CONNECT` tunneling), and `socks://` / `socks5://` custom proxies.
- Web (Fetch): supports `System` only; `Direct` and `Custom` return `HttpErrorCode::Unsupported`.

## Streaming responses

`SendStreamAsync()` returns after the final response headers are available and before the response body reaches EOF.
The response body is an `AsyncInputStream`, so the consumer chooses the maximum size of every read or copy buffer:

```cpp
Task<bool> DownloadArchive(const std::shared_ptr<HttpClient>& http, File destination) {
  HttpResult<HttpResponseStream> opened = co_await http->SendStreamAsync({
      .url = "https://api.example.com/archive",
  });
  if (!opened.Succeeded()) {
    ReportHttpError(opened.Error());
    co_return false;
  }

  auto output = co_await destination.OpenWriteAsync();
  if (!output.Succeeded()) {
    ReportIoError(output.Error());
    co_return false;
  }

  HttpResponseStream response = std::move(opened).Value();
  AsyncOutputStream file = std::move(output).Value();
  auto copied = co_await response.Body().CopyToAsync(file, 64 * 1024);
  if (!copied.Succeeded()) {
    ReportIoError(copied.Error());
    co_return false;
  }
  auto closed = co_await file.CloseAsync();
  if (!closed.Succeeded()) {
    ReportIoError(closed.Error());
    co_return false;
  }
  co_return true;
}
```

Only one `ReadAsync()` or `CopyToAsync()` operation may be pending on an input stream, and only one write or close may be pending on an output stream.
`ReadAsync(maximum_bytes)` returns between 1 and `maximum_bytes` owned bytes, with empty `Bytes` representing EOF.
Chunks are arbitrary binary boundaries and do not preserve text, JSON, multipart, or application-record boundaries.
Sequential reads preserve response byte order, including when the next read starts immediately after the preceding one completes.
Reading after EOF remains an empty success; reusing a failed stream, overlapping operations, or accessing a moved-from stream throws `std::logic_error`.

An error before final headers appears in `HttpResult<HttpResponseStream>`.
An error after headers appears as `IoError` in the body operation’s `IoResult`, so status and headers remain available as soon as the platform has received them.
Destroying an unfinished stream cancels it, and canceling a Task suspended in `ReadAsync()` or `CopyToAsync()` cancels the complete HTTP operation.

## Transfer progress

Both request forms accept an optional progress callback:

```cpp
HttpResult<HttpResponse> result = co_await http->SendAsync(
    {.url = "https://api.example.com/archive"},
    [](HttpProgress progress) {
      if (progress.kind == HttpProgressKind::Download) {
        UpdateDownloadedBytes(progress.transferred_bytes, progress.total_bytes);
      }
    });
```

Upload progress counts request bytes accepted by the platform transport, not bytes acknowledged by the server.
An early response such as 401 or 413 may arrive without a final upload callback.
Redirect replays never make the logical uploaded count exceed `HttpRequest::body.size()`.

Download progress counts the exact bytes returned by `ReadAsync()` or accumulated into `HttpResponse::body`.
Those bytes reflect any automatic decoding performed by the current platform transport.
`total_bytes` is present only when the platform exposes a reliable total for that same delivered representation.
If delivered bytes contradict a reported total, later progress omits the total instead of reporting an impossible fraction.
Progress is monotonic, but callback frequency is intentionally unspecified.
Throwing from a progress callback cancels the operation and rethrows from the current Task.

## Redirects, decoding, and lifetime

`HttpRequest::redirect_policy` controls redirect behavior per request:

- `HttpRedirectPolicy::Follow` (default): follows 301, 302, 303, 307, and 308 redirects automatically, exposing only the final response URL, status, headers, and body (intermediate redirect bodies do not contribute download progress).
- `HttpRedirectPolicy::FollowSameOriginOnly`: follows only same-origin redirects (matching scheme, host, and effective port) and fails cross-origin redirects with `HttpErrorCode::Transport`. Not supported on Web (`HttpErrorCode::Unsupported`).
- `HttpRedirectPolicy::Manual`: returns 3xx responses directly as normal `HttpResponse` or `HttpResponseStream` values with their `Location` header so the application can decide whether to follow. On Web, browser Fetch `redirect: "manual"` may produce an opaque redirect response (`status_code == 0`, empty headers and body).

When redirects are followed across origins (any change in scheme, host, or effective port):

- Sensitive credential headers (`Authorization`, `Proxy-Authorization`, `Cookie`) are automatically stripped on the cross-origin hop and all subsequent hops.
- Cross-origin redirects that would forward a non-empty request body (such as 307/308 or non-POST 301/302) are refused with `HttpErrorCode::Transport` instead of leaking request payloads to another origin.
- Platform redirect hop limits and browser security rules still apply.

Compression remains platform-managed.
HuxerUI does not add a second gzip pipeline, and a download total is omitted when an encoded content length cannot describe the delivered bytes reliably.

The optional request timeout covers the operation from start through body EOF, including redirects and time spent between stream reads.
`std::nullopt` disables the HuxerUI deadline but cannot disable failures imposed by the operating system, browser, or network stack.

HTTP transports use their native asynchronous facilities or their existing private network executor.
They do not use `RunWorker`.
Ordinary Android and iOS requests do not acquire background-execution time; applications that must continue through suspension use an explicit platform background task or background transfer capability.
macOS requests follow the application's normal process lifetime and system scheduling rather than the mobile suspension contract.

URLs must be absolute HTTP or HTTPS URLs.
Effective GET and HEAD requests reject nonempty bodies; custom methods must be valid RFC 9110 tokens; custom proxy URLs must be valid `http://`, `socks://`, `socks5://`, or `socks5h://` `host:port` URLs (and `proxy_url` must be empty for `System` and `Direct`); header names and values reject invalid protocol characters; specified timeouts must be positive.
Invalid request configuration throws `std::invalid_argument` synchronously from `SendAsync()` or `SendStreamAsync()`.

Retries, resumable or streaming uploads, implicit file transfers, WebSocket, certificate pinning, proxy authentication credentials, and a framework-owned cookie jar remain outside this API.
See [HTTP Client Design](../design/http.md) for transport ownership and concurrency contracts.
