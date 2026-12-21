#import <Foundation/Foundation.h>
#import <MobileCoreServices/MobileCoreServices.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <UIKit/UIKit.h>
#import <dispatch/dispatch.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <exception>
#include <system_error>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <huxerui/ios/platform_registry.h>

#include "io/file_internal.h"
#include "ios_file_internal.h"
#include "macros_internal.h"

@interface HuxerUIIOSDocumentPickerDelegate : NSObject <UIDocumentPickerDelegate, UIAdaptivePresentationControllerDelegate>
@property(nonatomic, copy) void (^selection)(NSArray<NSURL*>* urls);
@property(nonatomic, copy) void (^cancellation)(void);
@property(nonatomic) BOOL selected;
@end

@implementation HuxerUIIOSDocumentPickerDelegate

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
  self.selected = YES;
  if (self.selection != nil) {
    self.selection(urls);
  }
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller {
  if (self.cancellation != nil) {
    self.cancellation();
  }
}

- (void)presentationControllerDidDismiss:(UIPresentationController*)presentationController {
  if (!self.selected && self.cancellation != nil) self.cancellation();
}

@end

@interface HuxerUIIOSPickerCancellation : NSObject <HUXPlatformCancellation>
@property(nonatomic, copy) void (^action)(void);
@end

@implementation HuxerUIIOSPickerCancellation
- (void)cancel {
  auto action = self.action;
  self.action = nil;
  if (action != nil) action();
}
@end

@interface HuxerUIIOSExportPreparation : NSObject
@property(nonatomic, strong) NSURL* URL;
@property(nonatomic, strong, nullable) NSURL* cleanupDirectoryURL;
@end

@implementation HuxerUIIOSExportPreparation
@end

namespace huxerui::detail {

namespace {

NSString* MakeString(std::string_view value) {
  return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding];
}

std::string MakeString(NSString* value) {
  if (value == nil) {
    return {};
  }
  NSData* data = [value dataUsingEncoding:NSUTF8StringEncoding];
  if (data == nil || data.length == 0) {
    return {};
  }
  return std::string(static_cast<const char*>(data.bytes), data.length);
}

IoErrorCode FileErrorCodeFor(NSError* error) noexcept {
  if (error == nil || ![error.domain isEqualToString:NSCocoaErrorDomain]) {
    return IoErrorCode::Io;
  }
  if (error.code == NSFileNoSuchFileError || error.code == NSFileReadNoSuchFileError) {
    return IoErrorCode::NotFound;
  }
  if (error.code == NSFileReadNoPermissionError || error.code == NSFileWriteNoPermissionError) {
    return IoErrorCode::PermissionDenied;
  }
  return IoErrorCode::Io;
}

NSURL* FileURL(const File& file) {
  NSString* path = MakeString(file.Path());
  return path == nil ? nil : [NSURL fileURLWithPath:path isDirectory:NO];
}

bool CopyCoordinatedFile(NSURL* source, NSURL* destination, NSError** error) {
  __block bool succeeded = false;
  __block NSError* copy_error = nil;
  NSFileCoordinator* coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
  NSError* coordination_error = nil;
  [coordinator coordinateReadingItemAtURL:source
                                  options:0
                                    error:&coordination_error
                               byAccessor:^(NSURL* coordinated_url) {
                                 NSNumber* regular = nil;
                                 if (![coordinated_url getResourceValue:&regular forKey:NSURLIsRegularFileKey
                                                                 error:&copy_error]) {
                                   return;
                                 }
                                 if (!regular.boolValue) {
                                   copy_error = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileReadUnknownError
                                       userInfo:@{NSLocalizedDescriptionKey:
                                           @"HuxerUI copied file reference requires an ordinary file"}];
                                   return;
                                 }
                                 succeeded = [NSFileManager.defaultManager copyItemAtURL:coordinated_url
                                                                                 toURL:destination error:&copy_error];
                               }];
  if (error != nullptr) { *error = coordination_error != nil ? coordination_error : copy_error; }
  return coordination_error == nil && succeeded;
}

void AppendType(NSMutableArray<UTType*>* types, UTType* type) API_AVAILABLE(ios(14.0)) {
  if (type != nil && ![types containsObject:type]) {
    [types addObject:type];
  }
}

