#pragma once

#include <sys/types.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <huxerui/app.h>

typedef struct _GdkDrop GdkDrop;
typedef struct _GtkWidget GtkWidget;
typedef struct _GdkContentProvider GdkContentProvider;

namespace huxerui {

class UiWindow;

namespace detail {

struct DragOffer;
inline constexpr char application_drag_data[] = "huxerui-window-drag";

GdkContentProvider* LinuxTransferProvider(const TransferItem& item);

GdkContentProvider* LinuxDragProvider(const DragOffer& offer);

Task<IoResult<std::vector<TransferItem>>> CaptureLinuxContent(GdkDrop* drop, TransferFormats formats);

Task<DropResult> ResolveLinuxUris(GdkDrop* drop, bool allow_files);

class LinuxExternalDrop final {
public:
  LinuxExternalDrop(GtkWidget* widget, UiWindow& ui_window, UiThreadDispatcher dispatcher);
  ~LinuxExternalDrop();
  LinuxExternalDrop(const LinuxExternalDrop&) = delete;
  LinuxExternalDrop& operator=(const LinuxExternalDrop&) = delete;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

struct LinuxAppDirectoryEnvironment {
  std::optional<std::string> home_directory;
  std::optional<std::string> passwd_home_directory;
  std::optional<std::string> data_home;
  std::optional<std::string> cache_home;
  std::optional<std::string> runtime_directory;
  std::string fallback_temporary_root;
  uid_t effective_user_id = 0;
};

std::string ResolveLinuxExecutablePath();

AppDirectories
ResolveLinuxAppDirectories(std::string_view executable_path, const LinuxAppDirectoryEnvironment& environment);

AppDirectories
CreateLinuxAppDirectories(std::string_view executable_path, LinuxAppDirectoryEnvironment environment);

AppDirectories CreateLinuxAppDirectories();

} // namespace detail
} // namespace huxerui
