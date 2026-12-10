#include "linux_internal.h"

#include "linux_http_internal.h"

#include <libsoup/soup.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "io/http_internal.h"

namespace huxerui::detail {

namespace {

constexpr gsize read_buffer_size = 64U * 1024U;
constexpr int max_redirects = 20;

struct LinuxUploadState {
  HttpUploadRead read;
  std::mutex mutex;
  std::optional<IoResult<Bytes>> chunk;
  std::size_t offset = 0;
  GCancellable* ready = nullptr;

  ~LinuxUploadState() { g_clear_object(&ready); }
};

struct LinuxUploadStream {
  GInputStream parent;
  std::shared_ptr<LinuxUploadState>* state;
};

using LinuxUploadStreamClass = GInputStreamClass;

void LinuxUploadPollableInit(GPollableInputStreamInterface* interface);
G_DEFINE_TYPE_WITH_CODE(LinuxUploadStream, linux_upload_stream, G_TYPE_INPUT_STREAM,
                        G_IMPLEMENT_INTERFACE(G_TYPE_POLLABLE_INPUT_STREAM, LinuxUploadPollableInit))

gssize CopyUploadChunk(const IoResult<Bytes>& chunk, std::size_t& offset, void* buffer, gsize count, GError** error) {
  if (!chunk.Succeeded()) {
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, chunk.Error().message.c_str());
    return -1;
  }
  const auto copied = std::min(count, chunk->size() - offset);
  if (copied != 0) {
    std::memcpy(buffer, chunk->data() + offset, copied);
    offset += copied;
  }
  return static_cast<gssize>(copied);
}

gssize ReadUploadNonblocking(GPollableInputStream* stream, void* buffer, gsize count, GError** error) {
  const auto state = *reinterpret_cast<LinuxUploadStream*>(stream)->state;
  GCancellable* wake = nullptr;
  {
    std::scoped_lock lock(state->mutex);
    if (state->chunk) {
      const auto copied = CopyUploadChunk(*state->chunk, state->offset, buffer, count, error);
      if (copied > 0 && state->offset == state->chunk->Value().size()) {
        state->chunk.reset();
        state->offset = 0;
        g_clear_object(&state->ready);
      }
      return copied;
    }
    if (!state->ready) {
      state->ready = g_cancellable_new();
      wake = state->ready;
    }
  }
  if (wake) {
    // The network context can keep servicing other requests while the application provides the next chunk.
    state->read(std::min(count, read_buffer_size), [state, wake](IoResult<Bytes> chunk) {
      std::scoped_lock lock(state->mutex);
      state->chunk.emplace(std::move(chunk));
      g_cancellable_cancel(wake);
    });
  }
  g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK, "HuxerUI HTTP upload is waiting for input");
  return -1;
}

void LinuxUploadPollableInit(GPollableInputStreamInterface* interface) {
  interface->is_readable = [](GPollableInputStream* stream) -> gboolean {
    const auto& state = *reinterpret_cast<LinuxUploadStream*>(stream)->state;
    std::scoped_lock lock(state->mutex);
    return state->chunk.has_value() || !state->ready;
  };
  interface->create_source = [](GPollableInputStream* stream, GCancellable* cancellable) {
    const auto& state = *reinterpret_cast<LinuxUploadStream*>(stream)->state;
    std::scoped_lock lock(state->mutex);
    GSource* wake = state->ready ? g_cancellable_source_new(state->ready) : g_idle_source_new();
    GSource* source = g_pollable_source_new_full(stream, wake, cancellable);
    g_source_unref(wake);
    return source;
  };
  interface->read_nonblocking = ReadUploadNonblocking;
}

void linux_upload_stream_init(LinuxUploadStream*) {}

