#include <huxerui/file.h>

#include <algorithm>
#include <cerrno>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_WIN32)
// Guarded because both build systems already define it -- CMake in
// cmake/platform/Windows.cmake and mcpp in [target.windows.build] defines --
// and a bare `-DNOMINMAX` on the command line means `NOMINMAX 1`, which this
// line then redefines to nothing. clang says so on every Windows build of this
// file; the guard keeps the definition and drops the warning.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <io.h>
#include <fcntl.h>
#undef CreateDirectory
#undef CopyFile
#undef DeleteFile
#undef MoveFile
#else
#include <dirent.h>
#include <limits.h>
#include <fcntl.h>
#if !defined(__EMSCRIPTEN__)
#include <sys/mman.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "data_internal.h"
#include "file_internal.h"
#include "macros_internal.h"
#include "stream_internal.h"

namespace huxerui::detail {

namespace {

namespace fs = std::filesystem;

#if defined(_WIN32) && defined(HUXERUI_WINDOWS_7_COMPAT)
std::chrono::system_clock::time_point FileTimeToSystemTime(FILETIME file_time) noexcept {
  using WindowsTicks = std::chrono::duration<std::int64_t, std::ratio<1, 10'000'000>>;
  constexpr std::uint64_t windows_to_unix_epoch_ticks = 116444736000000000ULL;
  const std::uint64_t ticks =
      (static_cast<std::uint64_t>(file_time.dwHighDateTime) << 32U) |
      static_cast<std::uint64_t>(file_time.dwLowDateTime);
  const std::int64_t unix_ticks = ticks >= windows_to_unix_epoch_ticks
      ? static_cast<std::int64_t>(ticks - windows_to_unix_epoch_ticks)
      : -static_cast<std::int64_t>(windows_to_unix_epoch_ticks - ticks);
  return std::chrono::system_clock::time_point(
      std::chrono::duration_cast<std::chrono::system_clock::duration>(WindowsTicks{unix_ticks})
  );
}
#endif

#if defined(__EMSCRIPTEN__)
bool& WebPersistentMutationAllowed() {
  static bool allowed = false;
  return allowed;
}

class WebPersistentMutationScope final {
public:
  explicit WebPersistentMutationScope(bool allowed) : previous_(WebPersistentMutationAllowed()) {
    WebPersistentMutationAllowed() = allowed;
  }

  ~WebPersistentMutationScope() {
    WebPersistentMutationAllowed() = previous_;
  }

private:
  bool previous_;
};
#endif

void ValidateUtf8(std::string_view value, std::string_view description) {
  if (!IsValidUtf8(value)) {
    throw std::invalid_argument("HuxerUI " + std::string(description) + " must contain valid UTF-8");
  }
}

void ValidatePath(std::string_view path) {
  if (path.empty()) {
    throw std::invalid_argument("HuxerUI file path must not be empty");
  }
  ValidateUtf8(path, "file path");
  if (path.find('\0') != std::string_view::npos) {
    throw std::invalid_argument("HuxerUI file path must not contain a null character");
  }
}

void ValidateChildName(std::string_view name) {
  if (name.empty() || name == "." || name == "..") {
    throw std::invalid_argument("HuxerUI file child name must identify one path segment");
  }
  ValidateUtf8(name, "file child name");
  if (name.find('\0') != std::string_view::npos || name.find('/') != std::string_view::npos
#if defined(_WIN32)
      || name.find('\\') != std::string_view::npos
#endif
  ) {
    throw std::invalid_argument("HuxerUI file child name must identify one path segment");
  }
}

void ValidateRelativePath(std::string_view path) {
  ValidatePath(path);
  if (fs::path(std::u8string(
                   reinterpret_cast<const char8_t*>(path.data()),
                   reinterpret_cast<const char8_t*>(path.data() + path.size())
               ))
          .has_root_path()) {
    throw std::invalid_argument("HuxerUI resolved file path must be relative");
  }
}

fs::path PlatformPath(std::string_view path) {
  return fs::path(std::u8string(
      reinterpret_cast<const char8_t*>(path.data()),
      reinterpret_cast<const char8_t*>(path.data() + path.size())
  ));
}

std::string PublicPath(const fs::path& path) {
  const std::u8string value = path.generic_u8string();
  return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

template <class T> IoResult<T> Failure(std::string_view operation, const std::error_code& error) {
  return IoResult<T>(OperationError(operation, error));
}

template <class T> IoResult<T> Failure(IoErrorCode code, std::string message) {
  return IoResult<T>(IoError{code, std::move(message)});
}

std::error_code StreamError() {
  return errno == 0 ? std::make_error_code(std::errc::io_error) : std::error_code(errno, std::generic_category());
}

std::string NormalizePath(std::string_view path) {
  // A File is a lexical path value, not an opened item or a grant. Do not canonicalize through the
  // filesystem here: callers must be able to describe files and directories that do not exist yet.
  std::error_code error;
  fs::path absolute = fs::absolute(PlatformPath(path), error);
  if (error) {
    throw std::runtime_error(OperationError("path resolution", error).message);
  }
  return PublicPath(absolute.lexically_normal());
}

std::string Name(std::string_view path) {
  return PublicPath(PlatformPath(path).filename());
}

std::string Stem(std::string_view path) {
  return PublicPath(PlatformPath(path).stem());
}

std::string Extension(std::string_view path) {
  return PublicPath(PlatformPath(path).extension());
}

std::optional<std::string> ParentPath(std::string_view path) {
  const fs::path platform_path = PlatformPath(path);
  const fs::path parent = platform_path.parent_path().lexically_normal();
  if (parent.empty() || parent == platform_path) {
    return std::nullopt;
  }
  return PublicPath(parent);
}

std::string ChildPath(std::string_view path, std::string_view name) {
  return PublicPath((PlatformPath(path) / PlatformPath(name)).lexically_normal());
}

std::string ResolvePath(std::string_view path, std::string_view relative_path) {
  return PublicPath((PlatformPath(path) / PlatformPath(relative_path)).lexically_normal());
}

bool Exists(std::string_view path) {
  std::error_code error;
  const bool exists = fs::exists(PlatformPath(path), error);
  return !error && exists;
}

bool IsFile(std::string_view path) {
  std::error_code error;
  const bool regular = fs::is_regular_file(PlatformPath(path), error);
  return !error && regular;
}

bool IsDirectory(std::string_view path) {
  std::error_code error;
  const bool directory = fs::is_directory(PlatformPath(path), error);
  return !error && directory;
}

bool CanMutate(std::string_view path) noexcept {
#if defined(__EMSCRIPTEN__)
  // Persistent writes must run inside the asynchronous operation scope so completion can wait for
  // IDBFS synchronization. A successful synchronous write would otherwise promise persistence too early.
  return WebPersistentMutationAllowed() || !IsWebPersistentFilePath(path);
#else
  HUXERUI_UNUSED(path);
  return true;
#endif
}

bool RequiresPersistence(std::string_view path) noexcept {
#if defined(__EMSCRIPTEN__)
  return IsWebPersistentFilePath(path);
#else
  HUXERUI_UNUSED(path);
  return false;
#endif
}

IoResult<FileInfo> Stat(std::string_view path) {
  const fs::path platform_path = PlatformPath(path);
  std::error_code error;
  const fs::file_status status = fs::status(platform_path, error);
  if (error) {
    return Failure<FileInfo>("metadata query", error);
  }
  if (!fs::exists(status)) {
    return Failure<FileInfo>(IoErrorCode::NotFound, "HuxerUI file metadata query found no file");
  }

  FileInfo info;
  if (fs::is_regular_file(status)) {
    info.type = FileType::File;
    const std::uintmax_t size = fs::file_size(platform_path, error);
    if (error) {
      return Failure<FileInfo>("size query", error);
    }
    if (size > std::numeric_limits<std::uint64_t>::max()) {
      return Failure<FileInfo>(IoErrorCode::TooLarge, "HuxerUI file size exceeds the metadata range");
    }
    info.size = static_cast<std::uint64_t>(size);
  } else if (fs::is_directory(status)) {
    info.type = FileType::Directory;
  }

#if defined(_WIN32) && defined(HUXERUI_WINDOWS_7_COMPAT)
  // Avoid MSVC 14.40+ STL clock::now() which statically imports GetSystemTimePreciseAsFileTime (Windows 8+).
  WIN32_FILE_ATTRIBUTE_DATA attributes{};
  if (GetFileAttributesExW(platform_path.c_str(), GetFileExInfoStandard, &attributes) != FALSE) {
    info.modified_at = FileTimeToSystemTime(attributes.ftLastWriteTime);
  }
#else
  const fs::file_time_type modified = fs::last_write_time(platform_path, error);
  if (!error) {
    info.modified_at = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        modified - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
  }
#endif
  return IoResult<FileInfo>(std::move(info));
}

IoResult<Bytes> ReadBytes(std::string_view path) {
  const fs::path platform_path = PlatformPath(path);
  std::error_code error;
  const fs::file_status status = fs::status(platform_path, error);
  if (error) {
    return Failure<Bytes>("read", error);
  }
  if (!fs::exists(status)) {
    return Failure<Bytes>(IoErrorCode::NotFound, "HuxerUI file read found no file");
  }
  if (fs::is_directory(status)) {
    return Failure<Bytes>(IoErrorCode::IsDirectory, "HuxerUI cannot read a directory as a file");
  }
  if (!fs::is_regular_file(status)) {
    return Failure<Bytes>(IoErrorCode::Unsupported, "HuxerUI cannot read this file type");
  }

  const std::uintmax_t size = fs::file_size(platform_path, error);
  if (error) {
    return Failure<Bytes>("size query", error);
  }
  if (size > static_cast<std::uintmax_t>(Bytes{}.max_size()) ||
      size > static_cast<std::uintmax_t>(std::numeric_limits<std::size_t>::max()) ||
      size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())) {
    return Failure<Bytes>(IoErrorCode::TooLarge, "HuxerUI file is too large to read into memory");
  }

  errno = 0;
  std::ifstream stream(platform_path, std::ios::binary);
  if (!stream) {
    return Failure<Bytes>("open for reading", StreamError());
  }
  Bytes bytes(static_cast<std::size_t>(size));
  if (!bytes.empty()) {
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (stream.gcount() != static_cast<std::streamsize>(bytes.size())) {
      return Failure<Bytes>(IoErrorCode::Io, "HuxerUI file changed while it was being read");
    }
  }
  const std::ifstream::int_type trailing = stream.peek();
  if (stream.bad() || trailing != std::char_traits<char>::eof()) {
    return Failure<Bytes>(IoErrorCode::Io, "HuxerUI file changed while it was being read");
  }
  return IoResult<Bytes>(std::move(bytes));
}

bool WriteBytes(std::string_view path, std::span<const std::byte> bytes, bool append) {
  if (!CanMutate(path)) {
    return false;
  }
  errno = 0;
  std::ofstream stream(
      PlatformPath(path),
      std::ios::binary | std::ios::out | (append ? std::ios::app : std::ios::trunc)
  );
  if (!stream) {
    return false;
  }
  if (!bytes.empty()) {
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
      return false;
    }
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }
  stream.close();
  return static_cast<bool>(stream);
}

IoResult<std::vector<std::string>> ListChildren(std::string_view path) {
  const fs::path platform_path = PlatformPath(path);
  std::error_code error;
  const fs::file_status status = fs::status(platform_path, error);
  if (error) {
    return Failure<std::vector<std::string>>("directory enumeration", error);
  }
  if (!fs::exists(status)) {
    return Failure<std::vector<std::string>>(IoErrorCode::NotFound, "HuxerUI directory enumeration found no directory");
  }
  if (!fs::is_directory(status)) {
    return Failure<std::vector<std::string>>(IoErrorCode::NotDirectory,
                                             "HuxerUI directory enumeration requires a directory");
  }

  std::vector<std::string> children;
  fs::directory_iterator current(platform_path, error);
  const fs::directory_iterator end;
  while (!error && current != end) {
    children.push_back(PublicPath(current->path().lexically_normal()));
    current.increment(error);
  }
  if (error) {
    return Failure<std::vector<std::string>>("directory enumeration", error);
  }
  return IoResult<std::vector<std::string>>(std::move(children));
}

bool CreateDirectory(std::string_view path, bool recursive) {
  const fs::path platform_path = PlatformPath(path);
  std::error_code error;
  const fs::file_status status = fs::status(platform_path, error);
  if (!error && fs::exists(status)) {
    return fs::is_directory(status);
  }
  if (!CanMutate(path)) {
    return false;
  }
  error.clear();
  const bool created =
      recursive ? fs::create_directories(platform_path, error) : fs::create_directory(platform_path, error);
  return !error && (created || fs::is_directory(platform_path, error));
}

struct ProtectedRoots {
  std::mutex mutex;
  std::vector<fs::path> paths;
};

ProtectedRoots& ApplicationRoots() {
  static ProtectedRoots roots;
  return roots;
}

std::optional<fs::path> ComparablePath(std::string_view path) noexcept {
  // Resolve intermediate links before comparison so aliases cannot bypass application-directory protection.
  try {
    std::error_code error;
    fs::path comparable = fs::weakly_canonical(PlatformPath(path), error);
    if (error) {
      return std::nullopt;
    }
    return comparable.lexically_normal();
  } catch (...) {
    return std::nullopt;
  }
}

bool SamePathComponent(const fs::path& first, const fs::path& second) noexcept {
#if defined(_WIN32)
  return _wcsicmp(first.c_str(), second.c_str()) == 0;
#else
  return first == second;
#endif
}

bool IsAncestorOrEqual(const fs::path& ancestor, const fs::path& descendant) noexcept {
  auto ancestor_component = ancestor.begin();
  auto descendant_component = descendant.begin();
  while (ancestor_component != ancestor.end() && descendant_component != descendant.end()) {
    if (!SamePathComponent(*ancestor_component, *descendant_component)) {
      return false;
    }
    ++ancestor_component;
    ++descendant_component;
  }
  return ancestor_component == ancestor.end();
}

void ProtectRoot(std::string_view path) {
  const std::optional<fs::path> comparable = ComparablePath(path);
  if (!comparable.has_value()) {
    throw std::runtime_error("HuxerUI application file directory could not be protected");
  }
  ProtectedRoots& roots = ApplicationRoots();
  std::scoped_lock lock(roots.mutex);
  if (std::none_of(roots.paths.begin(), roots.paths.end(), [&comparable](const fs::path& current) {
        return IsAncestorOrEqual(current, *comparable) && IsAncestorOrEqual(*comparable, current);
      })) {
    roots.paths.push_back(*comparable);
  }
}

bool IsProtected(std::string_view path) {
  const std::optional<fs::path> comparable = ComparablePath(path);
  if (!comparable.has_value()) {
    return true;
  }
  if (*comparable == comparable->root_path()) {
    return true;
  }
  ProtectedRoots& roots = ApplicationRoots();
  std::scoped_lock lock(roots.mutex);
  // Deleting an ancestor would remove its protected descendants just as surely as deleting a root directly.
  return std::any_of(roots.paths.begin(), roots.paths.end(), [&comparable](const fs::path& protected_root) {
    return IsAncestorOrEqual(*comparable, protected_root);
  });
}

bool Delete(std::string_view path, bool recursive) {
  const fs::path platform_path = PlatformPath(path);
  std::error_code error;
  const fs::file_status status = fs::symlink_status(platform_path, error);
  if ((!error && !fs::exists(status)) || error == std::errc::no_such_file_or_directory) {
    return true;
  }
  if (error) {
    return false;
  }
  if (!CanMutate(path)) {
    return false;
  }
  if (fs::is_symlink(status)) {
    return fs::remove(platform_path, error) && !error;
  }
  if (IsProtected(path)) {
    return false;
  }
  if (!recursive) {
    return fs::remove(platform_path, error) && !error;
  }
  HUXERUI_DISCARD(fs::remove_all(platform_path, error));
  return !error && !fs::exists(platform_path, error);
}

bool Copy(std::string_view source, std::string_view destination, bool overwrite) {
  if (!CanMutate(destination)) {
    return false;
  }
  std::error_code error;
  if (!fs::is_regular_file(PlatformPath(source), error) || error) {
    return false;
  }
#if defined(_WIN32) && defined(HUXERUI_WINDOWS_7_COMPAT)
  // MSVC 14.40+ std::filesystem::copy_file statically imports CopyFile2 (Windows 8+).
  return CopyFileW(PlatformPath(source).c_str(), PlatformPath(destination).c_str(), overwrite ? FALSE : TRUE) != FALSE;
#else
  const fs::copy_options options = overwrite ? fs::copy_options::overwrite_existing : fs::copy_options::none;
  return fs::copy_file(PlatformPath(source), PlatformPath(destination), options, error) && !error;
#endif
}

bool Move(std::string_view source, std::string_view destination, bool overwrite) {
  if (!CanMutate(source) || !CanMutate(destination)) {
    return false;
  }
  const fs::path platform_destination = PlatformPath(destination);
  std::error_code error;
  if (!overwrite && fs::exists(platform_destination, error)) {
    return false;
  }
  if (error) {
    return false;
  }
  fs::rename(PlatformPath(source), platform_destination, error);
  return !error;
}

// Executes a captured synchronous File operation on the native worker or Web file queue. Captured
// paths and buffers outlive the caller; results resume the owning TaskExecution, never the worker.
template <class Result>
class FileOperation final : public std::enable_shared_from_this<FileOperation<Result>> {
public:
  FileOperation(std::function<Result()> operation, bool persist)
      : operation_(std::move(operation)), persist_(persist) {}

