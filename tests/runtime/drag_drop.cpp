#include "runtime_test_support.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "runtime/gesture_internal.h"

namespace huxerui::test {
namespace {

class DragTestPlatform final : public TestPlatform {
public:
  void Attach(huxerui::Runtime& runtime, ViewFactory content) {
    InitializeWindow(runtime, std::move(content), {});
    SetWindowMetrics({.viewport = {160.0F, 80.0F}});
    BuildFrame();
  }

  bool BeginApplicationDrag(std::shared_ptr<detail::WindowDrag> operation) override {
    if (!accept_transport) return false;
    drag = std::move(operation);
    return true;
  }

  void StartMouseDrag() {
    HandlePointerEvent({PointerEventType::Down, 7, {12.0F, 22.0F}, PointerDeviceKind::Mouse,
                        PointerButton::Primary, PointerButton::Primary});
    HandlePointerEvent({PointerEventType::Move, 7, {39.0F, 22.0F}, PointerDeviceKind::Mouse,
                        PointerButton::None, PointerButton::Primary});
  }

  void Detach() { huxerui::UiWindow::Retire(); }

  bool accept_transport = true;

  std::shared_ptr<detail::WindowDrag> drag;
};

std::vector<std::string> gesture_events;
bool drag_drop_completed = false;
State<std::string> drag_drop_payload;
State<bool> drop_target_accepts;
State<bool> drop_target_uses_string;
State<bool> drag_source_present;
State<bool> drop_target_present;
bool throw_on_drop_predicate = false;
bool throw_on_drop_entered = false;
std::optional<DropEvent> last_drop_event;
std::optional<ScrollController> drag_drop_scroll;

struct MoveOnlyDropPredicate {
  MoveOnlyDropPredicate() = default;
  MoveOnlyDropPredicate(const MoveOnlyDropPredicate&) = delete;
  MoveOnlyDropPredicate(MoveOnlyDropPredicate&&) = default;

  bool operator()(const std::string&) const {
    return true;
  }
};

template <class Predicate>
concept AcceptsStringDropPredicate = requires(Predicate predicate) {
  DropTarget::Accepts<std::string>(std::move(predicate));
};

static_assert(!AcceptsStringDropPredicate<MoveOnlyDropPredicate>);

View DragDropApp() {
  return Row {
    Text("source")
        .With(huxerui::Frame{80.0F, 60.0F}, DragSource(std::string{"document"}))
        .On<DragSourceEvents::Started>([](const DragEvent&) { gesture_events.emplace_back("source started"); })
        .On<DragSourceEvents::Changed>([](const DragEvent&) { gesture_events.emplace_back("source changed"); })
        .On<DragSourceEvents::Ended>([](const DragDropResult& result) {
          drag_drop_completed = result.dropped;
          gesture_events.emplace_back("source ended");
        })
        .On<DragSourceEvents::Canceled>([](const DragEvent&) { gesture_events.emplace_back("source canceled"); }),
    Text("target")
        .With(huxerui::Frame{80.0F, 60.0F}, DropTarget::Accepts<std::string>())
        .On<DropEvents<std::string>::Entered>([](const std::string& payload, const DropEvent&) {
          gesture_events.emplace_back("entered " + payload);
        })
        .On<DropEvents<std::string>::Moved>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("moved");
        })
        .On<DropEvents<std::string>::Exited>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("exited");
        })
        .On<DropEvents<std::string>::Dropped>([](const std::string& payload, const DropEvent&) {
          gesture_events.emplace_back("dropped " + payload);
        }),
  };
}

View DragDropPreviewApp() {
  return Row {
    Text("source")
        .With(
            huxerui::Frame{80.0F, 60.0F},
            DragSource(std::string{"document"}, [] {
              return Text("drag preview")
                  .With(DropTarget::Accepts<std::string>())
                  .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
                    gesture_events.emplace_back("preview entered");
                  });
            })
        ),
    Text("target")
        .With(huxerui::Frame{80.0F, 60.0F}, DropTarget::Accepts<std::string>())
        .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("target entered");
        }),
  };
}

View SnapshotDragDropApp() {
  auto payload = UseState(std::string{"original"});
  drag_drop_payload = payload;
  return Row {
    Text("source").With(huxerui::Frame{80.0F, 60.0F}, DragSource(payload.Get())),
    Text("target")
        .With(huxerui::Frame{80.0F, 60.0F}, DropTarget::Accepts<std::string>())
        .On<DropEvents<std::string>::Dropped>([](const std::string& value, const DropEvent& event) {
          gesture_events.push_back(value);
          last_drop_event = event;
        }),
  };
}

