#include "runtime_test_support.h"

#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include <huxerui/external_drop.h>

#include "application/application_internal.h"
#include "io/file_internal.h"
#include "runtime/gesture_internal.h"

namespace huxerui::test {
namespace {

std::vector<std::string> file_drop_events;
std::vector<FileReference> received_files;
std::optional<ExternalDropEvent> received_position;
std::optional<IoError> received_error;
State<bool> file_drop_present;
State<bool> file_drop_enabled;
State<FileDropOptions> file_drop_options;
State<int> file_drop_handler;
State<Point> file_drop_translation;
bool file_drop_throw_predicate = false;
bool file_drop_throw_entered = false;
bool file_drop_throw_exited = false;
bool file_drop_nested = false;
bool file_drop_child_accepts = true;

class DroppedFileBackend final : public detail::FileReferenceBackend {
public:
  std::function<void()> ReadBytes(detail::FileReferenceBytesCompletion completion) override {
    ++reads;
    completion(IoResult<Bytes>(Bytes{}));
    return {};
  }

  std::function<void()> ImportTo(File, bool, detail::FileReferenceCompletion<std::uint64_t> completion) override {
    completion(IoResult<std::uint64_t>(0));
    return {};
  }

  std::function<void()> ReplaceWith(File, detail::FileReferenceBoolCompletion completion) override {
    completion(false);
    return {};
  }
  int reads = 0;
};

FileReference DroppedFile(std::string name = "photo.PNG", std::optional<std::string> content_type = "image/png",
                          FileType type = FileType::File,
                          std::shared_ptr<DroppedFileBackend> access = std::make_shared<DroppedFileBackend>()) {
  return detail::MakeFileReference({.name = std::move(name), .content_type = std::move(content_type), .type = type},
                                   std::move(access));
}

struct ManualFileDrop {
  detail::FileDropCompletion completion;
  int starts = 0;
  int cancellations = 0;

  detail::FileDropPreparation Source() {
    return {[this](detail::FileDropCompletion callback) {
      ++starts;
      completion = std::move(callback);
      return [this] { ++cancellations; };
    }};
  }

