#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreServices/CoreServices.h>
#import <ImageIO/ImageIO.h>
#import <QuartzCore/CADisplayLink.h>
#import <UserNotifications/UserNotifications.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <dispatch/dispatch.h>
#import <mach-o/dyld.h>
#import <mach/mach.h>
#import <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/gesture.h>
#include <huxerui/macos/platform_registry.h>

#include "appkit_accessibility.h"
#include "appkit_platform_view.h"
#include "appkit_renderer.h"
#include "appkit_system_tray.h"
#include "appkit_text_input.h"
#include "appkit_window_chrome.h"
#include "macos_application_internal.h"
#include "macos_file_internal.h"
#include "macos_http_internal.h"
#include "application/application_internal.h"
#include "application/platform_frame_internal.h"
#include "application/single_instance_internal.h"
#include "resources/resource_internal.h"
#include "runtime/gesture_internal.h"
#include "text/text_internal.h"
#include "application/window_internal.h"
#include "runtime/mounted_node_internal.h"
#include "graphics/paint_internal.h"
#include "internal_access.h"
#include "macros_internal.h"

namespace huxerui::detail {
class MacUiWindow;
class MacRuntime;
}

namespace {

double TimevalSeconds(const timeval& value) noexcept {
  return static_cast<double>(value.tv_sec) + static_cast<double>(value.tv_usec) / 1'000'000.0;
}

huxerui::PointerButton MacPointerButton(NSInteger button_number) noexcept {
  switch (button_number) {
  case 0:
    return huxerui::PointerButton::Primary;
  case 1:
    return huxerui::PointerButton::Secondary;
  case 2:
    return huxerui::PointerButton::Middle;
  case 3:
    return huxerui::PointerButton::Back;
  case 4:
    return huxerui::PointerButton::Forward;
  default:
    return huxerui::PointerButton::None;
  }
}

huxerui::PointerButton MacPressedButtons(NSUInteger mask) noexcept {
  huxerui::PointerButton buttons = huxerui::PointerButton::None;
  for (NSInteger index = 0; index < 5; ++index) {
    if ((mask & (static_cast<NSUInteger>(1) << index)) != 0) {
      buttons |= MacPointerButton(index);
    }
  }
  return buttons;
}

NSCursor* MacPointerCursor(huxerui::PointerCursorKind kind) {
  switch (kind) {
  case huxerui::PointerCursorKind::Default:
    return NSCursor.arrowCursor;
  case huxerui::PointerCursorKind::Text:
    return NSCursor.IBeamCursor;
  case huxerui::PointerCursorKind::Hand:
    return NSCursor.pointingHandCursor;
  case huxerui::PointerCursorKind::Crosshair:
    return NSCursor.crosshairCursor;
  case huxerui::PointerCursorKind::Move:
  case huxerui::PointerCursorKind::Grab:
    return NSCursor.openHandCursor;
  case huxerui::PointerCursorKind::Grabbing:
    return NSCursor.closedHandCursor;
  case huxerui::PointerCursorKind::ResizeHorizontal:
    return NSCursor.resizeLeftRightCursor;
  case huxerui::PointerCursorKind::ResizeVertical:
    return NSCursor.resizeUpDownCursor;
  case huxerui::PointerCursorKind::ResizeNorthEastSouthWest:
  case huxerui::PointerCursorKind::ResizeNorthWestSouthEast:
    return NSCursor.crosshairCursor;
  case huxerui::PointerCursorKind::NotAllowed:
    return NSCursor.operationNotAllowedCursor;
  case huxerui::PointerCursorKind::Wait:
    return NSCursor.arrowCursor;
  }
  return NSCursor.arrowCursor;
}

} // namespace

@interface HuxerUIFilePromise : NSObject <NSFilePromiseProviderDelegate> {
@public
  NSString* name;
  std::shared_ptr<huxerui::detail::FilePromiseWriter> writer;
}
@end

@implementation HuxerUIFilePromise

- (NSString*)filePromiseProvider:(NSFilePromiseProvider*)provider fileNameForType:(NSString*)type {
  HUXERUI_UNUSED(provider);
  HUXERUI_UNUSED(type);
  return name;
}

- (void)filePromiseProvider:(NSFilePromiseProvider*)provider writePromiseToURL:(NSURL*)url
          completionHandler:(void (^)(NSError*))completion {
  HUXERUI_UNUSED(provider);
  NSError* failure = [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:nil];
  try {
    if (!url.isFileURL || !url.path.UTF8String) {
      completion(failure);
      return;
    }
    writer->Request([completion, failure](std::optional<huxerui::File> file) {
      completion(file ? nil : failure);
    }, huxerui::File(url.path.UTF8String));
  } catch (...) {
    completion(failure);
  }
}

@end

@interface HuxerUIWindow : NSWindow
@end

@interface HuxerUINonActivatingPanel : NSPanel
@end

@interface HuxerUIView : NSView <NSDraggingSource> {
@public
  huxerui::detail::MacUiWindow* huxeruiWindow;
  NSPoint huxeruiPointerPosition;
  NSTrackingArea* huxeruiTrackingArea;
  std::uint8_t huxeruiModifierKeys;
  __strong NSCursor* huxeruiPointerCursor;
  std::uint64_t huxeruiExternalDropSession;
  BOOL huxeruiExternalDropHover;
  __strong NSEvent* huxeruiDragPress;
  std::shared_ptr<huxerui::detail::WindowDrag> huxeruiOutgoingDrag;
  std::shared_ptr<huxerui::detail::WindowDrag> huxeruiIncomingDrag;
  BOOL huxeruiMagnifyActive;
  BOOL huxeruiRotateActive;
  BOOL huxeruiTransformConsumed;
  NSPoint huxeruiTransformPosition;
}
- (void)sendPointerEvent:(NSEvent*)event type:(huxerui::PointerEventType)type;

- (BOOL)sendKeyEvent:(NSEvent*)event type:(huxerui::KeyEventType)type;

- (void)resourceConfigurationDidChange:(NSNotification*)notification;

- (void)cancelPointer;

- (void)cancelTrackpadTransform;

- (void)setHuxerUIPointerCursor:(NSCursor*)cursor;

- (void)commitHuxerUIFrame;
@end

@interface HuxerUIWindowDelegate : NSObject <NSWindowDelegate> {
@public
  huxerui::detail::MacUiWindow* huxeruiWindow;
}
@end

@interface HuxerUIApplicationDelegate : NSObject <NSApplicationDelegate, UNUserNotificationCenterDelegate> {
@public
  huxerui::detail::MacRuntime* huxeruiApplicationRuntime;
}
- (void)resourceConfigurationDidChange:(NSNotification*)notification;

- (void)screenParametersDidChange:(NSNotification*)notification;
@end

@interface HuxerUIAppKitMenuItem : NSMenuItem <NSMenuItemValidation> {
@public
  std::function<bool()> enabledCommand;
  std::function<void()> invokeCommand;
}
- (void)activate:(id)sender;
@end

@implementation HuxerUIAppKitMenuItem
- (BOOL)validateMenuItem:(NSMenuItem*)item {
  return item == self && enabledCommand && enabledCommand();
}

- (void)activate:(id)sender {
  NSEvent* event = NSApp.currentEvent;
  if (event.type == NSEventTypeKeyDown && event.isARepeat) return;
  if (sender == self && [self validateMenuItem:self] && invokeCommand) {
    // The command can close its window and replace the menu being tracked by AppKit.
    const auto invoke = invokeCommand;
    invoke();
  }
}
@end

@interface HuxerUIFrameScheduler : NSObject
- (instancetype)initWithView:(HuxerUIView*)view;

- (void)requestFrameAfter:(double)delaySeconds;

- (void)shutdown;
@end

@interface HuxerUIFrameScheduler ()
- (void)armForGeneration:(NSUInteger)generation;

- (void)display;
@end

@implementation HuxerUIFrameScheduler {
  __weak HuxerUIView* _view;
  __strong CADisplayLink* _displayLink API_AVAILABLE(macos(14.0));
  NSUInteger _generation;
}

- (instancetype)initWithView:(HuxerUIView*)view {
  self = [super init];
  if (self == nil) {
    return nil;
  }

  _view = view;
  if (@available(macOS 14.0, *)) {
    _displayLink = [view displayLinkWithTarget:self selector:@selector(displayLinkDidFire:)];
    _displayLink.paused = YES;
    [_displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
  }
  return self;
}

- (void)requestFrameAfter:(double)delaySeconds {
  const NSUInteger generation = ++_generation;
  if (delaySeconds > 0.0) {
    const auto nanoseconds = static_cast<std::int64_t>(delaySeconds * static_cast<double>(NSEC_PER_SEC));
    __weak HuxerUIFrameScheduler* scheduler = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, nanoseconds), dispatch_get_main_queue(), ^{
      HuxerUIFrameScheduler* strongScheduler = scheduler;
      if (strongScheduler != nil && strongScheduler->_generation == generation) {
        [strongScheduler armForGeneration:generation];
      }
    });
    return;
  }
  [self armForGeneration:generation];
}

- (void)armForGeneration:(NSUInteger)generation {
  if (_generation != generation) {
    return;
  }
  if (@available(macOS 14.0, *)) {
    if (_displayLink != nil) {
      _displayLink.paused = NO;
      return;
    }
  }

  __weak HuxerUIFrameScheduler* scheduler = self;
  dispatch_async(dispatch_get_main_queue(), ^{
    HuxerUIFrameScheduler* strongScheduler = scheduler;
    if (strongScheduler != nil && strongScheduler->_generation == generation) {
      [strongScheduler display];
    }
  });
}

- (void)displayLinkDidFire:(CADisplayLink*)displayLink API_AVAILABLE(macos(14.0)) {
  displayLink.paused = YES;
  [self display];
}

- (void)display {
  HuxerUIView* view = _view;
  if (view != nil && view.window != nil) {
    [view commitHuxerUIFrame];
  }
}

- (void)shutdown {
  ++_generation;
  if (@available(macOS 14.0, *)) {
    [_displayLink invalidate];
    _displayLink = nil;
  }
  _view = nil;
}

@end

