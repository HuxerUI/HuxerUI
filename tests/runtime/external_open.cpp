#include "runtime_test_support.h"
#include "io/file_internal.h"

#include <atomic>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace huxerui::test {
namespace {

class MockExternalOpenTransport final : public huxerui::detail::ExternalOpenTransport {
public:
  struct Call {
    std::string kind;
    std::string target;
    huxerui::detail::ExternalOpenCompletion completion;
    bool canceled = false;
  };

  ExternalOpenCapabilities Capabilities() const noexcept override {
    return capabilities;
  }

  std::uint64_t PresentationIdentity() const override {
    return presentation_identity;
  }

  std::function<void()> OpenUri(Uri uri, huxerui::detail::ExternalOpenCompletion completion) override {
    return Record("uri", uri.ToString(), std::move(completion));
  }

  std::function<void()> OpenFile(File file, huxerui::detail::ExternalOpenCompletion completion) override {
    return Record("file", file.Path(), std::move(completion));
  }

  std::function<void()> OpenFileReference(FileReference file, detail::ExternalOpenCompletion completion) override {
    if (file.AsFile()) {
      return ExternalOpenTransport::OpenFileReference(std::move(file), std::move(completion));
    }
    return Record("reference", file.Name(), std::move(completion));
  }

  std::function<void()> RevealFile(File file, huxerui::detail::ExternalOpenCompletion completion) override {
    return Record("reveal", file.Path(), std::move(completion));
  }

  void Complete(std::size_t index, bool result) {
    REQUIRE(index < calls.size());
    auto completion = std::move(calls[index].completion);
    if (completion) {
      completion(result);
    }
  }

  ExternalOpenCapabilities capabilities{
      .can_open_uri = true,
      .can_open_file = true,
      .can_reveal_in_file_manager = true,
  };
  std::uint64_t presentation_identity = 1;
  std::optional<bool> immediate_result;
  bool cancellable = true;
  std::vector<Call> calls;

private:
  std::function<void()> Record(std::string kind, std::string target,
                               huxerui::detail::ExternalOpenCompletion completion) {
    if (immediate_result.has_value()) {
      calls.push_back({std::move(kind), std::move(target), {}, false});
      completion(*immediate_result);
      return {};
    }
    const std::size_t index = calls.size();
    calls.push_back({std::move(kind), std::move(target), std::move(completion), false});
    if (!cancellable) {
      return {};
    }
    return [this, index] {
      if (index < calls.size()) {
        calls[index].canceled = true;
        calls[index].completion = {};
      }
    };
  }
};

class PathBackedReferenceBackend final : public huxerui::detail::FileReferenceBackend {
public:
  PathBackedReferenceBackend(std::optional<File> local_path, std::shared_ptr<std::atomic<bool>> alive_flag)
      : local_path_(std::move(local_path)), alive_flag_(std::move(alive_flag)) {
    if (alive_flag_) {
      alive_flag_->store(true);
    }
  }

  ~PathBackedReferenceBackend() override {
    if (alive_flag_) {
      alive_flag_->store(false);
    }
  }

  std::optional<File> AsFile() const override {
    return local_path_;
  }

  std::function<void()> ReadBytes(huxerui::detail::FileReferenceBytesCompletion completion) override {
    completion(IoResult<Bytes>::Failure(IoError{IoErrorCode::Unsupported, "test"}));
    return {};
  }

  std::function<void()> ImportTo(File, bool, huxerui::detail::FileReferenceCompletion<std::uint64_t> completion) override {
    completion(IoResult<std::uint64_t>::Failure(IoError{IoErrorCode::Unsupported, "test"}));
    return {};
  }

  std::function<void()> ReplaceWith(File, huxerui::detail::FileReferenceBoolCompletion completion) override {
    completion(false);
    return {};
  }

private:
  std::optional<File> local_path_;
  std::shared_ptr<std::atomic<bool>> alive_flag_;
};

FileReference MakeTestFileReference(std::optional<File> local_path, std::shared_ptr<std::atomic<bool>> alive = {}) {
  return huxerui::detail::MakeFileReference(
      huxerui::detail::FileReferenceMetadata{.name = "report.pdf", .type = FileType::File},
      std::make_shared<PathBackedReferenceBackend>(std::move(local_path), std::move(alive)));
}

std::optional<ApplicationHandle> external_open_app;
TaskScope external_open_tasks;
std::vector<bool> external_open_results;

View ExternalOpenApp() {
  external_open_app = UseApplication();
  external_open_tasks = UseTaskScope();
  return {};
}

void ResetExternalOpenFixture() {
  external_open_app.reset();
  external_open_tasks = {};
  external_open_results.clear();
}

void MountExternalOpenApp(UiWindow& runtime) {
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();
  REQUIRE(external_open_app.has_value());
}

} // namespace