UTType* WildcardType(std::string_view content_type) API_AVAILABLE(ios(14.0)) {
  if (content_type == "text/*") {
    return UTTypeText;
  }
  if (content_type == "image/*") {
    return UTTypeImage;
  }
  if (content_type == "audio/*") {
    return UTTypeAudio;
  }
  if (content_type == "video/*") {
    return UTTypeMovie;
  }
  return UTTypeItem;
}

NSArray<UTType*>* ContentTypes(const FilePickerFilter& filter) API_AVAILABLE(ios(14.0)) {
  NSMutableArray<UTType*>* types = [NSMutableArray array];
  for (const std::string& extension : filter.extensions) {
    AppendType(types, [UTType typeWithFilenameExtension:MakeString(extension)]);
  }
  for (const std::string& content_type : filter.content_types) {
    if (content_type == "*/*") {
      return @[ UTTypeItem ];
    }
    if (content_type.ends_with("/*")) {
      AppendType(types, WildcardType(content_type));
    } else {
      AppendType(types, [UTType typeWithMIMEType:MakeString(content_type)]);
    }
  }
  return types.count == 0 ? @[ UTTypeItem ] : types;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

void AppendIdentifier(NSMutableArray<NSString*>* identifiers, NSString* identifier) {
  if (identifier != nil && ![identifiers containsObject:identifier]) {
    [identifiers addObject:identifier];
  }
}

NSString* LegacyWildcardIdentifier(std::string_view content_type) {
  if (content_type == "text/*") {
    return (__bridge NSString*)kUTTypeText;
  }
  if (content_type == "image/*") {
    return (__bridge NSString*)kUTTypeImage;
  }
  if (content_type == "audio/*") {
    return (__bridge NSString*)kUTTypeAudio;
  }
  if (content_type == "video/*") {
    return (__bridge NSString*)kUTTypeMovie;
  }
  return (__bridge NSString*)kUTTypeItem;
}

NSArray<NSString*>* LegacyTypeIdentifiers(const FilePickerFilter& filter) {
  NSMutableArray<NSString*>* identifiers = [NSMutableArray array];
  for (const std::string& extension : filter.extensions) {
    NSString* value = MakeString(extension);
    AppendIdentifier(
        identifiers,
        value == nil
            ? nil
            : CFBridgingRelease(
                  UTTypeCreatePreferredIdentifierForTag(kUTTagClassFilenameExtension, (__bridge CFStringRef)value, nil)
              )
    );
  }
  for (const std::string& content_type : filter.content_types) {
    if (content_type == "*/*") {
      return @[ (__bridge NSString*)kUTTypeItem ];
    }
    if (content_type.ends_with("/*")) {
      AppendIdentifier(identifiers, LegacyWildcardIdentifier(content_type));
      continue;
    }
    NSString* value = MakeString(content_type);
    AppendIdentifier(
        identifiers,
        value == nil ? nil
                     : CFBridgingRelease(
                           UTTypeCreatePreferredIdentifierForTag(kUTTagClassMIMEType, (__bridge CFStringRef)value, nil)
                       )
    );
  }
  return identifiers.count == 0 ? @[ (__bridge NSString*)kUTTypeItem ] : identifiers;
}

#pragma clang diagnostic pop

UIDocumentPickerViewController* OpenPicker(const FilePickerFilter& filter, bool multiple) {
  UIDocumentPickerViewController* picker = nil;
  if (@available(iOS 14.0, *)) {
    picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:ContentTypes(filter) asCopy:NO];
  } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    picker = [[UIDocumentPickerViewController alloc] initWithDocumentTypes:LegacyTypeIdentifiers(filter)
                                                                    inMode:UIDocumentPickerModeOpen];
#pragma clang diagnostic pop
  }
  picker.allowsMultipleSelection = multiple;
  return picker;
}

UIDocumentPickerViewController* ExportPicker(NSURL* url) {
  if (@available(iOS 14.0, *)) {
    return [[UIDocumentPickerViewController alloc] initForExportingURLs:@[ url ] asCopy:YES];
  }
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  return [[UIDocumentPickerViewController alloc] initWithURLs:@[ url ] inMode:UIDocumentPickerModeExportToService];
#pragma clang diagnostic pop
}

std::optional<std::string> ReferenceContentType(NSURL* url) {
  UTType* type = nil;
  if ([url getResourceValue:&type forKey:NSURLContentTypeKey error:nil] && type != nil) {
    std::string content_type = MakeString(type.preferredMIMEType);
    if (!content_type.empty()) { return content_type; }
  }
  return std::nullopt;
}

