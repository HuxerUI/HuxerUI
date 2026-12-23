#include "linux_internal.h"

#include <gtk/gtk.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/external_drop.h>

#include "application/application_internal.h"
#include "io/file_internal.h"
#include "linux_file_internal.h"
#include "linux_file_picker_internal.h"
#include "runtime/gesture_internal.h"

namespace huxerui::detail {
namespace {

// Advertise only URI metadata until a target actually reads the representation.
struct HuxerUIFileProvider {
  GdkContentProvider parent;
};

using HuxerUIFileProviderClass = GdkContentProviderClass;
using Writers = std::vector<std::shared_ptr<FilePromiseWriter>>;

G_DEFINE_TYPE(HuxerUIFileProvider, huxerui_file_provider, GDK_TYPE_CONTENT_PROVIDER)

struct UriTransfer {
  std::shared_ptr<GOutputStream> stream;
  std::string uris;
  std::size_t next = 0;
};

void WriteNextUri(GTask* task) {
  auto* transfer = static_cast<UriTransfer*>(g_task_get_task_data(task));
  auto* provider = G_OBJECT(g_task_get_source_object(task));
  auto& writers = *static_cast<Writers*>(g_object_get_data(provider, "writers"));
  if (g_task_return_error_if_cancelled(task)) {
    g_object_unref(task);
    return;
  }
  if (transfer->next < writers.size()) {
    writers[transfer->next++]->Request([task, transfer](std::optional<File> file) {
      if (!file) {
        g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "HuxerUI file export failed");
        g_object_unref(task);
        return;
      }
      transfer->uris += file->ToUri().ToString() + "\r\n";
      WriteNextUri(task);
    });
    return;
  }
  g_output_stream_write_all_async(transfer->stream.get(), transfer->uris.data(), transfer->uris.size(),
      g_task_get_priority(task), g_task_get_cancellable(task),
      [](GObject* stream, GAsyncResult* result, gpointer data) {
        GTask* pending = G_TASK(data);
        GError* error = nullptr;
        if (g_output_stream_write_all_finish(G_OUTPUT_STREAM(stream), result, nullptr, &error)) {
          // The file manager may start opening the paths after the URI transfer completes.
          g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 300, [](gpointer) -> gboolean { return G_SOURCE_REMOVE; },
              g_object_ref(g_task_get_source_object(pending)), g_object_unref);
          g_task_return_boolean(pending, TRUE);
        } else {
          g_task_return_error(pending, error);
        }
        g_object_unref(pending);
      }, task);
}

void huxerui_file_provider_class_init(HuxerUIFileProviderClass* type) {
  type->ref_formats = [](GdkContentProvider*) {
    const char* formats[] = {"text/uri-list"};
    return gdk_content_formats_new(formats, 1);
  };
  type->write_mime_type_async = [](GdkContentProvider* provider, const char*, GOutputStream* stream, int priority,
                                  GCancellable* cancel, GAsyncReadyCallback callback, gpointer data) {
    auto* task = g_task_new(provider, cancel, callback, data);
    g_task_set_priority(task, priority);
    auto* transfer = new UriTransfer;
    transfer->stream.reset(G_OUTPUT_STREAM(g_object_ref(stream)), g_object_unref);
    g_task_set_task_data(task, transfer, [](gpointer value) { delete static_cast<UriTransfer*>(value); });
    WriteNextUri(task);
  };
  type->write_mime_type_finish = [](GdkContentProvider*, GAsyncResult* result, GError** error) -> gboolean {
    return g_task_propagate_boolean(G_TASK(result), error);
  };
}

void huxerui_file_provider_init(HuxerUIFileProvider*) {}

class LinuxDropPreparation final : public std::enable_shared_from_this<LinuxDropPreparation> {
public:
  LinuxDropPreparation(GdkDrop* drop, UiThreadDispatcher dispatcher)
      : drop_(GDK_DROP(g_object_ref(drop))), dispatcher_(std::move(dispatcher)) {}
  ~LinuxDropPreparation() {
    g_object_unref(cancellable_);
    g_object_unref(drop_);
  }

  void Start(FileDropCompletion completion) {
    completion_ = std::move(completion);
    gdk_drop_read_value_async(drop_, GDK_TYPE_FILE_LIST, G_PRIORITY_DEFAULT, cancellable_, Received,
                             new std::shared_ptr<LinuxDropPreparation>(shared_from_this()));
  }

  void Cancel() {
    *canceled_ = true;
    g_cancellable_cancel(cancellable_);
    FinishNative(false);
    completion_ = {};
  }

private:
  void FinishNative(bool success) {
    if (!finished_) {
      finished_ = true;
      gdk_drop_finish(drop_, success ? GDK_ACTION_COPY : static_cast<GdkDragAction>(0));
    }
  }

  void Complete(IoResult<std::vector<FileReference>> result) {
    if (finished_) {
      return;
    }
    FinishNative(result.Succeeded());
    auto completion = std::move(completion_);
    completion(std::move(result));
  }

