#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include "runtime_test_support.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "io/file_internal.h"
#include "macos_file_internal.h"
#include "runtime/gesture_internal.h"

namespace huxerui::test {

namespace {

using namespace std::chrono_literals;

class TemporaryDirectory final {
public:
  TemporaryDirectory() {
    url_ =
        [NSURL fileURLWithPath:[NSTemporaryDirectory()
                                   stringByAppendingPathComponent:[@"huxerui-mac-file-picker-tests-"
                                                                      stringByAppendingString:NSUUID.UUID.UUIDString]]
                   isDirectory:YES];
    REQUIRE([NSFileManager.defaultManager createDirectoryAtURL:url_
                                   withIntermediateDirectories:YES
                                                    attributes:nil
                                                         error:nil]);
  }

  ~TemporaryDirectory() {
    [NSFileManager.defaultManager removeItemAtURL:url_ error:nil];
  }

  File Child(std::string_view name) const {
    return File(File(url_.path.UTF8String), name);
  }

  NSURL* ChildURL(NSString* name) const {
    return [url_ URLByAppendingPathComponent:name isDirectory:NO];
  }

private:
  __strong NSURL* url_ = nil;
};

void DispatchToMainQueue(std::function<void()> task) {
  dispatch_async(dispatch_get_main_queue(), ^{
    try {
      task();
    } catch (...) {
    }
  });
}

template <class Predicate> bool RunMainLoopUntil(Predicate&& predicate, std::chrono::milliseconds timeout = 3s) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!std::invoke(predicate) && std::chrono::steady_clock::now() < deadline) {
    [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
  }
  return std::invoke(predicate);
}

TaskScope mac_file_reference_tasks;
std::optional<IoResult<std::string>> mac_file_reference_text;
std::optional<IoErrorCode> mac_file_reference_error;
bool mac_file_reference_imported = false;
bool mac_file_reference_second_import = false;
bool mac_file_reference_directory_import = false;
bool mac_file_reference_replaced = false;
bool mac_file_reference_completed = false;

View MacFileReferenceApp() {
  mac_file_reference_tasks = UseTaskScope();
  return Text("macOS file reference");
}

void ResetMacFileReferenceState() {
  mac_file_reference_tasks = {};
  mac_file_reference_text.reset();
  mac_file_reference_error.reset();
  mac_file_reference_imported = false;
  mac_file_reference_second_import = false;
  mac_file_reference_directory_import = false;
  mac_file_reference_replaced = false;
  mac_file_reference_completed = false;
}

} // namespace

TEST_CASE("Mac content drags publish one pasteboard item with alternative representations") {
  @autoreleasepool {
    detail::DragOffer offer{TransferItem{
        .text = "Title",
        .html = "<b>Title</b>",
        .uri = Uri("https://example.org/video"),
        .custom_formats = {{"application/x-hui", Bytes{std::byte{1}}}},
    }};
    auto* items = detail::MacDragItems(&offer, NSZeroPoint);
    REQUIRE(items.count == 1);
    auto* item = (NSPasteboardItem*)items.firstObject.item;
    CHECK([[item stringForType:NSPasteboardTypeString] isEqual:@"Title"]);
    CHECK([[item stringForType:NSPasteboardTypeHTML] isEqual:@"<b>Title</b>"]);
    CHECK([[item stringForType:NSPasteboardTypeURL] isEqual:@"https://example.org/video"]);
    CHECK_FALSE([item.types containsObject:NSPasteboardTypeFileURL]);
  }
}

