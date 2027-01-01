#include "runtime_test_support.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "io/http_internal.h"
#include "io/stream_internal.h"
#include "macros_internal.h"

#if defined(__OHOS__)
#include "../../platform/ohos/huxerui/src/main/cpp/ohos_http.h"
#endif

namespace huxerui::test {

namespace {

class ManualHttpOperation final : public detail::HttpTransportOperation {
public:
  void RequestRead() override {
    ++read_requests;
  }

  void Cancel() noexcept override {
    canceled = true;
  }

  std::atomic<std::size_t> read_requests = 0;
  std::atomic<bool> canceled = false;
};

class ManualHttpTransport final : public detail::HttpTransport {
public:
  std::shared_ptr<detail::HttpTransportOperation>
  Start(HttpRequest request, detail::HttpTransportCallbacks callbacks) override {
    auto operation = std::make_shared<ManualHttpOperation>();
    std::optional<HttpError> immediate_error;
    std::function<void(HttpError)> error_callback;
    {
      std::scoped_lock lock(mutex_);
      calls_.push_back({std::move(request), std::move(callbacks), operation});
      if (immediate_error_.has_value()) {
        immediate_error = std::exchange(immediate_error_, std::nullopt);
        error_callback = calls_.back().callbacks.error;
      }
    }
    if (immediate_error.has_value()) {
      error_callback(std::move(*immediate_error));
    }
    return operation;
  }

  void FailNextStart(HttpError error) {
    std::scoped_lock lock(mutex_);
    immediate_error_ = std::move(error);
  }

  std::size_t CallCount() const {
    std::scoped_lock lock(mutex_);
    return calls_.size();
  }

  HttpRequest Request(std::size_t index) const {
    std::scoped_lock lock(mutex_);
    return calls_.at(index).request;
  }

  bool Canceled(std::size_t index) const {
    std::scoped_lock lock(mutex_);
    return calls_.at(index).operation->canceled;
  }

  std::size_t ReadRequests(std::size_t index) const {
    std::scoped_lock lock(mutex_);
    return calls_.at(index).operation->read_requests;
  }

  void Upload(std::size_t index, std::uint64_t transferred_bytes) {
    Callbacks(index).upload_progress(transferred_bytes);
  }

  void ReadUpload(std::size_t index, std::size_t maximum, std::function<void(IoResult<Bytes>)> reply) {
    Callbacks(index).read_upload(maximum, std::move(reply));
  }

  void Respond(std::size_t index, detail::HttpTransportResponse response) {
    Callbacks(index).response(std::move(response));
  }

  void Body(std::size_t index, Bytes body) {
    Callbacks(index).body(std::move(body));
  }

  void Complete(std::size_t index) {
    Callbacks(index).complete();
  }

  void Error(std::size_t index, HttpError error) {
    Callbacks(index).error(std::move(error));
  }

private:
  struct Call {
    HttpRequest request;
    detail::HttpTransportCallbacks callbacks;
    std::shared_ptr<ManualHttpOperation> operation;
  };

  detail::HttpTransportCallbacks Callbacks(std::size_t index) const {
    std::scoped_lock lock(mutex_);
    return calls_.at(index).callbacks;
  }

  mutable std::mutex mutex_;
  std::vector<Call> calls_;
  std::optional<HttpError> immediate_error_;
};

class HttpTestPlatform final : public TestPlatform {
public:
  std::shared_ptr<ManualHttpTransport> transport = std::make_shared<ManualHttpTransport>();

protected:
  std::shared_ptr<detail::HttpTransport> CreateHttpTransport() override {
    return transport;
  }
};

class PausedHttpCopyOutput final : public detail::AsyncOutputStreamBackend {
public:
  Task<IoResult<void>> WriteAsync(Bytes) override {
    started = true;
    co_await Delay(std::chrono::hours(1));
    co_return IoResult<void>::Success();
  }

  Task<IoResult<void>> CloseAsync() override { co_return IoResult<void>::Success(); }

  void Abort() noexcept override { aborted = true; }