  void Complete(std::vector<FileReference> files = {DroppedFile()}) {
    completion(IoResult<std::vector<FileReference>>(std::move(files)));
  }
};

View FileDropApp() {
  file_drop_present = UseState(true);
  file_drop_enabled = UseState(true);
  file_drop_options = UseState(FileDropOptions{});
  file_drop_handler = UseState(0);
  file_drop_translation = UseState(Point{});
  auto target = Text("Files").With(huxerui::Frame{100.0F, 100.0F});
  if (file_drop_present.Get()) {
    target = std::move(target)
        .With(FileDropTarget::Accepts(file_drop_options.Get(), [](const ExternalDropOffer&) {
          if (file_drop_throw_predicate) {
            throw std::runtime_error("test predicate failure");
          }
          return !file_drop_nested || file_drop_child_accepts;
        }))
        .On<FileDropEvents::Entered>([](const ExternalDropOffer&, const ExternalDropEvent&) {
          file_drop_events.emplace_back("entered");
          if (file_drop_throw_entered) {
            throw std::runtime_error("test entered failure");
          }
        })
        .On<FileDropEvents::Moved>([](const ExternalDropOffer&, const ExternalDropEvent&) {
          file_drop_events.emplace_back("moved");
        })
        .On<FileDropEvents::Exited>([](const ExternalDropOffer&, const ExternalDropEvent&) {
          file_drop_events.emplace_back("exited");
          if (file_drop_throw_exited) {
            throw std::runtime_error("test exited failure");
          }
        })
        .On<FileDropEvents::Dropped>([version = file_drop_handler.Get()](const auto& files, const auto& event) {
          file_drop_events.push_back("dropped " + std::to_string(version));
          received_files.insert(received_files.end(), files.begin(), files.end());
          received_position = event;
        })
        .On<FileDropEvents::Failed>([](const IoError& error, const ExternalDropEvent& event) {
          file_drop_events.emplace_back("failed");
          received_error = error;
          received_position = event;
        });
  }
  target = std::move(target).With(Enabled(file_drop_enabled.Get()), Offset(file_drop_translation.Get()));
  if (file_drop_nested) {
    return Column {std::move(target)}
        .With(FileDropTarget::Accepts())
        .On<FileDropEvents::Entered>([](const auto&, const auto&) { file_drop_events.emplace_back("parent entered"); })
        .On<FileDropEvents::Exited>([](const auto&, const auto&) { file_drop_events.emplace_back("parent exited"); });
  }
  return Row {Text("Spacer").With(huxerui::Frame{50.0F, 100.0F}), std::move(target)};
}

struct FileDropFixture {
  FileDropFixture() {
    file_drop_events.clear();
    received_files.clear();
    received_position.reset();
    received_error.reset();
    file_drop_throw_predicate = false;
    file_drop_throw_entered = false;
    file_drop_throw_exited = false;
    file_drop_nested = false;
    file_drop_child_accepts = true;
  }
};

void MountDropApp(UiWindow& runtime) {
  runtime.SetWindowMetrics({.viewport = {250.0F, 160.0F}});
  runtime.BuildFrame();
}

constexpr Point drop_point{75.0F, 40.0F};

} // namespace

TEST_CASE("External drops route a mixed offer exactly once without reading on hover") {
  const bool prefer_files = GENERATE(false, true);
  const bool has_files = GENERATE(false, true);
  const bool has_text = GENERATE(false, true);
  const bool file_wins = has_files && (prefer_files || !has_text);
  const bool accepted = has_files || has_text;
  ManualFileDrop files;
  int reads = 0;
  std::vector<std::string> events;
  TestPlatform platform;
  static ViewFactory root;
  root = [&] {
    View target = Text("editor").With(huxerui::Frame{100, 100});
    auto file = FileDropTarget::Accepts();
    auto content = ContentDropTarget::Accepts({.formats = {.text = true}});
    if (prefer_files) target = std::move(target).With(content, file);
    else target = std::move(target).With(file, content);
    return std::move(target)
        .On<FileDropEvents::Exited>([&](const auto&, const auto&) { events.emplace_back("files exited"); })
        .On<ContentDropEvents::Exited>([&](const auto&, const auto&) { events.emplace_back("content exited"); })
        .On<FileDropEvents::Dropped>([&](const auto&, const auto&) { events.emplace_back("files"); })
        .On<ContentDropEvents::Dropped>([&](const auto& items, const auto& event) {
          REQUIRE(items.size() == 1);
          CHECK(items.front().text == "title");
          CHECK_FALSE(items.front().html);
          CHECK(event.window_position == drop_point);
          events.emplace_back("content");
        });
  };
  UiWindow runtime{[] { return root(); }, platform};
  MountDropApp(runtime);
  auto& window = runtime.CoreRuntime();
  detail::DropFormats formats{has_files, [=](const TransferFormats& requested) { return has_text && requested.text; }};
  REQUIRE(window.HandleExternalDragEntered(1, {}, drop_point, formats) == accepted);
  REQUIRE(window.HandleExternalDragMoved(1, {}, drop_point, formats) == accepted);
  CHECK(files.starts + reads == 0);
  const auto content = [&](TransferFormats requested) {
    ++reads;
    CHECK(requested == TransferFormats{.text = true});
    return detail::TransferResult(IoResult<std::vector<TransferItem>>(
        std::vector<TransferItem>{{.text = "title", .html = "<b>title</b>"}}));
  };
  REQUIRE(window.HandleExternalDrop(1, {}, drop_point, files.Source(), content, formats) == accepted);
  CHECK_FALSE(window.HandleExternalDrop(1, {}, drop_point, files.Source(), content, formats));
  CHECK(files.starts == int(file_wins));
  CHECK(reads == int(accepted && !file_wins));
  if (file_wins) files.Complete();
  REQUIRE(events.size() == std::size_t(accepted));
  platform.RunPlatformModuleTasks();
  if (accepted) {
    REQUIRE(events.size() == 2);
    CHECK(events[0] == (file_wins ? "files exited" : "content exited"));
    CHECK(events[1] == (file_wins ? "files" : "content"));
  } else {
    CHECK(events.empty());
  }
  root = {};
}

TEST_CASE("Content drops freeze the selection, reject partial batches and never retry after capture") {
  enum class Outcome { Success, Unmount, Failure, Partial, Multiple, Rejected, FilesOnly };
  const auto outcome = GENERATE(Outcome::Success, Outcome::Unmount, Outcome::Failure, Outcome::Partial,
                                Outcome::Multiple, Outcome::Rejected, Outcome::FilesOnly);
  State<bool> visible;
  State<bool> changed;
  TestPlatform platform;
  ManualFileDrop files;
  int reads = 0;
  int delivered = 0;
  int failed = 0;
  static ViewFactory root;
  root = [&] {
    visible = UseState(true);
    changed = UseState(false);
    View child = Text("child").With(huxerui::Frame{100, 100});
    if (visible) {
      auto target = ContentDropTarget::Accepts(
          {.formats = {.text = !changed, .html = bool(changed)}, .allows_multiple = false},
          [&](const auto&) { return outcome != Outcome::Rejected; });
      child = std::move(child).With(target)
          .On<ContentDropEvents::Dropped>([&](const auto& items, const auto&) {
            REQUIRE(items.size() == 1);
            CHECK(items[0].text == "selected");
            ++delivered;
          })
          .On<ContentDropEvents::Failed>([&](const auto&, const auto&) { ++failed; });
    }
    return Column {
      std::move(child),
    }.With(FileDropTarget::Accepts());
  };
  UiWindow runtime{[] { return root(); }, platform};
  MountDropApp(runtime);
  auto& window = runtime.CoreRuntime();
  detail::DropFormats formats{true, [](const TransferFormats& requested) { return requested.text; }};
  REQUIRE(window.HandleExternalDragEntered(1, {}, drop_point, formats));
  if (outcome == Outcome::FilesOnly) formats.content = {};
  const auto content = [&](TransferFormats) {
    ++reads;
    std::vector<TransferItem> items{{.text = "selected"}};
    if (outcome == Outcome::Multiple) items.push_back({.text = "other"});
    if (outcome == Outcome::Partial) items[0] = {.uri = Uri("https://example.org")};
    if (outcome == Outcome::Failure) {
      return detail::TransferResult(detail::TransferFailure<std::vector<TransferItem>>(IoErrorCode::Io));
    }
    return detail::TransferResult(IoResult<std::vector<TransferItem>>(std::move(items)));
  };
  REQUIRE(window.HandleExternalDrop(1, {}, drop_point, files.Source(), content, formats));
  const bool parent = outcome == Outcome::Rejected || outcome == Outcome::FilesOnly;
  CHECK(files.starts == int(parent));
  CHECK(reads == int(!parent));
  if (parent) files.Complete();
  visible = outcome != Outcome::Unmount;
  changed = true;
  runtime.BuildFrame();
  platform.RunPlatformModuleTasks();
  CHECK(delivered == int(outcome == Outcome::Success));
  CHECK(failed == int(outcome == Outcome::Failure || outcome == Outcome::Multiple || outcome == Outcome::Partial));
  root = {};
}

TEST_CASE("Content drops retain ordered alternatives and cancel an in-flight read on removal") {
  const bool unmount = GENERATE(false, true);
  using Batch = IoResult<std::vector<TransferItem>>;
  std::optional<CallbackCompletion<Batch>> pending;
  int cancellations = 0;
  int deliveries = 0;
  State<bool> mounted;
  static ViewFactory root;
  root = [&] {
    mounted = UseState(true);
    if (!mounted) return View{};
    return Text("Target")
        .With(
            huxerui::Frame{100, 100},
            ContentDropTarget::Accepts({.formats = {.uri = true, .custom_mime_types = {"Application/X-Note"}}})
        )
        .On<ContentDropEvents::Dropped>([&](const auto& items, const auto&) {
          ++deliveries;
          REQUIRE(items.size() == 2);
          CHECK(items[0].uri == Uri("https://example.org"));
          CHECK(items[1].custom_formats.at("application/x-note") == Bytes{std::byte{0}, std::byte{255}});
        })
        .On<ContentDropEvents::Failed>([](const auto&, const auto&) { FAIL("Unexpected content failure"); });
  };
  TestPlatform platform;
  UiWindow runtime{[] { return root(); }, platform};
  MountDropApp(runtime);
  auto& window = runtime.CoreRuntime();
  detail::DropFormats formats{false, [](const TransferFormats& requested) {
    return requested.uri && requested.custom_mime_types == std::vector<std::string>{"application/x-note"};
  }};
  const auto capture = [&](TransferFormats) {
    return AwaitCallback<Batch>([&](auto completion) {
      pending = completion;
      return [&] { ++cancellations; };
    });
  };
  REQUIRE(window.HandleExternalDragEntered(1, {.item_count = 2}, drop_point, formats));
  REQUIRE(window.HandleExternalDrop(1, {.item_count = 2}, drop_point, {}, capture, formats));
  platform.RunPlatformModuleTasks();
  REQUIRE(pending);
  if (unmount) {
    mounted = false;
    runtime.BuildFrame();
    platform.RunPlatformModuleTasks();
    mounted = true;
    runtime.BuildFrame();
  }
  CHECK(cancellations == int(unmount));
  pending->Complete(Batch(std::vector<TransferItem>{
      {.uri = Uri("https://example.org")},
      {.custom_formats = {{"application/x-note", Bytes{std::byte{0}, std::byte{255}}}}},
  }));
  platform.RunPlatformModuleTasks();
  CHECK(deliveries == int(!unmount));
  root = {};
}

TEST_CASE("A URI list resolves once against the original file and link targets") {
  const bool links = GENERATE(true, false);
  static int files;
  static int content;
  files = content = 0;
  TestPlatform platform;
  UiWindow runtime{[] {
    return Text("target")
        .With(huxerui::Frame{100, 100}, FileDropTarget::Accepts(),
              ContentDropTarget::Accepts({.formats = {.uri = true}}))
        .On<FileDropEvents::Dropped>([](const auto&, const auto&) { ++files; })
        .On<ContentDropEvents::Dropped>([](const auto&, const auto&) { ++content; });
  }, platform};
  MountDropApp(runtime);
  auto& window = runtime.CoreRuntime();
  int resolves = 0;
  detail::DropFormats formats{true, [](const TransferFormats& requested) { return requested.uri; }};
  REQUIRE(window.HandleExternalDragEntered(1, {}, drop_point, formats));
  formats.resolve = [&](bool allow_files) {
    CHECK(allow_files);
    ++resolves;
    detail::DropResult result = IoResult<std::vector<FileReference>>(std::vector<FileReference>{DroppedFile()});
    if (links) result = IoResult<std::vector<TransferItem>>(std::vector<TransferItem>{{.uri = Uri("https://a.test")}});
    return detail::TransferResult(std::move(result));
  };
  ManualFileDrop input;
  REQUIRE(window.HandleExternalDrop(1, {}, drop_point, input.Source(), [](TransferFormats) {
    return detail::TransferResult(detail::TransferFailure<std::vector<TransferItem>>(IoErrorCode::Io));
  }, formats));
  platform.RunPlatformModuleTasks();
  CHECK(resolves == 1);
  CHECK(input.starts == 0);
  CHECK(files == int(!links));
  CHECK(content == int(links));
}

TEST_CASE("File drags retain pathless references and never read them to obtain local paths") {
  auto access = std::make_shared<DroppedFileBackend>();
  const auto folder = DroppedFile("project", {}, FileType::Directory, access);
  const auto file = DroppedFile("draft.txt", "text/plain", FileType::File, access);
  REQUIRE_NOTHROW(DragSource::FromFiles({folder, file}));
  const detail::DragOffer files{std::vector<FileReference>{folder, file}};
  REQUIRE_FALSE(files.LocalPaths());
  REQUIRE(access->reads == 0);
}

TEST_CASE("File drop validates entry types and file filters before mounting") {
  for (const auto& extension : std::vector<std::string>{"", ".png", "*.png", "a/b", "a\\b", "a;b", "a?b",
                                                      std::string("a\0b", 3)}) {
    REQUIRE_THROWS_AS(FileDropTarget::Accepts({.extensions = {extension}}), std::invalid_argument);
  }
  for (const auto* mime : {"image", "/png", "image/", "image/png;x=y", "*/png", "im*age/png", "im*age/*"}) {
    REQUIRE_THROWS_AS(FileDropTarget::Accepts({.content_types = {mime}}), std::invalid_argument);
  }
  REQUIRE_NOTHROW(FileDropTarget::Accepts({.extensions = {"tar.gz"}, .content_types = {"IMAGE/*", "*/*"}}));
  REQUIRE_THROWS_AS(FileDropTarget::Accepts({.entry_type = FileType::Other}), std::invalid_argument);
  REQUIRE_THROWS_AS(FileDropTarget::Accepts({.extensions = {"md"}, .entry_type = FileType::Directory}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(FileDropTarget::Accepts({.content_types = {"*/*"}, .entry_type = FileType::Directory},
                                            [](const ExternalDropOffer&) { return true; }),
                    std::invalid_argument);
}

TEST_CASE_METHOD(FileDropFixture, "File drop final filters use suffix or MIME matching and reject whole batches") {
  FileDropOptions options{.extensions = {"tar.gz"}, .content_types = {"image/*"}};
  std::vector<FileReference> files;
  std::optional<IoErrorCode> error;
  SECTION("compound suffix ignores case") { files = {DroppedFile("ARCHIVE.TAR.GZ", {})}; }
  SECTION("long file names retain their storage") { files = {DroppedFile(std::string(256, 'a') + ".TAR.GZ", {})}; }
  SECTION("MIME matching ignores case") { files = {DroppedFile("image", "IMAGE/PNG")}; }
  SECTION("mixed eligibility rejects the complete batch") {
    files = {DroppedFile(), DroppedFile("notes.txt", "text/plain")};
    error = IoErrorCode::Unsupported;
  }
  SECTION("a suffix needs its leading separator") {
    files = {DroppedFile("tar.gz", {})};
    error = IoErrorCode::Unsupported;
  }
  SECTION("unknown metadata cannot satisfy a specific filter") {
    files = {DroppedFile("unknown", {})};
    error = IoErrorCode::Unsupported;
  }
  SECTION("empty batch is rejected without filters") {
    options = {};
    error = IoErrorCode::Unsupported;
  }
  SECTION("directories are not ordinary files") {
    options = {};
    files = {DroppedFile("folder", {}, FileType::Directory)};
    error = IoErrorCode::IsDirectory;
  }
  SECTION("a directory counts as one entry") {
    options = {.allows_multiple = false, .entry_type = FileType::Directory};
    files = {DroppedFile("项目", {}, FileType::Directory)};
  }
  SECTION("directory-only targets reject a mixed batch") {
    options = {.entry_type = FileType::Directory};
    files = {DroppedFile("folder", {}, FileType::Directory), DroppedFile()};
    error = IoErrorCode::NotDirectory;
  }
  SECTION("mixed targets apply suffix and MIME filters only to ordinary files") {
    options.entry_type = std::nullopt;
    files = {DroppedFile("folder", {}, FileType::Directory), DroppedFile("archive.tar.gz", {}), DroppedFile()};
  }
  SECTION("one mismatched file also rejects the directory") {
    options.entry_type = std::nullopt;
    files = {DroppedFile("folder", {}, FileType::Directory), DroppedFile("notes.txt", "text/plain")};
    error = IoErrorCode::Unsupported;
  }
  SECTION("single-entry targets reject a file and directory together") {
    options = {.allows_multiple = false, .entry_type = std::nullopt};
    files = {DroppedFile(), DroppedFile("folder", {}, FileType::Directory)};
    error = IoErrorCode::Unsupported;
  }
  SECTION("unrestricted entry type still excludes other kinds") {
    options = {.entry_type = std::nullopt};
    files = {DroppedFile("pipe", {}, FileType::Other)};
    error = IoErrorCode::Unsupported;
  }
  SECTION("single-file policy rejects the complete multiple-file batch") {
    options = {.allows_multiple = false};
    files = {DroppedFile(), DroppedFile()};
    error = IoErrorCode::Unsupported;
  }
  SECTION("unrestricted MIME wildcard accepts unknown metadata") {
    options = {.content_types = {"*/*"}};
    files = {DroppedFile("unknown", {})};
  }

  TestPlatform platform;
  ManualFileDrop source;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  file_drop_options = std::move(options);
  runtime.BuildFrame();
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source.Source()));
  source.Complete(files);
  platform.RunPlatformModuleTasks();
  if (error) {
    REQUIRE(received_error.has_value());
    REQUIRE(received_error->code == *error);
    REQUIRE(received_files.empty());
    REQUIRE(file_drop_events.back() == "failed");
  } else {
    REQUIRE_FALSE(received_error.has_value());
    REQUIRE(received_files.size() == files.size());
    for (std::size_t index = 0; index < files.size(); ++index) {
      REQUIRE(received_files[index].Name() == files[index].Name());
      REQUIRE(received_files[index].Type() == files[index].Type());
    }
    REQUIRE(file_drop_events.back() == "dropped 0");
  }
}

TEST_CASE_METHOD(FileDropFixture, "File drop offers retain unknown metadata and enforce known count") {
  TestPlatform platform;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  file_drop_options = FileDropOptions{.content_types = {"image/*"}, .allows_multiple = false};
  runtime.BuildFrame();
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDragMoved(1, {.item_count = 2}, drop_point));
  REQUIRE(file_drop_events == std::vector<std::string>{"entered", "exited"});
  REQUIRE(runtime.CoreRuntime().HandleExternalDragMoved(1, {.item_count = 1}, drop_point));
  runtime.CoreRuntime().HandleExternalDragExited(1);
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDragMoved(1, {}, drop_point));
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDragEntered(0, {}, drop_point));
}

