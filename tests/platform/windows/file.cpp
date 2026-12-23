#include <catch2/catch_amalgamated.hpp>

#include <windows.h>
#include <shlobj.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "io/file_internal.h"
#include "win32_file_internal.h"

namespace huxerui::test {

namespace {

namespace fs = std::filesystem;

std::string Utf8Path(const fs::path& path) {
  const std::u8string value = path.lexically_normal().generic_u8string();
  return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

class TemporaryDirectory final {
public:
  TemporaryDirectory() {
    static std::atomic<std::uint64_t> sequence = 0;
    path_ = fs::temp_directory_path() / (L"huxerui-windows-file-tests-" +
                                         std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()) +
                                         L"-" + std::to_wstring(sequence.fetch_add(1)));
    REQUIRE(fs::create_directories(path_));
  }

  ~TemporaryDirectory() {
    std::error_code error;
    fs::remove_all(path_, error);
  }

  const fs::path& Path() const noexcept {
    return path_;
  }

private:
  fs::path path_;
};

} // namespace

TEST_CASE("Windows content offers encode one selection without publishing file paths") {
  detail::Win32TransferFormats formats;
  REQUIRE(detail::EncodeWin32Transfer(
      {.text = "title", .html = "<b>title</b>", .uri = Uri("https://example.org/link")}, formats));
  REQUIRE(formats.size() == 3);
  const auto url = RegisterClipboardFormatW(L"UniformResourceLocatorW");
  const auto html = RegisterClipboardFormatW(L"HTML Format");
  for (const auto& [type, block] : formats) {
    REQUIRE(type != CF_HDROP);
    REQUIRE(block);
    if (type == html) continue;
    REQUIRE((type == CF_UNICODETEXT || type == url));
    const auto* text = static_cast<const wchar_t*>(GlobalLock(block.get()));
    REQUIRE(text);
    const std::wstring value(text);
    GlobalUnlock(block.get());
    CHECK(value == (type == url ? L"https://example.org/link" : L"title"));
  }
}

TEST_CASE("Win32 file offers encode ordered paths in a double-terminated Unicode drop list") {
  const auto bytes = detail::Win32FileList({File("C:/folder"), File("C:/folder/文档.txt")});
  constexpr wchar_t paths[] = L"C:\\folder\0C:\\folder\\文档.txt\0";
  REQUIRE(bytes.size() == sizeof(DROPFILES) + sizeof(paths));
  DROPFILES header{};
  std::memcpy(&header, bytes.data(), sizeof(header));
  REQUIRE(header.fWide);
  REQUIRE(header.pFiles == sizeof(DROPFILES));
  REQUIRE(std::memcmp(bytes.data() + header.pFiles, paths, sizeof(paths)) == 0);
}

TEST_CASE("Win32AppDirectoriesResolveFromTheExecutableIdentity") {
  const fs::path executable = LR"(C:\Program Files\示例\sample.exe)";
  const fs::path local_app_data = LR"(C:\Users\测试\AppData\Local)";

  const AppDirectories directories =
      detail::ResolveWin32AppDirectories(executable.wstring(), local_app_data.wstring());
  const fs::path application_root = local_app_data / L"sample";

  REQUIRE(directories.executable_directory == File(Utf8Path(executable.parent_path())));
  REQUIRE(directories.data_directory == File(Utf8Path(application_root / L"data")));
  REQUIRE(directories.cache_directory == File(Utf8Path(application_root / L"cache")));
  REQUIRE(directories.temporary_directory == File(Utf8Path(application_root / L"temporary")));
}

TEST_CASE("Win32AppDirectoriesAreCreatedAndProtected") {
  TemporaryDirectory temporary;
  const fs::path executable_directory = temporary.Path() / L"程序";
  const fs::path local_app_data = temporary.Path() / L"local";
  REQUIRE(fs::create_directories(executable_directory));
  REQUIRE(fs::create_directories(local_app_data));
  const fs::path executable = executable_directory / L"sample.exe";

  const AppDirectories directories =
      detail::CreateWin32AppDirectories(executable.wstring(), local_app_data.wstring());

  detail::ProtectAppDirectories(directories);
  REQUIRE(directories.executable_directory == File(Utf8Path(executable_directory)));
  REQUIRE(directories.data_directory == File(Utf8Path(local_app_data / L"sample" / L"data")));
  REQUIRE(directories.cache_directory.IsDirectory());
  REQUIRE(directories.temporary_directory.IsDirectory());
  REQUIRE_FALSE(directories.data_directory.DeleteRecursively());
  REQUIRE_FALSE(directories.cache_directory.DeleteRecursively());
  REQUIRE_FALSE(directories.temporary_directory.Delete());
  REQUIRE_FALSE(directories.temporary_directory.DeleteRecursively());
  REQUIRE_FALSE(File(Utf8Path(local_app_data / L"sample")).DeleteRecursively());
  REQUIRE_FALSE(File(Utf8Path(local_app_data / L"SAMPLE")).DeleteRecursively());
}

TEST_CASE("Win32DropRetainsReadOnlyDirectoriesWithoutRelaxingFileSelection") {
  TemporaryDirectory temporary;
  const auto& folder = temporary.Path();
  REQUIRE(File(Utf8Path(folder / L"note.txt")).WriteString("note"));
  REQUIRE_FALSE(detail::MakeWin32FileReference(folder.native()));
  auto dropped = detail::MakeWin32FileReference(folder.native(), std::nullopt, false);
  REQUIRE(dropped);
  REQUIRE(dropped->Type() == FileType::Directory);
  REQUIRE_FALSE(dropped->CanWrite());
  auto children = dropped->ListChildren();
  dropped.reset();
  REQUIRE(children.Succeeded());
  REQUIRE(children->size() == 1);
  REQUIRE_FALSE(children->front().CanWrite());
  REQUIRE(children->front().ReadString().Value() == "note");
}

TEST_CASE("Win32FilePickerTransportPublishesPlatformCapabilities") {
  std::vector<std::function<void()>> dispatched;
  std::shared_ptr<detail::FilePickerTransport> transport = detail::CreateWin32FilePickerTransport(
      [] { return static_cast<HWND>(nullptr); },
      [&dispatched](std::function<void()> operation) { dispatched.push_back(std::move(operation)); }
  );

  REQUIRE(transport->CanOpenFiles());
  REQUIRE(transport->CanSaveFiles());
  REQUIRE(dispatched.empty());
}

TEST_CASE("Win32FilePickerCancellationBeforePresentationCompletesOnce") {
  std::vector<std::function<void()>> dispatched;
  std::shared_ptr<detail::FilePickerTransport> transport = detail::CreateWin32FilePickerTransport(
      [] { return static_cast<HWND>(nullptr); },
      [&dispatched](std::function<void()> operation) { dispatched.push_back(std::move(operation)); }
  );
  std::size_t completion_count = 0;
  bool received_empty_result = false;
  std::function<void()> cancel =
      transport->OpenFiles({}, false, [&completion_count, &received_empty_result](std::vector<FileReference> files) {
        ++completion_count;
        received_empty_result = files.empty();
      });
  REQUIRE(dispatched.size() == 1);

  cancel();
  REQUIRE(dispatched.size() == 2);
  std::function<void()> cancel_operation = std::move(dispatched.back());
  dispatched.pop_back();
  cancel_operation();
  REQUIRE(completion_count == 1);
  REQUIRE(received_empty_result);

  std::function<void()> start_operation = std::move(dispatched.front());
  dispatched.clear();
  start_operation();
  REQUIRE(completion_count == 1);
  REQUIRE(dispatched.empty());
}

} // namespace huxerui::test
