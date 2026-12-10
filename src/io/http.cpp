#include <huxerui/http.h>

#include <algorithm>
#include <functional>
#ifndef __EMSCRIPTEN__
#include <future>
#endif
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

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

struct HttpAuthority {
  std::string_view host;
  std::string_view port;
  bool ipv6;
};

std::optional<HttpAuthority> SplitHttpAuthority(std::string_view authority) {
  if (authority.empty()) {
    return std::nullopt;
  }
  if (authority.front() == '[') {
    const auto end = authority.find(']');
    if (end == std::string_view::npos) {
      return std::nullopt;
    }
    const auto host = authority.substr(1, end - 1);
    const auto suffix = authority.substr(end + 1);
    if (host.find(':') == std::string_view::npos || !std::ranges::all_of(host, IsValidIpv6Character) ||
        (!suffix.empty() && suffix.front() != ':')) {
      return std::nullopt;
    }
    return HttpAuthority{host, suffix.empty() ? std::string_view{} : suffix.substr(1), true};
  }
  const auto colon = authority.find(':');
  const auto host = authority.substr(0, colon);
  if (host.empty() || std::ranges::any_of(host, [](unsigned char character) {
        return character <= 0x20U || character == 0x7FU || character == '[' || character == ']';
      })) {
    return std::nullopt;
  }
  return HttpAuthority{host, colon == std::string_view::npos ? std::string_view{} : authority.substr(colon + 1),
                       false};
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
  ValidateHttpProxyMode(request.proxy.mode);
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
  if (request.proxy.mode == HttpProxyMode::Custom) {
    if (!ParseHttpProxyUrl(request.proxy.url).has_value()) {
      throw std::invalid_argument("HuxerUI HTTP custom proxy URL must contain a valid scheme, host, and port");
    }
  } else if (!request.proxy.url.empty()) {
    throw std::invalid_argument("HuxerUI HTTP proxy URL requires Custom mode");
  }
  if ((!StartsWithAsciiCaseInsensitive(request.url, "http://") &&
       !StartsWithAsciiCaseInsensitive(request.url, "https://")) ||
      ContainsInvalidLineCharacter(request.url)) {
    throw std::invalid_argument("HuxerUI HTTP URL must be an absolute HTTP or HTTPS URL");
  }
  const std::string effective_method = ResolveHttpMethod(request);
  const auto* stream = HttpBodyAccess::Stream(request.body);
  if ((effective_method == "GET" || effective_method == "HEAD") &&
      (stream || !HttpBodyAccess::BufferedBytes(request.body).empty())) {
    throw std::invalid_argument("HuxerUI HTTP GET and HEAD requests must not contain a body");
  }
  if (request.timeout.has_value() && *request.timeout <= std::chrono::milliseconds::zero()) {
    throw std::invalid_argument("HuxerUI HTTP timeout must be positive when specified");
  }
  if (request.read_idle_timeout && *request.read_idle_timeout <= std::chrono::milliseconds::zero()) {
    throw std::invalid_argument("HuxerUI HTTP read idle timeout must be positive");
  }
  if (stream && !stream->open) {
    throw std::invalid_argument("HuxerUI HTTP upload requires a stream opener");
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
    if (stream && (EqualsAsciiCaseInsensitive(header.name, "Content-Length") ||
                   EqualsAsciiCaseInsensitive(header.name, "Transfer-Encoding"))) {
      throw std::invalid_argument("HuxerUI HTTP upload framing uses the source's content length");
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
                HttpRequest request, std::function<void(HttpProgress)> progress)
      : application_(std::move(application)), transport_(std::move(transport)), request_(std::move(request)),
        progress_(std::move(progress)), read_idle_timeout_(request_.read_idle_timeout),
        max_response_bytes_(request_.max_response_bytes) {
    if (auto* stream = HttpBodyAccess::Stream(request_.body)) {
      upload_total_ = stream->content_length;
      open_upload_ = std::move(stream->open);
    } else {
      upload_total_ = HttpBodyAccess::BufferedBytes(request_.body).size();
    }
  }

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
      return HttpOpenEvent{.progress = std::nullopt, .response = false, .error = std::get<HttpError>(*error_)};
    }
    throw std::logic_error("HuxerUI HTTP request resumed without an event");
  }

  void SuspendRead(TaskContinuation continuation) {
    std::shared_ptr<HttpTransportOperation> operation;
    TaskContinuation ready;
    std::uint64_t read = 0;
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
        read = ++read_generation_;
        operation = operation_;
      }
    }

    if (read != 0 && read_idle_timeout_) {
      auto& runtime = *RequireHttpApplication(application_)->owner;
      const auto now = runtime.TimerNow();
      const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::time_point::max() - now);
      cancel_idle_timer_ = runtime.ScheduleTimerAt(now + std::min(*read_idle_timeout_, remaining),
                                                  [weak = weak_from_this(), read] {
        if (const auto self = weak.lock()) {
          self->OnReadTimeout(read);
        }
      });
    }
    if (operation) {
      operation->RequestRead();
    }
    ready.Resume();
  }

  IoResult<Bytes> TakeReadEvent(std::size_t maximum_bytes) {
    if (cancel_idle_timer_) {
      std::exchange(cancel_idle_timer_, {})();
    }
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
      if (const auto* error = std::get_if<IoError>(&*error_)) {
        return IoResult<Bytes>(*error);
      }
      const auto& error = std::get<HttpError>(*error_);
      return IoResult<Bytes>(IoError{
          error.code == HttpErrorCode::Timeout       ? IoErrorCode::Timeout
          : error.code == HttpErrorCode::Unsupported ? IoErrorCode::Unsupported
                                                      : IoErrorCode::Io,
          error.message});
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

  HttpResponse MakeResponse() {
    return HttpResponse(shared_from_this());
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
    // Runtime timer cancellation is application-thread confined. A late callback holds only a weak reference.
    if (const auto application = application_.lock();
        application && application->thread == std::this_thread::get_id() && cancel_idle_timer_) {
      std::exchange(cancel_idle_timer_, {})();
    }
    CancelUpload();
    if (operation && cancel_operation) {
      operation->Cancel();
    }
  }

private:
  using UploadReply = std::function<void(IoResult<Bytes>)>;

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
    if (open_upload_) {
      callbacks.read_upload = [weak](std::size_t maximum, UploadReply reply) {
        if (auto self = weak.lock()) {
          self->RequestUpload(maximum, std::move(reply));
        } else {
          reply(IoResult<Bytes>::Failure({IoErrorCode::Io, "HuxerUI HTTP upload operation ended"}));
        }
      };
    }

    std::shared_ptr<HttpTransportOperation> operation;
    try {
      operation = transport_->Start(std::move(request_), std::move(callbacks));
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
      if (canceled_ || (error_ && !transport_terminal_)) {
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

  void RequestUpload(std::size_t maximum, UploadReply reply) {
    auto application = application_.lock();
    std::uint64_t generation = 0;
    {
      std::scoped_lock lock(mutex_);
      if (application && !canceled_ && !error_ && !response_ && !upload_reply_) {
        upload_reply_.swap(reply);
        generation = ++upload_generation_;
      }
    }
    if (reply) {
      reply(IoResult<Bytes>::Failure({IoErrorCode::Io, "HuxerUI HTTP upload is no longer available"}));
      return;
    }
    try {
      application->Post([weak = weak_from_this(), maximum, generation] {
        if (auto self = weak.lock()) {
          self->StartUploadRead(maximum, generation);
        }
      });
    } catch (const std::exception& exception) {
      FinishUploadRead(IoResult<Bytes>::Failure({IoErrorCode::Io, exception.what()}));
    }
  }

  void StartUploadRead(std::size_t maximum, std::uint64_t generation) {
    {
      std::scoped_lock lock(mutex_);
      if (!upload_reply_) {
        return;
      }
    }
    try {
      auto task = UseApplicationTaskScope().Launch(ReadUpload(shared_from_this(), maximum));
      {
        std::scoped_lock lock(mutex_);
        if (upload_reply_ && upload_generation_ == generation) {
          upload_task_ = task;
          return;
        }
      }
      task.Cancel();
    } catch (const std::exception& exception) {
      FinishUploadRead(IoResult<Bytes>::Failure({IoErrorCode::Io, exception.what()}));
    }
  }

  static Task<void> ReadUpload(std::shared_ptr<HttpOperation> self, std::size_t maximum) {
    try {
      if (!self->upload_stream_) {
        auto opened = co_await self->open_upload_();
        if (!opened.Succeeded()) {
          self->FinishUploadRead(IoResult<Bytes>::Failure(std::move(opened).Error()));
          co_return;
        }
        self->upload_stream_.emplace(std::move(opened).Value());
      }
      auto chunk = co_await self->ReadUploadChunk(maximum);
      self->FinishUploadRead(std::move(chunk));
    } catch (const std::exception& exception) {
      self->FinishUploadRead(IoResult<Bytes>::Failure({IoErrorCode::Io, exception.what()}));
    } catch (...) {
      self->FinishUploadRead(IoResult<Bytes>::Failure({IoErrorCode::Io, "HuxerUI HTTP upload reader failed"}));
    }
  }

  Task<IoResult<Bytes>> ReadUploadChunk(std::size_t maximum) {
    if (upload_eof_) {
      co_return Bytes{};
    }
    auto& stream = *upload_stream_;
    if (!upload_total_) {
      auto chunk = co_await stream.ReadAsync(maximum);
      upload_eof_ = chunk.Succeeded() && chunk->empty();
      co_return chunk;
    }
    const auto remaining = *upload_total_ - uploaded_bytes_;
    Bytes bytes;
    if (remaining != 0) {
      auto chunk = co_await stream.ReadAsync(static_cast<std::size_t>(std::min<std::uint64_t>(maximum, remaining)));
      if (!chunk.Succeeded()) {
        co_return std::move(chunk).Error();
      }
      bytes = std::move(chunk).Value();
      if (bytes.empty()) {
        co_return IoError{IoErrorCode::Io, "HuxerUI HTTP upload ended before its declared length"};
      }
      uploaded_bytes_ += bytes.size();
    }
    if (uploaded_bytes_ == *upload_total_) {
      // A fixed-length transport may stop reading after the last byte. Check EOF before handing it that chunk.
      auto end = co_await stream.ReadAsync(1);
      if (!end.Succeeded()) {
        co_return std::move(end).Error();
      }
      if (!end->empty()) {
        co_return IoError{IoErrorCode::Io, "HuxerUI HTTP upload exceeded its declared length"};
      }
      upload_eof_ = true;
    }
    co_return bytes;
  }

  void FinishUploadRead(IoResult<Bytes> result) {
    UploadReply reply;
    {
      std::scoped_lock lock(mutex_);
      reply.swap(upload_reply_);
      upload_task_ = {};
    }
    if (reply) {
      reply(std::move(result));
    }
  }

  void CancelUpload() noexcept {
    UploadReply reply;
    TaskHandle task;
    {
      std::scoped_lock lock(mutex_);
      reply.swap(upload_reply_);
      task = std::exchange(upload_task_, {});
    }
    task.Cancel();
    if (reply) {
      reply(IoResult<Bytes>::Failure({IoErrorCode::Io, "HuxerUI HTTP upload was canceled"}));
    }
  }

  void OnUploadProgress(std::uint64_t transferred_bytes) noexcept {
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || response_ || error_ || !progress_) {
        return;
      }
      if (upload_total_) {
        transferred_bytes = std::min(transferred_bytes, *upload_total_);
      }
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

  void OnReadTimeout(std::uint64_t read) noexcept {
    std::shared_ptr<HttpTransportOperation> operation;
    TaskContinuation ready;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || !read_request_pending_ || read_generation_ != read) {
        return;
      }
      SetErrorLocked(IoError{IoErrorCode::Timeout, "HuxerUI HTTP response read timed out"});
      operation = operation_;
      ready = std::exchange(continuation_, {});
    }
    if (operation) {
      operation->Cancel();
    }
    ready.Resume();
  }

  void OnBody(Bytes body) noexcept {
    if (body.empty()) {
      OnError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP transport returned an empty body chunk"});
      return;
    }

    TaskContinuation ready;
    std::shared_ptr<HttpTransportOperation> cancel;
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
      } else if (max_response_bytes_ && body.size() > *max_response_bytes_ - received_bytes_) {
        SetErrorLocked(IoError{IoErrorCode::TooLarge, "HuxerUI HTTP response exceeded its size limit"});
        cancel = operation_;
      } else {
        received_bytes_ = SaturatingAdd(received_bytes_, body.size());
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
    if (cancel) {
      cancel->Cancel();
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
    CancelUpload();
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
    CancelUpload();
    ready.Resume();
  }

  void SetErrorLocked(std::variant<HttpError, IoError> error) noexcept {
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
      throw std::logic_error("HuxerUI HTTP response metadata is unavailable");
    }
    return *response_;
  }

  mutable std::mutex mutex_;
  std::weak_ptr<ApplicationRuntimeState> application_;
  std::shared_ptr<HttpTransport> transport_;
  HttpRequest request_;
  std::function<void(HttpProgress)> progress_;
  std::optional<std::uint64_t> upload_total_;
  std::function<Task<IoResult<AsyncInputStream>>()> open_upload_;
  std::optional<AsyncInputStream> upload_stream_;
  std::uint64_t uploaded_bytes_ = 0;
  bool upload_eof_ = false;
  UploadReply upload_reply_;
  TaskHandle upload_task_;
  std::uint64_t upload_generation_ = 0;
  const std::optional<std::chrono::milliseconds> read_idle_timeout_;
  const std::optional<std::uint64_t> max_response_bytes_;
  std::function<void()> cancel_idle_timer_;
  std::uint64_t read_generation_ = 0;
  std::uint64_t received_bytes_ = 0;
  std::shared_ptr<HttpTransportOperation> operation_;
  TaskContinuation continuation_;
  std::optional<HttpTransportResponse> response_;
  std::optional<std::variant<HttpError, IoError>> error_;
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

Task<HttpResult<HttpResponse>> SendHttpRequest(std::weak_ptr<ApplicationRuntimeState> original,
                                              std::shared_ptr<HttpTransport> transport, HttpRequest request,
                                              std::function<void(HttpProgress)> progress) {
  const auto application = RequireHttpApplication(original);
  if (!transport) {
    co_return HttpResult<HttpResponse>(HttpError{
        HttpErrorCode::Unsupported,
        "HuxerUI HTTP is not supported by the current platform adapter",
    });
  }
  if (request.proxy.mode == HttpProxyMode::Custom &&
      ParseHttpProxyUrl(request.proxy.url)->scheme != HttpProxyScheme::Http) {
    co_return HttpError{HttpErrorCode::Unsupported, "HuxerUI HTTP proxy scheme is not supported"};
  }

  auto operation = std::make_shared<HttpOperation>(original, std::move(transport), std::move(request),
                                                   std::move(progress));
  std::erase_if(application->http_operations, [](const auto& pending) { return pending.expired(); });
  application->http_operations.push_back(operation);
  while (true) {
    HttpOpenEvent event = co_await TaskAwaiter<HttpOpenAwaiter>(operation);
    if (event.progress.has_value()) {
      operation->ReportProgress(std::move(*event.progress));
      continue;
    }
    if (event.error.has_value()) {
      co_return HttpResult<HttpResponse>(std::move(*event.error));
    }
    if (event.response) {
      co_return HttpResult<HttpResponse>(operation->MakeResponse());
    }
  }
}

Task<IoResult<Bytes>> ReadHttpStream(HttpReadCancellation cancellation, std::size_t maximum_bytes) {
  cancellation.Operation()->RequireReadable();
  auto data = co_await TaskAwaiter<HttpReadAwaiter>(cancellation.Operation(), maximum_bytes);
  if (!data.Succeeded() || data->empty()) {
    cancellation.Finish(true);
    co_return data;
  }
  auto progress = cancellation.Operation()->MakeDownloadProgress(data->size());
  cancellation.Operation()->ReportProgress(std::move(progress));
  cancellation.Finish(false);
  co_return data;
}

} // namespace

