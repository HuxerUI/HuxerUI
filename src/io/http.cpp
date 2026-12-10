#include <huxerui/http.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "http_internal.h"
#include "application/application_internal.h"
#include "stream_internal.h"
#include "macros_internal.h"

namespace huxerui::detail {

namespace {

/// Validates an HTTP operation against the application that originally created its client.
/// @param original Weak binding retained by the client or operation, never rebound after shutdown.
/// @return The original live state on its application thread.
/// @throws std::logic_error If expired/stopped or used from another thread/application context.
std::shared_ptr<ApplicationRuntimeState> RequireHttpApplication(
    const std::weak_ptr<ApplicationRuntimeState>& original) {
  const auto application = original.lock();
  if (!application) throw std::logic_error("HuxerUI HTTP application lifetime has ended");
  ValidateApplicationCall(application->execution);
  if (application->phase == ApplicationRuntimeState::Phase::Stopped) {
    throw std::logic_error("HuxerUI HTTP application lifetime has ended");
  }
  return application;
}

bool IsHttpTokenCharacter(unsigned char value) noexcept {
  if ((value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z')) {
    return true;
  }
  switch (value) {
  case '!':
  case '#':
  case '$':
  case '%':
  case '&':
  case '\'':
  case '*':
  case '+':
  case '-':
  case '.':
  case '^':
  case '_':
  case '`':
  case '|':
  case '~':
    return true;
  default:
    return false;
  }
}

bool ContainsInvalidLineCharacter(std::string_view value) noexcept {
  return value.find('\0') != std::string_view::npos || value.find('\r') != std::string_view::npos ||
         value.find('\n') != std::string_view::npos;
}

bool EqualsAsciiCaseInsensitive(std::string_view first, std::string_view second) noexcept {
  if (first.size() != second.size()) {
    return false;
  }
  for (std::size_t index = 0; index < first.size(); ++index) {
    unsigned char left = static_cast<unsigned char>(first[index]);
    unsigned char right = static_cast<unsigned char>(second[index]);
    if (left >= 'A' && left <= 'Z') {
      left = static_cast<unsigned char>(left + ('a' - 'A'));
    }
    if (right >= 'A' && right <= 'Z') {
      right = static_cast<unsigned char>(right + ('a' - 'A'));
    }
    if (left != right) {
      return false;
    }
  }
  return true;
}

std::string UppercaseAscii(std::string_view value) {
  std::string result;
  result.reserve(value.size());
  for (char character : value) {
    if (character >= 'a' && character <= 'z') {
      character = static_cast<char>(character - ('a' - 'A'));
    }
    result.push_back(character);
  }
  return result;
}

std::string LowercaseAscii(std::string_view value) {
  std::string result;
  result.reserve(value.size());
  for (char character : value) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character + ('a' - 'A'));
    }
    result.push_back(character);
  }
  return result;
}

std::optional<std::uint16_t> ParsePort(std::string_view value) noexcept {
  if (value.empty()) {
    return std::nullopt;
  }
  std::uint32_t port = 0;
  for (const unsigned char character : value) {
    if (character < '0' || character > '9') {
      return std::nullopt;
    }
    port = port * 10U + static_cast<std::uint32_t>(character - '0');
    if (port > 65535U) {
      return std::nullopt;
    }
  }
  if (port == 0U) {
    return std::nullopt;
  }
  return static_cast<std::uint16_t>(port);
}

bool IsValidProxyHostCharacter(unsigned char value) noexcept {
  return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
         value == '.' || value == '-' || value == '_';
}

bool IsValidIpv6Character(unsigned char value) noexcept {
  return (value >= '0' && value <= '9') || (value >= 'A' && value <= 'F') || (value >= 'a' && value <= 'f') ||
         value == ':' || value == '.';
}

const char* StandardMethodName(HttpMethod method) noexcept {
  switch (method) {
  case HttpMethod::Get:
    return "GET";
  case HttpMethod::Head:
    return "HEAD";
  case HttpMethod::Post:
    return "POST";
  case HttpMethod::Put:
    return "PUT";
  case HttpMethod::Patch:
    return "PATCH";
  case HttpMethod::Delete:
    return "DELETE";
  case HttpMethod::Options:
    return "OPTIONS";
  }
  return "GET";
}

bool StartsWithAsciiCaseInsensitive(std::string_view value, std::string_view prefix) noexcept {
  if (value.size() < prefix.size()) {
    return false;
  }
  for (std::size_t index = 0; index < prefix.size(); ++index) {
    unsigned char character = value[index];
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<unsigned char>(character + ('a' - 'A'));
    }
    if (character != static_cast<unsigned char>(prefix[index])) {
      return false;
    }
  }
  return true;
}

