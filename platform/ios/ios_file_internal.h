#pragma once

#include <functional>
#include <memory>

#include <huxerui/transfer.h>
#include <huxerui/task.h>

#ifdef __OBJC__
@class NSURL;
@class NSItemProvider;
@class NSError;
@class UIDocumentPickerViewController;
@class HUXPresentationCoordinator;
@class HuxerUIView;
#endif

namespace huxerui {
class FileReference;
struct AppDirectories;
} // namespace huxerui

namespace huxerui::detail {

class FileAccessStore;
class FilePickerTransport;

AppDirectories CreateIosAppDirectories();

std::shared_ptr<FileAccessStore> CreateIosFileAccessStore(const AppDirectories& directories);

#ifdef __OBJC__
std::shared_ptr<FilePickerTransport>
CreateIosFilePickerTransport(HUXPresentationCoordinator* coordinator);

// Called on the main thread with a nonempty completion; native transitions finish before releasing the picker slot.
void DismissIosFilePicker(UIDocumentPickerViewController* picker, std::function<void()> completion);

void InstallIosExternalDrop(HuxerUIView* view);

NSItemProvider* IosContentProvider(const TransferItem& item);

bool IosItemMatches(NSItemProvider* provider, const TransferFormats& options);

Task<IoResult<TransferItem>> ReadIosTransferItem(NSItemProvider* provider, TransferFormats options);

FileReference MakeIosFileReference(NSURL* url, bool writable = true);

FileReference MakeCopiedIosFileReference(NSURL* url, NSError** error = nullptr);
#endif

} // namespace huxerui::detail