  bool started = false;
  bool aborted = false;
};

std::shared_ptr<HttpClient> http_client;
TaskScope http_tasks;
std::optional<HttpResponse> http_response;
std::optional<HttpErrorCode> http_error;
std::optional<Bytes> http_read;
std::optional<IoErrorCode> http_read_error;
std::vector<HttpProgress> http_progress;
std::vector<std::thread::id> http_progress_threads;
std::thread::id http_resume_thread;
int http_completions = 0;
bool http_progress_exception = false;

View HttpApp() {
  http_client = UseService<HttpClient>();
  http_tasks = UseTaskScope();
  return Text("HTTP");
}

void ResetHttpState() {
  http_client.reset();
  http_tasks = {};
  http_response.reset();
  http_error.reset();
  http_read.reset();
  http_read_error.reset();
  http_progress.clear();
  http_progress_threads.clear();
  http_resume_thread = {};
  http_completions = 0;
  http_progress_exception = false;
}

Task<void> CaptureHttpResponse(std::shared_ptr<HttpClient> client, HttpRequest request,
                             std::function<void(HttpProgress)> progress = {}) {
  HttpResult<HttpResponse> result = co_await client->SendAsync(std::move(request), std::move(progress));
  if (result.Succeeded()) {
    http_response = std::move(result).Value();
  } else {
    http_error = result.Error().code;
  }
  http_resume_thread = std::this_thread::get_id();
  ++http_completions;
}

Task<void> CaptureHttpBytes(Task<IoResult<Bytes>> read) {
  auto result = co_await std::move(read);
  if (result.Succeeded()) {
    http_read = std::move(result).Value();
  } else {
    http_read_error = result.Error().code;
  }
  ++http_completions;
}

Task<void> CaptureHttpRead(std::size_t maximum_bytes = 16U * 1024U) {
  return CaptureHttpBytes(http_response->Body().ReadAsync(maximum_bytes));
}

Task<void> CaptureHttpProgressException(std::shared_ptr<HttpClient> client) {
  try {
    HUXERUI_DISCARD(co_await client->SendAsync(
        {.url = "https://example.test/progress-error", .method = HttpMethod::Post, .body = BytesFromString("body")},
        [](HttpProgress) { throw std::runtime_error("progress failed"); }));
  } catch (const std::runtime_error& error) {
    http_progress_exception = std::string_view(error.what()) == "progress failed";
  }
}

Task<void> CaptureHttpDownloadProgressException(std::shared_ptr<HttpClient> client) {
  HttpResult<HttpResponse> opened = co_await client->SendAsync(
      {.url = "https://example.test/download-progress-error"},
      [](HttpProgress progress) {
        if (progress.kind == HttpProgressKind::Download) {
          throw std::runtime_error("progress failed");
        }
      });
  if (!opened.Succeeded()) {
    co_return;
  }
  try {
    HUXERUI_DISCARD(co_await opened->Body().ReadAsync(16));
  } catch (const std::runtime_error& error) {
    http_progress_exception = std::string_view(error.what()) == "progress failed";
  }
}

} // namespace

static_assert((std::is_same_v<HttpResult<HttpResponse>, Result<HttpResponse, HttpError>>));
static_assert((std::is_same_v<decltype(std::declval<const HttpClient&>().SendAsync(HttpRequest{})),
                              Task<HttpResult<HttpResponse>>>));
static_assert(!std::is_copy_constructible_v<HttpResult<HttpResponse>>);
static_assert(std::is_nothrow_move_constructible_v<HttpResult<HttpResponse>>);
static_assert(std::is_copy_constructible_v<HttpRequest>);

#if defined(__OHOS__)
TEST_CASE("OHOS HTTP reports a total only when it describes the delivered response bytes") {
  using detail::OhosHttpTransport;
  std::vector<HttpHeader> headers{{"content-length", "4294967296"}};
  REQUIRE(OhosHttpTransport::BodySize(false, 200, headers) == 4294967296ULL);
  REQUIRE(OhosHttpTransport::BodySize(true, 200, headers) == 0);
  REQUIRE(OhosHttpTransport::BodySize(false, 204, headers) == 0);
  REQUIRE(OhosHttpTransport::BodySize(false, 304, headers) == 0);
  for (const auto& extra : std::vector<HttpHeader>{{"Content-Encoding", "gzip"}, {"Transfer-Encoding", "chunked"},
                                                  {"Content-Length", "1"}, {"Content-Length", "4294967296x"}}) {
    headers.push_back(extra);
    REQUIRE_FALSE(OhosHttpTransport::BodySize(false, 200, headers));
    headers.pop_back();
  }
  REQUIRE_FALSE(OhosHttpTransport::BodySize(false, 200, {}));
}
#endif

TEST_CASE("HttpClientSendsOneTypedOperationAndAggregatesItsPullReads") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  const std::thread::id ui_thread = std::this_thread::get_id();
  const Bytes request_body{std::byte{'{'}, std::byte{0}, std::byte{0xFF}, std::byte{'}'}};

