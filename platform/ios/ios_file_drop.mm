#include "ios_file_internal.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dispatch/dispatch.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/external_drop.h>

#include "uikit_view.h"
#include "application/application_internal.h"
#include "macros_internal.h"
#include "runtime/gesture_internal.h"

namespace huxerui::detail {
namespace {

NSString* FileRepresentationType(NSItemProvider* provider) {
  if ([provider hasItemConformingToTypeIdentifier:UTTypeFolder.identifier]) {
    return UTTypeFolder.identifier;
  }
  // Text and HTML alone must not be promoted to temporary documents.
  NSString* in_place =
      [provider registeredTypeIdentifiersWithFileOptions:NSItemProviderFileOptionOpenInPlace].firstObject;
  if (in_place) return in_place;
  for (NSString* identifier in provider.registeredTypeIdentifiers) {
    UTType* type = [UTType typeWithIdentifier:identifier];
    if ([type conformsToType:UTTypeData] && ![type conformsToType:UTTypeURL] &&
        (![type conformsToType:UTTypeText] || provider.suggestedName.length)) {
      return identifier;
    }
  }
  return nil;
}

ExternalDropOffer IosDropOffer(id<UIDropSession> session) {
  ExternalDropOffer offer{.item_count = session.items.count};
  for (UIDragItem* item in session.items) {
    for (NSString* identifier in item.itemProvider.registeredTypeIdentifiers) {
      NSString* mime = [UTType typeWithIdentifier:identifier].preferredMIMEType;
      if (mime.UTF8String && std::ranges::find(offer.content_types, mime.UTF8String) == offer.content_types.end()) {
        offer.content_types.emplace_back(mime.UTF8String);
      }
    }
  }
  return offer;
}

DropFormats IosDropFormats(id<UIDropSession> session) {
  NSArray<UIDragItem*>* items = [session.items copy];
  bool files = items.count > 0;
  for (UIDragItem* item in items) files &= FileRepresentationType(item.itemProvider) != nil;
  return {files, [items](const TransferFormats& options) {
    for (UIDragItem* item in items) {
      if (!IosItemMatches(item.itemProvider, options)) return false;
    }
    return items.count != 0;
  }};
}

Task<IoResult<std::vector<TransferItem>>> CaptureIosContent(id<UIDropSession> session, const TransferFormats& options) {
  std::vector<Task<IoResult<TransferItem>>> reads;
  for (UIDragItem* item in session.items) reads.push_back(ReadIosTransferItem(item.itemProvider, options));
  return CollectTransferItems(std::move(reads));
}

class IosDropPreparation final : public std::enable_shared_from_this<IosDropPreparation> {
public:
  IosDropPreparation(NSArray<UIDragItem*>* items, FileDropCompletion completion)
      : items_(items), completion_(std::move(completion)) {}

  void Next() {
    if (canceled_) {
      return;
    }
    if (files_.size() == items_.count) {
      auto completion = std::move(completion_);
      completion(IoResult<std::vector<FileReference>>(std::move(files_)));
      return;
    }
    NSItemProvider* provider = items_[files_.size()].itemProvider;
    NSString* type = FileRepresentationType(provider);
    if (type == nil) {
      Fail({IoErrorCode::Unsupported, "HuxerUI dropped item has no file or directory representation"});
      return;
    }
    const std::weak_ptr<IosDropPreparation> weak = shared_from_this();
    progress_ = [provider loadInPlaceFileRepresentationForTypeIdentifier:type
                                                    completionHandler:^(NSURL* url, BOOL in_place, NSError* error) {
      const auto self = weak.lock();
      if (!self || self->canceled_) {
        return;
      }
      auto result = std::make_shared<IoResult<FileReference>>(
          IoError{IoErrorCode::Io, "HuxerUI could not retain the iOS dropped file"});
      if (error == nil && !in_place && [type isEqualToString:UTTypeFolder.identifier]) {
        // Security-scoped access cannot extend the lifetime of a provider's temporary directory.
        *result = IoResult<FileReference>(
            IoError{IoErrorCode::Unsupported, "HuxerUI dropped directories require in-place access"});
      } else if (error == nil && url != nil && url.isFileURL) {
        try {
          // Temporary provider URLs must be secured while this callback still owns their readable lifetime.
          *result =
              IoResult<FileReference>(in_place ? MakeIosFileReference(url, false) : MakeCopiedIosFileReference(url));
        } catch (...) {
        }
      }
      dispatch_async(dispatch_get_main_queue(), ^{
        const auto active = weak.lock();
        if (!active || active->canceled_) {
          return;
        }
        active->progress_ = nil;
        if (!result->Succeeded()) {
          active->Fail(result->Error());
        } else {
          try {
            active->files_.push_back(std::move(*result).Value());
            active->Next();
          } catch (...) {
            active->Fail({IoErrorCode::Io, "HuxerUI could not prepare the next iOS dropped file"});
          }
        }
      });
    }];
  }

