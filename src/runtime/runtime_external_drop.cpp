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
#include <variant>

#include <huxerui/external_drop.h>

#include "application/application_internal.h"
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

std::optional<std::vector<File>> DragOffer::LocalPaths() const {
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

using DropOptions = std::variant<FileDropOptions, ContentDropOptions>;

struct ExternalDropTargetCapability {
  DropOptions options;
  std::function<bool(const ExternalDropOffer&)> predicate;
};

class ExternalDropTargetExtension final : public NodeExtension {
public:
  template <class Target>
  ExternalDropTargetExtension(huxerui::ViewNode& node, const Target& target) {
    Update(node, target);
  }

  template <class Target>
  void Update(huxerui::ViewNode&, const Target& target) {
    capability_ = {target.options_, target.predicate_};
  }

  bool HitTest(huxerui::ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

private:
  const ExternalDropTargetCapability* GetExternalDropTargetCapability() const noexcept override {
    return &capability_;
  }

  ExternalDropTargetCapability capability_;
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

bool AcceptsExternalDropOffer(const DropOptions& options, const ExternalDropOffer& offer, const DropFormats& formats) {
  // An aggregate MIME list cannot prove every item matches, or identify a filename suffix fallback.
  if (offer.item_count && *offer.item_count == 0) return false;
  const bool multiple = offer.item_count && *offer.item_count > 1;
  if (const auto* files = std::get_if<FileDropOptions>(&options)) {
    return formats.files && (!multiple || files->allows_multiple);
  }
  const auto& content = std::get<ContentDropOptions>(options);
  return (!multiple || content.allows_multiple) && formats.content && formats.content(content.formats);
}

std::optional<IoError> ValidateDroppedContent(const ContentDropOptions& options, std::vector<TransferItem>& items) {
  const auto& formats = options.formats;
  if (items.empty() || (!options.allows_multiple && items.size() != 1)) {
    return IoError{IoErrorCode::Unsupported, "HuxerUI content drop contains a disallowed number of items"};
  }
  for (auto& item : items) {
    if (!formats.text) item.text.reset();
    if (!formats.html) item.html.reset();
    if (!formats.image) item.image.reset();
    if (!formats.uri) item.uri.reset();
    std::erase_if(item.custom_formats, [&](const auto& entry) {
      return std::ranges::find(formats.custom_mime_types, entry.first) == formats.custom_mime_types.end();
    });
    if (!item.text && !item.html && !item.image && !item.uri && item.custom_formats.empty()) {
      return IoError{IoErrorCode::Unsupported, "HuxerUI dropped item has no requested representation"};
    }
  }
  return std::nullopt;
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

Task<DropResult> ReadContent(Task<IoResult<std::vector<TransferItem>>> read) {
  co_return co_await std::move(read);
}

struct ExternalDropTargetMatch {
  NodeExtensionHandle extension;
  ExternalDropEvent event;
  bool content;
};

struct ExternalDropHover {
  std::uint64_t session = 0;
  ExternalDropOffer offer;
  Point position;
  DropFormats formats;
  std::optional<ExternalDropTargetMatch> target{};
  std::optional<ExternalDropTargetMatch> alternate{};
};

struct DropSelection {
  ExternalDropTargetMatch target;
  DropOptions options;
};

struct PendingExternalDrop : DropSelection {
  std::optional<DropSelection> alternate;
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

struct ExternalDropReceiver::State {
  ExternalDropReceiver* receiver = nullptr;
  std::uint64_t last_session = 0;
  std::uint64_t next_operation = 1;
  std::optional<ExternalDropHover> hover;
  std::unordered_map<std::uint64_t, std::shared_ptr<PendingExternalDrop>> pending;
};

} // namespace huxerui::detail

namespace huxerui {
using namespace detail;

const detail::ExternalDropTargetCapability* NodeExtension::GetExternalDropTargetCapability() const noexcept {
  return nullptr;
}

FileDropTarget::FileDropTarget(FileDropOptions options, std::function<bool(const ExternalDropOffer&)> predicate)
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
  return FileDropTarget(std::move(options), [](const ExternalDropOffer&) { return true; });
}

const detail::ModifierDescriptor& FileDropTarget::Descriptor() {
  return detail::ModifierDescriptorFor<FileDropTarget, detail::ExternalDropTargetExtension>();
}

ContentDropTarget::ContentDropTarget(ContentDropOptions options,
                                     std::function<bool(const ExternalDropOffer&)> predicate)
    : options_(std::move(options)), predicate_(std::move(predicate)) {
  NormalizeTransferFormats(options_.formats);
  if (!predicate_) throw std::invalid_argument("HuxerUI content drop predicate must not be empty");
}

ContentDropTarget ContentDropTarget::Accepts(ContentDropOptions options) {
  return ContentDropTarget(std::move(options), [](const ExternalDropOffer&) { return true; });
}

const detail::ModifierDescriptor& ContentDropTarget::Descriptor() {
  return detail::ModifierDescriptorFor<ContentDropTarget, detail::ExternalDropTargetExtension>();
}

detail::ExternalDropReceiver::~ExternalDropReceiver() {
  DisconnectExternalDrop();
}

bool detail::ExternalDropReceiver::HandleExternalDragEntered(std::uint64_t session, ExternalDropOffer offer,
                                                             Point position, detail::DropFormats formats) {
  if (!state_) {
    state_ = std::make_shared<State>();
    state_->receiver = this;
  }
  auto& drop = *state_;
  if (session == 0 || session <= drop.last_session) {
    return false;
  }
  if (drop.hover) {
    HandleExternalDragExited(drop.hover->session);
  }
  drop.last_session = session;
  drop.hover = ExternalDropHover{session, std::move(offer), position, std::move(formats)};
  try {
    RefreshExternalDropTarget(false);
  } catch (...) {
    const auto error = std::current_exception();
    try {
      HandleExternalDragExited(session);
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

bool detail::ExternalDropReceiver::HandleExternalDragMoved(std::uint64_t session, ExternalDropOffer offer,
                                                           Point position, detail::DropFormats formats) {
  const auto drop = state_;
  if (!drop || !drop->hover || drop->hover->session != session) {
    return false;
  }
  drop->hover->offer = std::move(offer);
  drop->hover->position = position;
  drop->hover->formats = std::move(formats);
  try {
    RefreshExternalDropTarget(true);
  } catch (...) {
    const auto error = std::current_exception();
    try {
      HandleExternalDragExited(session);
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

void detail::ExternalDropReceiver::HandleExternalDragExited(std::uint64_t session) {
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
      if (previous.target->content)
        EmitEvent<ContentDropEvents::Exited>(bindings, previous.offer, previous.target->event);
      else EmitEvent<FileDropEvents::Exited>(bindings, previous.offer, previous.target->event);
    }
  }
}

void detail::ExternalDropReceiver::RefreshExternalDropTarget(bool emit_moved) {
  const auto drop = state_;
  if (!drop || !drop->hover) {
    return;
  }
  const auto session = drop->hover->session;
  const auto offer = drop->hover->offer;
  const auto formats = drop->hover->formats;
  const auto position = drop->hover->position;
  const auto previous = drop->hover->target;
  std::optional<ExternalDropTargetMatch> next;
  std::optional<ExternalDropTargetMatch> alternate;
  // Only an ambiguous URI list needs a candidate of each kind. Freeze both before ending hover so a
  // delayed read cannot switch to a target that appeared after release.
  const auto selected = [&] { return next && (!formats.resolve || alternate); };
  std::vector<detail::MountedNode*> route;
  if (std::isfinite(position.x) && std::isfinite(position.y) && runtime_state_.mounted_root_ &&
      !runtime_state_.owner_.HitTestPlatformView(position) &&
      BuildPointerRoute(*runtime_state_.mounted_root_, position, route)) {
    for (auto node = route.rbegin(); node != route.rend() && !selected(); ++node) {
      if (!(*node)->interaction.enabled) {
        continue;
      }
      const auto local = (*node)->WindowToLocal(position);
      if (!local) {
        continue;
      }
      for (std::size_t index = (*node)->extensions.size(); index > 0; --index) {
        const auto& entry = (*node)->extensions[index - 1];
        const auto* capability =
            entry.extension ? InternalAccess::GetExternalDropTargetCapability(*entry.extension) : nullptr;
        if (!capability) continue;
        const bool content = std::holds_alternative<ContentDropOptions>(capability->options);
        if (next && next->content == content) continue;
        if (AcceptsExternalDropOffer(capability->options, offer, formats) && capability->predicate(offer)) {
          (next ? alternate : next) =
              ExternalDropTargetMatch{{(*node)->identity, index - 1, entry.descriptor}, {*local, position}, content};
          if (selected()) break;
        }
      }
    }
  }
  if (!drop->hover || drop->hover->session != session) {
    return;
  }
  const bool same = previous && next && previous->extension == next->extension;
  drop->hover->alternate = alternate;
  drop->hover->target = same ? next : std::nullopt;
  if (previous && !same && runtime_state_.mounted_root_ &&
      FindExtension(*runtime_state_.mounted_root_, previous->extension)) {
    if (auto* node = FindNode(*runtime_state_.mounted_root_, previous->extension.node_identity)) {
      auto event = previous->event;
      event.window_position = position;
      event.position = node->WindowToLocal(position).value_or(event.position);
      const auto bindings = node->event_bindings;
      if (previous->content) EmitEvent<ContentDropEvents::Exited>(bindings, offer, event);
      else EmitEvent<FileDropEvents::Exited>(bindings, offer, event);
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
    if (next->content) EmitEvent<ContentDropEvents::Entered>(bindings, offer, next->event);
    else EmitEvent<FileDropEvents::Entered>(bindings, offer, next->event);
  } else if (emit_moved || previous->event != next->event) {
    if (next->content) EmitEvent<ContentDropEvents::Moved>(bindings, offer, next->event);
    else EmitEvent<FileDropEvents::Moved>(bindings, offer, next->event);
  }
}

bool detail::ExternalDropReceiver::HandleExternalDrop(std::uint64_t session, ExternalDropOffer offer, Point position,
                                                      detail::FileDropPreparation prepare,
                                                      detail::ContentDropPreparation content,
                                                      detail::DropFormats formats) {
  const auto drop = state_;
  if (!drop || !drop->hover || drop->hover->session != session) {
    return false;
  }
  formats.files = formats.files && bool(prepare);
  if (!content) formats.content = {};
  if (!HandleExternalDragMoved(session, std::move(offer), position, std::move(formats))) {
    HandleExternalDragExited(session);
    return false;
  }
  const auto target = *drop->hover->target;
  const auto* extension = FindExtension(*runtime_state_.mounted_root_, target.extension);
  const auto* capability = extension ? InternalAccess::GetExternalDropTargetCapability(*extension) : nullptr;
  if (!capability) {
    HandleExternalDragExited(session);
    return false;
  }
  auto pending = std::make_shared<PendingExternalDrop>();
  pending->target = target;
  pending->options = capability->options;
  auto resolve = std::move(drop->hover->formats.resolve);
  if (const auto& other = drop->hover->alternate) {
    if (const auto* alternate = FindExtension(*runtime_state_.mounted_root_, other->extension)) {
      if (const auto* candidate = InternalAccess::GetExternalDropTargetCapability(*alternate)) {
        pending->alternate = DropSelection{*other, candidate->options};
      }
    }
  }
  const auto operation = drop->next_operation++;
  drop->pending.emplace(operation, pending);
  try {
    HandleExternalDragExited(session);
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
  const std::weak_ptr<PendingExternalDrop> weak_pending = pending;
  const auto dispatcher = runtime_state_.application_->Dispatcher();
  if (!dispatcher) {
    drop->pending.erase(operation);
    pending->Cancel();
    return false;
  }
  const auto completion = [weak_drop, weak_pending, dispatcher, operation](auto result) {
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
      owner->receiver->FinishExternalDrop(operation, std::move(result));
    });
  };
  try {
    if (resolve || target.content) {
      // Capture short-lived host data now. Only the owned read operation may outlive the drop callback.
      auto read = resolve ? resolve(!target.content || pending->alternate.has_value())
                          : ReadContent(content(std::get<ContentDropOptions>(pending->options).formats));
      auto task = UseApplicationTaskScope().Launch([read = std::move(read), completion]() mutable -> Task<void> {
        try {
          completion(co_await std::move(read));
        } catch (...) {
          completion(IoResult<std::vector<TransferItem>>(IoError{IoErrorCode::Io, "HuxerUI content read failed"}));
        }
      });
      pending->cancellation = [task] { task.Cancel(); };
    } else {
      pending->cancellation = prepare(completion);
    }
    if (pending->canceled) {
      pending->Cancel();
    }
  } catch (...) {
    if (target.content) {
      completion(IoResult<std::vector<TransferItem>>(IoError{IoErrorCode::Io, "HuxerUI content capture failed"}));
    } else {
      completion(IoResult<std::vector<FileReference>>(IoError{IoErrorCode::Io, "HuxerUI file capture failed"}));
    }
  }
  return true;
}

void detail::ExternalDropReceiver::FinishExternalDrop(std::uint64_t operation, DropResult result) {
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
  // A successful disambiguation can select only a frozen candidate. Failed reads never change targets.
  const bool content_result = std::holds_alternative<IoResult<std::vector<TransferItem>>>(result);
  const bool success = std::visit([](const auto& value) { return value.Succeeded(); }, result);
  if (success && content_result != pending->target.content && pending->alternate) {
    pending->target = pending->alternate->target;
    pending->options = std::move(pending->alternate->options);
  }
  if (pending->canceled || !runtime_state_.mounted_root_ ||
      !FindExtension(*runtime_state_.mounted_root_, pending->target.extension)) {
    return;
  }
  auto* node = FindNode(*runtime_state_.mounted_root_, pending->target.extension.node_identity);
  if (!node) {
    return;
  }
  const auto bindings = node->event_bindings;
  const auto& event = pending->target.event;
  if (!success || content_result != pending->target.content) {
    const auto error = success ? IoError{IoErrorCode::Unsupported, "HuxerUI drop has no matching target"}
                               : std::visit([](const auto& value) { return value.Error(); }, result);
    if (pending->target.content) EmitEvent<ContentDropEvents::Failed>(bindings, error, event);
    else EmitEvent<FileDropEvents::Failed>(bindings, error, event);
    return;
  }
  if (auto* content = std::get_if<IoResult<std::vector<TransferItem>>>(&result)) {
    if (auto error = ValidateDroppedContent(std::get<ContentDropOptions>(pending->options), content->Value())) {
      EmitEvent<ContentDropEvents::Failed>(bindings, *error, event);
      return;
    }
    EmitEvent<ContentDropEvents::Dropped>(bindings, content->Value(), event);
  } else {
    auto& files = std::get<IoResult<std::vector<FileReference>>>(result);
    if (auto error = ValidateDroppedFiles(std::get<FileDropOptions>(pending->options), files.Value())) {
      EmitEvent<FileDropEvents::Failed>(bindings, *error, event);
      return;
    }
    EmitEvent<FileDropEvents::Dropped>(bindings, files.Value(), event);
  }
}

void detail::ExternalDropReceiver::AdvanceExternalDrop(const FrameInfo& frame) {
  const auto drop = state_;
  if (!drop) {
    return;
  }
  std::vector<std::shared_ptr<PendingExternalDrop>> canceled;
  for (auto it = drop->pending.begin(); it != drop->pending.end();) {
    auto& alternate = it->second->alternate;
    if (alternate && (!runtime_state_.mounted_root_ ||
                      !FindExtension(*runtime_state_.mounted_root_, alternate->target.extension))) {
      alternate.reset();
    }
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
    RefreshExternalDropTarget(false);
    if (drop->hover && drop->hover->target) {
      AutoScrollDropTarget(runtime_state_.owner_, runtime_state_.mounted_root_,
                           drop->hover->target->extension.node_identity, drop->hover->position, frame);
      RefreshExternalDropTarget(false);
    }
  } catch (...) {
    const auto error = std::current_exception();
    if (drop->hover) {
      try {
        HandleExternalDragExited(drop->hover->session);
      } catch (...) {
      }
    }
    std::rethrow_exception(error);
  }
}

void detail::ExternalDropReceiver::DisconnectExternalDrop() noexcept {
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