View NestedDropTargetApp() {
  return Column {
    Text("inner")
        .With(
            huxerui::Frame{100.0F, 60.0F},
            DropTarget::Accepts<std::string>([](const std::string&) { return false; })
        ),
  }.With(huxerui::Frame{100.0F, 60.0F}, DropTarget::Accepts<std::string>())
      .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
        gesture_events.emplace_back("ancestor entered");
      });
}

View NestedDropTargetRoot() {
  return Row {
    Text("source").With(huxerui::Frame{80.0F, 60.0F}, DragSource(std::string{"payload"})),
    NestedDropTargetApp(),
  };
}

View AutoScrollDragDropApp() {
  auto scroll = UseScrollController();
  drag_drop_scroll = scroll;
  return Row {
    Text("source").With(huxerui::Frame{60.0F, 100.0F}, DragSource(std::string{"payload"})),
    ScrollView {
      Text("scroll target").With(
          huxerui::Frame{100.0F, 300.0F},
          DropTarget::Accepts<std::string>()
      ),
    }.Controller(scroll).With(huxerui::Frame{100.0F, 100.0F}),
  };
}

View WrongTypeDragDropApp() {
  return Row {
    Text("source")
        .With(huxerui::Frame{80.0F, 60.0F}, DragSource(7))
        .On<DragSourceEvents::Ended>([](const DragDropResult& result) {
          drag_drop_completed = result.dropped;
          gesture_events.emplace_back("ended");
        }),
    Text("target")
        .With(huxerui::Frame{80.0F, 60.0F}, DropTarget::Accepts<std::string>())
        .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("entered");
        }),
  };
}

View UpdatingDropTargetApp() {
  auto accepts = UseState(true);
  drop_target_accepts = accepts;
  return Row {
    Text("source").With(huxerui::Frame{80.0F, 60.0F}, DragSource(std::string{"payload"})),
    Text("target")
        .With(
            huxerui::Frame{80.0F, 60.0F},
            DropTarget::Accepts<std::string>([accepted = accepts.Get()](const std::string&) { return accepted; })
        )
        .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("entered");
        })
        .On<DropEvents<std::string>::Exited>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("exited");
        }),
  };
}

View RetypedDropTargetApp() {
  auto uses_string = UseState(true);
  drop_target_uses_string = uses_string;
  View target = Text("target")
                    .With(huxerui::Frame{80.0F, 60.0F})
                    .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
                      gesture_events.emplace_back("string entered");
                    })
                    .On<DropEvents<std::string>::Exited>([](const std::string& value, const DropEvent&) {
                      gesture_events.emplace_back("string exited " + value);
                    })
                    .On<DropEvents<int>::Exited>([](const int&, const DropEvent&) {
                      gesture_events.emplace_back("int exited");
                    });
  target = uses_string.Get() ? std::move(target).With(DropTarget::Accepts<std::string>())
                             : std::move(target).With(DropTarget::Accepts<int>());
  return Row {
    Text("source").With(huxerui::Frame{80.0F, 60.0F}, DragSource(std::string{"payload"})),
    std::move(target),
  };
}

View TransformedDragPreviewApp() {
  return Text("scaled source").With(
      huxerui::Frame{80.0F, 60.0F},
      Scale{2.0F, huxerui::TransformOrigin{0.0F, 0.0F}},
      DragSource(std::string{"payload"}, [] { return Text("transformed preview"); })
  );
}

View DragDropLifecycleApp() {
  auto source_present = UseState(true);
  auto target_present = UseState(true);
  drag_source_present = source_present;
  drop_target_present = target_present;

  View source = Text("source placeholder").With(huxerui::Frame{80.0F, 60.0F});
  if (source_present.Get()) {
    source = Text("source")
                 .With(
                     huxerui::Frame{80.0F, 60.0F},
                     DragSource(std::string{"payload"}, [] { return Text("lifecycle preview"); })
                 )
                 .On<DragSourceEvents::Started>([](const DragEvent&) {
                   gesture_events.emplace_back("source started");
                 })
                 .On<DragSourceEvents::Ended>([](const DragDropResult& result) {
                   drag_drop_completed = result.dropped;
                   gesture_events.emplace_back("source ended");
                 })
                 .On<DragSourceEvents::Canceled>([](const DragEvent&) {
                   gesture_events.emplace_back("source canceled");
                 });
  }

  View target = Text("target placeholder").With(huxerui::Frame{80.0F, 60.0F});
  if (target_present.Get()) {
    target = Text("target")
                 .With(huxerui::Frame{80.0F, 60.0F}, DropTarget::Accepts<std::string>())
                 .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
                   gesture_events.emplace_back("target entered");
                 })
                 .On<DropEvents<std::string>::Exited>([](const std::string&, const DropEvent&) {
                   gesture_events.emplace_back("target exited");
                 });
  }

  return Row {
    std::move(source),
    std::move(target),
  };
}

