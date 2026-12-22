#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <huxerui/data.h>
#include <huxerui/stream.h>
#include <huxerui/task.h>

namespace huxerui {

class FileReference;
class UiWindow;

namespace detail {
class FilePickerController;
class FilePickerTransport;
class FileReferenceBackend;
struct FileReferenceMetadata;
FileReference
MakeFileReference(FileReferenceMetadata metadata, std::shared_ptr<FileReferenceBackend> backend);
} // namespace detail

/// @brief The kind of entry reported by a file system or document provider.
enum class FileType {
  /// An ordinary file whose contents can be read as bytes.
  File,
  /// A directory whose immediate children can be enumerated.
  Directory,
  /// An entry that is neither an ordinary file nor a directory, such as a device or socket.
  Other,
};

/// @brief Best-effort metadata collected by File::Stat() or File::StatAsync().
/// The fields describe the entry when queried; they are not kept in sync with later changes.
struct FileInfo {
  /// The entry kind. Local status queries follow symbolic links.
  FileType type = FileType::Other;
  /// The file length in bytes, or zero for a directory or other entry kind.
  std::uint64_t size = 0;
  /// The last modification time, when available, converted to the system clock.
  std::optional<std::chrono::system_clock::time_point> modified_at;

  bool operator==(const FileInfo&) const = default;
};

/// Controls how File::OpenWrite() and File::OpenWriteAsync() initialize the destination.
enum class FileWriteMode {
  /// Creates the file if needed and otherwise discards its previous contents.
  Truncate,
  /// Creates the file if needed and writes after its current contents.
  Append,
};

/// Controls which byte operations a RandomAccessStream permits after opening.
enum class FileAccessMode {
  /// Permits reading existing bytes.
  ReadOnly,
  /// Permits writing bytes at explicit offsets.
  WriteOnly,
  /// Permits both reading and writing.
  ReadWrite,
};

/// Controls file creation and truncation when opening a RandomAccessStream.
enum class FileOpenMode {
  /// Requires an existing file and preserves its contents.
  OpenExisting,
  /// Exclusively creates a new empty local file or returns AlreadyExists.
  CreateNew,
  /// Requires an existing file and truncates it to zero bytes.
  TruncateExisting,
};

/// @brief A normalized absolute UTF-8 path in the application's local file system.
/// A File is a path value, not an open handle or an access grant. Relative input is resolved against the
/// current directory when the value is created. Normalization is lexical: it does not require the entry
/// to exist, resolve symbolic links, or restrict access to a directory subtree. Use FileReference for
/// picker- or provider-owned entries that cannot be represented by an application-accessible local path.
///
/// Synchronous methods perform I/O on the calling thread. Async methods return lazy tasks to await within
/// a TaskScope execution; native I/O runs on workers and continuations resume on the owning application thread.
/// Tasks retain the path and owned arguments. Cancelling a task suppresses result delivery but does not
/// guarantee that queued or running local I/O stops, and never rolls back writes.
///
/// Operational failures use IoResult or false. Invalid caller-supplied text or path segments throw
/// std::invalid_argument; allocation and task infrastructure failures may also throw.
/// On Web, paths refer to the virtual file system, not arbitrary user-disk paths. Mutations under persistent
/// application roots require async methods, which wait for persistence; browser quota and eviction still apply.
/// @code{.cpp}
/// Task<bool> SaveReport(File directory) {
///   if (!co_await directory.CreateDirectoriesAsync()) {
///     co_return false;
///   }
///   File report = directory.Child("report.txt");
///   co_return co_await report.WriteStringAsync("Hello\n");
/// }
/// @endcode
class File final {
public:
  explicit File(std::string_view path);
  explicit File(std::u8string_view path);
  explicit File(const Uri& uri);
  File(const File& parent, std::string_view child);
  File(const File&) = default;
  File(File&&) noexcept = default;
  File& operator=(const File&) = default;
  File& operator=(File&&) noexcept = default;

  bool operator==(const File&) const noexcept;

  /// @brief Returns the stored path without accessing the file system.
  /// @return An absolute, lexically normalized UTF-8 path using forward slashes as separators.
  std::string Path() const;

  /// @brief Extracts the filename component without accessing the file system.
  /// @return The final filename, including its extension, or an empty string if there is no filename component.
  std::string Name() const;

  /// @brief Extracts the filename without its final extension.
  /// @return For example, "report.tar" for "report.tar.gz"; a leading dot alone does not introduce an extension.
  std::string Stem() const;

  /// @brief Extracts the final filename extension, including its leading dot.
  /// @return For example, ".gz" for "report.tar.gz", or an empty string if no extension is present.
  std::string Extension() const;

  /// @brief Computes the lexical parent path without checking whether it exists.
  /// @return The absolute parent path, or std::nullopt at a file-system root.
  std::optional<std::string> ParentPath() const;

  /// @brief Computes the lexical parent as another path value.
  /// @return The parent File, or std::nullopt at a file-system root.
  std::optional<File> Parent() const;

  /// @brief Appends exactly one child name without creating or opening an entry.
  /// @param name A nonempty UTF-8 name other than "." or "..", with no NUL or slash; Windows also rejects backslashes.
  /// @return The normalized child path. This File need not currently name an existing directory.
  /// @throws std::invalid_argument If name is not a valid single path segment.
  File Child(std::string_view name) const;