Task<IoResult<Bytes>> HttpOperation::ReadAsync(std::size_t maximum_bytes) {
  RequireReadable();
  return ReadHttpStream(HttpReadCancellation(shared_from_this()), maximum_bytes);
}

#ifndef __EMSCRIPTEN__
IoResult<Bytes> ReadHttpUploadBlocking(const HttpUploadRead& read, std::size_t maximum_bytes) {
  auto promise = std::make_shared<std::promise<IoResult<Bytes>>>();
  auto result = promise->get_future();
  try {
    read(maximum_bytes, [promise = std::move(promise)](IoResult<Bytes> bytes) {
      promise->set_value(std::move(bytes));
    });
    return result.get();
  } catch (const std::exception& exception) {
    return IoResult<Bytes>::Failure({IoErrorCode::Io, exception.what()});
  }
}
#endif

std::string ResolveHttpMethod(const HttpRequest& request) {
  if (request.custom_method.has_value()) {
    return *request.custom_method;
  }
  return StandardMethodName(request.method);
}

std::string ParsedHttpProxy::Authority() const {
  if (ipv6) {
    return "[" + host + "]:" + std::to_string(port);
  }
  return host + ":" + std::to_string(port);
}

std::string ParsedHttpProxy::CanonicalUri() const {
  return "http://" + Authority();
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
  if (scheme_text.front() < 'a' || scheme_text.front() > 'z' ||
      !std::ranges::all_of(scheme_text, [](char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
               character == '+' || character == '-' || character == '.';
      })) {
    return std::nullopt;
  }
  const auto scheme = scheme_text == "http" ? HttpProxyScheme::Http : HttpProxyScheme::Unsupported;

  std::string_view authority = proxy_url.substr(scheme_separator + 3U);
  if (!authority.empty() && authority.back() == '/') {
    authority.remove_suffix(1U);
  }
  if (authority.empty() || authority.find('/') != std::string_view::npos ||
      authority.find('?') != std::string_view::npos || authority.find('#') != std::string_view::npos ||
      authority.find('@') != std::string_view::npos || authority.find('\\') != std::string_view::npos) {
    return std::nullopt;
  }

  const auto split = SplitHttpAuthority(authority);
  if (!split || (!split->ipv6 && !std::ranges::all_of(split->host, IsValidProxyHostCharacter))) {
    return std::nullopt;
  }

  const auto port = ParsePort(split->port);
  if (!port.has_value()) {
    return std::nullopt;
  }
  return ParsedHttpProxy{
      .scheme = scheme,
      .host = LowercaseAscii(split->host),
      .ipv6 = split->ipv6,
      .port = *port,
  };
}

