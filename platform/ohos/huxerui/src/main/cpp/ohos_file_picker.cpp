#include "ohos_file_picker.h"

#include <arkui/drag_and_drop.h>
#include <database/udmf/udmf.h>
#include <database/udmf/udmf_err_code.h>
#include <database/udmf/uds.h>
#include <filemanagement/file_uri/oh_file_uri.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "io/stream_internal.h"

#include "ohos_clipboard.h"

namespace huxerui::detail {
namespace {

std::uint64_t next_request = 0;

enum class AccessStatus : std::int32_t { Success, NotFound, Denied, Unsupported, TooLarge, Failed };

void Check(napi_status status) {
  if (status != napi_ok) {
    throw std::runtime_error("HuxerUI could not communicate with the OHOS file picker");
  }
}

struct HandleScope {
  explicit HandleScope(napi_env env) : env(env) { Check(napi_open_handle_scope(env, &scope)); }
  ~HandleScope() { napi_close_handle_scope(env, scope); }

  HandleScope(const HandleScope&) = delete;
  HandleScope& operator=(const HandleScope&) = delete;

  napi_env env;
  napi_handle_scope scope = nullptr;
};

napi_value String(napi_env env, std::string_view text) {
  napi_value value;
  Check(napi_create_string_utf8(env, text.empty() ? "" : text.data(), text.size(), &value));
  return value;
}

napi_value Strings(napi_env env, const std::vector<std::string>& values) {
  napi_value list;
  Check(napi_create_array_with_length(env, values.size(), &list));
  for (std::size_t index = 0; index < values.size(); ++index) {
    Check(napi_set_element(env, list, index, String(env, values[index])));
  }
  return list;
}

std::string ReadString(napi_env env, napi_value value) {
  std::size_t length = 0;
  Check(napi_get_value_string_utf8(env, value, nullptr, 0, &length));
  std::string result(length + 1, '\0');
  Check(napi_get_value_string_utf8(env, value, result.data(), result.size(), &length));
  result.resize(length);
  return result;
}

napi_value Property(napi_env env, napi_value object, const char* name) {
  napi_value value;
  Check(napi_get_named_property(env, object, name, &value));
  return value;
}

void Call(napi_env env, napi_ref host, const char* name, std::initializer_list<napi_value> arguments) {
  napi_value receiver;
  Check(napi_get_reference_value(env, host, &receiver));
  Check(napi_call_function(env, receiver, Property(env, receiver, name), arguments.size(), arguments.begin(), nullptr));
}

template <class T>
IoResult<T> DescriptorError(std::string_view operation) {
  return IoResult<T>::Failure(OperationError(operation, {errno, std::generic_category()}));
}

class PickedFileOutput final : public OutputStreamBackend,
                               public AsyncOutputStreamBackend,
                               public std::enable_shared_from_this<PickedFileOutput> {
public:
  explicit PickedFileOutput(RandomAccessStream stream) : stream_(std::move(stream)) {}

  IoResult<void> Write(std::span<const std::byte> data) override {
    // Duplicates share the grant's file position. Keep a cursor per stream without reopening the provider URI.
    auto result = stream_.WriteAt(offset_, data);
    if (result.Succeeded()) {
      offset_ += data.size();
    }
    return result;
  }

  IoResult<void> Close() override { return stream_.Close(); }

  Task<IoResult<void>> WriteAsync(Bytes data) override {
    co_return co_await operations_.Run(
        [self = shared_from_this()](std::stop_token stop, Bytes value) {
          return stop.stop_requested() ? IoResult<void>::Success() : self->Write(value);
        },
        std::move(data));
  }

  Task<IoResult<void>> CloseAsync() override {
    co_return co_await operations_.Run([self = shared_from_this()](std::stop_token stop) {
      return stop.stop_requested() ? IoResult<void>::Success() : self->Close();
    });
  }

  // The last in-flight operation releases the duplicated descriptor.
  void Abort() noexcept override {}

private:
  RandomAccessStream stream_;
  std::uint64_t offset_ = 0;
  WorkerSequence operations_;
};

class PickedFile final : public FileReferenceBackend {
public:
  PickedFile(ReferenceDescriptor descriptor, std::string uri, bool can_persist, bool writable)
      : descriptor_(std::make_shared<ReferenceDescriptor>(std::move(descriptor))),
        uri_(std::move(uri)), can_persist_(can_persist), writable_(writable) {}

