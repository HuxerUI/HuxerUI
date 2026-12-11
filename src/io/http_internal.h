#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/http.h>

namespace huxerui::detail {

/// Cancels active and idle HTTP operations while the application's native transport is still alive.
/// @param application Original application whose weak operation registrations are disconnected on its owning thread.
void DisconnectHttpOperations(ApplicationRuntimeState& application) noexcept;

enum class HttpProxyScheme {
  Http,
  Unsupported,
};

struct ParsedHttpProxy {
  HttpProxyScheme scheme = HttpProxyScheme::Http;
  std::string host;
  bool ipv6 = false;
  std::uint16_t port = 0;

  std::string Authority() const;

  std::string CanonicalUri() const;
};

struct HttpOrigin {
  std::string scheme;
  std::string host;
  std::uint16_t port = 0;

  bool operator==(const HttpOrigin&) const = default;
};

std::string ResolveHttpMethod(const HttpRequest& request);

std::optional<ParsedHttpProxy> ParseHttpProxyUrl(std::string_view proxy_url);

std::optional<HttpOrigin> ParseHttpOrigin(std::string_view url);

bool SameHttpOrigin(std::string_view first_url, std::string_view second_url);

bool IsSensitiveRedirectHeader(std::string_view name) noexcept;

bool IsRedirectBodyHeader(std::string_view name) noexcept;

bool IsRedirectStatusCode(int status_code) noexcept;

bool RedirectPreservesBody(int status_code, std::string_view method) noexcept;

std::string RedirectMethod(int status_code, std::string_view method);

struct HttpTransportResponse {
  std::string url;
  int status_code = 0;
  std::vector<HttpHeader> headers;
  std::optional<std::uint64_t> body_size;
};

struct HttpBodyAccess {
  static std::span<std::byte> BufferedBytes(HttpBody& body) noexcept {
    auto* bytes = std::get_if<Bytes>(&body.value_);
    return bytes ? std::span(*bytes) : std::span<std::byte>{};
  }

  static std::span<const std::byte> BufferedBytes(const HttpBody& body) noexcept {
    const auto* bytes = std::get_if<Bytes>(&body.value_);
    return bytes ? std::span(*bytes) : std::span<const std::byte>{};
  }

  static auto* Stream(HttpBody& body) noexcept {
    return std::get_if<HttpBody::Stream>(&body.value_);
  }

  static const auto* Stream(const HttpBody& body) noexcept {
    return std::get_if<HttpBody::Stream>(&body.value_);
  }
};

using HttpUploadRead = std::function<void(std::size_t, std::function<void(IoResult<Bytes>)>)>;

// Used only by transports that already read request bodies on a background thread.
IoResult<Bytes> ReadHttpUploadBlocking(const HttpUploadRead& read, std::size_t maximum_bytes);

struct HttpTransportCallbacks {
  std::function<void(std::uint64_t)> upload_progress;
  std::function<void(HttpTransportResponse)> response;
  // Body publications are serialized in byte order after response and before normal completion.
  // RequestRead may reenter or arrive on another thread before a publication returns.
  std::function<void(Bytes)> body;
  std::function<void()> complete;
  std::function<void(HttpError)> error;
  // One pending read at a time. An empty success ends the body.
  HttpUploadRead read_upload{};
};

class HttpTransportOperation {
public:
  virtual ~HttpTransportOperation() = default;

  // Requests more data, not an exact callback count. Native push transports may still deliver
  // in-flight data after pausing. Demand must survive the preceding callback's completion.
  virtual void RequestRead() = 0;

  // Terminal operations cannot be restarted by subsequent demand; cancellation is idempotent.
  virtual void Cancel() noexcept = 0;
};

class HttpTransport {
public:
  virtual ~HttpTransport() = default;

  virtual std::shared_ptr<HttpTransportOperation> Start(HttpRequest request, HttpTransportCallbacks callbacks) = 0;
};

} // namespace huxerui::detail