TEST_CASE("ExternalOpenReportsUnsupportedWithoutTransport") {
  ResetExternalOpenFixture();
  TestPlatform platform;
  UiWindow runtime(ExternalOpenApp, platform);
  MountExternalOpenApp(runtime);

  REQUIRE(external_open_app->ExternalOpenSupport() == ExternalOpenCapabilities{});

  external_open_tasks.Launch([app = *external_open_app]() -> Task<void> {
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("https://example.com")));
    external_open_results.push_back(co_await app.OpenFileAsync(File("/tmp/report.pdf")));
    external_open_results.push_back(co_await app.RevealInFileManagerAsync(File("/tmp/report.pdf")));
  });
  platform.RunPlatformModuleTasks();

  REQUIRE(external_open_results == std::vector{false, false, false});
}

TEST_CASE("ExternalOpenBlocksUnsafeUriSchemesAndAllowsSafeSchemes") {
  ResetExternalOpenFixture();
  TestPlatform platform;
  auto transport = std::make_shared<MockExternalOpenTransport>();
  transport->immediate_result = true;
  platform.external_open_transport = transport;

  UiWindow runtime(ExternalOpenApp, platform);
  MountExternalOpenApp(runtime);

  REQUIRE(external_open_app->ExternalOpenSupport() ==
          ExternalOpenCapabilities{.can_open_uri = true, .can_open_file = true, .can_reveal_in_file_manager = true});

  external_open_tasks.Launch([app = *external_open_app]() -> Task<void> {
    // Unsafe / non-external schemes must be refused without reaching the transport.
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("file:///etc/passwd")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("FILE:///C:/Windows/cmd.exe")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("content://authority/item")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("javascript:alert(1)")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("data:text/html,hi")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("vbscript:msgbox")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("blob:https://example.com/1")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("about:blank")));
    // Safe external schemes reach the transport.
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("https://huxerui.dev/docs")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("mailto:hello@example.com")));
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("myapp://open/42")));
  });
  platform.RunPlatformModuleTasks();

  REQUIRE(external_open_results ==
          std::vector{false, false, false, false, false, false, false, false, true, true, true});
  REQUIRE(transport->calls.size() == 3);
  REQUIRE(transport->calls[0].kind == "uri");
  REQUIRE(transport->calls[0].target == "https://huxerui.dev/docs");
  REQUIRE(transport->calls[1].target == "mailto:hello@example.com");
  REQUIRE(transport->calls[2].target == "myapp://open/42");
}

TEST_CASE("ExternalOpenRespectsCapabilitiesAndRetainsFileReferenceLifetime") {
  ResetExternalOpenFixture();
  TestPlatform platform;
  auto transport = std::make_shared<MockExternalOpenTransport>();
  platform.external_open_transport = transport;

  UiWindow runtime(ExternalOpenApp, platform);
  MountExternalOpenApp(runtime);

  auto alive = std::make_shared<std::atomic<bool>>(false);
  FileReference path_ref = MakeTestFileReference(File("/tmp/report.pdf"), alive);
  FileReference virtual_ref = MakeTestFileReference(std::nullopt);

  external_open_tasks.Launch([app = *external_open_app, ref = std::move(path_ref)]() mutable -> Task<void> {
    external_open_results.push_back(co_await app.OpenFileAsync(std::move(ref)));
  });
  platform.RunPlatformModuleTasks();

  // Reference backend must remain alive while the async open is still pending.
  REQUIRE(transport->calls.size() == 1);
  REQUIRE(transport->calls[0].kind == "file");
  REQUIRE(alive->load());

  transport->Complete(0, true);
  platform.RunPlatformModuleTasks();
  REQUIRE(external_open_results == std::vector{true});
  REQUIRE_FALSE(alive->load());

  // Non-path-backed FileReference resolves false on default RevealFileReference.
  external_open_tasks.Launch([app = *external_open_app, ref = std::move(virtual_ref)]() mutable -> Task<void> {
    external_open_results.push_back(co_await app.RevealInFileManagerAsync(std::move(ref)));
  });
  platform.RunPlatformModuleTasks();
  REQUIRE(external_open_results == std::vector{true, false});
  REQUIRE(transport->calls.size() == 1);

  // Moved-from FileReference throws std::logic_error eagerly.
  FileReference moved_from = MakeTestFileReference(File("/tmp/other.pdf"));
  FileReference sink = std::move(moved_from);
  (void)sink;
  REQUIRE_THROWS_AS(external_open_app->OpenFileAsync(std::move(moved_from)), std::logic_error);

  // Disabled capability resolves false without invoking transport.
  transport->capabilities.can_reveal_in_file_manager = false;
  external_open_tasks.Launch([app = *external_open_app]() -> Task<void> {
    external_open_results.push_back(co_await app.RevealInFileManagerAsync(File("/tmp/report.pdf")));
  });
  platform.RunPlatformModuleTasks();
  REQUIRE(external_open_results == std::vector{true, false, false});
  REQUIRE(transport->calls.size() == 1);
}