  http_tasks.Launch(CaptureHttpResponse(
      http_client,
      {
          .url = "https://example.test/items",
          .method = HttpMethod::Post,
          .headers = {{"Accept", "application/json"}, {"X-Trace", "first"}, {"X-Trace", "second"}},
          .body = request_body,
          .timeout = std::chrono::milliseconds{5000},
      }));
  platform.RunPlatformModuleTasks();

  REQUIRE(platform.transport->CallCount() == 1);
  const HttpRequest request = platform.transport->Request(0);
  REQUIRE(request.url == "https://example.test/items");
  REQUIRE(request.method == HttpMethod::Post);
  REQUIRE(std::ranges::equal(detail::HttpBodyAccess::BufferedBytes(request.body), request_body));

  const auto respond = [&platform] {
    platform.transport->Respond(
        0,
        {
            .url = "https://example.test/items/42",
            .status_code = 201,
            .headers = {{"Content-Type", "application/json"}},
            .body_size = 4,
        });
  };
#if defined(__EMSCRIPTEN__)
  respond();
#else
  std::thread response(respond);
  response.join();
#endif
  platform.RunPlatformModuleTasks();
  REQUIRE(http_response.has_value());
  REQUIRE(http_response->StatusCode() == 201);
  REQUIRE(platform.transport->ReadRequests(0) == 0);
  http_tasks.Launch(CaptureHttpBytes(http_response->ReadBytesAsync()));
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->ReadRequests(0) == 1);

  platform.transport->Body(0, Bytes{std::byte{'{'}, std::byte{0}});
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->ReadRequests(0) == 2);
  platform.transport->Body(0, Bytes{std::byte{0xFF}, std::byte{'}'}});
  platform.RunPlatformModuleTasks();
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();

  REQUIRE((http_read == Bytes{std::byte{'{'}, std::byte{0}, std::byte{0xFF}, std::byte{'}'}}));
  REQUIRE(http_resume_thread == ui_thread);
  REQUIRE_FALSE(platform.transport->Canceled(0));
}

TEST_CASE("HTTP request bodies own bytes copied from text") {
  const bool use_view = GENERATE(false, true);
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  std::string text("a\0b", 3);
  HttpRequest request{.url = "https://example.test/text", .method = HttpMethod::Post};
  if (use_view) {
    request.body = std::string_view(text);
  } else {
    request.body = text;
  }
  text[0] = 'x';
  const auto task = http_tasks.Launch(CaptureHttpResponse(http_client, std::move(request)));
  platform.RunPlatformModuleTasks();

  const HttpRequest sent = platform.transport->Request(0);
  const Bytes expected = BytesFromString(std::string_view("a\0b", 3));
  REQUIRE(std::ranges::equal(detail::HttpBodyAccess::BufferedBytes(sent.body), expected));
  task.Cancel();
}

TEST_CASE("HttpClientHandlesTransportCompletionDuringStart") {
  ResetHttpState();
  HttpTestPlatform platform;
  platform.transport->FailNextStart({HttpErrorCode::Transport, "HuxerUI HTTP request failed immediately"});
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/immediate"}));
  platform.RunPlatformModuleTasks();

  REQUIRE(http_error == HttpErrorCode::Transport);
  REQUIRE(http_completions == 1);
  REQUIRE_FALSE(platform.transport->Canceled(0));
}

TEST_CASE("HttpClientRejectsBodyBeforeResponseMetadata") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/body-before-response"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Body(0, BytesFromString("invalid"));
  platform.RunPlatformModuleTasks();

  REQUIRE(http_error == HttpErrorCode::Transport);
  REQUIRE(http_completions == 1);
  REQUIRE(platform.transport->Canceled(0));

  platform.transport->Respond(0, {.url = "https://example.test/body-before-response", .status_code = 200});
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();
  REQUIRE(http_completions == 1);
}