  /// @brief Resolves a relative path lexically against this path.
  /// @param relative_path A nonempty UTF-8 path with no NUL or root component; multiple segments and ".." are allowed.
  /// @return The normalized absolute result, which may be outside this directory when ".." is used.
  /// @throws std::invalid_argument If relative_path is malformed or contains a root component.
  /// @warning This is path composition, not a containment or symbolic-link security check.
  File Resolve(std::string_view relative_path) const;

  /// @brief Encodes this local path as a file URI without accessing the entry.
  /// @return A file-scheme Uri; it does not grant access or represent a provider-owned FileReference.
  Uri ToUri() const;

  /// @brief Checks whether the path resolves to an existing entry, following symbolic links.
  /// @return False for a missing entry or a status-query failure. Use Stat() when the error category matters.
  bool Exists() const;

  /// @brief Checks whether the path resolves to an ordinary file, following symbolic links.
  /// @return False for another entry kind, a missing entry, or a status-query failure.
  bool IsFile() const;

  /// @brief Checks whether the path resolves to a directory, following symbolic links.
  /// @return False for another entry kind, a missing entry, or a status-query failure.
  bool IsDirectory() const;

  /// @brief Queries the entry kind, file size, and available modification time, following symbolic links.
  /// @return Best-effort metadata or an IoError. The fields are not an atomic snapshot against concurrent changes.
  IoResult<FileInfo> Stat() const;

  /// @brief Opens an ordinary file for synchronous incremental reads.
  /// @return A uniquely owned stream or an IoError. The stream returns zero at EOF.
  IoResult<InputStream> OpenRead() const;

  /// @brief Opens a synchronous incremental writer, creating the file when it is missing.
  /// @param mode Whether to truncate existing contents or append after them.
  /// @return A uniquely owned stream or an IoError. Call Close() to finalize output.
  /// @warning Web persistent paths require OpenWriteAsync().
  IoResult<OutputStream> OpenWrite(FileWriteMode mode = FileWriteMode::Truncate) const;

  /// @brief Opens an ordinary local file for random access on the calling thread.
  /// @param access Permitted byte operations. Creation and truncation require write access.
  /// @param mode Whether to preserve an existing file, exclusively create a new file, or truncate an existing file.
  /// @return A uniquely owned stream or an IoError. Opening a directory reports IsDirectory.
  /// @throws std::invalid_argument If either mode is invalid or read-only access is combined with creation
  /// or truncation.
  /// Writable random access to Web paths that require asynchronous persistence reports Unsupported.
  IoResult<RandomAccessStream> OpenRandomAccess(
      FileAccessMode access = FileAccessMode::ReadOnly, FileOpenMode mode = FileOpenMode::OpenExisting
  ) const;

  /// @brief Maps an ordinary file into read-only memory on the calling thread without copying its contents.
  /// @return A retained view of the whole file, empty for an empty file. Web and files that cannot be mapped
  /// report Unsupported. A file too large to address reports TooLarge.
  /// Copies and slices keep the mapping alive. AsBytes() only borrows the memory.
  /// @warning Keep the file unchanged until the last view is released. Truncation or loss of the backing
  /// storage can fault on a later memory access, after this call has succeeded.
  IoResult<BufferReference> MapReadOnly() const;

  /// @brief Reads an entire ordinary file into owned memory.
  /// @return Bytes, including an empty buffer for an empty file, or an IoError such as NotFound, IsDirectory,
  /// Unsupported for a non-ordinary entry, or TooLarge when the result cannot be represented.
  IoResult<Bytes> ReadBytes() const;

  /// @brief Reads the entire file as UTF-8 text, removing one leading UTF-8 byte-order mark if present.
  /// @return The decoded string without newline conversion, or an IoError, including InvalidEncoding for
  /// malformed UTF-8 contents. An empty file is a successful empty string.
  IoResult<std::string> ReadString() const;

  /// @brief Creates or truncates a file and writes the supplied bytes; its parent directory must already exist.
  /// @param bytes Data borrowed for the duration of this call. An empty span still creates or truncates the file.
  /// @return True on success; false on failure. Failure may leave a truncated or partially written destination.
  /// @warning This is not an atomic replacement. Web persistent paths require WriteBytesAsync().
  bool WriteBytes(std::span<const std::byte> bytes) const;

  /// @brief Creates or truncates a file and writes UTF-8 text, without adding a byte-order mark or newline.
  /// @param value Valid UTF-8 text borrowed during the call; an empty string still creates or truncates the file.
  /// @return True on success; false on an I/O failure. Parent and partial-write rules are those of WriteBytes().
  /// @throws std::invalid_argument If value is not valid UTF-8; validation occurs before writing.
  bool WriteString(std::string_view value) const;

  /// @brief Appends bytes, creating the file if needed; its parent directory must already exist.
  /// @param bytes Data borrowed during the call. Empty data still creates a missing file.
  /// @return True on success; false on failure, which may leave a partial append.
  /// No cross-writer transaction is provided. Web persistent paths require AppendBytesAsync().
  bool AppendBytes(std::span<const std::byte> bytes) const;

  /// @brief Appends UTF-8 text without adding a byte-order mark or newline.
  /// @param value Valid UTF-8 text borrowed during the call; existing file contents are not decoded or validated.
  /// @return True on success; false on an I/O failure. Creation and partial-write rules are those of AppendBytes().
  /// @throws std::invalid_argument If value is not valid UTF-8; validation occurs before appending.
  bool AppendString(std::string_view value) const;