void ValidateHttpMethod(HttpMethod method) {
  switch (method) {
  case HttpMethod::Get:
  case HttpMethod::Head:
  case HttpMethod::Post:
  case HttpMethod::Put:
  case HttpMethod::Patch:
  case HttpMethod::Delete:
  case HttpMethod::Options:
    return;
  }
  throw std::invalid_argument("HuxerUI HTTP method is invalid");
}

void ValidateHttpProxyMode(HttpProxyMode mode) {
  switch (mode) {
  case HttpProxyMode::System:
  case HttpProxyMode::Direct:
  case HttpProxyMode::Custom:
    return;
  }
  throw std::invalid_argument("HuxerUI HTTP proxy mode is invalid");
}

void ValidateHttpRedirectPolicy(HttpRedirectPolicy policy) {
  switch (policy) {
  case HttpRedirectPolicy::Follow:
  case HttpRedirectPolicy::FollowSameOriginOnly:
  case HttpRedirectPolicy::Manual:
    return;
  }
  throw std::invalid_argument("HuxerUI HTTP redirect policy is invalid");
}

void ValidateHttpRequest(const HttpRequest& request) {
  ValidateHttpMethod(request.method);
  ValidateHttpProxyMode(request.proxy_mode);
  ValidateHttpRedirectPolicy(request.redirect_policy);
  if (request.custom_method.has_value()) {
    if (request.custom_method->empty()) {
      throw std::invalid_argument("HuxerUI HTTP custom method must not be empty");
    }
    for (const unsigned char value : *request.custom_method) {
      if (!IsHttpTokenCharacter(value)) {
        throw std::invalid_argument("HuxerUI HTTP custom method contains an invalid character");
      }
    }
  }
  if (request.proxy_mode == HttpProxyMode::Custom) {
    if (!ParseHttpProxyUrl(request.proxy_url).has_value()) {
      throw std::invalid_argument(
          "HuxerUI HTTP custom proxy URL must be a valid http://, socks://, or socks5:// host:port URL"
      );
    }
  } else if (!request.proxy_url.empty()) {
    throw std::invalid_argument("HuxerUI HTTP proxy URL must be empty unless proxy_mode is Custom");
  }
  if ((!StartsWithAsciiCaseInsensitive(request.url, "http://") &&
       !StartsWithAsciiCaseInsensitive(request.url, "https://")) ||
      ContainsInvalidLineCharacter(request.url)) {
    throw std::invalid_argument("HuxerUI HTTP URL must be an absolute HTTP or HTTPS URL");
  }
  const std::string effective_method = ResolveHttpMethod(request);
  if ((effective_method == "GET" || effective_method == "HEAD") && !request.body.empty()) {
    throw std::invalid_argument("HuxerUI HTTP GET and HEAD requests must not contain a body");
  }
  if (request.timeout.has_value() && *request.timeout <= std::chrono::milliseconds::zero()) {
    throw std::invalid_argument("HuxerUI HTTP timeout must be positive when specified");
  }
  for (const HttpHeader& header : request.headers) {
    if (header.name.empty()) {
      throw std::invalid_argument("HuxerUI HTTP header name must not be empty");
    }
    for (unsigned char value : header.name) {
      if (!IsHttpTokenCharacter(value)) {
        throw std::invalid_argument("HuxerUI HTTP header name contains an invalid character");
      }
    }
    if (ContainsInvalidLineCharacter(header.value)) {
      throw std::invalid_argument("HuxerUI HTTP header value contains an invalid character");
    }
  }
}

std::uint64_t SaturatingAdd(std::uint64_t left, std::size_t right) noexcept {
  const auto right_value = static_cast<std::uint64_t>(right);
  if (right_value > std::numeric_limits<std::uint64_t>::max() - left) {
    return std::numeric_limits<std::uint64_t>::max();
  }
  return left + right_value;
}

struct HttpOpenEvent {
  std::optional<HttpProgress> progress;
  bool response = false;
  std::optional<HttpError> error;
};

} // namespace

class HttpOperation final : public AsyncInputStreamBackend, public std::enable_shared_from_this<HttpOperation> {
public:
  HttpOperation(std::weak_ptr<ApplicationRuntimeState> application, std::shared_ptr<HttpTransport> transport,
                     HttpRequest request, bool require_incremental_response,
                     std::function<void(HttpProgress)> progress)
      : application_(std::move(application)), transport_(std::move(transport)), request_(std::move(request)),
        require_incremental_response_(require_incremental_response), progress_(std::move(progress)),
        upload_total_(static_cast<std::uint64_t>(request_.body.size())) {}

  ~HttpOperation() override {
    Cancel();
  }