TEST_CASE("HttpClientRejectsCompletionBeforeResponseMetadata") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/complete-before-response"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();

  REQUIRE(http_error == HttpErrorCode::Transport);
  REQUIRE(http_completions == 1);
  REQUIRE_FALSE(platform.transport->Canceled(0));

  platform.transport->Respond(0, {.url = "https://example.test/complete-before-response", .status_code = 200});
  platform.RunPlatformModuleTasks();
  REQUIRE(http_completions == 1);
}

TEST_CASE("HttpClientReturnsStreamingHeadersBeforeRequestingBodyData") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/stream"}));
  platform.RunPlatformModuleTasks();

  platform.transport->Respond(
      0,
      {
          .url = "https://example.test/final",
          .status_code = 206,
          .headers = {{"Content-Type", "application/octet-stream"}},
      });
  platform.RunPlatformModuleTasks();

  REQUIRE(http_response.has_value());
  REQUIRE(http_response->Url() == "https://example.test/final");
  REQUIRE(http_response->StatusCode() == 206);
  REQUIRE(platform.transport->ReadRequests(0) == 0);

  http_tasks.Launch(CaptureHttpRead());
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->ReadRequests(0) == 1);
  REQUIRE_FALSE(http_read.has_value());

  platform.transport->Body(0, BytesFromString("first"));
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read.has_value());
  REQUIRE(*http_read == BytesFromString("first"));
}

TEST_CASE("HTTP reads and validates UTF-8 from the current response body position") {
  const bool valid = GENERATE(false, true);
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/text"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/text", .status_code = 200});
  platform.RunPlatformModuleTasks();
  http_tasks.Launch(CaptureHttpRead(1));
  platform.RunPlatformModuleTasks();
  platform.transport->Body(0, BytesFromString("x\xE4"));
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read == BytesFromString("x"));

  std::optional<IoResult<std::string>> text;
  http_tasks.Launch([&]() -> Task<void> { text.emplace(co_await http_response->ReadStringAsync()); });
  platform.RunPlatformModuleTasks();
  REQUIRE_THROWS_AS(http_response->ReadBytesAsync(), std::logic_error);
  platform.transport->Body(0, BytesFromString(valid ? "\xB8\xAD" : "!"));
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(text.has_value());
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();

  REQUIRE(text.has_value());
  if (valid) {
    REQUIRE(text->Succeeded());
    REQUIRE(text->Value() == "\xE4\xB8\xAD");
  } else {
    REQUIRE_FALSE(text->Succeeded());
    REQUIRE(text->Error().code == IoErrorCode::InvalidEncoding);
  }
  REQUIRE(http_response->StatusCode() == 200);
}

TEST_CASE("HttpResponseHonorsRequestedReadSizesWithoutExtraPlatformReads") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/large"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/large", .status_code = 200});
  platform.RunPlatformModuleTasks();

  http_tasks.Launch(CaptureHttpRead(7));
  platform.RunPlatformModuleTasks();
  platform.transport->Body(0, Bytes(23, std::byte{7}));
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read->size() == 7);
  REQUIRE(platform.transport->ReadRequests(0) == 1);

  http_read.reset();
  http_tasks.Launch(CaptureHttpRead(100));
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read->size() == 16);
  REQUIRE(platform.transport->ReadRequests(0) == 1);

  http_read.reset();
  http_tasks.Launch(CaptureHttpRead());
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->ReadRequests(0) == 2);
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read->empty());

  http_read.reset();
  http_tasks.Launch(CaptureHttpRead(1));
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read->empty());
  REQUIRE(platform.transport->ReadRequests(0) == 2);
}

TEST_CASE("HttpResponseAllowsOnePendingReadTaskBeforeItStarts") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/abandoned"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/abandoned", .status_code = 200});
  platform.RunPlatformModuleTasks();

  {
    auto read = http_response->ReadBytesAsync();
    REQUIRE_THROWS_AS(http_response->Body().ReadAsync(32), std::logic_error);
    REQUIRE_THROWS_AS(http_response->ReadStringAsync(), std::logic_error);
  }
  REQUIRE_FALSE(platform.transport->Canceled(0));
  REQUIRE(platform.transport->ReadRequests(0) == 0);
}