  /// @brief Enumerates immediate children, including hidden entries, without reading their contents.
  /// @return Child paths in unspecified order, or an IoError. An empty directory yields a successful empty vector.
  /// Enumeration is not recursive and is not a snapshot against concurrent directory changes.
  IoResult<std::vector<File>> ListChildren() const;

  /// @brief Creates this directory only; its parent must already exist.
  /// @return True if created or already a directory; false on failure or a conflicting non-directory entry.
  bool CreateDirectory() const;

  /// @brief Creates this directory and any missing ancestor directories.
  /// @return True if the directory exists after the operation; false on failure, possibly after creating some parents.
  bool CreateDirectories() const;

  /// @brief Removes a file, symbolic link, or empty directory without recursively removing children.
  /// @return True if removed or already absent; false on failure, a nonempty directory, or a protected path.
  /// File-system roots, application storage roots, and their ancestors are protected from deletion.
  bool Delete() const;

  /// @brief Removes an entry and, for a directory, all descendants; symbolic links are removed rather than traversed.
  /// @return True if removed or already absent; false on failure or a path protected by the same rules as Delete().
  /// @warning Deletion does not use a trash/recycle bin and has no rollback; failure may leave a partially deleted
  /// tree.
  bool DeleteRecursively() const;

  /// @brief Copies one ordinary file without creating parent directories or recursively copying a directory.
  /// @param destination The complete target file path, not a directory into which the source name is appended.
  /// @param overwrite Whether an existing destination file may be replaced; false rejects a conflicting entry.
  /// @return True on success; false on failure or conflict. A failed copy may leave partial destination contents.
  bool CopyTo(const File& destination, bool overwrite = false) const;

  /// @brief Moves a file or directory using the local file system's rename operation.
  /// @param destination The complete target path, whose parent must already exist.
  /// @param overwrite Whether to allow replacement, subject to platform rename and entry-kind restrictions.
  /// @return True on success; false on failure or conflict. There is no cross-file-system copy-and-delete fallback.
  /// This path value remains unchanged after the move. The overwrite check is not a cross-process transaction.
  bool MoveTo(const File& destination, bool overwrite = false) const;

  /// @brief Performs Stat() asynchronously.
  /// @return A task yielding the metadata or an IoError, with the same semantics as Stat().
  Task<IoResult<FileInfo>> StatAsync() const;

  /// @brief Opens an ordinary file for incremental reads performed on the file worker path.
  /// @return A task yielding a uniquely owned async stream or an IoError.
  Task<IoResult<AsyncInputStream>> OpenReadAsync() const;

  /// @brief Opens an incremental writer whose blocking operations use the file worker path.
  /// @param mode Whether to truncate existing contents or append after them.
  /// @return A task yielding a uniquely owned async stream or an IoError. CloseAsync() includes required Web
  /// persistence.
  Task<IoResult<AsyncOutputStream>> OpenWriteAsync(FileWriteMode mode = FileWriteMode::Truncate) const;

  /// @brief Performs ReadBytes() asynchronously; this is not a streaming read.
  /// @return A task yielding the complete byte buffer or an IoError.
  Task<IoResult<Bytes>> ReadBytesAsync() const;

  /// @brief Performs ReadString() asynchronously, including its UTF-8 validation and byte-order-mark handling.
  /// @return A task yielding the complete string or an IoError.
  Task<IoResult<std::string>> ReadStringAsync() const;

  /// @brief Performs WriteBytes() asynchronously with task-owned input and any required Web persistence.
  /// @param bytes The complete data to write, retained by the returned task.
  /// @return A task yielding true on success or false on failure; cancellation does not guarantee writes stop.
  Task<bool> WriteBytesAsync(Bytes bytes) const;

  /// @brief Performs WriteString() asynchronously with task-owned text and any required Web persistence.
  /// @param value Valid UTF-8 text retained by the returned task, written without newline conversion.
  /// @return A task yielding true on success or false on failure, with the same write semantics as WriteString().
  /// @throws std::invalid_argument If value is not valid UTF-8, before the task is returned.
  Task<bool> WriteStringAsync(std::string value) const;

  /// @brief Performs AppendBytes() asynchronously with task-owned input and any required Web persistence.
  /// @param bytes The data to append, retained by the returned task.
  /// @return A task yielding true on success or false on failure, with the same append semantics as AppendBytes().
  Task<bool> AppendBytesAsync(Bytes bytes) const;

  /// @brief Performs AppendString() asynchronously with task-owned text and any required Web persistence.
  /// @param value Valid UTF-8 text retained by the returned task.
  /// @return A task yielding true on success or false on failure, with the same append semantics as AppendString().
  /// @throws std::invalid_argument If value is not valid UTF-8, before the task is returned.
  Task<bool> AppendStringAsync(std::string value) const;

  /// @brief Performs ListChildren() asynchronously.
  /// @return A task yielding the immediate child paths or an IoError.
  Task<IoResult<std::vector<File>>> ListChildrenAsync() const;

  /// @brief Performs CreateDirectory() asynchronously, including any required Web persistence.
  /// @return A task yielding true if created or already a directory, or false on failure.
  Task<bool> CreateDirectoryAsync() const;