  Task<IoResult<Bytes>> ReadAsync(std::size_t maximum_bytes) override;

  void SuspendOpen(TaskContinuation continuation) {
    bool start = false;
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_) {
        return;
      }
      continuation_ = std::move(continuation);
      start = !started_;
      started_ = true;
      if (HasOpenEventLocked()) ready = std::exchange(continuation_, {});
    }

    if (start) {
      StartTransport();
    }
    ready.Resume();
  }

  HttpOpenEvent TakeOpenEvent() {
    std::scoped_lock lock(mutex_);
    if (pending_upload_progress_.has_value()) {
      const std::uint64_t transferred = std::exchange(pending_upload_progress_, std::nullopt).value();
      reported_upload_progress_ = transferred;
      return HttpOpenEvent{
          .progress = HttpProgress{
              .kind = HttpProgressKind::Upload,
              .transferred_bytes = transferred,
              .total_bytes = upload_total_,
          },
          .response = false,
          .error = std::nullopt,
      };
    }
    if (response_.has_value() && !response_taken_) {
      response_taken_ = true;
      return HttpOpenEvent{.progress = std::nullopt, .response = true, .error = std::nullopt};
    }
    if (error_.has_value() && !response_.has_value()) {
      return HttpOpenEvent{.progress = std::nullopt, .response = false, .error = *error_};
    }
    throw std::logic_error("HuxerUI HTTP request resumed without an event");
  }

  void SuspendRead(TaskContinuation continuation) {
    std::shared_ptr<HttpTransportOperation> operation;
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_) {
        return;
      }
      continuation_ = std::move(continuation);
      if (HasReadEventLocked()) {
        ready = std::exchange(continuation_, {});
      } else if (!read_request_pending_) {
        read_request_pending_ = true;
        operation = operation_;
      }
    }

    if (operation) {
      operation->RequestRead();
    }
    ready.Resume();
  }

  IoResult<Bytes> TakeReadEvent(std::size_t maximum_bytes) {
    std::scoped_lock lock(mutex_);
    if (body_offset_ < body_.size()) {
      const std::size_t size = std::min(maximum_bytes, body_.size() - body_offset_);
      Bytes data(body_.begin() + static_cast<std::ptrdiff_t>(body_offset_),
                 body_.begin() + static_cast<std::ptrdiff_t>(body_offset_ + size));
      body_offset_ += size;
      if (body_offset_ == body_.size()) {
        body_.clear();
        body_offset_ = 0;
      }
      return IoResult<Bytes>(std::move(data));
    }
    if (error_.has_value()) {
      return IoResult<Bytes>(IoError{
          error_->code == HttpErrorCode::Timeout       ? IoErrorCode::Timeout
          : error_->code == HttpErrorCode::Unsupported ? IoErrorCode::Unsupported
                                                       : IoErrorCode::Io,
          error_->message});
    }
    if (complete_) {
      return IoResult<Bytes>(Bytes{});
    }
    throw std::logic_error("HuxerUI HTTP stream resumed without an event");
  }

  void RequireReadable() {
    HUXERUI_DISCARD(RequireHttpApplication(application_));
    std::scoped_lock lock(mutex_);
    if (canceled_) {
      throw std::logic_error("HuxerUI HTTP response stream is canceled");
    }
    if (terminal_consumed_) {
      throw std::logic_error("HuxerUI HTTP response stream has already completed");
    }
  }

  void FinishRead(bool terminal) noexcept {
    std::scoped_lock lock(mutex_);
    terminal_consumed_ = terminal;
  }

  [[nodiscard]] const std::string& Url() const {
    return Response().url;
  }

  [[nodiscard]] int StatusCode() const {
    return Response().status_code;
  }

  [[nodiscard]] std::span<const HttpHeader> Headers() const {
    return Response().headers;
  }

  [[nodiscard]] HttpResponseStream MakeResponseStream() {
    return HttpResponseStream(shared_from_this());
  }

  void ReportProgress(HttpProgress progress) {
    if (progress_) {
      progress_(std::move(progress));
    }
  }

  [[nodiscard]] HttpProgress MakeDownloadProgress(std::size_t size) {
    std::scoped_lock lock(mutex_);
    downloaded_bytes_ = SaturatingAdd(downloaded_bytes_, size);
    if (response_->body_size.has_value() && downloaded_bytes_ > *response_->body_size) {
      response_->body_size.reset();
    }
    return HttpProgress{
        .kind = HttpProgressKind::Download,
        .transferred_bytes = downloaded_bytes_,
        .total_bytes = response_->body_size,
    };
  }

  void Cancel() noexcept override {
    std::shared_ptr<HttpTransportOperation> operation;
    bool cancel_operation = false;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || terminal_consumed_) {
        return;
      }
      canceled_ = true;
      continuation_ = {};
      operation = std::move(operation_);
      cancel_operation = !transport_terminal_;
    }
    MarkFailed();
    if (operation && cancel_operation) {
      operation->Cancel();
    }
  }

