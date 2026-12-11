# HTTP Client

`HttpClient` is a per-window root service backed by each platform's networking stack. Requests run via `Task`, and continuations and progress callbacks execute on the owning Runtime UI thread.

## Sending requests

`SendAsync()` resolves once final response headers arrive; read the body separately:

```cpp
Task<HttpResult<HttpResponse>> CreateItem(const std::shared_ptr<HttpClient>& http) {
  co_return co_await http->SendAsync({
      .url = "https://api.example.com/items",
      .method = HttpMethod::Post,
      .headers = {{"Content-Type", "application/json; charset=utf-8"}},
      .body = R"({"name":"example"})",
  });
}
```

`HttpResult<T>::Succeeded()` separates a received HTTP response (including 4xx/5xx, inspected with `result->StatusCode()`) from pre-header transport failures (`HttpError`). Assign `Bytes`, string literals, `std::string`, or `std::string_view` directly to `HttpRequest::body` (`HttpBody` owns its bytes, including embedded nulls; set `Content-Type` yourself).

## Streaming uploads

Use `HttpBody::FromStream()` to upload a file or custom `AsyncInputStream` (via `AsyncInputStream::FromReader()`) incrementally without buffering the whole payload:

```cpp
Task<HttpResult<HttpResponse>> UploadArchive(const std::shared_ptr<HttpClient>& http, File source) {
  co_return co_await http->SendAsync({
      .url = "https://api.example.com/archive",
      .method = HttpMethod::Put,
      .headers = {{"Content-Type", "application/octet-stream"}},
      .body = HttpBody::FromStream([source = std::move(source)] { return source.OpenReadAsync(); }),
  });
}
```

The transport invokes the opener on the application thread when ready and streams in bounded chunks. Pass the optional exact byte count as the second argument to supply upload `total_bytes`, and let the transport manage framing headers. Streams are read once: redirects or auth challenges that require replaying the body fail (redirects changing to bodyless GET can still follow where supported), and Web uploads depend on browser Fetch streaming support.

## Reading responses

Use `response.ReadBytesAsync()` or `response.ReadStringAsync()` (validating UTF-8, reporting `IoErrorCode::InvalidEncoding` on invalid text) for small payloads, or stream from `response.Body()` for downloads:

```cpp
Task<bool> DownloadArchive(const std::shared_ptr<HttpClient>& http, File destination) {
  HttpResult<HttpResponse> opened = co_await http->SendAsync({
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

  AsyncOutputStream file = std::move(output).Value();
  auto copied = co_await opened->Body().CopyToAsync(file, 64 * 1024);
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

Keep `HttpResponse` alive and await each read sequentially (`ReadAsync(maximum_bytes)` returns 1 to `maximum_bytes` arbitrary binary bytes, with empty `Bytes` signaling EOF; reusing a failed stream, overlapping reads, or accessing a moved-from stream throws `std::logic_error`). Post-header read failures return `IoError` while status and headers stay readable; destroying an unfinished response or canceling a pending read cancels the transfer. `max_response_bytes` caps decoded delivered bytes (`0` allows only empty bodies; exceeding cancels with `IoErrorCode::TooLarge`). Web requires a readable Fetch stream for bodies.

## Transfer progress

Pass an optional progress callback to `SendAsync()`:

```cpp
HttpResult<HttpResponse> result = co_await http->SendAsync(
    {.url = "https://api.example.com/archive"},
    [](HttpProgress progress) {
      if (progress.kind == HttpProgressKind::Download) {
        UpdateDownloadedBytes(progress.transferred_bytes, progress.total_bytes);
      }
    });
```

Upload progress counts bytes accepted by the platform transport (early responses like 401/413 may omit a final upload callback; redirect replays never exceed the buffered size; streamed requests use the declared length if provided). Download progress counts exact decoded bytes consumed by body reads, supplying `total_bytes` only when reliable (omitted if decoded length disagrees). Progress is monotonic with unspecified cadence; throwing from the callback cancels the transfer and rethrows into the awaiting `Task`.

## Redirects, decoding, and lifetime

`HttpRedirectPolicy::Follow` (default) strips caller-supplied `Authorization`, `Proxy-Authorization`, and `Cookie` headers across origin changes (scheme, host, or effective port; Web Fetch enforces browser rules). `FollowSameOriginOnly` fails on cross-origin redirects, and `Manual` returns redirect responses directly; both report `Unsupported` on Web. Compression is platform-managed without a second gzip layer.

`timeout` bounds the full operation from start through EOF (including redirects and gaps between reads; `std::nullopt` disables the HuxerUI deadline while platform/network limits still apply). `read_idle_timeout` bounds each pending body read waiting for data after headers. `custom_method` accepts a case-sensitive HTTP token (subject to platform stack support), and `proxy` defaults to system routing (native backends also accept direct routing or an HTTP proxy URL such as `http://proxy.example.com:8080`; Web uses the browser).

Transports run on native async stacks or private network executors (not `RunWorker`). Mobile requests do not extend background execution across suspension (use system tasks for work that must survive backgrounding); macOS follows normal desktop process lifetime. Invalid request config (non-HTTP/HTTPS URLs, non-empty GET/HEAD bodies, invalid header characters, non-positive timeouts) throws `std::invalid_argument` synchronously from `SendAsync()`. Retries, resumable uploads, WebSockets, certificate pinning, and framework cookie jars are out of scope. See [HTTP Client Design](../design/http.md).