TEST_CASE("Mac file drags preserve file URLs and write each promised destination on demand") {
  @autoreleasepool {
    TemporaryDirectory temporary;
    const File folder = temporary.Child("folder");
    const File file = temporary.Child("entry.txt");
    REQUIRE(folder.CreateDirectory());
    REQUIRE(file.WriteString("entry"));
    detail::DragOffer paths{std::vector<File>{file, folder}};
    auto* items = detail::MacDragItems(&paths, NSZeroPoint);
    REQUIRE(items.count == 2);
    REQUIRE([[(NSURL*)items[0].item path] isEqual:temporary.ChildURL(@"entry.txt").path]);
    REQUIRE([(NSURL*)items[1].item hasDirectoryPath]);

    TestPlatform platform;
    Application application([]() -> View { return {}; }, {.show_debug_overlay = false});
    RuntimeLifetime lifetime(application, platform);
    int writes = 0;
    detail::DragOffer promised{std::vector<FilePromise>{{
        .name = "draft.txt",
        .write = [&](File destination) -> Task<IoResult<void>> {
          ++writes;
          if (destination.WriteString("draft")) co_return IoResult<void>::Success();
          co_return IoResult<void>::Failure({IoErrorCode::Io, "export failed"});
        },
    }}};
    auto* provider = (NSFilePromiseProvider*)detail::MacDragItems(&promised, NSZeroPoint).firstObject.item;
    REQUIRE([provider isKindOfClass:NSFilePromiseProvider.class]);
    auto* delegate = provider.delegate;
    REQUIRE([[delegate filePromiseProvider:provider fileNameForType:provider.fileType] isEqual:@"draft.txt"]);
    REQUIRE(writes == 0);
    __block int successes = 0;
    for (NSString* name in @[@"first.txt", @"second.txt"]) {
      [delegate filePromiseProvider:provider writePromiseToURL:temporary.ChildURL(name)
                  completionHandler:^(NSError* error) {
                    if (!error) ++successes;
                  }];
    }
    platform.RunPlatformModuleTasks();
    REQUIRE(successes == 2);
    REQUIRE(writes == 2);
    REQUIRE(temporary.Child("first.txt").ReadString().Value() == "draft");
    REQUIRE(temporary.Child("second.txt").ReadString().Value() == "draft");
  }
}

TEST_CASE("MacFileReferenceReadsImportsAndReplacesCoordinatedFiles") {
  @autoreleasepool {
    REQUIRE(NSThread.isMainThread);
    ResetMacFileReferenceState();
    TemporaryDirectory temporary;
    File external = temporary.Child("外部.txt");
    File imported = temporary.Child("imported.txt");
    File destination_directory = temporary.Child("directory");
    File replacement = temporary.Child("replacement.txt");
    REQUIRE(external.WriteString("initial"));
    REQUIRE(destination_directory.CreateDirectory());
    REQUIRE(replacement.WriteString("replacement"));

    FileReference reference = detail::MakeMacFileReference(temporary.ChildURL(@"外部.txt"));
    REQUIRE(reference.Name() == "外部.txt");
    REQUIRE(reference.Size() == 7);
    REQUIRE(reference.ContentType() == "text/plain");
    REQUIRE(reference.CanWrite());
    REQUIRE(reference.MapReadOnly().Error().code == IoErrorCode::Unsupported);

    TestPlatform platform(DispatchToMainQueue);
    UiWindow runtime(MacFileReferenceApp, platform);
    runtime.BuildFrame();
    mac_file_reference_tasks.Launch([reference, imported, destination_directory, replacement]() -> Task<void> {
      mac_file_reference_text = co_await reference.ReadStringAsync();
      mac_file_reference_imported = co_await reference.ImportToAsync(imported);
      mac_file_reference_second_import = co_await reference.ImportToAsync(imported);
      mac_file_reference_directory_import = co_await reference.ImportToAsync(destination_directory, true);
      mac_file_reference_replaced = co_await reference.ReplaceWithAsync(replacement);
      mac_file_reference_completed = true;
    });

    REQUIRE(RunMainLoopUntil([] { return mac_file_reference_completed; }));
    REQUIRE(mac_file_reference_text.has_value());
    REQUIRE(mac_file_reference_text->Succeeded());
    REQUIRE(mac_file_reference_text->Value() == "initial");
    REQUIRE(mac_file_reference_imported);
    REQUIRE_FALSE(mac_file_reference_second_import);
    REQUIRE_FALSE(mac_file_reference_directory_import);
    REQUIRE(destination_directory.IsDirectory());
    REQUIRE(mac_file_reference_replaced);
    REQUIRE(imported.ReadString().Value() == "initial");
    REQUIRE(external.ReadString().Value() == "replacement");
  }
}