TEST_CASE_METHOD(FileDropFixture, "File drop separates hover from deferred successful delivery") {
  TestPlatform platform;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  auto access = std::make_shared<DroppedFileBackend>();
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  const detail::FileDropPreparation source{[access](detail::FileDropCompletion completion) {
    completion(IoResult<std::vector<FileReference>>({DroppedFile("photo.png", "image/png", FileType::File, access)}));
    return std::function<void()>{};
  }};
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source));
  REQUIRE(file_drop_events == std::vector<std::string>{"entered", "moved", "exited"});
  REQUIRE(received_files.empty());
  platform.RunPlatformModuleTasks();
  REQUIRE(file_drop_events.back() == "dropped 0");
  REQUIRE(received_files.size() == 1);
  REQUIRE(received_position->position == Point{25.0F, 40.0F});
  REQUIRE(received_position->window_position == drop_point);
  REQUIRE(access->reads == 0);
  REQUIRE_FALSE(received_files.front().CanWrite());
}

TEST_CASE_METHOD(FileDropFixture, "File drop final rejection delivers failure without a partial batch") {
  TestPlatform platform;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  file_drop_options = FileDropOptions{.extensions = {"png"}};
  runtime.BuildFrame();
  ManualFileDrop source;
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source.Source()));
  source.Complete({DroppedFile(), DroppedFile("notes.txt", "text/plain")});
  platform.RunPlatformModuleTasks();
  REQUIRE(received_files.empty());
  REQUIRE(received_error->code == IoErrorCode::Unsupported);
  REQUIRE(file_drop_events.back() == "failed");
  source.Complete();
  platform.RunPlatformModuleTasks();
  REQUIRE(received_files.empty());
}