  void Cancel() {
    canceled_ = true;
    [progress_ cancel];
    progress_ = nil;
    completion_ = {};
    files_.clear();
  }

private:
  void Fail(IoError error) {
    auto completion = std::move(completion_);
    files_.clear();
    if (completion) {
      completion(IoResult<std::vector<FileReference>>(std::move(error)));
    }
  }

  __strong NSArray<UIDragItem*>* items_;
  __strong NSProgress* progress_ = nil;
  FileDropCompletion completion_;
  std::vector<FileReference> files_;
  std::atomic<bool> canceled_ = false;
};

FileDropPreparation CaptureIosFileDrop(id<UIDropSession> session) {
  __strong NSArray<UIDragItem*>* items = [session.items copy];
  return {[items](FileDropCompletion completion) {
    auto preparation = std::make_shared<IosDropPreparation>(items, std::move(completion));
    preparation->Next();
    return [preparation] { preparation->Cancel(); };
  }};
}

NSArray<UIDragItem*>* IosDragItems(std::shared_ptr<const DragOffer> offer) {
  NSMutableArray<UIDragItem*>* items = [NSMutableArray array];
  if (const auto* content = offer->Content()) {
    NSItemProvider* provider = IosContentProvider(*content);
    if (!provider) return nil;
    [items addObject:[[UIDragItem alloc] initWithItemProvider:provider]];
  } else if (const auto* promises = offer->Promises()) {
    for (const auto& promise : *promises) {
      auto writer = std::make_shared<FilePromiseWriter>(promise);
      NSItemProvider* provider = [[NSItemProvider alloc] init];
      provider.suggestedName = [NSString stringWithUTF8String:promise.name.c_str()];
      UTType* type = promise.mime_type.empty() ? nil :
          [UTType typeWithMIMEType:[NSString stringWithUTF8String:promise.mime_type.c_str()]];
      if (!type) type = [UTType typeWithFilenameExtension:provider.suggestedName.pathExtension];
      if (![type conformsToType:UTTypeData]) type = UTTypeData;
      [provider registerFileRepresentationForTypeIdentifier:type.identifier fileOptions:0
          visibility:NSItemProviderRepresentationVisibilityAll
          loadHandler:^NSProgress*(void (^complete)(NSURL*, BOOL, NSError*)) {
            writer->Request([complete](std::optional<File> file) {
              if (file) {
                complete([NSURL fileURLWithPath:[NSString stringWithUTF8String:file->Path().c_str()]], NO, nil);
              } else {
                NSError* error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:nil];
                complete(nil, NO, error);
              }
            });
            return nil;
          }];
      [items addObject:[[UIDragItem alloc] initWithItemProvider:provider]];
    }
  } else {
    auto paths = offer->LocalPaths();
    if (!paths) return @[];
    for (const auto& file : *paths) {
      NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.Path().c_str()]];
      NSItemProvider* provider = [[NSItemProvider alloc] init];
      provider.suggestedName = url.lastPathComponent;
      UTType* type = url.hasDirectoryPath ? UTTypeFolder : [UTType typeWithFilenameExtension:url.pathExtension];
      if (!type) type = UTTypeData;
      [provider registerFileRepresentationForTypeIdentifier:type.identifier
          fileOptions:NSItemProviderFileOptionOpenInPlace
          visibility:NSItemProviderRepresentationVisibilityAll
          loadHandler:^NSProgress*(void (^complete)(NSURL*, BOOL, NSError*)) {
            // Keep scoped access and any imported temporary file alive through the provider callback.
            HUXERUI_UNUSED(offer);
            complete(url, NO, nil);
            return nil;
          }];
      [items addObject:[[UIDragItem alloc] initWithItemProvider:provider]];
    }
  }
  return items;
}

} // namespace
} // namespace huxerui::detail