  void Suspend(TaskContinuation continuation) {
    {
      std::scoped_lock lock(mutex_);
      continuation_ = std::move(continuation);
    }
    const std::shared_ptr<FileOperation> self = this->shared_from_this();
#if defined(__EMSCRIPTEN__)
    EnqueueWebFileOperation([self](std::function<void()> completion) { self->Run(std::move(completion)); });
#else
    EnqueueFileOperation([self] { self->Run(); });
#endif
  }

  Result TakeResult() {
    std::scoped_lock lock(mutex_);
    if (exception_) {
      std::rethrow_exception(exception_);
    }
    if (!result_.has_value()) {
      throw std::logic_error("HuxerUI file operation resumed without a result");
    }
    return std::move(*result_);
  }

  void Cancel() noexcept {
    // Retire result delivery only. The queued operation still runs, and synchronous filesystem calls
    // cannot be interrupted here; callers must not interpret Task cancellation as undoing a mutation.
    std::scoped_lock lock(mutex_);
    canceled_ = true;
    continuation_ = {};
  }

private:
#if defined(__EMSCRIPTEN__)
  void Run(std::function<void()> completion) noexcept {
#else
  void Run() noexcept {
#endif
    std::optional<Result> result;
    std::exception_ptr exception;
    try {
#if defined(__EMSCRIPTEN__)
      WebPersistentMutationScope mutation_scope(persist_);
#endif
      result.emplace(operation_());
    } catch (...) {
      exception = std::current_exception();
    }

#if defined(__EMSCRIPTEN__)
    if (persist_) {
      // Flush even after an operation failure because it may already have changed part of the file.
      // Hold the queue slot through synchronization, independently of whether the Task was canceled.
      const std::shared_ptr<FileOperation> self = this->shared_from_this();
      auto pending = std::make_shared<std::optional<Result>>(std::move(result));
      try {
        PersistWebFileSystem([self, pending, exception, completion](bool persisted) mutable {
          if constexpr (std::is_same_v<Result, bool>) {
            if (pending->has_value()) {
              **pending = **pending && persisted;
            }
          } else if constexpr (std::is_constructible_v<Result, IoError>) {
            if (pending->has_value() && (**pending).Succeeded() && !persisted) {
              **pending = Result(IoError{IoErrorCode::Io, "HuxerUI Web file persistence failed"});
            }
          }
          self->Finish(std::move(*pending), exception);
          completion();
        });
      } catch (...) {
        if constexpr (std::is_same_v<Result, bool>) {
          if (pending->has_value()) {
            **pending = false;
          }
        }
        Finish(std::move(*pending), std::current_exception());
        completion();
      }
      return;
    }
#endif

    Finish(std::move(result), exception);
#if defined(__EMSCRIPTEN__)
    completion();
#endif
  }

  void Finish(std::optional<Result> result, std::exception_ptr exception) noexcept {
    TaskContinuation continuation;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_) {
        return;
      }
      if (result.has_value()) {
        result_.emplace(std::move(*result));
      }
      exception_ = exception;
      continuation = std::exchange(continuation_, {});
    }
    continuation.Resume();
  }

  std::mutex mutex_;
  std::function<Result()> operation_;
  TaskContinuation continuation_;
  std::optional<Result> result_;
  std::exception_ptr exception_;
  bool canceled_ = false;
  bool persist_ = false;
};

template <class Result> class FileOperationAwaiter final {
public:
  FileOperationAwaiter(std::function<Result()> operation, bool persist)
      : operation_(std::make_shared<FileOperation<Result>>(std::move(operation), persist)) {}

  FileOperationAwaiter(const FileOperationAwaiter&) = delete;
  FileOperationAwaiter& operator=(const FileOperationAwaiter&) = delete;
  FileOperationAwaiter(FileOperationAwaiter&&) noexcept = default;
  FileOperationAwaiter& operator=(FileOperationAwaiter&&) noexcept = default;

  ~FileOperationAwaiter() {
    if (operation_) {
      operation_->Cancel();
    }
  }

  void Suspend(TaskContinuation continuation) {
    operation_->Suspend(std::move(continuation));
  }

  Result TakeResult() {
    return operation_->TakeResult();
  }

private:
  std::shared_ptr<FileOperation<Result>> operation_;
};

template <class Result> Task<Result> RunFileOperation(std::function<Result()> operation, bool persist = false) {
  co_return co_await TaskAwaiter<FileOperationAwaiter<Result>>(std::move(operation), persist);
}

class FileInputStreamBackend final : public InputStreamBackend {
public:
  explicit FileInputStreamBackend(const fs::path& path) : stream_(path, std::ios::binary) {}

  bool IsOpen() const noexcept {
    return stream_.is_open();
  }

  IoResult<std::size_t> Read(std::span<std::byte> buffer) override {
    const std::size_t requested =
        std::min(buffer.size(), static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()));
    errno = 0;
    stream_.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(requested));
    const std::streamsize count = stream_.gcount();
    if (stream_.bad() || count < 0) {
      return IoResult<std::size_t>(OperationError("stream read", StreamError()));
    }
    if (count == 0 && !stream_.eof()) {
      return IoResult<std::size_t>(IoError{IoErrorCode::Io, "HuxerUI file stream read made no progress"});
    }
    return IoResult<std::size_t>(static_cast<std::size_t>(count));
  }

  void Release() noexcept override {
    stream_.close();
  }

private:
  std::ifstream stream_;
};

class FileOutputStreamBackend final : public OutputStreamBackend,
                                      public AsyncOutputStreamBackend,
                                      public std::enable_shared_from_this<FileOutputStreamBackend> {
public:
  FileOutputStreamBackend(const fs::path& path, FileWriteMode mode, bool persist)
      : stream_(path,
                std::ios::binary | std::ios::out | (mode == FileWriteMode::Append ? std::ios::app : std::ios::trunc)),
        persist_(persist) {}

  bool IsOpen() const noexcept {
    return stream_.is_open();
  }

  IoResult<void> Write(std::span<const std::byte> data) override {
    while (!data.empty()) {
      const std::size_t size =
          std::min(data.size(), static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max()));
      errno = 0;
      stream_.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(size));
      if (!stream_) {
        return IoResult<void>(OperationError("stream write", StreamError()));
      }
      data = data.subspan(size);
    }
    return IoResult<void>::Success();
  }

  IoResult<void> Close() override {
    errno = 0;
    stream_.close();
    if (!stream_) {
      return IoResult<void>(OperationError("stream close", StreamError()));
    }
    return IoResult<void>::Success();
  }

  // Pending work retains this backend; destruction closes only after the last native operation returns.
  void Abort() noexcept override {}

  Task<IoResult<void>> WriteAsync(Bytes data) override {
#if defined(__EMSCRIPTEN__)
    co_return co_await RunFileOperation<IoResult<void>>([self = shared_from_this(), data = std::move(data)] {
      return self->Write(data);
    });
#else
    co_return co_await operations_.Run(
        [self = shared_from_this()](std::stop_token stop_token, Bytes value) {
          if (!stop_token.stop_requested()) {
            return self->Write(value);
          }
          return IoResult<void>::Success();
        },
        std::move(data));
#endif
  }

  Task<IoResult<void>> CloseAsync() override {
#if defined(__EMSCRIPTEN__)
    co_return co_await RunFileOperation<IoResult<void>>(
        [self = shared_from_this()] {
          return self->Close();
        },
        persist_);
#else
    co_return co_await operations_.Run([self = shared_from_this()](std::stop_token stop_token) {
      if (!stop_token.stop_requested()) {
        return self->Close();
      }
      return IoResult<void>::Success();
    });
#endif
  }

private:
  std::ofstream stream_;
  [[maybe_unused]] bool persist_ = false;
#if !defined(__EMSCRIPTEN__)
  WorkerSequence operations_;
#endif
};

IoResult<InputStream> OpenFileInput(std::string_view path) {
  IoResult<FileInfo> info = Stat(path);
  if (!info.Succeeded()) {
    return IoResult<InputStream>(std::move(info).Error());
  }
  if (info.Value().type == FileType::Directory) {
    return Failure<InputStream>(IoErrorCode::IsDirectory, "HuxerUI cannot open a directory for reading");
  }
  if (info.Value().type != FileType::File) {
    return Failure<InputStream>(IoErrorCode::Unsupported, "HuxerUI cannot stream this file type");
  }

  errno = 0;
  auto backend = std::make_shared<FileInputStreamBackend>(PlatformPath(path));
  if (!backend->IsOpen()) {
    return Failure<InputStream>("open for reading", StreamError());
  }
  return IoResult<InputStream>(StreamAccess::MakeInputStream(std::move(backend)));
}

IoResult<std::shared_ptr<FileOutputStreamBackend>>
OpenFileOutputBackend(std::string_view path, FileWriteMode mode, bool allow_persistent) {
  if (!allow_persistent && !CanMutate(path)) {
    return Failure<std::shared_ptr<FileOutputStreamBackend>>(
        IoErrorCode::Unsupported, "HuxerUI persistent Web files require an async output stream");
  }

  std::error_code status_error;
  const fs::file_status status = fs::status(PlatformPath(path), status_error);
  if (status_error && status_error != std::errc::no_such_file_or_directory) {
    return Failure<std::shared_ptr<FileOutputStreamBackend>>("open for writing", status_error);
  }
  if (!status_error && fs::is_directory(status)) {
    return Failure<std::shared_ptr<FileOutputStreamBackend>>(IoErrorCode::IsDirectory,
                                                           "HuxerUI cannot open a directory for writing");
  }
  if (!status_error && fs::exists(status) && !fs::is_regular_file(status)) {
    return Failure<std::shared_ptr<FileOutputStreamBackend>>(IoErrorCode::Unsupported,
                                                           "HuxerUI cannot stream this file type");
  }

  errno = 0;
  auto backend = std::make_shared<FileOutputStreamBackend>(PlatformPath(path), mode, RequiresPersistence(path));
  if (!backend->IsOpen()) {
    return Failure<std::shared_ptr<FileOutputStreamBackend>>("open for writing", StreamError());
  }
  return IoResult<std::shared_ptr<FileOutputStreamBackend>>(std::move(backend));
}

IoResult<AsyncInputStream> OpenFileAsyncInput(std::string_view path) {
  IoResult<InputStream> opened = OpenFileInput(path);
  if (!opened.Succeeded()) {
    return IoResult<AsyncInputStream>(std::move(opened).Error());
  }
  return IoResult<AsyncInputStream>(MakeWorkerAsyncInput(std::move(opened).Value()));
}

IoResult<OutputStream> OpenFileOutput(std::string_view path, FileWriteMode mode) {
  IoResult<std::shared_ptr<FileOutputStreamBackend>> opened = OpenFileOutputBackend(path, mode, false);
  if (!opened.Succeeded()) {
    return IoResult<OutputStream>(std::move(opened).Error());
  }
  return IoResult<OutputStream>(StreamAccess::MakeOutputStream(std::move(opened).Value()));
}

IoResult<AsyncOutputStream> OpenFileAsyncOutput(std::string_view path, FileWriteMode mode) {
  IoResult<std::shared_ptr<FileOutputStreamBackend>> opened = OpenFileOutputBackend(path, mode, true);
  if (!opened.Succeeded()) {
    return IoResult<AsyncOutputStream>(std::move(opened).Error());
  }
  return IoResult<AsyncOutputStream>(StreamAccess::MakeAsyncOutputStream(std::move(opened).Value()));
}

std::string ResolveChild(std::string_view path, std::string_view child) {
  ValidateChildName(child);
  return ChildPath(path, child);
}

} // namespace

bool IsValidFileUtf8(std::string_view text) noexcept {
  return IsValidUtf8(text);
}

#if defined(__EMSCRIPTEN__)
Task<InputStream> RunQueuedInputOpen(std::function<InputStream()> open) {
  return RunFileOperation<InputStream>(std::move(open));
}

Task<IoResult<Bytes>> RunQueuedInputRead(std::function<IoResult<Bytes>()> read) {
  return RunFileOperation<IoResult<Bytes>>(std::move(read));
}
#endif

#if !defined(__EMSCRIPTEN__)
void EnqueueFileOperation(std::function<void()> operation) {
  EnqueueWorkerOperation(std::move(operation));
}
#endif

IoError OperationError(std::string_view operation, const std::error_code& error) {
  return {
      IoErrorCategory(error),
      "HuxerUI file " + std::string(operation) + " failed: " + error.message(),
  };
}

void CheckReference(bool condition, IoErrorCode code) {
  if (!condition) {
    throw ReferenceFailure(code);
  }
}

void CheckLocalIo(bool succeeded) {
  if (!succeeded) {
    throw ReferenceFailure(IoErrorCategory(StreamError()));
  }
}