View ThrowingDragDropApp() {
  return Row {
    Text("source")
        .With(
            huxerui::Frame{80.0F, 60.0F},
            DragSource(std::string{"payload"}, [] { return Text("throwing preview"); })
        )
        .On<DragSourceEvents::Started>([](const DragEvent&) {
          gesture_events.emplace_back("source started");
        })
        .On<DragSourceEvents::Canceled>([](const DragEvent&) {
          gesture_events.emplace_back("source canceled");
        }),
    Text("target")
        .With(
            huxerui::Frame{80.0F, 60.0F},
            DropTarget::Accepts<std::string>([](const std::string&) {
              if (throw_on_drop_predicate) {
                throw std::runtime_error("drop predicate failed");
              }
              return true;
            })
        )
        .On<DropEvents<std::string>::Entered>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("target entered");
          if (throw_on_drop_entered) {
            throw std::runtime_error("drop entered failed");
          }
        })
        .On<DropEvents<std::string>::Exited>([](const std::string&, const DropEvent&) {
          gesture_events.emplace_back("target exited");
        }),
  };
}

void Pointer(UiWindow& runtime, PointerEventType type, std::int64_t pointer_id, Point position,
             PointerDeviceKind device = PointerDeviceKind::Mouse) {
  runtime.HandlePointerEvent({type, pointer_id, position, device});
}

void ResetGestureEvents() {
  gesture_events.clear();
  throw_on_drop_predicate = false;
  throw_on_drop_entered = false;
  drag_drop_completed = false;
  last_drop_event.reset();
  drag_drop_scroll.reset();
}

} // namespace

TEST_CASE("Content offers preserve the typed payload with and without native transport") {
  const bool host = GENERATE(true, false);
  const bool custom = GENERATE(true, false);
  DragTestPlatform source;
  source.accept_transport = host;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  RuntimeLifetime lifetime(application, source);
  TransferItem item{.text = "title", .uri = Uri("https://example.org")};
  int received = 0;
  source.Attach(source, [&] {
    if (custom) {
      return Text("source")
          .With(
              Frame{100, 60}, DragSource(42).OfferFiles({File("test")}).OfferContent(item), DropTarget::Accepts<int>()
          )
          .On<DropEvents<int>::Dropped>([&](int value, const auto&) { received += value; });
    }
    return Text("source")
        .With(Frame{100, 60}, DragSource::FromContent(item), DropTarget::Accepts<TransferItem>())
        .On<DropEvents<TransferItem>::Dropped>([&](const TransferItem& value, const auto&) {
          CHECK(value.text == item.text);
          CHECK(value.uri == item.uri);
          ++received;
        });
  });
  source.StartMouseDrag();
  if (host) {
    REQUIRE(source.drag);
    REQUIRE(source.drag->Offer()->Content());
    CHECK(source.drag->Offer()->Content()->text == item.text);
    CHECK_FALSE(source.drag->Offer()->LocalPaths());
    REQUIRE(source.drag->Drop(source, {30, 20}));
    source.drag->FinishCopy();
  } else {
    source.HandlePointerEvent({PointerEventType::Up, 7, {30, 20}, PointerDeviceKind::Mouse, PointerButton::Primary});
  }
  CHECK(received == (custom ? 42 : 1));
  source.Detach();
}

TEST_CASE("Content drag declarations reject invalid or reserved formats") {
  CHECK_THROWS_AS(DragSource::FromContent({}), std::invalid_argument);
  CHECK_THROWS_AS(DragSource(1).OfferContent({.uri = Uri("file:///tmp/test")}), std::invalid_argument);
  CHECK_THROWS_AS(DragSource::FromContent({.uri = Uri("content://test/data")}), std::invalid_argument);
  CHECK_THROWS_AS(ContentDropTarget::Accepts({.formats = {}}), std::invalid_argument);
  CHECK_THROWS_AS(ContentDropTarget::Accepts({.formats = {.custom_mime_types = {"text/uri-list"}}}),
                  std::invalid_argument);
  CHECK_THROWS_AS(ContentDropTarget::Accepts({.formats = {.custom_mime_types = {"a/b", "A/B"}}}),
                  std::invalid_argument);
}