private:
  void StartTransport() {
    std::weak_ptr<HttpOperation> weak = shared_from_this();
    HttpTransportCallbacks callbacks{
        .upload_progress = [weak](std::uint64_t transferred_bytes) {
          if (auto operation = weak.lock()) {
            operation->OnUploadProgress(transferred_bytes);
          }
        },
        .response = [weak](HttpTransportResponse response) {
          if (auto operation = weak.lock()) {
            operation->OnResponse(std::move(response));
          }
        },
        .body = [weak](Bytes body) {
          if (auto operation = weak.lock()) {
            operation->OnBody(std::move(body));
          }
        },
        .complete = [weak] {
          if (auto operation = weak.lock()) {
            operation->OnComplete();
          }
        },
        .error = [weak](HttpError error) {
          if (auto operation = weak.lock()) {
            operation->OnError(std::move(error));
          }
        },
    };

    std::shared_ptr<HttpTransportOperation> operation;
    try {
      operation = transport_->Start(std::move(request_), require_incremental_response_, std::move(callbacks));
      if (!operation) {
        OnError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP transport did not start an operation"});
        return;
      }
    } catch (const std::exception& exception) {
      OnError(HttpError{
          HttpErrorCode::Transport,
          std::string("HuxerUI HTTP transport failed to start: ") + exception.what(),
      });
      return;
    } catch (...) {
      OnError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP transport failed to start"});
      return;
    }

    bool cancel = false;
    bool request_read = false;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_) {
        cancel = true;
      } else {
        operation_ = operation;
        request_read = read_request_pending_;
      }
    }
    if (cancel) {
      operation->Cancel();
    } else if (request_read) {
      operation->RequestRead();
    }
  }

  void OnUploadProgress(std::uint64_t transferred_bytes) noexcept {
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || response_.has_value() || !progress_) {
        return;
      }
      transferred_bytes = std::min(transferred_bytes, upload_total_);
      const std::uint64_t pending = pending_upload_progress_.value_or(reported_upload_progress_);
      if (transferred_bytes <= pending) {
        return;
      }
      pending_upload_progress_ = transferred_bytes;
      ready = std::exchange(continuation_, {});
    }
    ready.Resume();
  }

  void OnResponse(HttpTransportResponse response) noexcept {
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || response_.has_value() || error_.has_value()) {
        return;
      }
      response_.emplace(std::move(response));
      ready = std::exchange(continuation_, {});
    }
    ready.Resume();
  }

  void OnBody(Bytes body) noexcept {
    if (body.empty()) {
      OnError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP transport returned an empty body chunk"});
      return;
    }

    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || complete_ || error_.has_value()) {
        return;
      }
      if (!response_.has_value()) {
        SetErrorLocked(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI HTTP transport returned body data before response metadata",
        });
      } else {
        read_request_pending_ = false;
        if (body_offset_ == body_.size()) {
          body_ = std::move(body);
          body_offset_ = 0;
        } else {
          body_.insert(body_.end(), body.begin(), body.end());
        }
      }
      ready = std::exchange(continuation_, {});
    }
    ready.Resume();
  }

  void OnComplete() noexcept {
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || complete_ || error_.has_value()) {
        return;
      }
      if (!response_.has_value()) {
        SetErrorLocked(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI HTTP transport completed before response metadata",
        });
      } else {
        read_request_pending_ = false;
        complete_ = true;
      }
      transport_terminal_ = true;
      ready = std::exchange(continuation_, {});
    }
    ready.Resume();
  }

  void OnError(HttpError error) noexcept {
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || complete_ || error_.has_value()) {
        return;
      }
      SetErrorLocked(std::move(error));
      transport_terminal_ = true;
      ready = std::exchange(continuation_, {});
    }
    ready.Resume();
  }

  void SetErrorLocked(HttpError error) noexcept {
    read_request_pending_ = false;
    error_.emplace(std::move(error));
  }

  [[nodiscard]] bool HasOpenEventLocked() const noexcept {
    return pending_upload_progress_.has_value() || (response_.has_value() && !response_taken_) ||
           (error_.has_value() && !response_.has_value());
  }

  [[nodiscard]] bool HasReadEventLocked() const noexcept {
    return body_offset_ < body_.size() || error_.has_value() || complete_;
  }

  [[nodiscard]] const HttpTransportResponse& Response() const {
    if (!response_.has_value()) {
      throw std::logic_error("HuxerUI HTTP response stream has no response metadata");
    }
    return *response_;
  }

  mutable std::mutex mutex_;
  std::weak_ptr<ApplicationRuntimeState> application_;
  std::shared_ptr<HttpTransport> transport_;
  HttpRequest request_;
  bool require_incremental_response_ = false;
  std::function<void(HttpProgress)> progress_;
  const std::uint64_t upload_total_;
  std::shared_ptr<HttpTransportOperation> operation_;
  TaskContinuation continuation_;
  std::optional<HttpTransportResponse> response_;
  std::optional<HttpError> error_;
  Bytes body_;
  std::size_t body_offset_ = 0;
  std::optional<std::uint64_t> pending_upload_progress_;
  std::uint64_t reported_upload_progress_ = 0;
  std::uint64_t downloaded_bytes_ = 0;
  bool started_ = false;
  bool response_taken_ = false;
  bool read_request_pending_ = false;
  bool complete_ = false;
  bool transport_terminal_ = false;
  bool terminal_consumed_ = false;
  bool canceled_ = false;
};

