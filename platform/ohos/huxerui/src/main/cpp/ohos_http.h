#pragma once

#include <napi/native_api.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include <huxerui/app.h>

#include "io/http_internal.h"

namespace huxerui::detail {

class OhosHttpTransport final : public HttpTransport {
public:
  OhosHttpTransport(Runtime& runtime, napi_env env, napi_value host, UiThreadDispatcher dispatch);
  ~OhosHttpTransport() override;

  std::shared_ptr<HttpTransportOperation> Start(HttpRequest request, HttpTransportCallbacks callbacks) override;

  // Only report lengths that describe the bytes RCP delivers after transfer and content decoding.
  static std::optional<std::uint64_t> BodySize(bool head, int status, std::span<const HttpHeader> headers);

  napi_value Receive(napi_callback_info info);
  void Disconnect() noexcept;
  void ReleaseHost() noexcept;

private:
  struct State;
  std::shared_ptr<State> state_;
};

} // namespace huxerui::detail
