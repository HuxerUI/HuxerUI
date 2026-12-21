#include <catch2/catch_amalgamated.hpp>

#include <huxerui/file.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "io/file_internal.h"

namespace huxerui::test {

namespace {

namespace fs = std::filesystem;

std::string Utf8Path(const fs::path& path) {
  const std::u8string value = path.generic_u8string();
  return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

class TemporaryDirectory final {
public:
  TemporaryDirectory() {
    static std::atomic<std::uint64_t> sequence = 0;
    path_ = fs::temp_directory_path() /
            ("huxerui-file-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
             std::to_string(sequence.fetch_add(1)));
    REQUIRE(fs::create_directories(path_));
  }

  ~TemporaryDirectory() {
    std::error_code error;
    fs::remove_all(path_, error);
  }

  std::string Path() const {
    return Utf8Path(path_);
  }

private:
  fs::path path_;
};

} // namespace

TEST_CASE("FilePerformsSynchronousLocalFileAndDirectoryOperations") {
  TemporaryDirectory temporary;
  File root(temporary.Path());
  File directory = root.Resolve("nested/content");
  REQUIRE(directory.CreateDirectories());
  REQUIRE(directory.CreateDirectories());
  REQUIRE(directory.IsDirectory());

  File text = directory.Child("内容.txt");
  REQUIRE(text.WriteString("first"));
  REQUIRE(text.AppendString("\n第二行"));
  IoResult<std::string> text_result = text.ReadString();
  REQUIRE(text_result.Succeeded());
  REQUIRE(text_result.Value() == "first\n第二行");

  IoResult<FileInfo> info = text.Stat();
  REQUIRE(info.Succeeded());
  REQUIRE(info.Value().type == FileType::File);
  REQUIRE(info.Value().size == text_result.Value().size());

  IoResult<std::vector<File>> children = directory.ListChildren();
  REQUIRE(children.Succeeded());
  REQUIRE(children.Value().size() == 1);
  REQUIRE(children.Value().front() == text);

  File copy = directory.Child("copy.txt");
  REQUIRE(text.CopyTo(copy));
  REQUIRE_FALSE(text.CopyTo(copy));
  REQUIRE(text.WriteString("replacement"));
  REQUIRE(text.CopyTo(copy, true));
  REQUIRE(copy.ReadString().Value() == "replacement");

  File moved = directory.Child("moved.txt");
  REQUIRE(copy.MoveTo(moved));
  REQUIRE_FALSE(copy.Exists());
  REQUIRE(moved.IsFile());
  REQUIRE(moved.Delete());
  REQUIRE(moved.Delete());

  File binary = directory.Child("binary.bin");
  const Bytes prefix{std::byte{0}, std::byte{0xFF}};
  const Bytes suffix{std::byte{'a'}, std::byte{0}};
  REQUIRE(binary.WriteBytes(prefix));
  REQUIRE(binary.AppendBytes(suffix));
  IoResult<Bytes> binary_result = binary.ReadBytes();
  REQUIRE(binary_result.Succeeded());
  REQUIRE((binary_result.Value() == Bytes{std::byte{0}, std::byte{0xFF}, std::byte{'a'}, std::byte{0}}));

  File bom = directory.Child("bom.txt");
  const Bytes bom_bytes{
      std::byte{0xEF},
      std::byte{0xBB},
      std::byte{0xBF},
      std::byte{'o'},
      std::byte{'k'},
  };
  REQUIRE(bom.WriteBytes(bom_bytes));
  REQUIRE(bom.ReadString().Value() == "ok");

  File invalid = directory.Child("invalid.txt");
  const Bytes invalid_bytes{std::byte{0xFF}};
  REQUIRE(invalid.WriteBytes(invalid_bytes));
  REQUIRE_FALSE(invalid.ReadString().Succeeded());
  REQUIRE(invalid.ReadString().Error().code == IoErrorCode::InvalidEncoding);

  REQUIRE_FALSE(directory.ReadBytes().Succeeded());
  REQUIRE(directory.ReadBytes().Error().code == IoErrorCode::IsDirectory);
  REQUIRE_FALSE(root.Child("missing").Stat().Succeeded());
  REQUIRE(root.Child("missing").Stat().Error().code == IoErrorCode::NotFound);

  REQUIRE(directory.DeleteRecursively());
  REQUIRE_FALSE(directory.Exists());
}

TEST_CASE("FileStreamsReadWriteAppendAndCopyWithCallerOwnedBuffers") {
  TemporaryDirectory temporary;
  File root(temporary.Path());
  File source = root.Child("source.bin");
  REQUIRE(source.WriteBytes(Bytes{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}}));

  IoResult<InputStream> opened_input = source.OpenRead();
  REQUIRE(opened_input.Succeeded());
  InputStream input = std::move(opened_input).Value();
  Bytes read_buffer(2);
  REQUIRE(input.Read(read_buffer).Value() == 2);
  REQUIRE((read_buffer == Bytes{std::byte{1}, std::byte{2}}));