namespace {

class HttpOpenAwaiter final {
public:
  explicit HttpOpenAwaiter(std::shared_ptr<HttpOperation> operation) : operation_(std::move(operation)) {}

  HttpOpenAwaiter(const HttpOpenAwaiter&) = delete;
  HttpOpenAwaiter& operator=(const HttpOpenAwaiter&) = delete;
  HttpOpenAwaiter(HttpOpenAwaiter&&) noexcept = default;
  HttpOpenAwaiter& operator=(HttpOpenAwaiter&&) noexcept = default;

  ~HttpOpenAwaiter() {
    if (operation_) {
      operation_->Cancel();
    }
  }

  void Suspend(TaskContinuation continuation) {
    operation_->SuspendOpen(std::move(continuation));
  }

  HttpOpenEvent TakeResult() {
    return std::exchange(operation_, {})->TakeOpenEvent();
  }

private:
  std::shared_ptr<HttpOperation> operation_;
};

class HttpReadAwaiter final {
public:
  HttpReadAwaiter(std::shared_ptr<HttpOperation> operation, std::size_t maximum_bytes)
      : operation_(std::move(operation)), maximum_bytes_(maximum_bytes) {}

  void Suspend(TaskContinuation continuation) {
    operation_->SuspendRead(std::move(continuation));
  }

  IoResult<Bytes> TakeResult() {
    return operation_->TakeReadEvent(maximum_bytes_);
  }

private:
  std::shared_ptr<HttpOperation> operation_;
  std::size_t maximum_bytes_ = 0;
};

class HttpReadCancellation final {
public:
  explicit HttpReadCancellation(std::shared_ptr<HttpOperation> operation) : operation_(std::move(operation)) {}

  HttpReadCancellation(const HttpReadCancellation&) = delete;
  HttpReadCancellation& operator=(const HttpReadCancellation&) = delete;
  HttpReadCancellation(HttpReadCancellation&& other) noexcept : operation_(std::exchange(other.operation_, {})) {}
  HttpReadCancellation& operator=(HttpReadCancellation&&) = delete;

  ~HttpReadCancellation() {
    if (operation_) {
      operation_->Cancel();
    }
  }

  [[nodiscard]] const std::shared_ptr<HttpOperation>& Operation() const noexcept {
    return operation_;
  }

