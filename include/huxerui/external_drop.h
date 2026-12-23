#pragma once

#include <concepts>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <huxerui/event.h>
#include <huxerui/file.h>
#include <huxerui/geometry.h>
#include <huxerui/modifier.h>
#include <huxerui/task.h>
#include <huxerui/transfer.h>

namespace huxerui {

/// Conditions for receiving files and directories from the host drag system.
/// Every top-level entry must match. Extensions and MIME types are alternatives for ordinary files only.
/// Empty filters accept any ordinary file. Directories are never traversed during filtering.
struct FileDropOptions {
  /// Filename suffixes without a leading dot, such as "png" or "tar.gz"; matching ignores ASCII case.
  /// Entries must be valid UTF-8 without NUL, path separators, semicolons, or wildcard characters.
  std::vector<std::string> extensions;
  /// MIME types without parameters, such as "image/png", "image/*", or "*/*"; matching ignores ASCII case.
  std::vector<std::string> content_types;
  /// Whether one drop may contain multiple top-level entries. Each directory counts as one entry.
  bool allows_multiple = true;
  /// Accepts ordinary files by default. Use FileType::Directory for directories alone or std::nullopt
  /// for both, including mixed batches. Directory-only targets cannot specify extension or MIME filters.
  std::optional<FileType> entry_type = FileType::File;

  bool operator==(const FileDropOptions&) const = default;
};

/// Requests all readable selected formats per item. Every item must supply at least one.
struct ContentDropOptions {
  /// Without explicit formats, accept text and HTML. Links, images and custom bytes are opt-in.
  TransferFormats formats{.text = true, .html = true};
  /// Reject batches with more than one logical item when false.
  bool allows_multiple = true;

  bool operator==(const ContentDropOptions&) const = default;
};

/// Best-effort metadata advertised before entries and their access grants become available.
/// Unknown metadata is not proof that an item matches the final filter. Do not perform I/O from a target predicate.
struct ExternalDropOffer {
  /// Number of top-level entries when known. An empty optional means unknown.
  std::optional<std::size_t> item_count;
  /// Known advertised MIME types. This list may be incomplete; an empty list means no known types.
  std::vector<std::string> content_types;

  bool operator==(const ExternalDropOffer&) const = default;
};

/// Position of external drag hover or physical drop in logical coordinates.
/// Dropped and Failed retain the coordinates captured at physical drop, even if layout changes before delivery.
struct ExternalDropEvent {
  /// Position in the receiving modifier owner's local coordinate space.
  Point position;
  /// Position relative to the host view or window, in DIPs.
  Point window_position;

  bool operator==(const ExternalDropEvent&) const = default;
};

/// Typed hover notifications and asynchronous file reception results, delivered on the UiWindow UI thread.
/// References passed to handlers are borrowed for that invocation; copy FileReference values to retain access.
struct FileDropEvents {
  /// The node became the selected receiver of an eligible offer.
  struct Entered : Event<void(const ExternalDropOffer&, const ExternalDropEvent&)> {};
  /// The selected receiver's position or advertised metadata changed.
  struct Moved : Event<void(const ExternalDropOffer&, const ExternalDropEvent&)> {};
  /// Hover ended, including physical drop. Use this event to clear hover feedback, not to infer cancellation.
  struct Exited : Event<void(const ExternalDropOffer&, const ExternalDropEvent&)> {};
  /// A complete nonempty batch of read-only references passed final validation. Check FileReference::Type()
  /// for mixed batches and use ListChildrenAsync() to enumerate a directory. Later I/O can still fail.
  /// Delivery is deferred until after Exited. No callback is made after the receiving modifier is unmounted.
  struct Dropped : Event<void(const std::vector<FileReference>&, const ExternalDropEvent&)> {};
  /// An accepted drop could not produce an eligible complete batch. No partial Dropped event follows this failure.
  struct Failed : Event<void(const IoError&, const ExternalDropEvent&)> {};
};

/// Content events run on the UI thread. Copy an item to retain it beyond the callback.
struct ContentDropEvents {
  /// This target provisionally accepts the advertised content.
  struct Entered : Event<void(const ExternalDropOffer&, const ExternalDropEvent&)> {};
  /// The selected target's position or metadata changed.
  struct Moved : Event<void(const ExternalDropOffer&, const ExternalDropEvent&)> {};
  /// Clear hover feedback, including when a drop is being prepared.
  struct Exited : Event<void(const ExternalDropOffer&, const ExternalDropEvent&)> {};
  /// The complete nonempty selection in source order, deferred until after Exited.
  struct Dropped : Event<void(const std::vector<TransferItem>&, const ExternalDropEvent&)> {};
  /// The selected source could not deliver a complete batch. No other target is tried.
  struct Failed : Event<void(const IoError&, const ExternalDropEvent&)> {};
};

namespace detail {
class ExternalDropTargetExtension;
using DropResult = std::variant<IoResult<std::vector<FileReference>>, IoResult<std::vector<TransferItem>>>;

struct DropFormats {
  bool files = true;
  // Evaluate only retained metadata. Each logical item must have a matching representation.
  std::function<bool(const TransferFormats&)> content;
  // A single ambiguous representation may require one read to distinguish file entries from links.
  std::function<Task<DropResult>(bool allow_files)> resolve{};
};
using ContentDropPreparation = std::function<Task<IoResult<std::vector<TransferItem>>>(TransferFormats)>;
using FileDropCompletion = std::function<void(IoResult<std::vector<FileReference>>)>;
// Captures host access before the native callback ends. Preparation may complete on any thread;
// UiWindow defers delivery and owns best-effort cancellation until completion or unmount.
using FileDropPreparation = std::function<std::function<void()>(FileDropCompletion)>;
}

/// Receives external files and directories on a mounted node independently of in-process drag and drop.
/// Copy is the only transfer effect. The modifier neither imports directory contents nor grants write access.
/// Directory access depends on the source and host providing a retainable, enumerable reference.
/// Provide an equivalent FilePicker action for keyboard, touch, accessibility, and unsupported hosts.
/// @code{.cpp}
/// return Text("Drop images here")
///     .With(FileDropTarget::Accepts({.content_types = {"image/*"}}))
///     .On<FileDropEvents::Dropped>([](const std::vector<FileReference>& files, const ExternalDropEvent&) {
///       OpenImages(files);
///     });
/// @endcode
class FileDropTarget {
public:
  /// Creates a receiver with declarative whole-batch filtering.
  /// @param options Accepted entry type, filename suffixes, MIME types, and batch size policy.
  /// @throws std::invalid_argument For an invalid entry type (including FileType::Other), a malformed
  /// filter, or file filters on a directory-only target.
  static FileDropTarget Accepts(FileDropOptions options = {});