TEST_CASE("Typed drag-and-drop preserves source and target lifecycle order") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 30, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 30, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 30, {120.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 30, {120.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{
                                "source started",
                                "source changed",
                                "entered document",
                                "dropped document",
                                "source ended",
                            });
  REQUIRE(drag_drop_completed);
}

TEST_CASE("File drag rejects empty batches and invalid promises at declaration") {
  REQUIRE_THROWS_AS(DragSource::FromFiles(std::vector<File>{}), std::invalid_argument);
  REQUIRE_THROWS_AS(DragSource(1).OfferFiles(std::vector<FileReference>{}), std::invalid_argument);
  REQUIRE_THROWS_AS(DragSource::FromFiles(std::vector<FilePromise>{}), std::invalid_argument);
  FilePromise promise{.name = "file.txt", .mime_type = "text/plain", .write = {}};
  REQUIRE_THROWS_AS(DragSource::FromFiles({promise}), std::invalid_argument);
  promise.write = [](File) -> Task<IoResult<void>> { co_return IoResult<void>::Success(); };
  for (const auto& name : {"", ".", "..", "../name", "a/b", "a\\b", "C:other"}) {
    promise.name = name;
    REQUIRE_THROWS_AS(DragSource(1).OfferFiles({promise}), std::invalid_argument);
  }
  promise.name = "说明.txt";
  for (const auto& mime : {"unknown", "image/*", "a/b/c"}) {
    promise.mime_type = mime;
    REQUIRE_THROWS_AS(DragSource::FromFiles({promise}), std::invalid_argument);
  }
}

TEST_CASE("File drag distinguishes typed delivery, external copy, rejection and cancellation") {
  DragTestPlatform source;
  DragTestPlatform target;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  RuntimeLifetime lifetime(application, source);
  std::vector<DragDropResult> results;
  int writes = 0;
  int canceled = 0;
  int received = 0;
  FilePromise promise{.name = "draft.txt", .mime_type = "text/plain", .write = [&](File) -> Task<IoResult<void>> {
    ++writes;
    co_return IoResult<void>::Success();
  }};
  target.Attach(source, [] {
    return Text("target").With(Frame{100.0F, 60.0F}, DropTarget::Accepts<int>().Scope(DragDropScope::Application));
  });
  source.Attach(source, [&] {
    return Text("source").With(Frame{100.0F, 60.0F}, DragSource(42).OfferFiles({promise}), DropTarget::Accepts<int>())
        .On<DropEvents<int>::Dropped>([&](int value, const auto&) { received = value; })
        .On<DragSourceEvents::Ended>([&](const auto& result) { results.push_back(result); })
        .On<DragSourceEvents::Canceled>([&](const auto&) { ++canceled; });
  });
  source.StartMouseDrag();
  REQUIRE(source.drag);
  REQUIRE(source.drag->Offer()->Promises()->front().name == "draft.txt");
  REQUIRE_FALSE(source.drag->Move(target, {16, 20}));
  REQUIRE_FALSE(source.drag->Drop(target, {16, 20}));
  SECTION("same window drop wins over a system copy result") {
    REQUIRE(source.drag->Drop(source, {16, 20}));
    source.drag->FinishCopy();
    REQUIRE(received == 42);
    REQUIRE(results.size() == 1);
    REQUIRE(results.front().dropped);
    REQUIRE_FALSE(results.front().dropped_externally);
  }
  SECTION("external acceptance is terminal") {
    source.drag->FinishCopy();
    source.drag->Finish(false, true);
    REQUIRE(results.size() == 1);
    REQUIRE(results.front().dropped);
    REQUIRE(results.front().dropped_externally);
    REQUIRE_FALSE(results.front().released_outside_application);
    REQUIRE(received == 0);
  }
  SECTION("unaccepted release") {
    source.drag->Finish(false);
    REQUIRE(results.size() == 1);
    REQUIRE_FALSE(results.front().dropped);
    REQUIRE_FALSE(results.front().dropped_externally);
  }
  SECTION("explicit cancellation") {
    source.drag->Finish(true);
    REQUIRE(canceled == 1);
    REQUIRE(results.empty());
  }
  REQUIRE(writes == 0);
  target.Detach();
  source.Detach();
}