  static void Received(GObject* object, GAsyncResult* result, gpointer data) {
    const std::unique_ptr<std::shared_ptr<LinuxDropPreparation>> owner(
        static_cast<std::shared_ptr<LinuxDropPreparation>*>(data)
    );
    const auto self = *owner;
    GError* error = nullptr;
    const GValue* value = gdk_drop_read_value_finish(GDK_DROP(object), result, &error);
    if (error != nullptr) {
      g_error_free(error);
    }
    if (self->finished_) {
      return;
    }
    try {
      if (value == nullptr || !G_VALUE_HOLDS(value, GDK_TYPE_FILE_LIST) || g_value_get_boxed(value) == nullptr) {
        self->Complete(IoResult<std::vector<FileReference>>(
            IoError{IoErrorCode::Unsupported, "HuxerUI could not receive the GTK file list"}));
        return;
      }
      std::vector<File> paths;
      auto* list = static_cast<GdkFileList*>(g_value_get_boxed(value));
      for (GSList* entry = gdk_file_list_get_files(list); entry != nullptr; entry = entry->next) {
        char* path = g_file_get_path(G_FILE(entry->data));
        std::unique_ptr<char, decltype(&g_free)> owned(path, g_free);
        if (path == nullptr) {
          self->Complete(IoResult<std::vector<FileReference>>(
              IoError{IoErrorCode::Unsupported, "HuxerUI dropped provider has no supported local file capability"}));
          return;
        }
        paths.emplace_back(path);
      }
      const std::weak_ptr<LinuxDropPreparation> weak = self;
      EnqueueFileOperation([weak, canceled = self->canceled_, dispatcher = self->dispatcher_,
                            paths = std::move(paths)] {
        auto result = [&]() -> IoResult<std::vector<FileReference>> {
          std::vector<FileReference> files;
          for (const File& path : paths) {
            if (*canceled) {
              return IoResult<std::vector<FileReference>>(std::move(files));
            }
            auto reference = MakeLinuxFileReference(path, std::nullopt, false);
            if (!reference) {
              return IoResult<std::vector<FileReference>>(
                  IoError{IoErrorCode::Io, "HuxerUI could not retain every GTK dropped entry"});
            }
            files.push_back(std::move(*reference));
          }
          return IoResult<std::vector<FileReference>>(std::move(files));
        }();
        if (!*canceled) {
          dispatcher([weak, result = std::move(result)]() mutable {
            if (auto active = weak.lock()) {
              active->Complete(std::move(result));
            }
          });
        }
      });
    } catch (...) {
      self->Complete(IoResult<std::vector<FileReference>>(
          IoError{IoErrorCode::Io, "HuxerUI could not prepare the GTK dropped files"}));
    }
  }

  GdkDrop* drop_;
  GCancellable* cancellable_ = g_cancellable_new();
  UiThreadDispatcher dispatcher_;
  FileDropCompletion completion_;
  std::shared_ptr<std::atomic<bool>> canceled_ = std::make_shared<std::atomic<bool>>(false);
  bool finished_ = false;
};

} // namespace

GdkContentProvider* LinuxDragProvider(const DragOffer& offer) {
  if (const auto* content = offer.Content()) return LinuxTransferProvider(*content);
  if (const auto* promises = offer.Promises()) {
    auto writers = std::make_unique<Writers>();
    for (const auto& promise : *promises) writers->push_back(std::make_shared<FilePromiseWriter>(promise));
    auto* provider = GDK_CONTENT_PROVIDER(g_object_new(huxerui_file_provider_get_type(), nullptr));
    g_object_set_data_full(G_OBJECT(provider), "writers", writers.release(),
                           [](gpointer value) { delete static_cast<Writers*>(value); });
    return provider;
  }
  const auto paths = offer.LocalPaths();
  if (!paths) return nullptr;
  std::vector<GFile*> items;
  for (const auto& file : *paths) items.push_back(g_file_new_for_path(file.Path().c_str()));
  GdkFileList* list = gdk_file_list_new_from_array(items.data(), items.size());
  GdkContentProvider* provider = gdk_content_provider_new_typed(GDK_TYPE_FILE_LIST, list);
  g_boxed_free(GDK_TYPE_FILE_LIST, list);
  for (auto* item : items) g_object_unref(item);
  return provider;
}