  /// @brief Performs CreateDirectories() asynchronously, including any required Web persistence.
  /// @return A task yielding true on success or false on failure, with no rollback of created directories.
  Task<bool> CreateDirectoriesAsync() const;

  /// @brief Performs Delete() asynchronously, including any required Web persistence.
  /// @return A task yielding true if removed or already absent, or false on failure or a protected path.
  Task<bool> DeleteAsync() const;

  /// @brief Performs DeleteRecursively() asynchronously, including any required Web persistence.
  /// @return A task yielding true on success or false on failure; cancellation cannot restore removed entries.
  Task<bool> DeleteRecursivelyAsync() const;

  /// @brief Performs CopyTo() asynchronously, including any required Web persistence.
  /// @param destination The complete target file path, retained by the task; its parent must already exist.
  /// @param overwrite Whether an existing destination file may be replaced.
  /// @return A task yielding true on success or false on failure, with the same copy semantics as CopyTo().
  Task<bool> CopyToAsync(File destination, bool overwrite = false) const;

  /// @brief Performs MoveTo() asynchronously, including any required Web persistence.
  /// @param destination The complete target path, retained by the task; its parent must already exist.
  /// @param overwrite Whether replacement is allowed under the platform's rename rules.
  /// @return A task yielding true on success or false on failure; neither File value is retargeted by the move.
  Task<bool> MoveToAsync(File destination, bool overwrite = false) const;

private:
  std::string path_;
};

/// @brief Counts returned only after CopyDirectoryContentsToAsync() completes successfully.
/// A failed or cancelled operation can leave completed output behind, but does not return a partial summary.
struct DirectoryCopySummary {
  /// The number of files successfully copied, including overwritten files.
  std::uint64_t files_copied = 0;
  /// The number of new directories created below the destination root; reused directories are not counted.
  std::uint64_t directories_created = 0;
  /// The number of content bytes actually copied, rather than the sum of possibly stale metadata sizes.
  std::uint64_t bytes_copied = 0;

  bool operator==(const DirectoryCopySummary&) const = default;
};

/// @brief A retained access capability for a file or directory supplied by a picker, drop, or platform activation.
/// Unlike File, this value retains access and does not require a local path. AsFile() explicitly exposes a known
/// local path when available; document providers and browser handles may have none. Metadata is a creation-time
/// snapshot; later operations can fail if the entry changes, a provider becomes unavailable, or permission is revoked.
///
/// Copies share the underlying access lifetime. Enumerated or created children retain their own access, so
/// destroying the parent value does not invalidate them. Use RememberAsync() to opt in to restoring access after
/// an application restart. A read-only grant is never upgraded implicitly.
///
/// Prefer asynchronous operations when both forms are available for the broadest Web compatibility.
/// Synchronous I/O blocks the calling thread and returns Unsupported when the provider requires asynchronous access.
/// Async methods return lazy tasks to await within a TaskScope. Tasks retain the capability and arguments.
/// Cancellation suppresses delivery and requests cooperative cancellation where supported. An in-flight provider
/// operation may still finish, and completed writes remain in effect.
/// @code{.cpp}
/// Task<bool> AddReport(FileReference destination, File report) {
///   auto folder = co_await destination.CreateDirectoryAsync("reports");
///   if (!folder.Succeeded()) {
///     co_return false;
///   }
///   auto copied = co_await folder->CopyFileFromAsync(report, "latest.txt", true);
///   co_return copied.Succeeded();
/// }
/// @endcode
class FileReference final {
public:
  FileReference(const FileReference&) = default;
  FileReference(FileReference&&) noexcept = default;
  FileReference& operator=(const FileReference&) = default;
  FileReference& operator=(FileReference&&) noexcept = default;
  /// @brief Releases this value's share of the access capability; other values and pending tasks retain theirs.
  ~FileReference();

  /// @brief Returns the captured display name without contacting the provider.
  /// @return A UTF-8 name, or an empty string when unknown; this is not a path. Treat a known name as untrusted input
  /// rather than assuming File::Child() will accept it.
  std::string Name() const;

  /// @brief Returns the captured file length without contacting the provider.
  /// @return The size in bytes when known for a file, or std::nullopt for unknown sizes and non-file entries.
  /// Zero means a known empty file. Writes through this reference do not refresh the captured value.
  std::optional<std::uint64_t> Size() const;

  /// @brief Returns the captured MIME type without inspecting the current contents.
  /// @return A MIME type such as "text/plain", or std::nullopt when unknown or not a file; this is not a platform UTI.
  std::optional<std::string> ContentType() const;

  /// @brief Reports whether the retained grant and captured capability permit writing.
  /// @return True for a replaceable file or a directory supporting child creation; false for a read-only grant.
  /// This is not a fresh permission check. Directory writability does not guarantee every child can be overwritten.
  /// Writability does not imply synchronous access.
  bool CanWrite() const noexcept;

  /// @brief Returns the entry kind captured when this reference was produced.
  /// @return File, Directory, or Other; no provider query is performed and later changes are not reflected.
  FileType Type() const noexcept;