TEST_CASE_METHOD(FileDropFixture, "File drop freezes acceptance and position but uses compatible current handlers") {
  TestPlatform platform;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  file_drop_translation = Point{10.0F, 5.0F};
  file_drop_options = FileDropOptions{.extensions = {"png"}};
  runtime.BuildFrame();
  ManualFileDrop source;
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source.Source()));
  file_drop_handler = 1;
  file_drop_options = FileDropOptions{.entry_type = FileType::Directory};
  file_drop_translation = Point{40.0F, 15.0F};
  file_drop_enabled = false;
  runtime.BuildFrame();
  source.Complete();
  platform.RunPlatformModuleTasks();
  REQUIRE(file_drop_events.back() == "dropped 1");
  REQUIRE(received_position->position == Point{15.0F, 35.0F});
  REQUIRE(source.cancellations == 0);
}

TEST_CASE_METHOD(FileDropFixture, "File drop cancels removed targets and ignores late completion") {
  TestPlatform platform;
  ManualFileDrop source;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source.Source()));
  file_drop_present = false;
  runtime.BuildFrame();
  REQUIRE(source.cancellations == 1);
  file_drop_present = true;
  runtime.BuildFrame();
  source.Complete();
  platform.RunPlatformModuleTasks();
  REQUIRE(received_files.empty());
}