@interface HuxerUILocalDrag : NSObject {
@public
  std::shared_ptr<huxerui::detail::WindowDrag> drag;
}
@end

@implementation HuxerUILocalDrag
@end

static std::shared_ptr<huxerui::detail::WindowDrag> LocalDrag(id<UIDragSession> session) {
  HuxerUILocalDrag* local = session.localContext;
  return [local isKindOfClass:HuxerUILocalDrag.class] ? local->drag : nullptr;
}

@interface HuxerUIExternalDropDelegate : NSObject <UIDropInteractionDelegate, UIDragInteractionDelegate>
- (instancetype)initWithView:(HuxerUIView*)view;
@end

@implementation HuxerUIExternalDropDelegate {
  __weak HuxerUIView* _view;
  __strong id<UIDropSession> _hover;
  std::uint64_t _session;
}

- (instancetype)initWithView:(HuxerUIView*)view {
  self = [super init];
  if (self != nil) {
    _view = view;
  }
  return self;
}

- (NSArray<UIDragItem*>*)dragInteraction:(UIDragInteraction*)interaction
               itemsForBeginningSession:(id<UIDragSession>)session {
  HuxerUIView* view = _view;
  if (!view || !view->huxeruiWindow || view->huxeruiTouches.count != 1) return @[];
  UITouch* touch = view->huxeruiTouches.anyObject;
  auto pointer = static_cast<std::int64_t>(reinterpret_cast<std::uintptr_t>((__bridge void*)touch));
  HuxerUILocalDrag* local = [[HuxerUILocalDrag alloc] init];
  try {
    local->drag = huxerui::detail::WindowDrag::Lift(*view->huxeruiWindow, pointer);
    if (!local->drag) return @[];
    NSArray<UIDragItem*>* items = huxerui::detail::IosDragItems(local->drag->Offer());
    if (items.count) {
      session.localContext = local;
      return items;
    }
  } catch (...) {}
  if (local->drag) {
    try { local->drag->Finish(true); } catch (...) {}
  }
  return @[];
}

- (UITargetedDragPreview*)dragInteraction:(UIDragInteraction*)interaction
                   previewForLiftingItem:(UIDragItem*)item session:(id<UIDragSession>)session {
  // UIKit's default preview would lift the entire HuxerUI window.
  UIView* view = interaction.view;
  if (!view.window) return nil;
  UIImageView* icon = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"doc"]];
  icon.frame = CGRectMake(0, 0, 36, 36);
  icon.contentMode = UIViewContentModeScaleAspectFit;
  CGPoint point = [session locationInView:view];
  UIDragPreviewTarget* target = [[UIDragPreviewTarget alloc] initWithContainer:view center:point];
  return [[UITargetedDragPreview alloc] initWithView:icon parameters:[[UIDragPreviewParameters alloc] init]
                                              target:target];
}

- (BOOL)dragInteraction:(UIDragInteraction*)interaction sessionAllowsMoveOperation:(id<UIDragSession>)session {
  return NO;
}

- (void)dragInteraction:(UIDragInteraction*)interaction session:(id<UIDragSession>)session
    didEndWithOperation:(UIDropOperation)operation {
  if (auto drag = LocalDrag(session)) {
    try {
      if (operation == UIDropOperationCopy) drag->FinishCopy();
      else drag->Finish(operation == UIDropOperationCancel);
    } catch (...) {}
  }
}

- (BOOL)dropInteraction:(UIDropInteraction*)interaction canHandleSession:(id<UIDropSession>)session {
  if (LocalDrag(session.localDragSession)) return YES;
  return session.items.count != 0;
}