HuxerUIIOSExportPreparation* PrepareExport(const File& source, std::string_view suggested_name) {
  // The export picker copies an existing URL and uses its filename. Stage only when the requested
  // name differs, so changing the export name neither renames the source nor stages every file read.
  NSURL* source_url = FileURL(source);
  BOOL is_directory = NO;
  if (source_url == nil || ![NSFileManager.defaultManager fileExistsAtPath:source_url.path isDirectory:&is_directory] ||
      is_directory) {
    return nil;
  }

  HuxerUIIOSExportPreparation* preparation = [[HuxerUIIOSExportPreparation alloc] init];
  if (suggested_name.empty() || suggested_name == MakeString(source_url.lastPathComponent)) {
    preparation.URL = source_url;
    return preparation;
  }

  NSURL* temporary_root = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
  NSURL* directory =
      [temporary_root URLByAppendingPathComponent:[@"huxerui-picker-" stringByAppendingString:NSUUID.UUID.UUIDString]
                                      isDirectory:YES];
  NSError* error = nil;
  if (![NSFileManager.defaultManager createDirectoryAtURL:directory
                              withIntermediateDirectories:NO
                                               attributes:nil
                                                    error:&error]) {
    return nil;
  }
  NSURL* staged = [directory URLByAppendingPathComponent:MakeString(suggested_name) isDirectory:NO];
  if (![NSFileManager.defaultManager copyItemAtURL:source_url toURL:staged error:&error]) {
    [NSFileManager.defaultManager removeItemAtURL:directory error:nil];
    return nil;
  }
  preparation.URL = staged;
  preparation.cleanupDirectoryURL = directory;
  return preparation;
}

void CleanupExport(HuxerUIIOSExportPreparation* preparation) {
  __strong NSURL* directory = preparation.cleanupDirectoryURL;
  if (directory == nil) {
    return;
  }
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    @autoreleasepool {
      [NSFileManager.defaultManager removeItemAtURL:directory error:nil];
    }
  });
}

// The local file backend retains this owner beyond the picker and parent reference.
// Normal references balance security-scoped access; copied activation files instead own a temporary
// directory whose cleanup waits until the last reference or pending operation releases it.
class IosFileAccess final {
public:
  explicit IosFileAccess(NSURL* url, NSURL* cleanup = nil)
      : url_(url), cleanup_directory_(cleanup),
        accessing_(cleanup == nil && [url startAccessingSecurityScopedResource]) {}
  ~IosFileAccess() {
    if (accessing_) {
      [url_ stopAccessingSecurityScopedResource];
    }
    if (cleanup_directory_ != nil) {
      __strong NSURL* directory = cleanup_directory_;
      dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        @autoreleasepool {
          [NSFileManager.defaultManager removeItemAtURL:directory error:nil];
        }
      });
    }
  }

  bool HasScope() const noexcept { return accessing_; }

private:
  __strong NSURL* url_;
  __strong NSURL* cleanup_directory_;
  bool accessing_;
};

IoError FileAccessError(IoErrorCode code = IoErrorCode::Io) {
  return {code, "HuxerUI could not store or restore file access"};
}

IoResult<Bytes> MakeFileBookmark(NSURL* url, bool writable) {
  NSError* error = nil;
  NSData* data = [url bookmarkDataWithOptions:NSURLBookmarkCreationMinimalBookmark
               includingResourceValuesForKeys:nil
                                relativeToURL:nil
                                        error:&error];
  if (data.length == 0) {
    return IoResult<Bytes>(FileAccessError(FileErrorCodeFor(error)));
  }
  Bytes bookmark(data.length + 1);
  bookmark.front() = writable ? std::byte{1} : std::byte{0};
  std::memcpy(bookmark.data() + 1, data.bytes, data.length);
  return IoResult<Bytes>(std::move(bookmark));
}

