#include "file_reference_test_support.h"

#include <sys/stat.h>

#if defined(__OHOS__)
#include <fcntl.h>
#include <unistd.h>

#include "../../../platform/ohos/huxerui/src/main/cpp/ohos_file_picker.h"
#endif

namespace huxerui::test {

#if defined(__OHOS__)
TEST_CASE("OHOS picked files keep the provider cursor independent across reads and writes") {
  ResetFileState();
  TemporaryDirectory temporary;
  FileTestPlatform platform(temporary.Directories());
  UiWindow runtime(FileApp, platform);
  runtime.BuildFrame();
  const File source = file_application->Directories().temporary_directory.Child("selected.txt");
  REQUIRE(source.WriteString("original"));
  detail::ReferenceDescriptor grant(open(source.Path().c_str(), O_RDWR | O_CLOEXEC));
  REQUIRE(lseek(grant.Get(), 4, SEEK_SET) == 4);
  auto file = detail::MakeOhosPickedFile(detail::ReferenceDescriptor(dup(grant.Get())),
                                         {.name = source.Name(), .can_write = true}, {}, false);
  auto output = file.OpenWrite();
  REQUIRE(output.Succeeded());
  REQUIRE(output->Write(Bytes{std::byte{'a'}}).Succeeded());
  REQUIRE(output->Write(Bytes{std::byte{'b'}}).Succeeded());
  REQUIRE(output->Close().Succeeded());
  REQUIRE(file.ReadString().Value() == "ab");
  bool written = false;
  file_tasks.Launch([&]() -> Task<void> {
    auto stream = co_await file.OpenWriteAsync();
    if (stream.Succeeded()) {
      auto first = co_await stream->WriteAsync(Bytes{std::byte{'x'}});
      auto second = co_await stream->WriteAsync(Bytes{std::byte{'y'}});
      auto closed = co_await stream->CloseAsync();
      written = first.Succeeded() && second.Succeeded() && closed.Succeeded();
    }
    file_task_complete = true;
  });
  platform.RunUntil([] { return file_task_complete; });
  REQUIRE(written);
  REQUIRE(source.ReadString().Value() == "xy");
  REQUIRE(lseek(grant.Get(), 0, SEEK_CUR) == 4);
  REQUIRE(fcntl(grant.Get(), F_SETFL, O_APPEND) == 0);
  REQUIRE(file.OpenWrite().Error().code == IoErrorCode::Unsupported);
  REQUIRE(source.ReadString().Value() == "xy");
}

TEST_CASE("OHOS picked directories import selected files and reject overlapping grants") {
  ResetFileState();
  TemporaryDirectory temporary;
  FileTestPlatform platform(temporary.Directories());
  UiWindow runtime(FileApp, platform);
  runtime.BuildFrame();
  const File root = file_application->Directories().temporary_directory;
  const File source = root.Child("source");
  const File target = root.Child("target");
  REQUIRE(source.CreateDirectory());
  REQUIRE(target.CreateDirectory());
  const File selected = source.Child("value.txt");
  const std::string contents(130000, 'x');
  REQUIRE(selected.WriteString(contents));
  REQUIRE(target.Child("old.txt").WriteString("old"));
  auto directory = [](const File& path) {
    detail::ReferenceDescriptor fd(open(path.Path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    return detail::MakeDescriptorDirectoryReference(path.Name(), std::move(fd), true, {});
  };
  const auto file = detail::MakeOhosPickedFile(
      detail::ReferenceDescriptor(open(selected.Path().c_str(), O_RDONLY | O_CLOEXEC)),
      {.name = selected.Name()}, {}, false);
  const auto from = directory(source);
  const auto to = directory(target);
  const auto parent = directory(root);
  REQUIRE_FALSE(to.AsFile());
  std::optional<IoResult<FileReference>> created, replaced, conflict, alias;
  std::optional<IoResult<DirectoryCopySummary>> copied, nested, reverse;
  file_tasks.Launch([&]() -> Task<void> {
    created = co_await to.CopyFileFromAsync(file, "copy.txt");
    conflict = co_await to.CopyFileFromAsync(file, "old.txt");
    replaced = co_await to.CopyFileFromAsync(file, "old.txt", true);
    alias = co_await from.CopyFileFromAsync(file, selected.Name(), true);
    nested = co_await parent.CopyDirectoryContentsToAsync(from);
    reverse = co_await from.CopyDirectoryContentsToAsync(parent);
    copied = co_await from.CopyDirectoryContentsToAsync(to);
    file_task_complete = true;
  });
  platform.RunUntil([] { return file_task_complete; });
  REQUIRE(created->Succeeded());
  REQUIRE_FALSE(created->Value().AsFile());
  REQUIRE(conflict->Error().code == IoErrorCode::AlreadyExists);
  REQUIRE(replaced->Succeeded());
  REQUIRE(alias->Error().code == IoErrorCode::Unsupported);
  REQUIRE(nested->Error().code == IoErrorCode::Unsupported);
  REQUIRE(reverse->Error().code == IoErrorCode::Unsupported);
  REQUIRE(copied->Succeeded());
  REQUIRE(target.Child("copy.txt").ReadString().Value() == contents);
  REQUIRE(target.Child("old.txt").ReadString().Value() == contents);
  REQUIRE(target.Child("value.txt").ReadString().Value() == contents);
  REQUIRE(selected.ReadString().Value() == contents);
}
#endif

TEST_CASE("Read-only mapping rejects a FIFO without waiting for a writer") {
  TemporaryDirectory temporary;
  const File pipe = temporary.Directories().executable_directory->Child("pipe");
  REQUIRE(mkfifo(pipe.Path().c_str(), 0600) == 0);
  REQUIRE(pipe.MapReadOnly().Error().code == IoErrorCode::Unsupported);
}

TEST_CASE("DirectoryReferencesRejectSymbolicLinkCycles") {
  ResetFileState();
  TemporaryDirectory temporary;
  FileTestPlatform platform(temporary.Directories());
  UiWindow runtime(FileApp, platform);
  runtime.BuildFrame();
  const File root = file_application->Directories().temporary_directory;
  const File directory = root.Child("source");
  const File destination = root.Child("destination");
  REQUIRE(directory.CreateDirectory());
  REQUIRE(destination.CreateDirectory());
  auto target = detail::MakeLocalFileReference(destination, true);
  fs::create_directory_symlink(directory.Path(), directory.Child("cycle").Path());
  file_task_complete = false;
  bool rejected_link = false;
  auto source = detail::MakeLocalFileReference(directory, false);
  file_tasks.Launch([&]() -> Task<void> {
    auto result = co_await source.CopyDirectoryContentsToAsync(target, true);
    rejected_link = !result.Succeeded() && result.Error().code == IoErrorCode::Unsupported;
    file_task_complete = true;
  });
  platform.RunUntil([] { return file_task_complete; });
  REQUIRE(rejected_link);
}

TEST_CASE("FileReferencesAccessTheSelectedFileWithoutParentReadOrWritePermission") {
  ResetFileState();
  TemporaryDirectory temporary;
  FileTestPlatform platform(temporary.Directories());
  UiWindow runtime(FileApp, platform);
  runtime.BuildFrame();
  const File root = file_application->Directories().temporary_directory;
  const File parent = root.Child("restricted");
  const File selected = parent.Child("selected.txt");
  const File replacement = root.Child("replacement.txt");
  REQUIRE(parent.CreateDirectory());
  REQUIRE(selected.WriteString("original"));
  REQUIRE(replacement.WriteString("new"));
  std::string contents;
  bool replaced = false;
  fs::permissions(parent.Path(), fs::perms::owner_exec);
  try {
    auto reference = detail::MakeLocalFileReference(selected, true);
    file_tasks.Launch([&, reference]() -> Task<void> {
      auto read = co_await reference.ReadStringAsync();
      if (read.Succeeded()) { contents = read.Value(); }
      replaced = co_await reference.ReplaceWithAsync(replacement);
      file_task_complete = true;
    });
    platform.RunUntil([] { return file_task_complete; });
  } catch (...) {
    fs::permissions(parent.Path(), fs::perms::owner_all);
    throw;
  }
  fs::permissions(parent.Path(), fs::perms::owner_all);
  REQUIRE(contents == "original");
  REQUIRE(replaced);
  REQUIRE(selected.ReadString().Value() == "new");
}

} // namespace huxerui::test