struct LinuxExternalDrop::Impl {
  Impl(GtkWidget* target, UiWindow& owner, UiThreadDispatcher dispatch)
      : widget(GTK_WIDGET(g_object_ref(target))), ui_window(owner), dispatcher(std::move(dispatch)) {
    controller = gtk_drop_target_async_new(nullptr, GDK_ACTION_COPY);
    g_signal_connect(controller, "drag-enter", G_CALLBACK(Entered), this);
    g_signal_connect(controller, "drag-motion", G_CALLBACK(Moved), this);
    g_signal_connect(controller, "drag-leave", G_CALLBACK(Left), this);
    g_signal_connect(controller, "drop", G_CALLBACK(Dropped), this);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(controller));
  }

  ~Impl() {
    Leave();
    for (const auto& weak : pending) {
      if (auto operation = weak.lock()) {
        operation->Cancel();
      }
    }
    g_signal_handlers_disconnect_by_data(controller, this);
    gtk_widget_remove_controller(widget, GTK_EVENT_CONTROLLER(controller));
    g_object_unref(widget);
  }

  void Leave() noexcept {
    if (current != nullptr) {
      g_object_unref(current);
      current = nullptr;
      try {
        ui_window.HandleExternalDragExited(session);
      } catch (...) {
      }
    }
  }

  static GdkDragAction Entered(GtkDropTargetAsync*, GdkDrop* drop, double x, double y, gpointer data) {
    auto& self = *static_cast<Impl*>(data);
    self.Leave();
    // Leave HuxerUI's own drags to the typed handler even when they also advertise files.
    GdkDrag* local = gdk_drop_get_drag(drop);
    if ((local && g_object_get_data(G_OBJECT(local), application_drag_data)) ||
        !(gdk_drop_get_actions(drop) & GDK_ACTION_COPY)) {
      return static_cast<GdkDragAction>(0);
    }
    self.current = GDK_DROP(g_object_ref(drop));
    ++self.session;
    try {
      auto* formats = gdk_drop_get_formats(drop);
      gsize count = 0;
      const auto* types = gdk_content_formats_get_mime_types(formats, &count);
      self.offer.content_types.clear();
      for (gsize i = 0; i < count; ++i) self.offer.content_types.emplace_back(types[i]);
      self.formats.files = gdk_content_formats_contain_gtype(formats, GDK_TYPE_FILE_LIST) ||
                           gdk_content_formats_contain_mime_type(formats, "text/uri-list");
      self.formats.content = [types = self.offer.content_types](const TransferFormats& requested) {
        return std::ranges::any_of(types, [&](const auto& type) {
          return type != "image/tiff" && MatchesTransferFormat(requested, type);
        });
      };
      return self.ui_window.HandleExternalDragEntered(self.session, self.offer,
                                                      {static_cast<float>(x), static_cast<float>(y)}, self.formats)
                 ? GDK_ACTION_COPY
                 : static_cast<GdkDragAction>(0);
    } catch (...) {
      self.Leave();
      return static_cast<GdkDragAction>(0);
    }
  }

  static GdkDragAction Moved(GtkDropTargetAsync*, GdkDrop* drop, double x, double y, gpointer data) {
    auto& self = *static_cast<Impl*>(data);
    try {
      return self.current == drop && (gdk_drop_get_actions(drop) & GDK_ACTION_COPY) &&
                     self.ui_window.HandleExternalDragMoved(
                         self.session, self.offer, {static_cast<float>(x), static_cast<float>(y)}, self.formats)
                 ? GDK_ACTION_COPY
                 : static_cast<GdkDragAction>(0);
    } catch (...) {
      self.Leave();
      return static_cast<GdkDragAction>(0);
    }
  }

  static void Left(GtkDropTargetAsync*, GdkDrop* drop, gpointer data) {
    auto& self = *static_cast<Impl*>(data);
    if (self.current == drop) {
      self.Leave();
    }
  }

  static gboolean Dropped(GtkDropTargetAsync*, GdkDrop* drop, double x, double y, gpointer data) {
    auto& self = *static_cast<Impl*>(data);
    if (self.current != drop || !(gdk_drop_get_actions(drop) & GDK_ACTION_COPY)) {
      self.Leave();
      return FALSE;
    }
    try {
      auto formats = self.formats;
      // GDK also advertises a file-list conversion for a list of web links.
      if (self.offer.content_types.size() == 1 && self.offer.content_types.front() == "text/uri-list") {
        formats.resolve = [drop](bool allow_files) { return ResolveLinuxUris(drop, allow_files); };
      }
      const bool accepted = self.ui_window.HandleExternalDrop(
          self.session, self.offer, {static_cast<float>(x), static_cast<float>(y)},
          [&self, drop](FileDropCompletion completion) {
            auto operation = std::make_shared<LinuxDropPreparation>(drop, self.dispatcher);
            std::erase_if(self.pending, [](const auto& weak) { return weak.expired(); });
            self.pending.push_back(operation);
            try {
              operation->Start(std::move(completion));
            } catch (...) {
              operation->Cancel();
              throw;
            }
            return [operation] { operation->Cancel(); };
          },
          [drop](TransferFormats requested) { return CaptureLinuxContent(drop, std::move(requested)); },
          std::move(formats));
      self.Leave();
      return accepted;
    } catch (...) {
      self.Leave();
      return FALSE;
    }
  }

  GtkWidget* widget;
  GtkDropTargetAsync* controller;
  UiWindow& ui_window;
  UiThreadDispatcher dispatcher;
  GdkDrop* current = nullptr;
  ExternalDropOffer offer;
  DropFormats formats;
  std::uint64_t session = 0;
  std::vector<std::weak_ptr<LinuxDropPreparation>> pending;
};

LinuxExternalDrop::LinuxExternalDrop(GtkWidget* widget, UiWindow& ui_window, UiThreadDispatcher dispatcher)
    : impl_(std::make_unique<Impl>(widget, ui_window, std::move(dispatcher))) {}

LinuxExternalDrop::~LinuxExternalDrop() = default;

} // namespace huxerui::detail