TEST_CASE("File drag factory preserves exact vector type and falls back without host transport") {
  const bool host = GENERATE(false, true);
  DragTestPlatform source;
  source.accept_transport = host;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  RuntimeLifetime lifetime(application, source);
  const std::vector<File> files{File("folder"), File("file.txt")};
  std::vector<File> received;
  source.Attach(source, [&] {
    return Text("source").With(
        Frame{100.0F, 60.0F}, DragSource::FromFiles(files), DropTarget::Accepts<std::vector<File>>()
    )
        .On<DropEvents<std::vector<File>>::Dropped>([&](const auto& value, const auto&) { received = value; });
  });
  source.StartMouseDrag();
  if (host) {
    REQUIRE(source.drag);
    REQUIRE(source.drag->Offer()->LocalPaths() == files);
    REQUIRE(source.drag->Drop(source, {30, 20}));
    source.drag->FinishCopy();
  } else {
    REQUIRE_FALSE(source.drag);
    source.HandlePointerEvent({PointerEventType::Up, 7, {30, 20}, PointerDeviceKind::Mouse, PointerButton::Primary});
  }
  REQUIRE(received == files);
  source.Detach();
}

TEST_CASE("File drag lift takes over one pending or recognized touch and survives pointer cancellation") {
  const bool recognized = GENERATE(false, true);
  DragTestPlatform source;
  source.accept_transport = false;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  RuntimeLifetime lifetime(application, source);
  int starts = 0;
  int ends = 0;
  source.Attach(source, [&] {
    return Text("entry").With(Frame{100.0F, 60.0F}, DragSource::FromFiles({File("draft")}))
        .On<DragSourceEvents::Started>([&](const auto&) { ++starts; })
        .On<DragSourceEvents::Ended>([&](const auto&) { ++ends; });
  });
  source.HandlePointerEvent({PointerEventType::Down, 9, {20, 20}, PointerDeviceKind::Touch});
  if (recognized) source.HandlePointerEvent({PointerEventType::Move, 9, {40, 20}, PointerDeviceKind::Touch});
  auto lifted = detail::WindowDrag::Lift(source, 9);
  REQUIRE(lifted);
  REQUIRE_FALSE(detail::WindowDrag::Lift(source, 9));
  source.HandlePointerEvent({PointerEventType::Cancel, 9, {40, 20}, PointerDeviceKind::Touch});
  REQUIRE(lifted->Active());
  lifted->FinishCopy();
  REQUIRE(starts == 1);
  REQUIRE(ends == 1);
  source.Detach();
}

TEST_CASE("File promise coalesces reads, outlives its source and cleans only its own directory") {
  struct Platform final : TestPlatform {
    std::optional<AppDirectories> CreateAppDirectories() override {
      const File root(std::filesystem::temp_directory_path().u8string());
      return AppDirectories{std::nullopt, root, root, root};
    }
  } platform;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  RuntimeLifetime lifetime(application, platform);
  int calls = 0;
  std::vector<std::optional<File>> deliveries;
  enum class Outcome { Success, Exception, Failure, MissingFile };
  const auto outcome = GENERATE(Outcome::Success, Outcome::Exception, Outcome::Failure, Outcome::MissingFile);
  auto writer = std::make_shared<detail::FilePromiseWriter>(FilePromise{
      .name = "draft.txt",
      .mime_type = "text/plain",
      .write = [&](File file) -> Task<IoResult<void>> {
        ++calls;
        if (outcome == Outcome::Exception) throw std::runtime_error("export failed");
        if (outcome == Outcome::MissingFile) co_return IoResult<void>::Success();
        if (outcome == Outcome::Failure || !file.WriteString("hello")) {
          co_return IoResult<void>::Failure({IoErrorCode::Io, "write"});
        }
        co_return IoResult<void>::Success();
      },
  });
  auto receive = [&](std::optional<File> file) { deliveries.push_back(std::move(file)); };
  std::thread provider([&] { writer->Request(receive); });
  provider.join();
  writer->Request(receive);
  REQUIRE(calls == 0);
  platform.RunPlatformModuleTasks();
  writer->Request(receive);
  platform.RunPlatformModuleTasks();
  REQUIRE(calls == 1);
  REQUIRE(deliveries.size() == 3);
  REQUIRE(deliveries[0] == deliveries[1]);
  REQUIRE(deliveries[0] == deliveries[2]);
  REQUIRE(deliveries.front().has_value() == (outcome == Outcome::Success));
  if (outcome == Outcome::Success) {
    const auto file = *deliveries.front();
    REQUIRE(file.Name() == "draft.txt");
    REQUIRE(file.ReadString().Value() == "hello");
    writer.reset();
    REQUIRE_FALSE(file.Exists());
  }
}

