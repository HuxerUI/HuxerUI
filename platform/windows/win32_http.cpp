#include "win32_http_internal.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "io/http_internal.h"
#include "win32_internal.h"

namespace huxerui::detail {
namespace {

constexpr std::size_t kReadBufferSize = 64U * 1024U;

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

std::string WinHttpErrorMessage(DWORD error) {
  return "HuxerUI Windows HTTP request failed with WinHTTP error " + std::to_string(error);
}

HttpErrorCode WinHttpErrorCode(DWORD error) noexcept {
  return error == ERROR_WINHTTP_TIMEOUT ? HttpErrorCode::Timeout : HttpErrorCode::Transport;
}

class Win32HttpSession final {
public:
  Win32HttpSession()
#if defined(HUXERUI_WINDOWS_7_COMPAT)
      : Win32HttpSession(WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr) {}
#else
      : Win32HttpSession(WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr) {}
#endif

  explicit Win32HttpSession(DWORD access_type, const wchar_t* proxy_name = nullptr) {
    handle_ = WinHttpOpen(L"HuxerUI/1.0", access_type, proxy_name, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC);
    if (handle_ == nullptr) {
      error_ = GetLastError();
    }
  }

  ~Win32HttpSession() {
    if (handle_ != nullptr) {
      WinHttpCloseHandle(handle_);
    }
  }

  Win32HttpSession(const Win32HttpSession&) = delete;
  Win32HttpSession& operator=(const Win32HttpSession&) = delete;

  HINTERNET Handle() const noexcept {
    return handle_;
  }

  DWORD Error() const noexcept {
    return error_;
  }

private:
  HINTERNET handle_ = nullptr;
  DWORD error_ = ERROR_SUCCESS;
};

class Win32HttpRequest;

class Win32HttpDeadline final {
public:
  static std::shared_ptr<Win32HttpDeadline>
  Start(const std::shared_ptr<Win32HttpRequest>& request, std::chrono::milliseconds timeout) {
    auto deadline = std::shared_ptr<Win32HttpDeadline>(new Win32HttpDeadline(request));
    auto owner = std::make_unique<std::shared_ptr<Win32HttpDeadline>>(deadline);
    PTP_TIMER timer = CreateThreadpoolTimer(Callback, owner.get(), nullptr);
    if (timer == nullptr) {
      throw std::runtime_error("HuxerUI Windows HTTP could not create its deadline timer");
    }
    {
      std::scoped_lock lock(deadline->mutex_);
      deadline->timer_ = timer;
      deadline->owner_ = owner.release();
    }

    constexpr std::int64_t ticks_per_millisecond = 10'000;
    const std::int64_t maximum_milliseconds = std::numeric_limits<std::int64_t>::max() / ticks_per_millisecond;
    const std::int64_t bounded_milliseconds = std::min(timeout.count(), maximum_milliseconds);
    LARGE_INTEGER due_time{};
    due_time.QuadPart = -bounded_milliseconds * ticks_per_millisecond;
    FILETIME due{};
    due.dwLowDateTime = due_time.LowPart;
    due.dwHighDateTime = static_cast<DWORD>(due_time.HighPart);
    SetThreadpoolTimer(timer, &due, 0, 0);
    return deadline;
  }

  ~Win32HttpDeadline() {
    Cancel();
  }

  Win32HttpDeadline(const Win32HttpDeadline&) = delete;
  Win32HttpDeadline& operator=(const Win32HttpDeadline&) = delete;

  void Cancel() noexcept {
    PTP_TIMER timer = nullptr;
    std::shared_ptr<Win32HttpDeadline>* owner = nullptr;
    {
      std::scoped_lock lock(mutex_);
      if (timer_ == nullptr) {
        return;
      }
      timer = std::exchange(timer_, nullptr);
      owner = std::exchange(owner_, nullptr);
      SetThreadpoolTimer(timer, nullptr, 0, 0);
    }
    WaitForThreadpoolTimerCallbacks(timer, TRUE);
    CloseThreadpoolTimer(timer);
    delete owner;
  }

private:
  explicit Win32HttpDeadline(const std::shared_ptr<Win32HttpRequest>& request) : request_(request) {}

  static void CALLBACK Callback(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER timer) noexcept {
    auto* owner = static_cast<std::shared_ptr<Win32HttpDeadline>*>(context);
    const std::shared_ptr<Win32HttpDeadline> deadline = *owner;
    deadline->Fire(timer, owner);
  }

  void Fire(PTP_TIMER timer, std::shared_ptr<Win32HttpDeadline>* owner) noexcept;