FileReference MakeIosReference(NSURL* url, bool writable, std::shared_ptr<IosFileAccess> access) {
  auto bookmark = [url, writable, access] {
    if (!access->HasScope()) {
      return IoResult<Bytes>(FileAccessError(IoErrorCode::Unsupported));
    }
    return MakeFileBookmark(url, writable);
  };
  return MakeLocalFileReference(
      File(MakeString(url.path)), writable, ReferenceContentType(url),
      [access = std::move(access)](const File* reading, const File* writing, const std::function<void()>& operation) {
        HUXERUI_UNUSED(access);
        @autoreleasepool {
          // A coordinator belongs to this operation, while the grant owner is shared with descendants.
          // Coordinate both sides of a copy together without serializing unrelated operations here.
          NSFileCoordinator* coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
          NSError* error = nil;
          __block bool accessed = false;
          __block std::exception_ptr exception;
          void (^accessor)(NSURL*, NSURL*) = ^(NSURL* read_url, NSURL* write_url) {
            try {
              // Keep the coordinated URLs consistent with the existing local path/anchor. Capture C++
              // failures inside the accessor and rethrow after coordination returns to the file worker.
              if ((reading &&
                   ![read_url.URLByResolvingSymlinksInPath isEqual:FileURL(*reading).URLByResolvingSymlinksInPath]) ||
                  (writing &&
                   ![write_url.URLByResolvingSymlinksInPath isEqual:FileURL(*writing).URLByResolvingSymlinksInPath])) {
                throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
              }
              operation();
              accessed = true;
            } catch (...) {
              exception = std::current_exception();
            }
          };
          if (reading && writing) {
            [coordinator coordinateReadingItemAtURL:FileURL(*reading)
                                            options:0
                                   writingItemAtURL:FileURL(*writing)
                                            options:0
                                              error:&error
                                         byAccessor:accessor];
          } else if (writing) {
            [coordinator coordinateWritingItemAtURL:FileURL(*writing)
                                            options:0
                                              error:&error
                                         byAccessor:^(NSURL* url) {
                                           accessor(nil, url);
                                         }];
          } else {
            [coordinator coordinateReadingItemAtURL:FileURL(*reading)
                                            options:0
                                              error:&error
                                         byAccessor:^(NSURL* url) {
                                           accessor(url, nil);
                                         }];
          }
          if (exception) {
            std::rethrow_exception(exception);
          }
          if (!accessed || error) {
            throw std::system_error(std::make_error_code(FileErrorCodeFor(error) == IoErrorCode::PermissionDenied
                                                             ? std::errc::permission_denied
                                                             : std::errc::io_error));
          }
        }
      }, std::move(bookmark));
}

IoResult<FileReference> OpenBookmarkedReference(NSURL* url, bool writable) {
  try {
    auto access = std::make_shared<IosFileAccess>(url);
    if (!access->HasScope()) {
      return IoResult<FileReference>(FileAccessError(IoErrorCode::PermissionDenied));
    }
    NSNumber* readable = nil;
    NSError* error = nil;
    if (![url getResourceValue:&readable forKey:NSURLIsReadableKey error:&error]) {
      return IoResult<FileReference>(FileAccessError(FileErrorCodeFor(error)));
    }
    if (!readable.boolValue) {
      return IoResult<FileReference>(FileAccessError(IoErrorCode::PermissionDenied));
    }
    return IoResult<FileReference>(MakeIosReference(url, writable, std::move(access)));
  } catch (const ReferenceFailure& failure) {
    return IoResult<FileReference>(FileAccessError(failure.code));
  } catch (const std::system_error& failure) {
    return IoResult<FileReference>(OperationError("restore file access", failure.code()));
  }
}

// A single atomic property list keeps keys as data and avoids filesystem aliases between keys, including on
// case-insensitive volumes. Workers serialize the read/modify/write so a refresh cannot replace a new record.
class IosFileAccessStore final : public FileAccessStore {
public:
  explicit IosFileAccessStore(const File& directory) : file_(directory.Child("file-access.plist")) {}

  Task<IoResult<void>> Remember(std::string key, std::shared_ptr<FileReferenceBackend> reference) override {
    return RunWorker([file = file_, key = std::move(key), reference = std::move(reference)]() -> IoResult<void> {
      @autoreleasepool {
        auto bookmark = reference->MakeBookmark();
        if (!bookmark.Succeeded()) {
          return IoResult<void>(std::move(bookmark).Error());
        }
        std::scoped_lock lock(records_mutex_);
        NSMutableDictionary* records = ReadRecords(file);
        if (!records) {
          return IoResult<void>(FileAccessError());
        }
        records[MakeString(key)] = Data(bookmark.Value());
        return WriteRecords(file, records);
      }
    });
  }