  void Finish(bool terminal) noexcept {
    operation_->FinishRead(terminal);
    operation_.reset();
  }

private:
  std::shared_ptr<HttpOperation> operation_;
};

Task<HttpResult<HttpResponseStream>> OpenHttpStream(std::weak_ptr<ApplicationRuntimeState> original,
                                                    std::shared_ptr<HttpTransport> transport, HttpRequest request,
                                                    bool require_incremental_response,
                                                    std::function<void(HttpProgress)> progress) {
  const auto application = RequireHttpApplication(original);
  if (!transport) {
    co_return HttpResult<HttpResponseStream>(HttpError{
        HttpErrorCode::Unsupported,
        "HuxerUI HTTP is not supported by the current platform adapter",
    });
  }

  auto operation = std::make_shared<HttpOperation>(original, std::move(transport), std::move(request),
                                                   require_incremental_response, std::move(progress));
  std::erase_if(application->http_operations, [](const auto& pending) { return pending.expired(); });
  application->http_operations.push_back(operation);
  while (true) {
    HttpOpenEvent event = co_await TaskAwaiter<HttpOpenAwaiter>(operation);
    if (event.progress.has_value()) {
      operation->ReportProgress(std::move(*event.progress));
      continue;
    }
    if (event.error.has_value()) {
      co_return HttpResult<HttpResponseStream>(std::move(*event.error));
    }
    if (event.response) {
      co_return HttpResult<HttpResponseStream>(operation->MakeResponseStream());
    }
  }
}

Task<IoResult<Bytes>> ReadHttpStream(HttpReadCancellation cancellation, std::size_t maximum_bytes) {
  cancellation.Operation()->RequireReadable();
  auto data = co_await TaskAwaiter<HttpReadAwaiter>(cancellation.Operation(), maximum_bytes);
  if (!data.Succeeded() || data.Value().empty()) {
    cancellation.Finish(true);
    co_return data;
  }
  auto progress = cancellation.Operation()->MakeDownloadProgress(data.Value().size());
  cancellation.Operation()->ReportProgress(std::move(progress));
  cancellation.Finish(false);
  co_return data;
}

Task<HttpResult<HttpResponse>> SendHttpRequest(std::weak_ptr<ApplicationRuntimeState> application,
                                               std::shared_ptr<HttpTransport> transport, HttpRequest request,
                                               std::function<void(HttpProgress)> progress) {
  HttpResult<HttpResponseStream> stream_result =
      co_await OpenHttpStream(application, std::move(transport), std::move(request), false, std::move(progress));
  if (!stream_result.Succeeded()) {
    co_return HttpResult<HttpResponse>(std::move(stream_result.Error()));
  }

  HttpResponseStream stream = std::move(stream_result).Value();
  HttpResponse response{
      .url = stream.Url(),
      .status_code = stream.StatusCode(),
      .headers = std::vector<HttpHeader>(stream.Headers().begin(), stream.Headers().end()),
      .body = {},
  };
  while (true) {
    auto result = co_await stream.Body().ReadAsync(64U * 1024U);
    if (!result.Succeeded()) {
      auto error = std::move(result).Error();
      const auto code = error.code == IoErrorCode::Timeout       ? HttpErrorCode::Timeout
                        : error.code == IoErrorCode::Unsupported ? HttpErrorCode::Unsupported
                                                                 : HttpErrorCode::Transport;
      co_return HttpResult<HttpResponse>(HttpError{code, std::move(error.message)});
    }
    const auto& data = result.Value();
    if (data.empty()) {
      co_return HttpResult<HttpResponse>(std::move(response));
    }
    response.body.insert(response.body.end(), data.begin(), data.end());
  }
}

} // namespace

Task<IoResult<Bytes>> HttpOperation::ReadAsync(std::size_t maximum_bytes) {
  RequireReadable();
  return ReadHttpStream(HttpReadCancellation(shared_from_this()), maximum_bytes);
}

std::string ParsedHttpProxy::Authority() const {
  if (ipv6) {
    return "[" + host + "]:" + std::to_string(port);
  }
  return host + ":" + std::to_string(port);
}

std::string ParsedHttpProxy::CanonicalUri() const {
  switch (scheme) {
  case HttpProxyScheme::Http:
    return "http://" + Authority();
  case HttpProxyScheme::Socks:
    return "socks://" + Authority();
  case HttpProxyScheme::Socks5:
    return "socks5://" + Authority();
  }
  return "http://" + Authority();
}

std::string ResolveHttpMethod(const HttpRequest& request) {
  if (request.custom_method.has_value()) {
    return UppercaseAscii(*request.custom_method);
  }
  return StandardMethodName(request.method);
}

bool IsHttpMethodHead(const HttpRequest& request) noexcept {
  if (request.custom_method.has_value()) {
    return EqualsAsciiCaseInsensitive(*request.custom_method, "HEAD");
  }
  return request.method == HttpMethod::Head;
}