  const std::string& Uri() const noexcept { return uri_; }
  bool CanPersist() const noexcept { return can_persist_; }

  std::string EntryKey() const override { return DescriptorEntryKey(descriptor_->Get()); }

  IoResult<InputStream> OpenReadSync() override {
    return IoResult<InputStream>::Success(InputStream::FromReader(
        [descriptor = descriptor_, offset = off_t{0}](std::span<std::byte> buffer) mutable {
          // A duplicated descriptor shares its file position. Positional reads keep independent stream cursors.
          ssize_t count;
          do {
            count = pread(descriptor->Get(), buffer.data(), buffer.size(), offset);
          } while (count < 0 && errno == EINTR);
          if (count < 0) {
            return DescriptorError<std::size_t>("OHOS selected file read");
          }
          offset += count;
          return IoResult<std::size_t>::Success(static_cast<std::size_t>(count));
        }));
  }

  IoResult<RandomAccessStream> OpenRandomAccessSync(FileAccessMode access, FileOpenMode mode) override {
    if (access != FileAccessMode::ReadOnly && !writable_) {
      return IoResult<RandomAccessStream>::Failure(
          {IoErrorCode::PermissionDenied, "HuxerUI OHOS picked files have read access"});
    }
    ReferenceDescriptor copy(fcntl(descriptor_->Get(), F_DUPFD_CLOEXEC, 0));
    if (copy.Get() < 0) {
      return DescriptorError<RandomAccessStream>("OHOS selected file duplication");
    }
    try {
      auto stream = MakeRandomAccessStreamImpl(std::move(copy), access, mode);
      return IoResult<RandomAccessStream>::Success(StreamAccess::MakeRandomAccessStream(std::move(stream)));
    } catch (const ReferenceFailure& error) {
      return IoResult<RandomAccessStream>::Failure({error.code, "HuxerUI could not open the OHOS selected file"});
    }
  }

  IoResult<OutputStream> OpenWriteSync() override {
    auto output = OpenOutput();
    if (!output.Succeeded()) {
      return IoResult<OutputStream>::Failure(std::move(output).Error());
    }
    return IoResult<OutputStream>::Success(StreamAccess::MakeOutputStream(std::move(output).Value()));
  }

  IoResult<Bytes> ReadBytesSync() override {
    auto input = std::move(OpenReadSync()).Value();
    std::array<std::byte, 64 * 1024> buffer;
    Bytes bytes;
    for (;;) {
      auto count = input.Read(buffer);
      if (!count.Succeeded()) {
        return IoResult<Bytes>::Failure(std::move(count).Error());
      }
      if (count.Value() == 0) {
        return IoResult<Bytes>::Success(std::move(bytes));
      }
      bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + count.Value());
    }
  }

  std::function<void()> OpenRead(FileReferenceInputStreamCompletion completion) override {
    completion(IoResult<std::shared_ptr<AsyncInputStreamBackend>>::Success(
        MakeWorkerAsyncInputBackend(std::move(OpenReadSync()).Value())));
    return {};
  }

  std::function<void()> OpenWrite(FileReferenceOutputStreamCompletion completion) override {
    EnqueueFileOperation([file = *this, completion = std::move(completion)]() mutable {
      auto output = file.OpenOutput();
      if (output.Succeeded()) {
        completion(IoResult<std::shared_ptr<AsyncOutputStreamBackend>>::Success(std::move(output).Value()));
      } else {
        completion(IoResult<std::shared_ptr<AsyncOutputStreamBackend>>::Failure(std::move(output).Error()));
      }
    });
    return {};
  }

  std::function<void()> ReadBytes(FileReferenceBytesCompletion completion) override {
    EnqueueFileOperation([file = *this, completion = std::move(completion)]() mutable {
      completion(file.ReadBytesSync());
    });
    return {};
  }

