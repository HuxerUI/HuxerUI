# HTTP Client

HuxerUI provides `HttpClient` as a per-window root service backed by each platform's networking stack.
Requests use `Task`, and continuations and progress callbacks run on the owning Runtime UI thread.

## Sending requests

`SendAsync()` returns the response when the final headers are available. Read the body separately:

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

`HttpResult<T>::Succeeded()` distinguishes a received HTTP response from a transport error.
Status codes such as 404 and 500 are valid responses. After a successful result, use `result->StatusCode()` to read the status.
Failures before final headers produce `HttpError`.

Assign `Bytes`, a string literal, `std::string`, or `std::string_view` directly to `HttpRequest::body`. `HttpBody` owns the bytes, including any embedded nulls in a string or string view. The caller specifies the encoding and `Content-Type`.

## Streaming uploads

Set `HttpRequest::body` with `HttpBody::FromStream()` to send a file or another `AsyncInputStream` incrementally:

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

The transport opens the stream on the application thread when it needs the data and reads it in bounded chunks. The optional second argument to `FromStream()` declares the exact byte count and supplies the upload progress total. Let the transport set the framing headers. To stream from a custom callback, return an `AsyncInputStream` created with `AsyncInputStream::FromReader()` from the opener.

Each request reads the stream once. If a redirect or authentication challenge requires another copy of the same body, the request fails. A redirect that changes the request to a bodyless GET can still be followed when the platform permits it. Web uploads depend on streamed request support in Fetch and on the browser's transport and redirect rules.

## Reading responses

Read a small response through EOF with `response.ReadBytesAsync()` or `response.ReadStringAsync()`. String reads validate UTF-8 and report `IoErrorCode::InvalidEncoding` for invalid text.

For downloads or an ongoing stream, use `response.Body()` to choose the maximum size of each read or copy buffer:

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

All reading methods consume from the current body position. Await each operation before starting another and keep the response alive while reading.
`ReadAsync(maximum_bytes)` returns between 1 and `maximum_bytes` owned bytes, with empty `Bytes` representing EOF.
Chunks are arbitrary binary boundaries and do not preserve text, JSON, multipart, or application-record boundaries.
Sequential reads preserve response byte order, including when the next read starts immediately after the preceding one completes.
Reading after EOF remains an empty success; reusing a failed stream, overlapping operations, or accessing a moved-from stream throws `std::logic_error`.

Failures before final headers appear in `HttpResult<HttpResponse>`. Body operations return `IoError` after headers, and the response still provides its status and headers.
Destroying an unfinished response or canceling a suspended body read cancels its transfer.

`max_response_bytes` limits the bytes delivered after platform decoding. A limit of zero allows an empty response. An oversized response cancels the transfer and reports `IoErrorCode::TooLarge` from the body operation.

Web requires a readable Fetch stream for responses with a body.

## Transfer progress

`SendAsync()` accepts an optional progress callback:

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
Redirect replays never make the logical uploaded count exceed the buffered body size. For a streamed request, `total_bytes` is the declared length when supplied.

Download progress counts the exact bytes consumed by the response body operations.
Those bytes reflect any automatic decoding performed by the current platform transport.
`total_bytes` is present only when the platform exposes a reliable total for that same delivered representation.
If delivered bytes contradict a reported total, later progress omits the total instead of reporting an impossible fraction.
Progress is monotonic, but callback frequency is intentionally unspecified.
Throwing from a progress callback cancels the operation and rethrows from the current Task.

## Redirects, decoding, and lifetime

`HttpRedirectPolicy::Follow` is the default. When a redirect changes the scheme, host, or effective port, the SDK removes caller-supplied `Authorization`, `Proxy-Authorization`, and `Cookie` fields for that and subsequent hops. Browser Fetch applies its own rules to credentials and cookies. Transfer progress for followed redirects describes the final response.

`FollowSameOriginOnly` fails before following a cross-origin redirect. `Manual` returns the redirect status, headers, and body as the response. Both policies return `Unsupported` on Web because Fetch cannot provide these guarantees for arbitrary request URLs.

Compression remains platform-managed.
HuxerUI does not add a second gzip pipeline, and a download total is omitted when an encoded content length cannot describe the delivered bytes reliably.

The optional request timeout covers the operation from start through body EOF, including redirects and time spent between stream reads.
`std::nullopt` disables the HuxerUI deadline but cannot disable failures imposed by the operating system, browser, or network stack.

`read_idle_timeout` limits how long each pending body read waits for data after final headers, including when the overall timeout is disabled. Time between reads and reads served from the buffer do not count against it.

`custom_method` accepts a case-sensitive HTTP token. A platform may reject methods its networking stack cannot send. `proxy` defaults to system routing. Native adapters also accept direct routing or an explicit HTTP proxy URL such as `http://proxy.example.com:8080`. Web delegates proxy routing to the browser.

HTTP transports use their native asynchronous facilities or their existing private network executor.
They do not use `RunWorker`.
Ordinary Android and iOS requests do not acquire background-execution time; applications that must continue through suspension use an explicit platform background task or background transfer capability.
macOS requests follow the application's normal process lifetime and system scheduling rather than the mobile suspension contract.

URLs must be absolute HTTP or HTTPS URLs.
GET and HEAD reject nonempty bodies; header names and values reject invalid protocol characters; specified timeouts must be positive.
Invalid request configuration throws `std::invalid_argument` synchronously from `SendAsync()`.

Retries, resumable uploads, implicit file transfers, WebSocket, certificate pinning, and a framework-owned cookie jar remain outside this API.
See [HTTP Client Design](../design/http.md) for transport ownership and concurrency contracts.
