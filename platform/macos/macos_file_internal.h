#pragma once

#include <functional>
#include <memory>

#include <huxerui/external_drop.h>

#ifdef __OBJC__
#import <Foundation/Foundation.h>
@class NSDraggingItem;
@class NSWindow;
@class NSURL;
@class NSPasteboard;
#endif

namespace huxerui {
class FileReference;
} // namespace huxerui

namespace huxerui::detail {

class FileAccessStore;
class FilePickerTransport;

AppDirectories CreateMacAppDirectories();

std::shared_ptr<FileAccessStore> CreateMacFileAccessStore(const AppDirectories& directories);

#ifdef __OBJC__
std::shared_ptr<FilePickerTransport>
CreateMacFilePickerTransport(std::function<NSWindow*()> window_provider);

struct DragOffer;

NSArray<NSDraggingItem*>* MacDragItems(const DragOffer* offer, NSPoint point);

FileDropPreparation CaptureMacFileDrop(NSPasteboard* pasteboard);

FileReference MakeMacFileReference(NSURL* url, bool writable = true);
#endif

} // namespace huxerui::detail