TEST_CASE("File promise releases queued and suspended readers when the application retires") {
  const bool start = GENERATE(false, true);
  TestPlatform platform;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  int calls = 0;
  int failures = 0;
  std::shared_ptr<detail::FilePromiseWriter> writer;
  auto receive = [&](std::optional<File> result) { if (!result) ++failures; };
  {
    RuntimeLifetime lifetime(application, platform);
    writer = std::make_shared<detail::FilePromiseWriter>(FilePromise{
        .name = "delayed.txt",
        .write = [&](File) -> Task<IoResult<void>> {
          ++calls;
          co_await Delay(std::chrono::seconds(30));
          co_return IoResult<void>::Success();
        },
    });
    writer->Request(receive, File("first.txt"));
    writer->Request(receive, File("second.txt"));
    if (start) platform.RunPlatformModuleTasks();
    REQUIRE(calls == (start ? 2 : 0));
    REQUIRE(failures == 0);
  }
  REQUIRE(failures == 2);
  writer->Request(receive);
  platform.RunPlatformModuleTasks();
  REQUIRE(failures == 3);
}

TEST_CASE("Application-scoped drag routes typed events between live windows") {
  DragTestPlatform source;
  DragTestPlatform target;
  DragTestPlatform foreign;
  Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, source);
  detail::InternalAccess::InitializeRuntime(foreign, application);
  std::vector<std::string> events;
  int received = 0;
  DropEvent dropped;
  std::optional<DragDropResult> completed;
  auto receiver = [&](DragDropScope scope) {
    return [&, scope]() -> View {
      return Text("target").With(Frame{100.0F, 60.0F}, DropTarget::Accepts<int>().Scope(scope))
          .On<DropEvents<int>::Entered>([&](const int&, const DropEvent&) { events.emplace_back("entered"); })
          .On<DropEvents<int>::Exited>([&](const int&, const DropEvent&) { events.emplace_back("exited"); })
          .On<DropEvents<int>::Dropped>([&](const int& value, const DropEvent& drop) {
            events.emplace_back("dropped");
            received = value;
            dropped = drop;
          })
          .OnClick([&] { events.emplace_back("click"); });
    };
  };
  const bool opted_in = GENERATE(false, true);
  const auto scope = opted_in ? DragDropScope::Application : DragDropScope::Window;
  foreign.Attach(foreign, receiver(DragDropScope::Application));
  target.Attach(source, receiver(scope));
  source.Attach(source, [&] {
    return Text("source").With(Frame{100.0F, 60.0F}, DragSource(42).Scope(DragDropScope::Application))
        .On<DragSourceEvents::Started>([&](const DragEvent&) { events.emplace_back("started"); })
        .On<DragSourceEvents::Ended>([&](const DragDropResult& result) {
          completed = result;
          events.emplace_back("ended");
        })
        .On<DragSourceEvents::Canceled>([&](const DragEvent&) { events.emplace_back("canceled"); });
  });

  const auto start_drag = [&] {
    source.drag.reset();
    source.StartMouseDrag();
    REQUIRE(source.drag);
  };
  start_drag();
  REQUIRE_FALSE(source.drag->Move(foreign, {25.0F, 30.0F}));
  REQUIRE(events == std::vector<std::string>{"started"});
  REQUIRE(source.drag->Move(target, {20.0F, 30.0F}) == opted_in);
  REQUIRE(source.drag->Drop(target, {25.0F, 30.0F}) == opted_in);
  REQUIRE_FALSE(source.drag->Drop(target, {25.0F, 30.0F}));
  source.drag->Leave(target);
  source.drag->Finish(false);
  source.drag->Finish(true);
  REQUIRE(completed.has_value());
  REQUIRE(completed->dropped == opted_in);
  REQUIRE(completed->drag.window_position == Point{39.0F, 22.0F});
  if (opted_in) {
    REQUIRE(events == std::vector<std::string>{"started", "entered", "dropped", "ended"});
    REQUIRE(received == 42);
    REQUIRE(dropped.pointer_id == 7);
    REQUIRE(dropped.window_position == Point{25.0F, 30.0F});
    REQUIRE(dropped.position == Point{25.0F, 30.0F});

    events.clear();
    start_drag();
    REQUIRE(source.drag->Move(target, {20.0F, 30.0F}));
    source.drag->Finish(true);
    REQUIRE_FALSE(source.drag->Drop(target, {20.0F, 30.0F}));
    REQUIRE(events == std::vector<std::string>{"started", "entered", "exited", "canceled"});

    events.clear();
    start_drag();
    REQUIRE(source.drag->Move(target, {20.0F, 30.0F}));
    target.Detach();
    REQUIRE(source.drag->Active());
    REQUIRE_FALSE(source.drag->Drop(target, {20.0F, 30.0F}));
    source.drag->Finish(false);
    REQUIRE(events == std::vector<std::string>{"started", "entered", "ended"});
  } else {
    REQUIRE(events == std::vector<std::string>{"started", "ended"});
  }
  foreign.Detach();
  target.Detach();
  source.Detach();
}