  std::mutex mutex_;
  std::weak_ptr<Win32HttpRequest> request_;
  PTP_TIMER timer_ = nullptr;
  std::shared_ptr<Win32HttpDeadline>* owner_ = nullptr;
};

class Win32HttpRequest final : public HttpTransportOperation, public std::enable_shared_from_this<Win32HttpRequest> {
public:
  Win32HttpRequest(std::shared_ptr<Win32HttpSession> session, HttpRequest request, HttpTransportCallbacks callbacks)
      : session_(std::move(session)), request_(std::move(request)), callbacks_(std::move(callbacks)) {}
  ~Win32HttpRequest() {
    if (request_handle_ != nullptr) {
      WinHttpCloseHandle(request_handle_);
    }
    if (connection_handle_ != nullptr) {
      WinHttpCloseHandle(connection_handle_);
    }
  }

  Win32HttpRequest(const Win32HttpRequest&) = delete;
  Win32HttpRequest& operator=(const Win32HttpRequest&) = delete;

  void Start() noexcept {
    try {
      if (request_.proxy.mode == HttpProxyMode::Direct) {
        session_ = std::make_shared<Win32HttpSession>(DWORD{WINHTTP_ACCESS_TYPE_NO_PROXY});
      } else if (request_.proxy.mode == HttpProxyMode::Custom) {
        const std::optional<ParsedHttpProxy> parsed = ParseHttpProxyUrl(request_.proxy.url);
        if (!parsed.has_value()) {
          FinishUnattached(HttpError{
              HttpErrorCode::Transport,
              "HuxerUI Windows HTTP proxy URL is invalid",
          });
          return;
        }
        const std::optional<std::wstring> proxy_wide = StrictUtf8ToWide(parsed->Authority());
        if (!proxy_wide.has_value()) {
          FinishUnattached(HttpError{
              HttpErrorCode::Transport,
              "HuxerUI Windows HTTP proxy URL is not valid UTF-8",
          });
          return;
        }
        session_ = std::make_shared<Win32HttpSession>(DWORD{WINHTTP_ACCESS_TYPE_NAMED_PROXY}, proxy_wide->c_str());
      }

      if (session_->Handle() == nullptr) {
        FinishUnattached(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI Windows HTTP could not create a WinHTTP session: error " + std::to_string(session_->Error()),
        });
        return;
      }
      const auto body = HttpBodyAccess::BufferedBytes(request_.body);
      if (body.size() > static_cast<std::size_t>(std::numeric_limits<DWORD>::max())) {
        FinishUnattached(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI Windows HTTP request body exceeds the WinHTTP size range",
        });
        return;
      }

      current_url_ = request_.url;
      current_method_ = ResolveHttpMethod(request_);
      const auto* stream = HttpBodyAccess::Stream(request_.body);
      has_body_ = !body.empty() || stream;
      if (stream) {
        upload_buffer_.resize(kReadBufferSize + 20);
      }
      const std::optional<std::wstring> method_wide = StrictUtf8ToWide(current_method_);
      if (!method_wide.has_value()) {
        FinishUnattached(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI Windows HTTP method is not valid UTF-8",
        });
        return;
      }