  Task<IoResult<FileReference>> Restore(std::string key) override {
    return RunWorker([file = file_, key = std::move(key)]() -> IoResult<FileReference> {
      @autoreleasepool {
        std::scoped_lock lock(records_mutex_);
        NSMutableDictionary* records = ReadRecords(file);
        if (!records) {
          return IoResult<FileReference>(FileAccessError());
        }
        NSString* name = MakeString(key);
        id value = records[name];
        if (!value) {
          return IoResult<FileReference>(FileAccessError(IoErrorCode::NotFound));
        }
        if (![value isKindOfClass:NSData.class] || [value length] < 2) {
          return IoResult<FileReference>(FileAccessError());
        }
        NSData* record = value;
        const auto* bytes = static_cast<const std::byte*>(record.bytes);
        if (*bytes != std::byte{0} && *bytes != std::byte{1}) {
          return IoResult<FileReference>(FileAccessError());
        }
        BOOL stale = NO;
        NSError* error = nil;
        NSData* bookmark = [NSData dataWithBytes:bytes + 1 length:record.length - 1];
        const auto options = NSURLBookmarkResolutionWithoutUI;
        NSURL* url = [NSURL URLByResolvingBookmarkData:bookmark
                                               options:options
                                         relativeToURL:nil
                                   bookmarkDataIsStale:&stale
                                                 error:&error];
        if (!url) {
          return IoResult<FileReference>(FileAccessError(FileErrorCodeFor(error)));
        }
        auto restored = OpenBookmarkedReference(url, *bytes == std::byte{1});
        if (stale && restored.Succeeded()) {
          auto refreshed = FileReferenceBackend::Of(restored.Value())->MakeBookmark();
          if (refreshed.Succeeded()) {
            records[name] = Data(refreshed.Value());
            HUXERUI_DISCARD(WriteRecords(file, records));
          }
        }
        return restored;
      }
    });
  }

  Task<IoResult<void>> Forget(std::string key) override {
    return RunWorker([file = file_, key = std::move(key)]() -> IoResult<void> {
      @autoreleasepool {
        std::scoped_lock lock(records_mutex_);
        NSMutableDictionary* records = ReadRecords(file);
        if (!records) {
          return IoResult<void>(FileAccessError());
        }
        NSString* name = MakeString(key);
        if (!records[name]) {
          return IoResult<void>::Success();
        }
        [records removeObjectForKey:name];
        return WriteRecords(file, records);
      }
    });
  }

private:
  static NSData* Data(const Bytes& bytes) {
    return [NSData dataWithBytes:bytes.data() length:bytes.size()];
  }

  static NSMutableDictionary* ReadRecords(const File& file) {
    NSError* error = nil;
    NSData* data = [NSData dataWithContentsOfURL:FileURL(file) options:0 error:&error];
    if (!data) {
      if ([error.domain isEqualToString:NSCocoaErrorDomain] && error.code == NSFileReadNoSuchFileError) {
        return [NSMutableDictionary dictionary];
      }
      return nil;
    }
    id records = [NSPropertyListSerialization propertyListWithData:data options:NSPropertyListMutableContainers
                                                            format:nullptr error:nil];
    return [records isKindOfClass:NSMutableDictionary.class] ? records : nil;
  }

  static IoResult<void> WriteRecords(const File& file, NSMutableDictionary* records) {
    NSData* data = [NSPropertyListSerialization dataWithPropertyList:records format:NSPropertyListBinaryFormat_v1_0
                                                             options:0 error:nil];
    if ([data writeToURL:FileURL(file) options:NSDataWritingAtomic error:nil]) {
      return IoResult<void>::Success();
    }
    return IoResult<void>(FileAccessError());
  }

  inline static std::mutex records_mutex_;
  File file_;
};

// Picker state stays on the main queue; worker preparation returns there before touching the operation.
class IosOpenPickerOperation final : public std::enable_shared_from_this<IosOpenPickerOperation> {
public:
  explicit IosOpenPickerOperation(FilePickerOpenCompletion completion) : completion_(std::move(completion)) {}

