#include <huxerui/huxerui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>

using namespace huxerui;

namespace {

enum class Operation { Get, Download, Upload };

struct Transfer {
  bool busy = false;
  std::string message;
  float progress = 0;
};

constexpr std::size_t sample_bytes = 256 * 1024;

// Generate a bounded chunk on demand so the upload never reads the user's files.
Task<IoResult<AsyncInputStream>> OpenSample() {
  auto reader = [remaining = sample_bytes](std::stop_token, std::size_t maximum) mutable -> Task<IoResult<Bytes>> {
    const auto count = std::min({remaining, maximum, std::size_t{16384}});
    remaining -= count;
    co_return IoResult<Bytes>::Success(Bytes(count, std::byte{'x'}));
  };
  co_return IoResult<AsyncInputStream>::Success(AsyncInputStream::FromReader(std::move(reader)));
}

Task<void> Send(std::shared_ptr<HttpClient> http, Operation operation, File destination, State<Transfer> transfer) {
  HttpRequest request{.url = "https://httpbingo.org/get"};
  if (operation == Operation::Upload) {
    request.url = "https://httpbingo.org/post";
    request.method = HttpMethod::Post;
    request.headers = {{"Content-Type", "text/plain"}};
    request.body = HttpBody::FromStream(OpenSample, sample_bytes);
  } else if (operation == Operation::Download) {
    request.url = "https://httpbingo.org/bytes/262144";
  }

  const auto direction = operation == Operation::Upload ? HttpProgressKind::Upload : HttpProgressKind::Download;
  auto response = co_await http->SendAsync(std::move(request), [transfer, direction](HttpProgress progress) {
    if (progress.kind != direction) return;
    const auto total = progress.total_bytes.value_or(0);
    const float fraction = total ? static_cast<float>(progress.transferred_bytes) / static_cast<float>(total) : 0;
    transfer = {true, std::to_string(progress.transferred_bytes) + " bytes transferred", std::min(fraction, 1.0F)};
  });
  if (!response.Succeeded()) {
    transfer = {false, response.Error().message};
    co_return;
  }
  const auto status = "HTTP " + std::to_string(response->StatusCode());
  if (response->StatusCode() < 200 || response->StatusCode() >= 300) {
    transfer = {false, status};
    co_return;
  }
  if (operation == Operation::Get) {
    auto body = co_await response->ReadStringAsync();
    transfer = body.Succeeded() ? Transfer{false, status + "\n" + body.Value(), 1.0F}
                                : Transfer{false, body.Error().message};
  } else if (operation == Operation::Upload) {
    transfer = {false, status + "  ·  Sample uploaded", 1.0F};
  } else {
    auto output = co_await destination.OpenWriteAsync();
    if (!output.Succeeded()) {
      transfer = {false, output.Error().message};
      co_return;
    }
    auto copied = co_await response->Body().CopyToAsync(output.Value(), 64 * 1024);
    if (!copied.Succeeded()) {
      transfer = {false, copied.Error().message};
      co_return;
    }
    auto closed = co_await output->CloseAsync();
    transfer = closed.Succeeded() ? Transfer{false, status + "  ·  Saved to " + destination.Path(), 1.0F}
                                  : Transfer{false, closed.Error().message};
  }
}

} // namespace

View App() {
  const auto http = UseService<HttpClient>();
  const auto tasks = UseTaskScope();
  const auto file = UseApplication().Directories().temporary_directory.Child("huxerui-http-download.bin");
  const auto transfer = UseState(Transfer{false, "Ready"});
  const auto active = UseState(TaskHandle{});
  const auto start = [=](Operation operation) {
    transfer = {true, "Connecting…"};
    active = tasks.Launch(Send(http, operation, file, transfer));
  };
  return ScrollView {
    Column {
      Text("HTTP transfers", TextRole::Title),
      Text("Read JSON, download 256 KiB to temporary storage, or upload 256 KiB of generated text to httpbingo.org."),
      Flow {
        Button("Get JSON").OnClick([=] { start(Operation::Get); }),
        Button("Download").OnClick([=] { start(Operation::Download); }),
        Button("Upload sample").OnClick([=] { start(Operation::Upload); }),
      }.With(Spacing(8), Enabled(!transfer->busy)),
      ProgressBar(transfer->progress),
      Button("Cancel").With(Enabled(transfer->busy)).OnClick([=] {
        active->Cancel();
        transfer = {false, "Canceled"};
      }),
      SelectionArea {
        Text(transfer->message),
      },
    }.With(Padding(20), Spacing(14), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(ScrollBar(), Background(UseTheme().colors.background));
}

const Application application{App, {.window = {.title = "HTTP transfers", .initial_size = {680.0F, 540.0F}}}};