ReferenceDescriptor::ReferenceDescriptor(int value) : value_(value) {}

ReferenceDescriptor::~ReferenceDescriptor() {
  Close();
}

ReferenceDescriptor::ReferenceDescriptor(ReferenceDescriptor&& other) noexcept
    : value_(other.Release()) {}

ReferenceDescriptor& ReferenceDescriptor::operator=(ReferenceDescriptor&& other) noexcept {
  if (this != &other) {
    Close();
    value_ = other.Release();
  }
  return *this;
}

int ReferenceDescriptor::Get() const {
  return value_;
}

int ReferenceDescriptor::Release() {
  return std::exchange(value_, -1);
}

bool ReferenceDescriptor::Close() {
  if (value_ < 0) {
    return true;
  }
#if defined(_WIN32)
  return _close(std::exchange(value_, -1)) == 0;
#else
  return close(std::exchange(value_, -1)) == 0;
#endif
}

namespace {

#if defined(_WIN32)
void CheckReferenceIo(bool succeeded) {
  if (!succeeded) {
    throw ReferenceFailure(IoErrorCategory(std::error_code(GetLastError(), std::system_category())));
  }
}

BY_HANDLE_FILE_INFORMATION ReferenceInformation(HANDLE handle) {
  BY_HANDLE_FILE_INFORMATION info{};
  CheckReferenceIo(GetFileInformationByHandle(handle, &info));
  return info;
}
#else
#if defined(__ANDROID__) && !defined(__LP64__)
using DescriptorInfo = struct stat64;
#else
using DescriptorInfo = struct stat;
#endif

DescriptorInfo GetDescriptorInfo(int descriptor) {
  DescriptorInfo info{};
#if defined(__ANDROID__) && !defined(__LP64__)
  CheckLocalIo(fstat64(descriptor, &info) == 0);
#else
  CheckLocalIo(fstat(descriptor, &info) == 0);
#endif
  return info;
}
#endif

const std::atomic<bool> never_canceled{false};

template <class T, class Operation>
IoResult<T> LocalReferenceResult(Operation operation, const char* failure = "HuxerUI external file operation failed") {
  try {
    return IoResult<T>(operation());
  } catch (const ReferenceFailure& error) {
    return Failure<T>(error.code, failure);
  } catch (const std::system_error& error) {
    return Failure<T>(IoErrorCategory(error.code()), failure);
  } catch (...) {
    return Failure<T>(IoErrorCode::Io, failure);
  }
}

// Reference operations cooperate with cancellation between filesystem calls. The shared callback
// bridge still owns late-delivery suppression; an uninterruptible native call may finish after cancel.
template <class T, class Operation>
std::function<void()> RunLocalReference(Operation operation, FileReferenceCompletion<T> completion,
                                        bool persist = false) {
  auto canceled = std::make_shared<std::atomic<bool>>(false);
  auto work = [operation = std::move(operation), completion = std::move(completion), canceled,
               persist](std::function<void()> done) mutable {
    auto result = LocalReferenceResult<T>([&] {
      CheckReference(!canceled->load(), IoErrorCode::Io);
      return operation(*canceled);
    });
#if defined(__EMSCRIPTEN__)
    if (persist) {
      PersistWebFileSystem([result = std::move(result), completion = std::move(completion),
                            done = std::move(done)](bool succeeded) mutable {
        if (!succeeded && result.Succeeded()) {
          result = IoResult<T>(IoError{IoErrorCode::Io, "HuxerUI file persistence failed"});
        }
        completion(std::move(result));
        done();
      });
      return;
    }
#else
    HUXERUI_UNUSED(persist);
#endif
    completion(std::move(result));
    done();
  };
#if defined(__EMSCRIPTEN__)
  EnqueueWebFileOperation(std::move(work));
#else
  EnqueueFileOperation([work = std::move(work)]() mutable { work([] {}); });
#endif
  return [canceled] { canceled->store(true); };
}

std::ptrdiff_t ReadReferenceDescriptor(int descriptor, std::span<std::byte> buffer) {
  std::ptrdiff_t count;
  do {
    errno = 0;
#if defined(_WIN32)
    count = _read(descriptor, buffer.data(),
                  static_cast<unsigned int>(std::min<std::size_t>(buffer.size(), std::numeric_limits<int>::max())));
#else
    count = ::read(descriptor, buffer.data(),
                   std::min<std::size_t>(buffer.size(), std::numeric_limits<ssize_t>::max()));
#endif
  } while (count < 0 && errno == EINTR);
  return count;
}

class ReferenceInputStreamBackend final : public InputStreamBackend {
public:
  ReferenceInputStreamBackend(ReferenceDescriptor input, ReferenceStreamCoordination coordinate)
      : coordinate_(std::move(coordinate)), input_(std::move(input)) {}

  IoResult<std::size_t> Read(std::span<std::byte> buffer) override {
    IoResult<std::size_t> result(IoError{IoErrorCode::Io, "HuxerUI coordinated stream read did not run"});
    try {
      coordinate_([&] {
        const auto count = ReadReferenceDescriptor(input_.Get(), buffer);
        result = count < 0 ? IoResult<std::size_t>(OperationError("stream read", StreamError()))
                           : IoResult<std::size_t>(static_cast<std::size_t>(count));
      });
    } catch (const std::system_error& failure) {
      return IoResult<std::size_t>(OperationError("stream read", failure.code()));
    }
    return result;
  }

  void Release() noexcept override {
    input_.Close();
    coordinate_ = {};
  }

private:
  ReferenceStreamCoordination coordinate_;
  ReferenceDescriptor input_;
};

class ReferenceOutputStreamBackend final : public OutputStreamBackend,
                                           public AsyncOutputStreamBackend,
                                           public std::enable_shared_from_this<ReferenceOutputStreamBackend> {
public:
  ReferenceOutputStreamBackend(ReferenceDescriptor output, ReferenceStreamCoordination coordinate, bool persist)
      : coordinate_(std::move(coordinate)), output_(std::move(output)), persist_(persist) {}

  IoResult<void> Write(std::span<const std::byte> data) override {
    auto result = IoResult<void>::Success();
    try {
      coordinate_([&] {
        auto remaining = data;
        while (!remaining.empty()) {
          errno = 0;
#if defined(_WIN32)
          const int count = _write(output_.Get(), remaining.data(),
                                   static_cast<unsigned int>(std::min<std::size_t>(
                                       remaining.size(), std::numeric_limits<unsigned int>::max())));
#else
          const ssize_t count = ::write(
              output_.Get(), remaining.data(),
              std::min<std::size_t>(remaining.size(), static_cast<std::size_t>(std::numeric_limits<ssize_t>::max())));
#endif
          if (count < 0 && errno == EINTR) {
            continue;
          }
          if (count <= 0) {
            result = IoResult<void>(OperationError("stream write", StreamError()));
            return;
          }
          remaining = remaining.subspan(static_cast<std::size_t>(count));
        }
      });
    } catch (const std::system_error& failure) {
      return IoResult<void>(OperationError("stream write", failure.code()));
    }
    return result;
  }

  IoResult<void> Close() override {
    auto result = IoResult<void>::Success();
    try {
      coordinate_([&] {
        errno = 0;
        if (!output_.Close()) {
          result = IoResult<void>(OperationError("stream close", StreamError()));
        }
      });
    } catch (const std::system_error& failure) {
      return IoResult<void>(OperationError("stream close", failure.code()));
    }
    return result;
  }

  Task<IoResult<void>> WriteAsync(Bytes data) override {
#if defined(__EMSCRIPTEN__)
    co_return co_await RunFileOperation<IoResult<void>>([self = shared_from_this(), data = std::move(data)] {
      return self->Write(data);
    });
#else
    co_return co_await operations_.Run(
        [self = shared_from_this()](std::stop_token stop_token, Bytes value) {
          return stop_token.stop_requested() ? IoResult<void>::Success() : self->Write(value);
        },
        std::move(data));
#endif
  }

  Task<IoResult<void>> CloseAsync() override {
#if defined(__EMSCRIPTEN__)
    co_return co_await RunFileOperation<IoResult<void>>(
        [self = shared_from_this()] { return self->Close(); }, persist_);
#else
    co_return co_await operations_.Run([self = shared_from_this()](std::stop_token stop_token) {
      return stop_token.stop_requested() ? IoResult<void>::Success() : self->Close();
    });
#endif
  }

  // In-flight work retains the backend and releases the descriptor after the native operation returns.
  void Abort() noexcept override {}

private:
  ReferenceStreamCoordination coordinate_;
  ReferenceDescriptor output_;
  [[maybe_unused]] bool persist_ = false;
#if !defined(__EMSCRIPTEN__)
  WorkerSequence operations_;
#endif
};

std::uint64_t TransferReference(int source, int destination, const std::atomic<bool>& canceled) {
  // Shared by imports, directory copies, and in-place replacement. Account bytes from completed
  // reads/writes rather than metadata, and drain short writes before reusing the bounded buffer.
  // The caller owns descriptor closure and any final rename; reaching EOF alone does not finalize output.
  std::array<char, 64 * 1024> buffer;
  std::uint64_t bytes = 0;
  while (!canceled.load()) {
#if defined(_WIN32)
    const int count = _read(source, buffer.data(), static_cast<unsigned int>(buffer.size()));
#else
    const ssize_t count = read(source, buffer.data(), buffer.size());
#endif
    if (count < 0 && errno == EINTR) {
      continue;
    }
    CheckLocalIo(count >= 0);
    if (count == 0) {
      return bytes;
    }
    std::size_t position = 0;
    while (position < static_cast<std::size_t>(count)) {
      CheckReference(!canceled.load(), IoErrorCode::Io);
#if defined(_WIN32)
      const int written = _write(destination, buffer.data() + position, static_cast<unsigned int>(count - position));
#else
      const ssize_t written = write(destination, buffer.data() + position, static_cast<std::size_t>(count) - position);
#endif
      if (written < 0 && errno == EINTR) {
        continue;
      }
      CheckLocalIo(written > 0);
      position += static_cast<std::size_t>(written);
    }
    CheckReference(static_cast<std::uint64_t>(count) <= std::numeric_limits<std::uint64_t>::max() - bytes,
                   IoErrorCode::TooLarge);
    bytes += static_cast<std::uint64_t>(count);
  }
  throw ReferenceFailure(IoErrorCode::Io);
}

#if defined(__OHOS__)
std::uint64_t TransferReference(InputStream& input, ReferenceDescriptor target, const std::atomic<bool>& canceled) {
  auto coordinate = [&canceled](const auto& operation) {
    CheckReference(!canceled.load(), IoErrorCode::Io);
    operation();
  };
  auto output = StreamAccess::MakeOutputStream(
      std::make_shared<ReferenceOutputStreamBackend>(std::move(target), coordinate, false));
  std::array<std::byte, 64 * 1024> buffer;
  auto copied = input.CopyTo(output, buffer);
  if (!copied.Succeeded()) {
    throw ReferenceFailure(copied.Error().code);
  }
  auto closed = output.Close();
  if (!closed.Succeeded()) {
    throw ReferenceFailure(closed.Error().code);
  }
  return copied.Value();
}
#endif

void CheckReferenceChildName(std::string_view name) {
  CheckReference(IsValidReferenceChildName(name), IoErrorCode::Unsupported);
#if defined(_WIN32)
  CheckReference(name.back() != '.' && name.back() != ' ' && name.find_first_of("<>:\"|?*") == std::string_view::npos &&
                     std::none_of(name.begin(), name.end(), [](unsigned char value) { return value < 0x20; }),
                 IoErrorCode::Unsupported);
  std::string stem(name.substr(0, name.find('.')));
  for (char& value : stem) {
    if (value >= 'a' && value <= 'z') {
      value -= 'a' - 'A';
    }
  }
  const bool device =
      stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
      (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem[3] >= '1' && stem[3] <= '9');
  CheckReference(!device, IoErrorCode::Unsupported);
#endif
}

std::string TemporaryReferenceName() {
  static std::atomic<std::uint64_t> sequence{0};
  return ".huxerui-copy-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
         std::to_string(sequence.fetch_add(1));
}

#if !defined(_WIN32)
// Overwrites stage a sibling file and replace the original only after transfer and close succeed.
std::uint64_t WriteReferenceChild(int directory, const std::string& name, bool existed,
                                  const std::atomic<bool>& canceled, auto write) {
  const std::string output_name = existed ? TemporaryReferenceName() : name;
  ReferenceDescriptor output(
      openat(directory, output_name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0666));
  CheckLocalIo(output.Get() >= 0);
  try {
    const auto bytes = write(std::move(output));
    CheckReference(!canceled.load(), IoErrorCode::Io);
    if (existed) {
      struct stat info {};
      CheckLocalIo(fstatat(directory, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0);
      CheckReference(S_ISREG(info.st_mode), IoErrorCode::AlreadyExists);
      CheckLocalIo(renameat(directory, output_name.c_str(), directory, name.c_str()) == 0);
    }
    return bytes;
  } catch (...) {
    if (existed) {
      unlinkat(directory, output_name.c_str(), 0);
    }
    throw;
  }
}
#endif

#if defined(_WIN32)
bool ReferenceIsLink(HANDLE handle, DWORD attributes) {
  if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
    return false;
  }
  FILE_ATTRIBUTE_TAG_INFO tag{};
  return !GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tag, sizeof(tag)) ||
         IsReparseTagNameSurrogate(tag.ReparseTag);
}