  /// @brief Returns the known local path of this file or directory, when its backend has one.
  /// @return A File path value, or std::nullopt for a reference without a local path. Local desktop references,
  /// including macOS security-scoped selections, have paths; Android document URIs and browser handles do not.
  /// This synchronous conversion does not perform I/O, copy or import contents, request permission, or refresh
  /// the stored path. Success does not guarantee the entry still exists or is accessible; renaming does not
  /// update the returned File or make it follow the reference's retained native identity.
  /// @warning File does not retain this reference's grant or temporary-file owner. Keep a FileReference alive
  /// throughout path-based use when access depends on those resources, such as Apple security-scoped selections.
  /// Windows local paths may outlive the reference; retained native handles can prevent ancestor renaming until
  /// all sharing references and pending operations release them. AsFile() itself does not release any handles.
  /// File operations use ordinary system permissions, not CanWrite(), and do not inherit reference coordination
  /// or grant-relative access. Continue using FileReference I/O when those semantics are required.
  /// @code{.cpp}
  /// Task<bool> WriteProjectSettings(FileReference project) {
  ///   auto directory = project.AsFile();
  ///   if (!directory) {
  ///     co_return false;
  ///   }
  ///   co_return co_await directory->Child("settings.json").WriteStringAsync("{}");
  /// }
  /// @endcode
  std::optional<File> AsFile() const;

  /// @brief Opens this ordinary referenced file for incremental reads on the calling thread.
  /// @return A uniquely owned stream or an IoError. The stream retains the grant independently.
  /// @throws std::logic_error If this reference was moved from.
  /// A provider without synchronous access reports Unsupported before opening the file.
  IoResult<InputStream> OpenRead() const;

  /// @brief Opens this writable ordinary referenced file for incremental replacement on the calling thread.
  /// @return A uniquely owned stream or an IoError. Call Close() to finalize output.
  /// @throws std::logic_error If this reference was moved from.
  /// The stream retains the grant independently. Opening may truncate the file, and a failed write may
  /// leave partial contents. A provider without synchronous access reports Unsupported before mutation.
  IoResult<OutputStream> OpenWrite() const;

  /// @brief Opens this ordinary referenced file for random access on the calling thread.
  /// @param access Permitted byte operations. Write access requires a writable reference.
  /// @param mode Whether to preserve or truncate the referenced file. Truncation requires write access.
  /// @return A uniquely owned stream or an IoError. The stream retains the grant independently.
  /// @throws std::invalid_argument For invalid modes, CreateNew, or read-only truncation.
  /// @throws std::logic_error If this reference was moved from.
  /// A provider without synchronous random access reports Unsupported before mutation.
  IoResult<RandomAccessStream> OpenRandomAccess(
      FileAccessMode access = FileAccessMode::ReadOnly, FileOpenMode mode = FileOpenMode::OpenExisting
  ) const;

  /// @brief Maps the whole referenced file on the calling thread, retaining access for the mapping's lifetime.
  /// @return A read-only view, empty for an empty file. Providers without direct mapping support, including
  /// Web and documents requiring coordinated reads, report Unsupported without copying the file.
  /// @throws std::logic_error If this reference was moved from.
  /// @warning As with File::MapReadOnly(), keep the file unchanged while any view or slice survives.
  IoResult<BufferReference> MapReadOnly() const;

  /// @brief Reads the complete referenced file into owned memory on the calling thread.
  /// @return Bytes or an IoError. An empty file yields a successful empty buffer. A provider without
  /// synchronous access reports Unsupported before reading.
  /// @throws std::logic_error If this reference was moved from.
  IoResult<Bytes> ReadBytes() const;

  /// @brief Reads the complete referenced file as UTF-8 text on the calling thread.
  /// @return Text with one leading UTF-8 byte-order mark removed and line endings preserved, or an IoError.
  /// Malformed UTF-8 reports InvalidEncoding. Other errors follow ReadBytes().
  /// @throws std::logic_error If this reference was moved from.
  IoResult<std::string> ReadString() const;

  /// @brief Enumerates the immediate children of this directory on the calling thread.
  /// @return Child references in unspecified order, or an IoError. Each child retains the original grant.
  /// @throws std::logic_error If this reference was moved from.
  /// Empty directories yield an empty vector. Hidden entries are included. Enumeration is not a snapshot.
  IoResult<std::vector<FileReference>> ListChildren() const;

  /// @brief Creates or reuses one immediate child directory on the calling thread.
  /// @param name A nonempty UTF-8 child name other than "." or "..", with no NUL, slash, or backslash.
  /// @return The child reference or an IoError. A conflicting non-directory reports AlreadyExists.
  /// @throws std::invalid_argument If name violates the portable single-segment rules.
  /// @throws std::logic_error If this reference was moved from.
  /// The parent must be writable. Unsupported synchronous creation fails before modifying the directory.
  IoResult<FileReference> CreateDirectory(std::string_view name) const;

  /// @brief Opens this ordinary referenced file for incremental asynchronous reads.
  /// @return A task yielding a uniquely owned stream or an IoError. Provider failures after opening also use IoResult.
  Task<IoResult<AsyncInputStream>> OpenReadAsync() const;

  /// @brief Opens this writable ordinary referenced file for incremental asynchronous replacement.
  /// @return A task yielding a uniquely owned truncating stream or an IoError. Call CloseAsync() to finalize output.
  /// Provider failures after opening also use IoResult.
  Task<IoResult<AsyncOutputStream>> OpenWriteAsync() const;

  /// @brief Reads the complete contents of an ordinary referenced file into owned memory.
  /// @return A task yielding Bytes or an IoError; directories report IsDirectory and unsupported kinds report
  /// Unsupported. An empty file yields a successful empty buffer; this method is not a streaming interface.
  Task<IoResult<Bytes>> ReadBytesAsync() const;

