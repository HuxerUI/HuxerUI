#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <huxerui/data.h>
#include <huxerui/stream.h>
#include <huxerui/task.h>

namespace huxerui {

namespace detail {
class HttpOperation;
class HttpTransport;
struct HttpBodyAccess;
struct ApplicationRuntimeState;
} // namespace detail

/// HTTP request methods supported by HttpClient.
enum class HttpMethod {
  Get,     ///< Retrieves a representation without a request body.
  Head,    ///< Retrieves response metadata without a response body.
  Post,    ///< Submits the request body to the target resource.
  Put,     ///< Replaces the target resource with the request body.
  Patch,   ///< Applies a partial update from the request body.
  Delete,  ///< Requests deletion of the target resource.
  Options, ///< Requests the communication options for the target resource.
};

/// Proxy routing mode for one HTTP request.
enum class HttpProxyMode {
  System, ///< Uses the platform's default system or environment proxy settings.
  Direct, ///< Bypasses system and environment proxy settings and connects directly.
  Custom, ///< Routes the request through the configured proxy URL.
};

/// Proxy selection for one HTTP request.
struct HttpProxy {
  /// Defaults to the platform's proxy settings.
  HttpProxyMode mode = HttpProxyMode::System;
  /// Absolute HTTP proxy URL with a host and port. Supply only in Custom mode.
  std::string url{};
};

/// Redirect handling policy for one HTTP request.
enum class HttpRedirectPolicy {
  /// Automatically follows redirects and strips caller-supplied credentials when the origin changes.
  Follow,
  /// Automatically follows only same-origin redirects (matching scheme, host, and effective port) and fails
  /// cross-origin redirects with HttpErrorCode::Transport. Web Fetch cannot provide this policy.
  FollowSameOriginOnly,
  /// Returns redirect responses with their headers. Web Fetch cannot provide this policy.
  Manual,
};

/// An owned HTTP request body, supplied as buffered bytes or opened on demand as an asynchronous stream.
class HttpBody final {
public:
  /// Creates an empty body.
  HttpBody() = default;

  /// Takes ownership of buffered bytes. The transport can replay them if the request is redirected.
  HttpBody(Bytes bytes);

  /// Copies all string bytes, including embedded nulls. The caller supplies any Content-Type header.
  HttpBody(const std::string& text);

  /// Copies the bytes in the given view.
  HttpBody(std::string_view text);

  /// Copies a null-terminated string up to its terminator. A null pointer throws std::invalid_argument.
  HttpBody(const char* text);

  /// Declares a body opened once on the application thread when the transport needs data.
  /// Redirects or authentication challenges that require replaying the stream fail.
  /// @param open Returns a fresh unread stream for the request. An empty function throws std::invalid_argument.
  /// @param content_length Exact byte count when known. The transport sets Content-Length or Transfer-Encoding.
  static HttpBody FromStream(std::function<Task<IoResult<AsyncInputStream>>()> open,
                             std::optional<std::uint64_t> content_length = std::nullopt);

private:
  struct Stream {
    std::function<Task<IoResult<AsyncInputStream>>()> open;
    std::optional<std::uint64_t> content_length;
  };

  std::variant<Bytes, Stream> value_{};

  friend struct detail::HttpBodyAccess;
};

/// One HTTP header field. Names compare case-sensitively as stored even though HTTP field-name matching is
/// case-insensitive.
struct HttpHeader {
  /// The field name without a trailing colon. HttpClient rejects empty names and invalid HTTP token characters.
  std::string name;

  /// The field value. HttpClient rejects embedded null, carriage-return, and line-feed characters.
  std::string value;

  /// Compares the stored name and value exactly.
  bool operator==(const HttpHeader&) const = default;
};

/// A complete, owned HTTP request declaration.
///
/// HttpClient validates the declaration synchronously before returning a Task. The URL must be absolute and use HTTP
/// or HTTPS, effective GET and HEAD requests have no body, custom methods are RFC 9110 tokens, and specified
/// timeouts are positive.
struct HttpRequest {
  /// The absolute HTTP or HTTPS URL. Redirects may cause HttpResponse::Url() to differ from this value.
  std::string url;

  /// The request method. GET is used by default. Overridden when custom_method is set.
  HttpMethod method = HttpMethod::Get;