namespace huxerui::detail {

namespace {

NSString* MacTransferString(std::string_view text) {
  return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
}

NSPasteboardItem* MacTransferItem(const TransferItem& content) {
  NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
  if (content.text) {
    NSString* text = MacTransferString(*content.text);
    if (!text || ![item setString:text forType:NSPasteboardTypeString]) return nil;
  }
  if (content.html) {
    NSString* html = MacTransferString(*content.html);
    if (!html || ![item setString:html forType:NSPasteboardTypeHTML]) return nil;
  }
  if (content.uri && ![item setString:MacTransferString(content.uri->ToString()) forType:NSPasteboardTypeURL]) {
    return nil;
  }
  if (content.image) {
    const auto bytes = content.image->EncodedBytes();
    NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
    NSPasteboardType type = content.image->Format() == ImageFormat::Png ? NSPasteboardTypePNG : @"public.jpeg";
    if (!data || ![item setData:data forType:type]) return nil;
  }
  for (const auto& [mime, bytes] : content.custom_formats) {
    NSString* type = MacTransferString(TransferTypeIdentifier(mime));
    NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
    if (!type || !data || ![item setData:data forType:type]) return nil;
  }
  return item;
}

bool WriteMacClipboardItem(NSPasteboard* pasteboard, const TransferItem& content) {
  NSPasteboardItem* item = MacTransferItem(content);
  if (!pasteboard || !item) return false;
  [pasteboard clearContents];
  return [pasteboard writeObjects:@[item]] == YES;
}

bool WriteMacClipboardFiles(NSPasteboard* pasteboard, const ClipboardFiles& content) {
  if (!pasteboard) return false;
  const auto files = ClipboardFilePaths(content);
  if (!files) return false;
  NSMutableArray<NSURL*>* urls = [NSMutableArray arrayWithCapacity:files->size()];
  for (const auto& file : *files) {
    NSString* path = MacTransferString(file.Path());
    if (!path) return false;
    [urls addObject:[NSURL fileURLWithPath:path]];
  }
  [pasteboard clearContents];
  return [pasteboard writeObjects:urls] == YES;
}

using MacClipboardFiles = std::vector<FileReference>;

IoResult<MacClipboardFiles> ReadMacClipboardFiles(NSPasteboard* pasteboard) {
  if (!pasteboard) return TransferFailure<MacClipboardFiles>(IoErrorCode::Unsupported);
  const NSInteger revision = pasteboard.changeCount;
  std::size_t expected = 0;
  for (NSPasteboardItem* item in pasteboard.pasteboardItems) {
    if ([item.types containsObject:NSPasteboardTypeFileURL]) ++expected;
  }
  if (expected == 0) return TransferFailure<MacClipboardFiles>(IoErrorCode::NotFound);
  if (expected > clipboard_max_files) return TransferFailure<MacClipboardFiles>(IoErrorCode::TooLarge);
  NSArray<NSURL*>* urls = [pasteboard readObjectsForClasses:@[NSURL.class]
                                                  options:@{NSPasteboardURLReadingFileURLsOnlyKey: @YES}];
  if (pasteboard.changeCount != revision) return IoResult<MacClipboardFiles>::Failure(ClipboardChangedError());
  if (urls.count != expected) return TransferFailure<MacClipboardFiles>(IoErrorCode::Io);
  MacClipboardFiles files;
  files.reserve(urls.count);
  try {
    for (NSURL* url in urls) {
      auto file = MakeMacFileReference(url, false);
      if (file.Type() != FileType::File && file.Type() != FileType::Directory) {
        return TransferFailure<MacClipboardFiles>(IoErrorCode::Unsupported);
      }
      files.push_back(std::move(file));
    }
  } catch (const std::exception&) {
    return TransferFailure<MacClipboardFiles>(IoErrorCode::Io);
  }
  return IoResult<MacClipboardFiles>::Success(std::move(files));
}

Bytes MacTransferBytes(NSData* data) {
  Bytes bytes(data.length);
  if (!bytes.empty()) std::memcpy(bytes.data(), data.bytes, bytes.size());
  return bytes;
}

Task<IoResult<ImageAsset>> DecodeMacTransferImageAsync(Bytes bytes) {
  co_return co_await RunWorker([bytes = std::move(bytes)] {
    @autoreleasepool {
      NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
      CGImageSourceRef source = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr);
      if (!source) return TransferFailure<ImageAsset>(IoErrorCode::InvalidEncoding);
      NSDictionary* properties = CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
      const auto width = [properties[(__bridge NSString*)kCGImagePropertyPixelWidth] unsignedLongLongValue];
      const auto height = [properties[(__bridge NSString*)kCGImagePropertyPixelHeight] unsignedLongLongValue];
      CGImageRef image = TransferImageSizeAllowed(width, height)
          ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
      CFRelease(source);
      if (!image) {
        return TransferFailure<ImageAsset>(width && height ? IoErrorCode::TooLarge : IoErrorCode::InvalidEncoding);
      }
      NSMutableData* png = [NSMutableData data];
      CGImageDestinationRef destination =
          CGImageDestinationCreateWithData((__bridge CFMutableDataRef)png, CFSTR("public.png"), 1, nullptr);
      if (!destination) {
        CGImageRelease(image);
        return TransferFailure<ImageAsset>(IoErrorCode::Io);
      }
      CGImageDestinationAddImage(destination, image, nullptr);
      const bool written = CGImageDestinationFinalize(destination);
      CFRelease(destination);
      CGImageRelease(image);
      if (!written) return TransferFailure<ImageAsset>(IoErrorCode::Io);
      if (png.length > transfer_max_image_bytes) return TransferFailure<ImageAsset>(IoErrorCode::TooLarge);
      return TransferImage(MacTransferBytes(png));
    }
  });
}

IoResult<std::string> ReadMacTransferString(NSPasteboardItem* item, NSPasteboardType type) {
  NSString* value = [item stringForType:type];
  if (!value) return TransferFailure<std::string>(IoErrorCode::Io);
  const auto length = [value lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
  if (length > transfer_max_text_bytes) return TransferFailure<std::string>(IoErrorCode::TooLarge);
  const char* utf8 = value.UTF8String;
  if (!utf8) return TransferFailure<std::string>(IoErrorCode::InvalidEncoding);
  return IoResult<std::string>::Success(std::string(utf8, length));
}

NSPasteboardType MacImageType(NSPasteboardItem* item) {
  return [item availableTypeFromArray:@[NSPasteboardTypePNG, @"public.jpeg", NSPasteboardTypeTIFF]];
}

bool MacItemMatches(NSPasteboardItem* item, const TransferFormats& formats) {
  return (formats.text && [item.types containsObject:NSPasteboardTypeString]) ||
         (formats.html && [item.types containsObject:NSPasteboardTypeHTML]) ||
         (formats.uri && [item.types containsObject:NSPasteboardTypeURL]) ||
         (formats.image && MacImageType(item)) || std::ranges::any_of(formats.custom_mime_types, [&](const auto& mime) {
           return [item.types containsObject:MacTransferString(TransferTypeIdentifier(mime))];
         });
}

Task<IoResult<TransferItem>> ReadMacTransferItem(NSPasteboardItem* source, const TransferFormats& options) {
  TransferItemRead item;
  if (options.text && [source.types containsObject:NSPasteboardTypeString]) {
    item.SetText(&TransferItem::text, ReadMacTransferString(source, NSPasteboardTypeString));
  }
  if (options.html && [source.types containsObject:NSPasteboardTypeHTML]) {
    item.SetText(&TransferItem::html, ReadMacTransferString(source, NSPasteboardTypeHTML));
  }
  if (options.uri && [source.types containsObject:NSPasteboardTypeURL]) {
    item.SetUri(ReadMacTransferString(source, NSPasteboardTypeURL));
  }
  for (const auto& mime : options.custom_mime_types) {
    NSPasteboardType type = MacTransferString(TransferTypeIdentifier(mime));
    if (![source.types containsObject:type]) continue;
    NSData* data = [source dataForType:type];
    if (!data) item.RecordError(TransferError(IoErrorCode::Io));
    else if (data.length > item.RemainingCustomBytes()) item.RecordError(TransferError(IoErrorCode::TooLarge));
    else item.SetCustom(mime, IoResult<Bytes>::Success(MacTransferBytes(data)));
  }
  std::optional<Task<IoResult<ImageAsset>>> image;
  NSPasteboardType image_type = options.image ? MacImageType(source) : nil;
  if (image_type) {
    NSData* data = [source dataForType:image_type];
    if (!data) {
      item.RecordError(TransferError(IoErrorCode::Io));
    } else if (data.length > transfer_max_image_bytes) {
      item.RecordError(TransferError(IoErrorCode::TooLarge));
    } else if ([image_type isEqualToString:NSPasteboardTypeTIFF]) {
      image = DecodeMacTransferImageAsync(MacTransferBytes(data));
    } else {
      item.SetImage(TransferImage(MacTransferBytes(data)));
    }
  }
  return FinishTransferItemRead(std::move(item), std::move(image));
}

Task<IoResult<TransferItem>> ReadMacClipboardItem(NSPasteboard* pasteboard, const TransferFormats& options) {
  if (!pasteboard) return TransferResult(TransferFailure(IoErrorCode::Unsupported));
  const auto revision = pasteboard.changeCount;
  for (NSPasteboardItem* source in pasteboard.pasteboardItems) {
    if (!MacItemMatches(source, options)) continue;
    auto read = ReadMacTransferItem(source, options);
    if (pasteboard.changeCount != revision) {
      return TransferResult(IoResult<TransferItem>::Failure(ClipboardChangedError()));
    }
    return read;
  }
  if (pasteboard.changeCount != revision) {
    return TransferResult(IoResult<TransferItem>::Failure(ClipboardChangedError()));
  }
  return TransferResult(TransferFailure(IoErrorCode::NotFound));
}

DropFormats MacDropFormats(NSPasteboard* board) {
  NSArray<NSPasteboardItem*>* items = board.pasteboardItems;
  bool files = items.count > 0;
  for (NSPasteboardItem* item in items) files &= [item.types containsObject:NSPasteboardTypeFileURL];
  return {files, [items](const TransferFormats& formats) {
    for (NSPasteboardItem* item in items) {
      if (!MacItemMatches(item, formats)) return false;
    }
    return items.count != 0;
  }};
}

ExternalDropOffer MacDropOffer(NSPasteboard* board) {
  ExternalDropOffer offer{.item_count = board.pasteboardItems.count};
  for (NSString* type in board.types) {
    NSString* mime = [UTType typeWithIdentifier:type].preferredMIMEType;
    if (mime.UTF8String) offer.content_types.emplace_back(mime.UTF8String);
  }
  return offer;
}

Task<IoResult<std::vector<TransferItem>>> CaptureMacContent(NSPasteboard* board, const TransferFormats& formats) {
  std::vector<Task<IoResult<TransferItem>>> reads;
  for (NSPasteboardItem* item in board.pasteboardItems) reads.push_back(ReadMacTransferItem(item, formats));
  return CollectTransferItems(std::move(reads));
}

NSString* const content_drag_type = @"org.huxerui.transfer-content";
NSString* const application_drag_type = @"org.huxerui.application-drag";

std::shared_ptr<WindowDrag> LocalApplicationDrag(id<NSDraggingInfo> sender) {
  id source = sender.draggingSource;
  if (![source isKindOfClass:HuxerUIView.class]) return {};
  return ((HuxerUIView*)source)->huxeruiOutgoingDrag;
}

struct AppKitMenuBar {
  __strong NSMenu* menu = nil;
  __weak NSWindow* window = nil;
  std::shared_ptr<const MenuBarModel> model;
  std::shared_ptr<int> generation;
  bool pending = false;
  bool needs_update = false;

  void Clear() noexcept {
    generation.reset();
    model.reset();
    if (NSApp.mainMenu == menu) {
      NSApp.windowsMenu = nil;
      NSApp.helpMenu = nil;
      NSApp.mainMenu = nil;
    }
    menu = nil;
    window = nil;
  }
};

unichar MenuKeyEquivalent(Key key) {
  if (key >= Key::A && key <= Key::Z) {
    return static_cast<unichar>('a' + static_cast<int>(key) - static_cast<int>(Key::A));
  }
  if (key >= Key::Digit0 && key <= Key::Digit9) {
    return static_cast<unichar>('0' + static_cast<int>(key) - static_cast<int>(Key::Digit0));
  }
  if (key >= Key::F1 && key <= Key::F24) {
    return static_cast<unichar>(NSF1FunctionKey + static_cast<int>(key) - static_cast<int>(Key::F1));
  }
  switch (key) {
  case Key::Space: return ' ';
  case Key::Enter: return '\r';
  case Key::Tab: return '\t';
  case Key::Escape: return '\x1b';
  case Key::Backspace: return NSBackspaceCharacter;
  case Key::Insert: return NSInsertFunctionKey;
  case Key::Delete: return NSDeleteFunctionKey;
  case Key::Home: return NSHomeFunctionKey;
  case Key::End: return NSEndFunctionKey;
  case Key::PageUp: return NSPageUpFunctionKey;
  case Key::PageDown: return NSPageDownFunctionKey;
  case Key::ArrowLeft: return NSLeftArrowFunctionKey;
  case Key::ArrowRight: return NSRightArrowFunctionKey;
  case Key::ArrowUp: return NSUpArrowFunctionKey;
  case Key::ArrowDown: return NSDownArrowFunctionKey;
  case Key::PrintScreen: return NSPrintScreenFunctionKey;
  case Key::Pause: return NSPauseFunctionKey;
  case Key::ContextMenu: return NSMenuFunctionKey;
  case Key::Help: return NSHelpFunctionKey;
  case Key::Backquote: return '`';
  case Key::Minus: return '-';
  case Key::Equal: return '=';
  case Key::BracketLeft: return '[';
  case Key::BracketRight: return ']';
  case Key::Backslash: return '\\';
  case Key::Semicolon: return ';';
  case Key::Quote: return '\'';
  case Key::Comma: return ',';
  case Key::Period: return '.';
  case Key::Slash: return '/';
  default: return 0;
  }
}

NSEventModifierFlags MenuKeyModifiers(KeyModifiers modifiers) {
  NSEventModifierFlags result = 0;
  if (modifiers.shift) result |= NSEventModifierFlagShift;
  if (modifiers.control) result |= NSEventModifierFlagControl;
  if (modifiers.alt) result |= NSEventModifierFlagOption;
  if (modifiers.meta) result |= NSEventModifierFlagCommand;
  return result;
}

void SetMenuKeyEquivalent(NSMenuItem* item, Key key, KeyModifiers modifiers) {
  const unichar character = MenuKeyEquivalent(key);
  if (character == 0) throw std::invalid_argument("HuxerUI menu shortcut has no AppKit key equivalent");
  item.keyEquivalent = [NSString stringWithCharacters:&character length:1];
  item.keyEquivalentModifierMask = MenuKeyModifiers(modifiers);
}

CGFloat MacPrimaryScreenHeight() noexcept {
  NSScreen* primary = NSScreen.screens.firstObject;
  return primary != nil ? primary.frame.size.height : 0.0;
}

Rect MacNSRectToTopLeft(NSRect rect, CGFloat primary_height) noexcept {
  return detail::MacAppKitRectToTopLeft(
      Rect{
          static_cast<float>(rect.origin.x),
          static_cast<float>(rect.origin.y),
          static_cast<float>(rect.size.width),
          static_cast<float>(rect.size.height),
      },
      static_cast<float>(primary_height));
}

NSPoint MacTopLeftToNSPoint(Point top_left, CGFloat frame_height, CGFloat primary_height) noexcept {
  const Point origin = detail::MacTopLeftOriginToAppKitOrigin(
      top_left, static_cast<float>(frame_height), static_cast<float>(primary_height));
  return NSMakePoint(static_cast<CGFloat>(origin.x), static_cast<CGFloat>(origin.y));
}

DisplayInfo MacDisplayInfoForScreen(NSScreen* screen, CGFloat primary_height, bool is_primary) {
  NSNumber* screen_number = screen.deviceDescription[@"NSScreenNumber"];
  std::string id = screen_number != nil ? std::to_string(screen_number.unsignedIntValue) : "display";
  NSString* localized_name = screen.localizedName;
  const char* utf8_name = localized_name != nil ? localized_name.UTF8String : nullptr;
  std::string name = (utf8_name != nullptr && utf8_name[0] != '\0') ? std::string(utf8_name) : id;
  const float scale = screen.backingScaleFactor > 0.0 ? static_cast<float>(screen.backingScaleFactor) : 1.0F;
  return DisplayInfo{
      .id = std::move(id),
      .name = std::move(name),
      .bounds = MacNSRectToTopLeft(screen.frame, primary_height),
      .work_area = MacNSRectToTopLeft(screen.visibleFrame, primary_height),
      .scale_factor = scale,
      .is_primary = is_primary,
  };
}

std::vector<DisplayInfo> QueryMacDisplays() {
  @autoreleasepool {
    NSArray<NSScreen*>* screens = NSScreen.screens;
    std::vector<DisplayInfo> displays;
    displays.reserve(screens.count);
    const CGFloat primary_height = MacPrimaryScreenHeight();
    for (NSUInteger index = 0; index < screens.count; ++index) {
      displays.push_back(MacDisplayInfoForScreen(screens[index], primary_height, index == 0));
    }
    return displays;
  }
}

} // namespace

NSArray<NSDraggingItem*>* MacDragItems(const DragOffer* offer, NSPoint point) {
  NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
  auto append = [&](id<NSPasteboardWriting> writer, NSImage* image) {
    NSDraggingItem* item = [[NSDraggingItem alloc] initWithPasteboardWriter:writer];
    const CGFloat size = offer ? 32 : 1;
    [item setDraggingFrame:NSMakeRect(point.x, point.y - size, size, size) contents:image];
    [items addObject:item];
  };
  if (!offer) {
    NSPasteboardItem* marker = [[NSPasteboardItem alloc] init];
    if (![marker setData:NSData.data forType:application_drag_type]) return nil;
    append(marker, [[NSImage alloc] initWithSize:NSMakeSize(1, 1)]);
  } else if (const auto* content = offer->Content()) {
    NSPasteboardItem* item = MacTransferItem(*content);
    if (!item) return nil;
    // AppKit registers destinations before the target can request a custom type.
    if (!content->custom_formats.empty()) [item setData:NSData.data forType:content_drag_type];
    append(item, [NSWorkspace.sharedWorkspace iconForContentType:content->image ? UTTypeImage : UTTypeText]);
  } else if (const auto* promises = offer->Promises()) {
    for (const auto& promise : *promises) {
      HuxerUIFilePromise* delegate = [[HuxerUIFilePromise alloc] init];
      delegate->name = MacTransferString(promise.name);
      delegate->writer = std::make_shared<FilePromiseWriter>(promise);
      UTType* type = promise.mime_type.empty() ? nil : [UTType typeWithMIMEType:MacTransferString(promise.mime_type)];
      if (!type) type = [UTType typeWithFilenameExtension:delegate->name.pathExtension];
      if (![type conformsToType:UTTypeData]) type = UTTypeData;
      NSFilePromiseProvider* provider = [[NSFilePromiseProvider alloc] initWithFileType:type.identifier
                                                                              delegate:delegate];
      // AppKit keeps only a weak delegate and may request the file after the drag ends.
      provider.userInfo = delegate;
      append(provider, [NSWorkspace.sharedWorkspace iconForContentType:type]);
    }
  } else {
    const auto paths = offer->LocalPaths();
    if (!paths) return nil;
    for (const auto& file : *paths) {
      NSString* path = MacTransferString(file.Path());
      if (!path) return nil;
      append([NSURL fileURLWithPath:path], [NSWorkspace.sharedWorkspace iconForFile:path]);
    }
  }
  return items;
}

GestureSettings MacGestureDefaults() noexcept {
  GestureSettings settings;
  const double double_click_interval = [NSEvent doubleClickInterval];
  if (std::isfinite(double_click_interval) && double_click_interval > 0.0) {
    settings.multi_tap_interval = std::chrono::duration<double>{double_click_interval};
  }
  return settings;
}

/// Owns AppKit application services and delegate callbacks independently of individual NSWindows.
/// Native facilities are prepared before shared startup and remain alive until Runtime::Retire completes.
class MacRuntime final : public Runtime, public PlatformClipboard, public PlatformResources {
public:
  MacRuntime()
      : Runtime([](std::function<void()> task) {
          dispatch_async(dispatch_get_main_queue(), ^{
            try {
              task();
            } catch (...) {
            }
          });
        }) {
    NSApplication* application = NSApplication.sharedApplication;
    [application setActivationPolicy:NSApplicationActivationPolicyRegular];
    delegate_ = [[HuxerUIApplicationDelegate alloc] init];
    delegate_->huxeruiApplicationRuntime = this;
    application.delegate = delegate_;
    UNUserNotificationCenter.currentNotificationCenter.delegate = delegate_;
    [application finishLaunching];
  }