TEST_CASE("ExternalOpenForwardsPathlessReferencesToTheFileTransport") {
  ResetExternalOpenFixture();
  TestPlatform platform;
  auto transport = std::make_shared<MockExternalOpenTransport>();
  transport->capabilities.can_open_uri = false;
  platform.external_open_transport = transport;
  UiWindow runtime(ExternalOpenApp, platform);
  MountExternalOpenApp(runtime);
  external_open_tasks.Launch([app = *external_open_app]() -> Task<void> {
    external_open_results.push_back(co_await app.OpenFileAsync(MakeTestFileReference(std::nullopt)));
  });
  platform.RunPlatformModuleTasks();
  REQUIRE(transport->calls.size() == 1);
  CHECK(transport->calls.front().kind == "reference");
  CHECK(transport->calls.front().target == "report.pdf");
  transport->Complete(0, true);
  platform.RunPlatformModuleTasks();
  CHECK(external_open_results == std::vector{true});
}

TEST_CASE("ExternalOpenSerializesCancelsAndGuardsPresentationIdentityAndThreads") {
  ResetExternalOpenFixture();
  TestPlatform platform;
  auto transport = std::make_shared<MockExternalOpenTransport>();
  platform.external_open_transport = transport;

  UiWindow runtime(ExternalOpenApp, platform);
  MountExternalOpenApp(runtime);

  TaskHandle first = external_open_tasks.Launch([app = *external_open_app]() -> Task<void> {
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("https://first.example")));
  });
  TaskHandle second = external_open_tasks.Launch([app = *external_open_app]() -> Task<void> {
    external_open_results.push_back(co_await app.OpenUriAsync(Uri("https://second.example")));
  });
  platform.RunPlatformModuleTasks();

  REQUIRE(transport->calls.size() == 1);
  REQUIRE(transport->calls[0].target == "https://first.example");

  // Canceling the active request invokes its cancellation callback and starts the queued second request.
  first.Cancel();
  REQUIRE(transport->calls[0].canceled);
  REQUIRE(transport->calls.size() == 2);
  REQUIRE(transport->calls[1].target == "https://second.example");

  transport->Complete(1, true);
  platform.RunPlatformModuleTasks();
  REQUIRE(external_open_results == std::vector{true});

  // Changing presentation endpoint identity before start rejects stale queued requests cleanly.
  Task<bool> stale = external_open_app->OpenUriAsync(Uri("https://stale.example"));
  transport->presentation_identity = 2;
  external_open_tasks.Launch([task = std::move(stale)]() mutable -> Task<void> {
    external_open_results.push_back(co_await std::move(task));
  });
  platform.RunPlatformModuleTasks();
  REQUIRE(external_open_results == std::vector{true, false});
  REQUIRE(transport->calls.size() == 2);

  // Calling from another thread throws std::logic_error.
  bool threw_wrong_thread = false;
  std::thread([app = *external_open_app, &threw_wrong_thread] {
    try {
      (void)app.ExternalOpenSupport();
    } catch (const std::logic_error&) {
      threw_wrong_thread = true;
    }
  }).join();
  REQUIRE(threw_wrong_thread);
  (void)second;
}

TEST_CASE("ExternalOpenDegradesCleanlyAfterRuntimeDisconnect") {
  ResetExternalOpenFixture();
  std::optional<ApplicationHandle> retained;
  {
    TestPlatform platform;
    auto transport = std::make_shared<MockExternalOpenTransport>();
    transport->immediate_result = true;
    platform.external_open_transport = transport;
    UiWindow runtime(ExternalOpenApp, platform);
    MountExternalOpenApp(runtime);
    retained = *external_open_app;
    REQUIRE(retained->ExternalOpenSupport().can_open_uri);
  }
  // After Runtime retirement, capability query returns all-false cleanly.
  REQUIRE(retained->ExternalOpenSupport() == ExternalOpenCapabilities{});
}

} // namespace huxerui::test
