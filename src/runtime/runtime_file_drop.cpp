#include "ui_window_internal.h"
#include "internal_access.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

#include <huxerui/file_drop.h>

#include "gesture_internal.h"
#include "io/file_internal.h"

namespace huxerui::detail {

namespace {

// A discarded Post or canceled application Task must still unblock the system receiver.
struct PendingExport {
  FilePromiseWriter::Completion complete;

  ~PendingExport() {
    if (complete) complete(std::nullopt);
  }
};

File CreateExportDirectory(const File& root) {
  std::random_device random;
  auto directory = root.Child("huxerui-drag-" + std::to_string(random()) + "-" + std::to_string(random()));
  // Never reuse a pre-existing directory, even if another process won a race in the temporary root.
  const auto path = directory.Path();
  if (!std::filesystem::create_directory(std::u8string(path.begin(), path.end()))) {
    throw std::runtime_error("HuxerUI could not reserve the file drag directory");
  }
  return directory;
}

} // namespace

std::optional<std::vector<File>> DragFiles::LocalPaths() const {
  if (const auto* paths = std::get_if<std::vector<File>>(&entries)) return *paths;
  const auto* references = std::get_if<std::vector<FileReference>>(&entries);
  if (!references) return std::nullopt;
  std::vector<File> paths;
  for (const auto& reference : *references) {
    auto path = reference.AsFile();
    if (!path || reference.Type() == FileType::Other) return std::nullopt;
    paths.push_back(std::move(*path));
  }
  return paths;
}

FilePromiseWriter::FilePromiseWriter(FilePromise promise)
    : tasks_(UseApplicationTaskScope()), promise_(std::move(promise)) {}

FilePromiseWriter::~FilePromiseWriter() {
  if (temporary_directory_) temporary_directory_->DeleteRecursively();
}

void FilePromiseWriter::Request(Completion completion, std::optional<File> destination) {
  auto pending = std::make_shared<PendingExport>();
  pending->complete = std::move(completion);
  auto start = [self = shared_from_this(), pending, destination = std::move(destination)]() mutable {
    // Only SDK-owned staging files can be reused. AppKit can supply a different URL for each request.
    if (!destination) {
      if (self->finished_) {
        std::exchange(pending->complete, {})(self->result_);
        return;
      }
      self->waiting_.push_back(std::exchange(pending->complete, {}));
      if (self->waiting_.size() > 1) return;
      pending->complete = [self](std::optional<File> file) {
        self->finished_ = true;
        self->result_ = std::move(file);
        for (auto& notify : std::exchange(self->waiting_, {})) notify(self->result_);
      };
    }
    self->tasks_.Launch([self, pending, destination = std::move(destination)]() mutable -> Task<void> {
      try {
        if (!destination) {
          const auto& directories = CurrentApplicationRuntime()->application_service->Directories();
          self->temporary_directory_ = CreateExportDirectory(directories.temporary_directory);
          destination = self->temporary_directory_->Child(self->promise_.name);
        }
        const auto written = co_await self->promise_.write(*destination);
        if (written.Succeeded() && destination->IsFile()) {
          std::exchange(pending->complete, {})(std::move(destination));
        }
      } catch (...) {
        // Completion on destruction also covers provider failure and cancellation.
      }
    });
  };
  try {
    tasks_.Post(std::move(start));
  } catch (...) {
    // PendingExport owns the failure reply, including when the dispatcher cannot enqueue the request.
  }
}

struct FileDropTargetCapability {
  FileDropOptions options;
  std::function<bool(const FileDropOffer&)> predicate;
};

class FileDropTargetExtension final : public NodeExtension {
public:
  FileDropTargetExtension(huxerui::ViewNode& node, const FileDropTarget& target) {
    Update(node, target);
  }

  void Update(huxerui::ViewNode&, const FileDropTarget& target) {
    capability_ = {target.options_, target.predicate_};
  }