TEST_CASE("MacFileReferenceMapsMissingFilesAndPickerCapabilities") {
  @autoreleasepool {
    ResetMacFileReferenceState();
    TemporaryDirectory temporary;
    File external = temporary.Child("missing.txt");
    REQUIRE(external.WriteString("temporary"));
    FileReference reference = detail::MakeMacFileReference(temporary.ChildURL(@"missing.txt"));
    REQUIRE(external.Delete());

    std::shared_ptr<detail::FilePickerTransport> transport = detail::CreateMacFilePickerTransport({});
    REQUIRE(transport->CanOpenFiles());
    REQUIRE(transport->CanSaveFiles());
    REQUIRE_THROWS_AS(
        detail::MakeMacFileReference([NSURL URLWithString:@"https://example.test/file"]),
        std::logic_error
    );

    TestPlatform platform(DispatchToMainQueue);
    UiWindow runtime(MacFileReferenceApp, platform);
    runtime.BuildFrame();
    mac_file_reference_tasks.Launch([reference]() -> Task<void> {
      IoResult<std::string> result = co_await reference.ReadStringAsync();
      if (!result.Succeeded()) {
        mac_file_reference_error = result.Error().code;
      }
      mac_file_reference_completed = true;
    });

    REQUIRE(RunMainLoopUntil([] { return mac_file_reference_completed; }));
    REQUIRE(mac_file_reference_error == IoErrorCode::NotFound);
  }
}

TEST_CASE("MacDirectoryReferencesExposeProjectPathsForDirectFileOperations") {
  @autoreleasepool {
    TemporaryDirectory temporary;
    const File directory = temporary.Child("project");
    REQUIRE(directory.CreateDirectory());
    const FileReference reference = detail::MakeMacFileReference(temporary.ChildURL(@"project"), true);
    REQUIRE(reference.Type() == FileType::Directory);
    const auto project = reference.AsFile();
    REQUIRE(project.has_value());
    REQUIRE(project->Name() == "project");
    REQUIRE(project->Child("src").CreateDirectory());
    REQUIRE(project->Child("settings.json").WriteString("{}"));
    REQUIRE(directory.Child("src").IsDirectory());
    REQUIRE(directory.Child("settings.json").ReadString().Value() == "{}");
    const auto children = project->ListChildren();
    REQUIRE(children.Succeeded());
    REQUIRE(children.Value().size() == 2);
  }
}

TEST_CASE("MacFileAccessRestoresTheSavedDirectoryInANewRuntime") {
  @autoreleasepool {
    TemporaryDirectory temporary;
    const File data = temporary.Child("data");
    const File project = temporary.Child("project");
    REQUIRE(data.CreateDirectory());
    REQUIRE(project.CreateDirectory());
    REQUIRE(project.Child("first.txt").WriteString("first"));
    REQUIRE(project.Child("second.txt").WriteString("second"));

    class BookmarkPlatform final : public TestPlatform {
    public:
      explicit BookmarkPlatform(File data) : TestPlatform(DispatchToMainQueue), data_(std::move(data)) {}

    private:
      std::optional<AppDirectories> CreateAppDirectories() override {
        return AppDirectories{std::nullopt, data_, data_, data_};
      }

      std::shared_ptr<detail::FileAccessStore> CreateFileAccessStore(const AppDirectories& directories) override {
        return detail::CreateMacFileAccessStore(directories);
      }

      File data_;
    };

    {
      std::optional<IoResult<void>> saved;
      BookmarkPlatform platform(data);
      UiWindow runtime(MacFileReferenceApp, platform);
      runtime.BuildFrame();
      auto reference = detail::MakeMacFileReference(temporary.ChildURL(@"project"), false);
      mac_file_reference_tasks.Launch([reference, &saved]() -> Task<void> {
        saved = co_await reference.RememberAsync("workspace/工程");
      });
      REQUIRE(RunMainLoopUntil([&] { return saved.has_value(); }));
      INFO((saved->Succeeded() ? std::string{} : saved->Error().message));
      REQUIRE(saved->Succeeded());
    }

    {
      BookmarkPlatform platform(data);
      UiWindow runtime(MacFileReferenceApp, platform);
      runtime.BuildFrame();
      bool finished = false;
      std::vector<std::string> contents;
      std::optional<IoErrorCode> absent;
      bool writable = true;
      mac_file_reference_tasks.Launch([&]() -> Task<void> {
        auto restored = co_await FileReference::RestoreAsync("workspace/工程");
        if (restored.Succeeded()) {
          writable = restored.Value().CanWrite();
          auto children = co_await restored.Value().ListChildrenAsync();
          if (children.Succeeded()) {
            for (const auto& child : children.Value()) {
              auto text = co_await child.ReadStringAsync();
              if (text.Succeeded() && !child.CanWrite()) {
                contents.push_back(std::move(text).Value());
              }
            }
          }
        }
        if ((co_await FileReference::ForgetAsync("workspace/工程")).Succeeded()) {
          auto missing = co_await FileReference::RestoreAsync("workspace/工程");
          if (!missing.Succeeded()) {
            absent = missing.Error().code;
          }
        }
        finished = true;
      });
      REQUIRE(RunMainLoopUntil([&] { return finished; }));
      CHECK_FALSE(writable);
      std::ranges::sort(contents);
      const std::vector<std::string> expected{"first", "second"};
      CHECK(contents == expected);
      CHECK(absent == IoErrorCode::NotFound);
    }
  }
}