  /// @brief Reads the complete referenced file as UTF-8 text, stripping one leading UTF-8 byte-order mark.
  /// @return A task yielding text without newline conversion, or an IoError; malformed contents report
  /// InvalidEncoding. Entry-kind and provider errors follow ReadBytesAsync().
  Task<IoResult<std::string>> ReadStringAsync() const;

  /// @brief Enumerates the immediate children of this directory without reading file contents.
  /// @return A task yielding child references in unspecified order, or an IoError such as NotDirectory.
  /// Empty directories yield a successful empty vector. Hidden entries are included, and each child preserves
  /// the parent's grant limits while retaining access independently. Enumeration is not a concurrent snapshot.
  Task<IoResult<std::vector<FileReference>>> ListChildrenAsync() const;

  /// @brief Creates or reuses one immediate child directory under this writable directory.
  /// @param name The exact UTF-8 child name: nonempty, not "." or "..", and containing no NUL, slash, or backslash.
  /// @return A task yielding the new or existing directory reference, or an IoError. A conflicting non-directory
  /// reports AlreadyExists. Missing parents are not created, and the requested name is not silently changed.
  /// @throws std::invalid_argument If name violates the portable single-segment rules, before returning a task.
  /// Additional provider-specific name restrictions are reported through IoResult.
  Task<IoResult<FileReference>> CreateDirectoryAsync(std::string name) const;

  /// @brief Imports one referenced file into application-accessible local storage without presenting a picker.
  /// @param destination The complete local target file path; its parent directory must already exist.
  /// @param overwrite Whether an existing destination file may be replaced; false rejects a conflicting entry.
  /// @return A task yielding true after a successful copy, including any required Web persistence, or false for
  /// an entry-kind, permission, conflict, or I/O failure. A failed copy may leave partial output.
  /// The source may be read-only. Directories are not imported recursively; use CopyDirectoryContentsToAsync().
  Task<bool> ImportToAsync(File destination, bool overwrite = false) const;

  /// @brief Replaces the contents of this writable file from a local file without presenting a picker.
  /// @param source An existing ordinary local file whose contents are to be copied into this reference.
  /// @return A task yielding true on success, or false for a read-only grant, wrong entry kind, or I/O failure.
  /// @warning Replacement is not guaranteed atomic; failure may leave truncated or partial contents.
  /// The reference keeps its original metadata snapshot and does not acquire broader access.
  Task<bool> ReplaceWithAsync(File source) const;

  /// @brief Copies one ordinary local file into this writable directory under an exact child name.
  /// @param source An existing ordinary local file; the source is retained as a path, not opened at the call site.
  /// @param name The exact target name, subject to the same portable name rules as CreateDirectoryAsync().
  /// @param overwrite Whether an existing target file may be replaced; entry-kind conflicts are never replaced.
  /// @return A task yielding the destination file reference after the copy is finalized, or an IoError.
  /// Existing files report AlreadyExists when overwrite is false. Failure can leave partial destination contents.
  /// @throws std::invalid_argument If name is not a valid portable child name, before returning a task.
  Task<IoResult<FileReference>> CopyFileFromAsync(File source, std::string name, bool overwrite = false) const;

  /// @brief Copies one referenced file into this writable directory without staging it through an application file.
  /// @param source An ordinary file reference; read-only source access is sufficient.
  /// @param name The exact target name, subject to the same portable name rules as CreateDirectoryAsync().
  /// @param overwrite Whether an existing target file may be replaced; entry-kind conflicts are never replaced.
  /// @return A task yielding the finalized destination reference or an IoError, including Unsupported when the
  /// providers cannot support this transfer. Conflict and partial-write rules match the local-file overload.
  /// @throws std::invalid_argument If name is not a valid portable child name, before returning a task.
  Task<IoResult<FileReference>> CopyFileFromAsync(FileReference source, std::string name, bool overwrite = false) const;

  /// @brief Recursively copies this directory's contents into an existing local destination directory.
  /// @param destination The existing destination root; no extra directory named after the source is added.
  /// @param overwrite Whether conflicting files may be replaced. Existing directories are merged; conflicting
  /// entry kinds are rejected, and destination-only entries are left untouched.
  /// @return A task yielding counts for a fully completed copy or the first IoError, with relative-path context.
  /// Hidden entries and empty directories are included. Source and destination must be independent trees;
  /// identical or overlapping roots, symbolic links, cycles, and unprovable provider relationships are rejected.
  /// @warning Copying is not a transaction or a point-in-time snapshot. Failure or cancellation can leave output
  /// behind, and overwrite=false is not a universal atomic no-replace guarantee against external writers.
  /// On Web, completion includes local persistence where required, but virtual files still occupy memory.
  /// @code{.cpp}
  /// Task<IoResult<DirectoryCopySummary>> ImportDirectory(FileReference source, File destination) {
  ///   if (!co_await destination.CreateDirectoriesAsync()) {
  ///     co_return IoResult<DirectoryCopySummary>(
  ///         IoError{IoErrorCode::Io, "HuxerUI destination creation failed"});
  ///   }
  ///   co_return co_await source.CopyDirectoryContentsToAsync(destination);
  /// }
  /// @endcode
  Task<IoResult<DirectoryCopySummary>> CopyDirectoryContentsToAsync(File destination, bool overwrite = false) const;