  ~MacRuntime() override {
    StopSingleInstance();
    Retire();
    menu_bar_.Clear();
    if (UNUserNotificationCenter.currentNotificationCenter.delegate == delegate_) {
      UNUserNotificationCenter.currentNotificationCenter.delegate = nil;
    }
    if (NSApplication.sharedApplication.delegate == delegate_)
      NSApplication.sharedApplication.delegate = nil;
    delegate_->huxeruiApplicationRuntime = nullptr;
    [NSNotificationCenter.defaultCenter removeObserver:delegate_];
  }

  bool SupportsMultipleWindows() const noexcept override { return true; }

  WindowCapabilities QueryWindowSupport() const noexcept override {
    return {
        .transparent_background = true,
        .always_on_top = true,
        .non_activating = true,
        .pointer_pass_through = true,
        .resize_control = true,
        .position_control = true,
    };
  }

  std::vector<DisplayInfo> QueryDisplays() const override {
    return QueryMacDisplays();
  }

  void RefreshDisplays();

  std::unique_ptr<UiWindow> CreateUiWindow(ViewFactory content, const WindowOptions& options) override;

  void UpdateWindows();

  void ScheduleMenuBarUpdate() noexcept;

  bool HasSystemMenuBar() const noexcept { return menu_bar_.menu != nil; }

  void ReportFailure(std::exception_ptr failure) {
    if (!failure_) failure_ = std::move(failure);
    RequestShutdown();
  }

  void RethrowFailure() const {
    if (failure_) std::rethrow_exception(failure_);
  }

  /// Removes the first pending non-notification activation for startup.
  /// @return That activation, or LaunchActivation when absent; notifications remain queued for later delivery.
  ApplicationActivation TakeStartupActivation() {
    const auto startup = std::find_if(pending_activations_.begin(), pending_activations_.end(), [](const auto& item) {
      return !std::holds_alternative<NotificationActivation>(item);
    });
    if (startup == pending_activations_.end())
      return LaunchActivation{};
    auto activation = std::move(*startup);
    pending_activations_.erase(startup);
    return activation;
  }

  /// Initializes application services, delivers queued native activations, and starts locale observation.
  /// @param application Declaration that outlives this Runtime; called on the AppKit main thread.
  void Start(const Application& application) {
    MenuBarModel::Validate(application.options.menu_bar, true);
    InitializeApplication(application, TakeStartupActivation(), LifecycleState());
    started_ = true;
    menu_application_ = CurrentApplicationRuntime();
    UpdateMenuBar();
    for (auto& activation : pending_activations_)
      HandleApplicationActivation(std::move(activation));
    pending_activations_.clear();
    [NSNotificationCenter.defaultCenter addObserver:delegate_
                                           selector:@selector(resourceConfigurationDidChange:)
                                               name:NSCurrentLocaleDidChangeNotification
                                             object:nil];
    [NSNotificationCenter.defaultCenter addObserver:delegate_
                                           selector:@selector(screenParametersDidChange:)
                                               name:NSApplicationDidChangeScreenParametersNotification
                                             object:nil];
  }

  /// Reads AppKit process activity independently of HuxerUI window attachments.
  /// @return Background when hidden, otherwise Active or Inactive according to NSApplication activity.
  static ApplicationLifecycleState LifecycleState() {
    NSApplication* application = NSApplication.sharedApplication;
    if (application.hidden) return ApplicationLifecycleState::Background;
    return application.active ? ApplicationLifecycleState::Active : ApplicationLifecycleState::Inactive;
  }

  /// Publishes current AppKit activity while shared services are live, on the main thread.
  void UpdateLifecycleState() {
    if (IsInitialized() && !stopped_) Runtime::UpdateApplicationLifecycleState(LifecycleState());
  }

  /// Refreshes application resource configuration after native locale/display changes, on the main thread.
  void UpdateResourceConfiguration() {
    if (IsInitialized() && !stopped_) {
      Runtime::UpdateResourceConfiguration(Configuration());
      menu_bar_.needs_update = true;
      ScheduleMenuBarUpdate();
    }
  }

  NSApplicationTerminateReply ShouldTerminate() {
    if (stopped_) return NSTerminateNow;
    if (!started_) return NSTerminateCancel;

    NSAppleEventDescriptor* event = NSAppleEventManager.sharedAppleEventManager.currentAppleEvent;
    const bool quit_event = event.eventClass == kCoreEventClass && event.eventID == kAEQuitApplication;
    if (quit_event) termination_pending_ = true;
    Runtime::RequestShutdown();
    // A direct terminate: call may be on the main queue. Let that callback return before completing
    // termination. A Quit Apple Event needs AppKit's eventual reply so system logout can proceed.
    return quit_event ? NSTerminateLater : NSTerminateCancel;
  }

  void OpenURLs(NSArray* urls) noexcept {
    try {
      std::optional<std::vector<ApplicationActivation>> activations = DecodeMacApplicationActivations(urls);
      if (!activations.has_value()) {
        return;
      }
      for (ApplicationActivation& activation : *activations) {
        if (!IsInitialized()) {
          pending_activations_.push_back(std::move(activation));
        } else {
          Runtime::HandleApplicationActivation(std::move(activation));
        }
      }
    } catch (...) {
    }
  }

  void HandleNotificationActivation(NotificationActivation activation) noexcept {
    try {
      if (!IsInitialized()) {
        pending_activations_.push_back(std::move(activation));
      } else {
        Runtime::HandleApplicationActivation(std::move(activation));
      }
    } catch (...) {
    }
  }

  void HandleReopen() noexcept {
    try {
      if (!IsInitialized()) {
        pending_activations_.push_back(LaunchActivation{});
      } else {
        Runtime::HandleApplicationActivation(LaunchActivation{});
      }
    } catch (...) {
    }
  }

  void AttachSingleInstance(PosixSingleInstanceHost* host) {
    StopSingleInstance();
    if (host == nullptr || host->ServerFd() < 0) return;
    single_instance_ = host;
    single_instance_source_ = dispatch_source_create(
        DISPATCH_SOURCE_TYPE_READ, static_cast<uintptr_t>(host->ServerFd()), 0, dispatch_get_main_queue());
    if (single_instance_source_ == nil) {
      single_instance_ = nullptr;
      return;
    }
    HuxerUIApplicationDelegate* delegate = delegate_;
    dispatch_source_set_event_handler(single_instance_source_, ^{
      if (delegate->huxeruiApplicationRuntime != nullptr) {
        delegate->huxeruiApplicationRuntime->DrainSingleInstance();
      }
    });
    dispatch_resume(single_instance_source_);
  }

  PlatformClipboard* Clipboard() noexcept override {
    return this;
  }

  PlatformResources* Resources() noexcept override {
    return this;
  }

  std::optional<AppDirectories> CreateAppDirectories() override {
    return CreateMacAppDirectories();
  }

  std::shared_ptr<FileAccessStore> CreateFileAccessStore(const AppDirectories& directories) override {
    return CreateMacFileAccessStore(directories);
  }

  std::shared_ptr<HttpTransport> CreateHttpTransport() override {
    return CreateMacHttpTransport();
  }

  std::shared_ptr<LocalNotificationTransport> CreateLocalNotificationTransport() override {
    return CreateMacLocalNotificationTransport();
  }

  std::shared_ptr<SystemTaskTransport> CreateSystemTaskTransport() override {
    return CreateMacSystemTaskTransport();
  }

  std::shared_ptr<PermissionTransport> CreatePermissionTransport() override {
    return CreateMacPermissionTransport();
  }

  std::shared_ptr<ExternalOpenTransport> CreateExternalOpenTransport() override {
    return CreateMacExternalOpenTransport();
  }

  std::shared_ptr<GlobalShortcutTransport> CreateGlobalShortcutTransport() override {
    return CreateMacGlobalShortcutTransport();
  }

  std::shared_ptr<SystemTrayTransport> CreateSystemTrayTransport() override {
    return std::make_shared<AppKitSystemTrayTransport>();
  }

  std::optional<ProcessMetrics> QueryProcessMetrics() noexcept override {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
      return std::nullopt;
    }
    mach_task_basic_info_data_t task_metrics{};
    mach_msg_type_number_t task_metrics_count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(
            mach_task_self(),
            MACH_TASK_BASIC_INFO,
            reinterpret_cast<task_info_t>(&task_metrics),
            &task_metrics_count
        ) != KERN_SUCCESS) {
      return std::nullopt;
    }
    return ProcessMetrics{
        .cpu_time_seconds = TimevalSeconds(usage.ru_utime) + TimevalSeconds(usage.ru_stime),
        .memory_usage_bytes = static_cast<std::uint64_t>(task_metrics.resident_size),
        .processor_count = static_cast<std::uint32_t>(
            std::max<NSInteger>(1, [[NSProcessInfo processInfo] processorCount])
        ),
    };
  }

  ResourceConfiguration Configuration() const override {
    @autoreleasepool {
      NSString* language = NSLocale.preferredLanguages.firstObject;
      const char* language_tag = language == nil ? nullptr : language.UTF8String;
      Locale locale = language_tag == nullptr ? Locale::Default() : Locale::FromLanguageTag(language_tag);
      NSScreen* screen = NSScreen.mainScreen;
      const float scale = screen == nil ? 1.0F : static_cast<float>(screen.backingScaleFactor);
      return {std::move(locale), scale};
    }
  }

  std::optional<InputStream> OpenRead(std::string_view package_path) override {
    if (!IsValidResourcePackagePath(package_path)) {
      throw std::logic_error("HuxerUI macOS resource path is invalid");
    }
    @autoreleasepool {
      NSString* relative = [[NSString alloc] initWithBytes:package_path.data()
                                                    length:package_path.size()
                                                  encoding:NSUTF8StringEncoding];
      if (relative == nil) {
        throw std::logic_error("HuxerUI macOS resource path is not valid UTF-8");
      }
      NSURL* root = [NSBundle.mainBundle.resourceURL URLByAppendingPathComponent:@"HuxerUI" isDirectory:YES];
      NSURL* url = [root URLByAppendingPathComponent:relative];
      const char* path = url.fileSystemRepresentation;
      if (path == nullptr) {
        throw std::runtime_error("HuxerUI package resource path could not be resolved");
      }
      return OpenPackageFile(std::filesystem::path(path));
    }
  }

  std::optional<std::string> ReadText() override {
    NSString* text = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
    if (text == nil) {
      return std::nullopt;
    }
    const char* utf8 = text.UTF8String;
    return utf8 == nullptr ? std::optional<std::string>{std::string{}} : std::optional<std::string>{utf8};
  }

  bool WriteText(std::string_view text) override {
    NSString* value = [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
    if (value == nil) {
      return false;
    }
    NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
    [pasteboard clearContents];
    clipboard_references_.clear();
    return [pasteboard setString:value forType:NSPasteboardTypeString] == YES;
  }

  bool WriteItem(TransferItem item) override {
    if (!WriteMacClipboardItem([NSPasteboard generalPasteboard], item)) return false;
    clipboard_references_.clear();
    return true;
  }

  Task<IoResult<TransferItem>> ReadItemAsync(TransferFormats options) override {
    return ReadMacClipboardItem([NSPasteboard generalPasteboard], options);
  }

  bool WriteFiles(ClipboardFiles files) override {
    if (!WriteMacClipboardFiles([NSPasteboard generalPasteboard], files)) return false;
    clipboard_references_.clear();
    if (auto* references = std::get_if<std::vector<FileReference>>(&files)) {
      clipboard_references_ = std::move(*references);
    }
    return true;
  }

  Task<IoResult<MacClipboardFiles>> ReadFilesAsync() override {
    return TransferResult(ReadMacClipboardFiles([NSPasteboard generalPasteboard]));
  }

  bool MayHaveText() const noexcept override {
    return [[NSPasteboard generalPasteboard] availableTypeFromArray:@[NSPasteboardTypeString]] != nil;
  }

private:
  MacUiWindow* ActiveMenuWindow() const;

  void UpdateMenuBar();

  void DrainSingleInstance() noexcept;

  void StopSingleInstance() noexcept {
    if (single_instance_source_ != nil) {
      dispatch_source_cancel(single_instance_source_);
      single_instance_source_ = nil;
    }
    single_instance_ = nullptr;
  }

  void OnRuntimeStopped() override {
    StopSingleInstance();
    stopped_ = true;
    menu_bar_.Clear();
    if (termination_pending_) {
      [NSApplication.sharedApplication replyToApplicationShouldTerminate:YES];
    } else {
      [NSApplication.sharedApplication terminate:nil];
    }
  }

  __strong HuxerUIApplicationDelegate* delegate_ = nil;
  __strong dispatch_source_t single_instance_source_ = nil;
  PosixSingleInstanceHost* single_instance_ = nullptr;
  AppKitMenuBar menu_bar_;
  std::weak_ptr<ApplicationRuntimeState> menu_application_;
  std::vector<FileReference> clipboard_references_;
  std::vector<ApplicationActivation> pending_activations_;
  bool started_ = false;
  bool stopped_ = false;
  bool termination_pending_ = false;
  std::exception_ptr failure_;
};

/// Owns one AppKit window and its text/rendering state; shared UI state retires before native facilities.
class MacUiWindow final : public UiWindow {
public:
  ~MacUiWindow() override { Shutdown(); }

  using UiWindow::IsInitialized;