void linux_upload_stream_class_init(LinuxUploadStreamClass* type) {
  G_OBJECT_CLASS(type)->finalize = [](GObject* object) {
    delete reinterpret_cast<LinuxUploadStream*>(object)->state;
    G_OBJECT_CLASS(linux_upload_stream_parent_class)->finalize(object);
  };
  type->read_fn = [](GInputStream* stream, void* buffer, gsize count, GCancellable*, GError** error) {
    const auto& state = *reinterpret_cast<LinuxUploadStream*>(stream)->state;
    std::size_t offset = 0;
    return CopyUploadChunk(ReadHttpUploadBlocking(state->read, std::min(count, read_buffer_size)),
                           offset, buffer, count, error);
  };
}

std::string ErrorMessage(const GError* error) {
  if (error == nullptr || error->message == nullptr || error->message[0] == '\0') {
    return "HuxerUI Linux HTTP request failed";
  }
  return "HuxerUI Linux HTTP request failed: " + std::string(error->message);
}

bool EqualsAsciiCaseInsensitive(std::string_view first, std::string_view second) noexcept {
  if (first.size() != second.size()) {
    return false;
  }
  for (std::size_t index = 0; index < first.size(); ++index) {
    unsigned char left = first[index];
    unsigned char right = second[index];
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

std::optional<std::uint64_t> ParseContentLength(const std::vector<HttpHeader>& headers) noexcept {
  std::optional<std::uint64_t> content_length;
  for (const HttpHeader& header : headers) {
    if (EqualsAsciiCaseInsensitive(header.name, "Content-Encoding") ||
        EqualsAsciiCaseInsensitive(header.name, "Transfer-Encoding")) {
      return std::nullopt;
    }
    if (!EqualsAsciiCaseInsensitive(header.name, "Content-Length")) {
      continue;
    }
    std::uint64_t value = 0;
    if (header.value.empty()) {
      return std::nullopt;
    }
    for (const unsigned char character : header.value) {
      if (character < '0' || character > '9') {
        return std::nullopt;
      }
      const std::uint64_t digit = character - '0';
      if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10U) {
        return std::nullopt;
      }
      value = value * 10U + digit;
    }
    if (content_length.has_value() && *content_length != value) {
      return std::nullopt;
    }
    content_length = value;
  }
  return content_length;
}

class LinuxHttpRequest;

class LinuxHttpWorker final : public std::enable_shared_from_this<LinuxHttpWorker> {
public:
  static std::shared_ptr<LinuxHttpWorker> Create() {
    auto worker = std::shared_ptr<LinuxHttpWorker>(new LinuxHttpWorker());
    worker->StartThread();
    return worker;
  }

  ~LinuxHttpWorker() {
    if (loop_ != nullptr) {
      g_main_loop_unref(loop_);
    }
    if (context_ != nullptr) {
      g_main_context_unref(context_);
    }
  }

  void Post(std::function<void()> callback) {
    struct Invocation {
      std::function<void()> callback;
    };
    auto* invocation = new Invocation{std::move(callback)};
    g_main_context_invoke_full(
        context_,
        G_PRIORITY_DEFAULT,
        [](gpointer data) -> gboolean {
          auto* value = static_cast<Invocation*>(data);
          try {
            value->callback();
          } catch (...) {
          }
          return G_SOURCE_REMOVE;
        },
        invocation,
        [](gpointer data) { delete static_cast<Invocation*>(data); }
    );
  }

  void Queue(std::shared_ptr<LinuxHttpRequest> request);
  void Remove(LinuxHttpRequest* request) noexcept;

  void Stop() noexcept {
    if (!thread_.joinable()) {
      return;
    }
    if (thread_.get_id() == std::this_thread::get_id()) {
      StopOnNetworkThread();
      thread_.detach();
      return;
    }
    g_main_context_invoke_full(
        context_,
        G_PRIORITY_DEFAULT,
        [](gpointer data) -> gboolean {
          static_cast<LinuxHttpWorker*>(data)->StopOnNetworkThread();
          return G_SOURCE_REMOVE;
        },
        this,
        nullptr
    );
    thread_.join();
  }

private:
  LinuxHttpWorker() : context_(g_main_context_new()), loop_(g_main_loop_new(context_, false)) {}

  void StartThread() {
    const std::shared_ptr<LinuxHttpWorker> self = shared_from_this();
    thread_ = std::thread([self] { self->Run(); });
    std::unique_lock lock(ready_mutex_);
    ready_condition_.wait(lock, [this] { return ready_; });
  }

  void Run() noexcept {
    g_main_context_push_thread_default(context_);
    session_ = soup_session_new();
    soup_session_set_timeout(session_, 0);
    {
      std::lock_guard lock(ready_mutex_);
      ready_ = true;
    }
    ready_condition_.notify_all();
    g_main_loop_run(loop_);
    g_clear_object(&session_);
    g_main_context_pop_thread_default(context_);
  }

  void StopOnNetworkThread() noexcept;

  void MaybeQuit() noexcept {
    if (stopping_ && requests_.empty()) {
      g_main_loop_quit(loop_);
    }
  }

  GMainContext* context_ = nullptr;
  GMainLoop* loop_ = nullptr;
  SoupSession* session_ = nullptr;
  std::thread thread_;
  std::mutex ready_mutex_;
  std::condition_variable ready_condition_;
  bool ready_ = false;
  bool stopping_ = false;
  std::vector<std::shared_ptr<LinuxHttpRequest>> requests_;
};

class LinuxHttpRequest final : public HttpTransportOperation, public std::enable_shared_from_this<LinuxHttpRequest> {
public:
  LinuxHttpRequest(
      std::weak_ptr<LinuxHttpWorker> worker, HttpRequest request, HttpTransportCallbacks callbacks
  )
      : worker_(std::move(worker)), request_(std::move(request)), callbacks_(std::move(callbacks)),
        cancellable_(g_cancellable_new()) {}

  ~LinuxHttpRequest() override {
    g_object_unref(cancellable_);
  }

  [[nodiscard]] bool Finished() const noexcept {
    std::scoped_lock lock(mutex_);
    return finished_;
  }

  void Start(SoupSession* session) noexcept {
    try {
      active_session_ = session;
      if (request_.proxy.mode == HttpProxyMode::Direct) {
        owned_session_ = soup_session_new();
        soup_session_set_timeout(owned_session_, 0);
        GProxyResolver* resolver = g_simple_proxy_resolver_new("direct://", nullptr);
        soup_session_set_proxy_resolver(owned_session_, resolver);
        g_object_unref(resolver);
        active_session_ = owned_session_;
      } else if (request_.proxy.mode == HttpProxyMode::Custom) {
        const std::optional<ParsedHttpProxy> parsed = ParseHttpProxyUrl(request_.proxy.url);
        if (!parsed.has_value()) {
          FinishWithoutNative(HttpError{HttpErrorCode::Transport, "HuxerUI Linux HTTP proxy URL is invalid"});
          return;
        }
        owned_session_ = soup_session_new();
        soup_session_set_timeout(owned_session_, 0);
        const std::string proxy_uri = parsed->CanonicalUri();
        GProxyResolver* resolver = g_simple_proxy_resolver_new(proxy_uri.c_str(), nullptr);
        soup_session_set_proxy_resolver(owned_session_, resolver);
        g_object_unref(resolver);
        active_session_ = owned_session_;
      }

      current_url_ = request_.url;
      current_method_ = ResolveHttpMethod(request_);
      current_headers_ = request_.headers;
      const auto* source = HttpBodyAccess::Stream(request_.body);
      has_body_ = !HttpBodyAccess::BufferedBytes(request_.body).empty() || source;
      manage_redirects_ = request_.redirect_policy != HttpRedirectPolicy::Follow || source ||
                          std::ranges::any_of(current_headers_, [](const HttpHeader& header) {
                            return IsSensitiveRedirectHeader(header.name);
                          });
      if (source && source->content_length.value_or(0) > static_cast<std::uint64_t>(std::numeric_limits<gssize>::max())) {
        FinishWithoutNative({HttpErrorCode::Unsupported, "HuxerUI Linux HTTP upload length is out of range"});
        return;
      }
      redirect_count_ = 0;

      if (request_.timeout.has_value()) {
        const std::chrono::milliseconds::rep count = request_.timeout->count();
        const auto maximum = static_cast<std::chrono::milliseconds::rep>(std::numeric_limits<guint>::max());
        timeout_source_ = g_timeout_source_new(static_cast<guint>(std::min(count, maximum)));
        auto* timeout_request = new std::shared_ptr<LinuxHttpRequest>(shared_from_this());
        g_source_set_callback(
            timeout_source_,
            [](gpointer data) -> gboolean {
              (*static_cast<std::shared_ptr<LinuxHttpRequest>*>(data))->Timeout();
              return G_SOURCE_REMOVE;
            },
            timeout_request,
            [](gpointer data) { delete static_cast<std::shared_ptr<LinuxHttpRequest>*>(data); }
        );
        g_source_attach(timeout_source_, g_main_context_get_thread_default());
      }

      SendHop();
    } catch (const std::exception& error) {
      FinishWithoutNative(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI Linux HTTP request failed: " + std::string(error.what()),
      });
    } catch (...) {
      FinishWithoutNative(HttpError{HttpErrorCode::Transport, "HuxerUI Linux HTTP request failed"});
    }
  }

  void RequestRead() override {
    if (const std::shared_ptr<LinuxHttpWorker> worker = worker_.lock()) {
      const std::shared_ptr<LinuxHttpRequest> request = shared_from_this();
      worker->Post([request] { request->ReadOnNetworkThread(); });
    }
  }

  void Cancel() noexcept override {
    if (!SuppressCompletion()) {
      return;
    }
    if (const std::shared_ptr<LinuxHttpWorker> worker = worker_.lock()) {
      const std::shared_ptr<LinuxHttpRequest> request = shared_from_this();
      worker->Post([request] { request->CancelOnNetworkThread(); });
    }
  }

  void CancelOnNetworkThread() noexcept {
    {
      std::scoped_lock lock(mutex_);
      finished_ = true;
      callbacks_ = {};
    }
    g_cancellable_cancel(cancellable_);
    if (!native_pending_) {
      CleanupNative();
      RemoveFromTransport();
    }
  }

private:
  [[nodiscard]] bool SuppressCompletion() noexcept {
    std::scoped_lock lock(mutex_);
    if (finished_) {
      return false;
    }
    finished_ = true;
    return true;
  }

  void SendHop() {
    g_clear_object(&message_);
    message_ = soup_message_new(current_method_.c_str(), current_url_.c_str());
    if (message_ == nullptr) {
      FinishWithoutNative(HttpError{HttpErrorCode::Transport, "HuxerUI Linux HTTP URL could not be parsed"});
      return;
    }
    if (manage_redirects_) {
      soup_message_add_flags(message_, SOUP_MESSAGE_NO_REDIRECT);
    }

    SoupMessageHeaders* request_headers = soup_message_get_request_headers(message_);
    for (const HttpHeader& header : current_headers_) {
      soup_message_headers_append(request_headers, header.name.c_str(), header.value.c_str());
    }
    const auto* source = HttpBodyAccess::Stream(request_.body);
    const auto buffered = HttpBodyAccess::BufferedBytes(request_.body);
    if (has_body_ && source) {
      auto state = std::make_shared<LinuxUploadState>();
      {
        std::scoped_lock lock(mutex_);
        state->read = callbacks_.read_upload;
      }
      if (!state->read) {
        FinishWithoutNative({HttpErrorCode::Transport, "HuxerUI Linux HTTP upload source is unavailable"});
        return;
      }
      auto* stream = reinterpret_cast<LinuxUploadStream*>(g_object_new(linux_upload_stream_get_type(), nullptr));
      stream->state = new std::shared_ptr<LinuxUploadState>(std::move(state));
      const auto length = source->content_length;
      // A zero-length native body can skip the reader. Drive it to EOF to verify the declared length.
      const auto wire_length = length.value_or(0) != 0 ? static_cast<gssize>(*length) : -1;
      soup_message_set_request_body(message_, nullptr, G_INPUT_STREAM(stream), wire_length);
      g_object_unref(stream);
      g_signal_connect(message_, "wrote-body-data", G_CALLBACK(+[](SoupMessage*, guint size, gpointer data) {
        static_cast<LinuxHttpRequest*>(data)->PublishUpload(size);
      }), this);
      g_signal_connect(message_, "restarted", G_CALLBACK(+[](SoupMessage*, gpointer data) {
        // A restarted libsoup message would need a fresh body stream.
        g_cancellable_cancel(static_cast<LinuxHttpRequest*>(data)->cancellable_);
      }), this);
    } else if (has_body_) {
      SetBufferedRequestBody(message_);
      g_signal_connect(message_, "restarted", G_CALLBACK(+[](SoupMessage* message, gpointer data) {
        auto* request = static_cast<LinuxHttpRequest*>(data);
        // libsoup clears the body on restart. Restore it when the method is preserved.
        if (g_strcmp0(soup_message_get_method(message), request->current_method_.c_str()) == 0) {
          request->SetBufferedRequestBody(message);
        }
      }), this);
    }

    if (has_body_ && !source && !upload_reported_) {
      upload_reported_ = true;
      std::function<void(std::uint64_t)> upload_progress;
      {
        std::scoped_lock lock(mutex_);
        if (!finished_) {
          upload_progress = callbacks_.upload_progress;
        }
      }
      if (upload_progress) {
        upload_progress(static_cast<std::uint64_t>(buffered.size()));
      }
    }

    native_pending_ = true;
    auto* callback_request = new std::shared_ptr<LinuxHttpRequest>(shared_from_this());
    soup_session_send_async(
        active_session_,
        message_,
        G_PRIORITY_DEFAULT,
        cancellable_,
        [](GObject* source, GAsyncResult* result, gpointer data) {
          std::unique_ptr<std::shared_ptr<LinuxHttpRequest>> request(
              static_cast<std::shared_ptr<LinuxHttpRequest>*>(data)
          );
          (*request)->ReceiveHeaders(SOUP_SESSION(source), result);
        },
        callback_request
    );
  }

  void SetBufferedRequestBody(SoupMessage* message) noexcept {
    const auto bytes = HttpBodyAccess::BufferedBytes(request_.body);
    GBytes* body = g_bytes_new_static(bytes.data(), bytes.size());
    soup_message_set_request_body_from_bytes(message, nullptr, body);
    g_bytes_unref(body);
  }

  void HandleRedirect(GInputStream* stream, int status_code, const char* location) noexcept {
    g_input_stream_close(stream, nullptr, nullptr);
    g_object_unref(stream);

    if (redirect_count_ >= max_redirects) {
      FinishTerminal(HttpError{HttpErrorCode::Transport, "HuxerUI Linux HTTP exceeded maximum redirects"});
      return;
    }

    GUri* base_uri = soup_message_get_uri(message_);
    GError* uri_error = nullptr;
    GUri* resolved = g_uri_parse_relative(
        base_uri, location, static_cast<GUriFlags>(SOUP_HTTP_URI_FLAGS | G_URI_FLAGS_PARSE_RELAXED), &uri_error
    );
    if (resolved == nullptr) {
      HttpError error{HttpErrorCode::Transport, ErrorMessage(uri_error)};
      if (uri_error != nullptr) {
        g_error_free(uri_error);
      }
      FinishTerminal(std::move(error));
      return;
    }

    const char* scheme = g_uri_get_scheme(resolved);
    std::string next_url;
    if (scheme != nullptr &&
        (EqualsAsciiCaseInsensitive(scheme, "http") || EqualsAsciiCaseInsensitive(scheme, "https"))) {
      const std::unique_ptr<char, decltype(&g_free)> text(
          g_uri_to_string_partial(resolved, G_URI_HIDE_FRAGMENT), g_free
      );
      if (text) {
        next_url = text.get();
      }
    }
    g_uri_unref(resolved);
    if (next_url.empty()) {
      FinishTerminal(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI Linux HTTP redirect target must use an HTTP or HTTPS URL",
      });
      return;
    }

    const bool cross_origin = !SameHttpOrigin(current_url_, next_url);
    if (cross_origin && request_.redirect_policy == HttpRedirectPolicy::FollowSameOriginOnly) {
      FinishTerminal(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP blocked cross-origin redirect"});
      return;
    }

    const bool keep_body = RedirectPreservesBody(status_code, current_method_) && has_body_;
    if (HttpBodyAccess::Stream(request_.body) && keep_body) {
      FinishTerminal(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI HTTP redirect requires replaying the upload",
      });
      return;
    }

    if (cross_origin) {
      std::erase_if(current_headers_, [](const HttpHeader& header) { return IsSensitiveRedirectHeader(header.name); });
    }
    if (!keep_body && has_body_) {
      has_body_ = false;
      std::erase_if(current_headers_, [](const HttpHeader& header) { return IsRedirectBodyHeader(header.name); });
    }

    current_method_ = RedirectMethod(status_code, current_method_);
    current_url_ = std::move(next_url);
    ++redirect_count_;
    try {
      SendHop();
    } catch (const std::exception& error) {
      FinishWithoutNative(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI Linux HTTP redirect failed: " + std::string(error.what()),
      });
    } catch (...) {
      FinishWithoutNative(HttpError{HttpErrorCode::Transport, "HuxerUI Linux HTTP redirect failed"});
    }
  }

  void PublishUpload(guint size) {
    std::function<void(std::uint64_t)> callback;
    {
      std::scoped_lock lock(mutex_);
      callback = callbacks_.upload_progress;
    }
    uploaded_ += size;
    if (callback) {
      callback(uploaded_);
    }
  }

  void Timeout() noexcept {
    HttpTransportCallbacks callbacks;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      finished_ = true;
      callbacks = std::move(callbacks_);
    }
    if (callbacks.error) {
      callbacks.error(HttpError{HttpErrorCode::Timeout, "HuxerUI HTTP request timed out"});
    }
    g_cancellable_cancel(cancellable_);
    if (!native_pending_) {
      CleanupNative();
      RemoveFromTransport();
    }
  }

  void ReceiveHeaders(SoupSession* session, GAsyncResult* result) noexcept {
    GError* error = nullptr;
    GInputStream* stream = soup_session_send_finish(session, result, &error);
    native_pending_ = false;
    if (error != nullptr || stream == nullptr) {
      const HttpErrorCode code = error != nullptr && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT)
                                     ? HttpErrorCode::Timeout
                                     : HttpErrorCode::Transport;
      const HttpError request_error{code, ErrorMessage(error)};
      if (stream != nullptr) {
        g_object_unref(stream);
      }
      if (error != nullptr) {
        g_error_free(error);
      }
      FinishTerminal(request_error);
      return;
    }
    if (Finished()) {
      g_input_stream_close(stream, nullptr, nullptr);
      g_object_unref(stream);
      CleanupNative();
      RemoveFromTransport();
      return;
    }

    const int status_code = static_cast<int>(soup_message_get_status(message_));
    if (manage_redirects_ && request_.redirect_policy != HttpRedirectPolicy::Manual &&
        IsRedirectStatusCode(status_code)) {
      const char* location =
          soup_message_headers_get_one(soup_message_get_response_headers(message_), "Location");
      if (location != nullptr && location[0] != '\0') {
        HandleRedirect(stream, status_code, location);
        return;
      }
    }

    input_stream_ = stream;

    try {
      HttpTransportResponse response{
          .url = {},
          .status_code = status_code,
          .headers = {},
          .body_size = std::nullopt,
      };
      if (GUri* uri = soup_message_get_uri(message_)) {
        const std::unique_ptr<char, decltype(&g_free)> text(g_uri_to_string(uri), g_free);
        if (text) {
          response.url = text.get();
        }
      }
      SoupMessageHeadersIter iterator;
      soup_message_headers_iter_init(&iterator, soup_message_get_response_headers(message_));
      const char* name = nullptr;
      const char* value = nullptr;
      while (soup_message_headers_iter_next(&iterator, &name, &value)) {
        response.headers.push_back({name != nullptr ? name : "", value != nullptr ? value : ""});
      }
      if (current_method_ == "HEAD" || (response.status_code >= 100 && response.status_code < 200) ||
          response.status_code == 204 || response.status_code == 304) {
        response.body_size = 0;
      } else {
        response.body_size = ParseContentLength(response.headers);
      }
      std::function<void(HttpTransportResponse)> response_callback;
      {
        std::scoped_lock lock(mutex_);
        if (!finished_) {
          response_callback = callbacks_.response;
        }
      }
      if (response_callback) {
        response_callback(std::move(response));
      }
    } catch (...) {
      FinishTerminal(HttpError{HttpErrorCode::Transport, "HuxerUI Linux HTTP response could not be converted"});
    }
  }

  void ReadOnNetworkThread() noexcept {
    if (Finished() || input_stream_ == nullptr || native_pending_) {
      return;
    }
    native_pending_ = true;
    auto* callback_request = new std::shared_ptr<LinuxHttpRequest>(shared_from_this());
    g_input_stream_read_bytes_async(
        input_stream_,
        read_buffer_size,
        G_PRIORITY_DEFAULT,
        cancellable_,
        [](GObject* source, GAsyncResult* result, gpointer data) {
          std::unique_ptr<std::shared_ptr<LinuxHttpRequest>> request(
              static_cast<std::shared_ptr<LinuxHttpRequest>*>(data)
          );
          (*request)->ReceiveBody(G_INPUT_STREAM(source), result);
        },
        callback_request
    );
  }

  void ReceiveBody(GInputStream* stream, GAsyncResult* result) noexcept {
    GError* error = nullptr;
    GBytes* bytes = g_input_stream_read_bytes_finish(stream, result, &error);
    native_pending_ = false;
    if (Finished()) {
      if (bytes != nullptr) {
        g_bytes_unref(bytes);
      }
      if (error != nullptr) {
        g_error_free(error);
      }
      CleanupNative();
      RemoveFromTransport();
      return;
    }
    if (error != nullptr || bytes == nullptr) {
      const HttpErrorCode code = error != nullptr && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT)
                                     ? HttpErrorCode::Timeout
                                     : HttpErrorCode::Transport;
      HttpError request_error{code, ErrorMessage(error)};
      if (bytes != nullptr) {
        g_bytes_unref(bytes);
      }
      if (error != nullptr) {
        g_error_free(error);
      }
      FinishTerminal(std::move(request_error));
      return;
    }

    gsize size = 0;
    const auto* data = static_cast<const std::byte*>(g_bytes_get_data(bytes, &size));
    if (size == 0) {
      g_bytes_unref(bytes);
      FinishComplete();
      return;
    }
    Bytes body(data, data + size);
    g_bytes_unref(bytes);
    std::function<void(Bytes)> body_callback;
    {
      std::scoped_lock lock(mutex_);
      if (!finished_) {
        body_callback = callbacks_.body;
      }
    }
    if (body_callback) {
      body_callback(std::move(body));
    }
  }

  void FinishComplete() noexcept {
    HttpTransportCallbacks callbacks;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      finished_ = true;
      callbacks = std::move(callbacks_);
    }
    CleanupNative();
    if (callbacks.complete) {
      callbacks.complete();
    }
    RemoveFromTransport();
  }

  void FinishTerminal(HttpError error) noexcept {
    HttpTransportCallbacks callbacks;
    bool notify = false;
    {
      std::scoped_lock lock(mutex_);
      if (!finished_) {
        finished_ = true;
        callbacks = std::move(callbacks_);
        notify = true;
      }
    }
    CleanupNative();
    if (notify && callbacks.error) {
      callbacks.error(std::move(error));
    }
    RemoveFromTransport();
  }

  void FinishWithoutNative(HttpError error) noexcept {
    native_pending_ = false;
    FinishTerminal(std::move(error));
  }

  void RemoveFromTransport() noexcept {
    if (removed_) {
      return;
    }
    removed_ = true;
    if (const std::shared_ptr<LinuxHttpWorker> worker = worker_.lock()) {
      worker->Remove(this);
    }
  }

  void CleanupNative() noexcept {
    if (timeout_source_ != nullptr) {
      g_source_destroy(timeout_source_);
      g_source_unref(timeout_source_);
      timeout_source_ = nullptr;
    }
    g_clear_object(&input_stream_);
    g_clear_object(&message_);
    if (owned_session_ != nullptr) {
      soup_session_abort(owned_session_);
      g_clear_object(&owned_session_);
    }
    active_session_ = nullptr;
  }

  std::weak_ptr<LinuxHttpWorker> worker_;
  HttpRequest request_;
  mutable std::mutex mutex_;
  HttpTransportCallbacks callbacks_;
  GCancellable* cancellable_ = nullptr;
  SoupSession* active_session_ = nullptr;
  SoupSession* owned_session_ = nullptr;
  SoupMessage* message_ = nullptr;
  GInputStream* input_stream_ = nullptr;
  GSource* timeout_source_ = nullptr;
  std::string current_url_;
  std::string current_method_;
  std::vector<HttpHeader> current_headers_;
  int redirect_count_ = 0;
  std::uint64_t uploaded_ = 0;
  bool has_body_ = false;
  bool manage_redirects_ = false;
  bool upload_reported_ = false;
  bool native_pending_ = false;
  bool removed_ = false;
  bool finished_ = false;
};

