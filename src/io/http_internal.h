#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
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
  Socks,
  Socks5,
};

struct ParsedHttpProxy {
  HttpProxyScheme scheme = HttpProxyScheme::Http;
  std::string host;
  bool ipv6 = false;
  std::uint16_t port = 0;

  [[nodiscard]] std::string Authority() const;
  [[nodiscard]] std::string CanonicalUri() const;
};

struct HttpOrigin {
  std::string scheme;
  std::string host;
  std::uint16_t port = 0;

  bool operator==(const HttpOrigin&) const = default;
};

[[nodiscard]] std::string ResolveHttpMethod(const HttpRequest& request);
[[nodiscard]] bool IsHttpMethodHead(const HttpRequest& request) noexcept;
[[nodiscard]] std::optional<ParsedHttpProxy> ParseHttpProxyUrl(std::string_view proxy_url);
[[nodiscard]] std::optional<HttpOrigin> ParseHttpOrigin(std::string_view url);
[[nodiscard]] bool SameHttpOrigin(std::string_view first_url, std::string_view second_url);
[[nodiscard]] bool IsSensitiveRedirectHeader(std::string_view name) noexcept;
[[nodiscard]] bool IsRedirectBodyHeader(std::string_view name) noexcept;
[[nodiscard]] bool IsRedirectStatusCode(int status_code) noexcept;
[[nodiscard]] bool RedirectPreservesBody(int status_code, std::string_view method) noexcept;
[[nodiscard]] std::string RedirectMethod(int status_code, std::string_view method);

struct HttpTransportResponse {
  std::string url;
  int status_code = 0;
  std::vector<HttpHeader> headers;
  std::optional<std::uint64_t> body_size;
};

struct HttpTransportCallbacks {
  std::function<void(std::uint64_t)> upload_progress;
  std::function<void(HttpTransportResponse)> response;
  // Body publications are serialized in byte order after response and before normal completion.
  // RequestRead may reenter or arrive on another thread before a publication returns.
  std::function<void(Bytes)> body;
  std::function<void()> complete;
  std::function<void(HttpError)> error;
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

  virtual std::shared_ptr<HttpTransportOperation>
  Start(HttpRequest request, bool require_incremental_response, HttpTransportCallbacks callbacks) = 0;
};

} // namespace huxerui::detail