  /// @brief Recursively copies this directory's contents into another existing writable directory reference.
  /// @param destination The independent writable destination root; it is retained for the operation's lifetime.
  /// @param overwrite Whether existing files may be replaced; directory merging and entry-kind conflict rules
  /// are the same as for the local-destination overload.
  /// @return A task yielding the completed copy summary or the first IoError. Unsupported is returned when
  /// provider capabilities cannot establish independent roots or perform the requested transfer.
  /// This has the same contents-only layout, partial-output, cancellation, and concurrency rules as the
  /// local-destination overload. Directory writability does not override a read-only existing child's permissions.
  Task<IoResult<DirectoryCopySummary>> CopyDirectoryContentsToAsync(
      FileReference destination, bool overwrite = false
  ) const;

  /// @brief Stores this file or directory's existing access under an application-defined key.
  /// @param key A nonempty UTF-8 key without NUL characters. Keys are case-sensitive and shared across the
  /// application's windows. A successful save replaces the previous record for this key.
  /// @return A lazy task resolving when the record is stored, or an IoError. Unsupported is returned for a
  /// reference without independently restorable access, such as a temporary copy.
  /// @throws std::invalid_argument If the key is invalid.
  /// @throws std::logic_error If the reference was moved from or the call has no live application context.
  Task<IoResult<void>> RememberAsync(std::string key) const;

  /// @brief Restores access to a previously remembered file or directory without opening a picker or prompting.
  /// @param key The exact key used by RememberAsync() in this application.
  /// @return A lazy task yielding a new reference, or an IoError. Missing records or entries report NotFound.
  /// Revoked read access reports PermissionDenied. If only write access was lost, the reference is read-only.
  /// @throws std::invalid_argument If the key is invalid.
  /// @throws std::logic_error If the call has no live application context.
  static Task<IoResult<FileReference>> RestoreAsync(std::string key);

  /// @brief Removes the application's saved record. An already absent record counts as success.
  /// @param key The exact key used by RememberAsync() in this application.
  /// @return A lazy task yielding success or an IoError, including Unsupported on an unsupported host.
  /// Already opened streams retain their normal close contract, and later I/O remains subject to system access.
  /// @throws std::invalid_argument If the key is invalid.
  /// @throws std::logic_error If the call has no live application context.
  static Task<IoResult<void>> ForgetAsync(std::string key);

private:
  FileReference(detail::FileReferenceMetadata metadata, std::shared_ptr<detail::FileReferenceBackend> backend);

  std::string name_;
  std::optional<std::uint64_t> size_;
  std::optional<std::string> content_type_;
  bool can_write_ = false;
  FileType type_ = FileType::File;
  std::shared_ptr<detail::FileReferenceBackend> backend_;

  friend class detail::FileReferenceBackend;
  friend FileReference detail::MakeFileReference(detail::FileReferenceMetadata metadata,
                                                 std::shared_ptr<detail::FileReferenceBackend> backend);
};

/// @brief Portable picker hints expressed as filename extensions and MIME types.
/// A completely empty filter is unrestricted. Otherwise, supply a nonempty name and at least one extension
/// or content type. Invalid filters throw std::invalid_argument when passed to a picker method, before a task
/// is returned. Platforms may widen hints that cannot be mapped; a filter does not validate the selected bytes.
/// @code{.cpp}
/// FilePickerFilter TextFileFilter() {
///   return FilePickerFilter{
///       .name = "Text files", .extensions = {"txt", "md"}, .content_types = {"text/plain", "text/markdown"}};
/// }
/// @endcode
struct FilePickerFilter {
  /// A UTF-8 display label with no NUL; required when extensions or content_types are specified.
  std::string name;
  /// Filename suffixes without a leading dot, such as "txt" or "tar.gz". Entries must be nonempty valid UTF-8
  /// without NUL, slashes, backslashes, semicolons, or wildcard characters '*' and '?'.
  std::vector<std::string> extensions;
  /// MIME types such as "text/plain", "image/*", or "*/*", without parameters; platform-specific UTIs are not accepted.
  std::vector<std::string> content_types;
};

/// @brief Initial name and type hints for exporting an existing local file with FilePicker::SaveFileAsync().
struct SaveFileOptions {
  /// A suggested UTF-8 basename, or empty to use the source File::Name(). A nonempty value must not be "." or ".."
  /// or contain NUL, slashes, or backslashes. The platform may adapt the suggestion and the user may change it.
  std::string suggested_name;
  /// File-type hints for the save UI, with the same validation and mapping rules as FilePickerFilter.
  FilePickerFilter filter;
};

/// @brief Outcome of saving an existing local file through FilePicker::SaveFileAsync().
struct SaveFileResult {
  /// True once the file was saved, even if the provider granted no further access.
  bool saved = false;
  /// The actual destination when access could be retained. Empty on failure or an export without access.
  /// Keep this reference alive and check CanWrite() before using ReplaceWithAsync() for subsequent saves.
  /// Use RememberAsync() to request access across launches on supported platforms.
  std::optional<FileReference> destination{};
};

/// @brief The per-UiWindow service for system file selection, directory selection, and file export.
/// Obtain a shared instance with UseService<FilePicker>() during composition. Capability queries do not
/// present UI or request permission. Picker tasks are lazy; launch their owning TaskScope operation from a
/// user event. Presentations share a queue within this service, while FileReference I/O does not use that queue.
///
/// User dismissal yields an empty selection or an unsaved result. Task cancellation suppresses continuation delivery
/// and may not immediately dismiss native UI. On Web, picker presentation requires transient user activation:
/// do not await unrelated work before opening the picker, and prepare files for export before the initiating click.
/// @code{.cpp}
/// Task<bool> ImportText(std::shared_ptr<FilePicker> picker, File destination) {
///   FilePickerFilter filter{.name = "Text files", .extensions = {"txt"}, .content_types = {"text/plain"}};
///   auto selected = co_await picker->OpenFileAsync(filter);
///   if (!selected) {
///     co_return false;
///   }
///   co_return co_await selected->ImportToAsync(destination);
/// }
/// @endcode
class FilePicker final {
public:
  /// @brief Releases the service's presentation-controller ownership; pending tasks retain the state they need.
  ~FilePicker();
  FilePicker(const FilePicker&) = delete;
  FilePicker& operator=(const FilePicker&) = delete;
  FilePicker(FilePicker&&) = delete;
  FilePicker& operator=(FilePicker&&) = delete;