TEST_CASE("MacFileDropRetainsReadOnlyReferencesAfterPasteboardAndPreparationRelease") {
  @autoreleasepool {
    ResetMacFileReferenceState();
    TemporaryDirectory temporary;
    REQUIRE(temporary.Child("dropped.txt").WriteString("payload"));
    const auto folder = temporary.Child("project");
    REQUIRE(folder.CreateDirectory());
    REQUIRE(folder.Child("empty").CreateDirectory());
    REQUIRE(folder.Child("子目录").CreateDirectory());
    REQUIRE(folder.Child("子目录").Child("note.txt").WriteString("nested"));

    NSPasteboard* pasteboard = [NSPasteboard pasteboardWithUniqueName];
    NSArray* urls = @[temporary.ChildURL(@"dropped.txt"), temporary.ChildURL(@"project")];
    const bool written = [pasteboard writeObjects:urls];
    auto preparation = detail::CaptureMacFileDrop(pasteboard);
    [pasteboard clearContents];
    [pasteboard releaseGlobally];
    REQUIRE(written);

    auto completion = std::make_shared<std::promise<IoResult<std::vector<FileReference>>>>();
    auto ready = completion->get_future();
    auto cancel = preparation([completion](IoResult<std::vector<FileReference>> result) {
      completion->set_value(std::move(result));
    });
    preparation = {};
    REQUIRE(ready.wait_for(3s) == std::future_status::ready);
    auto result = ready.get();
    cancel = {};
    REQUIRE(result.Succeeded());
    REQUIRE(result.Value().size() == 2);
    const FileReference reference = result.Value().front();
    REQUIRE(reference.Name() == "dropped.txt");
    REQUIRE_FALSE(reference.CanWrite());
    REQUIRE(result->back().Type() == FileType::Directory);
    REQUIRE_FALSE(result->back().CanWrite());
    auto children = result->back().ListChildren();
    result->clear();
    REQUIRE(children.Succeeded());
    REQUIRE(children->size() == 2);
    for (const auto& child : children.Value()) {
      REQUIRE_FALSE(child.CanWrite());
      auto entries = child.ListChildren();
      REQUIRE(entries.Succeeded());
      if (child.Name() == "empty") {
        REQUIRE(entries->empty());
      } else {
        REQUIRE(child.Name() == "子目录");
        REQUIRE(entries->size() == 1);
        REQUIRE_FALSE(entries->front().CanWrite());
        REQUIRE(entries->front().ReadString().Value() == "nested");
      }
    }

    TestPlatform platform(DispatchToMainQueue);
    UiWindow runtime(MacFileReferenceApp, platform);
    runtime.BuildFrame();
    mac_file_reference_tasks.Launch([reference]() -> Task<void> {
      mac_file_reference_text = co_await reference.ReadStringAsync();
      mac_file_reference_completed = true;
    });
    REQUIRE(RunMainLoopUntil([] { return mac_file_reference_completed; }));
    REQUIRE(mac_file_reference_text.has_value());
    REQUIRE(mac_file_reference_text->Succeeded());
    REQUIRE(mac_file_reference_text->Value() == "payload");
  }
}

} // namespace huxerui::test