std::optional<ParsedHttpProxy> ParseHttpProxyUrl(std::string_view proxy_url) {
  if (proxy_url.empty()) {
    return std::nullopt;
  }
  for (const unsigned char character : proxy_url) {
    if (character <= 0x20U || character >= 0x7FU) {
      return std::nullopt;
    }
  }
  const std::size_t scheme_separator = proxy_url.find("://");
  if (scheme_separator == std::string_view::npos || scheme_separator == 0) {
    return std::nullopt;
  }
  const std::string scheme_text = LowercaseAscii(proxy_url.substr(0, scheme_separator));
  HttpProxyScheme scheme = HttpProxyScheme::Http;
  if (scheme_text == "http") {
    scheme = HttpProxyScheme::Http;
  } else if (scheme_text == "socks") {
    scheme = HttpProxyScheme::Socks;
  } else if (scheme_text == "socks5" || scheme_text == "socks5h") {
    scheme = HttpProxyScheme::Socks5;
  } else {
    return std::nullopt;
  }

  std::string_view authority = proxy_url.substr(scheme_separator + 3U);
  if (!authority.empty() && authority.back() == '/') {
    authority.remove_suffix(1U);
  }
  if (authority.empty() || authority.find('/') != std::string_view::npos ||
      authority.find('?') != std::string_view::npos || authority.find('#') != std::string_view::npos ||
      authority.find('@') != std::string_view::npos || authority.find('\\') != std::string_view::npos) {
    return std::nullopt;
  }

  std::string_view host_part;
  std::string_view port_part;
  bool ipv6 = false;
  if (authority.front() == '[') {
    const std::size_t close_bracket = authority.find(']');
    if (close_bracket == std::string_view::npos || close_bracket <= 1U || close_bracket + 2U >= authority.size() ||
        authority[close_bracket + 1U] != ':') {
      return std::nullopt;
    }
    host_part = authority.substr(1U, close_bracket - 1U);
    if (host_part.find(':') == std::string_view::npos) {
      return std::nullopt;
    }
    for (const unsigned char character : host_part) {
      if (!IsValidIpv6Character(character)) {
        return std::nullopt;
      }
    }
    port_part = authority.substr(close_bracket + 2U);
    ipv6 = true;
  } else {
    const std::size_t colon = authority.find(':');
    if (colon == std::string_view::npos || colon == 0U || authority.find(':', colon + 1U) != std::string_view::npos) {
      return std::nullopt;
    }
    host_part = authority.substr(0U, colon);
    for (const unsigned char character : host_part) {
      if (!IsValidProxyHostCharacter(character)) {
        return std::nullopt;
      }
    }
    port_part = authority.substr(colon + 1U);
  }

  const std::optional<std::uint16_t> port = ParsePort(port_part);
  if (!port.has_value()) {
    return std::nullopt;
  }
  return ParsedHttpProxy{
      .scheme = scheme,
      .host = LowercaseAscii(host_part),
      .ipv6 = ipv6,
      .port = *port,
  };
}

std::optional<HttpOrigin> ParseHttpOrigin(std::string_view url) {
  if (url.empty() || ContainsInvalidLineCharacter(url)) {
    return std::nullopt;
  }
  const std::size_t scheme_separator = url.find("://");
  if (scheme_separator == std::string_view::npos || scheme_separator == 0U) {
    return std::nullopt;
  }
  const std::string scheme = LowercaseAscii(url.substr(0U, scheme_separator));
  if (scheme != "http" && scheme != "https") {
    return std::nullopt;
  }
  const std::uint16_t default_port = scheme == "https" ? 443U : 80U;
  std::string_view rest = url.substr(scheme_separator + 3U);
  const std::size_t authority_end = rest.find_first_of("/?#");
  std::string_view authority = authority_end == std::string_view::npos ? rest : rest.substr(0U, authority_end);
  if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) {
    authority.remove_prefix(at + 1U);
  }
  if (authority.empty()) {
    return std::nullopt;
  }

  std::string host;
  std::uint16_t port = default_port;
  if (authority.front() == '[') {
    const std::size_t close_bracket = authority.find(']');
    if (close_bracket == std::string_view::npos || close_bracket <= 1U) {
      return std::nullopt;
    }
    const std::string_view interior = authority.substr(1U, close_bracket - 1U);
    if (interior.find(':') == std::string_view::npos) {
      return std::nullopt;
    }
    for (const unsigned char character : interior) {
      if (!IsValidIpv6Character(character)) {
        return std::nullopt;
      }
    }
    host = "[" + LowercaseAscii(interior) + "]";
    const std::string_view trailing = authority.substr(close_bracket + 1U);
    if (!trailing.empty()) {
      if (trailing.front() != ':') {
        return std::nullopt;
      }
      const std::string_view port_part = trailing.substr(1U);
      if (!port_part.empty()) {
        const std::optional<std::uint16_t> parsed_port = ParsePort(port_part);
        if (!parsed_port.has_value()) {
          return std::nullopt;
        }
        port = *parsed_port;
      }
    }
  } else {
    std::string_view host_part = authority;
    if (const std::size_t colon = authority.find(':'); colon != std::string_view::npos) {
      if (authority.find(':', colon + 1U) != std::string_view::npos) {
        return std::nullopt;
      }
      host_part = authority.substr(0U, colon);
      const std::string_view port_part = authority.substr(colon + 1U);
      if (!port_part.empty()) {
        const std::optional<std::uint16_t> parsed_port = ParsePort(port_part);
        if (!parsed_port.has_value()) {
          return std::nullopt;
        }
        port = *parsed_port;
      }
    }
    if (host_part.empty()) {
      return std::nullopt;
    }
    for (const unsigned char character : host_part) {
      if (character <= 0x20U || character == 0x7FU || character == '[' || character == ']' || character == '\\') {
        return std::nullopt;
      }
    }
    host = LowercaseAscii(host_part);
  }

  return HttpOrigin{
      .scheme = scheme,
      .host = std::move(host),
      .port = port,
  };
}