      const std::optional<std::wstring> url = StrictUtf8ToWide(request_.url);
      if (!url.has_value()) {
        FinishUnattached(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI Windows HTTP URL is not valid UTF-8",
        });
        return;
      }
      URL_COMPONENTS components{};
      components.dwStructSize = sizeof(components);
      components.dwSchemeLength = static_cast<DWORD>(-1);
      components.dwHostNameLength = static_cast<DWORD>(-1);
      components.dwUrlPathLength = static_cast<DWORD>(-1);
      components.dwExtraInfoLength = static_cast<DWORD>(-1);
      if (WinHttpCrackUrl(url->data(), static_cast<DWORD>(url->size()), 0, &components) == FALSE ||
          (components.nScheme != INTERNET_SCHEME_HTTP && components.nScheme != INTERNET_SCHEME_HTTPS) ||
          components.lpszHostName == nullptr || components.dwHostNameLength == 0) {
        FinishUnattached(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI Windows HTTP URL could not be parsed",
        });
        return;
      }

      const std::wstring host(components.lpszHostName, components.dwHostNameLength);
      std::wstring object_name;
      if (components.lpszUrlPath != nullptr && components.dwUrlPathLength != 0) {
        object_name.append(components.lpszUrlPath, components.dwUrlPathLength);
      }
      if (components.lpszExtraInfo != nullptr && components.dwExtraInfoLength != 0) {
        object_name.append(components.lpszExtraInfo, components.dwExtraInfoLength);
      }
      if (const std::size_t fragment = object_name.find(L'#'); fragment != std::wstring::npos) {
        object_name.resize(fragment);
      }
      if (object_name.empty()) {
        object_name = L"/";
      }

      connection_handle_ = WinHttpConnect(session_->Handle(), host.c_str(), components.nPort, 0);
      if (connection_handle_ == nullptr) {
        FinishUnattached(WinHttpError(GetLastError()));
        return;
      }
      const DWORD flags = components.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
      request_handle_ = WinHttpOpenRequest(
          connection_handle_,
          method_wide->c_str(),
          object_name.c_str(),
          nullptr,
          WINHTTP_NO_REFERER,
          WINHTTP_DEFAULT_ACCEPT_TYPES,
          flags
      );
      if (request_handle_ == nullptr) {
        FinishUnattached(WinHttpError(GetLastError()));
        return;
      }
      if (!AttachCallback()) {
        return;
      }
      if (const DWORD option_error = ConfigureRequest(); option_error != ERROR_SUCCESS) {
        Finish(WinHttpError(option_error));
        return;
      }
      if (request_.timeout.has_value()) {
        // WinHTTP timeouts apply to individual phases. This deadline also covers callbacks and body buffering.
        std::shared_ptr<Win32HttpDeadline> deadline = Win32HttpDeadline::Start(shared_from_this(), *request_.timeout);
        bool cancel_deadline = false;
        {
          std::scoped_lock lock(mutex_);
          if (finished_) {
            cancel_deadline = true;
          } else {
            deadline_ = deadline;
          }
        }
        if (cancel_deadline) {
          deadline->Cancel();
        }
      }

      const DWORD send_error = WithRequestHandle([this, body, stream](HINTERNET request_handle) {
        const DWORD body_size = static_cast<DWORD>(body.size());
        DWORD total_size = body_size;
        if (stream) {
          const auto upload_length = stream->content_length;
          total_size = upload_length && *upload_length <= std::numeric_limits<DWORD>::max()
                           ? static_cast<DWORD>(*upload_length)
                           : WINHTTP_IGNORE_REQUEST_TOTAL_LENGTH;
        }
        // WinHTTP may resend after authentication or redirects, so request_ owns the body through HANDLE_CLOSING.
        const BOOL started = WinHttpSendRequest(
            request_handle,
            WINHTTP_NO_ADDITIONAL_HEADERS,
            0,
            body.empty() ? WINHTTP_NO_REQUEST_DATA : body.data(),
            body_size,
            total_size,
            reinterpret_cast<DWORD_PTR>(request_owner_)
        );
        return started != FALSE ? ERROR_SUCCESS : GetLastError();
      });
      if (send_error != ERROR_SUCCESS) {
        Finish(WinHttpError(send_error));
      }
    } catch (const std::exception& exception) {
      Finish(HttpError{HttpErrorCode::Transport, exception.what()});
    } catch (...) {
      Finish(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI Windows HTTP request could not be started",
      });
    }
  }

  void RequestRead() override {
    using ReadDataEx = DWORD (WINAPI*)(HINTERNET, LPVOID, DWORD, LPDWORD, ULONGLONG, DWORD, PVOID);
    static const auto read_data_ex = [] {
      const auto module = GetModuleHandleW(L"winhttp.dll");
      return module ? reinterpret_cast<ReadDataEx>(GetProcAddress(module, "WinHttpReadDataEx")) : nullptr;
    }();
    const DWORD error = WithRequestHandle([this](HINTERNET request_handle) -> DWORD {
      if (read_data_ex) {
        // A direct read without FILL_BUFFER completes as soon as bytes arrive, including short SSE events.
        const DWORD result =
            read_data_ex(request_handle, read_buffer_.data(), static_cast<DWORD>(read_buffer_.size()), nullptr, 0, 0,
                         nullptr);
        return result == ERROR_IO_PENDING ? ERROR_SUCCESS : result;
      }
      return WinHttpQueryDataAvailable(request_handle, nullptr) != FALSE ? ERROR_SUCCESS : GetLastError();
    });
    if (error != ERROR_SUCCESS) {
      Finish(WinHttpError(error));
    }
  }

  void Cancel() noexcept override {
    Finish(std::nullopt, false);
  }

  void Timeout() noexcept {
    Finish(HttpError{HttpErrorCode::Timeout, "HuxerUI HTTP request timed out"});
  }