  /// Optional custom HTTP method token (for example "PROPFIND" or "MKCOL"). When set, overrides method.
  /// Must be a non-empty RFC 9110 HTTP token without whitespace or control characters.
  std::optional<std::string> custom_method{};

  /// Request headers in declaration order. Repeated field names are preserved.
  std::vector<HttpHeader> headers{};

  /// The owned request body. Assign bytes or text directly, or use HttpBody::FromStream().
  HttpBody body{};

  /// The deadline for the complete operation, including redirects and streamed body reads. std::nullopt disables the
  /// HuxerUI deadline but cannot disable platform- or network-imposed failures.
  std::optional<std::chrono::milliseconds> timeout = std::chrono::milliseconds{30000};

  /// Maximum time a pending response-body read can wait for data. Unset relies on the overall timeout.
  std::optional<std::chrono::milliseconds> read_idle_timeout{};

  /// Maximum decoded response body size. Zero allows an empty body and an unset value leaves the size unlimited.
  std::optional<std::uint64_t> max_response_bytes{};

  /// Redirect handling policy for this request.
  HttpRedirectPolicy redirect_policy = HttpRedirectPolicy::Follow;

  /// System, direct, or explicit proxy routing for this request.
  HttpProxy proxy{};
};

/// Categories of failures that prevent an HTTP operation from producing its requested result.
enum class HttpErrorCode {
  Transport,   ///< URL loading, TLS, connection, protocol, or platform transport failure.
  Timeout,     ///< The request deadline elapsed before response headers arrived.
  Unsupported, ///< The current platform adapter cannot provide the requested HTTP capability.
};

/// A structured HTTP operation failure.
struct HttpError {
  /// The stable error category for application decisions.
  HttpErrorCode code;

  /// An English diagnostic intended for logging or user-facing adaptation by the application.
  std::string message;

  /// Compares the error code and message exactly.
  bool operator==(const HttpError&) const = default;
};

/// An HTTP response or operation error, using the shared Result contract.
/// Succeeded() means a response is available, including HTTP 4xx and 5xx statuses. Use -> to access its members.
/// SendAsync() reports pre-header failures here. Response body operations return IoResult.
template <class T> using HttpResult = Result<T, HttpError>;

/// The transfer direction described by HttpProgress.
enum class HttpProgressKind {
  Upload,   ///< Request-body bytes handed to or accepted by the platform transport.
  Download, ///< Response-body bytes delivered to application code.
};

/// One monotonic transfer-progress observation.
///
/// Upload progress counts bytes accepted by the transport. Download progress counts bytes consumed from the response
/// body after platform decoding. Throwing from the callback cancels the request and rethrows from the current Task.
struct HttpProgress {
  /// The transfer direction for this observation.
  HttpProgressKind kind;

  /// Bytes transferred for this direction. Values never decrease within one logical request.
  std::uint64_t transferred_bytes = 0;

  /// A reliable total for the same delivered representation when known. Encoded, chunked, or otherwise ambiguous
  /// responses may omit it.
  std::optional<std::uint64_t> total_bytes;

  /// Compares all progress fields exactly.
  bool operator==(const HttpProgress&) const = default;
};

/// A move-only final HTTP response with a pull-based body.
///
/// HttpClient::SendAsync() returns after receiving the final headers. HTTP statuses such as 404 and 500 are valid
/// responses. Reads through Body(), ReadBytesAsync(), and ReadStringAsync() share one stream position. Keep the
/// response alive during reading and await each body operation before starting another. Destroying a response that
/// still owns an unfinished body cancels the transfer.
///
/// Example:
/// @code
/// Task<void> ConsumeResponse(HttpResponse response) {
///   while (true) {
///     auto result = co_await response.Body().ReadAsync(32 * 1024);
///     if (!result.Succeeded()) {
///       ReportIoError(result.Error());
///       co_return;
///     }
///     if (result->empty()) {
///       co_return;
///     }
///     ConsumeChunk(std::move(result).Value());
///   }
/// }
/// @endcode
class HttpResponse final {
public:
  /// The response owns its body stream and supports move-only access.
  HttpResponse(const HttpResponse&) = delete;
  HttpResponse& operator=(const HttpResponse&) = delete;

  /// Transfers ownership of the response operation. Accessing other after the move throws std::logic_error.
  HttpResponse(HttpResponse&& other) noexcept;