  void Start(FilePickerFilter filter, bool multiple, HUXPresentationCoordinator* coordinator, bool directory = false,
             bool writable = true) {
    writable_ = writable;
    auto self = shared_from_this();
    presentation_ = [coordinator enqueueWithStart:^id<HUXPlatformCancellation>(UIViewController* presenter,
                                                                             void (^finished)(void)) {
      self->presentation_finished_ = finished;
      self->Present(filter, multiple, presenter, directory);
      if (self->finished_) return nil;
      HuxerUIIOSPickerCancellation* cancellation = [HuxerUIIOSPickerCancellation new];
      cancellation.action = ^{ self->Complete({}); };
      return cancellation;
    } failure:^(NSError*) { self->Complete({}); }];
  }

  void Cancel() noexcept {
    Complete({});
  }

private:
  void Present(const FilePickerFilter& filter, bool multiple, UIViewController* presenter, bool directory) {
    UIDocumentPickerViewController* picker =
        directory ? [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeFolder ] asCopy:NO]
                  : OpenPicker(filter, multiple);
    if (directory) {
      picker.allowsMultipleSelection = NO;
    }
    if (picker == nil) {
      Complete({});
      return;
    }
    HuxerUIIOSDocumentPickerDelegate* delegate = [[HuxerUIIOSDocumentPickerDelegate alloc] init];
    std::weak_ptr<IosOpenPickerOperation> weak = shared_from_this();
    delegate.selection = ^(NSArray<NSURL*>* urls) {
      if (auto operation = weak.lock()) {
        operation->Selected(urls);
      }
    };
    delegate.cancellation = ^{
      if (auto operation = weak.lock()) {
        operation->Complete({});
      }
    };
    picker.delegate = delegate;
    picker_ = picker;
    delegate_ = delegate;
    [presenter presentViewController:picker animated:YES completion:nil];
    picker.presentationController.delegate = delegate;
  }

  void Selected(NSArray<NSURL*>* urls) noexcept {
    // NSURL retention crosses the worker hop. Metadata and anchor creation can block, whereas picker
    // dismissal and completion must return to the main queue even if cancellation races this work.
    auto self = shared_from_this();
    const bool writable = writable_;
    try {
      EnqueueFileOperation([self, urls, writable] {
        @autoreleasepool {
          std::vector<FileReference> references;
          try {
            for (NSURL* url in urls) {
              references.push_back(MakeIosFileReference(url, writable));
            }
          } catch (...) {
            references.clear();
          }
          dispatch_async(dispatch_get_main_queue(), ^{
            self->Complete(std::move(references));
          });
        }
      });
    } catch (...) {
      Complete({});
    }
  }

  void Complete(std::vector<FileReference> references) noexcept {
    if (finished_) return;
    finished_ = true;
    [presentation_ cancel];
    presentation_ = nil;
    auto finished = presentation_finished_;
    presentation_finished_ = nil;
    auto delegate = delegate_;
    auto picker = picker_;
    picker_ = nil;
    delegate_ = nil;
    DismissIosFilePicker(picker, [completion = std::move(completion_), references = std::move(references),
                           finished, delegate]() mutable {
      HUXERUI_UNUSED(delegate);
      if (finished != nil) finished();
      if (completion) completion(std::move(references));
    });
  }

  __strong id<HUXPlatformCancellation> presentation_ = nil;
  void (^presentation_finished_)(void) = nil;
  __strong UIDocumentPickerViewController* picker_ = nil;
  __strong HuxerUIIOSDocumentPickerDelegate* delegate_ = nil;
  FilePickerOpenCompletion completion_;
  bool writable_ = true;
  bool finished_ = false;
};

class IosSavePickerOperation final : public std::enable_shared_from_this<IosSavePickerOperation> {
public:
  explicit IosSavePickerOperation(FilePickerSaveCompletion completion) : completion_(std::move(completion)) {}

  void Start(File source, SaveFileOptions options, HUXPresentationCoordinator* coordinator) {
    if (coordinator == nil) {
      Complete({});
      return;
    }
    std::weak_ptr<IosSavePickerOperation> weak = shared_from_this();
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
      @autoreleasepool {
        HuxerUIIOSExportPreparation* preparation = PrepareExport(source, options.suggested_name);
        dispatch_async(dispatch_get_main_queue(), ^{
          if (auto operation = weak.lock()) {
            operation->Enqueue(preparation, coordinator);
          } else {
            CleanupExport(preparation);
          }
        });
      }
    });
  }

  void Cancel() noexcept {
    Complete({});
  }