  ThemeBrightness QuerySystemThemeBrightness() const override {
    NSAppearance* appearance = view_ != nil ? view_.effectiveAppearance : NSApp.effectiveAppearance;
    NSString* match = [appearance bestMatchFromAppearancesWithNames:@[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
    return [match isEqualToString:NSAppearanceNameDarkAqua] ? ThemeBrightness::Dark : ThemeBrightness::Light;
  }

  void RefreshSystemTheme() {
    if (IsInitialized()) UpdateSystemThemeBrightness(QuerySystemThemeBrightness());
  }

  void Initialize(MacRuntime& application_runtime, ViewFactory content, const WindowOptions& options) {
    @autoreleasepool {
      delegate_ = [[HuxerUIWindowDelegate alloc] init];
      const Size initial_size = ResolveInitialWindowSize(options);
      const NSRect frame = NSMakeRect(0.0, 0.0, initial_size.width, initial_size.height);
      custom_chrome_ = options.chrome_mode == WindowChromeMode::Custom;
      borderless_ = options.chrome_mode == WindowChromeMode::None;
      activatable_ = options.activatable;
      custom_title_bar_height_ = options.title_bar_height;
      NSWindowStyleMask style = borderless_ ? NSWindowStyleMaskBorderless
          : NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable;
      if (options.resizable) style |= NSWindowStyleMaskResizable;
      if (custom_chrome_) {
        style |= NSWindowStyleMaskFullSizeContentView;
      }
      if (activatable_) {
        window_ = [[HuxerUIWindow alloc] initWithContentRect:frame styleMask:style
                                                   backing:NSBackingStoreBuffered defer:NO];
      } else {
        auto* panel = [[HuxerUINonActivatingPanel alloc] initWithContentRect:frame
                                                                 styleMask:style | NSWindowStyleMaskNonactivatingPanel
                                                                   backing:NSBackingStoreBuffered defer:NO];
        panel.hidesOnDeactivate = NO;
        window_ = panel;
      }
      window_.releasedWhenClosed = NO;
      if (options.transparent_background) {
        window_.opaque = NO;
        window_.backgroundColor = NSColor.clearColor;
      }
      if (options.always_on_top) window_.level = NSFloatingWindowLevel;
      window_.ignoresMouseEvents = options.pointer_pass_through;
      minimum_size_ = options.minimum_size;
      maximum_size_ = options.maximum_size;
      ApplyContentSizeLimits();
      window_.title = [NSString stringWithUTF8String:options.title.c_str()];
      window_.acceptsMouseMovedEvents = YES;
      window_.delegate = delegate_;
      if (custom_chrome_) {
        window_.titleVisibility = NSWindowTitleHidden;
        window_.titlebarAppearsTransparent = YES;
        window_.movableByWindowBackground = NO;
        if (@available(macOS 11.0, *)) {
          window_.titlebarSeparatorStyle = NSTitlebarSeparatorStyleNone;
        }
      }

      view_ = [[HuxerUIView alloc] initWithFrame:frame];
      window_.contentView = view_;
      auto configuration = application_runtime.Configuration();
      if (window_.screen != nil) configuration.display_scale = static_cast<float>(window_.screen.backingScaleFactor);
      text_input_ = std::make_unique<MacTextInput>(*this, view_);
      platform_views_ = std::make_unique<AppKitPlatformViews>(
          renderer_, frame_coordinator_, InternalAccess::ApplicationRegistry(application_runtime), *this, window_);
      accessibility_ = std::make_unique<MacAccessibility>(*this, view_, *platform_views_);
      frame_scheduler_ = [[HuxerUIFrameScheduler alloc] initWithView:view_];
      InitializeWindow(application_runtime, std::move(content), options, configuration);
      delegate_->huxeruiWindow = this;
      view_->huxeruiWindow = this;
      [view_ registerForDraggedTypes:[NSFilePromiseReceiver.readableDraggedTypes
          arrayByAddingObjectsFromArray:@[NSPasteboardTypeFileURL, NSPasteboardTypeString, NSPasteboardTypeHTML,
                                         NSPasteboardTypeURL, NSPasteboardTypePNG, NSPasteboardTypeTIFF,
                                         @"public.jpeg", content_drag_type, application_drag_type]]];
      [NSNotificationCenter.defaultCenter addObserver:view_
                                             selector:@selector(resourceConfigurationDidChange:)
                                                 name:NSCurrentLocaleDidChangeNotification
                                               object:nil];
      if (options.initial_position.has_value()) {
        const NSPoint origin = MacTopLeftToNSPoint(
            *options.initial_position, window_.frame.size.height, MacPrimaryScreenHeight());
        [window_ setFrameOrigin:origin];
      } else if (options.center_on_open) {
        CenterWindowOnScreen(NSScreen.screens.firstObject);
      } else {
        [window_ center];
      }
      if (activatable_) [window_ makeFirstResponder:view_];
      UiWindow::UpdateResourceConfiguration(Configuration());
      RefreshSystemTheme();
      UpdateWindowLifecycleState();
      UpdateWindowMetrics({
          static_cast<float>(view_.bounds.size.width),
          static_cast<float>(view_.bounds.size.height),
      });
      SyncWindowMaximizedMinimized();
      SyncWindowPosition();
      SyncWindowDisplay();
      RequestFrameAt(Now());
    }
  }

  void Shutdown() noexcept {
    Retire();
    [NSNotificationCenter.defaultCenter removeObserver:view_ name:NSCurrentLocaleDidChangeNotification object:nil];
    [view_ unregisterDraggedTypes];
    [view_ draggingExited:nil];
    if (view_ != nil) {
      view_->huxeruiWindow = nullptr;
      view_->huxeruiOutgoingDrag.reset();
      view_->huxeruiDragPress = nil;
    }
    if (delegate_ != nil) delegate_->huxeruiWindow = nullptr;
    [frame_scheduler_ shutdown];
    frame_scheduler_ = nil;
    scheduled_frame_deadline_.reset();
    accessibility_.reset();
    if (platform_views_) platform_views_->Shutdown();
    platform_views_.reset();
    text_input_.reset();
    window_.delegate = nil;
    [window_ close];
    window_ = nil;
    view_ = nil;
    delegate_ = nil;
  }

  NSWindow* Window() const noexcept {
    return window_;
  }

  bool BeginApplicationDrag(std::shared_ptr<WindowDrag> drag) override {
    if (view_ == nil || view_->huxeruiOutgoingDrag || !view_->huxeruiDragPress ||
        !(NSEvent.pressedMouseButtons & 1U)) return false;
    const NSPoint point = [view_ convertPoint:view_->huxeruiDragPress.locationInWindow fromView:nil];
    NSArray<NSDraggingItem*>* items = MacDragItems(drag->Offer().get(), point);
    if (!items.count) return false;
    view_->huxeruiOutgoingDrag = std::move(drag);
    NSDraggingSession* session = [view_ beginDraggingSessionWithItems:items event:view_->huxeruiDragPress source:view_];
    if (session == nil) {
      view_->huxeruiOutgoingDrag.reset();
      return false;
    }
    session.animatesToStartingPositionsOnCancelOrFail = NO;
    view_->huxeruiDragPress = nil;
    return true;
  }

  void RequestFrameAt(double deadline) override {
    if (const std::optional<double> scheduled =
            frame_coordinator_.Request(deadline, Now(), frame_scheduler_ != nil && view_ != nil)) {
      ScheduleFrame(*scheduled);
    }
  }

  double Now() const noexcept override {
    using Clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
  }

  GestureSettings GestureDefaults() const noexcept override {
    return MacGestureDefaults();
  }

  ScrollPhysics ScrollDefaults() const noexcept override {
    return {.decay = ScrollDecay::Exponential(2.002F)};
  }

  void SetPointerCursor(PointerCursorKind kind) override {
    if (view_ != nil) {
      [view_ setHuxerUIPointerCursor:MacPointerCursor(kind)];
    }
  }

  bool UsesSystemMenuBar() const noexcept override { return activatable_; }

  void SystemMenuBarChanged() noexcept override {
    static_cast<MacRuntime&>(ApplicationRuntime()).ScheduleMenuBarUpdate();
  }

  void RequestWindowCommand(WindowCommand command) override {
    if (window_ == nil || !IsInitialized()) {
      return;
    }
    switch (command) {
    case WindowCommand::Minimize:
      performing_minimize_ = true;
      [window_ miniaturize:nil];
      performing_minimize_ = false;
      break;
    case WindowCommand::Maximize:
      if (![window_ isZoomed]) {
        [window_ zoom:nil];
      }
      break;
    case WindowCommand::Restore:
      if ([window_ isZoomed]) {
        [window_ zoom:nil];
      }
      break;
    case WindowCommand::ToggleMaximize:
      [window_ zoom:nil];
      break;
    case WindowCommand::Close:
      if (borderless_) {
        [window_ close];
      } else {
        performing_close_ = true;
        [window_ performClose:nil];
      }
      break;
    case WindowCommand::Show:
      if (activatable_) [window_ orderFront:nil];
      else [window_ orderFrontRegardless];
      break;
    case WindowCommand::Hide:
      [window_ orderOut:nil];
      break;
    case WindowCommand::Activate:
      [window_ deminiaturize:nil];
      [window_ makeKeyAndOrderFront:nil];
      [[NSApplication sharedApplication] activateIgnoringOtherApps:YES];
      break;
    }
    UpdateWindowLifecycleState();
  }

  bool SetWindowAlwaysOnTop(bool enabled) override {
    if (window_ == nil) return false;
    window_.level = enabled ? NSFloatingWindowLevel : NSNormalWindowLevel;
    return true;
  }

  bool SetWindowPointerPassThrough(bool enabled) override {
    if (window_ == nil || (enabled && view_ != nil && view_->huxeruiOutgoingDrag)) return false;
    if (window_.ignoresMouseEvents == enabled) return true;
    window_.ignoresMouseEvents = enabled;
    if (enabled) {
      [view_ cancelPointer];
      [view_ cancelTrackpadTransform];
    }
    return true;
  }

  void RequestFullscreen(bool fullscreen) override {
    if (!IsInitialized()) return;
    if (fullscreen_transition_) {
      pending_fullscreen_ = fullscreen;
      return;
    }
    pending_fullscreen_.reset();
    if (fullscreen == ((window_.styleMask & NSWindowStyleMaskFullScreen) != 0)) return;
    fullscreen_transition_ = true;
    [window_ toggleFullScreen:nil];
  }

  bool SetWindowTitle(std::string_view title) override {
    if (window_ == nil) return false;
    NSString* value = [[NSString alloc] initWithBytes:title.data() length:title.size() encoding:NSUTF8StringEncoding];
    if (value == nil) return false;
    window_.title = value;
    return true;
  }

  bool SetWindowClientSize(Size size) override {
    if (window_ == nil || [window_ isZoomed] || window_.miniaturized ||
        (window_.styleMask & NSWindowStyleMaskFullScreen) != 0) {
      return false;
    }
    const NSRect current_frame = window_.frame;
    NSRect target_frame = [window_ frameRectForContentRect:NSMakeRect(0.0, 0.0, size.width, size.height)];
    target_frame.origin.x = current_frame.origin.x;
    target_frame.origin.y = NSMaxY(current_frame) - target_frame.size.height;
    [window_ setFrame:target_frame display:YES];
    return true;
  }

  bool SetWindowMinimumSize(std::optional<Size> size) override {
    if (window_ == nil) return false;
    minimum_size_ = size;
    ApplyContentSizeLimits();
    EnforceCurrentSizeLimits();
    return true;
  }

  bool SetWindowMaximumSize(std::optional<Size> size) override {
    if (window_ == nil) return false;
    maximum_size_ = size;
    ApplyContentSizeLimits();
    EnforceCurrentSizeLimits();
    return true;
  }

  bool SetWindowResizable(bool resizable) override {
    if (window_ == nil) return false;
    if (resizable) {
      window_.styleMask |= NSWindowStyleMaskResizable;
    } else {
      window_.styleMask &= ~NSWindowStyleMaskResizable;
    }
    return true;
  }

  bool SetWindowPosition(Point position) override {
    if (window_ == nil || [window_ isZoomed] || window_.miniaturized ||
        (window_.styleMask & NSWindowStyleMaskFullScreen) != 0) {
      return false;
    }
    const NSPoint origin = MacTopLeftToNSPoint(position, window_.frame.size.height, MacPrimaryScreenHeight());
    [window_ setFrameOrigin:origin];
    return true;
  }

  bool CenterWindow() override {
    if (window_ == nil || [window_ isZoomed] || window_.miniaturized ||
        (window_.styleMask & NSWindowStyleMaskFullScreen) != 0) {
      return false;
    }
    NSScreen* screen = window_.screen != nil ? window_.screen : NSScreen.mainScreen;
    return CenterWindowOnScreen(screen);
  }

  void FullscreenTransitionStarted() {
    if (!fullscreen_transition_) pending_fullscreen_.reset();
    fullscreen_transition_ = true;
  }

  void FullscreenTransitionFinished(std::optional<bool> fullscreen) {
    fullscreen_transition_ = false;
    if (!fullscreen.has_value()) pending_fullscreen_.reset();
    if (!IsInitialized()) return;
    ExecutionGuard guard(InternalAccess::WindowExecution(*this));
    if (fullscreen.has_value()) UpdateFullscreen(*fullscreen);
    WindowGeometryChanged();
    if (pending_fullscreen_.has_value()) {
      // AppKit must finish delivering the current transition before another toggle can start.
      HuxerUIWindowDelegate* delegate = delegate_;
      dispatch_async(dispatch_get_main_queue(), ^{
        if (auto* window = delegate->huxeruiWindow;
            window != nullptr && !window->fullscreen_transition_ && window->pending_fullscreen_.has_value()) {
          window->RequestFullscreen(*window->pending_fullscreen_);
        }
      });
    }
  }

  bool AllowWindowRequest(WindowCommand command) {
    if (!IsInitialized()) return false;
    if (command == WindowCommand::Minimize && performing_minimize_) {
      performing_minimize_ = false;
      return true;
    }
    try {
      const bool handled = !(command == WindowCommand::Close && performing_close_) &&
                           IsInitialized() && UiWindow::HandleWindowRequest(command);
      performing_close_ = false;
      if (handled) return false;
      if (command == WindowCommand::Close) {
        CloseWindow();
        return false;
      }
      return true;
    } catch (...) {
      static_cast<MacRuntime&>(ApplicationRuntime()).ReportFailure(std::current_exception());
      return false;
    }
  }

  void NativeWindowClosed() {
    if (IsInitialized()) CloseWindow();
  }

  void ClearDragRegionDoubleClickState() noexcept {
    last_drag_region_click_stationary_ = false;
  }

  void NoteWindowMoved() noexcept {
    drag_region_window_moved_ = true;
    ClearDragRegionDoubleClickState();
    SyncWindowPosition();
  }

  void HandleTitleBarDoubleClick() {
    NSString* preference = [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleActionOnDoubleClick"];
    const char* preference_utf8 = preference != nil ? preference.UTF8String : nullptr;
    const std::optional<std::string_view> preference_value =
        preference_utf8 == nullptr ? std::nullopt : std::optional<std::string_view>{preference_utf8};
    const MacTitleBarDoubleClickAction action = ResolveMacTitleBarDoubleClickBehavior(
        custom_chrome_,
        (window_.styleMask & NSWindowStyleMaskFullScreen) != 0,
        activatable_,
        (window_.styleMask & NSWindowStyleMaskResizable) != 0,
        (window_.styleMask & NSWindowStyleMaskMiniaturizable) != 0,
        preference_value
    );
    switch (action) {
    case MacTitleBarDoubleClickAction::None:
      return;
    case MacTitleBarDoubleClickAction::Zoom:
      [window_ zoom:nil];
      UpdateWindowLifecycleState();
      return;
    case MacTitleBarDoubleClickAction::Minimize:
      if (AllowWindowRequest(WindowCommand::Minimize)) {
        RequestWindowCommand(WindowCommand::Minimize);
      }
      return;
    }
  }

  bool HandleWindowDragRegionMouseDown(NSEvent* event) {
    if ((!custom_chrome_ && !borderless_) || !IsInitialized() || view_ == nil || window_ == nil || event == nil ||
        (window_.styleMask & NSWindowStyleMaskFullScreen) != 0) {
      ClearDragRegionDoubleClickState();
      return false;
    }
    const NSPoint point = [view_ convertPoint:event.locationInWindow fromView:nil];
    if (!IsWindowDragRegion({static_cast<float>(point.x), static_cast<float>(point.y)})) {
      ClearDragRegionDoubleClickState();
      return false;
    }
    const NSEventModifierFlags disallowed_modifiers =
        NSEventModifierFlagCommand | NSEventModifierFlagControl | NSEventModifierFlagShift;
    if (ShouldHandleMacTitleBarDoubleClick(
            custom_chrome_,
            static_cast<std::int64_t>(event.clickCount),
            (event.modifierFlags & disallowed_modifiers) != 0,
            last_drag_region_click_stationary_
        )) {
      ClearDragRegionDoubleClickState();
      HandleTitleBarDoubleClick();
      return true;
    }
    ClearDragRegionDoubleClickState();
    const NSPoint origin_before = window_.frame.origin;
    drag_region_window_moved_ = false;
    [window_ performWindowDragWithEvent:event];
    // Record a stationary first click so a follow-up clickCount == 2 triggers the title-bar action while
    // clicks after dragging or after clicking an interactive control do not misfire.
    if (IsInitialized() && window_ != nil && event.clickCount == 1 && !drag_region_window_moved_ &&
        NSEqualPoints(window_.frame.origin, origin_before)) {
      last_drag_region_click_stationary_ = true;
    }
    return true;
  }

  void UpdateWindowMetrics(Size viewport) {
    if (IsInitialized()) {
      const Size constrained_viewport{
          std::max(0.0F, viewport.width),
          std::max(0.0F, viewport.height),
      };
      UiWindow::SetWindowMetrics({
          .viewport = constrained_viewport,
          .title_bar = UpdateTitleBarLayout(constrained_viewport),
      });
    }
  }

  void WindowGeometryChanged() {
    if (view_ != nil) {
      UpdateWindowMetrics({static_cast<float>(view_.bounds.size.width), static_cast<float>(view_.bounds.size.height)});
    }
    SyncWindowMaximizedMinimized();
    SyncWindowPosition();
    InvalidateTextInputGeometry();
  }

  void SyncWindowMaximizedMinimized() {
    if (!IsInitialized() || window_ == nil) return;
    const bool fullscreen = (window_.styleMask & NSWindowStyleMaskFullScreen) != 0;
    UpdateWindowMaximized(!fullscreen && [window_ isZoomed]);
    UpdateWindowMinimized(window_.miniaturized);
  }

  void SyncWindowPosition() {
    if (!IsInitialized() || window_ == nil) return;
    const Rect outer = MacNSRectToTopLeft(window_.frame, MacPrimaryScreenHeight());
    UpdateWindowPosition(Point{outer.x, outer.y});
  }

  void SyncWindowDisplay() {
    if (!IsInitialized() || window_ == nil) return;
    NSScreen* screen = window_.screen;
    if (screen != nil) {
      UpdateWindowDisplay(
          MacDisplayInfoForScreen(screen, MacPrimaryScreenHeight(), screen == NSScreen.screens.firstObject));
    } else {
      UpdateWindowDisplay(std::nullopt);
    }
  }

  void CommitFrameAndInvalidate() {
    scheduled_frame_deadline_.reset();
    if (!IsInitialized()) {
      return;
    }
    frame_coordinator_.Commit([&] {
      const FrameCommit& commit = BuildFrameOrErrorPage();
      const bool composition_changed = platform_views_->Commit(view_, commit.render_frame);
      accessibility_->Commit(commit.semantic_frame);
      const bool repaint = frame_coordinator_.PaintInterrupted();
      if (repaint) {
        platform_views_->InvalidateSlices();
      }
      if (repaint || composition_changed) {
        [view_ setNeedsDisplay:YES];
        frame_coordinator_.MarkPaintPending();
      } else {
        HUXERUI_DISCARD(InvalidateDamage(commit.render_frame.damage));
      }
      if (commit.next_frame_deadline.has_value()) {
        RequestFrameAt(*commit.next_frame_deadline);
      }
    });
    FlushDeferredFrame();
  }

  void DrawCommittedFrame(CGContextRef context, NSRect dirty_rect) {
    if (frame_coordinator_.DeferPaintIfCommitting()) return;
    if (const auto deadline = platform_views_->DrawBase(context, NSRectToCGRect(dirty_rect), window_.opaque,
                                                       frame_scheduler_ != nil && view_ != nil)) {
      ScheduleFrame(*deadline);
    }
  }

  Result<Bitmap, SnapshotError> CaptureClientFrame(const RenderFrame& frame, Size viewport, float scale) override {
    if (!window_.visible || window_.miniaturized) {
      return Result<Bitmap, SnapshotError>::Failure(SnapshotError::Unavailable);
    }
    const auto background = window_.opaque ? Color::Rgb(247, 248, 250) : Color::Transparent();
    return OffscreenRenderer::Create()->RenderBitmap(frame, {0, 0, viewport.width, viewport.height}, scale, background);
  }

  NSView* HitTestPlatformView(Point point) const {
    if (!IsInitialized() || platform_views_ == nullptr) {
      return nil;
    }
    return platform_views_->HitTest(point);
  }

  void SynchronizePlatformViewFocus() {
    if (platform_views_ != nullptr && window_ != nil) {
      platform_views_->SynchronizeFocus(window_.firstResponder);
    }
  }

  void SynchronizePlatformViewFocus(NSResponder* responder) {
    if (platform_views_ != nullptr) {
      platform_views_->SynchronizeFocus(responder);
    }
  }

  bool BeginPlatformViewFocusTraversal(NSEvent* event) {
    if (platform_views_ == nullptr || window_ == nil || event == nil || event.type != NSEventTypeKeyDown ||
        event.isARepeat) {
      return false;
    }
    const KeyEvent key_event = MakeMacKeyEvent(event, KeyEventType::Down);
    if (key_event.key != Key::Tab) {
      return false;
    }
    return platform_views_->BeginFocusTraversal(window_.firstResponder, key_event.modifiers.shift);
  }

  void EndPlatformViewFocusTraversal() {
    if (platform_views_ != nullptr) {
      platform_views_->EndFocusTraversal();
    }
  }

  void InvalidateAppKitSurface() {
    if (view_ != nil) {
      [view_ setNeedsDisplay:YES];
    }
  }

  void UpdateResourceConfiguration() {
    if (IsInitialized()) {
      UiWindow::UpdateResourceConfiguration(Configuration());
    }
  }

  FontMetrics Metrics(const Font& font) override {
    return renderer_.Metrics(font);
  }

  TextRunMetrics
  MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options = {}) override {
    return renderer_.MeasureRun(text, style, options);
  }

  TextLayoutMetrics MeasureText(const huxerui::AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options = {}) override {
    return renderer_.MeasureText(text, style, max_width, options);
  }

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const huxerui::AttributedText& text, const TextStyle& style,
      float max_width, const TextLayoutOptions& options = {}) override {
    return renderer_.CreatePlatformTextLayout(text, style, max_width, options);
  }

  PlatformTextInput* TextInput() noexcept override {
    return text_input_.get();
  }

  NSTextInputContext* InputContext() const noexcept {
    return text_input_ ? text_input_->InputContext() : nil;
  }

  bool IsTextInputActive() const noexcept {
    return text_input_ && text_input_->IsActive();
  }

  bool HandleTextInputEvent(NSEvent* event) {
    return text_input_ && text_input_->HandleEvent(event);
  }

  void ApplicationActiveChanged(bool active) {
    UpdateWindowLifecycleState();
    if (text_input_) {
      text_input_->ApplicationActiveChanged(active);
    }
  }

  /// Publishes this NSWindow attachment's visibility, minimization, and key-window state on the main thread.
  void UpdateWindowLifecycleState() {
    if (!IsInitialized()) return;
    const auto state = window_ == nil || !window_.visible || window_.miniaturized || NSApplication.sharedApplication.hidden
        ? WindowLifecycleState::Background
        : window_.keyWindow && NSApplication.sharedApplication.active
            ? WindowLifecycleState::Active : WindowLifecycleState::Inactive;
    if (state != WindowLifecycleState::Background) RefreshSystemTheme();
    UiWindow::UpdateWindowLifecycleState(state);
  }

  void InvalidateTextInputGeometry() {
    if (text_input_) {
      text_input_->InvalidateGeometry();
    }
  }

  std::shared_ptr<FilePickerTransport> CreateFilePickerTransport() override {
    return CreateMacFilePickerTransport([this] { return window_; });
  }

  ResourceConfiguration Configuration() const {
    auto configuration = ApplicationRuntime().Resources()->Configuration();
    if (window_.screen != nil) configuration.display_scale = static_cast<float>(window_.screen.backingScaleFactor);
    return configuration;
  }

  NSArray* AccessibilityRootChildren() {
    return accessibility_ ? accessibility_->RootChildren() : @[];
  }

private:
  float SystemTitleBarHeight(Size viewport) const noexcept {
    if (window_ == nil || view_ == nil) {
      return 0.0F;
    }
    const NSRect content_layout = [view_ convertRect:window_.contentLayoutRect fromView:nil];
    const float height = static_cast<float>(NSMinY(content_layout));
    return std::isfinite(height) ? std::clamp(height, 0.0F, viewport.height) : 0.0F;
  }

  std::optional<Rect> SystemTitleBarControlBounds() const noexcept {
    if (window_ == nil || view_ == nil) {
      return std::nullopt;
    }
    NSRect bounds = NSZeroRect;
    bool has_bounds = false;
    const NSWindowButton button_types[] = {
        NSWindowCloseButton,
        NSWindowMiniaturizeButton,
        NSWindowZoomButton,
    };
    for (NSWindowButton button_type : button_types) {
      NSButton* button = [window_ standardWindowButton:button_type];
      if (button == nil || button.superview == nil || [button isHiddenOrHasHiddenAncestor]) {
        continue;
      }
      const NSRect converted = [view_ convertRect:button.bounds fromView:button];
      bounds = has_bounds ? NSUnionRect(bounds, converted) : converted;
      has_bounds = true;
    }
    if (!has_bounds) {
      return std::nullopt;
    }
    return Rect{
        static_cast<float>(bounds.origin.x),
        static_cast<float>(bounds.origin.y),
        static_cast<float>(bounds.size.width),
        static_cast<float>(bounds.size.height),
    };
  }

  void AlignSystemTitleBarControls(const Rect& control_bounds, float title_bar_height) {
    const float target_y = ResolveMacTitleBarControlOriginY(title_bar_height, control_bounds.height);
    const float delta_y = target_y - control_bounds.y;
    if (std::abs(delta_y) <= 0.01F) {
      return;
    }
    const NSWindowButton button_types[] = {
        NSWindowCloseButton,
        NSWindowMiniaturizeButton,
        NSWindowZoomButton,
    };
    for (NSWindowButton button_type : button_types) {
      NSButton* button = [window_ standardWindowButton:button_type];
      if (button == nil || button.superview == nil || [button isHiddenOrHasHiddenAncestor]) {
        continue;
      }
      NSPoint origin = [view_ convertPoint:button.frame.origin fromView:button.superview];
      origin.y += static_cast<CGFloat>(delta_y);
      [button setFrameOrigin:[button.superview convertPoint:origin fromView:view_]];
    }
  }

  std::optional<WindowTitleBarMetrics> UpdateTitleBarLayout(Size viewport) noexcept {
    if (!custom_chrome_ || (window_.styleMask & NSWindowStyleMaskFullScreen) != 0) {
      return std::nullopt;
    }
    const std::optional<Rect> system_controls = SystemTitleBarControlBounds();
    const WindowTitleBarMetrics metrics = ResolveMacTitleBarMetrics(
        custom_title_bar_height_,
        SystemTitleBarHeight(viewport),
        viewport,
        system_controls,
        window_ != nil && [window_ isZoomed]
    );
    if (system_controls.has_value()) {
      AlignSystemTitleBarControls(*system_controls, metrics.height);
    }
    return metrics;
  }

  void ScheduleFrame(double deadline) {
    if (frame_scheduler_ == nil) {
      return;
    }
    if (scheduled_frame_deadline_.has_value() && *scheduled_frame_deadline_ <= deadline) {
      return;
    }
    scheduled_frame_deadline_ = deadline;
    const double maximum_delay =
        static_cast<double>(std::numeric_limits<std::int64_t>::max()) / static_cast<double>(NSEC_PER_SEC);
    [frame_scheduler_ requestFrameAfter:std::min(std::max(0.0, deadline - Now()), maximum_delay)];
  }

  void FlushDeferredFrame() {
    if (const std::optional<double> deadline =
            frame_coordinator_.TakeDeferred(frame_scheduler_ != nil && view_ != nil)) {
      ScheduleFrame(*deadline);
    }
  }

  bool InvalidateDamage(const DamageRegion& damage) {
    if (view_ == nil) {
      return false;
    }
    if (damage.full) {
      [view_ setNeedsDisplay:YES];
      frame_coordinator_.MarkPaintPending();
      return true;
    }

    bool invalidated = false;
    for (const Rect& rect : damage.rects) {
      if (!std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.width) ||
          !std::isfinite(rect.height)) {
        [view_ setNeedsDisplay:YES];
        frame_coordinator_.MarkPaintPending();
        return true;
      }
      if (rect.IsEmpty()) {
        continue;
      }
      NSRect dirty_rect = NSIntersectionRect(NSMakeRect(rect.x, rect.y, rect.width, rect.height), view_.bounds);
      if (NSIsEmptyRect(dirty_rect)) {
        continue;
      }
      NSRect backing_rect = [view_ convertRectToBacking:dirty_rect];
      const CGFloat left = std::floor(NSMinX(backing_rect));
      const CGFloat top = std::floor(NSMinY(backing_rect));
      const CGFloat right = std::ceil(NSMaxX(backing_rect));
      const CGFloat bottom = std::ceil(NSMaxY(backing_rect));
      backing_rect = NSMakeRect(left, top, right - left, bottom - top);
      [view_ setNeedsDisplayInRect:[view_ convertRectFromBacking:backing_rect]];
      invalidated = true;
    }
    if (invalidated) {
      frame_coordinator_.MarkPaintPending();
    }
    return invalidated;
  }