TEST_CASE("HttpSuspendedBodyReadCancellationStopsTransportAndDropsLateData") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/canceled-read"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/canceled-read", .status_code = 200});
  platform.RunPlatformModuleTasks();
  const auto read = http_tasks.Launch(CaptureHttpRead(1));
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->ReadRequests(0) == 1);
  read.Cancel();
  REQUIRE(platform.transport->Canceled(0));
  platform.transport->Body(0, BytesFromString("late"));
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(http_read.has_value());
  REQUIRE_FALSE(http_read_error.has_value());
  REQUIRE(http_completions == 1);
}

TEST_CASE("HttpCopyCancellationStopsTransportDuringEitherEndpointOperation") {
  const bool waiting_for_output = GENERATE(false, true);
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/canceled-copy"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/canceled-copy", .status_code = 200});
  platform.RunPlatformModuleTasks();
  auto output_backend = std::make_shared<PausedHttpCopyOutput>();
  auto output = detail::StreamAccess::MakeAsyncOutputStream(output_backend);
  bool completed = false;
  const auto copy = http_tasks.Launch([&]() -> Task<void> {
    HUXERUI_DISCARD(co_await http_response->Body().CopyToAsync(output, 1));
    completed = true;
  });
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->ReadRequests(0) == 1);
  if (waiting_for_output) {
    platform.transport->Body(0, BytesFromString("a"));
    platform.RunPlatformModuleTasks();
  }
  REQUIRE(output_backend->started == waiting_for_output);
  copy.Cancel();
  REQUIRE(platform.transport->Canceled(0));
  platform.transport->Body(0, BytesFromString("late"));
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(completed);
}

TEST_CASE("HttpUnstartedCopyReleasesBothEndpointsWithoutCancelingThem") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/unstarted-copy"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/unstarted-copy", .status_code = 200});
  platform.RunPlatformModuleTasks();
  auto output_backend = std::make_shared<PausedHttpCopyOutput>();
  auto output = detail::StreamAccess::MakeAsyncOutputStream(output_backend);
  {
    auto pending = http_response->Body().CopyToAsync(output, 1);
    REQUIRE_THROWS_AS(http_response->Body().ReadAsync(1), std::logic_error);
    REQUIRE_THROWS_AS(output.CloseAsync(), std::logic_error);
  }
  REQUIRE_FALSE(platform.transport->Canceled(0));
  REQUIRE_FALSE(output_backend->aborted);
  REQUIRE_FALSE(output_backend->started);
  REQUIRE(platform.transport->ReadRequests(0) == 0);
  REQUIRE_NOTHROW(http_response->Body().ReadAsync(1));
  REQUIRE_NOTHROW(output.CloseAsync());
}

TEST_CASE("HttpResponseCancelsOnDestructionAndRejectsMovedFromAccess") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/moved"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/moved", .status_code = 200});
  platform.RunPlatformModuleTasks();

  {
    HttpResponse stream = std::move(*http_response);
    REQUIRE_THROWS_AS(http_response->Url(), std::logic_error);
    REQUIRE_FALSE(platform.transport->Canceled(0));
  }
  REQUIRE(platform.transport->Canceled(0));
}

TEST_CASE("HttpProgressIsMonotonicAndRunsOnTheRuntimeUIThread") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  const std::thread::id ui_thread = std::this_thread::get_id();

  http_tasks.Launch(CaptureHttpResponse(
      http_client,
      {.url = "https://example.test/progress", .method = HttpMethod::Post, .body = BytesFromString("body")},
      [](HttpProgress progress) {
        http_progress.push_back(std::move(progress));
        http_progress_threads.push_back(std::this_thread::get_id());
      }));
  platform.RunPlatformModuleTasks();

  const auto report_progress = [&platform] {
    platform.transport->Upload(0, 2);
    platform.transport->Upload(0, 1);
    platform.transport->Upload(0, 9);
    platform.transport->Respond(0, {.url = "https://example.test/progress", .status_code = 200, .body_size = 3});
  };
#if defined(__EMSCRIPTEN__)
  report_progress();
#else
  std::thread transport(report_progress);
  transport.join();
