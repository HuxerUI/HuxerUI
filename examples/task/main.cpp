#include <huxerui/huxerui.h>

#include <chrono>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>

using namespace huxerui;

namespace {

[[huxerui::composable]]
View Lookup(std::size_t index) {
  auto tasks = UseTaskScope();
  auto name = UseState(std::string{"Looking up contact…"});
  Lifecycle([=] {
    const auto request = tasks.Launch([=]() -> Task<void> {
      co_await Delay(600ms);
      name = index == 0 ? "Ada Lovelace" : "Grace Hopper";
    });
    return [request] { request.Cancel(); };
  });
  return Text(name);
}

void ProcessBatch(std::stop_token stop, int count) {
  for (int i = 0; i < count && !stop.stop_requested(); ++i) {
    std::this_thread::sleep_for(20ms);
  }
}

[[huxerui::composable]]
View ExportQueue(WorkerSequence sequence) {
  auto tasks = UseTaskScope();
  auto running = UseState(false);
  auto cancelable = UseState(false);
  auto active = UseState(TaskHandle{});
  auto status = UseState(std::string{"The second export waits for the first to finish or stop."});
  const auto start = [=] {
    running = true;
    cancelable = true;
    status = "Exporting contacts. Summary queued.";
    active = tasks.Launch([=]() -> Task<void> {
      try {
        co_await sequence.Run(ProcessBatch, 80);
        status = "Contacts exported. Preparing summary…";
      } catch (const std::runtime_error& error) {
        status = error.what();
      }
      cancelable = false;
    });
    tasks.Launch([=]() -> Task<void> {
      try {
        co_await sequence.Run(ProcessBatch, 40);
        status = "Summary ready. Queue empty.";
      } catch (const std::runtime_error& error) {
        status = error.what();
      }
      running = false;
    });
  };
  return Column {
    Text("Ordered exports", TextRole::Title),
    Text(status),
    Flow {
      Button("Queue both").OnClick(start).With(Enabled(!running)),
      Button("Cancel contacts").With(Enabled(cancelable)).OnClick([=] {
        active->Cancel();
        cancelable = false;
        status = "Stopping the first export. Summary still queued.";
      }),
    }.With(Spacing(8)),
  }.With(Spacing(12));
}

} // namespace

View App() {
  static const auto workers = WorkerExecutor::ThreadPool(2);
  static const WorkerSequence sequence(workers);
  auto contact = UseState<std::size_t>(0);
  const std::size_t selected = contact;
  auto visible = UseState(true);
  auto tasks = UseTaskScope();
  auto checked = UseState(std::string{"Check a contact independently of queued exports."});
  auto checking = UseState(false);
  return ScrollView {
    Column {
      Text("Contact lookup", TextRole::Title),
      Switch("Show contact", visible).OnChanged([=](bool on) { visible = on; }),
      SegmentedButton({"Ada", "Grace"}, selected).OnChanged([=](std::size_t next) { contact = next; }),
      visible ? Lookup(selected).Key(selected) : Text("Lookup canceled on unmount."),
      Divider(),
      Text("Background check", TextRole::Title),
      Text(checked),
      Button("Check contact").With(Enabled(!checking)).OnClick([=] {
        checking = true;
        checked = "Checking…";
        tasks.Launch([=, index = std::size_t(contact)]() -> Task<void> {
          try {
            auto result = co_await workers.Run([](std::size_t id) {
              std::this_thread::sleep_for(400ms);
              return std::string(id == 0 ? "Ada verified." : "Grace verified.");
            }, index);
            checked = result;
          } catch (const std::runtime_error& error) {
            checked = error.what();
          }
          checking = false;
        });
      }),
      Divider(),
      ExportQueue(sequence),
    }.With(Padding(24), Spacing(14), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(ScrollBar(), Background(UseTheme().colors.background));
}

const Application application{App, {.window = {.title = "Tasks", .initial_size = {580.0F, 560.0F}}}};