  void ApplyContentSizeLimits() {
    if (window_ == nil) return;
    const auto [resolved_min, resolved_max] = ResolveMacContentSizeLimits(minimum_size_, maximum_size_);
    window_.contentMinSize = NSMakeSize(resolved_min.width, resolved_min.height);
    window_.contentMaxSize = NSMakeSize(resolved_max.width, resolved_max.height);
  }

  void EnforceCurrentSizeLimits() {
    if (window_ == nil || view_ == nil || [window_ isZoomed] || window_.miniaturized ||
        (window_.styleMask & NSWindowStyleMaskFullScreen) != 0) {
      return;
    }
    const Size current{
        static_cast<float>(view_.bounds.size.width),
        static_cast<float>(view_.bounds.size.height),
    };
    Size target = current;
    if (maximum_size_.has_value()) {
      target.width = std::min(target.width, maximum_size_->width);
      target.height = std::min(target.height, maximum_size_->height);
    }
    if (minimum_size_.has_value()) {
      target.width = std::max(target.width, minimum_size_->width);
      target.height = std::max(target.height, minimum_size_->height);
    }
    if (std::abs(target.width - current.width) > 0.5F || std::abs(target.height - current.height) > 0.5F) {
      HUXERUI_DISCARD(SetWindowClientSize(target));
    }
  }

  bool CenterWindowOnScreen(NSScreen* screen) {
    if (window_ == nil || screen == nil) return false;
    const NSRect work = screen.visibleFrame;
    const NSRect frame = window_.frame;
    const Point origin = MacCenteredOriginInWorkArea(
        {static_cast<float>(work.origin.x), static_cast<float>(work.origin.y),
         static_cast<float>(work.size.width), static_cast<float>(work.size.height)},
        {static_cast<float>(frame.size.width), static_cast<float>(frame.size.height)});
    [window_ setFrameOrigin:NSMakePoint(static_cast<CGFloat>(origin.x), static_cast<CGFloat>(origin.y))];
    return true;
  }