#endif
  platform.RunPlatformModuleTasks();
  http_tasks.Launch(CaptureHttpBytes(http_response->ReadBytesAsync()));
  platform.RunPlatformModuleTasks();
  platform.transport->Body(0, BytesFromString("abc"));
  platform.RunPlatformModuleTasks();
  platform.transport->Body(0, BytesFromString("d"));
  platform.RunPlatformModuleTasks();
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();

  REQUIRE(
      http_progress ==
      std::vector<HttpProgress>{
          {HttpProgressKind::Upload, 4, 4},
          {HttpProgressKind::Download, 3, 3},
          {HttpProgressKind::Download, 4, std::nullopt},
      });
  REQUIRE(std::all_of(http_progress_threads.begin(), http_progress_threads.end(), [ui_thread](std::thread::id thread) {
    return thread == ui_thread;
  }));
}

TEST_CASE("HttpProgressExceptionsCancelAndRethrowFromTheTask") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpProgressException(http_client));
  platform.RunPlatformModuleTasks();
  platform.transport->Upload(0, 1);
  platform.RunPlatformModuleTasks();

  REQUIRE(http_progress_exception);
  REQUIRE(platform.transport->Canceled(0));

  http_progress_exception = false;
  http_tasks.Launch(CaptureHttpDownloadProgressException(http_client));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(1, {.url = "https://example.test/download-progress-error", .status_code = 200});
  platform.RunPlatformModuleTasks();
  platform.transport->Body(1, BytesFromString("data"));
  platform.RunPlatformModuleTasks();

  REQUIRE(http_progress_exception);
  REQUIRE(platform.transport->Canceled(1));
}

TEST_CASE("HttpErrorsRemainOnTheSideOfTheResponseBoundaryWhereTheyOccur") {
  const auto code = GENERATE(HttpErrorCode::Transport, HttpErrorCode::Timeout, HttpErrorCode::Unsupported);
  const auto expected = code == HttpErrorCode::Timeout ? IoErrorCode::Timeout
                      : code == HttpErrorCode::Unsupported ? IoErrorCode::Unsupported : IoErrorCode::Io;
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/pre-head"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Error(0, {HttpErrorCode::Timeout, "HuxerUI HTTP request timed out"});
  platform.RunPlatformModuleTasks();
  REQUIRE(http_error == HttpErrorCode::Timeout);

  http_error.reset();
  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/post-head"}));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(1, {.url = "https://example.test/post-head", .status_code = 503});
  platform.RunPlatformModuleTasks();
  REQUIRE(http_response->StatusCode() == 503);

  http_tasks.Launch(CaptureHttpRead());
  platform.RunPlatformModuleTasks();
  platform.transport->Error(1, {code, "HuxerUI HTTP stream failed"});
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(http_read.has_value());
  REQUIRE(http_read_error == expected);
  REQUIRE_THROWS_AS(http_response->Body().ReadAsync(1), std::logic_error);
}

TEST_CASE("HttpClientCancellationStopsTheSinglePlatformOperationAndDropsLateEvents") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  TaskHandle request = http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/slow"}));
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(platform.transport->Canceled(0));

  request.Cancel();
  REQUIRE(platform.transport->Canceled(0));
  platform.transport->Respond(0, {.url = "https://example.test/slow", .status_code = 200});
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();
  REQUIRE(http_completions == 0);
}