TEST_CASE("Cancel exits the active drop target before canceling the source") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 31, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 31, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 31, {120.0F, 30.0F});
  Pointer(runtime, PointerEventType::Cancel, 31, {120.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{
                                "source started",
                                "source changed",
                                "entered document",
                                "exited",
                                "source canceled",
                            });
  REQUIRE_FALSE(drag_drop_completed);
}

TEST_CASE("DragSource snapshots its payload at pointer Down and reports target-local coordinates") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{SnapshotDragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 32, {20.0F, 30.0F});
  drag_drop_payload = "updated";
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Move, 32, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 32, {120.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 32, {120.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"original"});
  REQUIRE(last_drop_event.has_value());
  REQUIRE(last_drop_event->position == Point{40.0F, 30.0F});
  REQUIRE(last_drop_event->window_position == Point{120.0F, 30.0F});
}

TEST_CASE("A rejecting nested target falls back to a compatible ancestor") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{NestedDropTargetRoot, platform};
  runtime.SetWindowMetrics({.viewport = {180.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 33, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 33, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 33, {120.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"ancestor entered"});
}

TEST_CASE("Drag preview is a transient layer dismissed with the session") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DragDropPreviewApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 34, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 34, {40.0F, 30.0F});
  REQUIRE(ContainsText(runtime.BuildFrame(), "drag preview"));
  Pointer(runtime, PointerEventType::Move, 34, {120.0F, 30.0F});
  REQUIRE(gesture_events == std::vector<std::string>{"target entered"});

  Pointer(runtime, PointerEventType::Cancel, 34, {120.0F, 30.0F});
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "drag preview"));
}

TEST_CASE("A compatible target enables stationary edge auto-scroll through its ancestor route") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{AutoScrollDragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 35, {20.0F, 50.0F});
  Pointer(runtime, PointerEventType::Move, 35, {40.0F, 50.0F});
  Pointer(runtime, PointerEventType::Move, 35, {100.0F, 96.0F});
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();

  REQUIRE(drag_drop_scroll.has_value());
  REQUIRE(drag_drop_scroll->Offset() > 0.0F);
}

TEST_CASE("DropTarget requires exact payload type identity") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{WrongTypeDragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 36, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 36, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 36, {120.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 36, {120.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"ended"});
  REQUIRE_FALSE(drag_drop_completed);
}

TEST_CASE("An active target uses its latest compatible predicate") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{UpdatingDropTargetApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 37, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 37, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 37, {120.0F, 30.0F});
  drop_target_accepts = false;
  runtime.BuildFrame();

  REQUIRE(gesture_events == std::vector<std::string>{"entered", "exited"});
}

TEST_CASE("An active target retains typed exit dispatch when its declaration changes type") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{RetypedDropTargetApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 38, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 38, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 38, {120.0F, 30.0F});
  drop_target_uses_string = false;
  runtime.BuildFrame();

  REQUIRE(gesture_events == std::vector<std::string>{"string entered", "string exited payload"});
}