  bool HitTest(huxerui::ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

private:
  const FileDropTargetCapability* GetFileDropTargetCapability() const noexcept override {
    return &capability_;
  }

  FileDropTargetCapability capability_;
};

namespace {

bool EqualAscii(std::string_view left, std::string_view right) {
  return std::ranges::equal(left, right, [](unsigned char a, unsigned char b) {
    const auto lower = [](unsigned char value) { return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value; };
    return lower(a) == lower(b);
  });
}

bool MatchesContentType(const std::vector<std::string>& filters, std::string_view content_type) {
  return std::ranges::any_of(filters, [content_type](const std::string& filter) {
    if (filter == "*/*" || EqualAscii(filter, content_type)) {
      return true;
    }
    const auto slash = content_type.find('/');
    return filter.ends_with("/*") && slash != std::string_view::npos &&
           EqualAscii(std::string_view(filter).substr(0, filter.size() - 2), content_type.substr(0, slash));
  });
}

bool MatchesFile(const FileDropOptions& options, const FileReference& file) {
  if (options.extensions.empty() && options.content_types.empty()) {
    return true;
  }
  if (std::ranges::any_of(options.extensions, [&file](const std::string& extension) {
        const std::string name = file.Name();
        return name.size() > extension.size() && name[name.size() - extension.size() - 1] == '.' &&
               EqualAscii(name.substr(name.size() - extension.size()), extension);
      })) {
    return true;
  }
  return std::ranges::find(options.content_types, "*/*") != options.content_types.end() ||
         (file.ContentType() && MatchesContentType(options.content_types, *file.ContentType()));
}

bool AcceptsFileDropOffer(const FileDropOptions& options, const FileDropOffer& offer) {
  // An aggregate MIME list cannot prove every item matches, or identify a filename suffix fallback.
  return !offer.item_count || (*offer.item_count > 0 && (options.allows_multiple || *offer.item_count == 1));
}

std::optional<IoError> ValidateDroppedFiles(const FileDropOptions& options, const std::vector<FileReference>& files) {
  if (files.empty() || (!options.allows_multiple && files.size() != 1)) {
    return IoError{IoErrorCode::Unsupported, "HuxerUI file drop contains a disallowed number of entries"};
  }
  for (const FileReference& file : files) {
    if (file.Type() == FileType::Directory) {
      if (options.entry_type == FileType::File) {
        return IoError{IoErrorCode::IsDirectory, "HuxerUI file drop does not accept directories"};
      }
      continue;
    }
    if (file.Type() == FileType::File && options.entry_type == FileType::Directory) {
      return IoError{IoErrorCode::NotDirectory, "HuxerUI file drop requires directories"};
    }
    if (file.Type() != FileType::File || !MatchesFile(options, file)) {
      return IoError{IoErrorCode::Unsupported, "HuxerUI file drop does not match the receiving target's filter"};
    }
  }
  return std::nullopt;
}

struct FileDropTargetMatch {
  NodeExtensionHandle extension;
  FileDropEvent event;
};

struct FileDropHover {
  std::uint64_t session = 0;
  FileDropOffer offer;
  Point position;
  std::optional<FileDropTargetMatch> target{};
};

struct PendingFileDrop {
  FileDropTargetMatch target;
  FileDropOptions options;
  std::atomic<bool> completed = false;
  std::atomic<bool> canceled = false;
  std::function<void()> cancellation;