private:
  void Enqueue(HuxerUIIOSExportPreparation* preparation, HUXPresentationCoordinator* coordinator) {
    if (finished_ || preparation == nil) {
      CleanupExport(preparation);
      Complete({});
      return;
    }
    preparation_ = preparation;
    auto self = shared_from_this();
    presentation_ = [coordinator enqueueWithStart:^id<HUXPlatformCancellation>(UIViewController* presenter,
                                                                             void (^finished)(void)) {
      self->presentation_finished_ = finished;
      self->Present(presenter);
      if (self->finished_) return nil;
      HuxerUIIOSPickerCancellation* cancellation = [HuxerUIIOSPickerCancellation new];
      cancellation.action = ^{ self->Complete({}); };
      return cancellation;
    } failure:^(NSError*) { self->Complete({}); }];
  }

  void Present(UIViewController* presenter) {
    UIDocumentPickerViewController* picker = ExportPicker(preparation_.URL);
    if (picker == nil) {
      Complete({});
      return;
    }
    HuxerUIIOSDocumentPickerDelegate* delegate = [[HuxerUIIOSDocumentPickerDelegate alloc] init];
    std::weak_ptr<IosSavePickerOperation> weak = shared_from_this();
    delegate.selection = ^(NSArray<NSURL*>* urls) {
      if (auto operation = weak.lock()) {
        operation->Selected(urls.firstObject);
      }
    };
    delegate.cancellation = ^{
      if (auto operation = weak.lock()) {
        operation->Complete({});
      }
    };
    picker.delegate = delegate;
    picker_ = picker;
    delegate_ = delegate;
    [presenter presentViewController:picker animated:YES completion:nil];
    picker.presentationController.delegate = delegate;
  }

  void Selected(NSURL* destination) {
    if (destination == nil) {
      Complete({});
      return;
    }
    // An export URL can merely confirm the copy. Never return the temporary staging file.
    if (!destination.isFileURL || [destination isEqual:preparation_.URL]) {
      Complete({.saved = true});
      return;
    }
    auto self = shared_from_this();
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
      @autoreleasepool {
        SaveFileResult result{.saved = true};
        try {
          auto access = std::make_shared<IosFileAccess>(destination);
          if (access->HasScope() || [NSFileManager.defaultManager isReadableFileAtPath:destination.path]) {
            result.destination = MakeIosReference(destination, true, std::move(access));
          }
        } catch (...) {
          // The export already succeeded even if the provider denies further access.
        }
        dispatch_async(dispatch_get_main_queue(), ^{ self->Complete(result); });
      }
    });
  }

  void Complete(SaveFileResult result) noexcept {
    if (finished_) return;
    finished_ = true;
    [presentation_ cancel];
    presentation_ = nil;
    auto finished = presentation_finished_;
    presentation_finished_ = nil;
    auto delegate = delegate_;
    auto picker = picker_;
    auto preparation = preparation_;
    picker_ = nil;
    delegate_ = nil;
    preparation_ = nil;
    DismissIosFilePicker(picker, [completion = std::move(completion_), preparation, result = std::move(result),
                                  finished, delegate]() mutable {
      HUXERUI_UNUSED(delegate);
      if (finished != nil) finished();
      CleanupExport(preparation);
      if (completion) completion(std::move(result));
    });
  }

  __strong id<HUXPlatformCancellation> presentation_ = nil;
  void (^presentation_finished_)(void) = nil;
  __strong UIDocumentPickerViewController* picker_ = nil;
  __strong HuxerUIIOSDocumentPickerDelegate* delegate_ = nil;
  __strong HuxerUIIOSExportPreparation* preparation_ = nil;
  FilePickerSaveCompletion completion_;
  bool finished_ = false;
};

class IosFilePickerTransport final : public FilePickerTransport {
public:
  explicit IosFilePickerTransport(HUXPresentationCoordinator* coordinator) : coordinator_(coordinator) {}

  bool CanOpenFiles() const noexcept override {
    return true;
  }

  bool CanSaveFiles() const noexcept override {
    return true;
  }

  bool CanOpenDirectories(bool) const noexcept override {
    return true;
  }

  std::function<void()> OpenDirectory(bool writable, FilePickerOpenCompletion completion) override {
    auto operation = std::make_shared<IosOpenPickerOperation>(std::move(completion));
    operation->Start({}, false, coordinator_, true, writable);
    return [operation] { operation->Cancel(); };
  }