private:
  static void CALLBACK StatusCallback(
      HINTERNET, DWORD_PTR context, DWORD status, void* status_information, DWORD status_information_length
  ) noexcept {
    if (context == 0) {
      return;
    }
    auto* owner = reinterpret_cast<std::shared_ptr<Win32HttpRequest>*>(context);
    const std::shared_ptr<Win32HttpRequest> request = *owner;
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
      request->HandleClosed(owner);
      delete owner;
      return;
    }
    try {
      request->HandleStatus(status, status_information, status_information_length);
    } catch (const std::exception& exception) {
      request->Finish(HttpError{HttpErrorCode::Transport, exception.what()});
    } catch (...) {
      request->Finish(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI Windows HTTP response could not be processed",
      });
    }
  }

  bool AttachCallback() noexcept {
    auto owner = std::make_unique<std::shared_ptr<Win32HttpRequest>>(shared_from_this());
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(owner.get());
    if (WinHttpSetOption(request_handle_, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) == FALSE) {
      FinishUnattached(WinHttpError(GetLastError()));
      return false;
    }
    constexpr DWORD callbacks = WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE | WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE |
                                WINHTTP_CALLBACK_FLAG_DATA_AVAILABLE | WINHTTP_CALLBACK_FLAG_READ_COMPLETE |
                                WINHTTP_CALLBACK_FLAG_REQUEST_ERROR | WINHTTP_CALLBACK_FLAG_REDIRECT |
                                WINHTTP_CALLBACK_FLAG_WRITE_COMPLETE | WINHTTP_CALLBACK_FLAG_HANDLES;
    if (WinHttpSetStatusCallback(request_handle_, StatusCallback, callbacks, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
      FinishUnattached(WinHttpError(GetLastError()));
      return false;
    }
    // WinHTTP may report cancellation after WinHttpCloseHandle returns. HANDLE_CLOSING releases this owner.
    request_owner_ = owner.release();
    return true;
  }

  DWORD ConfigureRequest() {
    return WithRequestHandle([this](HINTERNET request_handle) {
      if (request_.timeout.has_value()) {
        const auto maximum_timeout = static_cast<std::int64_t>(std::numeric_limits<int>::max());
        const int timeout = static_cast<int>(std::min(request_.timeout->count(), maximum_timeout));
        if (WinHttpSetTimeouts(request_handle, timeout, timeout, timeout, timeout) == FALSE) {
          return GetLastError();
        }
      }

      DWORD disabled_features = WINHTTP_DISABLE_COOKIES;
      if (WinHttpSetOption(
              request_handle,
              WINHTTP_OPTION_DISABLE_FEATURE,
              &disabled_features,
              sizeof(disabled_features)
          ) == FALSE) {
        return GetLastError();
      }

      if (request_.redirect_policy == HttpRedirectPolicy::Manual) {
        DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        if (WinHttpSetOption(
                request_handle,
                WINHTTP_OPTION_REDIRECT_POLICY,
                &redirect_policy,
                sizeof(redirect_policy)
            ) == FALSE) {
          return GetLastError();
        }
      }

      bool accepts_encoded_response = false;
      for (const HttpHeader& header : request_.headers) {
        if (EqualsAsciiCaseInsensitive(header.name, "Accept-Encoding")) {
          accepts_encoded_response = true;
        }
        const std::optional<std::wstring> name = StrictUtf8ToWide(header.name);
        const std::optional<std::wstring> value = StrictUtf8ToWide(header.value);
        if (!name.has_value() || !value.has_value()) {
          return static_cast<DWORD>(ERROR_NO_UNICODE_TRANSLATION);
        }
        std::wstring line = *name + L": " + *value;
        if (line.size() > static_cast<std::size_t>(std::numeric_limits<DWORD>::max())) {
          return static_cast<DWORD>(ERROR_ARITHMETIC_OVERFLOW);
        }
        if (WinHttpAddRequestHeaders(
                request_handle,
                line.c_str(),
                static_cast<DWORD>(line.size()),
                WINHTTP_ADDREQ_FLAG_ADD
            ) == FALSE) {
          return GetLastError();
        }
      }

      if (const auto* stream = HttpBodyAccess::Stream(request_.body)) {
        const auto length = stream->content_length;
        std::wstring framing;
        if (!length) {
          framing = L"Transfer-Encoding: chunked";
        } else if (*length > std::numeric_limits<DWORD>::max()) {
          framing = L"Content-Length: " + std::to_wstring(*length);
        }
        if (!framing.empty() && !WinHttpAddRequestHeaders(request_handle, framing.c_str(), static_cast<DWORD>(-1),
                                                         WINHTTP_ADDREQ_FLAG_ADD)) {
          return GetLastError();
        }
      }
      if (!accepts_encoded_response) {
        DWORD decompression = WINHTTP_DECOMPRESSION_FLAG_GZIP | WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
        if (WinHttpSetOption(request_handle, WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof(decompression)) ==
            FALSE) {
          const DWORD error = GetLastError();
#if defined(HUXERUI_WINDOWS_7_COMPAT)
          if (error != ERROR_WINHTTP_INVALID_OPTION && error != ERROR_INVALID_PARAMETER) {
            return error;
          }
#else
          if (error != ERROR_WINHTTP_INVALID_OPTION) {
            return error;
          }
#endif
        } else {
          automatic_decompression_ = true;
        }
      }
      return static_cast<DWORD>(ERROR_SUCCESS);
    });
  }

  template <class Operation> DWORD WithRequestHandle(Operation&& operation) {
    HINTERNET request_handle = nullptr;
    {
      std::scoped_lock lock(mutex_);
      if (finished_ || request_handle_ == nullptr) {
        return ERROR_WINHTTP_OPERATION_CANCELLED;
      }
      // A concurrent cancellation defers WinHttpCloseHandle until this native call has returned.
      ++native_calls_;
      request_handle = request_handle_;
    }

    DWORD result = ERROR_SUCCESS;
    try {
      result = std::forward<Operation>(operation)(request_handle);
    } catch (...) {
      EndNativeCall();
      throw;
    }
    EndNativeCall();
    return result;
  }

  void EndNativeCall() noexcept {
    HINTERNET request_handle = nullptr;
    {
      std::scoped_lock lock(mutex_);
      --native_calls_;
      if (native_calls_ == 0 && close_requested_) {
        request_handle = std::exchange(request_handle_, nullptr);
      }
    }
    if (request_handle != nullptr) {
      WinHttpCloseHandle(request_handle);
    }
  }

  void HandleStatus(DWORD status, void* status_information, DWORD status_information_length) {
    switch (status) {
    case WINHTTP_CALLBACK_STATUS_REDIRECT:
      HandleRedirect(status_information, status_information_length);
      break;
    case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
      if (HttpBodyAccess::Stream(request_.body)) {
        RequestUploadChunk();
      } else {
        PublishUploadProgress(HttpBodyAccess::BufferedBytes(request_.body).size());
        ReceiveResponse();
      }
      break;
    case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
      if (status_information == nullptr || status_information_length != sizeof(DWORD)) {
        Finish(WinHttpError(ERROR_INVALID_DATA));
      } else {
        UploadWritten(*static_cast<const DWORD*>(status_information));
      }
      break;
    case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
      ReceiveHeaders();
      break;
    case WINHTTP_CALLBACK_STATUS_DATA_AVAILABLE: {
      if (status_information == nullptr || status_information_length != sizeof(DWORD)) {
        Finish(WinHttpError(ERROR_INVALID_DATA));
        return;
      }
      const DWORD available = *static_cast<const DWORD*>(status_information);
      // Use a positive read to confirm EOF through READ_COMPLETE even when no bytes are available.
      ReadBody(std::clamp(available, DWORD{1}, static_cast<DWORD>(read_buffer_.size())));
      break;
    }
    case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
      ReceiveBody(status_information, status_information_length);
      break;
    case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
      if (status_information == nullptr || status_information_length != sizeof(WINHTTP_ASYNC_RESULT)) {
        Finish(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI Windows HTTP request returned an invalid asynchronous error",
        });
        return;
      }
      Finish(WinHttpError(static_cast<const WINHTTP_ASYNC_RESULT*>(status_information)->dwError));
      break;
    default:
      break;
    }
  }

  void HandleRedirect(void* status_information, DWORD status_information_length) {
    if (status_information == nullptr || status_information_length == 0) {
      AbortRedirect({
          HttpErrorCode::Transport,
          "HuxerUI Windows HTTP redirect target is invalid",
      });
      return;
    }
    const auto* wide_url = static_cast<const wchar_t*>(status_information);
    std::size_t length = 0;
    const std::size_t max_chars = static_cast<std::size_t>(status_information_length);
    while (length < max_chars && wide_url[length] != L'\0') {
      ++length;
    }
    const std::string target_url = WideToUtf8(std::wstring_view(wide_url, length));
    if (target_url.empty()) {
      AbortRedirect({
          HttpErrorCode::Transport,
          "HuxerUI Windows HTTP redirect target could not be decoded",
      });
      return;
    }

    std::string previous_url;
    std::string previous_method;
    bool had_body = false;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      previous_url = current_url_;
      previous_method = current_method_;
      had_body = has_body_;
    }

    const bool cross_origin = !SameHttpOrigin(previous_url, target_url);
    if (cross_origin && request_.redirect_policy == HttpRedirectPolicy::FollowSameOriginOnly) {
      AbortRedirect({
          HttpErrorCode::Transport,
          "HuxerUI HTTP blocked cross-origin redirect",
      });
      return;
    }

    DWORD status_code = 0;
    DWORD status_size = sizeof(status_code);
    const DWORD query_error = WithRequestHandle([&](HINTERNET request_handle) {
      if (WinHttpQueryHeaders(
              request_handle,
              WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
              WINHTTP_HEADER_NAME_BY_INDEX,
              &status_code,
              &status_size,
              WINHTTP_NO_HEADER_INDEX
          ) == FALSE) {
        return GetLastError();
      }
      return static_cast<DWORD>(ERROR_SUCCESS);
    });
    const int redirect_status = query_error == ERROR_SUCCESS ? static_cast<int>(status_code) : 307;
    const bool preserves_body = RedirectPreservesBody(redirect_status, previous_method);
    const std::string next_method = RedirectMethod(redirect_status, previous_method);
    if (HttpBodyAccess::Stream(request_.body) && preserves_body && had_body) {
      AbortRedirect({
          HttpErrorCode::Transport,
          "HuxerUI HTTP redirect requires replaying the upload",
      });
      return;
    }

    if (cross_origin) {
      const std::size_t max_removals = request_.headers.size() + 1U;
      const DWORD strip_error = WithRequestHandle([max_removals](HINTERNET request_handle) {
        constexpr std::array<const wchar_t*, 3> sensitive_headers = {
            L"Authorization:",
            L"Proxy-Authorization:",
            L"Cookie:",
        };
        for (const wchar_t* header : sensitive_headers) {
          for (std::size_t attempt = 0; attempt < max_removals; ++attempt) {
            if (WinHttpAddRequestHeaders(
                    request_handle,
                    header,
                    static_cast<DWORD>(-1L),
                    WINHTTP_ADDREQ_FLAG_REPLACE
                ) == FALSE) {
              const DWORD error = GetLastError();
              if (error == ERROR_WINHTTP_HEADER_NOT_FOUND) {
                break;
              }
              return error;
            }
          }
        }
        return static_cast<DWORD>(ERROR_SUCCESS);
      });
      if (strip_error != ERROR_SUCCESS) {
        AbortRedirect(WinHttpError(strip_error));
        return;
      }
    }

    {
      std::scoped_lock lock(mutex_);
      current_url_ = target_url;
      current_method_ = next_method;
      has_body_ = preserves_body && had_body;
    }
  }

  void AbortRedirect(HttpError error) noexcept {
    // WinHTTP checks whether the request handle was closed before sending the redirected request.
    Finish(std::move(error), false, true);
  }

  void RequestUploadChunk() {
    HttpUploadRead read;
    {
      std::scoped_lock lock(mutex_);
      read = callbacks_.read_upload;
    }
    if (read) {
      read(kReadBufferSize, [weak = weak_from_this()](IoResult<Bytes> chunk) {
        if (const auto self = weak.lock()) {
          self->WriteUploadChunk(std::move(chunk));
        }
      });
    }
  }

  void WriteUploadChunk(IoResult<Bytes> chunk) {
    if (!chunk.Succeeded()) {
      auto error = std::move(chunk).Error();
      Finish(HttpError{error.code == IoErrorCode::Timeout ? HttpErrorCode::Timeout : HttpErrorCode::Transport,
                       std::move(error.message)});
      return;
    }
    const Bytes bytes = std::move(chunk).Value();
    const bool chunked = !HttpBodyAccess::Stream(request_.body)->content_length;
    if (bytes.empty() && !chunked) {
      ReceiveResponse();
      return;
    }
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      upload_payload_size_ = bytes.size();
      // WinHTTP expects the caller to frame chunked request data, including the final empty chunk.
      auto* buffer = reinterpret_cast<char*>(upload_buffer_.data());
      auto* prefix_end = buffer;
      if (chunked) {
        prefix_end = std::to_chars(buffer, buffer + 16, bytes.size(), 16).ptr;
        *prefix_end++ = '\r';
        *prefix_end++ = '\n';
      }
      if (!bytes.empty()) {
        std::memcpy(prefix_end, bytes.data(), bytes.size());
      }
      auto* end = prefix_end + bytes.size();
      if (chunked) {
        *end++ = '\r';
        *end++ = '\n';
      }
      upload_wire_size_ = static_cast<DWORD>(end - buffer);
    }
    const DWORD error = WithRequestHandle([this](HINTERNET request) {
      return WinHttpWriteData(request, upload_buffer_.data(), upload_wire_size_, nullptr) ? ERROR_SUCCESS
                                                                                         : GetLastError();
    });
    if (error != ERROR_SUCCESS) {
      Finish(WinHttpError(error));
    }
  }

  void UploadWritten(DWORD size) {
    std::size_t payload;
    bool complete_write;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      payload = upload_payload_size_;
      complete_write = size == upload_wire_size_;
    }
    if (!complete_write) {
      Finish(WinHttpError(ERROR_INVALID_DATA));
    } else if (payload == 0) {
      ReceiveResponse();
    } else {
      uploaded_ += payload;
      PublishUploadProgress(uploaded_);
      RequestUploadChunk();
    }
  }

  void PublishUploadProgress(std::uint64_t transferred) {
    std::function<void(std::uint64_t)> callback;
    {
      std::scoped_lock lock(mutex_);
      if (finished_ || transferred == 0) {
        return;
      }
      callback = callbacks_.upload_progress;
    }
    if (callback) {
      callback(transferred);
    }
  }

  std::optional<std::uint64_t> ResponseBodySize(const HttpTransportResponse& response) const noexcept {
    bool is_head = false;
    {
      std::scoped_lock lock(mutex_);
      is_head = current_method_ == "HEAD";
    }
    if (is_head || (response.status_code >= 100 && response.status_code < 200) ||
        response.status_code == 204 || response.status_code == 304) {
      return 0;
    }

    std::optional<std::uint64_t> content_length;
    bool encoded = false;
    bool transfer_encoded = false;
    for (const HttpHeader& header : response.headers) {
      if (EqualsAsciiCaseInsensitive(header.name, "Content-Encoding") && !header.value.empty()) {
        encoded = true;
      } else if (EqualsAsciiCaseInsensitive(header.name, "Transfer-Encoding") && !header.value.empty()) {
        transfer_encoded = true;
      } else if (EqualsAsciiCaseInsensitive(header.name, "Content-Length")) {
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
    }
    if (transfer_encoded || (automatic_decompression_ && encoded)) {
      return std::nullopt;
    }
    return content_length;
  }

  void ReceiveResponse() {
    const DWORD error = WithRequestHandle([](HINTERNET request_handle) {
      return WinHttpReceiveResponse(request_handle, nullptr) != FALSE ? ERROR_SUCCESS : GetLastError();
    });
    if (error != ERROR_SUCCESS) {
      Finish(WinHttpError(error));
    }
  }

  void ReceiveHeaders() {
    HttpTransportResponse response;
    const DWORD error = WithRequestHandle([&response](HINTERNET request_handle) {
      DWORD status_code = 0;
      DWORD status_size = sizeof(status_code);
      if (WinHttpQueryHeaders(
              request_handle,
              WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
              WINHTTP_HEADER_NAME_BY_INDEX,
              &status_code,
              &status_size,
              WINHTTP_NO_HEADER_INDEX
          ) == FALSE) {
        return GetLastError();
      }
      response.status_code = static_cast<int>(status_code);

      DWORD url_bytes = 0;
      if (WinHttpQueryOption(request_handle, WINHTTP_OPTION_URL, nullptr, &url_bytes) != FALSE) {
        return static_cast<DWORD>(ERROR_INVALID_DATA);
      }
      const DWORD url_size_error = GetLastError();
      if (url_size_error != ERROR_INSUFFICIENT_BUFFER || url_bytes < sizeof(wchar_t)) {
        return url_size_error;
      }
      std::vector<wchar_t> url(url_bytes / sizeof(wchar_t));
      if (WinHttpQueryOption(request_handle, WINHTTP_OPTION_URL, url.data(), &url_bytes) == FALSE) {
        return GetLastError();
      }
      const std::size_t url_length = std::char_traits<wchar_t>::length(url.data());
      response.url = WideToUtf8(std::wstring_view(url.data(), url_length));
      if (url_length != 0 && response.url.empty()) {
        return static_cast<DWORD>(ERROR_NO_UNICODE_TRANSLATION);
      }

      DWORD header_bytes = 0;
      if (WinHttpQueryHeaders(
              request_handle,
              WINHTTP_QUERY_RAW_HEADERS,
              WINHTTP_HEADER_NAME_BY_INDEX,
              nullptr,
              &header_bytes,
              WINHTTP_NO_HEADER_INDEX
          ) != FALSE) {
        return static_cast<DWORD>(ERROR_INVALID_DATA);
      }
      const DWORD header_size_error = GetLastError();
      if (header_size_error != ERROR_INSUFFICIENT_BUFFER || header_bytes < sizeof(wchar_t) * 2U) {
        return header_size_error;
      }
      std::vector<wchar_t> headers(header_bytes / sizeof(wchar_t));
      if (WinHttpQueryHeaders(
              request_handle,
              WINHTTP_QUERY_RAW_HEADERS,
              WINHTTP_HEADER_NAME_BY_INDEX,
              headers.data(),
              &header_bytes,
              WINHTTP_NO_HEADER_INDEX
          ) == FALSE) {
        return GetLastError();
      }

      const std::size_t header_characters = header_bytes / sizeof(wchar_t);
      std::size_t offset = 0;
      bool status_line = true;
      while (offset < header_characters && headers[offset] != L'\0') {
        const std::wstring_view line(headers.data() + offset);
        offset += line.size() + 1U;
        if (status_line) {
          status_line = false;
          continue;
        }
        const std::size_t separator = line.find(L':');
        if (separator == std::wstring_view::npos || separator == 0) {
          continue;
        }
        std::wstring_view value = line.substr(separator + 1U);
        while (!value.empty() && (value.front() == L' ' || value.front() == L'\t')) {
          value.remove_prefix(1U);
        }
        HttpHeader header{
            WideToUtf8(line.substr(0, separator)),
            WideToUtf8(value),
        };
        if (header.name.empty() || (!value.empty() && header.value.empty())) {
          return static_cast<DWORD>(ERROR_NO_UNICODE_TRANSLATION);
        }
        response.headers.push_back(std::move(header));
      }
      return static_cast<DWORD>(ERROR_SUCCESS);
    });
    if (error != ERROR_SUCCESS) {
      Finish(WinHttpError(error));
      return;
    }
    response.body_size = ResponseBodySize(response);
    std::function<void(HttpTransportResponse)> callback;
    {
      std::scoped_lock lock(mutex_);
      if (finished_ || response_published_) {
        return;
      }
      response_published_ = true;
      callback = callbacks_.response;
    }
    if (callback) {
      callback(std::move(response));
    }
  }

  void ReadBody(DWORD byte_count) {
    const DWORD error = WithRequestHandle([this, byte_count](HINTERNET request_handle) {
      return WinHttpReadData(request_handle, read_buffer_.data(), byte_count, nullptr) != FALSE
                 ? ERROR_SUCCESS
                 : GetLastError();
    });
    if (error != ERROR_SUCCESS) {
      Finish(WinHttpError(error));
    }
  }

  void ReceiveBody(void* bytes, DWORD byte_count) {
    if (byte_count == 0) {
      Finish(std::nullopt, true);
      return;
    }
    if (bytes == nullptr) {
      Finish(HttpError{
          HttpErrorCode::Transport,
          "HuxerUI Windows HTTP response body is invalid",
      });
      return;
    }
    std::function<void(Bytes)> callback;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      callback = callbacks_.body;
    }
    if (callback) {
      const auto* body = static_cast<const std::byte*>(bytes);
      callback(Bytes(body, body + byte_count));
    }
  }

  HttpError WinHttpError(DWORD error) const {
    return HttpError{WinHttpErrorCode(error), WinHttpErrorMessage(error)};
  }

  void Finish(std::optional<HttpError> error, bool complete = false, bool abort_redirect = false) noexcept {
    HttpTransportCallbacks callbacks;
    std::shared_ptr<Win32HttpDeadline> deadline;
    HINTERNET request_handle = nullptr;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      finished_ = true;
      callbacks = std::move(callbacks_);
      deadline = std::move(deadline_);
      close_requested_ = true;
      if (abort_redirect || native_calls_ == 0) {
        request_handle = std::exchange(request_handle_, nullptr);
      }
    }
    if (deadline) {
      deadline->Cancel();
    }
    if (request_handle != nullptr) {
      WinHttpCloseHandle(request_handle);
    }
    if (error.has_value() && callbacks.error) {
      callbacks.error(std::move(*error));
    } else if (complete && callbacks.complete) {
      callbacks.complete();
    }
  }

  void FinishUnattached(HttpError error) noexcept {
    HINTERNET request_handle = std::exchange(request_handle_, nullptr);
    HINTERNET connection_handle = std::exchange(connection_handle_, nullptr);
    if (request_handle != nullptr) {
      WinHttpCloseHandle(request_handle);
    }
    if (connection_handle != nullptr) {
      WinHttpCloseHandle(connection_handle);
    }
    HttpTransportCallbacks callbacks = std::move(callbacks_);
    finished_ = true;
    if (callbacks.error) {
      callbacks.error(std::move(error));
    }
  }

  void HandleClosed(std::shared_ptr<Win32HttpRequest>* owner) noexcept {
    HINTERNET connection_handle = nullptr;
    {
      std::scoped_lock lock(mutex_);
      if (request_owner_ == owner) {
        request_owner_ = nullptr;
      }
      request_handle_ = nullptr;
      connection_handle = std::exchange(connection_handle_, nullptr);
    }
    if (connection_handle != nullptr) {
      WinHttpCloseHandle(connection_handle);
    }
  }

  std::shared_ptr<Win32HttpSession> session_;
  HttpRequest request_;
  HttpTransportCallbacks callbacks_;
  mutable std::mutex mutex_;
  std::string current_url_;
  std::string current_method_;
  bool has_body_ = false;
  HINTERNET connection_handle_ = nullptr;
  HINTERNET request_handle_ = nullptr;
  std::shared_ptr<Win32HttpRequest>* request_owner_ = nullptr;
  std::shared_ptr<Win32HttpDeadline> deadline_;
  std::array<std::byte, kReadBufferSize> read_buffer_{};
  Bytes upload_buffer_;
  std::uint64_t uploaded_ = 0;
  std::size_t upload_payload_size_ = 0;
  DWORD upload_wire_size_ = 0;
  std::size_t native_calls_ = 0;
  bool automatic_decompression_ = false;
  bool close_requested_ = false;
  bool response_published_ = false;
  bool finished_ = false;
};

void Win32HttpDeadline::Fire(PTP_TIMER timer, std::shared_ptr<Win32HttpDeadline>* owner) noexcept {
  {
    std::scoped_lock lock(mutex_);
    if (timer_ != timer || owner_ != owner) {
      return;
    }
    timer_ = nullptr;
    owner_ = nullptr;
  }
  CloseThreadpoolTimer(timer);
  delete owner;
  if (const std::shared_ptr<Win32HttpRequest> request = request_.lock()) {
    request->Timeout();
  }
}

class Win32HttpTransport final : public HttpTransport {
public:
  Win32HttpTransport() : session_(std::make_shared<Win32HttpSession>()) {}

  std::shared_ptr<HttpTransportOperation> Start(HttpRequest request, HttpTransportCallbacks callbacks) override {
    auto operation = std::make_shared<Win32HttpRequest>(session_, std::move(request), std::move(callbacks));
    operation->Start();
    return operation;
  }

private:
  std::shared_ptr<Win32HttpSession> session_;
};

} // namespace

std::shared_ptr<HttpTransport> CreateWin32HttpTransport() {
  return std::make_shared<Win32HttpTransport>();
}

} // namespace huxerui::detail