TEST_CASE("HttpClientValidatesPortableRequestConfigurationBeforeLaunch") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  REQUIRE_NOTHROW(http_client->SendAsync({.url = "HTTPS://example.test"}));
  REQUIRE_THROWS_AS(http_client->SendAsync({.url = "file:///tmp/value"}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      http_client->SendAsync({.url = "https://example.test", .body = "body"}),
      std::invalid_argument);
  REQUIRE_THROWS_AS(HttpBody::FromStream({}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      http_client->SendAsync({
          .url = "https://example.test",
          .timeout = std::chrono::milliseconds::zero(),
      }),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      http_client->SendAsync({
          .url = "https://example.test",
          .headers = {{"Invalid Header", "value"}},
      }),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      http_client->SendAsync({
          .url = "https://example.test",
          .headers = {{"X-Test", "first\r\nsecond"}},
      }),
      std::invalid_argument);
  REQUIRE(platform.transport->CallCount() == 0);
}

TEST_CASE("HTTP upload opens on demand and verifies its declared size") {
  const auto declared_size = GENERATE(2U, 3U, 4U);
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  const auto ui_thread = std::this_thread::get_id();
  std::string_view remaining = "abc";
  int opens = 0;
  auto request = http_tasks.Launch(CaptureHttpResponse(http_client, {
      .url = "https://example.test/upload",
      .method = HttpMethod::Post,
      .body = HttpBody::FromStream(
          [&]() -> Task<IoResult<AsyncInputStream>> {
            REQUIRE(std::this_thread::get_id() == ui_thread);
            ++opens;
            co_return AsyncInputStream::FromReader([&](std::stop_token, std::size_t maximum) -> Task<IoResult<Bytes>> {
              REQUIRE(std::this_thread::get_id() == ui_thread);
              const auto count = std::min(maximum, remaining.size());
              auto bytes = BytesFromString(remaining.substr(0, count));
              remaining.remove_prefix(count);
              co_return bytes;
            });
          },
          declared_size),
  }));
  platform.RunPlatformModuleTasks();
  REQUIRE(opens == 0);
  std::optional<IoResult<Bytes>> chunk;
  platform.transport->ReadUpload(0, 1, [&](auto result) { chunk.emplace(std::move(result)); });
  platform.RunPlatformModuleTasks();
  REQUIRE(opens == 1);
  REQUIRE(chunk->Value() == BytesFromString("a"));

  chunk.reset();
  platform.transport->ReadUpload(0, 8, [&](auto result) { chunk.emplace(std::move(result)); });
  platform.RunPlatformModuleTasks();
  if (declared_size == 4) {
    REQUIRE(chunk->Value() == BytesFromString("bc"));
    platform.transport->ReadUpload(0, 8, [&](auto result) { chunk.emplace(std::move(result)); });
    platform.RunPlatformModuleTasks();
  }
  REQUIRE(chunk.has_value());
  if (declared_size == 3) {
    REQUIRE(chunk->Value() == BytesFromString("bc"));
    platform.transport->ReadUpload(0, 8, [&](auto result) { chunk.emplace(std::move(result)); });
    platform.RunPlatformModuleTasks();
    REQUIRE(chunk->Value().empty());
  } else {
    REQUIRE_FALSE(chunk->Succeeded());
  }
  REQUIRE(opens == 1);
  request.Cancel();
}

TEST_CASE("Canceling an HTTP request releases its pending upload read") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  bool started = false;
  bool stopped = false;
  int replies = 0;
  auto request = http_tasks.Launch(CaptureHttpResponse(http_client, {
      .url = "https://example.test/upload",
      .method = HttpMethod::Post,
      .body = HttpBody::FromStream([&]() -> Task<IoResult<AsyncInputStream>> {
        co_return AsyncInputStream::FromReader([&](std::stop_token stop, std::size_t) -> Task<IoResult<Bytes>> {
          const std::stop_callback on_stop(stop, [&] { stopped = true; });
          started = true;
          co_await Delay(std::chrono::hours{1});
          co_return Bytes{};
        });
      }),
  }));
  platform.RunPlatformModuleTasks();
  platform.transport->ReadUpload(0, 32, [&](auto result) {
    REQUIRE_FALSE(result.Succeeded());
    ++replies;
  });
  platform.RunPlatformModuleTasks();
  REQUIRE(started);
  REQUIRE(replies == 0);

  request.Cancel();
  platform.AdvanceTime(3601);
  platform.RunPlatformModuleTasks();
  REQUIRE(stopped);
  REQUIRE(replies == 1);
  REQUIRE(platform.transport->Canceled(0));
  REQUIRE(http_completions == 0);
}

TEST_CASE("HTTP response limit cancels the transport and preserves streamed response headers") {
  const bool buffered = GENERATE(false, true);
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  HttpRequest request{.url = "https://example.test/size", .max_response_bytes = 3};
  http_tasks.Launch(CaptureHttpResponse(http_client, request));
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = request.url, .status_code = 200});
  platform.RunPlatformModuleTasks();
  if (buffered) {
    http_tasks.Launch(CaptureHttpBytes(http_response->ReadBytesAsync()));
    platform.RunPlatformModuleTasks();
  }
  platform.transport->Body(0, BytesFromString("abc"));
  platform.RunPlatformModuleTasks();
  platform.transport->Body(0, BytesFromString("d"));
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.transport->Canceled(0));
  if (!buffered) {
    http_tasks.Launch(CaptureHttpRead());
    platform.RunPlatformModuleTasks();
    REQUIRE(http_read == BytesFromString("abc"));
    http_tasks.Launch(CaptureHttpRead());
    platform.RunPlatformModuleTasks();
  } else {
    REQUIRE_FALSE(http_read.has_value());
  }
  REQUIRE(http_read_error == IoErrorCode::TooLarge);
  REQUIRE(http_response->StatusCode() == 200);
}

