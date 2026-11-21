#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

#include <huxerui/file.h>

namespace huxerui::detail {

// Copied into the public value when a reference is obtained; getters never refresh platform state.
// This is not an authorization cache: operations must still handle deletion and permission changes.
struct FileReferenceMetadata {
  std::string name;
  std::optional<std::uint64_t> size{};
  std::optional<std::string> content_type{};
  bool can_write = false;
  FileType type = FileType::File;
};

using FileReferenceBytesCompletion = std::function<void(IoResult<Bytes>)>;
using FileReferenceBoolCompletion = std::function<void(bool)>;
using FileReferenceSource = std::variant<File, std::shared_ptr<FileReferenceBackend>>;

// The destination returns finalized output together with transfer accounting. Directory traversal must
// count actual bytes and newly created directories, not source metadata or merged destination entries.
struct FileReferenceWriteResult {
  FileReference reference;
  std::uint64_t bytes_copied = 0;
  bool created = false;
};

template <class T> using FileReferenceCompletion = std::function<void(IoResult<T>)>;
using FileReferenceInputStreamCompletion = FileReferenceCompletion<std::shared_ptr<AsyncInputStreamBackend>>;
using FileReferenceOutputStreamCompletion = FileReferenceCompletion<std::shared_ptr<AsyncOutputStreamBackend>>;
using FileReferenceBytesOperation =
    std::function<std::function<void()>(FileReferenceBytesCompletion)>;
using FileReferenceResultBoolCompletion = FileReferenceCompletion<bool>;
using FileReferenceResultBoolOperation =
    std::function<std::function<void()>(FileReferenceResultBoolCompletion)>;

Task<IoResult<Bytes>> RunFileReferenceBytesOperation(FileReferenceBytesOperation operation);

Task<IoResult<bool>> RunFileReferenceBoolOperation(FileReferenceResultBoolOperation operation);

class FileAccessStore {
public:
  virtual ~FileAccessStore() = default;

  virtual Task<IoResult<void>> Remember(std::string key, std::shared_ptr<FileReferenceBackend> reference) = 0;

  virtual Task<IoResult<FileReference>> Restore(std::string key) = 0;

  virtual Task<IoResult<void>> Forget(std::string key) = 0;
};

// Retains access independently of the picker and public reference values. Operations deliver through
// callbacks and return best-effort cancellation; the shared Task bridge suppresses late delivery.
// Platforms keep provider-native whole-file transfers here; public incremental streams use the shared stream backends.
class FileReferenceBackend {
public:
  virtual ~FileReferenceBackend() = default;

  virtual IoResult<InputStream> OpenReadSync();

  virtual IoResult<OutputStream> OpenWriteSync();

  virtual IoResult<RandomAccessStream> OpenRandomAccessSync(FileAccessMode access, FileOpenMode mode);

  virtual IoResult<BufferReference> MapReadOnlySync();

  virtual IoResult<Bytes> ReadBytesSync();

  virtual IoResult<std::vector<FileReference>> ListChildrenSync();

  virtual IoResult<FileReference> CreateDirectorySync(std::string_view name);

  virtual std::function<void()> OpenRead(FileReferenceInputStreamCompletion completion);

  virtual std::function<void()> OpenWrite(FileReferenceOutputStreamCompletion completion);

  virtual std::function<void()> ReadBytes(FileReferenceBytesCompletion completion) = 0;

  virtual std::function<void()> ImportTo(File destination, bool overwrite,
                                         FileReferenceCompletion<std::uint64_t> completion) = 0;

  virtual std::function<void()> ReplaceWith(File source, FileReferenceBoolCompletion completion) = 0;

  static std::shared_ptr<FileReferenceBackend> Of(const FileReference& reference);

  // Optional path projection only; the returned File never takes ownership of this backend's grant.
  virtual std::optional<File> AsFile() const;

  // An independently selected root may produce a provider token. Its children retain live access.
  virtual IoResult<Bytes> MakeBookmark();

  // Provider-local entry key used for ancestor-cycle and destination-alias checks, never as a public path or a
  // persistent token. An empty key means traversal cannot establish the required relationship safely.
  virtual std::string EntryKey() const;

  // True only when FindChild is an exact display-name scan of ListChildren, including ambiguity
  // detection. A directory-copy frame can index that listing once. Native name resolution (such as
  // case-insensitive filesystem lookup) keeps FindChild and must not opt into this optimization.
  virtual bool NeedsChildListingForLookup() const noexcept { return false; }

  virtual std::function<void()> ListChildren(FileReferenceCompletion<std::vector<FileReference>> completion);

  virtual std::function<void()> FindChild(std::string name,
                                          FileReferenceCompletion<std::optional<FileReference>> completion);

  virtual std::function<void()> CreateDirectory(std::string name,
                                                FileReferenceCompletion<FileReferenceWriteResult> completion);

  // Directory traversal already checked this name. Providers can reuse the result to avoid scanning
  // again. The lookup does not reserve the name or grant access.
  virtual std::function<void()> CreateDirectoryFromLookup(std::string name, std::optional<FileReference> existing,
                                                          FileReferenceCompletion<FileReferenceWriteResult> completion);

  virtual std::function<void()> CopyFileFrom(FileReferenceSource source, std::string name, bool overwrite,
                                             std::optional<FileReference> existing,
                                             FileReferenceCompletion<FileReferenceWriteResult> completion);