TEST_CASE_METHOD(FileDropFixture, "File drop teardown cancels preparation and discards already queued completion") {
  TestPlatform platform;
  ManualFileDrop source;
  {
    UiWindow runtime{FileDropApp, platform};
    MountDropApp(runtime);
    REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
    REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source.Source()));
    source.Complete();
  }
  REQUIRE(source.cancellations == 1);
  platform.RunPlatformModuleTasks();
  REQUIRE(received_files.empty());
}

TEST_CASE_METHOD(FileDropFixture, "File drop concurrent pending deliveries do not affect newer hover") {
  TestPlatform platform;
  ManualFileDrop first;
  ManualFileDrop second;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, first.Source()));
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(2, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(2, {}, drop_point, second.Source()));
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(3, {}, drop_point));
  runtime.CoreRuntime().HandleExternalDragExited(2);
  second.Complete({DroppedFile("second.png")});
  first.Complete({DroppedFile("first.png")});
  platform.RunPlatformModuleTasks();
  REQUIRE(received_files.size() == 2);
  REQUIRE(received_files[0].Name() == "second.png");
  REQUIRE(received_files[1].Name() == "first.png");
  REQUIRE(runtime.CoreRuntime().HandleExternalDragMoved(3, {}, drop_point));
  runtime.CoreRuntime().HandleExternalDragExited(3);
  REQUIRE(file_drop_events.back() == "exited");
}