  /// Cancels any unfinished operation currently owned by this object, then transfers ownership from other.
  HttpResponse& operator=(HttpResponse&& other) noexcept;

  /// Releases the owned body stream, canceling the operation unless EOF or an error has already been consumed.
  ~HttpResponse();

  /// Returns the final URL after redirects. Throws std::logic_error when the response has been moved from.
  const std::string& Url() const;

  /// Returns the final HTTP status code. Throws std::logic_error when the response has been moved from.
  int StatusCode() const;

  /// Returns immutable final response headers whose lifetime is tied to this response operation. Throws
  /// std::logic_error when the response has been moved from.
  std::span<const HttpHeader> Headers() const;

  /// Returns the uniquely owned response body stream. The reference remains valid until this response is moved or
  /// destroyed. Accessing a moved-from response throws std::logic_error.
  AsyncInputStream& Body();

  /// Reads the remaining body bytes through EOF after any platform content decoding.
  /// @return A lazy task yielding owned bytes or a read error. The stream is reserved before return.
  /// @throws std::logic_error If the response has been moved from or the stream is failed or busy.
  Task<IoResult<Bytes>> ReadBytesAsync();

  /// Reads the remaining body through EOF and validates it as UTF-8.
  /// @return A lazy task yielding the original UTF-8 bytes as a string, InvalidEncoding, or a read error.
  /// @throws std::logic_error If the response has been moved from or the stream is failed or busy.
  Task<IoResult<std::string>> ReadStringAsync();

private:
  explicit HttpResponse(std::shared_ptr<detail::HttpOperation> operation);

  std::shared_ptr<detail::HttpOperation> operation_;
  AsyncInputStream body_;

  friend class detail::HttpOperation;
};

/// A client backed by its originating application's platform networking stack.
///
/// Construct on the active application thread after Runtime initialization begins, for example in an ApplicationHook.
/// Direct construction needs no UseService call or registration, so a business client can own HttpClient as a member.
/// UseService<HttpClient>() provides the framework's shared instance when no wrapper is needed. Each client remains
/// bound to its original Runtime and does not extend that Runtime's lifetime or attach to a replacement application.
///
/// SendAsync() performs asynchronous I/O. Its continuation and progress callbacks run on the application's thread and
/// may update captured State directly. Launch Tasks through a composition or application TaskScope, according to the
/// desired cancellation lifetime.
///
/// @code{.cpp}
/// class ProfileClient {
/// public:
///   Task<HttpResult<HttpResponse>> Load() const {
///     return http_.SendAsync({.url = base_url_ + "/profile"});
///   }
///
/// private:
///   std::string base_url_ = "https://api.example.com";
///   HttpClient http_;
/// };
///
/// AppOptions options{
///     .application_hooks = {
///         [](ApplicationContext& context) { context.Provide(std::make_shared<ProfileClient>()); },
///     },
/// };
/// @endcode
class HttpClient final {
public:
  HttpClient();
  /// Destroys the service handle. In-flight operations retain the platform transport until they finish or are canceled.
  ~HttpClient();

  /// HttpClient is an application-bound transport handle and cannot be copied or moved.
  HttpClient(const HttpClient&) = delete;
  HttpClient& operator=(const HttpClient&) = delete;
  HttpClient(HttpClient&&) = delete;
  HttpClient& operator=(HttpClient&&) = delete;

  /// Sends a request and returns when the final response headers are available.
  /// @param request Absolute URL, method, headers, and body owned by the resulting operation.
  /// @param progress Optional application-thread observer of upload progress and bytes consumed from the response.
  /// @return A lazy task yielding the response or a pre-header error. Body operations report later failures as IoError.
  /// @throws std::invalid_argument Synchronously if the request configuration is invalid.
  /// @throws std::logic_error If the originating application is no longer usable or the thread/context is wrong.
  Task<HttpResult<HttpResponse>> SendAsync(HttpRequest request, std::function<void(HttpProgress)> progress = {}) const;

private:
  explicit HttpClient(std::shared_ptr<detail::HttpTransport> transport);

  std::shared_ptr<detail::HttpTransport> transport_;
  std::weak_ptr<detail::ApplicationRuntimeState> application_;

  friend class Runtime;
};

} // namespace huxerui