  virtual std::function<void()> CheckCopyDestination(FileReferenceSource destination,
                                                     FileReferenceCompletion<bool> completion);
};

// Optional synchronous read/write coordination for path-backed grants. Null pointers omit that side
// of the operation; the callback retains the grant owner, but must not retain these borrowed pointers.
using FileReferenceCoordination = std::function<void(const File*, const File*, const std::function<void()>&)>;
using FileReferenceBookmark = std::function<IoResult<Bytes>()>;

// Errors from acquiring or operating on a native descriptor use the shared I/O categories.
class ReferenceFailure final {
public:
  explicit ReferenceFailure(IoErrorCode value) : code(value) {}
  IoErrorCode code;
};

void CheckReference(bool condition, IoErrorCode code);

void CheckLocalIo(bool succeeded);

IoError OperationError(std::string_view operation, const std::error_code& error);

class ReferenceDescriptor final {
public:
  explicit ReferenceDescriptor(int value = -1);
  ~ReferenceDescriptor();
  ReferenceDescriptor(const ReferenceDescriptor&) = delete;
  ReferenceDescriptor& operator=(const ReferenceDescriptor&) = delete;
  ReferenceDescriptor(ReferenceDescriptor&& other) noexcept;
  ReferenceDescriptor& operator=(ReferenceDescriptor&& other) noexcept;

  int Get() const;

  [[nodiscard]] int Release();

  bool Close();

private:
  int value_;
};

ReferenceDescriptor OpenRandomAccessFileDescriptor(
    std::string_view path, FileAccessMode access, FileOpenMode mode
);

void PrepareRandomAccessDescriptor(int descriptor, FileAccessMode access, FileOpenMode mode,
                                   bool require_exact_access = false);

std::uint64_t DescriptorSize(int descriptor);

// Borrows the descriptor for setup. The returned view retains the grant until after unmapping.
BufferReference MapReadOnlyDescriptor(int descriptor, std::shared_ptr<const void> owner = {});

using ReferenceStreamCoordination = std::function<void(const std::function<void()>&)>;

std::shared_ptr<RandomAccessStreamImpl> MakeRandomAccessStreamImpl(ReferenceDescriptor descriptor,
                                                                   FileAccessMode access, FileOpenMode mode,
                                                                   ReferenceStreamCoordination coordinate = {},
                                                                   std::shared_ptr<FileReferenceBackend> owner = {});

void ValidateRandomAccessOpen(FileAccessMode access, FileOpenMode mode);
#if defined(__ANDROID__)
// Takes ownership of the detached descriptor even when validation or truncation fails.
IoResult<std::shared_ptr<RandomAccessStreamImpl>>
OpenRandomAccessDescriptor(int descriptor, FileAccessMode access, FileOpenMode mode,
                           std::shared_ptr<FileReferenceBackend> owner);
#endif

using FilePickerOpenCompletion = std::function<void(std::vector<FileReference>)>;
using FilePickerSaveCompletion = std::function<void(SaveFileResult)>;

// Only presents selection/export UI. Returned references own their access separately; subsequent I/O
// bypasses this transport. Completion also releases the controller's active presentation slot.
class FilePickerTransport {
public:
  virtual ~FilePickerTransport() = default;

  virtual bool CanOpenFiles() const noexcept = 0;

  virtual bool CanSaveFiles() const noexcept = 0;

  virtual bool CanOpenDirectories(bool writable) const noexcept;

  virtual std::function<void()>
  OpenFiles(FilePickerFilter filter, bool multiple, FilePickerOpenCompletion completion) = 0;

  virtual std::function<void()> SaveFile(File source, SaveFileOptions options, FilePickerSaveCompletion completion) = 0;

  virtual std::function<void()> OpenDirectory(bool writable, FilePickerOpenCompletion completion);
};

AppDirectories PrepareAppDirectories(AppDirectories directories);

void ProtectAppDirectories(const AppDirectories& directories);

std::string CurrentDirectoryPath();

FileReference
MakeFileReference(FileReferenceMetadata metadata, std::shared_ptr<FileReferenceBackend> backend);

IoResult<std::string> DecodeFileUtf8(IoResult<Bytes> bytes);

bool IsValidFileUtf8(std::string_view text) noexcept;

void ValidateFileTypeFilter(const std::vector<std::string>& extensions, const std::vector<std::string>& content_types);

bool IsValidReferenceChildName(std::string_view name) noexcept;

FileReference MakeLocalFileReference(File file, bool writable, std::optional<std::string> content_type = {},
                                     FileReferenceCoordination coordination = {}, FileReferenceBookmark bookmark = {},
                                     std::shared_ptr<const void> storage = {});

Task<IoResult<std::shared_ptr<FileReferenceBackend>>> MakeLocalDirectoryBackend(File directory);

#if defined(__OHOS__)
FileReference MakeDescriptorDirectoryReference(std::string name, ReferenceDescriptor descriptor, bool writable,
                                               FileReferenceBookmark bookmark);
OutputStream MakeDescriptorOutputStream(ReferenceDescriptor descriptor);
std::shared_ptr<AsyncOutputStreamBackend> MakeDescriptorAsyncOutputStream(ReferenceDescriptor descriptor);
#endif

#if defined(__EMSCRIPTEN__)
bool IsWebPersistentFilePath(std::string_view path) noexcept;

void EnqueueWebFileOperation(std::function<void(std::function<void()>)> operation);

void PersistWebFileSystem(std::function<void(bool)> completion);
#else
void EnqueueFileOperation(std::function<void()> operation);
#endif

} // namespace huxerui::detail