bool SameHttpOrigin(std::string_view first_url, std::string_view second_url) {
  const std::optional<HttpOrigin> first = ParseHttpOrigin(first_url);
  const std::optional<HttpOrigin> second = ParseHttpOrigin(second_url);
  return first.has_value() && second.has_value() && *first == *second;
}

bool IsSensitiveRedirectHeader(std::string_view name) noexcept {
  return EqualsAsciiCaseInsensitive(name, "Authorization") ||
         EqualsAsciiCaseInsensitive(name, "Proxy-Authorization") || EqualsAsciiCaseInsensitive(name, "Cookie");
}

bool IsRedirectBodyHeader(std::string_view name) noexcept {
  return EqualsAsciiCaseInsensitive(name, "Content-Length") || EqualsAsciiCaseInsensitive(name, "Content-Type") ||
         EqualsAsciiCaseInsensitive(name, "Content-Encoding") || EqualsAsciiCaseInsensitive(name, "Content-Language") ||
         EqualsAsciiCaseInsensitive(name, "Content-Location") || EqualsAsciiCaseInsensitive(name, "Transfer-Encoding");
}

bool IsRedirectStatusCode(int status_code) noexcept {
  return status_code == 301 || status_code == 302 || status_code == 303 || status_code == 307 || status_code == 308;
}

bool RedirectPreservesBody(int status_code, std::string_view method) noexcept {
  switch (status_code) {
  case 303:
    return false;
  case 301:
  case 302:
    return !EqualsAsciiCaseInsensitive(method, "POST");
  case 307:
  case 308:
    return true;
  default:
    return false;
  }
}

std::string RedirectMethod(int status_code, std::string_view method) {
  std::string upper = UppercaseAscii(method);
  if (status_code == 303) {
    return upper == "HEAD" ? "HEAD" : "GET";
  }
  if ((status_code == 301 || status_code == 302) && upper == "POST") {
    return "GET";
  }
  return upper;
}

void DisconnectHttpOperations(ApplicationRuntimeState& application) noexcept {
  for (const auto& weak : application.http_operations) {
    if (const auto operation = weak.lock()) operation->Cancel();
  }
  application.http_operations.clear();
}

} // namespace huxerui::detail

namespace huxerui {

HttpResponseStream::HttpResponseStream(std::shared_ptr<detail::HttpOperation> operation)
    : operation_(std::move(operation)), body_(detail::StreamAccess::MakeAsyncInputStream(operation_)) {}

HttpResponseStream::HttpResponseStream(HttpResponseStream&& other) noexcept
    : operation_(std::move(other.operation_)), body_(std::move(other.body_)) {}

HttpResponseStream& HttpResponseStream::operator=(HttpResponseStream&& other) noexcept {
  if (this != &other) {
    operation_ = std::move(other.operation_);
    body_ = std::move(other.body_);
  }
  return *this;
}

HttpResponseStream::~HttpResponseStream() = default;

const std::string& HttpResponseStream::Url() const {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response stream has been moved from");
  }
  return operation_->Url();
}

int HttpResponseStream::StatusCode() const {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response stream has been moved from");
  }
  return operation_->StatusCode();
}

std::span<const HttpHeader> HttpResponseStream::Headers() const {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response stream has been moved from");
  }
  return operation_->Headers();
}

AsyncInputStream& HttpResponseStream::Body() {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response stream has been moved from");
  }
  return body_;
}

HttpClient::HttpClient() : HttpClient(detail::CurrentApplicationRuntime()->http_transport) {}

HttpClient::HttpClient(std::shared_ptr<detail::HttpTransport> transport)
    : transport_(std::move(transport)), application_(detail::CurrentApplicationRuntime()) {}

HttpClient::~HttpClient() = default;

Task<HttpResult<HttpResponse>> HttpClient::SendAsync(HttpRequest request, std::function<void(HttpProgress)> progress) const {
  HUXERUI_DISCARD(detail::RequireHttpApplication(application_));
  detail::ValidateHttpRequest(request);
  return detail::SendHttpRequest(application_, transport_, std::move(request), std::move(progress));
}

Task<HttpResult<HttpResponseStream>>
HttpClient::SendStreamAsync(HttpRequest request, std::function<void(HttpProgress)> progress) const {
  HUXERUI_DISCARD(detail::RequireHttpApplication(application_));
  detail::ValidateHttpRequest(request);
  return detail::OpenHttpStream(application_, transport_, std::move(request), true, std::move(progress));
}

} // namespace huxerui