  std::function<void()> ImportTo(File destination, bool overwrite,
                                 FileReferenceCompletion<std::uint64_t> completion) override {
    EnqueueFileOperation([file = *this, destination = std::move(destination), overwrite,
                          completion = std::move(completion)]() mutable {
      const int flags = overwrite ? 0 : O_EXCL;
      ReferenceDescriptor target(open(destination.Path().c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0600));
      if (target.Get() < 0) {
        completion(DescriptorError<std::uint64_t>("OHOS selected file import"));
        return;
      }
      struct stat source_info{}, target_info{};
      if (fstat(file.descriptor_->Get(), &source_info) != 0 || fstat(target.Get(), &target_info) != 0) {
        completion(DescriptorError<std::uint64_t>("OHOS selected file import"));
        return;
      }
      if (source_info.st_dev == target_info.st_dev && source_info.st_ino == target_info.st_ino) {
        completion(IoResult<std::uint64_t>::Failure(
            {IoErrorCode::AlreadyExists, "HuxerUI cannot import an OHOS file over itself"}));
        return;
      }
      if (overwrite && ftruncate(target.Get(), 0) != 0) {
        completion(DescriptorError<std::uint64_t>("OHOS selected file truncation"));
        return;
      }
      auto output = OutputStream::FromWriter([&target](std::span<const std::byte> bytes) {
        while (!bytes.empty()) {
          const auto count = write(target.Get(), bytes.data(), bytes.size());
          if (count < 0 && errno == EINTR) {
            continue;
          }
          if (count <= 0) {
            return DescriptorError<void>("OHOS selected file import");
          }
          bytes = bytes.subspan(static_cast<std::size_t>(count));
        }
        return IoResult<void>::Success();
      });
      auto input = std::move(file.OpenReadSync()).Value();
      std::array<std::byte, 64 * 1024> buffer;
      auto result = input.CopyTo(output, buffer);
      if (result.Succeeded() && !target.Close()) {
        result = DescriptorError<std::uint64_t>("OHOS selected file close");
      }
      completion(std::move(result));
    });
    return {};
  }

