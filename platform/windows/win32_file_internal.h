#pragma once

#include <windows.h>
#include <objidl.h>

#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/data.h>
#include <huxerui/file.h>

namespace huxerui {

class UiWindow;

namespace detail {

class FilePickerTransport;

class Win32ExternalDrop final {
public:
  Win32ExternalDrop(HWND platform_window, UiWindow& ui_window, std::function<float()> scale);
  ~Win32ExternalDrop();
  Win32ExternalDrop(const Win32ExternalDrop&) = delete;
  Win32ExternalDrop& operator=(const Win32ExternalDrop&) = delete;

private:
  class Target;
  HWND platform_window_;
  Target* target_;
};

struct GlobalFreeDeleter {
  void operator()(HGLOBAL block) const noexcept { GlobalFree(block); }
};
using GlobalBlock = std::unique_ptr<void, GlobalFreeDeleter>;
using Win32TransferFormats = std::vector<std::pair<UINT, GlobalBlock>>;

bool EncodeWin32Transfer(const TransferItem& item, Win32TransferFormats& formats);

DropFormats Win32DropFormats(IDataObject* object, ExternalDropOffer& offer);

Task<IoResult<std::vector<TransferItem>>> CaptureWin32Content(IDataObject* object, const TransferFormats& formats);

Bytes Win32FileList(const std::vector<File>& files);

void RunWin32ApplicationDrag(const std::shared_ptr<WindowDrag>& drag, bool swapped_buttons, HWND dispatcher);

AppDirectories
ResolveWin32AppDirectories(std::wstring_view executable_path, std::wstring_view local_app_data);

AppDirectories
CreateWin32AppDirectories(std::wstring_view executable_path, std::wstring_view local_app_data);

AppDirectories CreateWin32AppDirectories();

std::optional<FileReference> MakeWin32FileReference(
    std::wstring_view platform_path, std::optional<FileType> entry_type = FileType::File, bool writable = true
);

std::shared_ptr<FilePickerTransport>
CreateWin32FilePickerTransport(std::function<HWND()> window_provider, UiThreadDispatcher dispatch_to_ui_thread);

} // namespace detail
} // namespace huxerui