void CheckReferenceStatus(NTSTATUS status) {
  if (status >= 0) {
    return;
  }
  static const auto status_to_error = reinterpret_cast<decltype(&RtlNtStatusToDosError)>(
      GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlNtStatusToDosError"));
  CheckReference(status_to_error != nullptr, IoErrorCode::Unsupported);
  const auto error = status_to_error(status);
  CheckReference(error != ERROR_DIRECTORY, IoErrorCode::NotDirectory);
  throw ReferenceFailure(IoErrorCategory(std::error_code(error, std::system_category())));
}

class ReferenceHandle final {
public:
  explicit ReferenceHandle(HANDLE value = INVALID_HANDLE_VALUE) : value_(value) {}
  ~ReferenceHandle() { if (value_ != INVALID_HANDLE_VALUE) { CloseHandle(value_); } }
  ReferenceHandle(const ReferenceHandle&) = delete;
  ReferenceHandle& operator=(const ReferenceHandle&) = delete;
  ReferenceHandle(ReferenceHandle&& other) noexcept : value_(other.Release()) {}
  ReferenceHandle& operator=(ReferenceHandle&& other) noexcept {
    if (this != &other) {
      ReferenceHandle previous(std::exchange(value_, other.Release()));
    }
    return *this;
  }

  HANDLE Get() const { return value_; }

  [[nodiscard]] HANDLE Release() { return std::exchange(value_, INVALID_HANDLE_VALUE); }

private:
  HANDLE value_;
};

void CheckReferenceDirectory(HANDLE handle) {
  const auto info = ReferenceInformation(handle);
  CheckReference((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, IoErrorCode::NotDirectory);
  CheckReference(!ReferenceIsLink(handle, info.dwFileAttributes), IoErrorCode::Unsupported);
}

ReferenceHandle OpenReference(HANDLE parent, std::wstring_view name, ACCESS_MASK access,
                              ULONG disposition = FILE_OPEN, ULONG options = 0, bool* created = nullptr) {
  static const auto create_file =
      reinterpret_cast<decltype(&NtCreateFile)>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateFile"));
  CheckReference(create_file != nullptr, IoErrorCode::Unsupported);
  UNICODE_STRING child{};
  child.Buffer = const_cast<PWSTR>(name.data());
  child.Length = child.MaximumLength = static_cast<USHORT>(name.size() * sizeof(wchar_t));
  OBJECT_ATTRIBUTES attributes{};
  attributes.Length = sizeof(attributes);
  attributes.RootDirectory = parent;
  attributes.ObjectName = &child;
  attributes.Attributes = OBJ_CASE_INSENSITIVE;
  IO_STATUS_BLOCK io{};
  HANDLE raw = INVALID_HANDLE_VALUE;
  const NTSTATUS status = create_file(&raw, access | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &attributes, &io, nullptr,
                                     FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     disposition, options | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT,
                                     nullptr, 0);
  CheckReferenceStatus(status);
  if (created) { *created = io.Information == FILE_CREATED; }
  return ReferenceHandle(raw);
}

// Resolve exactly one child against an already opened directory, never its reconstructed path.
// FILE_OPEN_REPARSE_POINT leaves a junction/symlink as an object we can reject before traversing it.
// A changed directory name or reparse tag cannot make a later child open restart at the old path.
ReferenceHandle OpenReferenceChild(HANDLE parent, std::wstring_view name, ACCESS_MASK access,
                                   ULONG disposition = FILE_OPEN, ULONG options = 0, bool* created = nullptr) {
  CheckReferenceDirectory(parent);
  CheckReference(!name.empty() && name != L"." && name != L".." &&
                     name.find_first_of(L"/\\:") == std::wstring_view::npos &&
                     name.find(L'\0') == std::wstring_view::npos &&
                     name.size() <= std::numeric_limits<USHORT>::max() / sizeof(wchar_t),
                 IoErrorCode::Unsupported);
  return OpenReference(parent, name, access, disposition, options, created);
}

ReferenceHandle ReopenReference(HANDLE handle, ACCESS_MASK access) {
  // An empty relative name reopens the retained object, including directories, with an independent cursor.
  return OpenReference(handle, L"", access);
}

int AdoptFileDescriptor(ReferenceHandle handle, int access) {
  const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle.Get()), _O_BINARY | access);
  CheckLocalIo(descriptor >= 0);
  // The CRT descriptor now owns the native handle.
  HUXERUI_DISCARD(handle.Release());
  return descriptor;
}

int ReferenceFileDescriptor(ReferenceHandle handle, int access) {
  const auto info = ReferenceInformation(handle.Get());
  CheckReference(!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                     !ReferenceIsLink(handle.Get(), info.dwFileAttributes),
                 IoErrorCode::Unsupported);
  return AdoptFileDescriptor(std::move(handle), access);
}

// Names are used only for metadata and root-containment checks, never to reopen, rename, or delete.
// NT volume names keep local mount aliases comparable without requiring a drive letter or volume GUID.
std::wstring ReferencePath(HANDLE handle) {
  constexpr DWORD flags = FILE_NAME_NORMALIZED | VOLUME_NAME_NT;
  const DWORD size = GetFinalPathNameByHandleW(handle, nullptr, 0, flags);
  CheckReferenceIo(size != 0);
  std::wstring path(size, L'\0');
  const DWORD count = GetFinalPathNameByHandleW(handle, path.data(), size, flags);
  CheckReference(count != 0 && count < size, IoErrorCode::Unsupported);
  path.resize(count);
  return path;
}

void RenameReference(HANDLE file, HANDLE parent, std::wstring_view name) {
  {
    ReferenceHandle target = OpenReferenceChild(parent, name, FILE_READ_ATTRIBUTES);
    const auto attributes = ReferenceInformation(target.Get()).dwFileAttributes;
    CheckReference(!(attributes & FILE_ATTRIBUTE_DIRECTORY) && !ReferenceIsLink(target.Get(), attributes),
                   IoErrorCode::AlreadyExists);
  }
  // Windows can reject replacement while the target's inspection handle remains open.
  const std::size_t size = sizeof(FILE_RENAME_INFO) + name.size() * sizeof(wchar_t);
  std::vector<std::byte> buffer(size);
  auto* info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
  info->ReplaceIfExists = TRUE;
  info->RootDirectory = parent;
  info->FileNameLength = static_cast<DWORD>(name.size() * sizeof(wchar_t));
  std::memcpy(info->FileName, name.data(), info->FileNameLength);
  // Use the native rename class to keep the destination relative to the retained directory handle.
  using SetInformationFile = NTSTATUS(NTAPI*)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);
  static const auto set_information =
      reinterpret_cast<SetInformationFile>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetInformationFile"));
  CheckReference(set_information != nullptr, IoErrorCode::Unsupported);
  // `const`, not `constexpr`: FileRenameInformation is 10, but winternl.h's
  // FILE_INFORMATION_CLASS declares only a handful of enumerators and has no
  // fixed underlying type, so 10 lies outside the range the enum can represent.
  // Clang therefore refuses the cast in a constant expression ("must be
  // initialized by a constant expression"); MSVC accepts it. The runtime cast
  // is what both compilers emit either way.
  const auto rename_information = static_cast<FILE_INFORMATION_CLASS>(10);
  IO_STATUS_BLOCK io{};
  CheckReferenceStatus(set_information(file, &io, info, static_cast<ULONG>(size), rename_information));
}

int DescriptorAccess(FileAccessMode access) {
  return access == FileAccessMode::ReadOnly ? _O_RDONLY
         : access == FileAccessMode::WriteOnly ? _O_WRONLY : _O_RDWR;
}

DWORD NativeAccess(FileAccessMode access) {
  return (access == FileAccessMode::WriteOnly ? 0 : GENERIC_READ) |
         (access == FileAccessMode::ReadOnly ? 0 : GENERIC_WRITE);
}
#else
int DescriptorAccess(FileAccessMode access) {
  return access == FileAccessMode::ReadOnly ? O_RDONLY
         : access == FileAccessMode::WriteOnly ? O_WRONLY : O_RDWR;
}
#endif

void TruncateDescriptor(int descriptor) {
#if defined(_WIN32)
  const auto error = _chsize_s(descriptor, 0);
  if (error != 0) {
    throw std::system_error(error, std::generic_category());
  }
#elif defined(__ANDROID__) && !defined(__LP64__)
  CheckLocalIo(ftruncate64(descriptor, 0) == 0);
#else
  CheckLocalIo(ftruncate(descriptor, 0) == 0);
#endif
}

} // namespace

ReferenceDescriptor OpenRandomAccessFileDescriptor(std::string_view path, FileAccessMode access, FileOpenMode mode) {
  const auto native_path = PlatformPath(path);
#if defined(_WIN32)
  ReferenceHandle handle(CreateFileW(
      native_path.c_str(), NativeAccess(access) | FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      mode == FileOpenMode::CreateNew ? CREATE_NEW : OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  CheckReferenceIo(handle.Get() != INVALID_HANDLE_VALUE);
  return ReferenceDescriptor(AdoptFileDescriptor(std::move(handle), DescriptorAccess(access)));
#else
  const int creation = mode == FileOpenMode::CreateNew ? O_CREAT | O_EXCL : 0;
  // A FIFO must return from open so validation can reject it without waiting for another endpoint.
  const int flags = DescriptorAccess(access) | creation | O_CLOEXEC | O_NONBLOCK;
  ReferenceDescriptor descriptor(open(native_path.c_str(), flags, 0666));
  CheckLocalIo(descriptor.Get() >= 0);
  return descriptor;
#endif
}

void PrepareRandomAccessDescriptor(int descriptor, FileAccessMode access, FileOpenMode mode,
                                   bool require_exact_access) {
  // A provider may supply a sequential endpoint or weaker access than requested. Validate the
  // acquired descriptor before making any destructive change to it.
#if defined(_WIN32)
  HUXERUI_UNUSED(access);
  HUXERUI_UNUSED(require_exact_access);
  const auto handle = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor));
  CheckReference(GetFileType(handle) == FILE_TYPE_DISK, IoErrorCode::Unsupported);
  CheckReference(!(ReferenceInformation(handle).dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY), IoErrorCode::IsDirectory);
#else
  const auto info = GetDescriptorInfo(descriptor);
  CheckReference(!S_ISDIR(info.st_mode), IoErrorCode::IsDirectory);
  CheckReference(S_ISREG(info.st_mode), IoErrorCode::Unsupported);
  const int flags = fcntl(descriptor, F_GETFL);
  CheckLocalIo(flags >= 0);
  const int actual_access = flags & O_ACCMODE;
  CheckReference(access == FileAccessMode::WriteOnly || actual_access != O_WRONLY, IoErrorCode::PermissionDenied);
  CheckReference(access == FileAccessMode::ReadOnly || actual_access != O_RDONLY, IoErrorCode::PermissionDenied);
  // A borrowed fd exposes its native access directly, outside the stream's read and write checks.
  CheckReference(!require_exact_access || actual_access == DescriptorAccess(access), IoErrorCode::Unsupported);
  // Some systems make pwrite append on an O_APPEND descriptor regardless of the requested offset.
  CheckReference(access == FileAccessMode::ReadOnly || !(flags & O_APPEND), IoErrorCode::Unsupported);
  // Providers can return a descriptor whose reported type does not establish seekability.
#if defined(__ANDROID__) && !defined(__LP64__)
  CheckReference(lseek64(descriptor, 0, SEEK_CUR) >= 0, IoErrorCode::Unsupported);
#else
  CheckReference(lseek(descriptor, 0, SEEK_CUR) >= 0, IoErrorCode::Unsupported);
#endif
#endif
  if (mode == FileOpenMode::TruncateExisting) {
    TruncateDescriptor(descriptor);
  }
}

std::uint64_t DescriptorSize(int descriptor) {
#if defined(_WIN32)
  LARGE_INTEGER size{};
  CheckReferenceIo(GetFileSizeEx(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor)), &size));
  return static_cast<std::uint64_t>(size.QuadPart);
#else
  return static_cast<std::uint64_t>(GetDescriptorInfo(descriptor).st_size);
#endif
}

#if !defined(__EMSCRIPTEN__)
BufferReference MapReadOnlyDescriptor(int descriptor, std::shared_ptr<const void> owner) {
  PrepareRandomAccessDescriptor(descriptor, FileAccessMode::ReadOnly, FileOpenMode::OpenExisting);
  // Use the opened file's current length. Picker metadata may be stale or unavailable.
  const auto length = DescriptorSize(descriptor);
  if (length == 0) {
    return {};
  }
  CheckReference(length <= std::numeric_limits<std::ptrdiff_t>::max(), IoErrorCode::TooLarge);
  const auto size = static_cast<std::size_t>(length);
#if defined(_WIN32)
  const auto file = reinterpret_cast<HANDLE>(_get_osfhandle(descriptor));
  HANDLE section = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
  CheckReferenceIo(section != nullptr);
  ReferenceHandle mapping(section);
  void* address = MapViewOfFile(mapping.Get(), FILE_MAP_READ, 0, 0, size);
  CheckReferenceIo(address != nullptr);
  std::shared_ptr<const void> view(address, [owner = std::move(owner)](void* data) {
    UnmapViewOfFile(data);
  });
#else
  void* address = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, descriptor, 0);
  if (address == MAP_FAILED) {
    CheckReference(errno != ENODEV && errno != EINVAL && errno != ENOSYS, IoErrorCode::Unsupported);
    CheckReference(errno != ENOMEM, IoErrorCode::TooLarge);
    CheckLocalIo(false);
  }
  std::shared_ptr<const void> view(address, [owner = std::move(owner), size](void* data) {
    munmap(data, size);
  });
#endif
  return BufferReference({static_cast<const std::byte*>(address), size}, std::move(view));
}
#endif

// Path-backed grants and application-local copy destinations share this implementation. Apple access
// owners are retained by coordination_; directory children share anchor_ and the original write limit.
// AsFile exposes only the stored path; reference I/O still uses coordination and grant-relative access.
class LocalFileReferenceBackend final : public FileReferenceBackend,
                                        public std::enable_shared_from_this<LocalFileReferenceBackend> {
public:
  LocalFileReferenceBackend(File file, bool writable, FileReferenceCoordination coordination = {},
                            FileReferenceBookmark bookmark = {}, std::shared_ptr<const void> storage = {});
#if !defined(_WIN32)
  LocalFileReferenceBackend(std::string name, ReferenceDescriptor directory, bool writable,
                            FileReferenceBookmark bookmark);
#endif
  ~LocalFileReferenceBackend() override;

  FileReference Reference(std::optional<std::string> content_type = {});

  FileReferenceMetadata Metadata(std::string* entry_key = nullptr, int parent_descriptor = -1) const;

  std::string EntryKey() const override;

  std::optional<File> AsFile() const override;

  IoResult<Bytes> MakeBookmark() override;

  IoResult<InputStream> OpenReadSync() override;

  IoResult<OutputStream> OpenWriteSync() override;

  IoResult<RandomAccessStream> OpenRandomAccessSync(FileAccessMode access, FileOpenMode mode) override;

  IoResult<BufferReference> MapReadOnlySync() override;

  IoResult<Bytes> ReadBytesSync() override;

  IoResult<std::vector<FileReference>> ListChildrenSync() override;

  IoResult<FileReference> CreateDirectorySync(std::string_view name) override;

  std::function<void()> OpenRead(FileReferenceInputStreamCompletion completion) override;

  std::function<void()> OpenWrite(FileReferenceOutputStreamCompletion completion) override;

  std::function<void()> ReadBytes(FileReferenceBytesCompletion completion) override;

  std::function<void()> ImportTo(File destination, bool overwrite,
                                 FileReferenceCompletion<std::uint64_t> completion) override;

  std::function<void()> ReplaceWith(File source, FileReferenceBoolCompletion completion) override;

  std::function<void()> ListChildren(FileReferenceCompletion<std::vector<FileReference>> completion) override;

  std::function<void()> FindChild(std::string name,
                                  FileReferenceCompletion<std::optional<FileReference>> completion) override;

  std::function<void()> CreateDirectory(std::string name,
                                        FileReferenceCompletion<FileReferenceWriteResult> completion) override;

  std::function<void()> CopyFileFrom(FileReferenceSource source, std::string name, bool overwrite,
                                     std::optional<FileReference> existing,
                                     FileReferenceCompletion<FileReferenceWriteResult> completion) override;

  std::function<void()> CheckCopyDestination(FileReferenceSource destination,
                                             FileReferenceCompletion<bool> completion) override;

private:
  friend Task<IoResult<std::shared_ptr<FileReferenceBackend>>> MakeLocalDirectoryBackend(File directory);

  LocalFileReferenceBackend(const LocalFileReferenceBackend& parent, std::string name, int parent_descriptor);

  std::shared_ptr<LocalFileReferenceBackend> ChildBackend(std::string name, int parent_descriptor = -1);

  void Coordinate(bool writing, const std::function<void()>& operation);

  bool NeedsPersistence() const noexcept;

  InputStream OpenInput(const std::atomic<bool>& canceled);

  std::shared_ptr<ReferenceOutputStreamBackend> OpenOutput(const std::atomic<bool>& canceled);

  std::vector<FileReference> ReadChildren(const std::atomic<bool>& canceled);

  FileReferenceWriteResult CreateChildDirectory(const std::string& name,
                                                              const std::atomic<bool>& canceled);

  Bytes ReadAll(const std::atomic<bool>& canceled);

  ReferenceStreamCoordination StreamCoordination(bool writing);

  struct Anchor;
  std::optional<File> path_;
  FileReferenceCoordination coordination_;
  FileReferenceBookmark bookmark_;
  std::shared_ptr<const void> storage_;
  bool writable_;
  std::shared_ptr<Anchor> anchor_;
  std::string relative_;
  std::string entry_key_;
  FileReferenceMetadata metadata_;
#if defined(_WIN32)
  ReferenceHandle OpenNative(ACCESS_MASK access = FILE_READ_ATTRIBUTES) const;
#else
  int OpenDirectory() const;
#endif

  int OpenFile(FileAccessMode access = FileAccessMode::ReadOnly) const;

  FileReferenceWriteResult CopyFromLocal(LocalFileReferenceBackend& source, const std::string& name,
                                                       bool overwrite, const std::atomic<bool>& canceled);
};