  std::function<void()> ReplaceWith(File source, FileReferenceBoolCompletion completion) override {
    EnqueueFileOperation([file = *this, source = std::move(source), completion = std::move(completion)]() mutable {
      // Open and compare before truncating the selected file, including when the source is a hard link to it.
      ReferenceDescriptor input(open(source.Path().c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
      struct stat from{}, to{};
      if (input.Get() < 0 || fstat(input.Get(), &from) != 0 || !S_ISREG(from.st_mode) ||
          fstat(file.descriptor_->Get(), &to) != 0 || (from.st_dev == to.st_dev && from.st_ino == to.st_ino)) {
        completion(false);
        return;
      }
      auto source_stream = InputStream::FromReader([&input](std::span<std::byte> buffer) {
        ssize_t count;
        do {
          count = read(input.Get(), buffer.data(), buffer.size());
        } while (count < 0 && errno == EINTR);
        return count < 0 ? DescriptorError<std::size_t>("OHOS replacement read")
                         : IoResult<std::size_t>::Success(static_cast<std::size_t>(count));
      });
      auto output = file.OpenWriteSync();
      std::array<std::byte, 64 * 1024> buffer;
      completion(output.Succeeded() && source_stream.CopyTo(output.Value(), buffer).Succeeded() &&
                 output.Value().Close().Succeeded());
    });
    return {};
  }

private:
  IoResult<std::shared_ptr<PickedFileOutput>> OpenOutput() {
    auto stream = OpenRandomAccessSync(FileAccessMode::WriteOnly, FileOpenMode::TruncateExisting);
    if (!stream.Succeeded()) {
      return IoResult<std::shared_ptr<PickedFileOutput>>::Failure(std::move(stream).Error());
    }
    return IoResult<std::shared_ptr<PickedFileOutput>>::Success(
        std::make_shared<PickedFileOutput>(std::move(stream).Value()));
  }

  std::shared_ptr<ReferenceDescriptor> descriptor_;
  std::string uri_;
  bool can_persist_;
  bool writable_;
};

std::optional<FileReference> ReadDirectory(ReferenceDescriptor descriptor, std::string name, const std::string& uri,
                                           bool writable) {
  try {
    return MakeDescriptorDirectoryReference(std::move(name), std::move(descriptor), writable, [uri] {
      const auto bytes = std::as_bytes(std::span(uri));
      return IoResult<Bytes>::Success(Bytes(bytes.begin(), bytes.end()));
    });
  } catch (const ReferenceFailure&) {
    return std::nullopt;
  }
}

std::optional<FileReference> ReadSelection(napi_env env, napi_value result, bool can_persist, bool drop) {
  std::int32_t fd = -1;
  Check(napi_get_value_int32(env, Property(env, result, "fd"), &fd));
  ReferenceDescriptor descriptor(fcntl(fd, F_DUPFD_CLOEXEC, 0));
  struct stat info{};
  if (descriptor.Get() < 0 || fstat(descriptor.Get(), &info) != 0) {
    return std::nullopt;
  }
  FileReferenceMetadata metadata;
  metadata.name = ReadString(env, Property(env, result, "name"));
  auto uri = ReadString(env, Property(env, result, "uri"));
  bool writable = false;
  Check(napi_get_value_bool(env, Property(env, result, "writable"), &writable));
  if (drop && S_ISDIR(info.st_mode)) {
    // A drop grants access through the open descriptor only, without a persistent picker bookmark.
    return MakeDescriptorDirectoryReference(std::move(metadata.name), std::move(descriptor), false, {});
  }
  if (S_ISDIR(info.st_mode) && can_persist) {
    return ReadDirectory(std::move(descriptor), std::move(metadata.name), uri, writable);
  }
  if (!S_ISREG(info.st_mode)) {
    return std::nullopt;
  }
  metadata.type = FileType::File;
  metadata.size = static_cast<std::uint64_t>(info.st_size);
  if (auto mime = ReadString(env, Property(env, result, "mimeType")); !mime.empty()) {
    metadata.content_type = std::move(mime);
  }
  metadata.can_write = !drop && writable;
  return MakeOhosPickedFile(std::move(descriptor), std::move(metadata), std::move(uri), can_persist);
}

std::optional<std::vector<FileReference>> ReadSelections(napi_env env, napi_value results, bool can_persist,
                                                         bool drop = false) {
  std::uint32_t length = 0;
  Check(napi_get_array_length(env, results, &length));
  std::vector<FileReference> files;
  files.reserve(length);
  for (std::uint32_t index = 0; index < length; ++index) {
    napi_value result;
    Check(napi_get_element(env, results, index, &result));
    auto file = ReadSelection(env, result, can_persist, drop);
    if (!file) {
      return std::nullopt;
    }
    files.push_back(std::move(*file));
  }
  return files;
}

IoError FileAccessError(IoErrorCode code) {
  return {code, "HuxerUI OHOS file access operation failed"};
}

IoResult<std::vector<std::string>> ReadDroppedUris(ArkUI_DragEvent& event) {
  const OhosUdmfData data(OH_UdmfData_Create(), &OH_UdmfData_Destroy);
  if (!data || OH_ArkUI_DragEvent_GetUdmfData(&event, data.get()) != 0) {
    return IoResult<std::vector<std::string>>::Failure(
        {IoErrorCode::Io, "HuxerUI could not read the OHOS file drop data"});
  }
  unsigned int count = 0;
  auto** records = OH_UdmfData_GetRecords(data.get(), &count);
  if (!records || count == 0) {
    return IoResult<std::vector<std::string>>::Failure(FileAccessError(IoErrorCode::NotFound));
  }
  if (count > 4096) {
    return IoResult<std::vector<std::string>>::Failure(FileAccessError(IoErrorCode::TooLarge));
  }
  const std::unique_ptr<OH_UdsFileUri, decltype(&OH_UdsFileUri_Destroy)> value(
      OH_UdsFileUri_Create(), &OH_UdsFileUri_Destroy);
  if (!value) {
    return IoResult<std::vector<std::string>>::Failure(FileAccessError(IoErrorCode::Io));
  }
  std::vector<std::string> uris;
  uris.reserve(count);
  for (unsigned int index = 0; index < count; ++index) {
    if (OH_UdmfRecord_GetFileUri(records[index], value.get()) != UDMF_E_OK) {
      return IoResult<std::vector<std::string>>::Failure(
          {IoErrorCode::Unsupported, "HuxerUI OHOS drop did not contain a file or directory URI"});
    }
    const auto* uri = OH_UdsFileUri_GetFileUri(value.get());
    if (!uri || (!std::string_view(uri).starts_with("file://") && !std::string_view(uri).starts_with("datashare://"))) {
      return IoResult<std::vector<std::string>>::Failure(
          {IoErrorCode::Unsupported, "HuxerUI OHOS drop did not provide a file URI"});
    }
    uris.emplace_back(uri);
  }
  return IoResult<std::vector<std::string>>::Success(std::move(uris));
}

Task<IoResult<void>> WithoutFiles(Task<IoResult<std::vector<FileReference>>> operation) {
  auto result = co_await std::move(operation);
  if (!result.Succeeded()) {
    co_return FileAccessError(result.Error().code);
  }
  co_return IoResult<void>::Success();
}

Task<IoResult<FileReference>> RestoredFile(Task<IoResult<std::vector<FileReference>>> operation) {
  auto result = co_await std::move(operation);
  if (!result.Succeeded()) {
    co_return std::move(result).Error();
  }
  if (result.Value().size() != 1) {
    co_return FileAccessError(IoErrorCode::Io);
  }
  co_return IoResult<FileReference>::Success(std::move(result.Value().front()));
}

} // namespace

FileReference MakeOhosPickedFile(ReferenceDescriptor descriptor, FileReferenceMetadata metadata,
                                 std::string uri, bool can_persist) {
  const int flags = fcntl(descriptor.Get(), F_GETFL);
  metadata.can_write = metadata.can_write && flags >= 0 && (flags & O_ACCMODE) == O_RDWR;
  auto file = std::make_shared<PickedFile>(std::move(descriptor), std::move(uri), can_persist, metadata.can_write);
  return MakeFileReference(std::move(metadata), std::move(file));
}

std::optional<std::string> OhosFileUri(const File& file, bool allow_directory) {
  const auto& path = file.Path();
  if (path.size() > std::numeric_limits<unsigned int>::max() ||
      (!file.IsFile() && !(allow_directory && file.IsDirectory()))) {
    return std::nullopt;
  }
  char* uri = nullptr;
  const auto status = OH_FileUri_GetUriFromPath(path.c_str(), static_cast<unsigned int>(path.size()), &uri);
  const std::unique_ptr<char, decltype(&std::free)> owned(uri, &std::free);
  return status == ERR_OK && owned ? std::optional<std::string>(owned.get()) : std::nullopt;
}

std::optional<std::string> OhosFileUri(const FileReference& reference, bool allow_directory) {
  const auto backend = FileReferenceBackend::Of(reference);
  if (const auto* file = dynamic_cast<const PickedFile*>(backend.get()); file && !file->Uri().empty()) {
    return file->Uri();
  }
  if (const auto file = reference.AsFile()) return OhosFileUri(*file, allow_directory);
  if (allow_directory && reference.Type() == FileType::Directory) {
    // Only a picked root has a shareable URI. Never invent a path for one of its descendants.
    if (auto bookmark = backend->MakeBookmark(); bookmark.Succeeded() && !bookmark->empty()) {
      std::string uri(reinterpret_cast<const char*>(bookmark->data()), bookmark->size());
      if (uri.starts_with("file://") || uri.starts_with("datashare://")) return uri;
    }
  }
  return std::nullopt;
}

std::optional<std::vector<FileReference>> ReadOhosGrantedFiles(napi_env env, napi_value files) {
  return ReadSelections(env, files, false);
}

OhosFileAccess::OhosFileAccess(napi_env env, napi_value host) : env_(env) {
  Check(napi_get_value_bool(env_, Property(env_, host, "canOpenExternal"), &can_open_external_));
  Check(napi_create_reference(env_, host, 1, &host_));
}

OhosFileAccess::~OhosFileAccess() {
  Disconnect();
}

Task<IoResult<void>> OhosFileAccess::Remember(std::string key, std::shared_ptr<FileReferenceBackend> reference) {
  const auto* file = dynamic_cast<const PickedFile*>(reference.get());
  std::vector<std::string> uris;
  if (file && file->CanPersist()) {
    uris.push_back(file->Uri());
  } else if (auto bookmark = reference->MakeBookmark(); bookmark.Succeeded() && !bookmark.Value().empty()) {
    const auto& bytes = bookmark.Value();
    uris.emplace_back(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  } else {
    co_return FileAccessError(IoErrorCode::Unsupported);
  }
  co_return co_await WithoutFiles(Start("remember", std::move(key), std::move(uris)));
}

Task<IoResult<FileReference>> OhosFileAccess::Restore(std::string key) {
  return RestoredFile(Start("restore", std::move(key)));
}

Task<IoResult<void>> OhosFileAccess::Forget(std::string key) {
  return WithoutFiles(Start("forget", std::move(key)));
}

Task<IoResult<std::vector<FileReference>>> OhosFileAccess::OpenUris(std::vector<std::string> uris) {
  return Start("open", {}, std::move(uris));
}

FileDropPreparation OhosFileAccess::PrepareDrop(ArkUI_DragEvent& event) {
  // The shared receiver invokes preparation before the ArkUI drop callback returns.
  return [this, &event](FileDropCompletion completion) -> std::function<void()> {
    auto uris = ReadDroppedUris(event);
    if (!uris.Succeeded()) {
      OH_ArkUI_DragEvent_SetDragResult(&event, ARKUI_DRAG_RESULT_FAILED);
      completion(IoResult<std::vector<FileReference>>::Failure(std::move(uris).Error()));
      return {};
    }
    auto request = std::make_shared<std::optional<std::int32_t>>(0);
    if (OH_ArkUI_DragEvent_RequestDragEndPending(&event, &**request) != 0) {
      OH_ArkUI_DragEvent_SetDragResult(&event, ARKUI_DRAG_RESULT_FAILED);
      completion(IoResult<std::vector<FileReference>>::Failure(
          {IoErrorCode::Io, "HuxerUI could not keep the OHOS file drop pending"}));
      return {};
    }
    const auto finish = [request](ArkUI_DragResult result) {
      if (const auto id = std::exchange(*request, std::nullopt)) {
        OH_ArkUI_NotifyDragResult(*id, result);
        OH_ArkUI_NotifyDragEndPendingDone(*id);
      }
    };
    auto cancel = Start("open", {}, std::move(uris).Value(),
        [finish, completion = std::move(completion)](auto result) {
          finish(result.Succeeded() ? ARKUI_DRAG_RESULT_SUCCESSFUL : ARKUI_DRAG_RESULT_FAILED);
          completion(std::move(result));
        }, true);
    if (!cancel) {
      return {};
    }
    return [finish, cancel = std::move(cancel)] {
      cancel();
      finish(ARKUI_DRAG_RESULT_CANCELED);
    };
  };
}

ExternalOpenCapabilities OhosFileAccess::Capabilities() const noexcept {
  const bool available = host_ && can_open_external_;
  return {.can_open_uri = available, .can_open_file = available};
}

std::function<void()> OhosFileAccess::OpenUri(Uri uri, ExternalOpenCompletion completion) {
  return Start("viewUri", {}, {uri.ToString()},
               [completion = std::move(completion)](auto result) { completion(result.Succeeded()); });
}

std::function<void()> OhosFileAccess::OpenFile(File file, ExternalOpenCompletion completion) {
  return ViewFile(OhosFileUri(file), {}, std::move(completion));
}

std::function<void()> OhosFileAccess::OpenFileReference(FileReference file, ExternalOpenCompletion completion) {
  auto uri = file.Type() == FileType::File ? OhosFileUri(file) : std::nullopt;
  auto mime = file.ContentType().value_or("");
  // Keep the original grant alive until the receiving ability has accepted the URI.
  return ViewFile(std::move(uri), std::move(mime),
                  [file = std::move(file), completion = std::move(completion)](bool ok) { completion(ok); });
}

std::function<void()> OhosFileAccess::RevealFile(File, ExternalOpenCompletion completion) {
  completion(false);
  return {};
}

napi_value OhosFileAccess::Complete(napi_callback_info info) {
  napi_value args[4];
  std::size_t count = std::size(args);
  Check(napi_get_cb_info(env_, info, &count, args, nullptr, nullptr));
  if (count != std::size(args)) {
    return nullptr;
  }
  const auto node = pending_.extract(ReadString(env_, args[0]));
  if (node.empty()) {
    return nullptr;
  }
  std::int32_t status = 0;
  bool can_persist = false;
  Check(napi_get_value_int32(env_, args[2], &status));
  Check(napi_get_value_bool(env_, args[3], &can_persist));
  const auto& request = node.mapped();
  IoErrorCode error = IoErrorCode::Io;
  switch (static_cast<AccessStatus>(status)) {
  case AccessStatus::Success: {
    std::optional<std::vector<FileReference>> files;
    try {
      files = ReadSelections(env_, args[1], can_persist && !request.drop, request.drop);
    } catch (const std::exception&) {}
    if (files) {
      request.complete(IoResult<std::vector<FileReference>>::Success(std::move(*files)));
      return nullptr;
    }
    break;
  }
  case AccessStatus::NotFound: error = IoErrorCode::NotFound; break;
  case AccessStatus::Denied: error = IoErrorCode::PermissionDenied; break;
  case AccessStatus::Unsupported: error = IoErrorCode::Unsupported; break;
  case AccessStatus::TooLarge: error = IoErrorCode::TooLarge; break;
  default: break;
  }
  request.complete(IoResult<std::vector<FileReference>>::Failure(FileAccessError(error)));
  return nullptr;
}

void OhosFileAccess::Disconnect() noexcept {
  if (host_) {
    napi_delete_reference(env_, std::exchange(host_, nullptr));
  }
  for (const auto& [token, request] : std::exchange(pending_, {})) {
    request.complete(IoResult<std::vector<FileReference>>::Failure(FileAccessError(IoErrorCode::Unsupported)));
  }
}

std::function<void()> OhosFileAccess::ViewFile(std::optional<std::string> uri, std::string mime,
                                               ExternalOpenCompletion completion) {
  if (!uri) {
    completion(false);
    return {};
  }
  return Start("viewFile", mime, {std::move(*uri)},
               [completion = std::move(completion)](auto result) { completion(result.Succeeded()); });
}

Task<IoResult<std::vector<FileReference>>> OhosFileAccess::Start(std::string operation, std::string key,
                                                                 std::vector<std::string> uris) {
  return AwaitCallback<IoResult<std::vector<FileReference>>>(
      [owner = weak_from_this(), operation = std::move(operation), key = std::move(key), uris = std::move(uris)]
      (CallbackCompletion<IoResult<std::vector<FileReference>>> completion) -> std::function<void()> {
        const auto access = owner.lock();
        if (!access) {
          completion.Complete(IoResult<std::vector<FileReference>>::Failure(FileAccessError(IoErrorCode::Unsupported)));
          return {};
        }
        return access->Start(operation, key, std::move(uris),
                             [completion](auto result) { completion.Complete(std::move(result)); });
      });
}

std::function<void()> OhosFileAccess::Start(std::string_view operation, std::string_view key,
                                            std::vector<std::string> uris, FileDropCompletion completion, bool drop) {
  if (!host_) {
    completion(IoResult<std::vector<FileReference>>::Failure(FileAccessError(IoErrorCode::Unsupported)));
    return {};
  }
  const auto token = std::to_string(++next_request);
  try {
    const HandleScope scope(env_);
    pending_.emplace(token, Request{completion, drop});
    Call(env_, host_, "accessFiles",
         {String(env_, token), String(env_, operation), String(env_, key), Strings(env_, uris)});
  } catch (const std::exception&) {
    pending_.erase(token);
    completion(IoResult<std::vector<FileReference>>::Failure(FileAccessError(IoErrorCode::Io)));
    return {};
  }
  return [owner = weak_from_this(), token] {
    if (const auto access = owner.lock()) {
      access->pending_.erase(token);
    }
  };
}

OhosFilePicker::OhosFilePicker(napi_env env, napi_value host) : env_(env) {
  Check(napi_get_value_bool(env_, Property(env_, host, "canSelectDirectory"), &can_select_directory_));
  Check(napi_create_reference(env_, host, 1, &host_));
}

OhosFilePicker::~OhosFilePicker() {
  ReleaseHost();
}

bool OhosFilePicker::CanOpenFiles() const noexcept {
  return host_ != nullptr;
}

bool OhosFilePicker::CanSaveFiles() const noexcept {
  return host_ != nullptr;
}

bool OhosFilePicker::CanOpenDirectories(bool) const noexcept {
  return host_ && can_select_directory_;
}

std::function<void()> OhosFilePicker::OpenFiles(FilePickerFilter filter, bool multiple,
                                                FilePickerOpenCompletion completion) {
  const HandleScope scope(env_);
  request_ = std::to_string(++next_request);
  open_completion_ = std::move(completion);
  napi_value select_multiple;
  Check(napi_get_boolean(env_, multiple, &select_multiple));
  Call(env_, host_, "openFiles", {String(env_, request_), select_multiple, Strings(env_, filter.extensions),
                                  Strings(env_, filter.content_types)});
  // The shared controller waits for dismissal before presenting another picker.
  return {};
}

std::function<void()> OhosFilePicker::SaveFile(File source, SaveFileOptions options,
                                               FilePickerSaveCompletion completion) {
  const HandleScope scope(env_);
  request_ = std::to_string(++next_request);
  save_completion_ = std::move(completion);
  const auto name = options.suggested_name.empty() ? source.Name() : options.suggested_name;
  Call(env_, host_, "saveFile",
       {String(env_, request_), String(env_, source.Path()), String(env_, name),
        Strings(env_, options.filter.extensions), Strings(env_, options.filter.content_types)});
  return {};
}

std::function<void()> OhosFilePicker::OpenDirectory(bool writable, FilePickerOpenCompletion completion) {
  const HandleScope scope(env_);
  request_ = std::to_string(++next_request);
  open_completion_ = [writable, completion = std::move(completion)](std::vector<FileReference> files) {
    if (files.size() != 1 || files.front().Type() != FileType::Directory || (writable && !files.front().CanWrite())) {
      files.clear();
    }
    completion(std::move(files));
  };
  napi_value write_access;
  Check(napi_get_boolean(env_, writable, &write_access));
  Call(env_, host_, "openDirectory", {String(env_, request_), write_access});
  return {};
}

void OhosFilePicker::CompleteOpen(napi_value token, napi_value selections) {
  if (!open_completion_ || !Matches(token)) {
    return;
  }
  auto files = ReadSelections(env_, selections, true);
  request_.clear();
  std::exchange(open_completion_, {})(std::move(files).value_or(std::vector<FileReference>{}));
}

void OhosFilePicker::CompleteSave(napi_value token, napi_value succeeded, napi_value selections) {
  if (!save_completion_ || !Matches(token)) {
    return;
  }
  SaveFileResult result;
  Check(napi_get_value_bool(env_, succeeded, &result.saved));
  if (result.saved) {
    if (auto files = ReadSelections(env_, selections, true); files && files->size() == 1) {
      result.destination = std::move(files->front());
    }
  }
  request_.clear();
  std::exchange(save_completion_, {})(std::move(result));
}

void OhosFilePicker::ReleaseHost() noexcept {
  open_completion_ = {};
  save_completion_ = {};
  if (host_) {
    napi_delete_reference(env_, std::exchange(host_, nullptr));
  }
}

bool OhosFilePicker::Matches(napi_value value) const {
  return ReadString(env_, value) == request_;
}

} // namespace huxerui::detail