  File destination = root.Child("destination.bin");
  IoResult<OutputStream> opened_output = destination.OpenWrite();
  REQUIRE(opened_output.Succeeded());
  OutputStream output = std::move(opened_output).Value();
  Bytes copy_buffer(3);
  REQUIRE(input.CopyTo(output, copy_buffer).Value() == 3);
  REQUIRE(output.Close().Succeeded());
  REQUIRE((destination.ReadBytes().Value() == Bytes{std::byte{3}, std::byte{4}, std::byte{5}}));

  IoResult<OutputStream> opened_append = destination.OpenWrite(FileWriteMode::Append);
  REQUIRE(opened_append.Succeeded());
  OutputStream append = std::move(opened_append).Value();
  REQUIRE(append.Write(Bytes{std::byte{6}, std::byte{7}}).Succeeded());
  REQUIRE(append.Close().Succeeded());
  REQUIRE((destination.ReadBytes().Value() ==
           Bytes{std::byte{3}, std::byte{4}, std::byte{5}, std::byte{6}, std::byte{7}}));

  REQUIRE_FALSE(root.Child("missing.bin").OpenRead().Succeeded());
  REQUIRE_FALSE(root.OpenRead().Succeeded());
  REQUIRE(root.OpenRead().Error().code == IoErrorCode::IsDirectory);
  REQUIRE_FALSE(root.OpenWrite().Succeeded());
  REQUIRE(root.OpenWrite().Error().code == IoErrorCode::IsDirectory);
}

TEST_CASE("Random-access file opening preserves contents unless creation or truncation is explicit") {
  TemporaryDirectory temporary;
  const File root(temporary.Path());
  const File file = root.Child("media.bin");
  using Access = FileAccessMode;
  using Mode = FileOpenMode;

  REQUIRE(file.OpenRandomAccess().Error().code == IoErrorCode::NotFound);
  REQUIRE(file.OpenRandomAccess(Access::WriteOnly, Mode::TruncateExisting).Error().code == IoErrorCode::NotFound);
  REQUIRE_THROWS_AS(file.OpenRandomAccess(Access::ReadOnly, Mode::CreateNew), std::invalid_argument);
  REQUIRE(root.OpenRandomAccess().Error().code == IoErrorCode::IsDirectory);

  auto created = file.OpenRandomAccess(Access::WriteOnly, Mode::CreateNew);
  REQUIRE(created.Succeeded());
  REQUIRE(created.Value().Size().Value() == 0);
  REQUIRE(created.Value().WriteAt(0, Bytes{std::byte{1}, std::byte{2}, std::byte{3}}).Succeeded());
  Bytes buffer(4);
  REQUIRE_THROWS_AS(created.Value().ReadAt(0, buffer), std::logic_error);
  REQUIRE(created.Value().Close().Succeeded());
  REQUIRE(created.Value().Close().Succeeded());
  REQUIRE_THROWS_AS(created.Value().Size(), std::logic_error);
  REQUIRE(file.OpenRandomAccess(Access::WriteOnly, Mode::CreateNew).Error().code == IoErrorCode::AlreadyExists);

  auto opened = file.OpenRandomAccess(Access::ReadWrite);
  REQUIRE(opened.Succeeded());
  auto stream = std::move(opened).Value();
  REQUIRE_THROWS_AS(opened.Value().Size(), std::logic_error);
  REQUIRE(stream.Size().Value() == 3);
  REQUIRE(stream.ReadAt(2, buffer).Value() == 1);
  REQUIRE(buffer.front() == std::byte{3});
  REQUIRE(stream.ReadAt(3, buffer).Value() == 0);
  REQUIRE(stream.ReadAt(0, buffer).Value() == 3);
  REQUIRE_THROWS_AS(stream.ReadAt(0, {}), std::invalid_argument);
  constexpr auto overflow = std::numeric_limits<std::uint64_t>::max();
  REQUIRE(stream.ReadAt(overflow, buffer).Error().code == IoErrorCode::TooLarge);
  REQUIRE(stream.WriteAt(overflow, Bytes{std::byte{7}}).Error().code == IoErrorCode::TooLarge);
  REQUIRE(stream.WriteAt(overflow, {}).Succeeded());
  REQUIRE(stream.WriteAt(0, Bytes{std::byte{7}}).Succeeded());
  REQUIRE(stream.Close().Succeeded());
  REQUIRE(file.ReadBytes().Value() == Bytes{std::byte{7}, std::byte{2}, std::byte{3}});

  auto truncated = file.OpenRandomAccess(Access::ReadWrite, Mode::TruncateExisting);
  REQUIRE(truncated.Succeeded());
  REQUIRE(truncated.Value().Size().Value() == 0);
  REQUIRE(truncated.Value().Close().Succeeded());
}

TEST_CASE("Random-access file I/O remains bound to the opened file after its path is replaced") {
  TemporaryDirectory temporary;
  const File root(temporary.Path());
  const File file = root.Child("media.bin");
  const File moved = root.Child("renamed.bin");
  REQUIRE(file.WriteBytes(Bytes{std::byte{1}, std::byte{2}}));
  auto opened = file.OpenRandomAccess(FileAccessMode::ReadWrite);
  REQUIRE(opened.Succeeded());
  REQUIRE(file.MoveTo(moved));
  REQUIRE(file.WriteBytes(Bytes{std::byte{3}}));
  REQUIRE(opened.Value().Size().Value() == 2);
  REQUIRE(opened.Value().WriteAt(1, Bytes{std::byte{4}}).Succeeded());
  REQUIRE(opened.Value().Close().Succeeded());
  REQUIRE(moved.ReadBytes().Value() == Bytes{std::byte{1}, std::byte{4}});
  REQUIRE(file.ReadBytes().Value() == Bytes{std::byte{3}});
}

#if !defined(__EMSCRIPTEN__)
TEST_CASE("Read-only file mappings preserve bytes and retain slices across path replacement") {
  TemporaryDirectory temporary;
  const File root(temporary.Path());
  const File file = root.Child("映射.bin");
  REQUIRE(root.MapReadOnly().Error().code == IoErrorCode::IsDirectory);
  REQUIRE(file.MapReadOnly().Error().code == IoErrorCode::NotFound);
  REQUIRE(file.WriteBytes({}));
  REQUIRE(file.MapReadOnly()->AsBytes().empty());

  const Bytes bytes{std::byte{0xEF}, std::byte{0xBB}, std::byte{0xBF}, std::byte{0}, std::byte{0xFF}};
  REQUIRE(file.WriteBytes(bytes));
  BufferReference tail;
  {
    const auto mapped = file.MapReadOnly();
    REQUIRE(mapped.Succeeded());
    REQUIRE(std::ranges::equal(mapped->AsBytes(), bytes));
    tail = mapped->Slice(3, 2);
    REQUIRE(tail.AsBytes().data() == mapped->AsBytes().data() + 3);
  }
  REQUIRE(file.MoveTo(root.Child("original.bin")));
  REQUIRE(file.WriteString("replacement"));
  REQUIRE(tail.AsBytes().front() == std::byte{0});
  REQUIRE(tail.AsBytes().back() == std::byte{0xFF});
}
#endif

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
TEST_CASE("Random-access file offsets and lengths exceed 32 bits without a whole-file allocation") {
  TemporaryDirectory temporary;
  const File file = File(temporary.Path()).Child("sparse.bin");
  auto opened = file.OpenRandomAccess(FileAccessMode::ReadWrite, FileOpenMode::CreateNew);
  REQUIRE(opened.Succeeded());
  constexpr std::uint64_t offset = (std::uint64_t{1} << 32) + 3;
  REQUIRE(opened.Value().WriteAt(offset, Bytes{std::byte{5}}).Succeeded());
  REQUIRE(opened.Value().Size().Value() == offset + 1);
  Bytes buffer(2);
  REQUIRE(opened.Value().ReadAt(offset - 1, buffer).Value() == 2);
  REQUIRE(buffer == Bytes{std::byte{0}, std::byte{5}});
  REQUIRE(opened.Value().Close().Succeeded());

  const auto mapped = file.MapReadOnly();
  if (offset > std::numeric_limits<std::ptrdiff_t>::max()) {
    REQUIRE(mapped.Error().code == IoErrorCode::TooLarge);
  } else {
    REQUIRE(mapped.Succeeded());
    REQUIRE(mapped->AsBytes().size() == offset + 1);
    REQUIRE(mapped->AsBytes().back() == std::byte{5});
  }
}
#endif

TEST_CASE("AppDirectoriesAreCreatedAndProtected") {
  TemporaryDirectory temporary;
  File root(temporary.Path());
  const AppDirectories directories = detail::PrepareAppDirectories({
      .executable_directory = root,
      .data_directory = root.Child("data"),
      .cache_directory = root.Child("cache"),
      .temporary_directory = root.Child("temporary"),
  });

  detail::ProtectAppDirectories(directories);
  REQUIRE(directories.executable_directory == root);
  REQUIRE(directories.data_directory.IsDirectory());
  REQUIRE(directories.cache_directory.IsDirectory());
  REQUIRE(directories.temporary_directory.IsDirectory());
  REQUIRE_FALSE(directories.data_directory.DeleteRecursively());
  REQUIRE_FALSE(directories.cache_directory.DeleteRecursively());
  REQUIRE_FALSE(directories.temporary_directory.Delete());
  REQUIRE_FALSE(directories.temporary_directory.DeleteRecursively());
  REQUIRE_FALSE(root.DeleteRecursively());
}

TEST_CASE("AppDirectoriesProtectTheirAncestors") {
  TemporaryDirectory temporary;
  File root(temporary.Path());
  File application_root = root.Child("application");
  const AppDirectories directories = detail::PrepareAppDirectories({
      .data_directory = application_root.Child("data"),
      .cache_directory = application_root.Child("cache"),
      .temporary_directory = application_root.Child("temporary"),
  });

  detail::ProtectAppDirectories(directories);
  REQUIRE(directories.data_directory.IsDirectory());
  REQUIRE_FALSE(application_root.DeleteRecursively());
  REQUIRE(application_root.IsDirectory());
}

} // namespace huxerui::test