TEST_CASE_METHOD(FileDropFixture, "File drop preparation may complete off the UiWindow thread") {
#if defined(__EMSCRIPTEN__)
  SKIP("HuxerUI Web has no worker-thread execution capability");
#endif
  std::vector<std::function<void()>> queued;
  TestPlatform platform{[&queued](auto task) { queued.push_back(std::move(task)); }};
  ManualFileDrop source;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  while (!queued.empty()) {
    auto batch = std::move(queued);
    queued.clear();
    for (auto& callback : batch) callback();
  }
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, source.Source()));
  std::thread worker([&source] { source.Complete(); });
  worker.join();
  REQUIRE(received_files.empty());
  REQUIRE(queued.size() == 1);
  queued.front()();
  REQUIRE(received_files.size() == 1);
}

TEST_CASE_METHOD(FileDropFixture, "File drop nested targets fall back and update stationary hover") {
  file_drop_nested = true;
  file_drop_child_accepts = false;
  TestPlatform platform;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, {30.0F, 30.0F}));
  REQUIRE(file_drop_events.back() == "parent entered");
  file_drop_child_accepts = true;
  runtime.BuildFrame();
  REQUIRE(file_drop_events == std::vector<std::string>{"parent entered", "parent exited", "entered"});
  file_drop_enabled = false;
  runtime.BuildFrame();
  REQUIRE(file_drop_events.back() == "parent entered");
}