  AppKitRenderer renderer_;
  bool custom_chrome_ = false;
  bool borderless_ = false;
  bool activatable_ = true;
  float custom_title_bar_height_ = 0.0F;
  std::optional<Size> minimum_size_;
  std::optional<Size> maximum_size_;
  __strong NSWindow* window_ = nil;
  __strong HuxerUIView* view_ = nil;
  __strong HuxerUIWindowDelegate* delegate_ = nil;
  __strong HuxerUIFrameScheduler* frame_scheduler_ = nil;
  std::unique_ptr<MacTextInput> text_input_;
  std::unique_ptr<MacAccessibility> accessibility_;
  FrameCoordinator frame_coordinator_;
  std::unique_ptr<AppKitPlatformViews> platform_views_;
  std::optional<double> scheduled_frame_deadline_;
  bool performing_minimize_ = false;
  bool performing_close_ = false;
  bool fullscreen_transition_ = false;
  bool last_drag_region_click_stationary_ = false;
  bool drag_region_window_moved_ = false;
  std::optional<bool> pending_fullscreen_;
};

std::unique_ptr<UiWindow> MacRuntime::CreateUiWindow(ViewFactory content, const WindowOptions& options) {
  auto window = std::make_unique<MacUiWindow>();
  window->Initialize(*this, std::move(content), options);
  return window;
}

void MacRuntime::RefreshDisplays() {
  if (!IsInitialized() || stopped_) return;
  Runtime::UpdateDisplays(QueryDisplays());
  for (NSWindow* window in NSApplication.sharedApplication.windows) {
    id<NSWindowDelegate> delegate = window.delegate;
    if (![(id)delegate isKindOfClass:HuxerUIWindowDelegate.class]) continue;
    auto* ui = ((HuxerUIWindowDelegate*)delegate)->huxeruiWindow;
    if (ui == nullptr || !ui->IsInitialized()) continue;
    ExecutionGuard guard(InternalAccess::WindowExecution(*ui));
    ui->SyncWindowDisplay();
    ui->SyncWindowPosition();
  }
}

void MacRuntime::UpdateWindows() {
  for (NSWindow* window in NSApplication.sharedApplication.windows) {
    id<NSWindowDelegate> delegate = window.delegate;
    if (![(id)delegate isKindOfClass:HuxerUIWindowDelegate.class]) continue;
    auto* ui = ((HuxerUIWindowDelegate*)delegate)->huxeruiWindow;
    if (ui == nullptr || !ui->IsInitialized()) continue;
    ExecutionGuard guard(InternalAccess::WindowExecution(*ui));
    ui->ApplicationActiveChanged(NSApplication.sharedApplication.active);
  }
}

MacUiWindow* MacRuntime::ActiveMenuWindow() const {
  NSWindow* candidates[] = {NSApp.keyWindow, NSApp.mainWindow};
  for (NSWindow* window : candidates) {
    if (!window.visible || window.miniaturized) continue;
    id<NSWindowDelegate> delegate = window.delegate;
    if (![(id)delegate isKindOfClass:HuxerUIWindowDelegate.class]) continue;
    auto* target = ((HuxerUIWindowDelegate*)delegate)->huxeruiWindow;
    if (target && target->IsInitialized() && target->UsesSystemMenuBar() && &target->ApplicationRuntime() == this) {
      return target;
    }
  }
  return nullptr;
}

void MacRuntime::ScheduleMenuBarUpdate() noexcept {
  const auto application = menu_application_.lock();
  if (!IsInitialized() || !application || menu_bar_.pending) return;
  try {
    menu_bar_.pending = true;
    application->Post([this] {
      menu_bar_.pending = false;
      try {
        UpdateMenuBar();
      } catch (...) {
        ReportFailure(std::current_exception());
      }
    });
  } catch (...) {
    menu_bar_.pending = false;
  }
}

void MacRuntime::UpdateMenuBar() {
  const auto application = menu_application_.lock();
  if (!IsInitialized() || !application || !application->declaration) return;
  auto* window = ActiveMenuWindow();
  NSWindow* platform_window = window ? window->Window() : nil;
  auto model = window ? WindowService::AttachedMenuBar(*window) : nullptr;
  const auto& application_menus = application->declaration->options.menu_bar;
  if (!model && application_menus.empty()) {
    menu_bar_.Clear();
    return;
  }
  if (!menu_bar_.needs_update && menu_bar_.menu && menu_bar_.window == platform_window && menu_bar_.model == model) {
    return;
  }

  auto generation = std::make_shared<int>();
  const std::weak_ptr active_generation = generation;
  __weak NSWindow* original_window = platform_window;
  const std::weak_ptr original_model = model;
  NSMenu* main_menu = [[NSMenu alloc] initWithTitle:@""];
  NSMenu* windows_menu = nil;
  NSMenu* help_menu = nil;

  const auto title_for = [&](const StringVariant& label, const std::shared_ptr<ExecutionContext>& context) {
    const auto locale = ResolveResourceLocale(context ? context->environment : nullptr, *application->resources);
    const auto text = ResolveString(label, *application->resources, locale);
    if (text.empty()) throw std::invalid_argument("HuxerUI menu item label must not be empty");
    return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
  };

  const auto build_item = [&](const auto& self, const MenuItem& source,
                              const std::shared_ptr<ExecutionContext>& context, bool window_owned) -> NSMenuItem* {
    const auto entry = MenuBarModel::Inspect(source);
    NSString* title = title_for(entry.label, context);
    if (!entry.children.empty()) {
      NSMenuItem* heading = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
      NSMenu* submenu = [[NSMenu alloc] initWithTitle:title];
      for (const auto& child : entry.children) {
        const auto* item = MenuBarModel::AsItem(child);
        [submenu addItem:item ? self(self, *item, context, window_owned) : NSMenuItem.separatorItem];
      }
      heading.submenu = submenu;
      heading.enabled = entry.enabled;
      if (entry.role == MenuRole::Window) windows_menu = submenu;
      if (entry.role == MenuRole::Help) help_menu = submenu;
      return heading;
    }

    auto* item = [[HuxerUIAppKitMenuItem alloc] initWithTitle:title action:@selector(activate:) keyEquivalent:@""];
    item.target = item;
    item.enabled = entry.enabled;
    if (entry.checked) item.state = *entry.checked ? NSControlStateValueOn : NSControlStateValueOff;
    if (entry.shortcut) SetMenuKeyEquivalent(item, entry.shortcut->first, entry.shortcut->second);
    if (entry.editing_action) SetMenuKeyEquivalent(item, MenuBarModel::EditingKey(*entry.editing_action), {.meta = true});
    item->enabledCommand = [this, active_generation, original_window, original_model, window_owned, enabled = entry.enabled,
                            editing_action = entry.editing_action] {
      if (active_generation.expired() || !IsInitialized() || !enabled) return false;
      auto* current = ActiveMenuWindow();
      if (window_owned && (!current || current->Window() != original_window || original_model.expired() ||
                           WindowService::AttachedMenuBar(*current) != original_model.lock())) return false;
      return !editing_action || (current && current->CanPerformTextEditingAction(*editing_action));
    };
    item->invokeCommand = [this, source, context] {
      try {
        HUXERUI_DISCARD(MenuBarModel::Invoke(source, ActiveMenuWindow(), context));
      } catch (...) {
        ReportFailure(std::current_exception());
      }
    };
    return item;
  };

  const auto app_group = std::ranges::find_if(application_menus, [](const MenuItem& item) {
    return MenuBarModel::Inspect(item).role == MenuRole::Application;
  });
  if (app_group != application_menus.end()) {
    [main_menu addItem:build_item(build_item, *app_group, application->execution, false)];
  } else {
    NSString* name = NSProcessInfo.processInfo.processName;
    NSMenuItem* heading = [[NSMenuItem alloc] initWithTitle:name action:nil keyEquivalent:@""];
    heading.submenu = [[NSMenu alloc] initWithTitle:name];
    [heading.submenu addItemWithTitle:[@"About " stringByAppendingString:name]
                             action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [heading.submenu addItem:NSMenuItem.separatorItem];
    [heading.submenu addItemWithTitle:[@"Hide " stringByAppendingString:name] action:@selector(hide:) keyEquivalent:@"h"];
    [heading.submenu addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:) keyEquivalent:@"q"];
    [main_menu addItem:heading];
  }
  for (const auto& entry : model ? model->menus : application_menus) {
    if (MenuBarModel::Inspect(entry).role == MenuRole::Application) continue;
    const auto context = model ? model->context : window ? InternalAccess::WindowExecution(*window)
                                                        : application->execution;
    [main_menu addItem:build_item(build_item, entry, context, model != nullptr)];
  }

  NSApp.mainMenu = main_menu;
  NSApp.windowsMenu = windows_menu;
  NSApp.helpMenu = help_menu;
  menu_bar_.menu = main_menu;
  menu_bar_.window = platform_window;
  menu_bar_.model = std::move(model);
  menu_bar_.generation = std::move(generation);
  menu_bar_.needs_update = false;
}

namespace {

std::string ResolveMacExecutablePath() {
  std::uint32_t size = 0;
  HUXERUI_DISCARD(_NSGetExecutablePath(nullptr, &size));
  if (size > 0) {
    std::string path(size, '\0');
    if (_NSGetExecutablePath(path.data(), &size) == 0) {
      const std::size_t length = std::strlen(path.c_str());
      path.resize(length);
      if (!path.empty()) return path;
    }
  }
  NSString* bundle_executable = NSBundle.mainBundle.executablePath;
  const char* utf8 = bundle_executable != nil ? bundle_executable.UTF8String : nullptr;
  return utf8 != nullptr ? std::string(utf8) : std::string{};
}

std::string ResolveMacSingleInstanceIdentity() {
  NSString* bundle_id = NSBundle.mainBundle.bundleIdentifier;
  const char* bundle_utf8 = bundle_id != nil ? bundle_id.UTF8String : nullptr;
  return ResolvePosixSingleInstanceIdentity(
      {}, bundle_utf8 != nullptr ? std::string_view(bundle_utf8) : std::string_view{}, ResolveMacExecutablePath());
}

std::vector<std::string> CurrentMacStartupArguments() {
  std::vector<std::string> arguments;
  NSArray<NSString*>* raw = NSProcessInfo.processInfo.arguments;
  for (NSUInteger index = 1; index < raw.count; ++index) {
    const char* utf8 = raw[index].UTF8String;
    if (utf8 == nullptr || utf8[0] == '\0') continue;
    std::string value(utf8);
    if (value.starts_with("-psn_")) continue;
    arguments.push_back(std::move(value));
  }
  return arguments;
}

std::vector<ApplicationActivation> ParseMacForwardedArguments(std::span<const std::string> arguments) {
  if (arguments.empty()) {
    return {LaunchActivation{}};
  }
  NSMutableArray<NSURL*>* urls = [NSMutableArray arrayWithCapacity:arguments.size()];
  NSFileManager* file_manager = NSFileManager.defaultManager;
  for (const std::string& argument : arguments) {
    if (argument.empty()) {
      return {LaunchActivation{}};
    }
    NSString* text = [[NSString alloc] initWithBytes:argument.data()
                                              length:argument.size()
                                            encoding:NSUTF8StringEncoding];
    if (text == nil) {
      return {LaunchActivation{}};
    }
    if (std::optional<Uri> uri = Uri::Parse(argument)) {
      NSURL* url = [NSURL URLWithString:text];
      if (url == nil) {
        return {LaunchActivation{}};
      }
      [urls addObject:url];
      continue;
    }
    BOOL is_directory = NO;
    if (![file_manager fileExistsAtPath:text isDirectory:&is_directory] || is_directory) {
      return {LaunchActivation{}};
    }
    NSURL* file_url = [NSURL fileURLWithPath:text isDirectory:NO];
    if (file_url == nil) {
      return {LaunchActivation{}};
    }
    [urls addObject:file_url];
  }
  if (std::optional<std::vector<ApplicationActivation>> decoded = DecodeMacApplicationActivations(urls);
      decoded.has_value() && !decoded->empty()) {
    return std::move(*decoded);
  }
  return {LaunchActivation{}};
}

} // namespace

void MacRuntime::DrainSingleInstance() noexcept {
  if (!IsInitialized() || stopped_ || single_instance_ == nullptr) return;
  try {
    @autoreleasepool {
      for (const std::vector<std::string>& batch : single_instance_->DrainPendingConnections()) {
        for (ApplicationActivation& activation : ParseMacForwardedArguments(batch)) {
          Runtime::HandleApplicationActivation(std::move(activation));
        }
      }
    }
  } catch (...) {
    ReportFailure(std::current_exception());
  }
}

int RunPlatformApplication(const Application& application) {
  @autoreleasepool {
    // Keep the single-instance host alive past MacRuntime teardown so the lock releases after shutdown.
    std::unique_ptr<PosixSingleInstanceHost> single_instance;
    if (application.options.single_instance) {
      const std::string identity = ResolveMacSingleInstanceIdentity();
      NSString* temp_dir = NSTemporaryDirectory();
      const char* temp_utf8 = temp_dir != nil ? temp_dir.UTF8String : nullptr;
      const PosixSingleInstancePaths paths = ResolvePosixSingleInstancePaths(
          temp_utf8 != nullptr ? std::string_view(temp_utf8) : std::string_view{},
          static_cast<std::uint32_t>(geteuid()), FormatSingleInstanceHash(HashSingleInstanceIdentity(identity)));
      const std::vector<std::string> arguments = CurrentMacStartupArguments();
      single_instance = std::make_unique<PosixSingleInstanceHost>();
      if (single_instance->AcquireOrForward(paths, arguments) != PosixSingleInstanceAcquireResult::Primary) {
        return 0;
      }
    }
    MacRuntime runtime;
    runtime.Start(application);
    if (single_instance) {
      runtime.AttachSingleInstance(single_instance.get());
    }
    UseApplication().OpenWindow(application.root_factory, application.options.window);
    [NSApplication.sharedApplication run];
    runtime.RethrowFailure();
    return 0;
  }
}

} // namespace huxerui::detail

namespace huxerui::macos {

NSWindow* GetPlatformWindow(const WindowHandle& window) {
  auto* attachment = dynamic_cast<huxerui::detail::MacUiWindow*>(huxerui::detail::WindowService::AttachedWindow(window));
  return attachment ? attachment->Window() : nil;
}

} // namespace huxerui::macos

namespace huxerui::macos::detail {

NSWindow* GetAppKitWindow(UiWindow& ui_window) {
  auto* mac_window = dynamic_cast<huxerui::detail::MacUiWindow*>(&ui_window);
  if (mac_window == nullptr || mac_window->Window() == nil) {
    throw std::logic_error("HuxerUI macOS platform module requires an owning NSWindow");
  }
  return mac_window->Window();
}

} // namespace huxerui::macos::detail

@implementation HuxerUIWindow

- (BOOL)canBecomeKeyWindow {
  return (self.styleMask & NSWindowStyleMaskTitled) == 0 || [super canBecomeKeyWindow];
}

- (BOOL)canBecomeMainWindow {
  return (self.styleMask & NSWindowStyleMaskTitled) == 0 || [super canBecomeMainWindow];
}

- (void)sendEvent:(NSEvent*)event {
  id<NSWindowDelegate> delegate = self.delegate;
  auto* window = [(id)delegate isKindOfClass:HuxerUIWindowDelegate.class]
      ? ((HuxerUIWindowDelegate*)delegate)->huxeruiWindow : nullptr;
  huxerui::detail::ExecutionGuard guard(window == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*window));
  if (window == nullptr || !window->BeginPlatformViewFocusTraversal(event)) {
    [super sendEvent:event];
    return;
  }
  @try {
    [super sendEvent:event];
  } @finally {
    window->EndPlatformViewFocusTraversal();
  }
}