  /// Creates a receiver with an additional fast, side-effect-free hover predicate.
  /// @param options The same whole-batch conditions as Accepts(FileDropOptions).
  /// @param predicate Tests advertised metadata, which may be incomplete; it must not read files or request permission.
  /// @throws std::invalid_argument If the options are invalid or the predicate is empty.
  template <class Predicate>
    requires std::copy_constructible<Predicate> && std::predicate<Predicate&, const ExternalDropOffer&>
  static FileDropTarget Accepts(FileDropOptions options, Predicate predicate) {
    return FileDropTarget(std::move(options), std::move(predicate));
  }

  /// Returns the retained-modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

private:
  FileDropTarget(FileDropOptions options, std::function<bool(const ExternalDropOffer&)> predicate);

  FileDropOptions options_;
  std::function<bool(const ExternalDropOffer&)> predicate_;

  friend class detail::ExternalDropTargetExtension;
};

/// Receives content from other applications. FileDropTarget and ContentDropTarget share one hit route.
/// The deepest eligible target wins, with later modifiers taking precedence on the same node.
/// Hover is provisional. An ambiguous URI list can resolve to files or links after the pointer is released.
/// @code{.cpp}
/// return Text("Drop a picture")
///     .With(ContentDropTarget::Accepts({.formats = {.image = true}, .allows_multiple = false}))
///     .On<ContentDropEvents::Dropped>([](const auto& items, const ExternalDropEvent& event) {
///       InsertImage(*items.front().image, event.position);
///     });
/// @endcode
class ContentDropTarget {
public:
  /// Accepts text and HTML by default. Explicit formats select only the requested representations.
  /// @throws std::invalid_argument For an empty selection or malformed, reserved or duplicate MIME types.
  static ContentDropTarget Accepts(ContentDropOptions options = {});

  /// Also tests provisional metadata. The predicate must be fast, side-effect-free and perform no I/O.
  /// @throws std::invalid_argument If options are invalid or the predicate is empty.
  template <class Predicate>
    requires std::copy_constructible<Predicate> && std::predicate<Predicate&, const ExternalDropOffer&>
  static ContentDropTarget Accepts(ContentDropOptions options, Predicate predicate) {
    return ContentDropTarget(std::move(options), std::move(predicate));
  }

  /// Returns the retained-modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

private:
  ContentDropTarget(ContentDropOptions options, std::function<bool(const ExternalDropOffer&)> predicate);

  ContentDropOptions options_;
  std::function<bool(const ExternalDropOffer&)> predicate_;

  friend class detail::ExternalDropTargetExtension;
};

} // namespace huxerui