  std::function<void()>
  OpenFiles(FilePickerFilter filter, bool multiple, FilePickerOpenCompletion completion) override {
    auto operation = std::make_shared<IosOpenPickerOperation>(std::move(completion));
    operation->Start(std::move(filter), multiple, coordinator_);
    return [operation] { operation->Cancel(); };
  }

  std::function<void()> SaveFile(File source, SaveFileOptions options, FilePickerSaveCompletion completion) override {
    auto operation = std::make_shared<IosSavePickerOperation>(std::move(completion));
    operation->Start(std::move(source), std::move(options), coordinator_);
    return [operation] { operation->Cancel(); };
  }

private:
  __strong HUXPresentationCoordinator* coordinator_;
};

} // namespace

std::shared_ptr<FileAccessStore> CreateIosFileAccessStore(const AppDirectories& directories) {
  return std::make_shared<IosFileAccessStore>(directories.data_directory);
}

FileReference MakeIosFileReference(NSURL* url, bool writable) {
  if (url == nil || !url.isFileURL) {
    throw std::logic_error("HuxerUI iOS file reference requires a file URL");
  }
  return MakeIosReference(url, writable, std::make_shared<IosFileAccess>(url));
}

FileReference MakeCopiedIosFileReference(NSURL* url, NSError** error) {
  if (error != nullptr) { *error = nil; }
  if (url == nil || !url.isFileURL) {
    throw std::invalid_argument("HuxerUI copied iOS file reference requires a file URL");
  }

  IosFileAccess access(url);
  __strong NSURL* directory = nil;
  try {
    // Capture source metadata before copying; the private storage name is not display metadata.
    NSString* name = url.lastPathComponent;
    const auto content_type = ReferenceContentType(url);
    NSURL* temporary_root = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
    NSString* directory_name = [@"huxerui-activation-" stringByAppendingString:NSUUID.UUID.UUIDString];
    directory = [temporary_root URLByAppendingPathComponent:directory_name isDirectory:YES];
    const bool directory_created =
        [NSFileManager.defaultManager createDirectoryAtURL:directory
                               withIntermediateDirectories:NO
                                                attributes:nil
                                                     error:error];
    NSURL* copied_url = [directory URLByAppendingPathComponent:name.length == 0 ? @"content" : name isDirectory:NO];
    if (!directory_created || !CopyCoordinatedFile(url, copied_url, error)) {
      throw std::runtime_error("HuxerUI could not copy the iOS file reference");
    }

    // Only the source needs coordination. The private copy can be mapped until its last reader lets go.
    auto reference = MakeLocalFileReference(File(MakeString(copied_url.path)), false, {}, {}, {},
                                            std::make_shared<IosFileAccess>(copied_url, directory));
    return MakeFileReference(
        {.name = MakeString(name), .size = reference.Size(), .content_type = content_type},
        FileReferenceBackend::Of(reference));
  } catch (...) {
    if (directory != nil) {
      [NSFileManager.defaultManager removeItemAtURL:directory error:nil];
    }
    throw;
  }
}

void DismissIosFilePicker(UIDocumentPickerViewController* picker, std::function<void()> completion) {
  // Each phase consumes its continuation before advancing, so duplicate or late UIKit callbacks cannot
  // start another dismissal or release the presentation slot more than once.
  auto continuation = std::make_shared<std::function<void()>>(std::move(completion));
  id<UIViewControllerTransitionCoordinator> transition = picker.transitionCoordinator;
  if ((picker.isBeingPresented || picker.isBeingDismissed) && transition != nil) {
    // The return value describes animation admission; even NO can still deliver this completion.
    [transition animateAlongsideTransition:nil completion:^(id<UIViewControllerTransitionCoordinatorContext>) {
      if (auto next = std::exchange(*continuation, {})) {
        DismissIosFilePicker(picker, std::move(next));
      }
    }];
    return;
  }
  auto finished = ^{
    if (auto complete = std::exchange(*continuation, {})) complete();
  };
  if (picker == nil || picker.presentingViewController == nil) {
    finished();
    return;
  }
  [picker dismissViewControllerAnimated:YES completion:finished];
}

std::shared_ptr<FilePickerTransport> CreateIosFilePickerTransport(HUXPresentationCoordinator* coordinator) {
  return std::make_shared<IosFilePickerTransport>(coordinator);
}

} // namespace huxerui::detail