void LinuxHttpWorker::Queue(std::shared_ptr<LinuxHttpRequest> request) {
  requests_.push_back(request);
  if (stopping_ || request->Finished()) {
    request->CancelOnNetworkThread();
    return;
  }
  request->Start(session_);
}

void LinuxHttpWorker::Remove(LinuxHttpRequest* request) noexcept {
  std::erase_if(requests_, [request](const std::shared_ptr<LinuxHttpRequest>& item) { return item.get() == request; });
  MaybeQuit();
}

void LinuxHttpWorker::StopOnNetworkThread() noexcept {
  if (stopping_) {
    return;
  }
  stopping_ = true;
  const std::vector requests = requests_;
  for (const std::shared_ptr<LinuxHttpRequest>& request : requests) {
    request->CancelOnNetworkThread();
  }
  MaybeQuit();
}

class LinuxHttpTransport final : public HttpTransport {
public:
  LinuxHttpTransport() : worker_(LinuxHttpWorker::Create()) {}

  ~LinuxHttpTransport() override {
    worker_->Stop();
  }

  std::shared_ptr<HttpTransportOperation> Start(HttpRequest request, HttpTransportCallbacks callbacks) override {
    auto operation = std::make_shared<LinuxHttpRequest>(worker_, std::move(request), std::move(callbacks));
    LinuxHttpWorker* worker = worker_.get();
    worker->Post([worker, operation] { worker->Queue(operation); });
    return operation;
  }

private:
  std::shared_ptr<LinuxHttpWorker> worker_;
};

} // namespace

std::shared_ptr<HttpTransport> CreateLinuxHttpTransport() {
  return std::make_shared<LinuxHttpTransport>();
}

} // namespace huxerui::detail