@end

@implementation HuxerUINonActivatingPanel

- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }

@end

@implementation HuxerUIView

- (NSDragOperation)draggingSession:(NSDraggingSession*)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  HUXERUI_UNUSED(session);
  return huxeruiOutgoingDrag && huxeruiOutgoingDrag->Active() &&
         (context == NSDraggingContextWithinApplication || huxeruiOutgoingDrag->Offer())
             ? NSDragOperationCopy : NSDragOperationNone;
}

- (void)draggingSession:(NSDraggingSession*)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation {
  HUXERUI_UNUSED(session);
  HUXERUI_UNUSED(point);
  auto drag = std::exchange(huxeruiOutgoingDrag, {});
  if (drag) {
    huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
        huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
    try {
      if (operation == NSDragOperationCopy) drag->FinishCopy();
      else drag->Finish(false);
    } catch (...) {}
  }
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [self draggingExited:nil];
  if (huxeruiWindow == nullptr || !(sender.draggingSourceOperationMask & NSDragOperationCopy)) {
    return NSDragOperationNone;
  }
  const NSPoint position = [self convertPoint:sender.draggingLocation fromView:nil];
  if (auto drag = huxerui::detail::LocalApplicationDrag(sender)) {
    huxeruiIncomingDrag = drag;
    try {
      return drag->Move(*huxeruiWindow, {static_cast<float>(position.x), static_cast<float>(position.y)})
                 ? NSDragOperationCopy : NSDragOperationNone;
    } catch (...) {
      [self draggingExited:nil];
      return NSDragOperationNone;
    }
  }
  huxeruiExternalDropHover = YES;
  ++huxeruiExternalDropSession;
  try {
    const bool accepted = huxeruiWindow->HandleExternalDragEntered(
        huxeruiExternalDropSession, huxerui::detail::MacDropOffer(sender.draggingPasteboard),
        {static_cast<float>(position.x), static_cast<float>(position.y)},
        huxerui::detail::MacDropFormats(sender.draggingPasteboard)
    );
    return accepted ? NSDragOperationCopy : NSDragOperationNone;
  } catch (...) {
    [self draggingExited:nil];
    return NSDragOperationNone;
  }
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)sender {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (!(sender.draggingSourceOperationMask & NSDragOperationCopy)) {
    [self draggingExited:nil];
    return NSDragOperationNone;
  }
  if (const auto drag = huxeruiIncomingDrag; drag && huxeruiWindow != nullptr) {
    const NSPoint position = [self convertPoint:sender.draggingLocation fromView:nil];
    try {
      return drag->Move(*huxeruiWindow, {static_cast<float>(position.x), static_cast<float>(position.y)})
                 ? NSDragOperationCopy : NSDragOperationNone;
    } catch (...) {
      [self draggingExited:nil];
      return NSDragOperationNone;
    }
  }
  if (!huxeruiExternalDropHover) {
    return [self draggingEntered:sender];
  }
  const NSPoint position = [self convertPoint:sender.draggingLocation fromView:nil];
  try {
    return huxeruiWindow != nullptr && huxeruiWindow->HandleExternalDragMoved(
        huxeruiExternalDropSession, huxerui::detail::MacDropOffer(sender.draggingPasteboard),
        {static_cast<float>(position.x), static_cast<float>(position.y)},
        huxerui::detail::MacDropFormats(sender.draggingPasteboard)
    ) ? NSDragOperationCopy : NSDragOperationNone;
  } catch (...) {
    [self draggingExited:nil];
    return NSDragOperationNone;
  }
}

- (void)draggingExited:(id<NSDraggingInfo>)sender {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (auto drag = std::exchange(huxeruiIncomingDrag, {}); drag && huxeruiWindow != nullptr) {
    try { drag->Leave(*huxeruiWindow); } catch (...) {}
  }
  if (huxeruiExternalDropHover && huxeruiWindow != nullptr) {
    huxeruiExternalDropHover = NO;
    try {
      huxeruiWindow->HandleExternalDragExited(huxeruiExternalDropSession);
    } catch (...) {
    }
  }
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (auto drag = std::exchange(huxeruiIncomingDrag, {})) {
    if (huxeruiWindow == nullptr || huxerui::detail::LocalApplicationDrag(sender) != drag) return NO;
    const NSPoint position = [self convertPoint:sender.draggingLocation fromView:nil];
    try {
      return drag->Drop(*huxeruiWindow, {static_cast<float>(position.x), static_cast<float>(position.y)});
    } catch (...) {
      return NO;
    }
  }
  if (huxeruiWindow == nullptr || !huxeruiExternalDropHover ||
      !(sender.draggingSourceOperationMask & NSDragOperationCopy)) {
    [self draggingExited:nil];
    return NO;
  }
  const NSPoint position = [self convertPoint:sender.draggingLocation fromView:nil];
  try {
    const bool accepted = huxeruiWindow->HandleExternalDrop(
        huxeruiExternalDropSession, huxerui::detail::MacDropOffer(sender.draggingPasteboard),
        {static_cast<float>(position.x), static_cast<float>(position.y)},
        [sender](auto done) { return huxerui::detail::CaptureMacFileDrop(sender.draggingPasteboard)(std::move(done)); },
        [sender](const auto& formats) {
          return huxerui::detail::CaptureMacContent(sender.draggingPasteboard, formats);
        },
        huxerui::detail::MacDropFormats(sender.draggingPasteboard));
    [self draggingExited:nil];
    return accepted;
  } catch (...) {
    [self draggingExited:nil];
    return NO;
  }
}

- (void)draggingEnded:(id<NSDraggingInfo>)sender {
  [self draggingExited:sender];
}

- (BOOL)isFlipped {
  return YES;
}

- (NSView*)hitTest:(NSPoint)point {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  const NSPoint local_point = self.superview == nil ? point : [self convertPoint:point fromView:self.superview];
  if (!NSPointInRect(local_point, self.bounds)) {
    return nil;
  }
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    NSView* platform_view = huxeruiWindow->HitTestPlatformView({
        static_cast<float>(local_point.x),
        static_cast<float>(local_point.y),
    });
    if (platform_view != nil) {
      return platform_view;
    }
  }
  return self;
}

- (BOOL)acceptsFirstResponder {
  return YES;
}

- (BOOL)becomeFirstResponder {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  const BOOL became_first_responder = [super becomeFirstResponder];
  if (became_first_responder && huxeruiWindow != nullptr) {
    huxeruiWindow->SynchronizePlatformViewFocus(self);
  }
  return became_first_responder;
}

- (BOOL)isAccessibilityElement {
  return NO;
}

- (NSArray*)accessibilityChildren {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  return huxeruiWindow == nullptr ? @[] : huxeruiWindow->AccessibilityRootChildren();
}

- (void)setFrameSize:(NSSize)newSize {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super setFrameSize:newSize];
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->WindowGeometryChanged();
    huxeruiWindow->CommitFrameAndInvalidate();
  }
}

- (void)setFrameOrigin:(NSPoint)newOrigin {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super setFrameOrigin:newOrigin];
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->InvalidateTextInputGeometry();
  }
}

- (void)setBoundsOrigin:(NSPoint)newOrigin {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super setBoundsOrigin:newOrigin];
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->InvalidateTextInputGeometry();
  }
}

- (void)viewDidMoveToWindow {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super viewDidMoveToWindow];
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->RefreshSystemTheme();
    huxeruiWindow->WindowGeometryChanged();
  }
}

- (void)viewDidMoveToSuperview {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super viewDidMoveToSuperview];
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->WindowGeometryChanged();
  }
}

- (void)viewDidChangeBackingProperties {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super viewDidChangeBackingProperties];
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->UpdateResourceConfiguration();
    huxeruiWindow->InvalidateAppKitSurface();
    huxeruiWindow->WindowGeometryChanged();
  }
}

- (void)viewDidChangeEffectiveAppearance {
  [super viewDidChangeEffectiveAppearance];
  if (huxeruiWindow != nullptr) huxeruiWindow->RefreshSystemTheme();
}

- (void)resourceConfigurationDidChange:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->UpdateResourceConfiguration();
  }
}

- (NSTextInputContext*)inputContext {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    NSTextInputContext* context = huxeruiWindow->InputContext();
    if (context != nil) {
      return context;
    }
  }
  return [super inputContext];
}

- (void)updateTrackingAreas {
  if (huxeruiTrackingArea != nil) {
    [self removeTrackingArea:huxeruiTrackingArea];
  }
  huxeruiTrackingArea = [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                     options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved |
                                                             NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect
                                                       owner:self
                                                    userInfo:nil];
  [self addTrackingArea:huxeruiTrackingArea];
  [super updateTrackingAreas];
}

- (void)resetCursorRects {
  [super resetCursorRects];
  [self addCursorRect:self.bounds cursor:huxeruiPointerCursor != nil ? huxeruiPointerCursor : NSCursor.arrowCursor];
}

- (void)setHuxerUIPointerCursor:(NSCursor*)cursor {
  NSCursor* resolved = cursor != nil ? cursor : NSCursor.arrowCursor;
  if (huxeruiPointerCursor == resolved) {
    return;
  }
  huxeruiPointerCursor = resolved;
  [self.window invalidateCursorRectsForView:self];
}

- (void)commitHuxerUIFrame {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->CommitFrameAndInvalidate();
  }
}

- (void)drawRect:(NSRect)dirtyRect {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  [super drawRect:dirtyRect];
  if (huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return;
  }

  CGContextRef context = NSGraphicsContext.currentContext.CGContext;
  huxeruiWindow->DrawCommittedFrame(context, dirtyRect);
}

- (void)sendPointerEvent:(NSEvent*)event type:(huxerui::PointerEventType)type {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return;
  }

  const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
  huxeruiPointerPosition = point;
  huxeruiWindow->HandlePointerEvent({
      type,
      0,
      {
          static_cast<float>(point.x),
          static_cast<float>(point.y),
      },
      huxerui::PointerDeviceKind::Mouse,
      type == huxerui::PointerEventType::Down || type == huxerui::PointerEventType::Up
          ? MacPointerButton(event.buttonNumber)
          : huxerui::PointerButton::None,
      type == huxerui::PointerEventType::Cancel
          ? huxerui::PointerButton::None
          : MacPressedButtons(NSEvent.pressedMouseButtons),
      {(event.modifierFlags & NSEventModifierFlagShift) != 0,
       (event.modifierFlags & NSEventModifierFlagControl) != 0,
       (event.modifierFlags & NSEventModifierFlagOption) != 0,
       (event.modifierFlags & NSEventModifierFlagCommand) != 0},
  });
}

- (void)cancelPointer {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return;
  }
  huxeruiDragPress = nil;
  if (huxeruiOutgoingDrag) return;
  huxeruiWindow->HandlePointerEvent({
      huxerui::PointerEventType::Cancel,
      0,
      {
          static_cast<float>(huxeruiPointerPosition.x),
          static_cast<float>(huxeruiPointerPosition.y),
      },
      huxerui::PointerDeviceKind::Mouse,
      huxerui::PointerButton::None,
      huxerui::PointerButton::None,
  });
}

- (void)cancelTrackpadTransform {
  const BOOL wasConsumed = huxeruiTransformConsumed;
  huxeruiMagnifyActive = NO;
  huxeruiRotateActive = NO;
  huxeruiTransformConsumed = NO;
  if (!wasConsumed || huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return;
  }
  HUXERUI_DISCARD(huxeruiWindow->HandleTransformInput({
      huxerui::TransformInputPhase::Cancel,
      {
          static_cast<float>(huxeruiTransformPosition.x),
          static_cast<float>(huxeruiTransformPosition.y),
      },
      {},
      1.0F,
      0.0F,
      huxerui::PointerDeviceKind::Trackpad,
      {},
  }));
}

- (BOOL)sendKeyEvent:(NSEvent*)event type:(huxerui::KeyEventType)type {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return NO;
  }
  return huxeruiWindow->HandleKeyEvent(huxerui::detail::MakeMacKeyEvent(event, type));
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event {
  return [self.window isKindOfClass:HuxerUINonActivatingPanel.class] || [super acceptsFirstMouse:event];
}

- (void)mouseDown:(NSEvent*)event {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->HandleWindowDragRegionMouseDown(event)) {
    return;
  }
  huxeruiDragPress = event;
  if (self.window.canBecomeKeyWindow) [self.window makeFirstResponder:self];
  [self sendPointerEvent:event type:huxerui::PointerEventType::Down];
}

- (void)mouseMoved:(NSEvent*)event {
  [self sendPointerEvent:event type:huxerui::PointerEventType::Move];
}

- (void)mouseDragged:(NSEvent*)event {
  [self sendPointerEvent:event type:huxerui::PointerEventType::Move];
}

- (void)mouseExited:(NSEvent*)event {
  [self cancelPointer];
}

- (void)mouseUp:(NSEvent*)event {
  huxeruiDragPress = nil;
  [self sendPointerEvent:event type:huxerui::PointerEventType::Up];
}

- (void)rightMouseDown:(NSEvent*)event {
  if (huxeruiWindow != nullptr) huxeruiWindow->ClearDragRegionDoubleClickState();
  if (self.window.canBecomeKeyWindow) [self.window makeFirstResponder:self];
  [self sendPointerEvent:event type:huxerui::PointerEventType::Down];
}

- (void)rightMouseDragged:(NSEvent*)event {
  [self sendPointerEvent:event type:huxerui::PointerEventType::Move];
}

- (void)rightMouseUp:(NSEvent*)event {
  [self sendPointerEvent:event type:huxerui::PointerEventType::Up];
}

- (void)otherMouseDown:(NSEvent*)event {
  if (huxeruiWindow != nullptr) huxeruiWindow->ClearDragRegionDoubleClickState();
  if (self.window.canBecomeKeyWindow) [self.window makeFirstResponder:self];
  [self sendPointerEvent:event type:huxerui::PointerEventType::Down];
}

- (void)otherMouseDragged:(NSEvent*)event {
  [self sendPointerEvent:event type:huxerui::PointerEventType::Move];
}

- (void)otherMouseUp:(NSEvent*)event {
  [self sendPointerEvent:event type:huxerui::PointerEventType::Up];
}

- (BOOL)performKeyEquivalent:(NSEvent*)event {
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized() &&
      static_cast<huxerui::detail::MacRuntime&>(huxeruiWindow->ApplicationRuntime()).HasSystemMenuBar()) {
    const auto key = huxerui::detail::MakeMacKeyEvent(event, huxerui::KeyEventType::Down);
    const bool editing = key.modifiers == huxerui::KeyModifiers{.meta = true} &&
        (key.key == huxerui::Key::A || key.key == huxerui::Key::C ||
         key.key == huxerui::Key::V || key.key == huxerui::Key::X);
    const bool configured = huxerui::detail::WindowService::HasMenuShortcut(*huxeruiWindow, key);
    if (editing || configured) {
      huxerui::detail::ExecutionGuard guard(huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
      const bool handled = huxeruiWindow->IsTextInputActive() ? huxeruiWindow->HandleTextInputEvent(event)
                                                             : huxeruiWindow->HandleKeyEvent(key);
      return handled || (configured && key.repeat);
    }
  }
  return [super performKeyEquivalent:event];
}