TEST_CASE_METHOD(FileDropFixture, "File drop handler and predicate exceptions quarantine hover") {
  TestPlatform platform;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  SECTION("predicate") {
    file_drop_throw_predicate = true;
    REQUIRE_THROWS(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
    REQUIRE(file_drop_events.empty());
  }
  SECTION("entered and cleanup") {
    file_drop_throw_entered = true;
    file_drop_throw_exited = true;
    REQUIRE_THROWS_WITH(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point), "test entered failure");
    REQUIRE(file_drop_events == std::vector<std::string>{"entered", "exited"});
  }
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDragMoved(1, {}, drop_point));
}

TEST_CASE_METHOD(FileDropFixture, "File drop rejects invalid coordinates and does not start unaccepted sources") {
  TestPlatform platform;
  ManualFileDrop source;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  REQUIRE_FALSE(
      runtime.CoreRuntime().HandleExternalDragEntered(1, {}, {std::numeric_limits<float>::quiet_NaN(), 0.0F}));
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDrop(1, {}, {240.0F, 140.0F}, source.Source()));
  REQUIRE(source.starts == 0);
  REQUIRE(file_drop_events.empty());
}

TEST_CASE_METHOD(FileDropFixture, "File drop auto-scroll follows the clipped route and stops on exit") {
  static std::optional<ScrollController> scroll;
  scroll.reset();
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    scroll = UseScrollController();
    return ScrollView {
      Text("Files").With(huxerui::Frame{100.0F, 300.0F}, FileDropTarget::Accepts()),
    }.Controller(*scroll).With(huxerui::Frame{100.0F, 100.0F});
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, {50.0F, 110.0F}));
  REQUIRE(runtime.CoreRuntime().HandleExternalDragMoved(1, {}, {50.0F, 96.0F}));
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(scroll->Offset() > 0.0F);
  runtime.CoreRuntime().HandleExternalDragExited(1);
  const float offset = scroll->Offset();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(scroll->Offset() == offset);
}

TEST_CASE_METHOD(FileDropFixture, "File drop reports preparation exceptions and accepts subsequent drops") {
  TestPlatform platform;
  ManualFileDrop next;
  UiWindow runtime{FileDropApp, platform};
  MountDropApp(runtime);
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(1, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(1, {}, drop_point, [](auto) -> std::function<void()> {
    throw std::runtime_error("test preparation failure");
  }));
  REQUIRE_FALSE(received_error.has_value());
  platform.RunPlatformModuleTasks();
  REQUIRE(received_error->code == IoErrorCode::Io);
  REQUIRE(runtime.CoreRuntime().HandleExternalDragEntered(2, {}, drop_point));
  REQUIRE(runtime.CoreRuntime().HandleExternalDrop(2, {}, drop_point, next.Source()));
  next.Complete();
  next.Complete();
  platform.RunPlatformModuleTasks();
  REQUIRE(received_files.size() == 1);
}

} // namespace huxerui::test