struct LocalFileReferenceBackend::Anchor {
#if defined(_WIN32)
  explicit Anchor(const File& file)
      : handle(CreateFileW(PlatformPath(file.Path()).c_str(), FILE_READ_ATTRIBUTES,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)) {
    CheckReferenceIo(handle.Get() != INVALID_HANDLE_VALUE);
    const auto info = ReferenceInformation(handle.Get());
    CheckReference(!ReferenceIsLink(handle.Get(), info.dwFileAttributes), IoErrorCode::Unsupported);
  }
  ReferenceHandle handle;
#else
  explicit Anchor(const File& directory)
      : descriptor(open(directory.Path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)) {
    CheckLocalIo(descriptor.Get() >= 0);
  }
  explicit Anchor(ReferenceDescriptor directory) : descriptor(std::move(directory)) {}
  ReferenceDescriptor descriptor;
#endif
};

LocalFileReferenceBackend::LocalFileReferenceBackend(
    File file, bool writable, FileReferenceCoordination coordination, FileReferenceBookmark bookmark,
    std::shared_ptr<const void> storage
) : coordination_(std::move(coordination)), bookmark_(std::move(bookmark)),
    storage_(std::move(storage)), writable_(writable) {
  const fs::path canonical = fs::canonical(PlatformPath(file.Path()));
  path_.emplace(PublicPath(canonical));
  metadata_.name = path_->Name();
  if (metadata_.name.empty()) {
    metadata_.name = "/";
  }
#if defined(_WIN32)
  // A metadata-only anchor preserves the selected object, including an individually selected file,
  // without requiring parent enumeration/creation rights. Its lifetime can still block ancestor renames.
  anchor_ = std::make_shared<Anchor>(*path_);
#else
  const bool directory = fs::is_directory(canonical);
  if (directory) {
    // A directory grant anchors descendant resolution. A separately selected file must not require
    // opening its parent for enumeration or obtaining authority to replace its directory entry.
    anchor_ = std::make_shared<Anchor>(*path_);
  }
  relative_ = directory ? std::string{} : path_->Name();
#endif
  metadata_ = Metadata(&entry_key_);
}

#if !defined(_WIN32)
LocalFileReferenceBackend::LocalFileReferenceBackend(std::string name, ReferenceDescriptor directory, bool writable,
                                                     FileReferenceBookmark bookmark)
    : bookmark_(std::move(bookmark)), writable_(writable), anchor_(std::make_shared<Anchor>(std::move(directory))),
      metadata_{.name = std::move(name)} {
  metadata_ = Metadata(&entry_key_);
  CheckReference(metadata_.type == FileType::Directory, IoErrorCode::NotDirectory);
}
#endif

LocalFileReferenceBackend::LocalFileReferenceBackend(const LocalFileReferenceBackend& parent, std::string name,
                                                     int parent_descriptor)
    : path_(parent.path_ ? std::optional{parent.path_->Child(name)} : std::nullopt),
      coordination_(parent.coordination_), storage_(parent.storage_), writable_(parent.writable_),
      anchor_(parent.anchor_), relative_(parent.relative_.empty() ? name : parent.relative_ + "/" + name),
      metadata_{.name = std::move(name)} {
  metadata_ = Metadata(&entry_key_, parent_descriptor);
}

LocalFileReferenceBackend::~LocalFileReferenceBackend() = default;

std::string LocalFileReferenceBackend::EntryKey() const {
  return entry_key_;
}

std::optional<File> LocalFileReferenceBackend::AsFile() const {
  return path_;
}

IoResult<Bytes> LocalFileReferenceBackend::MakeBookmark() {
  return bookmark_ ? bookmark_() : FileReferenceBackend::MakeBookmark();
}

ReferenceStreamCoordination LocalFileReferenceBackend::StreamCoordination(bool writing) {
  return [self = shared_from_this(), writing](const std::function<void()>& operation) {
    self->Coordinate(writing, operation);
  };
}

InputStream LocalFileReferenceBackend::OpenInput(const std::atomic<bool>& canceled) {
  std::shared_ptr<InputStreamBackend> stream;
  Coordinate(false, [&] {
    const auto type = Metadata().type;
    CheckReference(type == FileType::File, type == FileType::Directory ? IoErrorCode::IsDirectory
                                                                      : IoErrorCode::Unsupported);
    CheckReference(!canceled.load(), IoErrorCode::Io);
    ReferenceDescriptor input(OpenFile());
    stream = std::make_shared<ReferenceInputStreamBackend>(std::move(input), StreamCoordination(false));
  });
  CheckReference(stream != nullptr, IoErrorCode::Io);
  return StreamAccess::MakeInputStream(std::move(stream));
}

std::shared_ptr<ReferenceOutputStreamBackend> LocalFileReferenceBackend::OpenOutput(const std::atomic<bool>& canceled) {
  std::shared_ptr<ReferenceOutputStreamBackend> stream;
  Coordinate(true, [&] {
    const auto type = Metadata().type;
    CheckReference(type == FileType::File, type == FileType::Directory ? IoErrorCode::IsDirectory
                                                                      : IoErrorCode::Unsupported);
    CheckReference(writable_, IoErrorCode::PermissionDenied);
    CheckReference(!canceled.load(), IoErrorCode::Io);
    ReferenceDescriptor output(OpenFile(FileAccessMode::WriteOnly));
    TruncateDescriptor(output.Get());
    stream = std::make_shared<ReferenceOutputStreamBackend>(
        std::move(output), StreamCoordination(true), NeedsPersistence());
  });
  CheckReference(stream != nullptr, IoErrorCode::Io);
  return stream;
}

IoResult<InputStream> LocalFileReferenceBackend::OpenReadSync() {
  return LocalReferenceResult<InputStream>([&] { return OpenInput(never_canceled); });
}

IoResult<OutputStream> LocalFileReferenceBackend::OpenWriteSync() {
  if (NeedsPersistence()) {
    return Failure<OutputStream>(IoErrorCode::Unsupported,
                                 "HuxerUI persistent Web files require asynchronous finalization");
  }
  return LocalReferenceResult<OutputStream>([&] {
    return StreamAccess::MakeOutputStream(OpenOutput(never_canceled));
  });
}

IoResult<RandomAccessStream> LocalFileReferenceBackend::OpenRandomAccessSync(FileAccessMode access, FileOpenMode mode) {
  return LocalReferenceResult<RandomAccessStream>([&] {
    const bool writing = access != FileAccessMode::ReadOnly;
    CheckReference(!writing || !NeedsPersistence(), IoErrorCode::Unsupported);
    std::shared_ptr<RandomAccessStreamImpl> stream;
    Coordinate(writing, [&] {
      CheckReference(!writing || writable_, IoErrorCode::PermissionDenied);
      ReferenceDescriptor descriptor(OpenFile(access));
      stream = MakeRandomAccessStreamImpl(std::move(descriptor), access, mode, StreamCoordination(writing));
    });
    CheckReference(stream != nullptr, IoErrorCode::Io);
    return StreamAccess::MakeRandomAccessStream(std::move(stream));
  });
}

IoResult<BufferReference> LocalFileReferenceBackend::MapReadOnlySync() {
#if defined(__EMSCRIPTEN__)
  return FileReferenceBackend::MapReadOnlySync();
#else
  // Page faults can read the file long after a coordinated accessor has returned.
  if (coordination_) {
    return FileReferenceBackend::MapReadOnlySync();
  }
  return LocalReferenceResult<BufferReference>([&] {
    ReferenceDescriptor descriptor(OpenFile());
    return MapReadOnlyDescriptor(descriptor.Get(), shared_from_this());
  });
#endif
}

std::function<void()> LocalFileReferenceBackend::OpenRead(FileReferenceInputStreamCompletion completion) {
  return RunLocalReference<std::shared_ptr<AsyncInputStreamBackend>>(
      [self = shared_from_this()](const auto& canceled) {
        return MakeWorkerAsyncInputBackend(self->OpenInput(canceled));
      },
      std::move(completion));
}

std::function<void()> LocalFileReferenceBackend::OpenWrite(FileReferenceOutputStreamCompletion completion) {
  return RunLocalReference<std::shared_ptr<AsyncOutputStreamBackend>>(
      [self = shared_from_this()](const auto& canceled) { return self->OpenOutput(canceled); },
      std::move(completion));
}

void LocalFileReferenceBackend::Coordinate(bool writing, const std::function<void()>& operation) {
  if (coordination_) {
    const auto* path = &path_.value();
    coordination_(writing ? nullptr : path, writing ? path : nullptr, operation);
  } else {
    operation();
  }
}

bool LocalFileReferenceBackend::NeedsPersistence() const noexcept {
  return path_ && RequiresPersistence(path_->Path());
}