std::optional<HttpOrigin> ParseHttpOrigin(std::string_view url) {
  if (ContainsInvalidLineCharacter(url)) {
    return std::nullopt;
  }
  const std::size_t scheme_separator = url.find("://");
  if (scheme_separator == std::string_view::npos || scheme_separator == 0U) {
    return std::nullopt;
  }
  std::string scheme = LowercaseAscii(url.substr(0U, scheme_separator));
  if (scheme != "http" && scheme != "https") {
    return std::nullopt;
  }
  const std::uint16_t default_port = scheme == "https" ? 443U : 80U;
  std::string_view rest = url.substr(scheme_separator + 3U);
  const std::size_t authority_end = rest.find_first_of("/?#");
  std::string_view authority = authority_end == std::string_view::npos ? rest : rest.substr(0U, authority_end);
  if (authority.find('\\') != std::string_view::npos) {
    return std::nullopt;
  }
  if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) {
    authority.remove_prefix(at + 1U);
  }
  const auto split = SplitHttpAuthority(authority);
  if (!split) {
    return std::nullopt;
  }
  const auto port = split->port.empty() ? std::optional<std::uint16_t>(default_port) : ParsePort(split->port);
  if (!port) {
    return std::nullopt;
  }

  return HttpOrigin{
      .scheme = std::move(scheme),
      .host = LowercaseAscii(split->host),
      .port = *port,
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
    return method != "POST";
  case 307:
  case 308:
    return true;
  default:
    return false;
  }
}