  void Cancel() noexcept {
    canceled = true;
    auto callback = std::move(cancellation);
    if (callback) {
      try {
        callback();
      } catch (...) {
      }
    }
  }
};

} // namespace

struct FileDropReceiver::State {
  FileDropReceiver* receiver = nullptr;
  std::uint64_t last_session = 0;
  std::uint64_t next_operation = 1;
  std::optional<FileDropHover> hover;
  std::unordered_map<std::uint64_t, std::shared_ptr<PendingFileDrop>> pending;
};

} // namespace huxerui::detail

namespace huxerui {
using namespace detail;

const detail::FileDropTargetCapability* NodeExtension::GetFileDropTargetCapability() const noexcept {
  return nullptr;
}

FileDropTarget::FileDropTarget(FileDropOptions options, std::function<bool(const FileDropOffer&)> predicate)
    : options_(std::move(options)), predicate_(std::move(predicate)) {
  if (options_.entry_type && options_.entry_type != FileType::File && options_.entry_type != FileType::Directory) {
    throw std::invalid_argument("HuxerUI file drop entry type must be File or Directory");
  }
  if (options_.entry_type == FileType::Directory && (!options_.extensions.empty() || !options_.content_types.empty())) {
    throw std::invalid_argument("HuxerUI directory drop cannot filter filename extensions or MIME types");
  }
  detail::ValidateFileTypeFilter(options_.extensions, options_.content_types);
  if (!predicate_) {
    throw std::invalid_argument("HuxerUI file drop predicate must not be empty");
  }
}

FileDropTarget FileDropTarget::Accepts(FileDropOptions options) {
  return FileDropTarget(std::move(options), [](const FileDropOffer&) { return true; });
}

const detail::ModifierDescriptor& FileDropTarget::Descriptor() {
  return detail::ModifierDescriptorFor<FileDropTarget, detail::FileDropTargetExtension>();
}

detail::FileDropReceiver::~FileDropReceiver() {
  DisconnectFileDrop();
}

bool detail::FileDropReceiver::HandleFileDragEntered(std::uint64_t session, FileDropOffer offer, Point position) {
  if (!state_) {
    state_ = std::make_shared<State>();
    state_->receiver = this;
  }
  auto& drop = *state_;
  if (session == 0 || session <= drop.last_session) {
    return false;
  }
  if (drop.hover) {
    HandleFileDragExited(drop.hover->session);
  }
  drop.last_session = session;
  drop.hover = FileDropHover{session, std::move(offer), position};
  try {
    RefreshFileDropTarget(false);
  } catch (...) {
    const auto error = std::current_exception();
    try {
      HandleFileDragExited(session);
    } catch (...) {
    }
    std::rethrow_exception(error);
  }
  if (drop.hover && drop.hover->session == session && drop.hover->target) {
    runtime_state_.owner_.RequestFrame();
    return true;
  }
  return false;
}

bool detail::FileDropReceiver::HandleFileDragMoved(std::uint64_t session, FileDropOffer offer, Point position) {
  const auto drop = state_;
  if (!drop || !drop->hover || drop->hover->session != session) {
    return false;
  }
  drop->hover->offer = std::move(offer);
  drop->hover->position = position;
  try {
    RefreshFileDropTarget(true);
  } catch (...) {
    const auto error = std::current_exception();
    try {
      HandleFileDragExited(session);
    } catch (...) {
    }
    std::rethrow_exception(error);
  }
  if (drop->hover && drop->hover->session == session && drop->hover->target) {
    runtime_state_.owner_.RequestFrame();
    return true;
  }
  return false;
}

void detail::FileDropReceiver::HandleFileDragExited(std::uint64_t session) {
  const auto drop = state_;
  if (!drop || !drop->hover || drop->hover->session != session) {
    return;
  }
  const auto previous = std::move(*drop->hover);
  drop->hover.reset();
  if (previous.target && runtime_state_.mounted_root_ &&
      FindExtension(*runtime_state_.mounted_root_, previous.target->extension)) {
    if (auto* node = FindNode(*runtime_state_.mounted_root_, previous.target->extension.node_identity)) {
      const auto bindings = node->event_bindings;
      EmitEvent<FileDropEvents::Exited>(bindings, previous.offer, previous.target->event);
    }
  }
}

void detail::FileDropReceiver::RefreshFileDropTarget(bool emit_moved) {
  const auto drop = state_;
  if (!drop || !drop->hover) {
    return;
  }
  const auto session = drop->hover->session;
  const auto offer = drop->hover->offer;
  const auto position = drop->hover->position;
  const auto previous = drop->hover->target;
  std::optional<FileDropTargetMatch> next;
  std::vector<detail::MountedNode*> route;
  if (std::isfinite(position.x) && std::isfinite(position.y) && runtime_state_.mounted_root_ &&
      !runtime_state_.owner_.HitTestPlatformView(position) &&
      BuildPointerRoute(*runtime_state_.mounted_root_, position, route)) {
    for (auto node = route.rbegin(); node != route.rend() && !next; ++node) {
      if (!(*node)->interaction.enabled) {
        continue;
      }
      const auto local = (*node)->WindowToLocal(position);
      if (!local) {
        continue;
      }
      for (std::size_t index = (*node)->extensions.size(); index > 0; --index) {
        const auto& entry = (*node)->extensions[index - 1];
        const auto* capability = entry.extension ? InternalAccess::GetFileDropTargetCapability(*entry.extension) : nullptr;
        if (capability && AcceptsFileDropOffer(capability->options, offer) && capability->predicate(offer)) {
          next = FileDropTargetMatch{{(*node)->identity, index - 1, entry.descriptor}, {*local, position}};
          break;
        }
      }
    }
  }
  if (!drop->hover || drop->hover->session != session) {
    return;
  }
  const bool same = previous && next && previous->extension == next->extension;
  drop->hover->target = same ? next : std::nullopt;
  if (previous && !same && runtime_state_.mounted_root_ &&
      FindExtension(*runtime_state_.mounted_root_, previous->extension)) {
    if (auto* node = FindNode(*runtime_state_.mounted_root_, previous->extension.node_identity)) {
      auto event = previous->event;
      event.window_position = position;
      event.position = node->WindowToLocal(position).value_or(event.position);
      const auto bindings = node->event_bindings;
      EmitEvent<FileDropEvents::Exited>(bindings, offer, event);
    }
  }
  if (!next || !drop->hover || drop->hover->session != session || !runtime_state_.mounted_root_ ||
      !FindExtension(*runtime_state_.mounted_root_, next->extension)) {
    return;
  }
  auto* node = FindNode(*runtime_state_.mounted_root_, next->extension.node_identity);
  if (!node) {
    return;
  }
  drop->hover->target = next;
  const auto bindings = node->event_bindings;
  if (!same) {
    EmitEvent<FileDropEvents::Entered>(bindings, offer, next->event);
  } else if (emit_moved || previous->event != next->event) {
    EmitEvent<FileDropEvents::Moved>(bindings, offer, next->event);
  }
}

bool detail::FileDropReceiver::HandleFileDrop(
    std::uint64_t session, FileDropOffer offer, Point position, FileDropPreparation prepare
) {
  const auto drop = state_;
  if (!drop || !drop->hover || drop->hover->session != session) {
    return false;
  }
  if (!prepare || !HandleFileDragMoved(session, std::move(offer), position)) {
    HandleFileDragExited(session);
    return false;
  }
  const auto target = *drop->hover->target;
  const auto* extension = FindExtension(*runtime_state_.mounted_root_, target.extension);
  const auto* capability = extension ? InternalAccess::GetFileDropTargetCapability(*extension) : nullptr;
  if (!capability) {
    HandleFileDragExited(session);
    return false;
  }
  auto pending = std::make_shared<PendingFileDrop>();
  pending->target = target;
  pending->options = capability->options;
  const auto operation = drop->next_operation++;
  drop->pending.emplace(operation, pending);
  try {
    HandleFileDragExited(session);
  } catch (...) {
    drop->pending.erase(operation);
    pending->Cancel();
    throw;
  }
  if (!runtime_state_.mounted_root_ || !FindExtension(*runtime_state_.mounted_root_, target.extension) ||
      pending->canceled) {
    drop->pending.erase(operation);
    pending->Cancel();
    return false;
  }
  const std::weak_ptr<State> weak_drop = drop;
  const std::weak_ptr<PendingFileDrop> weak_pending = pending;
  const auto dispatcher = runtime_state_.application_->Dispatcher();
  if (!dispatcher) {
    drop->pending.erase(operation);
    pending->Cancel();
    return false;
  }
  const FileDropCompletion completion = [weak_drop, weak_pending, dispatcher, operation](auto result) {
    const auto active = weak_pending.lock();
    if (!active || active->canceled || active->completed.exchange(true)) {
      return;
    }
    dispatcher([weak_drop, weak_pending, operation, result = std::move(result)]() mutable {
      const auto active = weak_pending.lock();
      const auto owner = weak_drop.lock();
      if (!active || active->canceled || !owner || !owner->receiver) {
        return;
      }
      owner->receiver->FinishFileDrop(operation, std::move(result));
    });
  };
  try {
    pending->cancellation = prepare(completion);
    if (pending->canceled) {
      pending->Cancel();
    }
  } catch (...) {
    completion(IoResult<std::vector<FileReference>>(
        IoError{IoErrorCode::Io, "HuxerUI could not prepare the dropped files"}));
  }
  return true;
}

void detail::FileDropReceiver::FinishFileDrop(std::uint64_t operation, IoResult<std::vector<FileReference>> result) {
  const auto drop = state_;
  if (!drop) {
    return;
  }
  const auto found = drop->pending.find(operation);
  if (found == drop->pending.end()) {
    return;
  }
  const auto pending = found->second;
  drop->pending.erase(found);
  pending->cancellation = {};
  if (pending->canceled || !runtime_state_.mounted_root_ ||
      !FindExtension(*runtime_state_.mounted_root_, pending->target.extension)) {
    return;
  }
  auto* node = FindNode(*runtime_state_.mounted_root_, pending->target.extension.node_identity);
  if (!node) {
    return;
  }
  const auto bindings = node->event_bindings;
  if (result.Succeeded()) {
    if (auto error = ValidateDroppedFiles(pending->options, result.Value())) {
      result = IoResult<std::vector<FileReference>>(std::move(*error));
    }
  }
  if (result.Succeeded()) {
    EmitEvent<FileDropEvents::Dropped>(bindings, result.Value(), pending->target.event);
  } else {
    EmitEvent<FileDropEvents::Failed>(bindings, result.Error(), pending->target.event);
  }
}

void detail::FileDropReceiver::AdvanceFileDrop(const FrameInfo& frame) {
  const auto drop = state_;
  if (!drop) {
    return;
  }
  std::vector<std::shared_ptr<PendingFileDrop>> canceled;
  for (auto it = drop->pending.begin(); it != drop->pending.end();) {
    if (!runtime_state_.mounted_root_ || !FindExtension(*runtime_state_.mounted_root_, it->second->target.extension)) {
      canceled.push_back(it->second);
      it = drop->pending.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto& pending : canceled) {
    pending->Cancel();
  }
  try {
    RefreshFileDropTarget(false);
    if (drop->hover && drop->hover->target) {
      AutoScrollDropTarget(runtime_state_.owner_, runtime_state_.mounted_root_,
                           drop->hover->target->extension.node_identity, drop->hover->position, frame);
      RefreshFileDropTarget(false);
    }
  } catch (...) {
    const auto error = std::current_exception();
    if (drop->hover) {
      try {
        HandleFileDragExited(drop->hover->session);
      } catch (...) {
      }
    }
    std::rethrow_exception(error);
  }
}

void detail::FileDropReceiver::DisconnectFileDrop() noexcept {
  auto drop = std::move(state_);
  if (!drop) {
    return;
  }
  drop->receiver = nullptr;
  drop->hover.reset();
  auto pending = std::move(drop->pending);
  for (const auto& [operation, item] : pending) {
    item->Cancel();
  }
}

} // namespace huxerui