TEST_CASE("HTTP idle timeout runs only while an empty response read is pending") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  http_tasks.Launch(CaptureHttpResponse(http_client, {
      .url = "https://example.test/idle",
      .timeout = std::nullopt,
      .read_idle_timeout = std::chrono::milliseconds{100},
  }));
  platform.RunPlatformModuleTasks();
  platform.AdvanceTime(1);
  platform.transport->Respond(0, {.url = "https://example.test/idle", .status_code = 200});
  platform.RunPlatformModuleTasks();
  platform.AdvanceTime(1);
  REQUIRE_FALSE(platform.transport->Canceled(0));

  http_tasks.Launch(CaptureHttpRead());
  platform.RunPlatformModuleTasks();
  platform.AdvanceTime(0.05);
  platform.transport->Body(0, BytesFromString("a"));
  platform.RunPlatformModuleTasks();
  platform.AdvanceTime(1);
  REQUIRE(http_read == BytesFromString("a"));
  REQUIRE_FALSE(platform.transport->Canceled(0));

  http_tasks.Launch(CaptureHttpRead());
  platform.RunPlatformModuleTasks();
  platform.AdvanceTime(0.11);
  platform.RunPlatformModuleTasks();
  REQUIRE(http_read_error == IoErrorCode::Timeout);
  REQUIRE(platform.transport->Canceled(0));
}

TEST_CASE("HttpClientReportsUnsupportedAdapters") {
  ResetHttpState();
  TestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();

  http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test"}));
  platform.RunPlatformModuleTasks();
  REQUIRE(http_error == HttpErrorCode::Unsupported);
}

TEST_CASE("HTTP handles and idle response streams retain their original application lifetime") {
  ResetHttpState();
  HttpTestPlatform platform;
  {
    UiWindow runtime(HttpApp, platform);
    runtime.BuildFrame();
    http_tasks.Launch(CaptureHttpResponse(http_client, {.url = "https://example.test/idle"}));
    platform.RunPlatformModuleTasks();
    platform.transport->Respond(0, {.url = "https://example.test/idle", .status_code = 200});
    platform.RunPlatformModuleTasks();
    REQUIRE(http_response.has_value());
    REQUIRE_FALSE(platform.transport->Canceled(0));
  }
  REQUIRE(platform.transport->Canceled(0));
  REQUIRE(http_response->StatusCode() == 200);
  REQUIRE_THROWS_AS(http_response->Body().ReadAsync(1), std::logic_error);
  const auto original = http_client;
  HttpTestPlatform replacement_platform;
  UiWindow replacement(HttpApp, replacement_platform);
  replacement.BuildFrame();
  REQUIRE_THROWS_AS(original->SendAsync({.url = "https://example.test/stale"}), std::logic_error);
  REQUIRE(replacement_platform.transport->CallCount() == 0);
}

TEST_CASE("Destroying an HTTP wrapper does not cancel its already constructed request") {
  ResetHttpState();
  HttpTestPlatform platform;
  UiWindow runtime(HttpApp, platform);
  runtime.BuildFrame();
  http_tasks.Launch([]() -> Task<void> {
    auto wrapper = std::make_unique<HttpClient>();
    auto request = wrapper->SendAsync({.url = "https://example.test/owned"});
    wrapper.reset();
    auto result = co_await std::move(request);
    REQUIRE(result.Succeeded());
    ++http_completions;
  });
  platform.RunPlatformModuleTasks();
  platform.transport->Respond(0, {.url = "https://example.test/owned", .status_code = 204});
  platform.transport->Complete(0);
  platform.RunPlatformModuleTasks();
  REQUIRE(http_completions == 1);
  REQUIRE_FALSE(platform.transport->Canceled(0));
}

} // namespace huxerui::test