- (void)keyDown:(NSEvent*)event {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsTextInputActive()) {
    if (!huxeruiWindow->HandleTextInputEvent(event)) {
      [super keyDown:event];
    }
    return;
  }
  if (![self sendKeyEvent:event type:huxerui::KeyEventType::Down]) {
    [super keyDown:event];
  }
}

- (void)keyUp:(NSEvent*)event {
  if (![self sendKeyEvent:event type:huxerui::KeyEventType::Up]) {
    [super keyUp:event];
  }
}

- (void)flagsChanged:(NSEvent*)event {
  const huxerui::KeyEvent key_event = huxerui::detail::MakeMacKeyEvent(event, huxerui::KeyEventType::Down);
  NSEventModifierFlags modifier_flag = 0;
  std::uint8_t modifier_bit = 0;
  switch (key_event.key) {
  case huxerui::Key::ShiftLeft:
    modifier_bit = 1U << 0U;
    modifier_flag = NSEventModifierFlagShift;
    break;
  case huxerui::Key::ShiftRight:
    modifier_bit = 1U << 1U;
    modifier_flag = NSEventModifierFlagShift;
    break;
  case huxerui::Key::ControlLeft:
    modifier_bit = 1U << 2U;
    modifier_flag = NSEventModifierFlagControl;
    break;
  case huxerui::Key::ControlRight:
    modifier_bit = 1U << 3U;
    modifier_flag = NSEventModifierFlagControl;
    break;
  case huxerui::Key::AltLeft:
    modifier_bit = 1U << 4U;
    modifier_flag = NSEventModifierFlagOption;
    break;
  case huxerui::Key::AltRight:
    modifier_bit = 1U << 5U;
    modifier_flag = NSEventModifierFlagOption;
    break;
  case huxerui::Key::MetaLeft:
    modifier_bit = 1U << 6U;
    modifier_flag = NSEventModifierFlagCommand;
    break;
  case huxerui::Key::MetaRight:
    modifier_bit = 1U << 7U;
    modifier_flag = NSEventModifierFlagCommand;
    break;
  default:
    break;
  }

  if (key_event.key == huxerui::Key::CapsLock) {
    const huxerui::KeyEventType type = (event.modifierFlags & NSEventModifierFlagCapsLock) != 0
                                           ? huxerui::KeyEventType::Down
                                           : huxerui::KeyEventType::Up;
    if (![self sendKeyEvent:event type:type]) {
      [super flagsChanged:event];
    }
    return;
  }
  if (modifier_bit == 0) {
    [super flagsChanged:event];
    return;
  }
  const bool was_down = (huxeruiModifierKeys & modifier_bit) != 0;
  const bool aggregate_down = (event.modifierFlags & modifier_flag) != 0;
  const bool is_down = aggregate_down && !was_down;
  if (is_down) {
    huxeruiModifierKeys |= modifier_bit;
  } else {
    huxeruiModifierKeys &= static_cast<std::uint8_t>(~modifier_bit);
  }
  if (![self sendKeyEvent:event type:is_down ? huxerui::KeyEventType::Down : huxerui::KeyEventType::Up]) {
    [super flagsChanged:event];
  }
}

- (void)cancelOperation:(id)sender {
  [self cancelPointer];
}

- (void)viewWillMoveToWindow:(NSWindow*)newWindow {
  if (newWindow == nil) {
    [self cancelPointer];
    [self cancelTrackpadTransform];
    huxeruiModifierKeys = 0;
  }
  [super viewWillMoveToWindow:newWindow];
}

- (BOOL)handleTrackpadTransform:(NSEvent*)event isRotate:(BOOL)isRotate {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return NO;
  }

  const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
  const huxerui::Point position{
      static_cast<float>(point.x),
      static_cast<float>(point.y),
  };
  const huxerui::KeyModifiers modifiers{
      (event.modifierFlags & NSEventModifierFlagShift) != 0,
      (event.modifierFlags & NSEventModifierFlagControl) != 0,
      (event.modifierFlags & NSEventModifierFlagOption) != 0,
      (event.modifierFlags & NSEventModifierFlagCommand) != 0,
  };
  const float scale = isRotate ? 1.0F : std::clamp(1.0F + static_cast<float>(event.magnification), 0.01F, 100.0F);
  const float rotation =
      isRotate ? static_cast<float>(-event.rotation * (std::numbers::pi / 180.0)) : 0.0F;

  const NSEventPhase phase = event.phase;
  BOOL& channelActive = isRotate ? huxeruiRotateActive : huxeruiMagnifyActive;
  const BOOL hadAny = huxeruiMagnifyActive || huxeruiRotateActive;

  if (phase == NSEventPhaseBegan || (!channelActive && (phase == NSEventPhaseChanged || phase == NSEventPhaseNone))) {
    channelActive = YES;
    huxeruiTransformPosition = point;
    if (!hadAny) {
      huxeruiTransformConsumed = huxeruiWindow->HandleTransformInput({
          huxerui::TransformInputPhase::Begin,
          position,
          {},
          scale,
          rotation,
          huxerui::PointerDeviceKind::Trackpad,
          modifiers,
      }) ? YES : NO;
    } else if (huxeruiTransformConsumed) {
      huxeruiTransformConsumed = huxeruiWindow->HandleTransformInput({
          huxerui::TransformInputPhase::Update,
          position,
          {},
          scale,
          rotation,
          huxerui::PointerDeviceKind::Trackpad,
          modifiers,
      }) ? YES : NO;
    }
    return huxeruiTransformConsumed;
  }

  if (phase == NSEventPhaseEnded || phase == NSEventPhaseCancelled) {
    channelActive = NO;
    huxeruiTransformPosition = point;
    const BOOL hasAny = huxeruiMagnifyActive || huxeruiRotateActive;
    if (!huxeruiTransformConsumed) {
      return NO;
    }
    if (hasAny) {
      huxeruiTransformConsumed = huxeruiWindow->HandleTransformInput({
          huxerui::TransformInputPhase::Update,
          position,
          {},
          scale,
          rotation,
          huxerui::PointerDeviceKind::Trackpad,
          modifiers,
      }) ? YES : NO;
      return YES;
    }
    huxeruiTransformConsumed = NO;
    HUXERUI_DISCARD(huxeruiWindow->HandleTransformInput({
        phase == NSEventPhaseCancelled ? huxerui::TransformInputPhase::Cancel : huxerui::TransformInputPhase::End,
        position,
        {},
        scale,
        rotation,
        huxerui::PointerDeviceKind::Trackpad,
        modifiers,
    }));
    return YES;
  }

  huxeruiTransformPosition = point;
  if (!huxeruiTransformConsumed) {
    return NO;
  }
  huxeruiTransformConsumed = huxeruiWindow->HandleTransformInput({
      huxerui::TransformInputPhase::Update,
      position,
      {},
      scale,
      rotation,
      huxerui::PointerDeviceKind::Trackpad,
      modifiers,
  }) ? YES : NO;
  return huxeruiTransformConsumed;
}

- (void)magnifyWithEvent:(NSEvent*)event {
  if (![self handleTrackpadTransform:event isRotate:NO]) {
    [super magnifyWithEvent:event];
  }
}

- (void)rotateWithEvent:(NSEvent*)event {
  if (![self handleTrackpadTransform:event isRotate:YES]) {
    [super rotateWithEvent:event];
  }
}

- (void)scrollWheel:(NSEvent*)event {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow == nullptr || !huxeruiWindow->IsInitialized()) {
    return;
  }

  const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
  const float scale = event.hasPreciseScrollingDeltas ? 1.0F : 12.0F;
  const bool momentum = event.momentumPhase != NSEventPhaseNone;
  const NSEventPhase phase = momentum ? event.momentumPhase : event.phase;
  if (phase == NSEventPhaseMayBegin) return;

  huxerui::ScrollInputEvent input{
      {static_cast<float>(point.x), static_cast<float>(point.y)},
      static_cast<float>(-event.scrollingDeltaX) * scale,
      static_cast<float>(-event.scrollingDeltaY) * scale,
      {
          (event.modifierFlags & NSEventModifierFlagShift) != 0,
          (event.modifierFlags & NSEventModifierFlagControl) != 0,
          (event.modifierFlags & NSEventModifierFlagOption) != 0,
          (event.modifierFlags & NSEventModifierFlagCommand) != 0,
      },
  };
  if (phase != NSEventPhaseNone) {
    input.kind = momentum ? huxerui::ScrollInputKind::Momentum : huxerui::ScrollInputKind::Gesture;
    if (phase & NSEventPhaseCancelled) {
      input.phase = huxerui::ScrollPhase::Cancel;
    } else if (phase & NSEventPhaseEnded) {
      input.phase = huxerui::ScrollPhase::End;
      input.platform_momentum = !momentum;
    } else if (phase & NSEventPhaseBegan) {
      input.phase = huxerui::ScrollPhase::Begin;
    }
  }
  const huxerui::Point consumed = huxeruiWindow->HandleScrollInput(input);
  if (consumed.x == 0.0F && consumed.y == 0.0F) {
    [super scrollWheel:event];
  }
}

@end

@implementation HuxerUIApplicationDelegate

- (void)userNotificationCenter:(UNUserNotificationCenter*)center
       willPresentNotification:(UNNotification*)notification
         withCompletionHandler:(void (^)(UNNotificationPresentationOptions options))completionHandler {
  completionHandler(huxerui::detail::MacLocalNotificationPresentationOptions(notification.request));
}

- (void)userNotificationCenter:(UNUserNotificationCenter*)center
    didReceiveNotificationResponse:(UNNotificationResponse*)response
             withCompletionHandler:(void (^)(void))completionHandler {
  std::optional<huxerui::NotificationActivation> activation =
      huxerui::detail::DecodeMacLocalNotificationActivation(response.notification.request, response.actionIdentifier);
  if (!activation.has_value()) {
    completionHandler();
    return;
  }

  if ([NSThread isMainThread]) {
    if (huxeruiApplicationRuntime != nullptr) {
      huxeruiApplicationRuntime->HandleNotificationActivation(std::move(*activation));
    }
    completionHandler();
    return;
  }

  // Retain the complete snapshot across the dispatch boundary, including application data.
  const huxerui::NotificationActivation notification_activation = std::move(*activation);
  dispatch_async(dispatch_get_main_queue(), ^{
    if (huxeruiApplicationRuntime != nullptr) {
      huxeruiApplicationRuntime->HandleNotificationActivation(notification_activation);
    }
    completionHandler();
  });
}

- (void)application:(NSApplication*)application openURLs:(NSArray<NSURL*>*)urls {
  if (huxeruiApplicationRuntime != nullptr) {
    huxeruiApplicationRuntime->OpenURLs(urls);
  }
}

- (BOOL)applicationShouldHandleReopen:(NSApplication*)sender hasVisibleWindows:(BOOL)flag {
  HUXERUI_UNUSED(sender);
  if (!flag && huxeruiApplicationRuntime != nullptr) {
    huxeruiApplicationRuntime->HandleReopen();
  }
  return YES;
}

- (void)applicationDidBecomeActive:(NSNotification*)notification {
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateLifecycleState();
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateWindows();
}

- (void)applicationDidResignActive:(NSNotification*)notification {
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateLifecycleState();
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateWindows();
}

- (void)applicationDidHide:(NSNotification*)notification {
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateLifecycleState();
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateWindows();
}

- (void)applicationDidUnhide:(NSNotification*)notification {
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateLifecycleState();
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateWindows();
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
  return huxeruiApplicationRuntime == nullptr ? NSTerminateNow : huxeruiApplicationRuntime->ShouldTerminate();
}

- (void)resourceConfigurationDidChange:(NSNotification*)notification {
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->UpdateResourceConfiguration();
}

- (void)screenParametersDidChange:(NSNotification*)notification {
  if (huxeruiApplicationRuntime != nullptr) huxeruiApplicationRuntime->RefreshDisplays();
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender {
  return NO;
}

@end

@implementation HuxerUIWindowDelegate

- (void)windowWillClose:(NSNotification*)notification {
  if (huxeruiWindow == nullptr) return;
  huxerui::detail::ExecutionGuard guard(huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  huxeruiWindow->NativeWindowClosed();
}

- (BOOL)windowShouldClose:(NSWindow*)sender {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  return huxeruiWindow == nullptr || huxeruiWindow->AllowWindowRequest(huxerui::WindowCommand::Close);
}

- (BOOL)windowShouldMiniaturize:(NSWindow*)sender {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  return huxeruiWindow == nullptr || huxeruiWindow->AllowWindowRequest(huxerui::WindowCommand::Minimize);
}

- (void)windowDidMove:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->NoteWindowMoved();
    huxeruiWindow->InvalidateTextInputGeometry();
  }
}

- (void)windowDidUpdate:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->SynchronizePlatformViewFocus();
  }
}

- (void)windowDidResize:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->ClearDragRegionDoubleClickState();
    huxeruiWindow->WindowGeometryChanged();
  }
}

- (void)windowDidChangeScreen:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->UpdateResourceConfiguration();
    huxeruiWindow->WindowGeometryChanged();
    huxeruiWindow->SyncWindowDisplay();
  }
}

- (void)windowWillEnterFullScreen:(NSNotification*)notification {
  if (huxeruiWindow != nullptr) huxeruiWindow->FullscreenTransitionStarted();
}

- (void)windowWillExitFullScreen:(NSNotification*)notification {
  if (huxeruiWindow != nullptr) huxeruiWindow->FullscreenTransitionStarted();
}

- (void)windowDidEnterFullScreen:(NSNotification*)notification {
  if (huxeruiWindow != nullptr) huxeruiWindow->FullscreenTransitionFinished(true);
}

- (void)windowDidExitFullScreen:(NSNotification*)notification {
  if (huxeruiWindow != nullptr) huxeruiWindow->FullscreenTransitionFinished(false);
}

- (void)windowDidFailToEnterFullScreen:(NSWindow*)window {
  if (huxeruiWindow != nullptr) huxeruiWindow->FullscreenTransitionFinished(std::nullopt);
}

- (void)windowDidFailToExitFullScreen:(NSWindow*)window {
  if (huxeruiWindow != nullptr) huxeruiWindow->FullscreenTransitionFinished(std::nullopt);
}

- (void)windowDidBecomeKey:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->UpdateWindowLifecycleState();
    huxeruiWindow->SystemMenuBarChanged();
  }
}

- (void)windowDidResignKey:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->ClearDragRegionDoubleClickState();
    huxeruiWindow->UpdateWindowLifecycleState();
    huxeruiWindow->SystemMenuBarChanged();
  }
}

- (void)windowDidBecomeMain:(NSNotification*)notification {
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) huxeruiWindow->SystemMenuBarChanged();
}

- (void)windowDidResignMain:(NSNotification*)notification {
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) huxeruiWindow->SystemMenuBarChanged();
}

- (void)windowDidMiniaturize:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->UpdateWindowLifecycleState();
    huxeruiWindow->SyncWindowMaximizedMinimized();
  }
}

- (void)windowDidDeminiaturize:(NSNotification*)notification {
  huxerui::detail::ExecutionGuard guard(huxeruiWindow == nullptr ? nullptr :
      huxerui::detail::InternalAccess::WindowExecution(*huxeruiWindow));
  if (huxeruiWindow != nullptr && huxeruiWindow->IsInitialized()) {
    huxeruiWindow->UpdateWindowLifecycleState();
    huxeruiWindow->SyncWindowMaximizedMinimized();
  }
}

@end