  /// @brief Queries whether this host provides file selection.
  /// @return True when file-picker support is available, not a guarantee that selection or subsequent I/O will succeed.
  bool CanOpenFiles() const noexcept;

  /// @brief Queries whether this host provides export of an existing local file.
  /// @return True when save-picker support is available; this neither opens a dialog nor grants write access.
  bool CanSaveFiles() const noexcept;

  /// @brief Queries directory-selection support for the requested access mode without prompting or writing a probe.
  /// @param writable Whether the selected directory must support child creation instead of a read-only grant.
  /// @return True when that selection mode is supported. Writable support does not imply all children are writable.
  bool CanOpenDirectories(bool writable = false) const noexcept;

  /// @brief Asks the user to select one existing file.
  /// @param filter Portable type hints; an empty filter allows unrestricted selection.
  /// @return A task yielding one retained file reference, or std::nullopt on dismissal, denial, failure, or an
  /// unsupported host. An ordinary empty result does not distinguish those reasons.
  /// @throws std::invalid_argument If filter is invalid, before returning the lazy task.
  Task<std::optional<FileReference>> OpenFileAsync(FilePickerFilter filter = {}) const;

  /// @brief Asks the user to select existing files with multiple selection enabled where supported.
  /// @param filter Portable type hints applied to the selection; an empty filter is unrestricted.
  /// @return A task yielding retained file references in unspecified order, or an empty vector on dismissal,
  /// denial, failure, or an unsupported host.
  /// @throws std::invalid_argument If filter is invalid, before returning the lazy task.
  Task<std::vector<FileReference>> OpenFilesAsync(FilePickerFilter filter = {}) const;

  /// @brief Asks the user where to export an existing local file, then copies its contents to that destination.
  /// @param source An existing ordinary local file, prepared before presentation; the source is not moved or deleted.
  /// @param options Suggested output name and type hints. An empty suggested_name uses source.Name().
  /// @return A task reporting whether the copy succeeded and any retained destination. Dismissal, denial,
  /// unsupported operation, invalid source or I/O failure yield saved == false and no destination.
  /// @throws std::invalid_argument If the filter or suggested name is invalid, before returning the lazy task.
  /// @code{.cpp}
  /// Task<SaveFileResult> SaveReport(std::shared_ptr<FilePicker> picker, File prepared_file) {
  ///   SaveFileOptions options{
  ///       .suggested_name = "report.txt", .filter = {.name = "Text files", .extensions = {"txt"}}};
  ///   co_return co_await picker->SaveFileAsync(prepared_file, options);
  /// }
  /// @endcode
  Task<SaveFileResult> SaveFileAsync(File source, SaveFileOptions options = {}) const;

  /// @brief Asks the user to select one existing directory and retains access to that directory tree.
  /// @param writable False requests a read-only grant enforced by reference operations for the directory and its
  /// children; true requires child-creation capability and never silently falls back to read-only access.
  /// @return A task yielding the directory reference, or std::nullopt on dismissal, denial, failure, or unsupported
  /// access mode. The result is a live directory capability, not a list of uploaded files or a local-path string.
  /// On Web, selecting source and destination directories from separate user actions preserves user activation.
  Task<std::optional<FileReference>> OpenDirectoryAsync(bool writable = false) const;

private:
  FilePicker(
      std::shared_ptr<detail::FilePickerTransport> transport,
      std::function<void(std::function<void()>)> dispatch_to_ui_thread
  );

  std::shared_ptr<detail::FilePickerController> controller_;

  friend class UiWindow;
};

/// @brief Application-scoped local storage locations chosen by the platform and application identity.
/// Writable roots are prepared when the application initializes, but external deletion or permission changes can
/// still make later I/O fail. On Web, these are virtual paths; use async mutations for persistent storage.
struct AppDirectories {
  /// The executable or platform-equivalent directory when meaningful and available; it need not be writable.
  std::optional<File> executable_directory;
  /// The root for application-owned durable data; browser persistence remains subject to quota and storage clearing.
  File data_directory;
  /// The root for regenerable cached data; contents may be evicted and must not be the only copy of important data.
  File cache_directory;
  /// The root for temporary working files, with no guarantee that contents survive application restarts.
  File temporary_directory;
};

} // namespace huxerui