#if defined(_WIN32)
ReferenceHandle LocalFileReferenceBackend::OpenNative(ACCESS_MASK access) const {
  ReferenceHandle current = ReopenReference(anchor_->handle.Get(),
      relative_.empty() ? access : FILE_READ_ATTRIBUTES | FILE_TRAVERSE);
  const fs::path relative = PlatformPath(relative_);
  for (auto segment = relative.begin(); segment != relative.end();) {
    const auto name = segment->native();
    const bool last = ++segment == relative.end();
    current = OpenReferenceChild(current.Get(), name, last ? access : FILE_READ_ATTRIBUTES | FILE_TRAVERSE);
  }
  return current;
}
#else
int LocalFileReferenceBackend::OpenDirectory() const {
  // Open a fresh directory description rather than dup() the anchor: duplicated descriptors share
  // an enumeration offset and would make repeated or concurrent listings consume each other's cursor.
  ReferenceDescriptor current(openat(anchor_->descriptor.Get(), ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  CheckLocalIo(current.Get() >= 0);
  if (!relative_.empty()) {
    for (const fs::path& segment : fs::path(relative_)) {
      ReferenceDescriptor next(openat(current.Get(), segment.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
      if (next.Get() < 0 && (errno == ELOOP || errno == ENOTDIR)) {
        throw ReferenceFailure(IoErrorCode::Unsupported);
      }
      CheckLocalIo(next.Get() >= 0);
      current = std::move(next);
    }
  }
  return current.Release();
}
#endif

int LocalFileReferenceBackend::OpenFile(FileAccessMode access) const {
#if defined(_WIN32)
  return ReferenceFileDescriptor(OpenNative(NativeAccess(access)), DescriptorAccess(access));
#else
  CheckReference(!relative_.empty(), IoErrorCode::IsDirectory);
  ReferenceDescriptor parent(anchor_ ? dup(anchor_->descriptor.Get()) : -1);
  CheckLocalIo(!anchor_ || parent.Get() >= 0);
  const fs::path relative(anchor_ ? relative_ : path_.value().Path());
  if (anchor_) {
    for (const fs::path& segment : relative.parent_path()) {
      ReferenceDescriptor next(openat(parent.Get(), segment.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
      CheckReference(next.Get() >= 0,
                     errno == ELOOP || errno == ENOTDIR ? IoErrorCode::Unsupported : IoErrorCategory(StreamError()));
      parent = std::move(next);
    }
  }
  ReferenceDescriptor descriptor(openat(anchor_ ? parent.Get() : AT_FDCWD,
                                       anchor_ ? relative.filename().c_str() : relative.c_str(),
                                       DescriptorAccess(access) | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
  CheckReference(descriptor.Get() >= 0, errno == ELOOP ? IoErrorCode::Unsupported : IoErrorCategory(StreamError()));
  CheckReference(S_ISREG(GetDescriptorInfo(descriptor.Get()).st_mode), IoErrorCode::Unsupported);
  return descriptor.Release();
#endif
}

FileReferenceMetadata LocalFileReferenceBackend::Metadata(std::string* entry_key, int parent_descriptor) const {
  FileReferenceMetadata result{.name = metadata_.name};
#if defined(_WIN32)
  HUXERUI_UNUSED(parent_descriptor);
  ReferenceHandle handle = OpenNative();
  const auto info = ReferenceInformation(handle.Get());
  if (!relative_.empty()) {
    result.name = PublicPath(fs::path(ReferencePath(handle.Get())).filename());
  }
  const bool link = ReferenceIsLink(handle.Get(), info.dwFileAttributes);
  result.type = link                                                 ? FileType::Other
                : (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? FileType::Directory
                                                                     : FileType::File;
  result.can_write = writable_ && result.type != FileType::Other &&
                     (result.type == FileType::Directory || !(info.dwFileAttributes & FILE_ATTRIBUTE_READONLY));
  if (result.can_write) {
    try {
      const auto writable = ReopenReference(handle.Get(),
          result.type == FileType::Directory ? FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY : FILE_WRITE_DATA);
      result.can_write = writable.Get() != INVALID_HANDLE_VALUE;
    } catch (const ReferenceFailure&) {
      result.can_write = false;
    }
  }
  if (result.type == FileType::File) {
    result.size = (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
  }
  if (entry_key) {
    *entry_key = "local:" + std::to_string(info.dwVolumeSerialNumber) + ":" +
                 std::to_string(info.nFileIndexHigh) + ":" + std::to_string(info.nFileIndexLow);
  }
#else
  ReferenceDescriptor parent(anchor_ ? dup(parent_descriptor >= 0 ? parent_descriptor : anchor_->descriptor.Get())
                                     : -1);
  CheckLocalIo(!anchor_ || parent.Get() >= 0);
  const fs::path relative(relative_);
  if (anchor_ && parent_descriptor < 0) {
    for (const fs::path& segment : relative.parent_path()) {
      ReferenceDescriptor next(openat(parent.Get(), segment.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
      CheckReference(next.Get() >= 0,
                     errno == ELOOP || errno == ENOTDIR ? IoErrorCode::Unsupported : IoErrorCategory(StreamError()));
      parent = std::move(next);
    }
  }
  const std::string name = !anchor_ ? path_.value().Path() : relative_.empty() ? "." : relative.filename().string();
  const int descriptor = anchor_ ? parent.Get() : AT_FDCWD;
  struct stat info {};
  CheckLocalIo(fstatat(descriptor, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0);
  if (entry_key) {
    *entry_key = "local:" + std::to_string(info.st_dev) + ":" + std::to_string(info.st_ino);
  }
  result.type = S_ISDIR(info.st_mode) ? FileType::Directory : S_ISREG(info.st_mode) ? FileType::File : FileType::Other;
  result.can_write =
      writable_ && result.type != FileType::Other &&
      faccessat(descriptor, name.c_str(), W_OK | (result.type == FileType::Directory ? X_OK : 0), 0) == 0;
  if (result.type == FileType::File && info.st_size >= 0) {
    result.size = static_cast<std::uint64_t>(info.st_size);
  }
#if defined(__APPLE__) || defined(__linux__)
  if (anchor_ && !relative_.empty() && parent_descriptor < 0 && result.type != FileType::Other) {
#if defined(__APPLE__)
    ReferenceDescriptor item(openat(descriptor, name.c_str(), O_EVTONLY | O_CLOEXEC | O_NOFOLLOW));
#else
    ReferenceDescriptor item(openat(descriptor, name.c_str(), O_PATH | O_CLOEXEC | O_NOFOLLOW));
#endif
    CheckLocalIo(item.Get() >= 0);
    std::array<char, PATH_MAX> path{};
#if defined(__APPLE__)
    CheckLocalIo(fcntl(item.Get(), F_GETPATH, path.data()) == 0);
#else
    const std::string link = "/proc/self/fd/" + std::to_string(item.Get());
    const ssize_t length = readlink(link.c_str(), path.data(), path.size());
    CheckLocalIo(length >= 0);
    CheckReference(static_cast<std::size_t>(length) < path.size(), IoErrorCode::Unsupported);
#endif
    result.name = fs::path(path.data()).filename().string();
  }
#endif
#endif
  return result;
}

FileReference LocalFileReferenceBackend::Reference(std::optional<std::string> content_type) {
  auto metadata = metadata_;
  if (metadata.type == FileType::File) {
    metadata.content_type = std::move(content_type);
  }
  return MakeFileReference(std::move(metadata), shared_from_this());
}

std::shared_ptr<LocalFileReferenceBackend>
LocalFileReferenceBackend::ChildBackend(std::string name, int parent_descriptor) {
  CheckReferenceChildName(name);
  return std::shared_ptr<LocalFileReferenceBackend>(
      new LocalFileReferenceBackend(*this, std::move(name), parent_descriptor));
}

std::vector<FileReference> LocalFileReferenceBackend::ReadChildren(const std::atomic<bool>& canceled) {
  std::vector<FileReference> children;
  Coordinate(false, [&] {
    CheckReference(Metadata().type == FileType::Directory, IoErrorCode::NotDirectory);
#if defined(_WIN32)
    ReferenceHandle directory = OpenNative(FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES);
    CheckReferenceDirectory(directory.Get());
    alignas(FILE_ID_BOTH_DIR_INFO) std::array<std::byte, 64 * 1024> buffer{};
    while (true) {
      CheckReference(!canceled.load(), IoErrorCode::Io);
      if (!GetFileInformationByHandleEx(directory.Get(), FileIdBothDirectoryInfo, buffer.data(),
                                        static_cast<DWORD>(buffer.size()))) {
        if (GetLastError() == ERROR_NO_MORE_FILES) { break; }
        CheckReferenceIo(false);
      }
      std::size_t offset = 0;
      while (true) {
        CheckReference(!canceled.load(), IoErrorCode::Io);
        constexpr std::size_t header_size = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
        CheckReference(offset <= buffer.size() - header_size, IoErrorCode::Io);
        const auto* entry = reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(buffer.data() + offset);
        CheckReference(entry->FileNameLength % sizeof(wchar_t) == 0 &&
                           entry->FileNameLength <= buffer.size() - offset - header_size,
                       IoErrorCode::Io);
        const std::wstring_view native_name(entry->FileName, entry->FileNameLength / sizeof(wchar_t));
        if (native_name != L"." && native_name != L"..") {
          const std::string name = PublicPath(fs::path(native_name));
          CheckReferenceChildName(name);
          children.push_back(ChildBackend(name)->Reference());
        }
        if (entry->NextEntryOffset == 0) { break; }
        CheckReference(entry->NextEntryOffset >= header_size + entry->FileNameLength &&
                           entry->NextEntryOffset % alignof(FILE_ID_BOTH_DIR_INFO) == 0 &&
                           entry->NextEntryOffset <= buffer.size() - offset,
                       IoErrorCode::Io);
        offset += entry->NextEntryOffset;
      }
    }
#else
    const int descriptor = OpenDirectory();
    DIR* raw = fdopendir(descriptor);
    if (!raw) {
      close(descriptor);
      CheckLocalIo(false);
    }
    std::unique_ptr<DIR, decltype(&closedir)> directory(raw, closedir);
    while (true) {
      CheckReference(!canceled.load(), IoErrorCode::Io);
      errno = 0;
      const dirent* entry = readdir(directory.get());
      if (!entry) {
        CheckLocalIo(errno == 0);
        break;
      }
      const std::string name(entry->d_name);
      if (name == "." || name == "..") {
        continue;
      }
      CheckReferenceChildName(name);
      children.push_back(ChildBackend(name, dirfd(directory.get()))->Reference());
    }
#endif
  });
  return children;
}

IoResult<std::vector<FileReference>> LocalFileReferenceBackend::ListChildrenSync() {
  return LocalReferenceResult<std::vector<FileReference>>([&] { return ReadChildren(never_canceled); });
}

std::function<void()>
LocalFileReferenceBackend::ListChildren(FileReferenceCompletion<std::vector<FileReference>> completion) {
  return RunLocalReference<std::vector<FileReference>>(
      [self = shared_from_this()](const auto& canceled) { return self->ReadChildren(canceled); },
      std::move(completion));
}

std::function<void()>
LocalFileReferenceBackend::FindChild(std::string name,
                                     FileReferenceCompletion<std::optional<FileReference>> completion) {
  return RunLocalReference<std::optional<FileReference>>(
      [self = shared_from_this(), name = std::move(name)](const auto&) {
        std::optional<FileReference> result;
        self->Coordinate(false, [&] {
          CheckReferenceChildName(name);
          CheckReference(self->Metadata().type == FileType::Directory, IoErrorCode::NotDirectory);
          try {
            result = self->ChildBackend(name)->Reference();
          } catch (const ReferenceFailure& error) {
            if (error.code != IoErrorCode::NotFound) {
              throw;
            }
          }
        });
        return result;
      },
      std::move(completion));
}

FileReferenceWriteResult LocalFileReferenceBackend::CreateChildDirectory(const std::string& name,
                                                                         const std::atomic<bool>& canceled) {
  std::optional<FileReferenceWriteResult> result;
  Coordinate(true, [&] {
    CheckReference(Metadata().type == FileType::Directory, IoErrorCode::NotDirectory);
    CheckReference(writable_, IoErrorCode::PermissionDenied);
    CheckReferenceChildName(name);
    CheckReference(!canceled.load(), IoErrorCode::Io);
    bool created = false;
#if defined(_WIN32)
    ReferenceHandle directory = OpenNative(FILE_READ_ATTRIBUTES | FILE_TRAVERSE);
    try {
      auto child = OpenReferenceChild(directory.Get(), PlatformPath(name).native(), FILE_READ_ATTRIBUTES,
                                       FILE_OPEN_IF, FILE_DIRECTORY_FILE, &created);
      CheckReferenceDirectory(child.Get());
    } catch (const ReferenceFailure& error) {
      throw ReferenceFailure(error.code == IoErrorCode::NotDirectory ? IoErrorCode::AlreadyExists : error.code);
    }
#else
    ReferenceDescriptor directory(OpenDirectory());
    created = mkdirat(directory.Get(), name.c_str(), 0777) == 0;
    if (!created && errno != EEXIST) { CheckLocalIo(false); }
#endif
    FileReference reference = ChildBackend(name)->Reference();
    CheckReference(reference.Type() == FileType::Directory, IoErrorCode::AlreadyExists);
    CheckReference(reference.Name() == name, IoErrorCode::Unsupported);
    result.emplace(std::move(reference), 0, created);
  });
  CheckReference(result.has_value(), IoErrorCode::Io);
  return std::move(*result);
}

IoResult<FileReference> LocalFileReferenceBackend::CreateDirectorySync(std::string_view name) {
  if (NeedsPersistence()) {
    return Failure<FileReference>(IoErrorCode::Unsupported,
                                  "HuxerUI persistent Web files require asynchronous finalization");
  }
  return LocalReferenceResult<FileReference>([&] {
    return CreateChildDirectory(std::string(name), never_canceled).reference;
  });
}

std::function<void()>
LocalFileReferenceBackend::CreateDirectory(std::string name,
                                           FileReferenceCompletion<FileReferenceWriteResult> completion) {
  return RunLocalReference<FileReferenceWriteResult>(
      [self = shared_from_this(), name = std::move(name)](const auto& canceled) {
        return self->CreateChildDirectory(name, canceled);
      },
      std::move(completion), NeedsPersistence());
}

std::function<void()> LocalFileReferenceBackend::CheckCopyDestination(FileReferenceSource destination,
                                                                      FileReferenceCompletion<bool> completion) {
  return RunLocalReference<bool>(
      [self = shared_from_this(), destination = std::move(destination)](const auto&) {
        std::optional<File> target;
        std::shared_ptr<LocalFileReferenceBackend> local;
        if (const auto* file = std::get_if<File>(&destination)) {
          target = *file;
        } else if ((local = std::dynamic_pointer_cast<LocalFileReferenceBackend>(std::get<1>(destination)))) {
          target = local->path_;
          CheckReference(local->Metadata().type == FileType::Directory, IoErrorCode::NotDirectory);
        }
        CheckReference(local || target, IoErrorCode::Unsupported);
        CheckReference(self->Metadata().type == FileType::Directory, IoErrorCode::NotDirectory);
#if defined(_WIN32)
        if (!local) { local = std::make_shared<LocalFileReferenceBackend>(*target, false); }
        ReferenceHandle source_handle = self->OpenNative();
        ReferenceHandle target_handle = local->OpenNative();
        CheckReferenceDirectory(source_handle.Get());
        CheckReferenceDirectory(target_handle.Get());
        const auto source_info = ReferenceInformation(source_handle.Get());
        const auto target_info = ReferenceInformation(target_handle.Get());
        if (source_info.dwVolumeSerialNumber == target_info.dwVolumeSerialNumber &&
            source_info.nFileIndexHigh == target_info.nFileIndexHigh &&
            source_info.nFileIndexLow == target_info.nFileIndexLow) {
          return false;
        }
        const std::wstring source_path = ReferencePath(source_handle.Get());
        const std::wstring target_path = ReferencePath(target_handle.Get());
        const auto contains = [](std::wstring_view parent, std::wstring_view child) {
          while (!parent.empty() && parent.back() == L'\\') { parent.remove_suffix(1); }
          CheckReference(!parent.empty() && parent.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max()),
                         IoErrorCode::Unsupported);
          if (child.size() < parent.size()) { return false; }
          const int compared = CompareStringOrdinal(parent.data(), static_cast<int>(parent.size()), child.data(),
                                                    static_cast<int>(parent.size()), TRUE);
          CheckReferenceIo(compared != 0);
          return compared == CSTR_EQUAL && (child.size() == parent.size() || child[parent.size()] == L'\\');
        };
#else
        if (!self->path_ || !target) {
          if (!local) {
            local = std::make_shared<LocalFileReferenceBackend>(*target, false);
          }
          ReferenceDescriptor source_directory(self->OpenDirectory());
          ReferenceDescriptor target_directory(local->OpenDirectory());
          const auto source_info = GetDescriptorInfo(source_directory.Get());
          const auto target_info = GetDescriptorInfo(target_directory.Get());
          const auto same = [](const DescriptorInfo& first, const DescriptorInfo& second) {
            return first.st_dev == second.st_dev && first.st_ino == second.st_ino;
          };
          // The grant may have no path. Walk the opened directories' ancestry using their filesystem identities.
          const auto contains = [&same](const DescriptorInfo& ancestor, ReferenceDescriptor directory,
                                        DescriptorInfo current) {
#if defined(O_SEARCH)
            constexpr int access = O_SEARCH;
#else
            constexpr int access = O_RDONLY;
#endif
            while (!same(ancestor, current)) {
              ReferenceDescriptor parent(openat(directory.Get(), "..", access | O_DIRECTORY | O_CLOEXEC));
              CheckLocalIo(parent.Get() >= 0);
              const auto parent_info = GetDescriptorInfo(parent.Get());
              if (same(current, parent_info)) {
                return false;
              }
              directory = std::move(parent);
              current = parent_info;
            }
            return true;
          };
          return !contains(source_info, std::move(target_directory), target_info) &&
                 !contains(target_info, std::move(source_directory), source_info);
        }
        const fs::path source_path = fs::canonical(PlatformPath(self->path_->Path()));
        const fs::path target_path = fs::canonical(PlatformPath(target->Path()));
        auto contains = [](const fs::path& ancestor, fs::path child) {
          while (true) {
            if (fs::equivalent(ancestor, child)) {
              return true;
            }
            const fs::path parent = child.parent_path();
            if (child == parent || parent.empty()) {
              return false;
            }
            child = parent;
          }
        };
#endif
        return !contains(source_path, target_path) && !contains(target_path, source_path);
      },
      std::move(completion));
}

FileReferenceWriteResult LocalFileReferenceBackend::CopyFromLocal(LocalFileReferenceBackend& source,
                                                                  const std::string& name, bool overwrite,
                                                                  const std::atomic<bool>& canceled) {
  CheckReference(writable_, IoErrorCode::PermissionDenied);
  CheckReferenceChildName(name);
  CheckReference(Metadata().type == FileType::Directory, IoErrorCode::NotDirectory);
  const auto source_metadata = source.Metadata();
  CheckReference(source_metadata.type == FileType::File,
                 source_metadata.type == FileType::Directory ? IoErrorCode::IsDirectory : IoErrorCode::Unsupported);
  std::uint64_t bytes = 0;
  bool existed = false;
  std::shared_ptr<LocalFileReferenceBackend> existing;
  try {
    existing = ChildBackend(name);
    existed = true;
  } catch (const ReferenceFailure& error) {
    if (error.code != IoErrorCode::NotFound) {
      throw;
    }
  }
  if (existing) {
    const auto& metadata = existing->metadata_;
    CheckReference(overwrite && metadata.type == FileType::File, IoErrorCode::AlreadyExists);
    CheckReference(metadata.name == name, IoErrorCode::Unsupported);
    CheckReference(metadata.can_write, IoErrorCode::PermissionDenied);
    CheckReference(existing->EntryKey() != source.EntryKey(), IoErrorCode::Unsupported);
  }
  const auto transfer = [&] {
    CheckReference(!canceled.load(), IoErrorCode::Io);
    ReferenceDescriptor input(source.OpenFile());
#if defined(_WIN32)
    std::string output_name = existed ? TemporaryReferenceName() : name;
    ReferenceHandle directory = OpenNative(FILE_READ_ATTRIBUTES | FILE_TRAVERSE);
    ReferenceHandle file = OpenReferenceChild(directory.Get(), PlatformPath(output_name).native(),
        FILE_WRITE_DATA | (existed ? DELETE : 0), FILE_CREATE, FILE_NON_DIRECTORY_FILE);
    try {
      // The CRT owns a duplicate used only for streaming. Keep the original object handle for
      // finalization and cleanup, so neither operation can target a replacement at a temporary path.
      HANDLE duplicate = INVALID_HANDLE_VALUE;
      CheckReferenceIo(DuplicateHandle(GetCurrentProcess(), file.Get(), GetCurrentProcess(), &duplicate,
                                        0, FALSE, DUPLICATE_SAME_ACCESS));
      ReferenceDescriptor output(ReferenceFileDescriptor(ReferenceHandle(duplicate), _O_WRONLY));
      bytes = TransferReference(input.Get(), output.Get(), canceled);
      CheckLocalIo(output.Close());
      CheckReference(!canceled.load(), IoErrorCode::Io);
      if (existed) {
        RenameReference(file.Get(), directory.Get(), PlatformPath(name).native());
      }
    } catch (...) {
      if (existed) {
        FILE_DISPOSITION_INFO discard{TRUE};
        HUXERUI_DISCARD(SetFileInformationByHandle(file.Get(), FileDispositionInfo, &discard, sizeof(discard)));
      }
      throw;
    }
#else
    ReferenceDescriptor directory(OpenDirectory());
    bytes = WriteReferenceChild(directory.Get(), name, existed, canceled, [&](ReferenceDescriptor output) {
      const auto count = TransferReference(input.Get(), output.Get(), canceled);
      CheckLocalIo(output.Close());
      return count;
    });
#endif
  };
  // One coordinator receives both sides of a native copy. Both states remain alive throughout the
  // transfer, so their grant owners survive without nesting a second coordinated operation.
  const auto& coordination = coordination_ ? coordination_ : source.coordination_;
  if (coordination) {
    const auto destination = path_ ? std::optional{path_->Child(name)} : std::nullopt;
    coordination(source.path_ ? &*source.path_ : nullptr, destination ? &*destination : nullptr, transfer);
  } else {
    transfer();
  }
  auto reference = ChildBackend(name)->Reference();
  CheckReference(reference.Name() == name, IoErrorCode::Unsupported);
  return {std::move(reference), bytes, !existed};
}

std::function<void()>
LocalFileReferenceBackend::CopyFileFrom(FileReferenceSource source, std::string name, bool overwrite,
                                        std::optional<FileReference> existing,
                                        FileReferenceCompletion<FileReferenceWriteResult> completion) {
  if (const auto* input = std::get_if<std::shared_ptr<FileReferenceBackend>>(&source);
      input && !std::dynamic_pointer_cast<LocalFileReferenceBackend>(*input)) {
#if defined(_WIN32)
    // Windows references use native file objects. A path-only provider import cannot preserve this
    // destination's retained authority, so never fall back to handing it a reconstructed grant path.
    HUXERUI_UNUSED(existing);
    completion(IoResult<FileReferenceWriteResult>(
        IoError{IoErrorCode::Unsupported, "HuxerUI file source cannot transfer to a native directory handle"}));
    return {};
#else
    std::optional<IoErrorCode> error;
    if (!writable_ || (existing && !existing->CanWrite())) {
      error = IoErrorCode::PermissionDenied;
    } else if (metadata_.type != FileType::Directory) {
      error = IoErrorCode::NotDirectory;
    } else if (!IsValidReferenceChildName(name) || (existing && existing->Name() != name)) {
      error = IoErrorCode::Unsupported;
    } else if (existing && (!overwrite || existing->Type() != FileType::File)) {
      error = IoErrorCode::AlreadyExists;
    }
    if (error) {
      completion(IoResult<FileReferenceWriteResult>(IoError{*error, "HuxerUI external file copy failed"}));
      return {};
    }
    if (!path_) {
#if defined(__OHOS__)
      // A picked directory has no path to pass to ImportTo(). Keep the grant alive and stream into its child.
      return RunLocalReference<FileReferenceWriteResult>(
          [self = shared_from_this(), provider = *input, name = std::move(name),
           replace = existing.has_value()](const auto& canceled) {
            if (replace) {
              const auto key = provider->EntryKey();
              CheckReference(!key.empty() && self->ChildBackend(name)->EntryKey() != key, IoErrorCode::Unsupported);
            }
            auto stream = provider->OpenReadSync();
            if (!stream.Succeeded()) {
              throw ReferenceFailure(stream.Error().code);
            }
            ReferenceDescriptor directory(self->OpenDirectory());
            auto write = [&](ReferenceDescriptor descriptor) {
              return TransferReference(stream.Value(), std::move(descriptor), canceled);
            };
            const auto bytes = WriteReferenceChild(directory.Get(), name, replace, canceled, write);
            return FileReferenceWriteResult{self->ChildBackend(name)->Reference(), bytes, !replace};
          },
          std::move(completion));
#else
      completion(IoResult<FileReferenceWriteResult>::Failure(
          {IoErrorCode::Unsupported, "HuxerUI external file copy requires a destination path"}));
      return {};
#endif
    }
    // Let path-based imports use the provider's own transfer operation.
    const File destination = path_->Child(name);
    auto canceled = std::make_shared<std::atomic<bool>>(false);
    auto cancel = (*input)->ImportTo(destination, overwrite,
        [self = shared_from_this(), name = std::move(name), created = !existing, canceled,
         completion = std::move(completion)](IoResult<std::uint64_t> transferred) mutable {
          if (canceled->load()) {
            return;
          }
          if (!transferred.Succeeded()) {
            completion(IoResult<FileReferenceWriteResult>(transferred.Error()));
            return;
          }
          // Verify finalized local output on the file executor, retaining the provider's actual byte
          // count. The same cancel flag spans import and verification, including late callbacks.
          RunLocalReference<FileReferenceWriteResult>(
              [self, name = std::move(name), created, canceled, bytes = transferred.Value()](const auto&) {
                CheckReference(!canceled->load(), IoErrorCode::Io);
                std::optional<FileReferenceWriteResult> result;
                self->Coordinate(false, [&] {
                  auto reference = self->ChildBackend(name)->Reference();
                  CheckReference(reference.Type() == FileType::File && reference.Name() == name,
                                 IoErrorCode::Unsupported);
                  result.emplace(std::move(reference), bytes, created);
                });
                CheckReference(result.has_value(), IoErrorCode::Io);
                return std::move(*result);
              },
              [canceled, completion = std::move(completion)](auto result) mutable {
                if (!canceled->load()) {
                  completion(std::move(result));
                }
              });
        });
    return [canceled, cancel = std::move(cancel)] {
      canceled->store(true);
      if (cancel) {
        cancel();
      }
    };
#endif
  }
  return RunLocalReference<FileReferenceWriteResult>(
      [self = shared_from_this(), source = std::move(source), name = std::move(name), overwrite](const auto& canceled) {
        std::shared_ptr<LocalFileReferenceBackend> input;
        if (const auto* file = std::get_if<File>(&source)) {
          const auto status = fs::symlink_status(PlatformPath(file->Path()));
          CheckReference(fs::is_regular_file(status),
                         fs::is_directory(status) ? IoErrorCode::IsDirectory : IoErrorCode::Unsupported);
          input = std::make_shared<LocalFileReferenceBackend>(*file, false);
        } else {
          input = std::dynamic_pointer_cast<LocalFileReferenceBackend>(std::get<1>(source));
        }
        CheckReference(input != nullptr, IoErrorCode::Unsupported);
        return self->CopyFromLocal(*input, name, overwrite, canceled);
      },
      std::move(completion), NeedsPersistence());
}

std::function<void()> LocalFileReferenceBackend::ImportTo(File destination, bool overwrite,
                                                          FileReferenceCompletion<std::uint64_t> completion) {
  const bool persist = RequiresPersistence(destination.Path());
  return RunLocalReference<std::uint64_t>(
      [self = shared_from_this(), destination = std::move(destination), overwrite](const auto& canceled) {
        CheckReference(destination.Parent().has_value(), IoErrorCode::IsDirectory);
        auto parent = std::make_shared<LocalFileReferenceBackend>(*destination.Parent(), true);
        return parent->CopyFromLocal(*self, destination.Name(), overwrite, canceled).bytes_copied;
      },
      std::move(completion), persist);
}

Bytes LocalFileReferenceBackend::ReadAll(const std::atomic<bool>& canceled) {
  Bytes result;
  Coordinate(false, [&] {
    const auto type = Metadata().type;
    CheckReference(type == FileType::File, type == FileType::Directory ? IoErrorCode::IsDirectory
                                                                      : IoErrorCode::Unsupported);
    ReferenceDescriptor input(OpenFile());
    std::array<std::byte, 64 * 1024> buffer;
    while (!canceled.load()) {
      const auto count = ReadReferenceDescriptor(input.Get(), buffer);
      CheckLocalIo(count >= 0);
      if (count == 0) {
        return;
      }
      CheckReference(static_cast<std::size_t>(count) <= result.max_size() - result.size(), IoErrorCode::TooLarge);
      result.insert(result.end(), buffer.begin(), buffer.begin() + count);
    }
    throw ReferenceFailure(IoErrorCode::Io);
  });
  return result;
}

IoResult<Bytes> LocalFileReferenceBackend::ReadBytesSync() {
  return LocalReferenceResult<Bytes>([&] { return ReadAll(never_canceled); });
}

std::function<void()> LocalFileReferenceBackend::ReadBytes(FileReferenceBytesCompletion completion) {
  return RunLocalReference<Bytes>(
      [self = shared_from_this()](const auto& canceled) { return self->ReadAll(canceled); }, std::move(completion));
}

std::function<void()> LocalFileReferenceBackend::ReplaceWith(File source, FileReferenceBoolCompletion completion) {
  return RunLocalReference<bool>(
      [self = shared_from_this(), source = std::move(source)](const auto& canceled) {
        CheckReference(self->writable_, IoErrorCode::PermissionDenied);
        CheckReference(self->Metadata().type == FileType::File, IoErrorCode::IsDirectory);
        auto input = std::make_shared<LocalFileReferenceBackend>(source, false);
        CheckReference(input->EntryKey() != self->EntryKey(), IoErrorCode::Unsupported);
        const auto transfer = [&] {
          CheckReference(!canceled.load(), IoErrorCode::Io);
          ReferenceDescriptor reader(input->OpenFile());
          ReferenceDescriptor writer(self->OpenFile(FileAccessMode::WriteOnly));
          // Write through the selected file's authority, without requiring parent-directory creation
          // or rename permission. This is in-place replacement: failure can leave truncated/partial data.
#if defined(_WIN32)
          CheckLocalIo(_chsize_s(writer.Get(), 0) == 0);
#else
          CheckLocalIo(ftruncate(writer.Get(), 0) == 0);
#endif
          HUXERUI_DISCARD(TransferReference(reader.Get(), writer.Get(), canceled));
          CheckLocalIo(writer.Close());
          CheckLocalIo(reader.Close());
        };
        if (self->coordination_) {
          self->coordination_(&source, &self->path_.value(), transfer);
        } else {
          transfer();
        }
        return true;
      },
      [completion = std::move(completion)](auto result) { completion(result.Succeeded() && result.Value()); },
      NeedsPersistence());
}

FileReference MakeLocalFileReference(File file, bool writable, std::optional<std::string> content_type,
                                     FileReferenceCoordination coordination, FileReferenceBookmark bookmark,
                                     std::shared_ptr<const void> storage) {
  std::optional<FileReference> reference;
  auto create = [&] {
    auto backend = std::make_shared<LocalFileReferenceBackend>(
        file, writable, coordination, std::move(bookmark), std::move(storage));
    reference = backend->Reference(std::move(content_type));
  };
  if (coordination) {
    coordination(&file, nullptr, create);
  } else {
    create();
  }
  CheckReference(reference.has_value(), IoErrorCode::Io);
  return std::move(*reference);
}

#if defined(__OHOS__)
FileReference MakeDescriptorDirectoryReference(std::string name, ReferenceDescriptor descriptor, bool writable,
                                               FileReferenceBookmark bookmark) {
  return std::make_shared<LocalFileReferenceBackend>(std::move(name), std::move(descriptor), writable,
                                                     std::move(bookmark))->Reference();
}

std::string DescriptorEntryKey(int descriptor) {
  const auto info = GetDescriptorInfo(descriptor);
  return "local:" + std::to_string(info.st_dev) + ":" + std::to_string(info.st_ino);
}
#endif

Task<IoResult<std::shared_ptr<FileReferenceBackend>>> MakeLocalDirectoryBackend(File directory) {
  using Result = IoResult<std::shared_ptr<FileReferenceBackend>>;
  return RunFileOperation<Result>([directory = std::move(directory)] {
    try {
      auto backend = std::make_shared<LocalFileReferenceBackend>(directory, true);
      CheckReference(backend->metadata_.type == FileType::Directory, IoErrorCode::NotDirectory);
      return Result(std::move(backend));
    } catch (const ReferenceFailure& error) {
      return Result(IoError{error.code, "HuxerUI directory access failed"});
    } catch (const std::system_error& error) {
      return Result(IoError{IoErrorCategory(error.code()), "HuxerUI directory access failed"});
    } catch (...) {
      return Result(IoError{IoErrorCode::Io, "HuxerUI directory access failed"});
    }
  });
}

namespace {

bool EqualsAsciiCaseInsensitive(std::string_view left, std::string_view right) noexcept {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t index = 0; index < left.size(); ++index) {
    char left_character = left[index];
    char right_character = right[index];
    if (left_character >= 'A' && left_character <= 'Z') {
      left_character = static_cast<char>(left_character + ('a' - 'A'));
    }
    if (right_character >= 'A' && right_character <= 'Z') {
      right_character = static_cast<char>(right_character + ('a' - 'A'));
    }
    if (left_character != right_character) {
      return false;
    }
  }
  return true;
}

std::string DecodeFileUriComponent(std::string_view value, bool path) {
  std::string decoded;
  decoded.reserve(value.size());
  for (std::size_t index = 0; index < value.size();) {
    if (value[index] != '%') {
      decoded.push_back(value[index++]);
      continue;
    }
    const unsigned char byte = static_cast<unsigned char>(
        (HexDigitValue(value[index + 1]) << 4U) | HexDigitValue(value[index + 2])
    );
    if (byte <= 0x1FU || byte == 0x7FU || (path && byte == static_cast<unsigned char>('/'))
#if defined(_WIN32)
        || (path && byte == static_cast<unsigned char>('\\'))
#endif
    ) {
      throw std::invalid_argument("HuxerUI file URI contains an encoded separator or control character");
    }
    decoded.push_back(static_cast<char>(byte));
    index += 3;
  }
  ValidateUtf8(decoded, "file URI component");
  return decoded;
}

std::string EncodeFileUriComponent(std::string_view value, bool path) {
  constexpr char digits[] = "0123456789ABCDEF";
  std::string encoded;
  encoded.reserve(value.size());
  for (unsigned char byte : value) {
    if (byte <= 0x1FU || byte == 0x7FU) {
      throw std::invalid_argument("HuxerUI file path contains a control character that cannot enter a file URI");
    }
    const char character = static_cast<char>(byte);
    const bool allowed = byte <= 0x7FU &&
                         (IsUriUnreserved(character) || IsUriSubDelimiter(character) ||
                          (path && (character == ':' || character == '@' || character == '/')));
    if (allowed) {
      encoded.push_back(character);
      continue;
    }
    encoded.push_back('%');
    encoded.push_back(digits[byte >> 4U]);
    encoded.push_back(digits[byte & 0x0FU]);
  }
  return encoded;
}

#if defined(_WIN32)

bool IsWindowsDrivePath(std::string_view path) noexcept {
  return path.size() >= 3 && IsAsciiAlpha(path[0]) && path[1] == ':' && path[2] == '/';
}

void ValidateWindowsFileUriAuthority(std::string_view value) {
  if (value.find_first_of("@:[]") != std::string_view::npos) {
    throw std::invalid_argument(
        "HuxerUI Windows file URI authority must not contain user-info, a port, or an IP literal"
    );
  }
}

void ValidateWindowsUncName(std::string_view value, std::string_view description) {
  if (value.empty() || value == "." || value == "..") {
    throw std::invalid_argument("HuxerUI file URI must identify a Windows UNC " + std::string(description));
  }
  for (unsigned char character : value) {
    if (character <= 0x1FU || character == 0x7FU || character == '<' || character == '>' || character == ':' ||
        character == '"' || character == '/' || character == '\\' || character == '|' || character == '?' ||
        character == '*') {
      throw std::invalid_argument("HuxerUI file URI contains an invalid Windows UNC " + std::string(description));
    }
  }
}

#endif

std::string FilePathFromUri(const Uri& uri) {
  if (!EqualsAsciiCaseInsensitive(uri.Scheme(), "file")) {
    throw std::invalid_argument("HuxerUI File requires a file URI");
  }
  if (uri.Query().has_value() || uri.Fragment().has_value()) {
    throw std::invalid_argument("HuxerUI file URI must not contain a query or fragment");
  }

  const std::optional<std::string_view> authority_view = uri.Authority();
#if defined(_WIN32)
  if (authority_view.has_value()) {
    ValidateWindowsFileUriAuthority(*authority_view);
  }
#endif
  const std::string authority =
      authority_view.has_value() ? DecodeFileUriComponent(*authority_view, false) : std::string{};
  const bool local_authority = authority.empty() || EqualsAsciiCaseInsensitive(authority, "localhost");
  const std::string path = DecodeFileUriComponent(uri.Path(), true);

#if defined(_WIN32)
  const bool drive_path = path.size() >= 4 && path[0] == '/' && IsWindowsDrivePath(std::string_view(path).substr(1));
  if (local_authority && drive_path) {
    return path.substr(1);
  }
  if (authority.empty()) {
    throw std::invalid_argument("HuxerUI local Windows file URI must contain an absolute drive path");
  }

  ValidateWindowsUncName(authority, "server");
  if (path.empty() || path.front() != '/') {
    throw std::invalid_argument("HuxerUI Windows UNC file URI must contain an absolute share path");
  }
  const std::size_t share_end = path.find('/', 1);
  const std::string_view share =
      share_end == std::string::npos ? std::string_view(path).substr(1)
                                     : std::string_view(path).substr(1, share_end - 1);
  ValidateWindowsUncName(share, "share");
  return "//" + authority + path;
#else
  if (!local_authority) {
    throw std::invalid_argument("HuxerUI local file URI must not contain a remote authority");
  }
  if (path.empty() || path.front() != '/') {
    throw std::invalid_argument("HuxerUI file URI must contain an absolute path");
  }
  return path;
#endif
}

Uri FileUriFromPath(std::string_view path) {
#if defined(_WIN32)
  if (IsWindowsDrivePath(path)) {
    return Uri("file:///" + EncodeFileUriComponent(path, true));
  }
  if (path.starts_with("//")) {
    const std::size_t server_end = path.find('/', 2);
    if (server_end == std::string_view::npos) {
      throw std::invalid_argument("HuxerUI Windows UNC path must identify a share before conversion to a file URI");
    }
    const std::string_view server = path.substr(2, server_end - 2);
    const std::size_t share_end = path.find('/', server_end + 1);
    const std::string_view share = share_end == std::string_view::npos
                                       ? path.substr(server_end + 1)
                                       : path.substr(server_end + 1, share_end - server_end - 1);
    ValidateWindowsUncName(server, "server");
    ValidateWindowsUncName(share, "share");
    return Uri(
        "file://" + EncodeFileUriComponent(server, false) + EncodeFileUriComponent(path.substr(server_end), true)
    );
  }
  throw std::invalid_argument("HuxerUI Windows file path cannot be represented as a file URI");
#else
  if (path.empty() || path.front() != '/') {
    throw std::logic_error("HuxerUI File does not contain an absolute path");
  }
  return Uri("file://" + EncodeFileUriComponent(path, true));
#endif
}

} // namespace

IoResult<std::string> DecodeFileUtf8(IoResult<Bytes> bytes) {
  if (!bytes.Succeeded()) {
    return IoResult<std::string>(std::move(bytes).Error());
  }
  Bytes value = std::move(bytes).Value();
  std::size_t offset = 0;
  if (value.size() >= 3 && value[0] == std::byte{0xEF} && value[1] == std::byte{0xBB} && value[2] == std::byte{0xBF}) {
    offset = 3;
  }
  std::string text;
  if (offset < value.size()) {
    text.assign(reinterpret_cast<const char*>(value.data() + offset), value.size() - offset);
  }
  if (!IsValidUtf8(text)) {
    return Failure<std::string>(IoErrorCode::InvalidEncoding, "HuxerUI file text is not valid UTF-8");
  }
  return IoResult<std::string>(std::move(text));
}

std::string CurrentDirectoryPath() {
  std::error_code error;
  const fs::path path = fs::current_path(error);
  if (error) {
    throw std::runtime_error(OperationError("current-directory query", error).message);
  }
  return PublicPath(path.lexically_normal());
}

AppDirectories PrepareAppDirectories(AppDirectories directories) {
  // Platform factories finish storage initialization before publishing these independent path values.
  if (!directories.data_directory.CreateDirectories() || !directories.cache_directory.CreateDirectories() ||
      !directories.temporary_directory.CreateDirectories()) {
    throw std::runtime_error("HuxerUI could not create application file directories");
  }
  if (directories.executable_directory && !directories.executable_directory->IsDirectory()) {
    throw std::runtime_error("HuxerUI application executable directory is unavailable");
  }
  return directories;
}

void ProtectAppDirectories(const AppDirectories& directories) {
  // Register every host's roots at the application boundary, including custom adapters.
  ProtectRoot(directories.data_directory.Path());
  ProtectRoot(directories.cache_directory.Path());
  ProtectRoot(directories.temporary_directory.Path());
  if (directories.executable_directory) {
    ProtectRoot(directories.executable_directory->Path());
  }
}

} // namespace huxerui::detail

namespace huxerui {

File::File(std::string_view path) {
  detail::ValidatePath(path);
  path_ = detail::NormalizePath(path);
}

File::File(std::u8string_view path) : File(std::string_view(reinterpret_cast<const char*>(path.data()), path.size())) {}

File::File(const Uri& uri) : File(detail::FilePathFromUri(uri)) {}

File::File(const File& parent, std::string_view child) : File(detail::ResolveChild(parent.path_, child)) {}

bool File::operator==(const File& other) const noexcept {
  return path_ == other.path_;
}

std::string File::Path() const {
  return path_;
}

std::string File::Name() const {
  return detail::Name(path_);
}

std::string File::Stem() const {
  return detail::Stem(path_);
}

std::string File::Extension() const {
  return detail::Extension(path_);
}

std::optional<std::string> File::ParentPath() const {
  return detail::ParentPath(path_);
}

std::optional<File> File::Parent() const {
  std::optional<std::string> parent = detail::ParentPath(path_);
  if (!parent.has_value()) {
    return std::nullopt;
  }
  return File(*parent);
}

File File::Child(std::string_view name) const {
  return File(detail::ResolveChild(path_, name));
}

File File::Resolve(std::string_view relative_path) const {
  detail::ValidateRelativePath(relative_path);
  return File(detail::ResolvePath(path_, relative_path));
}

Uri File::ToUri() const {
  return detail::FileUriFromPath(path_);
}

bool File::Exists() const {
  return detail::Exists(path_);
}

bool File::IsFile() const {
  return detail::IsFile(path_);
}

bool File::IsDirectory() const {
  return detail::IsDirectory(path_);
}

IoResult<FileInfo> File::Stat() const {
  return detail::Stat(path_);
}

Task<IoResult<FileInfo>> File::StatAsync() const {
  return detail::RunFileOperation<IoResult<FileInfo>>([file = *this] { return file.Stat(); });
}

IoResult<InputStream> File::OpenRead() const {
  return detail::OpenFileInput(path_);
}

Task<IoResult<AsyncInputStream>> File::OpenReadAsync() const {
  return detail::RunFileOperation<IoResult<AsyncInputStream>>(
      [path = path_] { return detail::OpenFileAsyncInput(path); });
}

IoResult<OutputStream> File::OpenWrite(FileWriteMode mode) const {
  return detail::OpenFileOutput(path_, mode);
}

Task<IoResult<AsyncOutputStream>> File::OpenWriteAsync(FileWriteMode mode) const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<IoResult<AsyncOutputStream>>(
      [path = path_, mode] { return detail::OpenFileAsyncOutput(path, mode); }, persist);
}

IoResult<BufferReference> File::MapReadOnly() const {
#if defined(__EMSCRIPTEN__)
  return IoResult<BufferReference>(IoError{IoErrorCode::Unsupported, "HuxerUI Web files cannot be memory-mapped"});
#else
  return detail::LocalReferenceResult<BufferReference>([&] {
    auto descriptor =
        detail::OpenRandomAccessFileDescriptor(path_, FileAccessMode::ReadOnly, FileOpenMode::OpenExisting);
    return detail::MapReadOnlyDescriptor(descriptor.Get());
  }, "HuxerUI read-only file mapping failed");
#endif
}

IoResult<Bytes> File::ReadBytes() const {
  return detail::ReadBytes(path_);
}

Task<IoResult<Bytes>> File::ReadBytesAsync() const {
  return detail::RunFileOperation<IoResult<Bytes>>([file = *this] { return file.ReadBytes(); });
}

IoResult<std::string> File::ReadString() const {
  return detail::DecodeFileUtf8(ReadBytes());
}

Task<IoResult<std::string>> File::ReadStringAsync() const {
  return detail::RunFileOperation<IoResult<std::string>>([file = *this] { return file.ReadString(); });
}

bool File::WriteBytes(std::span<const std::byte> bytes) const {
  return detail::WriteBytes(path_, bytes, false);
}

Task<bool> File::WriteBytesAsync(Bytes bytes) const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>(
      [file = *this, bytes = std::move(bytes)] { return file.WriteBytes(std::span<const std::byte>(bytes)); },
      persist
  );
}

bool File::WriteString(std::string_view value) const {
  detail::ValidateUtf8(value, "file text");
  return WriteBytes(std::as_bytes(std::span<const char>(value.data(), value.size())));
}

Task<bool> File::WriteStringAsync(std::string value) const {
  detail::ValidateUtf8(value, "file text");
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>(
      [file = *this, value = std::move(value)] { return file.WriteString(value); },
      persist
  );
}

bool File::AppendBytes(std::span<const std::byte> bytes) const {
  return detail::WriteBytes(path_, bytes, true);
}

Task<bool> File::AppendBytesAsync(Bytes bytes) const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>(
      [file = *this, bytes = std::move(bytes)] { return file.AppendBytes(std::span<const std::byte>(bytes)); },
      persist
  );
}

bool File::AppendString(std::string_view value) const {
  detail::ValidateUtf8(value, "file text");
  return AppendBytes(std::as_bytes(std::span<const char>(value.data(), value.size())));
}

Task<bool> File::AppendStringAsync(std::string value) const {
  detail::ValidateUtf8(value, "file text");
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>(
      [file = *this, value = std::move(value)] { return file.AppendString(value); },
      persist
  );
}

IoResult<std::vector<File>> File::ListChildren() const {
  IoResult<std::vector<std::string>> paths = detail::ListChildren(path_);
  if (!paths.Succeeded()) {
    return IoResult<std::vector<File>>(std::move(paths).Error());
  }
  std::vector<std::string> values = std::move(paths).Value();
  std::vector<File> children;
  children.reserve(values.size());
  for (std::string& value : values) {
    children.emplace_back(value);
  }
  return IoResult<std::vector<File>>(std::move(children));
}

Task<IoResult<std::vector<File>>> File::ListChildrenAsync() const {
  return detail::RunFileOperation<IoResult<std::vector<File>>>([file = *this] { return file.ListChildren(); });
}

bool File::CreateDirectory() const {
  return detail::CreateDirectory(path_, false);
}

Task<bool> File::CreateDirectoryAsync() const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>([file = *this] { return file.CreateDirectory(); }, persist);
}

bool File::CreateDirectories() const {
  return detail::CreateDirectory(path_, true);
}

Task<bool> File::CreateDirectoriesAsync() const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>([file = *this] { return file.CreateDirectories(); }, persist);
}

bool File::Delete() const {
  return detail::Delete(path_, false);
}

Task<bool> File::DeleteAsync() const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>([file = *this] { return file.Delete(); }, persist);
}

bool File::DeleteRecursively() const {
  return detail::Delete(path_, true);
}

Task<bool> File::DeleteRecursivelyAsync() const {
  const bool persist = detail::RequiresPersistence(path_);
  return detail::RunFileOperation<bool>([file = *this] { return file.DeleteRecursively(); }, persist);
}

bool File::CopyTo(const File& destination, bool overwrite) const {
  return detail::Copy(path_, destination.path_, overwrite);
}

Task<bool> File::CopyToAsync(File destination, bool overwrite) const {
  const bool persist = detail::RequiresPersistence(destination.path_);
  return detail::RunFileOperation<bool>(
      [file = *this, destination = std::move(destination), overwrite] { return file.CopyTo(destination, overwrite); },
      persist
  );
}

bool File::MoveTo(const File& destination, bool overwrite) const {
  return detail::Move(path_, destination.path_, overwrite);
}

Task<bool> File::MoveToAsync(File destination, bool overwrite) const {
  const bool persist = detail::RequiresPersistence(path_) || detail::RequiresPersistence(destination.path_);
  return detail::RunFileOperation<bool>(
      [file = *this, destination = std::move(destination), overwrite] { return file.MoveTo(destination, overwrite); },
      persist
  );
}

} // namespace huxerui