std::string RedirectMethod(int status_code, std::string_view method) {
  if (status_code == 303) {
    return method == "HEAD" ? "HEAD" : "GET";
  }
  if ((status_code == 301 || status_code == 302) && method == "POST") {
    return "GET";
  }
  return std::string(method);
}

void DisconnectHttpOperations(ApplicationRuntimeState& application) noexcept {
  for (const auto& weak : application.http_operations) {
    if (const auto operation = weak.lock()) operation->Cancel();
  }
  application.http_operations.clear();
}

} // namespace huxerui::detail

namespace huxerui {

HttpBody::HttpBody(Bytes bytes) : value_(std::move(bytes)) {}

HttpBody::HttpBody(const std::string& text) : HttpBody(std::string_view(text)) {}

HttpBody::HttpBody(std::string_view text) {
  const auto bytes = std::as_bytes(std::span(text.data(), text.size()));
  std::get<Bytes>(value_).assign(bytes.begin(), bytes.end());
}

HttpBody::HttpBody(const char* text) : HttpBody(text ? std::string_view(text) : std::string_view{}) {
  if (text == nullptr) {
    throw std::invalid_argument("HuxerUI HTTP body text must not be null");
  }
}

HttpBody HttpBody::FromStream(std::function<Task<IoResult<AsyncInputStream>>()> open,
                              std::optional<std::uint64_t> content_length) {
  if (!open) {
    throw std::invalid_argument("HuxerUI HTTP upload requires a stream opener");
  }
  HttpBody body;
  body.value_ = Stream{std::move(open), content_length};
  return body;
}

HttpResponse::HttpResponse(std::shared_ptr<detail::HttpOperation> operation)
    : operation_(std::move(operation)), body_(detail::StreamAccess::MakeAsyncInputStream(operation_)) {}

HttpResponse::HttpResponse(HttpResponse&& other) noexcept
    : operation_(std::move(other.operation_)), body_(std::move(other.body_)) {}

HttpResponse& HttpResponse::operator=(HttpResponse&& other) noexcept {
  if (this != &other) {
    operation_ = std::move(other.operation_);
    body_ = std::move(other.body_);
  }
  return *this;
}

HttpResponse::~HttpResponse() = default;

const std::string& HttpResponse::Url() const {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response has been moved from");
  }
  return operation_->Url();
}

int HttpResponse::StatusCode() const {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response has been moved from");
  }
  return operation_->StatusCode();
}

std::span<const HttpHeader> HttpResponse::Headers() const {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response has been moved from");
  }
  return operation_->Headers();
}

AsyncInputStream& HttpResponse::Body() {
  if (!operation_) {
    throw std::logic_error("HuxerUI HTTP response has been moved from");
  }
  return body_;
}

Task<IoResult<Bytes>> HttpResponse::ReadBytesAsync() {
  return detail::StreamAccess::ReadBytesAsync(Body());
}

Task<IoResult<std::string>> HttpResponse::ReadStringAsync() {
  return detail::StreamAccess::ReadStringAsync(Body());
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

} // namespace huxerui