- (void)dropInteraction:(UIDropInteraction*)interaction sessionDidEnter:(id<UIDropSession>)session {
  if (_hover != nil) {
    [self dropInteraction:interaction sessionDidExit:_hover];
  }
  HuxerUIView* view = _view;
  if (view == nil || view->huxeruiWindow == nullptr) {
    return;
  }
  _hover = session;
  if (LocalDrag(session.localDragSession)) return;
  ++_session;
  const CGPoint point = [session locationInView:view];
  try {
    HUXERUI_DISCARD(view->huxeruiWindow->HandleExternalDragEntered(
        _session, huxerui::detail::IosDropOffer(session), {static_cast<float>(point.x), static_cast<float>(point.y)},
        huxerui::detail::IosDropFormats(session)
    ));
  } catch (...) {
    [self dropInteraction:interaction sessionDidExit:session];
  }
}

- (UIDropProposal*)dropInteraction:(UIDropInteraction*)interaction sessionDidUpdate:(id<UIDropSession>)session {
  HuxerUIView* view = _view;
  bool accepted = false;
  if (view != nil && view->huxeruiWindow != nullptr && _hover == session) {
    const CGPoint point = [session locationInView:view];
    try {
      const huxerui::Point position{static_cast<float>(point.x), static_cast<float>(point.y)};
      if (auto drag = LocalDrag(session.localDragSession)) {
        accepted = drag->Move(*view->huxeruiWindow, position);
      } else {
        accepted = view->huxeruiWindow->HandleExternalDragMoved(_session, huxerui::detail::IosDropOffer(session),
                                                                position, huxerui::detail::IosDropFormats(session));
      }
    } catch (...) {
      [self dropInteraction:interaction sessionDidExit:session];
    }
  }
  return [[UIDropProposal alloc] initWithDropOperation:accepted ? UIDropOperationCopy : UIDropOperationForbidden];
}

- (void)dropInteraction:(UIDropInteraction*)interaction sessionDidExit:(id<UIDropSession>)session {
  HuxerUIView* view = _view;
  if (_hover != session) {
    return;
  }
  _hover = nil;
  if (view != nil && view->huxeruiWindow != nullptr) {
    try {
      if (auto drag = LocalDrag(session.localDragSession)) drag->Leave(*view->huxeruiWindow);
      else view->huxeruiWindow->HandleExternalDragExited(_session);
    } catch (...) {
    }
  }
}

- (void)dropInteraction:(UIDropInteraction*)interaction performDrop:(id<UIDropSession>)session {
  HuxerUIView* view = _view;
  if (view != nil && view->huxeruiWindow != nullptr && _hover == session) {
    const CGPoint point = [session locationInView:view];
    try {
      const huxerui::Point position{static_cast<float>(point.x), static_cast<float>(point.y)};
      if (auto drag = LocalDrag(session.localDragSession)) {
        drag->Drop(*view->huxeruiWindow, position);
      } else {
        HUXERUI_DISCARD(view->huxeruiWindow->HandleExternalDrop(
            _session, huxerui::detail::IosDropOffer(session), position, huxerui::detail::CaptureIosFileDrop(session),
            [session](const auto& formats) { return huxerui::detail::CaptureIosContent(session, formats); },
            huxerui::detail::IosDropFormats(session)
        ));
      }
    } catch (...) {
    }
  }
  [self dropInteraction:interaction sessionDidExit:session];
}

- (void)dropInteraction:(UIDropInteraction*)interaction sessionDidEnd:(id<UIDropSession>)session {
  [self dropInteraction:interaction sessionDidExit:session];
}

@end

namespace huxerui::detail {

void InstallIosExternalDrop(HuxerUIView* view) {
  view->huxeruiExternalDropDelegate = [[HuxerUIExternalDropDelegate alloc] initWithView:view];
  [view addInteraction:[[UIDropInteraction alloc] initWithDelegate:view->huxeruiExternalDropDelegate]];
  UIDragInteraction* source = [[UIDragInteraction alloc] initWithDelegate:view->huxeruiExternalDropDelegate];
  source.enabled = YES;
  [view addInteraction:source];
}

} // namespace huxerui::detail