TEST_CASE("Drag preview converts a transformed source grab point into window space") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformedDragPreviewApp, platform};
  runtime.SetWindowMetrics({.viewport = {400.0F, 120.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 39, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 39, {40.0F, 30.0F});
  const std::optional<Rect> preview = FindPresentedTextRect(runtime.BuildFrame(), "transformed preview");

  REQUIRE(preview.has_value());
  REQUIRE(preview->x == Catch::Approx(20.0F));
}

TEST_CASE("Drag preview preserves the grab offset near and beyond window edges", "[drag-preview-placement]") {
  const auto content_mode = GENERATE(WindowContentMode::SafeArea, WindowContentMode::EdgeToEdge);
  const bool has_safe_area = GENERATE(false, true);
  const auto device = GENERATE(PointerDeviceKind::Mouse, PointerDeviceKind::Touch);
  const auto terminal = GENERATE(PointerEventType::Up, PointerEventType::Cancel);
  CAPTURE(content_mode, has_safe_area, device, terminal);
  ResetGestureEvents();
  AppOptions options{.show_debug_overlay = false};
  options.window.content_mode = content_mode;
  TestPlatform platform;
  UiWindow runtime{TransformedDragPreviewApp, platform, std::move(options)};
  runtime.SetWindowMetrics({
      .viewport = {100.0F, 80.0F},
      .safe_area = has_safe_area ? EdgeInsets{.top = 11.0F, .right = 5.0F, .bottom = 7.0F, .left = 13.0F}
                                : EdgeInsets{},
  });
  runtime.BuildFrame();
  const Point origin = runtime.RootNode()->LocalToWindow({10.0F, 15.0F});
  Pointer(runtime, PointerEventType::Down, 139, origin, device);

  for (const Point position : {
           Point{origin.x + 20.0F, origin.y},
           Point{1.0F, 40.0F}, Point{99.0F, 40.0F}, Point{50.0F, 1.0F}, Point{50.0F, 79.0F},
           Point{-10.0F, 40.0F}, Point{110.0F, 40.0F}, Point{50.0F, -5.0F}, Point{50.0F, 85.0F},
           Point{110.0F, 85.0F}, Point{-10.0F, -5.0F},
       }) {
    CAPTURE(position.x, position.y);
    Pointer(runtime, PointerEventType::Move, 139, position, device);
    const auto preview = FindPresentedTextRect(runtime.BuildFrame(), "transformed preview");
    REQUIRE(preview.has_value());
    REQUIRE(preview->x == Catch::Approx(position.x - 20.0F));
    REQUIRE(preview->y == Catch::Approx(position.y - 30.0F));
  }

  Pointer(runtime, terminal, 139, {-10.0F, -5.0F}, device);
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "transformed preview"));
  Pointer(runtime, PointerEventType::Move, 139, {50.0F, 40.0F}, device);
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "transformed preview"));
}

TEST_CASE("Removing an active DragSource closes its target and preview without calling an unmounted handler") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DragDropLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 41, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 41, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 41, {120.0F, 30.0F});
  drag_source_present = false;
  runtime.BuildFrame();

  REQUIRE(gesture_events == std::vector<std::string>{"source started", "target entered", "target exited"});
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "lifecycle preview"));
  Pointer(runtime, PointerEventType::Up, 41, {120.0F, 30.0F});
  REQUIRE(gesture_events == std::vector<std::string>{"source started", "target entered", "target exited"});
}

TEST_CASE("Removing an active DropTarget clears it while the source remains owned") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DragDropLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 42, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 42, {40.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 42, {120.0F, 30.0F});
  drop_target_present = false;
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Up, 42, {120.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"source started", "target entered", "source ended"});
  REQUIRE_FALSE(drag_drop_completed);
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "lifecycle preview"));
}

TEST_CASE("A throwing DropTarget predicate quarantines the transfer and dismisses its preview") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{ThrowingDragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 43, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 43, {40.0F, 30.0F});
  throw_on_drop_predicate = true;
  REQUIRE_THROWS_AS(
      runtime.HandlePointerEvent({PointerEventType::Move, 43, {120.0F, 30.0F}}),
      std::runtime_error
  );
  throw_on_drop_predicate = false;

  REQUIRE(gesture_events == std::vector<std::string>{"source started", "source canceled"});
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "throwing preview"));
  Pointer(runtime, PointerEventType::Up, 43, {120.0F, 30.0F});
  REQUIRE(gesture_events == std::vector<std::string>{"source started", "source canceled"});
}

TEST_CASE("A throwing DropTarget event exits the committed target before canceling the source") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{ThrowingDragDropApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 44, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 44, {40.0F, 30.0F});
  throw_on_drop_entered = true;
  REQUIRE_THROWS_AS(
      runtime.HandlePointerEvent({PointerEventType::Move, 44, {120.0F, 30.0F}}),
      std::runtime_error
  );
  throw_on_drop_entered = false;

  REQUIRE(gesture_events == std::vector<std::string>{
                                "source started",
                                "target entered",
                                "target exited",
                                "source canceled",
                            });
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "throwing preview"));
  Pointer(runtime, PointerEventType::Up, 44, {120.0F, 30.0F});
}

} // namespace huxerui::test
