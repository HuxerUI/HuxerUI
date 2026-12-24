#include "appkit_renderer.h"
#include "internal_access.h"

#import <AppKit/AppKit.h>
#import <CoreImage/CoreImage.h>
#import <CoreText/CoreText.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>
#import <MetalPerformanceShaders/MetalPerformanceShaders.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <concepts>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "macos_external_texture_internal.h"
#include "graphics/bitmap_internal.h"
#include "graphics/path_internal.h"
#include "graphics/paint_internal.h"
#include "resources/resource_internal.h"
#include "graphics/shadow_internal.h"
#include "text/text_internal.h"
#include "text/font_internal.h"
#include "macros_internal.h"

namespace huxerui::detail {

namespace {

template <typename T> class CFRef {
public:
  explicit CFRef(T value = nullptr) noexcept : value_(value) {}

  ~CFRef() {
    if (value_ != nullptr) {
      CFRelease(value_);
    }
  }

  CFRef(const CFRef&) = delete;
  CFRef& operator=(const CFRef&) = delete;

  CFRef(CFRef&& other) noexcept : value_(std::exchange(other.value_, nullptr)) {}

  CFRef& operator=(CFRef&& other) noexcept {
    if (this != &other) {
      if (value_ != nullptr) {
        CFRelease(value_);
      }
      value_ = std::exchange(other.value_, nullptr);
    }
    return *this;
  }

  T Get() const noexcept {
    return value_;
  }

private:
  T value_ = nullptr;
};

CFRef<CGImageRef> DecodeImage(const ImageAsset& image) {
  const auto bytes = image.EncodedBytes();
  if (bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<CFIndex>::max())) {
    return CFRef<CGImageRef>{};
  }
  CFRef<CFDataRef> data{CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(bytes.data()),
                                    static_cast<CFIndex>(bytes.size()))};
  CFRef<CGImageSourceRef> source{data.Get() ? CGImageSourceCreateWithData(data.Get(), nullptr) : nullptr};
  return CFRef<CGImageRef>{source.Get() ? CGImageSourceCreateImageAtIndex(source.Get(), 0, nullptr) : nullptr};
}

CFRef<CGImageRef> CreateBitmapImage(const Bitmap& bitmap) {
  auto retained = std::make_unique<Bitmap>(bitmap);
  const auto bytes = retained->Pixels();
  CFRef<CGDataProviderRef> provider{CGDataProviderCreateWithData(
      retained.get(), bytes.data(), bytes.size(), [](void* owner, const void*, std::size_t) {
        delete static_cast<Bitmap*>(owner);
      })};
  if (!provider.Get()) return CFRef<CGImageRef>{};
  retained.release();
  CFRef<CGColorSpaceRef> color_space{CGColorSpaceCreateWithName(kCGColorSpaceSRGB)};
  if (!color_space.Get()) return CFRef<CGImageRef>{};
  return CFRef<CGImageRef>{CGImageCreate(
      bitmap.PixelWidth(), bitmap.PixelHeight(), 8, 32, static_cast<std::size_t>(bitmap.PixelWidth()) * 4,
      color_space.Get(), kCGBitmapByteOrder32Big | static_cast<CGBitmapInfo>(kCGImageAlphaLast),
      provider.Get(), nullptr, false,
      kCGRenderingIntentDefault
  )};
}

CFRef<CGGradientRef> CreateGradient(const std::vector<GradientStop>& stops) {
  std::vector<CGFloat> components;
  std::vector<CGFloat> locations;
  components.reserve(stops.size() * 4);
  locations.reserve(stops.size());
  for (const GradientStop& stop : stops) {
    components.push_back(stop.color.red);
    components.push_back(stop.color.green);
    components.push_back(stop.color.blue);
    components.push_back(stop.color.alpha);
    locations.push_back(stop.offset);
  }
  CFRef<CGColorSpaceRef> color_space(CGColorSpaceCreateDeviceRGB());
  return CFRef<CGGradientRef>(CGGradientCreateWithColorComponents(
      color_space.Get(), components.data(), locations.data(), stops.size()
  ));
}

void ClipGradientRect(CGContextRef context, Rect rect, float corner_radius) {
  const CGRect native = CGRectMake(rect.x, rect.y, rect.width, rect.height);
  if (corner_radius <= 0.0F) {
    CGContextClipToRect(context, native);
    return;
  }
  CFRef<CGPathRef> path(CGPathCreateWithRoundedRect(native, corner_radius, corner_radius, nullptr));
  CGContextAddPath(context, path.Get());
  CGContextClip(context);
}

template <class Gradient> void ConcatGradientTransform(CGContextRef context, Rect rect, const Gradient& gradient) {
  const Transform2D transform = ResolveGradientTransform(rect, gradient);
  CGContextConcatCTM(
      context, CGAffineTransformMake(transform.m11, transform.m12, transform.m21, transform.m22,
                                     transform.translate_x, transform.translate_y)
  );
}

void DrawGradient(CGContextRef context, Rect bounds, const LinearGradient& value) {
  const CFRef<CGGradientRef> gradient = CreateGradient(value.stops);
  if (gradient.Get() == nullptr) {
    return;
  }
  ConcatGradientTransform(context, bounds, value);
  CGContextDrawLinearGradient(context, gradient.Get(), CGPointMake(value.start.x, value.start.y),
                              CGPointMake(value.end.x, value.end.y),
                              kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
}

void DrawGradient(CGContextRef context, Rect bounds, const RadialGradient& value) {
  const CFRef<CGGradientRef> gradient = CreateGradient(value.stops);
  if (gradient.Get() == nullptr) {
    return;
  }
  const CGPoint center = CGPointMake(value.center.x, value.center.y);
  ConcatGradientTransform(context, bounds, value);
  CGContextDrawRadialGradient(context, gradient.Get(), center, 0.0, center, value.radius.width,
                              kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation);
}

void CombineHash(std::size_t& seed, std::size_t value) noexcept {
  seed ^= value + 0x9e3779b9U + (seed << 6U) + (seed >> 2U);
}

std::size_t HashFont(const Font& font) noexcept {
  std::size_t result = HashFontFamily(font.Family());
  CombineHash(result, std::hash<float>{}(font.Size()));
  CombineHash(result, std::hash<FontWeight>{}(font.Weight()));
  CombineHash(result, std::hash<FontSlant>{}(font.Slant()));
  return result;
}

std::size_t HashShaping(const TextShapingOptions& shaping) noexcept {
  std::size_t result = std::hash<TextDirection>{}(shaping.direction);
  CombineHash(result, std::hash<std::string>{}(shaping.locale));
  return result;
}

CFStringRef CreateString(std::string_view text) {
  return CFStringCreateWithBytes(
      kCFAllocatorDefault,
      reinterpret_cast<const UInt8*>(text.data()),
      static_cast<CFIndex>(text.size()),
      kCFStringEncodingUTF8,
      false
  );
}

CTFontRef CreateFont(const Font& font) {
  if (auto face = ResolveFontFace(font)) {
    // The provider keeps bytes alive for native fonts and layouts that outlive their renderer cache.
    auto* owner = new std::shared_ptr<const FontFaceData>(face);
    CGDataProviderRef provider = CGDataProviderCreateWithData(owner, face->bytes.data(), face->bytes.size(),
        [](void* info, const void*, size_t) { delete static_cast<std::shared_ptr<const FontFaceData>*>(info); });
    if (!provider) delete owner;
    CGFontRef graphics_font = provider ? CGFontCreateWithDataProvider(provider) : nullptr;
    if (provider) CGDataProviderRelease(provider);
    CTFontRef result = graphics_font
        ? CTFontCreateWithGraphicsFont(graphics_font, static_cast<CGFloat>(font.Size()), nullptr, nullptr) : nullptr;
    if (graphics_font) CGFontRelease(graphics_font);
    if (result) return result;
    std::fputs("HuxerUI could not decode a custom font; using the system font\n", stderr);
    return CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, static_cast<CGFloat>(font.Size()), nullptr);
  }
  CTFontRef base = nullptr;
  switch (font.FamilyKind()) {
  case FontFamilyKind::Custom:
  case FontFamilyKind::System:
    base = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, static_cast<CGFloat>(font.Size()), nullptr);
    break;
  case FontFamilyKind::Monospace:
    base = CTFontCreateWithName(CFSTR("Menlo"), static_cast<CGFloat>(font.Size()), nullptr);
    break;
  case FontFamilyKind::Named: {
    CFStringRef family = CreateString(font.FamilyName());
    base = CTFontCreateWithName(family, static_cast<CGFloat>(font.Size()), nullptr);
    CFRelease(family);
    break;
  }
  }

  const double raw_weight = static_cast<double>(font.Weight());
  const double normalized_weight = raw_weight >= 400.0 ? (raw_weight - 400.0) / 500.0 : (raw_weight - 400.0) / 300.0;
  const double slant = font.Slant() == FontSlant::Italic ? 1.0 : 0.0;
  CFNumberRef weight_value = CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &normalized_weight);
  CFNumberRef slant_value = CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &slant);
  const void* trait_keys[] = {kCTFontWeightTrait, kCTFontSlantTrait};
  const void* trait_values[] = {weight_value, slant_value};
  CFDictionaryRef traits = CFDictionaryCreate(
      kCFAllocatorDefault,
      trait_keys,
      trait_values,
      2,
      &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks
  );
  const void* attribute_keys[] = {kCTFontTraitsAttribute};
  const void* attribute_values[] = {traits};
  CFDictionaryRef attributes = CFDictionaryCreate(
      kCFAllocatorDefault,
      attribute_keys,
      attribute_values,
      1,
      &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks
  );
  CTFontDescriptorRef descriptor = CTFontDescriptorCreateWithAttributes(attributes);
  CTFontRef result = CTFontCreateCopyWithAttributes(base, static_cast<CGFloat>(font.Size()), nullptr, descriptor);
  CFRelease(descriptor);
  CFRelease(attributes);
  CFRelease(traits);
  CFRelease(slant_value);
  CFRelease(weight_value);
  CFRelease(base);
  return result;
}

TextDirection ResolveTextDirection(std::string_view text, TextDirection requested, CTFontRef font) {
  if (requested != TextDirection::Auto) {
    return requested;
  }
  if (text.empty()) {
    return TextDirection::LeftToRight;
  }

  CFRef<CFStringRef> string{CreateString(text)};
  const void* keys[] = {kCTFontAttributeName};
  const void* values[] = {font};
  CFRef<CFDictionaryRef> attributes{CFDictionaryCreate(
      kCFAllocatorDefault,
      keys,
      values,
      1,
      &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks
  )};
  CFRef<CFAttributedStringRef> attributed{
      CFAttributedStringCreate(kCFAllocatorDefault, string.Get(), attributes.Get())
  };
  CFRef<CTLineRef> line{CTLineCreateWithAttributedString(attributed.Get())};
  CFArrayRef runs = CTLineGetGlyphRuns(line.Get());
  CFCharacterSetRef letters = CFCharacterSetGetPredefined(kCFCharacterSetLetter);
  CFIndex earliest_location = std::numeric_limits<CFIndex>::max();
  TextDirection resolved = TextDirection::LeftToRight;
  for (CFIndex index = 0; index < CFArrayGetCount(runs); ++index) {
    CTRunRef run = static_cast<CTRunRef>(CFArrayGetValueAtIndex(runs, index));
    const CFRange range = CTRunGetStringRange(run);
    CFIndex strong_location = std::numeric_limits<CFIndex>::max();
    TextDirection strong_direction =
        (CTRunGetStatus(run) & kCTRunStatusRightToLeft) != 0 ? TextDirection::RightToLeft : TextDirection::LeftToRight;
    const CFIndex end = range.location + range.length;
    for (CFIndex location = range.location; location < end;) {
      const UniChar first = CFStringGetCharacterAtIndex(string.Get(), location);
      UTF32Char character = first;
      CFIndex length = 1;
      if (CFStringIsSurrogateHighCharacter(first) && location + 1 < end) {
        const UniChar second = CFStringGetCharacterAtIndex(string.Get(), location + 1);
        if (CFStringIsSurrogateLowCharacter(second)) {
          character = CFStringGetLongCharacterForSurrogatePair(first, second);
          length = 2;
        }
      }
      if (character == 0x200E) {
        strong_direction = TextDirection::LeftToRight;
        strong_location = location;
        break;
      } else if (character == 0x061C || character == 0x200F) {
        strong_direction = TextDirection::RightToLeft;
        strong_location = location;
        break;
      } else if (CFCharacterSetIsLongCharacterMember(letters, character)) {
        strong_location = location;
        break;
      }
      location += length;
    }
    if (strong_location < earliest_location) {
      earliest_location = strong_location;
      resolved = strong_direction;
    }
  }
  return resolved;
}

CTTextAlignment ToTextAlignment(TextAlign align, TextDirection direction) {
  switch (align) {
  case TextAlign::Leading:
    return kCTTextAlignmentNatural;
  case TextAlign::Center:
    return kCTTextAlignmentCenter;
  case TextAlign::Trailing:
    return direction == TextDirection::RightToLeft ? kCTTextAlignmentLeft : kCTTextAlignmentRight;
  }
  return kCTTextAlignmentNatural;
}

float TextAlignmentOffset(TextAlign align, TextDirection direction, float available_width, float content_width) {
  if (!std::isfinite(available_width)) {
    return 0.0F;
  }
  const float remaining = available_width - content_width;
  if (align == TextAlign::Center) {
    return remaining * 0.5F;
  }
  if ((align == TextAlign::Leading && direction == TextDirection::RightToLeft) ||
      (align == TextAlign::Trailing && direction != TextDirection::RightToLeft)) {
    return remaining;
  }
  return 0.0F;
}

NSCharacterSet* HardLineBreakCharacters() {
  // Every Unicode mandatory break, matching detail::IsMandatoryLineBreak in text/text_internal.h.
  static NSCharacterSet* characters =
      [NSCharacterSet characterSetWithCharactersInString:@"\r\n\v\f\u0085\u2028\u2029"];
  return characters;
}

CFAttributedStringRef CreateAttributedString(
    std::string_view text,
    const TextStyle& style,
    const TextLayoutOptions& options = {},
    CTFontRef supplied_font = nullptr
) {
  CFStringRef string = CreateString(text);
  CTFontRef font = supplied_font == nullptr ? CreateFont(style.font) : static_cast<CTFontRef>(CFRetain(supplied_font));
  const TextDirection direction = ResolveTextDirection(text, options.shaping.direction, font);
  const CTTextAlignment alignment = ToTextAlignment(options.align, direction);
  const CTLineBreakMode line_break =
      options.wrap == TextWrap::Word ? kCTLineBreakByWordWrapping : kCTLineBreakByClipping;
  const CTWritingDirection writing_direction =
      direction == TextDirection::RightToLeft ? kCTWritingDirectionRightToLeft : kCTWritingDirectionLeftToRight;
  CTParagraphStyleSetting paragraph_settings[] = {
      {kCTParagraphStyleSpecifierAlignment, sizeof(alignment), &alignment},
      {kCTParagraphStyleSpecifierLineBreakMode, sizeof(line_break), &line_break},
      {kCTParagraphStyleSpecifierBaseWritingDirection, sizeof(writing_direction), &writing_direction},
  };
  CTParagraphStyleRef paragraph = CTParagraphStyleCreate(paragraph_settings, 3);
  const int underline = HasTextDecoration(style.decoration, TextDecoration::Underline) ? kCTUnderlineStyleSingle : 0;
  const int strike_through =
      HasTextDecoration(style.decoration, TextDecoration::StrikeThrough) ? kCTUnderlineStyleSingle : 0;
  CFNumberRef underline_value = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &underline);
  CFNumberRef strike_value = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &strike_through);
  std::vector<const void*> keys{
      kCTFontAttributeName,
      kCTForegroundColorFromContextAttributeName,
      kCTParagraphStyleAttributeName,
      kCTUnderlineStyleAttributeName,
      (__bridge const void*)NSStrikethroughStyleAttributeName,
  };
  std::vector<const void*> values{
      font,
      kCFBooleanTrue,
      paragraph,
      underline_value,
      strike_value,
  };
  CFStringRef locale = nullptr;
  if (!options.shaping.locale.empty()) {
    locale = CreateString(options.shaping.locale);
    if (locale != nullptr) {
      keys.push_back(kCTLanguageAttributeName);
      values.push_back(locale);
    }
  }
  CFDictionaryRef attributes = CFDictionaryCreate(
      kCFAllocatorDefault,
      keys.data(),
      values.data(),
      static_cast<CFIndex>(keys.size()),
      &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks
  );
  CFAttributedStringRef attributed = CFAttributedStringCreate(kCFAllocatorDefault, string, attributes);
  CFRelease(attributes);
  if (locale != nullptr) {
    CFRelease(locale);
  }
  CFRelease(strike_value);
  CFRelease(underline_value);
  CFRelease(paragraph);
  CFRelease(font);
  CFRelease(string);
  return attributed;
}

CFAttributedStringRef CreateParagraphAttributedString(const AttributedText& text, const TextStyle& style,
    const TextLayoutOptions& options, CTFontRef font) {
  CFRef<CFAttributedStringRef> base{CreateAttributedString(text.PlainText(), style, options, font)};
  CFRef<CFMutableAttributedStringRef> owner{CFAttributedStringCreateMutableCopy(kCFAllocatorDefault, 0, base.Get())};
  CFMutableAttributedStringRef attributed = owner.Get();
  // A layout-only sentinel preserves the empty line after a trailing hard break.
  const CFStringRef source = CFAttributedStringGetString(attributed);
  const CFIndex length = CFStringGetLength(source);
  if (length > 0 &&
      [HardLineBreakCharacters() characterIsMember:CFStringGetCharacterAtIndex(source, length - 1)]) {
    CFAttributedStringReplaceString(attributed, CFRangeMake(length, 0), CFSTR("\u200B"));
  }
  // CoreText changes the CGContext fill color for explicit runs; context-driven runs would inherit that color.
  const Color base_color = style.foreground;
  CFRef<CGColorRef> base_foreground{
      CGColorCreateSRGB(base_color.red, base_color.green, base_color.blue, base_color.alpha)};
  const CFRange full_range = CFRangeMake(0, CFAttributedStringGetLength(attributed));
  CFAttributedStringSetAttribute(attributed, full_range, kCTForegroundColorFromContextAttributeName, kCFBooleanFalse);
  CFAttributedStringSetAttribute(attributed, full_range, kCTForegroundColorAttributeName, base_foreground.Get());
  // CFString ranges use UTF-16 units; the attributed string retains the CTFont and CGColor objects.
  for (const auto& run : ResolveTextRuns(text, style)) {
    const CFRange range = CFRangeMake(static_cast<CFIndex>(run.range.start), static_cast<CFIndex>(run.range.Length()));
    if (run.style.font != style.font) {
      CFRef<CTFontRef> run_font{CreateFont(run.style.font)};
      CFAttributedStringSetAttribute(attributed, range, kCTFontAttributeName, run_font.Get());
    }
    const int underline = HasTextDecoration(run.style.decoration, TextDecoration::Underline)
                              ? kCTUnderlineStyleSingle : 0;
    const int strike = HasTextDecoration(run.style.decoration, TextDecoration::StrikeThrough)
                           ? kCTUnderlineStyleSingle : 0;
    CFRef<CFNumberRef> underline_value{CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &underline)};
    CFRef<CFNumberRef> strike_value{CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &strike)};
    CFAttributedStringSetAttribute(attributed, range, kCTUnderlineStyleAttributeName, underline_value.Get());
    CFAttributedStringSetAttribute(attributed, range, (__bridge CFStringRef)NSStrikethroughStyleAttributeName,
        strike_value.Get());
    if (run.background.IsVisible()) {
      // CoreText attribute dictionaries retain CFTypeRef values; pack the trivially copyable capsule record as CFData.
      CFRef<CFDataRef> background{CFDataCreate(kCFAllocatorDefault,
          reinterpret_cast<const UInt8*>(&run.background), sizeof(TextSpanBackground))};
      CFAttributedStringSetAttribute(attributed, range, CFSTR("HuxerUISpanBackground"), background.Get());
    }
  }
  for (const auto& item : text.StyleRanges()) {
    if (item.style.foreground) {
      const CFRange range =
          CFRangeMake(static_cast<CFIndex>(item.range.start), static_cast<CFIndex>(item.range.Length()));
      const Color color = *item.style.foreground;
      CFRef<CGColorRef> foreground{CGColorCreateSRGB(color.red, color.green, color.blue, color.alpha)};
      CFAttributedStringSetAttribute(attributed, range, kCTForegroundColorAttributeName, foreground.Get());
    }
  }
  if (!text.InlineObjects().empty()) {
    const CTRunDelegateCallbacks callbacks{
        kCTRunDelegateVersion1,
        [](void* ref) { delete static_cast<TextInlineObject*>(ref); },
        [](void* ref) -> CGFloat { return static_cast<const TextInlineObject*>(ref)->ascent; },
        [](void* ref) -> CGFloat { return static_cast<const TextInlineObject*>(ref)->descent; },
        [](void* ref) -> CGFloat { return static_cast<const TextInlineObject*>(ref)->width; },
    };
    CFRef<CGColorRef> transparent{CGColorCreateSRGB(0.0, 0.0, 0.0, 0.0)};
    for (const auto& object : text.InlineObjects()) {
      auto retained = std::make_unique<TextInlineObject>(object);
      CFRef<CTRunDelegateRef> delegate{CTRunDelegateCreate(&callbacks, retained.get())};
      if (delegate.Get() == nullptr) {
        throw std::runtime_error("HuxerUI could not create a Core Text inline object");
      }
      retained.release();
      const CFRange range = CFRangeMake(static_cast<CFIndex>(object.offset), 1);
      CFAttributedStringSetAttribute(attributed, range, kCTRunDelegateAttributeName, delegate.Get());
      CFAttributedStringSetAttribute(attributed, range, kCTForegroundColorAttributeName, transparent.Get());
    }
  }
  return static_cast<CFAttributedStringRef>(CFRetain(attributed));
}

struct PreparedParagraph {
  PreparedParagraph(const AttributedText& text, const TextStyle& style, const TextLayoutOptions& options,
      CTFontRef font)
      : direction(ResolveTextDirection(text.PlainText(), options.shaping.direction, font)),
        line_height(static_cast<float>(CTFontGetAscent(font) + CTFontGetDescent(font) + CTFontGetLeading(font))),
        base_ascent(static_cast<float>(CTFontGetAscent(font))),
        base_font_size(style.font.Size()),
        line_height_policy(style.line_height) {
    auto resolved = options;
    resolved.shaping.direction = direction;
    attributed = CFRef<CFAttributedStringRef>{CreateParagraphAttributedString(text, style, resolved, font)};
  }

  CTFramesetterRef Framesetter() {
    // The single-line measurement path can use the attributed string directly.
    if (!framesetter.Get()) {
      framesetter = CFRef<CTFramesetterRef>{CTFramesetterCreateWithAttributedString(attributed.Get())};
    }
    return framesetter.Get();
  }

  TextDirection direction;
  float line_height;
  float base_ascent;
  float base_font_size;
  LineHeight line_height_policy;
  CFRef<CFAttributedStringRef> attributed;
  std::size_t cost = 0;

private:
  CFRef<CTFramesetterRef> framesetter;
};

void DrawSpanBackgroundCapsule(CGContextRef context, CGPoint origin, CGFloat left, CGFloat right,
                               CGFloat ascent, CGFloat descent, const TextSpanBackground& bg) {
  const CGFloat box_x = origin.x + left - bg.outset.left;
  const CGFloat box_y = origin.y - descent - bg.outset.bottom;
  const CGFloat box_w = (right - left) + bg.outset.Horizontal();
  const CGFloat box_h = (ascent + descent) + bg.outset.Vertical();
  if (box_w <= 0.0 || box_h <= 0.0) {
    return;
  }
  const CGFloat max_radius = 0.5 * std::min(box_w, box_h);
  const CGFloat radius = std::clamp<CGFloat>(bg.corner_radius, 0.0, max_radius);
  CGContextSaveGState(context);
  if (bg.color.alpha > 0.0F) {
    CGContextSetRGBFillColor(context, bg.color.red, bg.color.green, bg.color.blue, bg.color.alpha);
    const CGRect fill_rect = CGRectMake(box_x, box_y, box_w, box_h);
    if (radius > 0.0) {
      CFRef<CGPathRef> path{CGPathCreateWithRoundedRect(fill_rect, radius, radius, nullptr)};
      CGContextAddPath(context, path.Get());
      CGContextFillPath(context);
    } else {
      CGContextFillRect(context, fill_rect);
    }
  }
  if (bg.border_color.alpha > 0.0F && bg.border_width > 0.0F) {
    const CGFloat stroke_w = std::min<CGFloat>({bg.border_width, box_w, box_h});
    const CGFloat inset = stroke_w * 0.5;
    const CGRect stroke_rect = CGRectMake(box_x + inset, box_y + inset,
                                          std::max<CGFloat>(0.0, box_w - stroke_w),
                                          std::max<CGFloat>(0.0, box_h - stroke_w));
    const CGFloat stroke_r = std::clamp<CGFloat>(radius - inset, 0.0,
                                                 0.5 * std::min(stroke_rect.size.width, stroke_rect.size.height));
    CGContextSetRGBStrokeColor(context, bg.border_color.red, bg.border_color.green, bg.border_color.blue,
                               bg.border_color.alpha);
    CGContextSetLineWidth(context, stroke_w);
    if (stroke_r > 0.0) {
      CFRef<CGPathRef> path{CGPathCreateWithRoundedRect(stroke_rect, stroke_r, stroke_r, nullptr)};
      CGContextAddPath(context, path.Get());
      CGContextStrokePath(context);
    } else {
      CGContextStrokeRect(context, stroke_rect);
    }
  }
  CGContextRestoreGState(context);
}

// Use the shaped glyph runs to paint backgrounds before the glyphs and strikethrough after them.
// Logical ranges can cross bidi runs, so decoration widths come from visual glyph positions rather than text offsets.
void DrawLineDecorations(CGContextRef context, CTLineRef line, CGPoint origin, Color foreground,
                         bool backgrounds) {
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  struct PendingCapsule {
    TextSpanBackground bg{};
    CGFloat left = 0.0;
    CGFloat right = 0.0;
    CGFloat ascent = 0.0;
    CGFloat descent = 0.0;
    bool active = false;
  } pending;
  const auto flush_pending = [&] {
    if (pending.active) {
      DrawSpanBackgroundCapsule(context, origin, pending.left, pending.right, pending.ascent, pending.descent,
                                pending.bg);
      pending.active = false;
    }
  };

  for (CFIndex run_index = 0; run_index < CFArrayGetCount(runs); ++run_index) {
    CTRunRef run = static_cast<CTRunRef>(CFArrayGetValueAtIndex(runs, run_index));
    CFDictionaryRef attributes = CTRunGetAttributes(run);
    CFDataRef bg_data = static_cast<CFDataRef>(CFDictionaryGetValue(attributes, CFSTR("HuxerUISpanBackground")));
    CFNumberRef strike = static_cast<CFNumberRef>(
        CFDictionaryGetValue(attributes, (__bridge CFStringRef)NSStrikethroughStyleAttributeName));
    int strike_style = 0;
    if (strike != nullptr) {
      CFNumberGetValue(strike, kCFNumberIntType, &strike_style);
    }
    if (backgrounds) {
      if (bg_data == nullptr || CFDataGetLength(bg_data) != sizeof(TextSpanBackground)) {
        flush_pending();
        continue;
      }
    } else if (strike_style == 0) {
      continue;
    }
    const CFIndex glyph_count = CTRunGetGlyphCount(run);
    if (glyph_count == 0) {
      if (backgrounds) flush_pending();
      continue;
    }
    std::vector<CGPoint> positions(static_cast<std::size_t>(glyph_count));
    std::vector<CGSize> advances(static_cast<std::size_t>(glyph_count));
    CTRunGetPositions(run, CFRangeMake(0, 0), positions.data());
    CTRunGetAdvances(run, CFRangeMake(0, 0), advances.data());
    CGFloat left = CGFLOAT_MAX;
    CGFloat right = -CGFLOAT_MAX;
    for (CFIndex glyph = 0; glyph < glyph_count; ++glyph) {
      const auto position = static_cast<std::size_t>(glyph);
      left = std::min(left, positions[position].x);
      right = std::max(right, positions[position].x + advances[position].width);
    }
    CTFontRef font = static_cast<CTFontRef>(CFDictionaryGetValue(attributes, kCTFontAttributeName));
    if (backgrounds) {
      TextSpanBackground bg{};
      std::memcpy(&bg, CFDataGetBytePtr(bg_data), sizeof(bg));
      CGFloat run_ascent = font != nullptr ? CTFontGetAscent(font) + CTFontGetLeading(font) * 0.5 : 0.0;
      CGFloat run_descent = font != nullptr ? CTFontGetDescent(font) + CTFontGetLeading(font) * 0.5 : 0.0;
      if (font == nullptr) {
        CGFloat leading = 0.0;
        CTLineGetTypographicBounds(line, &run_ascent, &run_descent, &leading);
        run_ascent += leading * 0.5;
        run_descent += leading * 0.5;
      }
      if (pending.active && pending.bg == bg &&
          (std::abs(left - pending.right) <= 0.5 || std::abs(pending.left - right) <= 0.5)) {
        pending.left = std::min(pending.left, left);
        pending.right = std::max(pending.right, right);
        pending.ascent = std::max(pending.ascent, run_ascent);
        pending.descent = std::max(pending.descent, run_descent);
      } else {
        flush_pending();
        pending = {bg, left, right, run_ascent, run_descent, true};
      }
    } else {
      CGContextSaveGState(context);
      CGColorRef color = static_cast<CGColorRef>(
          const_cast<void*>(CFDictionaryGetValue(attributes, kCTForegroundColorAttributeName)));
      if (color != nullptr) {
        CGContextSetFillColorWithColor(context, color);
      } else {
        CGContextSetRGBFillColor(context, foreground.red, foreground.green, foreground.blue, foreground.alpha);
      }
      const CGFloat thickness = std::max<CGFloat>(1.0, CTFontGetUnderlineThickness(font));
      CGContextFillRect(context,
          CGRectMake(origin.x + left, origin.y + CTFontGetXHeight(font) * 0.5, right - left, thickness));
      CGContextRestoreGState(context);
    }
  }
  if (backgrounds) {
    flush_pending();
  }
}

void DrawParagraphDecorations(CGContextRef context, CTFrameRef frame, Color foreground, bool backgrounds) {
  CFArrayRef lines = CTFrameGetLines(frame);
  const CFIndex count = CFArrayGetCount(lines);
  std::vector<CGPoint> origins(static_cast<std::size_t>(count));
  CTFrameGetLineOrigins(frame, CFRangeMake(0, count), origins.data());
  for (CFIndex index = 0; index < count; ++index) {
    CTLineRef line = static_cast<CTLineRef>(CFArrayGetValueAtIndex(lines, index));
    DrawLineDecorations(context, line, origins[static_cast<std::size_t>(index)], foreground, backgrounds);
  }
}

CTLineRef CreateLine(std::string_view text, const TextStyle& style, const TextShapingOptions& shaping = {},
    CTFontRef supplied_font = nullptr) {
  TextLayoutOptions options;
  options.shaping = shaping;
  options.wrap = TextWrap::NoWrap;
  CFAttributedStringRef attributed = CreateAttributedString(text, style, options, supplied_font);
  CTLineRef line = CTLineCreateWithAttributedString(attributed);
  CFRelease(attributed);
  return line;
}

void SetFillColor(CGContextRef context, Color color) {
  CGContextSetRGBFillColor(context, color.red, color.green, color.blue, color.alpha);
}

void SetStrokeColor(CGContextRef context, Color color) {
  CGContextSetRGBStrokeColor(context, color.red, color.green, color.blue, color.alpha);
}

void ApplyStrokeStyle(CGContextRef context, const StrokeStyle& style) {
  CGLineCap cap = kCGLineCapButt;
  if (style.cap == StrokeCap::Round) {
    cap = kCGLineCapRound;
  } else if (style.cap == StrokeCap::Square) {
    cap = kCGLineCapSquare;
  }
  CGLineJoin join = kCGLineJoinMiter;
  if (style.join == StrokeJoin::Round) {
    join = kCGLineJoinRound;
  } else if (style.join == StrokeJoin::Bevel) {
    join = kCGLineJoinBevel;
  }
  std::vector<CGFloat> dashes(style.dash_pattern.begin(), style.dash_pattern.end());
  CGContextSetLineWidth(context, style.width);
  CGContextSetLineCap(context, cap);
  CGContextSetLineJoin(context, join);
  CGContextSetMiterLimit(context, style.miter_limit);
  CGContextSetLineDash(context, style.dash_offset, dashes.empty() ? nullptr : dashes.data(), dashes.size());
}

void DrawCGImage(
    CGContextRef context,
    CGImageRef image,
    Size intrinsic_size,
    Rect source,
    Rect destination,
    ImageSampling sampling,
    float opacity
) {
  if (image == nullptr || intrinsic_size.width <= 0.0F || intrinsic_size.height <= 0.0F || source.IsEmpty() ||
      destination.IsEmpty() || opacity <= 0.0F) {
    return;
  }
  const CGFloat pixel_width = static_cast<CGFloat>(CGImageGetWidth(image));
  const CGFloat pixel_height = static_cast<CGFloat>(CGImageGetHeight(image));
  const CGFloat scale_x = pixel_width / intrinsic_size.width;
  const CGFloat scale_y = pixel_height / intrinsic_size.height;
  const CGRect source_rect = CGRectMake(
      source.x * scale_x,
      pixel_height - (source.y + source.height) * scale_y,
      source.width * scale_x,
      source.height * scale_y
  );
  CGContextSaveGState(context);
  CGContextSetAlpha(context, opacity);
  CGContextSetInterpolationQuality(
      context,
      sampling == ImageSampling::Nearest ? kCGInterpolationNone : kCGInterpolationHigh
  );
  CGContextClipToRect(context, CGRectMake(destination.x, destination.y, destination.width, destination.height));
  CGContextTranslateCTM(context, destination.x, destination.y + destination.height);
  CGContextScaleCTM(context, 1.0, -1.0);
  const CGFloat horizontal_scale = destination.width / source_rect.size.width;
  const CGFloat vertical_scale = destination.height / source_rect.size.height;
  CGContextDrawImage(
      context,
      CGRectMake(
          -source_rect.origin.x * horizontal_scale,
          -source_rect.origin.y * vertical_scale,
          pixel_width * horizontal_scale,
          pixel_height * vertical_scale
      ),
      image
  );
  CGContextRestoreGState(context);
}

CGMutablePathRef CreatePath(const Path& source) {
  CGMutablePathRef path = CGPathCreateMutable();
  for (const PathElement& element : InternalAccess::Elements(source)) {
    switch (element.verb) {
    case PathVerb::MoveTo:
      CGPathMoveToPoint(path, nullptr, element.points[0].x, element.points[0].y);
      break;
    case PathVerb::LineTo:
      CGPathAddLineToPoint(path, nullptr, element.points[0].x, element.points[0].y);
      break;
    case PathVerb::QuadraticTo:
      CGPathAddQuadCurveToPoint(
          path,
          nullptr,
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y
      );
      break;
    case PathVerb::CubicTo:
      CGPathAddCurveToPoint(
          path,
          nullptr,
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y,
          element.points[2].x,
          element.points[2].y
      );
      break;
    case PathVerb::Close:
      CGPathCloseSubpath(path);
      break;
    }
  }
  return path;
}

void ClipStrokePath(CGContextRef context, const Path& path, const StrokeStyle& style) {
  const CFRef<CGPathRef> native_path(CreatePath(path));
  ApplyStrokeStyle(context, style);
  CGContextAddPath(context, native_path.Get());
  CGContextReplacePathWithStrokedPath(context);
  CGContextClip(context);
}

void FillCurrentPath(CGContextRef context, PathFillRule fill_rule) {
  if (fill_rule == PathFillRule::EvenOdd) {
    CGContextEOFillPath(context);
  } else {
    CGContextFillPath(context);
  }
}

void ClipCurrentPath(CGContextRef context, PathFillRule fill_rule) {
  if (fill_rule == PathFillRule::EvenOdd) {
    CGContextEOClip(context);
  } else {
    CGContextClip(context);
  }
}

void DrawOuterShadow(CGContextRef context, CGPathRef caster, CGPathRef excluded_path, PathFillRule rule, Point offset,
                     Rect bounds, Color color, CGFloat sigma) {
  const CGRect area = CGRectMake(bounds.x, bounds.y, bounds.width, bounds.height);
  if (!CGRectIntersectsRect(CGContextGetClipBoundingBox(context), area)) {
    return;
  }
  CGContextSaveGState(context);
  CGContextClipToRect(context, area);
  if (rule == PathFillRule::EvenOdd) {
    CGContextAddRect(context, area);
    CGContextAddPath(context, excluded_path);
    CGContextEOClip(context);
  } else {
    // Clearing in an isolated layer preserves the winding rule of overlapping path contours.
    CGContextBeginTransparencyLayer(context, nullptr);
  }

  CGContextSaveGState(context);
  CGContextTranslateCTM(context, offset.x, offset.y);
  if (sigma > 0.0) {
    // Quartz offsets shadows in base space. Keep the opaque source entirely outside the clipped output.
    const CGFloat shift = std::ceil(CGContextConvertRectToDeviceSpace(context, area).size.width) + 2.0;
    const CGSize delta = CGContextConvertSizeToUserSpace(context, CGSizeMake(shift, 0.0));
    CGContextTranslateCTM(context, delta.width, delta.height);
    const CFRef<CGColorRef> tint(CGColorCreateSRGB(color.red, color.green, color.blue, color.alpha));
    CGContextSetShadowWithColor(context, CGSizeMake(-shift, 0.0), sigma, tint.Get());
    CGContextSetRGBFillColor(context, 0.0, 0.0, 0.0, 1.0);
  } else {
    SetFillColor(context, color);
  }
  CGContextAddPath(context, caster);
  FillCurrentPath(context, rule);
  CGContextRestoreGState(context);

  if (rule != PathFillRule::EvenOdd) {
    CGContextSetBlendMode(context, kCGBlendModeClear);
    CGContextAddPath(context, excluded_path);
    FillCurrentPath(context, rule);
    CGContextEndTransparencyLayer(context);
  }
  CGContextRestoreGState(context);
}

inline CGColorSpaceRef SharedSRGBColorSpace() {
  static const CGColorSpaceRef color_space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  return color_space;
}

inline CGContextRef CreateBackdropContext(std::size_t width, std::size_t height) {
  CGColorSpaceRef color_space = SharedSRGBColorSpace();
  if (color_space == nullptr) {
    return nullptr;
  }
  return CGBitmapContextCreate(nullptr, width, height, 8, 0, color_space,
      kCGBitmapByteOrder32Big | static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast));
}

inline CGImageRef CreateWrappedBitmapImage(
    const void* data, std::size_t width, std::size_t height, std::size_t bytes_per_row) {
  CGColorSpaceRef color_space = SharedSRGBColorSpace();
  if (color_space == nullptr || data == nullptr || width == 0 || height == 0) {
    return nullptr;
  }
  CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, data, bytes_per_row * height, nullptr);
  if (provider == nullptr) {
    return nullptr;
  }
  CGImageRef image = CGImageCreate(width, height, 8, 32, bytes_per_row, color_space,
      kCGBitmapByteOrder32Big | static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast),
      provider, nullptr, false, kCGRenderingIntentDefault);
  CGDataProviderRelease(provider);
  return image;
}

inline void UseBackdropPixels(CGContextRef context, CGFloat height) {
  CGContextConcatCTM(context, CGAffineTransformInvert(CGContextGetCTM(context)));
  CGContextTranslateCTM(context, 0, height);
  CGContextScaleCTM(context, 1, -1);
}

class MetalBackdrop {
public:
  CGImageRef Filter(CGContextRef context, const BackdropBatch& batch, CGRect& pixel_bounds) {
    auto* data = static_cast<const std::byte*>(CGBitmapContextGetData(context));
    if (data == nullptr) {
      return nullptr;
    }
    if (device_ == nil) {
      device_ = MTLCreateSystemDefaultDevice();
      queue_ = [device_ newCommandQueue];
      if (queue_ == nil) return nullptr;
    }

    const auto& anchor = batch.front();
    const auto& sampling = BackdropAccess::Sampling(anchor.command->filter);
    const CGAffineTransform ctm = CGContextGetCTM(context);
    const CGFloat height = CGBitmapContextGetHeight(context);
    const auto native_transform = [](const Transform2D& transform) {
      return CGAffineTransformMake(transform.m11, transform.m12, transform.m21, transform.m22,
                                   transform.translate_x, transform.translate_y);
    };
    // Remove the first draw's transform from the current CTM so each draw can use the same root mapping.
    const auto root_ctm = CGAffineTransformConcat(CGAffineTransformInvert(native_transform(anchor.transform)), ctm);
    const auto to_backing = CGAffineTransformConcat(root_ctm, CGAffineTransformMake(1, 0, 0, -1, 0, height));
    const auto to_pixels = [&](const BackdropDraw& draw) {
      return CGAffineTransformConcat(native_transform(draw.transform), to_backing);
    };
    const CGRect extent = CGRectMake(0, 0, CGBitmapContextGetWidth(context), height);
    CGRect requested = CGRectNull;
    for (const auto& draw : batch) {
      const Rect samples = BackdropAccess::SampleBounds(*draw.command);
      const auto bounds = CGRectMake(samples.x, samples.y, samples.width, samples.height);
      requested = CGRectUnion(requested, CGRectApplyAffineTransform(bounds, to_pixels(draw)));
    }
    pixel_bounds = CGRectIntersection(extent, CGRectIntegral(CGRectInset(requested, -1, -1)));
    if (CGRectIsEmpty(pixel_bounds) || CGRectIsNull(pixel_bounds)) {
      return nullptr;
    }
    const auto w = static_cast<NSUInteger>(pixel_bounds.size.width);
    const auto h = static_cast<NSUInteger>(pixel_bounds.size.height);
    const auto left = static_cast<NSUInteger>(pixel_bounds.origin.x);
    const auto top = static_cast<NSUInteger>(pixel_bounds.origin.y);
    if (!PrepareTextures(w, h)) return nullptr;

    id<MTLComputePipelineState> shader = PipelineFor(BackdropAccess::Shader(anchor.command->filter));
    if (shader == nil && sampling.blur_sigma == 0.0F) return nullptr;

    CGContextFlush(context);
    const auto stride = CGBitmapContextGetBytesPerRow(context);
    const MTLRegion region = MTLRegionMake2D(0, 0, w, h);
    [sharp_ replaceRegion:region mipmapLevel:0 withBytes:data + top * stride + left * 4 bytesPerRow:stride];

    id<MTLCommandBuffer> work = [queue_ commandBuffer];
    id<MTLTexture> blurred = sharp_;
    if (sampling.blur_sigma > 0.0F) {
      const auto scale = std::max(std::hypot(ctm.a, ctm.b), std::hypot(ctm.c, ctm.d));
      const float sigma = static_cast<float>(std::min<double>(sampling.blur_sigma * scale, std::max(w, h)));
      MPSImageGaussianBlur* gaussian = BlurKernelFor(sigma);
      if (gaussian == nil) {
        return nullptr;
      }
      [gaussian encodeToCommandBuffer:work sourceTexture:sharp_ destinationTexture:blurred_];
      blurred = blurred_;
    }

    id<MTLTexture> output = blurred;
    if (shader != nil) {
      geometry_.clear();
      geometry_.reserve(batch.size() * 7);
      const auto parameter_count = BackdropAccess::Parameters(anchor.command->filter).size();
      parameters_.clear();
      parameters_.reserve(batch.size() * parameter_count);
      NSUInteger max_width = 0;
      NSUInteger max_height = 0;
      for (const auto& draw : batch) {
        const auto* command = draw.command;
        const auto pixel_transform = to_pixels(draw);
        const auto inverse = CGAffineTransformInvert(pixel_transform);
        const Rect& rect = command->rect;
        const auto& radii = command->corner_radii;
        const auto& outsets = BackdropAccess::Sampling(command->filter).outsets;
        const CGPoint origin = CGPointApplyAffineTransform(CGPointMake(rect.x, rect.y), pixel_transform);
        auto area = CGRectApplyAffineTransform(CGRectMake(rect.x, rect.y, rect.width, rect.height), pixel_transform);
        // Parallel draws share the output texture. Match the clipped write bounds used by the batch planner.
        if (draw.clip) {
          const auto& clip = *draw.clip;
          area = CGRectIntersection(area, CGRectApplyAffineTransform(
              CGRectMake(clip.x, clip.y, clip.width, clip.height), to_backing));
        }
        const auto tile = CGRectIntersection(CGRectIntegral(area), pixel_bounds);
        const CGRect local = CGRectIsEmpty(tile)
            ? CGRectZero
            : CGRectOffset(tile, -static_cast<CGFloat>(left), -static_cast<CGFloat>(top));
        max_width = std::max(max_width, static_cast<NSUInteger>(local.size.width));
        max_height = std::max(max_height, static_cast<NSUInteger>(local.size.height));
        geometry_.push_back(simd_make_float4(
            static_cast<float>(pixel_transform.a), static_cast<float>(pixel_transform.b),
            static_cast<float>(pixel_transform.c), static_cast<float>(pixel_transform.d)));
        geometry_.push_back(simd_make_float4(static_cast<float>(inverse.a), static_cast<float>(inverse.b),
                            static_cast<float>(inverse.c), static_cast<float>(inverse.d)));
        geometry_.push_back(simd_make_float4(static_cast<float>(origin.x - left), static_cast<float>(origin.y - top),
                            rect.width, rect.height));
        geometry_.push_back(simd_make_float4(radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left));
        geometry_.push_back(simd_make_float4(
            -outsets.left, -outsets.top, rect.width + outsets.right, rect.height + outsets.bottom));
        geometry_.push_back(simd_make_float4(static_cast<float>(w), static_cast<float>(h), 0.0F, 0.0F));
        geometry_.push_back(simd_make_float4(static_cast<float>(local.origin.x), static_cast<float>(local.origin.y),
                            static_cast<float>(local.size.width), static_cast<float>(local.size.height)));
        const auto values = BackdropAccess::Parameters(command->filter);
        parameters_.insert(parameters_.end(), values.begin(), values.end());
      }
      if (max_width == 0 || max_height == 0) {
        return nullptr;
      }
      if (parameters_.empty()) {
        parameters_.push_back(0.0F);
      }
      const auto parameter_stride = static_cast<std::uint32_t>(parameter_count);
      id<MTLComputeCommandEncoder> encoder = [work computeCommandEncoder];
      [encoder setComputePipelineState:shader];
      [encoder setTexture:sharp_ atIndex:0];
      [encoder setTexture:blurred atIndex:1];
      [encoder setTexture:filtered_ atIndex:2];
      const auto set_buffer = [&](const void* bytes, std::size_t size, NSUInteger index) {
        if (size <= 4096) {
          [encoder setBytes:bytes length:size atIndex:index];
        } else {
          id<MTLBuffer> buffer = [device_ newBufferWithBytes:bytes length:size options:MTLResourceStorageModeShared];
          [encoder setBuffer:buffer offset:0 atIndex:index];
        }
      };
      set_buffer(geometry_.data(), geometry_.size() * sizeof(simd_float4), 0);
      set_buffer(parameters_.data(), parameters_.size() * sizeof(float), 1);
      [encoder setBytes:&parameter_stride length:sizeof(parameter_stride) atIndex:2];
      const NSUInteger lanes = shader.threadExecutionWidth;
      const NSUInteger rows = std::max<NSUInteger>(shader.maxTotalThreadsPerThreadgroup / lanes, 1);
      [encoder dispatchThreads:MTLSizeMake(max_width, max_height, batch.size())
         threadsPerThreadgroup:MTLSizeMake(lanes, rows, 1)];
      [encoder endEncoding];
      output = filtered_;
    }

    if (!device_.hasUnifiedMemory) {
      id<MTLBlitCommandEncoder> blit = [work blitCommandEncoder];
      [blit synchronizeResource:output];
      [blit endEncoding];
    }
    [work commit];
    [work waitUntilCompleted];
    if (work.status != MTLCommandBufferStatusCompleted) {
      return nullptr;
    }

    const std::size_t row_bytes = static_cast<std::size_t>(w) * 4U;
    const std::size_t byte_size = row_bytes * static_cast<std::size_t>(h);
    if (readback_.size() < byte_size) {
      readback_.resize(byte_size);
    }
    [output getBytes:readback_.data() bytesPerRow:row_bytes fromRegion:region mipmapLevel:0];
    return CreateWrappedBitmapImage(readback_.data(), w, h, row_bytes);
  }

private:
  struct TextureTriplet {
    NSUInteger width = 0;
    NSUInteger height = 0;
    std::size_t bytes = 0;
    id<MTLTexture> sharp = nil;
    id<MTLTexture> blurred = nil;
    id<MTLTexture> filtered = nil;
  };

  bool PrepareTextures(NSUInteger width, NSUInteger height) {
    if (sharp_.width == width && sharp_.height == height && blurred_ != nil && filtered_ != nil) {
      return true;
    }
    const auto cached = std::ranges::find_if(texture_pool_, [width, height](const TextureTriplet& entry) {
      return entry.width == width && entry.height == height;
    });
    if (cached != texture_pool_.end()) {
      std::rotate(cached, cached + 1, texture_pool_.end());
      sharp_ = texture_pool_.back().sharp;
      blurred_ = texture_pool_.back().blurred;
      filtered_ = texture_pool_.back().filtered;
      return true;
    }
    MTLTextureDescriptor* descriptor =
        [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                           width:width height:height mipmapped:NO];
    descriptor.storageMode = MTLStorageModeShared;
    if (!device_.hasUnifiedMemory) {
      descriptor.storageMode = MTLStorageModeManaged;
    }
    descriptor.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    id<MTLTexture> sharp = [device_ newTextureWithDescriptor:descriptor];
    id<MTLTexture> blurred = [device_ newTextureWithDescriptor:descriptor];
    id<MTLTexture> filtered = [device_ newTextureWithDescriptor:descriptor];
    if (sharp == nil || blurred == nil || filtered == nil) {
      return false;
    }
    constexpr std::size_t kMaxTextureTriplets = 64;
    constexpr std::size_t kTexturePoolBudget = 96U * 1024U * 1024U;
    const std::size_t triplet_bytes = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 12U;
    if (triplet_bytes > kTexturePoolBudget) {
      texture_pool_.clear();
      texture_pool_bytes_ = triplet_bytes;
      texture_pool_.push_back({width, height, triplet_bytes, sharp, blurred, filtered});
    } else {
      while (!texture_pool_.empty() &&
             (texture_pool_.size() >= kMaxTextureTriplets ||
              texture_pool_bytes_ + triplet_bytes > kTexturePoolBudget)) {
        texture_pool_bytes_ -= texture_pool_.front().bytes;
        texture_pool_.erase(texture_pool_.begin());
      }
      texture_pool_.push_back({width, height, triplet_bytes, sharp, blurred, filtered});
      texture_pool_bytes_ += triplet_bytes;
    }
    sharp_ = sharp;
    blurred_ = blurred;
    filtered_ = filtered;
    return true;
  }

  MPSImageGaussianBlur* BlurKernelFor(float sigma) {
    const int key = static_cast<int>(std::lround(sigma * 20.0F));
    const auto cached = std::ranges::find_if(blur_kernels_, [key](const auto& entry) { return entry.first == key; });
    if (cached != blur_kernels_.end()) {
      std::rotate(cached, cached + 1, blur_kernels_.end());
      return blur_kernels_.back().second;
    }
    const float quantized = std::max(0.05F, static_cast<float>(key) * 0.05F);
    MPSImageGaussianBlur* kernel = [[MPSImageGaussianBlur alloc] initWithDevice:device_ sigma:quantized];
    if (kernel == nil) {
      return nil;
    }
    kernel.edgeMode = MPSImageEdgeModeClamp;
    constexpr std::size_t kMaxBlurKernels = 16;
    if (blur_kernels_.size() >= kMaxBlurKernels) {
      blur_kernels_.erase(blur_kernels_.begin());
    }
    blur_kernels_.emplace_back(key, kernel);
    return kernel;
  }

  id<MTLComputePipelineState> PipelineFor(const BackdropShader* shader) {
    if (shader == nullptr) return nil;
    for (const auto& entry : pipelines_) {
      if (entry.first == *shader) return entry.second;
    }
    const auto code = BackdropAccess::Source(*shader, BackdropShader::Language::Metal);
    id<MTLComputePipelineState> pipeline = nil;
    if (!code.empty()) {
      constexpr std::string_view prelude = R"(
#include <metal_stdlib>
using namespace metal;
struct HuxerUIBackdropInput {
  float2 position;
  float2 size;
  float4 corner_radii;
  texture2d<float> sharp;
  texture2d<float> blurred;
  constant const float4* geometry;
  constant const float* parameters;
};
float huxerui_parameter(HuxerUIBackdropInput input, uint index) {
  return input.parameters[index];
}
float2 huxerui_sample_uv(HuxerUIBackdropInput input, float2 position) {
  const float4 forward = input.geometry[0];
  const float4 rect = input.geometry[2];
  const float4 bounds = input.geometry[4];
  const float2 clipped = clamp(position, bounds.xy, bounds.zw);
  return (float2x2(forward.xy, forward.zw) * clipped + rect.xy) / input.geometry[5].xy;
}
float4 huxerui_sample_backdrop(HuxerUIBackdropInput input, float2 position) {
  constexpr sampler options(coord::normalized, address::clamp_to_edge, filter::linear);
  return input.sharp.sample(options, huxerui_sample_uv(input, position));
}
float4 huxerui_sample_blurred_backdrop(HuxerUIBackdropInput input, float2 position) {
  constexpr sampler options(coord::normalized, address::clamp_to_edge, filter::linear);
  return input.blurred.sample(options, huxerui_sample_uv(input, position));
}
)";
      constexpr std::string_view kernel = R"(
kernel void hui_backdrop(texture2d<float> sharp [[texture(0)]], texture2d<float> blurred [[texture(1)]],
                         texture2d<float, access::write> out [[texture(2)]], constant float4* geometry [[buffer(0)]],
                         constant float* parameters [[buffer(1)]], constant uint& stride [[buffer(2)]],
                         uint3 index [[thread_position_in_grid]]) {
  geometry += index.z * 7;
  parameters += index.z * stride;
  const float4 tile = geometry[6];
  if (any(index.xy >= uint2(tile.zw))) return;
  const uint2 p = uint2(tile.xy) + index.xy;
  const float4 inverse = geometry[1];
  const float4 rect = geometry[2];
  const float2 position = float2x2(inverse.xy, inverse.zw) * (float2(p) + 0.5 - rect.xy);
  HuxerUIBackdropInput input{position, rect.zw, geometry[3], sharp, blurred, geometry, parameters};
  out.write(huxerui_backdrop(input), p);
}
)";
      std::string source(prelude);
      source.append(code).append(kernel);
      NSString* text = [[NSString alloc] initWithBytes:source.data()
                                              length:source.size()
                                            encoding:NSUTF8StringEncoding];
      NSError* error = nil;
      if (text != nil) {
        id<MTLLibrary> library = [device_ newLibraryWithSource:text options:nil error:&error];
        id<MTLFunction> entry = [library newFunctionWithName:@"hui_backdrop"];
        if (entry != nil) {
          pipeline = [device_ newComputePipelineStateWithFunction:entry error:&error];
        }
      }
      if (pipeline == nil) {
        std::fprintf(stderr, "HuxerUI could not compile a Metal backdrop shader: %s\n",
                     error == nil ? "invalid source" : error.localizedDescription.UTF8String);
      }
    }
    if (pipelines_.size() == 64) pipelines_.erase(pipelines_.begin());
    pipelines_.emplace_back(*shader, pipeline);
    return pipeline;
  }

  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;

  // Bounded LRU pool of exact-size texture triplets so multi-batch scenes avoid per-batch allocations while keeping
  // MPSImageEdgeModeClamp aligned to each batch's exact pixel extent.
  id<MTLTexture> sharp_ = nil;
  id<MTLTexture> blurred_ = nil;
  id<MTLTexture> filtered_ = nil;
  std::vector<TextureTriplet> texture_pool_;
  std::size_t texture_pool_bytes_ = 0;
  std::vector<std::pair<int, MPSImageGaussianBlur*>> blur_kernels_;
  std::vector<simd_float4> geometry_;
  std::vector<float> parameters_;
  std::vector<std::byte> readback_;

  // A nil entry caches an unavailable Metal shader or a failed compilation.
  std::vector<std::pair<BackdropShader, id<MTLComputePipelineState>>> pipelines_;
};

} // namespace

Bitmap CopyCGImagePixels(CGImageRef image, float scale) {
  if (!image || CGImageGetWidth(image) > std::numeric_limits<std::uint32_t>::max() ||
      CGImageGetHeight(image) > std::numeric_limits<std::uint32_t>::max()) {
    throw std::runtime_error("HuxerUI could not decode image pixels");
  }
  const auto width = static_cast<std::uint32_t>(CGImageGetWidth(image));
  const auto height = static_cast<std::uint32_t>(CGImageGetHeight(image));
  const auto stride = static_cast<std::size_t>(width) * 4;
  Bytes pixels(BitmapByteSize(width, height));
  CFRef<CGColorSpaceRef> color_space{CGColorSpaceCreateWithName(kCGColorSpaceSRGB)};
  if (!color_space.Get()) throw std::runtime_error("HuxerUI could not create an sRGB color space");
  CFRef<CGContextRef> context{CGBitmapContextCreate(
      pixels.data(), width, height, 8, stride, color_space.Get(),
      kCGBitmapByteOrder32Big | static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedLast)
  )};
  if (!context.Get()) throw std::runtime_error("HuxerUI could not allocate a Core Graphics bitmap");
  CGContextSetBlendMode(context.Get(), kCGBlendModeCopy);
  CGContextDrawImage(context.Get(), CGRectMake(0, 0, width, height), image);
  UnpremultiplyRgba(pixels);
  return Bitmap::FromRgba8(width, height, std::move(pixels), scale);
}

Task<Bitmap> DecodeBitmap(ImageAsset image, std::uint16_t orientation) {
  return RunWorker([orientation](ImageAsset source) {
    if (!source.HasValue()) throw std::logic_error("HuxerUI cannot decode a missing image asset");
    return ApplyEncodedOrientation(CopyCGImagePixels(DecodeImage(source).Get(), source.Scale()), orientation);
  }, std::move(image));
}

Task<Bytes> EncodeBitmap(Bitmap bitmap, ImageEncodeOptions options) {
  return RunWorker([](Bitmap pixels, ImageEncodeOptions settings) {
    const bool jpeg = settings.format == ImageFormat::Jpeg;
    if (jpeg) pixels = FlattenBitmap(std::move(pixels), settings.jpeg_background);
    const auto image = CreateBitmapImage(pixels);
    CFRef<CFMutableDataRef> data{CFDataCreateMutable(kCFAllocatorDefault, 0)};
    if (!image.Get() || !data.Get()) throw std::runtime_error("HuxerUI could not prepare image encoding");
    CFRef<CGImageDestinationRef> destination{
        CGImageDestinationCreateWithData(data.Get(), jpeg ? CFSTR("public.jpeg") : CFSTR("public.png"), 1, nullptr)
    };
    if (!destination.Get()) throw std::runtime_error("HuxerUI could not create the image encoder");

    CFRef<CFNumberRef> quality;
    CFRef<CFDictionaryRef> properties;
    if (jpeg) {
      const double value = settings.jpeg_quality / 100.0;
      quality = CFRef<CFNumberRef>{CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &value)};
      if (!quality.Get()) throw std::runtime_error("HuxerUI could not create JPEG encoder settings");
      const void* keys[] = {kCGImageDestinationLossyCompressionQuality};
      const void* values[] = {quality.Get()};
      properties = CFRef<CFDictionaryRef>{CFDictionaryCreate(
          kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks
      )};
      if (!properties.Get()) throw std::runtime_error("HuxerUI could not create JPEG encoder settings");
    }
    CGImageDestinationAddImage(destination.Get(), image.Get(), properties.Get());
    if (!CGImageDestinationFinalize(destination.Get()) || CFDataGetLength(data.Get()) <= 0) {
      throw std::runtime_error("HuxerUI could not encode the bitmap");
    }
    const auto* bytes = reinterpret_cast<const std::byte*>(CFDataGetBytePtr(data.Get()));
    return Bytes(bytes, bytes + CFDataGetLength(data.Get()));
  }, std::move(bitmap), options);
}

struct AppKitRenderer::Impl {
  struct CachedImage {
    std::uint64_t identity = 0;
    std::size_t byte_size = 0;
    CFRef<CGImageRef> cg_image;
  };

  struct CachedExternalTexture {
    std::weak_ptr<ExternalTexture> texture;
    CFRef<CGImageRef> cg_image;
    std::uint64_t revision = std::numeric_limits<std::uint64_t>::max();
  };

  struct MetalImageContext {
    __strong id<MTLDevice> device = nil;
    __strong CIContext* context = nil;
  };

  Impl() : external_texture_context([CIContext contextWithOptions:nil]) {}

  struct FontHash {
    std::size_t operator()(const Font& font) const noexcept {
      return HashFont(font);
    }
  };

  struct CachedFont {
    CFRef<CTFontRef> ct_font;
    FontMetrics metrics;
  };

  struct RunKey {
    std::string text;
    Font font;
    TextDecoration decoration = TextDecoration::None;
    TextShapingOptions shaping;

    bool operator==(const RunKey&) const = default;
  };

  struct RunKeyView {
    std::string_view text;
    const Font& font;
    TextDecoration decoration;
    const TextShapingOptions& shaping;
  };

  struct RunKeyHash {
    using is_transparent = void;

    std::size_t operator()(const RunKey& key) const noexcept {
      return Hash(key.text, key.font, key.decoration, key.shaping);
    }

    std::size_t operator()(const RunKeyView& key) const noexcept {
      return Hash(key.text, key.font, key.decoration, key.shaping);
    }

  private:
    static std::size_t Hash(
        std::string_view text, const Font& font, TextDecoration decoration, const TextShapingOptions& shaping
    ) noexcept {
      std::size_t result = std::hash<std::string_view>{}(text);
      CombineHash(result, HashFont(font));
      CombineHash(result, std::hash<TextDecoration>{}(decoration));
      CombineHash(result, HashShaping(shaping));
      return result;
    }
  };

  struct RunKeyEqual {
    using is_transparent = void;

    bool operator()(const RunKey& left, const RunKey& right) const noexcept {
      return left == right;
    }

    bool operator()(const RunKey& left, const RunKeyView& right) const noexcept {
      return std::string_view(left.text) == right.text && left.font == right.font &&
             left.decoration == right.decoration && left.shaping == right.shaping;
    }

    bool operator()(const RunKeyView& left, const RunKey& right) const noexcept {
      return (*this)(right, left);
    }
  };

  struct CachedRun {
    CFRef<CTLineRef> line;
    TextRunMetrics metrics;
  };

  struct ParagraphKey {
    AttributedText text;
    TextStyle style;
    TextLayoutOptions options;
    Size size;

    bool operator==(const ParagraphKey&) const = default;
  };

  struct ParagraphKeyView {
    const AttributedText& text;
    const TextStyle& style;
    const TextLayoutOptions& options;
    Size size;
  };

  struct ParagraphKeyHash {
    using is_transparent = void;

    std::size_t operator()(const ParagraphKey& key) const noexcept {
      return Hash(key.text, key.style, key.options, key.size);
    }

    std::size_t operator()(const ParagraphKeyView& key) const noexcept {
      return Hash(key.text, key.style, key.options, key.size);
    }

  private:
    static std::size_t Hash(const AttributedText& text, const TextStyle& style,
        const TextLayoutOptions& options, Size size) noexcept {
      std::size_t result = InternalAccess::BodyHash(text);
      CombineHash(result, HashFont(style.font));
      CombineHash(result, std::hash<float>{}(style.foreground.red));
      CombineHash(result, std::hash<float>{}(style.foreground.green));
      CombineHash(result, std::hash<float>{}(style.foreground.blue));
      CombineHash(result, std::hash<float>{}(style.foreground.alpha));
      CombineHash(result, std::hash<TextDecoration>{}(style.decoration));
      CombineHash(result, std::hash<LineHeightKind>{}(style.line_height.Kind()));
      CombineHash(result, std::hash<float>{}(style.line_height.Value()));
      CombineHash(result, HashShaping(options.shaping));
      CombineHash(result, std::hash<TextAlign>{}(options.align));
      CombineHash(result, std::hash<TextVerticalAlign>{}(options.vertical_align));
      CombineHash(result, std::hash<TextWrap>{}(options.wrap));
      CombineHash(result, std::hash<float>{}(size.width));
      CombineHash(result, std::hash<float>{}(size.height));
      return result;
    }
  };

  struct ParagraphKeyEqual {
    using is_transparent = void;

    bool operator()(const ParagraphKey& left, const ParagraphKey& right) const noexcept {
      return left == right;
    }

    bool operator()(const ParagraphKey& left, const ParagraphKeyView& right) const noexcept {
      return left.text == right.text && left.style == right.style &&
             left.options == right.options && left.size == right.size;
    }

    bool operator()(const ParagraphKeyView& left, const ParagraphKey& right) const noexcept {
      return (*this)(right, left);
    }
  };

  struct CachedParagraph {
    CFRef<CTFrameRef> frame;
    float frame_height = 0.0F;
    float content_height = 0.0F;
    std::size_t cost = 0;
    TextLayoutMetrics metrics;
    std::vector<CGPoint> custom_origins{};

    bool CanDrawAtHeight(float height) const noexcept {
      return frame.Get() && (frame_height == height || !custom_origins.empty());
    }
  };

  struct ParagraphCache {
    using Preparations = std::unordered_map<ParagraphKey, std::shared_ptr<PreparedParagraph>,
                                           ParagraphKeyHash, ParagraphKeyEqual>;
    using Entries = std::unordered_map<ParagraphKey, std::shared_ptr<CachedParagraph>,
                                       ParagraphKeyHash, ParagraphKeyEqual>;
    Preparations prepared;
    std::size_t prepared_bytes = 0;
    Entries measured;
    Entries drawn;
    std::size_t bytes = 0;
    std::size_t drawn_bytes = 0;

    std::shared_ptr<CachedParagraph> Find(const ParagraphKeyView& key, float draw_height = 0.0F) {
      const auto paint = drawn.find(key);
      if (paint != drawn.end()) {
        return paint->second;
      }
      const auto measure = measured.find(key);
      if (measure == measured.end()) {
        return nullptr;
      }
      auto paragraph = measure->second;
      if (draw_height > 0.0F && paragraph->CanDrawAtHeight(draw_height)) {
        drawn.insert(measured.extract(measure));
        drawn_bytes += paragraph->cost;
      }
      return paragraph;
    }

    void Store(ParagraphKey key, const std::shared_ptr<CachedParagraph>& paragraph, bool drawing) {
      constexpr std::size_t maximum_paragraphs = 256;
      const auto cost = paragraph->cost;
      // Measurement can use the remaining budget without evicting paragraphs already used by drawing.
      if (cost > paragraph_cache_budget || (!drawing &&
          (drawn.size() >= maximum_paragraphs || drawn_bytes + cost > paragraph_cache_budget))) {
        return;
      }
      while (measured.size() + drawn.size() >= maximum_paragraphs || bytes + cost > paragraph_cache_budget) {
        auto& entries = measured.empty() ? drawn : measured;
        const auto entry = entries.begin();
        bytes -= entry->second->cost;
        if (measured.empty()) {
          drawn_bytes -= entry->second->cost;
        }
        entries.erase(entry);
      }
      (drawing ? drawn : measured).emplace(std::move(key), paragraph);
      bytes += cost;
      if (drawing) {
        drawn_bytes += cost;
      }
    }
  };

  CachedFont& FontFor(const Font& font) {
    const auto cached = fonts.find(font);
    if (cached != fonts.end()) {
      return cached->second;
    }

    CFRef<CTFontRef> ct_font{CreateFont(font)};
    const FontMetrics metrics{
        static_cast<float>(CTFontGetAscent(ct_font.Get())),
        static_cast<float>(CTFontGetDescent(ct_font.Get())),
        static_cast<float>(CTFontGetLeading(ct_font.Get())),
        static_cast<float>(-CTFontGetUnderlinePosition(ct_font.Get())),
        static_cast<float>(CTFontGetUnderlineThickness(ct_font.Get())),
        static_cast<float>(CTFontGetXHeight(ct_font.Get()) * 0.5),
        static_cast<float>(CTFontGetUnderlineThickness(ct_font.Get())),
    };
    constexpr std::size_t maximum_fonts = 64;
    if (fonts.size() >= maximum_fonts) {
      fonts.erase(fonts.begin());
    }
    auto [inserted, was_inserted] = fonts.emplace(font, CachedFont{std::move(ct_font), metrics});
    return inserted->second;
  }

  CachedRun& RunFor(std::string_view text, const TextStyle& style, const TextShapingOptions& shaping) {
    const auto cached = runs.find(RunKeyView{text, style.font, style.decoration, shaping});
    if (cached != runs.end()) {
      return cached->second;
    }

    CachedFont& cached_font = FontFor(style.font);
    CFRef<CTLineRef> line{CreateLine(text, style, shaping, cached_font.ct_font.Get())};
    CGFloat ascent = 0.0;
    CGFloat descent = 0.0;
    const float advance = static_cast<float>(CTLineGetTypographicBounds(line.Get(), &ascent, &descent, nullptr));
    Rect visual_bounds{0.0F, -static_cast<float>(ascent), advance, static_cast<float>(ascent + descent)};
    const CGRect glyph_bounds = CTLineGetBoundsWithOptions(
        line.Get(),
        static_cast<CTLineBoundsOptions>(kCTLineBoundsUseGlyphPathBounds | kCTLineBoundsIncludeLanguageExtents)
    );
    if (glyph_bounds.size.width > 0.0 && glyph_bounds.size.height > 0.0) {
      const Rect glyph{
          static_cast<float>(glyph_bounds.origin.x),
          static_cast<float>(-CGRectGetMaxY(glyph_bounds)),
          static_cast<float>(glyph_bounds.size.width),
          static_cast<float>(glyph_bounds.size.height),
      };
      const float left = std::min(visual_bounds.x, glyph.x);
      const float top = std::min(visual_bounds.y, glyph.y);
      const float right = std::max(visual_bounds.x + visual_bounds.width, glyph.x + glyph.width);
      const float bottom = std::max(visual_bounds.y + visual_bounds.height, glyph.y + glyph.height);
      visual_bounds = {left, top, right - left, bottom - top};
    }
    const auto include_decoration = [&](float center, float thickness) {
      if (advance <= 0.0F || thickness <= 0.0F) {
        return;
      }
      const Rect decoration{0.0F, center - thickness * 0.5F, advance, thickness};
      const float left = std::min(visual_bounds.x, decoration.x);
      const float top = std::min(visual_bounds.y, decoration.y);
      const float right = std::max(visual_bounds.x + visual_bounds.width, decoration.x + decoration.width);
      const float bottom = std::max(visual_bounds.y + visual_bounds.height, decoration.y + decoration.height);
      visual_bounds = {left, top, right - left, bottom - top};
    };
    if (HasTextDecoration(style.decoration, TextDecoration::Underline)) {
      include_decoration(cached_font.metrics.underline_position, cached_font.metrics.underline_thickness);
    }
    if (HasTextDecoration(style.decoration, TextDecoration::StrikeThrough)) {
      include_decoration(-cached_font.metrics.strike_through_position, cached_font.metrics.strike_through_thickness);
    }

    constexpr std::size_t maximum_runs = 1024;
    if (runs.size() >= maximum_runs) {
      runs.erase(runs.begin());
    }
    auto [inserted, was_inserted] = runs.emplace(
        RunKey{std::string(text), style.font, style.decoration, shaping},
        CachedRun{
            std::move(line),
            {advance, visual_bounds, cached_font.metrics},
        }
    );
    return inserted->second;
  }

  std::shared_ptr<PreparedParagraph> PrepareParagraph(const AttributedText& text, const TextStyle& style,
      const TextLayoutOptions& options) {
    // Preparation has its own budget so new widths can reuse inputs without displacing drawable frames.
    constexpr std::size_t preparation_budget = paragraph_cache_budget / 4;
    auto& prepared = paragraphs.prepared;
    if (const auto cached = prepared.find(ParagraphKeyView{text, style, options, {}}); cached != prepared.end()) {
      return cached->second;
    }

    auto entry = std::make_shared<PreparedParagraph>(text, style, options, FontFor(style.font).ct_font.Get());
    entry->cost = ParagraphCacheCost(text);
    if (entry->cost <= preparation_budget) {
      auto& bytes = paragraphs.prepared_bytes;
      while (bytes + entry->cost > preparation_budget) {
        const auto discarded = prepared.begin();
        bytes -= discarded->second->cost;
        prepared.erase(discarded);
      }
      prepared.emplace(ParagraphKey{text, style, options, {}}, entry);
      bytes += entry->cost;
    }
    return entry;
  }

  std::shared_ptr<CachedParagraph> ParagraphFor(const DrawTextCommand& command) {
    const Size size{command.rect.width, command.rect.height};
    auto options = command.options;
    options.vertical_align = TextVerticalAlign::Top;
    if (auto cached = paragraphs.Find({command.text, command.style, options, size})) {
      return cached;
    }

    if (const auto measured = paragraphs.Find({command.text, command.style, options, {size.width, 0.0F}}, size.height);
        measured && measured->CanDrawAtHeight(size.height)) {
      return measured;
    }

    const auto prepared = PrepareParagraph(command.text, command.style, options);
    const auto framesetter = prepared->Framesetter();
    const CGSize suggested = CTFramesetterSuggestFrameSizeWithConstraints(
        framesetter,
        CFRangeMake(0, 0),
        nullptr,
        CGSizeMake(size.width, CGFLOAT_MAX),
        nullptr
    );
    const bool custom_lh = command.style.line_height.Kind() != LineHeightKind::Normal;
    // A paragraph shaped with fallback fonts can be shorter than the base font's line height.
    const float natural_content_height = suggested.height > 0.0
        ? std::ceil(static_cast<float>(suggested.height)) : FontFor(command.style.font).metrics.LineHeight();
    const float ct_path_height = (custom_lh || options.wrap == TextWrap::NoWrap)
        ? std::max(size.height, natural_content_height)
        : size.height;
    CFRef<CGPathRef> path{CGPathCreateWithRect(CGRectMake(0.0, 0.0, size.width, ct_path_height), nullptr)};
    CFRef<CTFrameRef> frame{CTFramesetterCreateFrame(framesetter, CFRangeMake(0, 0), path.Get(), nullptr)};

    float content_height = natural_content_height;
    float frame_height = ct_path_height;
    std::vector<CGPoint> custom_origins;
    if (custom_lh) {
      CFArrayRef lines = CTFrameGetLines(frame.Get());
      const CFIndex count = CFArrayGetCount(lines);
      std::vector<CGPoint> origins(static_cast<std::size_t>(count));
      if (count > 0) {
        CTFrameGetLineOrigins(frame.Get(), CFRangeMake(0, count), origins.data());
      }
      std::vector<float> baselines;
      baselines.reserve(static_cast<std::size_t>(count));
      float running_top = 0.0F;
      for (CFIndex index = 0; index < count; ++index) {
        CTLineRef line = static_cast<CTLineRef>(CFArrayGetValueAtIndex(lines, index));
        CGFloat ascent = 0.0, descent = 0.0, leading = 0.0;
        HUXERUI_DISCARD(CTLineGetTypographicBounds(line, &ascent, &descent, &leading));
        const float shaped = static_cast<float>(ascent + descent + leading);
        const float natural_h = shaped > 0.0F ? shaped : prepared->line_height;
        const float natural_a = shaped > 0.0F ? static_cast<float>(ascent) : prepared->base_ascent;
        const auto hl = ResolveHalfLeading(natural_h, natural_a, command.style.line_height, command.style.font.Size());
        baselines.push_back(running_top + hl.baseline_offset);
        running_top += hl.height;
      }
      content_height = count > 0
          ? std::ceil(running_top)
          : std::ceil(ResolveHalfLeading(prepared->line_height, prepared->base_ascent,
                                         command.style.line_height, command.style.font.Size()).height);
      frame_height = content_height;
      custom_origins.reserve(static_cast<std::size_t>(count));
      for (CFIndex index = 0; index < count; ++index) {
        custom_origins.push_back(CGPointMake(origins[static_cast<std::size_t>(index)].x,
                                             frame_height - baselines[static_cast<std::size_t>(index)]));
      }
    }

    auto paragraph = std::make_shared<CachedParagraph>(
        CachedParagraph{std::move(frame), frame_height, content_height, prepared->cost, {}, std::move(custom_origins)});
    paragraphs.Store({command.text, command.style, std::move(options), size}, paragraph, true);
    return paragraph;
  }

  CGImageRef ImageFor(const RasterImage& image) {
    const std::uint64_t identity = RasterImageIdentity(image);
    const auto cached =
        std::ranges::find_if(images, [identity](const CachedImage& entry) { return entry.identity == identity; });
    if (cached != images.end()) {
      std::rotate(cached, cached + 1, images.end());
      return images.back().cg_image.Get();
    }
    auto cg_image = std::visit([](const auto& value) {
      if constexpr (std::same_as<std::decay_t<decltype(value)>, Bitmap>) {
        return CreateBitmapImage(value);
      } else {
        return DecodeImage(value);
      }
    }, image);
    if (cg_image.Get() == nullptr) {
      return nullptr;
    }
    const std::size_t row_bytes = CGImageGetBytesPerRow(cg_image.Get());
    const std::size_t height = CGImageGetHeight(cg_image.Get());
    const std::size_t byte_size = height > 0 && row_bytes > std::numeric_limits<std::size_t>::max() / height
                                      ? std::numeric_limits<std::size_t>::max()
                                      : row_bytes * height;
    constexpr std::size_t image_cache_budget = 64U * 1024U * 1024U;
    if (byte_size > image_cache_budget) {
      // Retain one oversized image so repeated frames do not decode it again; the next insertion evicts it.
      images.clear();
      images.push_back({identity, byte_size, std::move(cg_image)});
      image_cache_bytes = byte_size;
      return images.back().cg_image.Get();
    }
    while (!images.empty() && image_cache_bytes > image_cache_budget - byte_size) {
      image_cache_bytes -= images.front().byte_size;
      images.erase(images.begin());
    }
    images.push_back({identity, byte_size, std::move(cg_image)});
    image_cache_bytes += byte_size;
    return images.back().cg_image.Get();
  }

  CIContext* MetalContextFor(id<MTLDevice> device) {
    const auto found = std::ranges::find_if(metal_image_contexts, [device](const MetalImageContext& entry) {
      return entry.device == device;
    });
    if (found != metal_image_contexts.end()) {
      return found->context;
    }
    CIContext* context = [CIContext contextWithMTLDevice:device options:nil];
    if (context != nil) {
      metal_image_contexts.push_back({device, context});
    }
    return context;
  }

  CGImageRef ImageFor(const std::shared_ptr<ExternalTexture>& texture) {
    const std::shared_ptr<macos::PixelBufferTexture> pixel_buffer_texture =
        std::dynamic_pointer_cast<macos::PixelBufferTexture>(texture);
    const std::shared_ptr<macos::MetalTexture> metal_texture = std::dynamic_pointer_cast<macos::MetalTexture>(texture);
    if (!pixel_buffer_texture && !metal_texture) {
      throw std::logic_error("HuxerUI external texture is incompatible with the macOS renderer");
    }
    auto cached = std::ranges::find_if(external_textures, [&texture](const CachedExternalTexture& entry) {
      return entry.texture.lock() == texture;
    });
    if (cached == external_textures.end()) {
      external_textures.push_back(CachedExternalTexture{texture, CFRef<CGImageRef>{}});
      cached = external_textures.end() - 1;
    }

    const std::uint64_t revision = texture->Revision();
    if (cached->revision == revision) {
      return cached->cg_image.Get();
    }
    cached->revision = revision;

    __strong CIImage* image = nil;
    __strong CIContext* image_context = external_texture_context;
    bool is_metal = false;
    if (pixel_buffer_texture) {
      CVPixelBufferRef frame = pixel_buffer_texture->AcquireFrame();
      if (frame == nullptr) {
        return cached->cg_image.Get();
      }
      CFRef<CVPixelBufferRef> retained_frame{frame};
      image = [CIImage imageWithCVPixelBuffer:retained_frame.Get()];
    } else {
      macos::MetalTexture::Origin origin = macos::MetalTexture::Origin::TopLeft;
      id<MTLTexture> frame = metal_texture->AcquireFrame(origin);
      if (frame == nil) {
        return cached->cg_image.Get();
      }
      image = macos::detail::MakeMetalFrameImage(frame, origin);
      if (image == nil) {
        return cached->cg_image.Get();
      }
      image_context = MetalContextFor(frame.device);
      is_metal = true;
    }
    if (image == nil || image_context == nil) {
      return cached->cg_image.Get();
    }
    const CGRect extent = image.extent;
    if (CGRectIsEmpty(extent) || CGRectIsInfinite(extent)) {
      return cached->cg_image.Get();
    }
    CFRef<CGImageRef> cg_image{
        is_metal ? macos::detail::CreateMetalFrameCGImage(image_context, image)
                 : [image_context createCGImage:image fromRect:extent]};
    if (cg_image.Get() != nullptr) {
      cached->cg_image = std::move(cg_image);
    }
    return cached->cg_image.Get();
  }

  void PruneExternalTextures() {
    std::erase_if(external_textures, [](const CachedExternalTexture& entry) {
      const std::shared_ptr<ExternalTexture> texture = entry.texture.lock();
      return !texture || !texture->IsActive();
    });
  }

  std::unordered_map<Font, CachedFont, FontHash> fonts;
  std::unordered_map<RunKey, CachedRun, RunKeyHash, RunKeyEqual> runs;
  ParagraphCache paragraphs;
  std::vector<CachedImage> images;
  std::size_t image_cache_bytes = 0;
  __strong CIContext* external_texture_context = nil;
  std::vector<MetalImageContext> metal_image_contexts;
  std::vector<CachedExternalTexture> external_textures;
  MetalBackdrop backdrop;
};

class MacTextLayout final : public TextLayoutBackend {
public:
  MacTextLayout(const AttributedText& paragraph, float max_width, const TextLayoutOptions& options,
      PreparedParagraph& prepared) : line_height_(prepared.line_height) {
    const auto& text = paragraph.PlainText();
    string_ = [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];

    const bool constrained = std::isfinite(max_width);
    if (constrained && max_width <= 0.0F) {
      return;
    }

    const float base_natural_height = prepared.line_height;
    const auto base_hl =
        ResolveHalfLeading(base_natural_height, prepared.base_ascent, prepared.line_height_policy,
                           prepared.base_font_size);
    line_height_ = base_hl.height;

    if ((!constrained || options.wrap == TextWrap::NoWrap) &&
        [string_ rangeOfCharacterFromSet:HardLineBreakCharacters()].location == NSNotFound) {
      line_ = CTLineCreateWithAttributedString(prepared.attributed.Get());
      CGFloat ascent = 0.0;
      CGFloat descent = 0.0;
      CGFloat leading = 0.0;
      const double width = CTLineGetTypographicBounds(line_, &ascent, &descent, &leading);
      const float shaped_height = static_cast<float>(ascent + descent + leading);
      const float natural_h = shaped_height > 0.0F ? shaped_height : base_natural_height;
      const float natural_a = shaped_height > 0.0F ? static_cast<float>(ascent) : prepared.base_ascent;
      const auto hl =
          ResolveHalfLeading(natural_h, natural_a, prepared.line_height_policy, prepared.base_font_size);
      line_height_ = std::ceil(hl.height);
      size_ = {
          std::ceil(static_cast<float>(width)),
          line_height_,
      };
      horizontal_offset_ = TextAlignmentOffset(options.align, prepared.direction, max_width, static_cast<float>(width));
      metrics_ = {
          size_,
          hl.baseline_offset,
          hl.baseline_offset,
          1,
      };
      return;
    }

    const auto framesetter = prepared.Framesetter();
    const bool soft_wrap = constrained && options.wrap == TextWrap::Word;
    const CGFloat suggested_width = soft_wrap ? static_cast<CGFloat>(std::max(1.0F, max_width)) : CGFLOAT_MAX;
    const CGSize suggested = CTFramesetterSuggestFrameSizeWithConstraints(
        framesetter,
        CFRangeMake(0, 0),
        nullptr,
        CGSizeMake(suggested_width, CGFLOAT_MAX),
        nullptr
    );
    const float width = soft_wrap ? suggested_width : std::max(1.0F, std::ceil(static_cast<float>(suggested.width)));
    const float ct_height =
        suggested.height > 0.0 ? std::ceil(static_cast<float>(suggested.height)) : base_natural_height;
    // NoWrap measures at natural width; translate explicit lines to match drawing within the available width.
    horizontal_offset_ = soft_wrap ? 0.0F : TextAlignmentOffset(options.align, prepared.direction, max_width, width);
    CGPathRef path = CGPathCreateWithRect(CGRectMake(0.0, 0.0, width, ct_height), nullptr);
    frame_ = CTFramesetterCreateFrame(framesetter, CFRangeMake(0, 0), path, nullptr);
    const float measured_width = std::ceil(static_cast<float>(suggested.width));

    CFArrayRef lines = CTFrameGetLines(frame_);
    const CFIndex count = CFArrayGetCount(lines);
    std::vector<CGPoint> raw_origins(static_cast<std::size_t>(count));
    if (count > 0) {
      CTFrameGetLineOrigins(frame_, CFRangeMake(0, count), raw_origins.data());
    }
    const bool custom_lh = prepared.line_height_policy.Kind() != LineHeightKind::Normal;
    float height = ct_height;
    line_records_.reserve(static_cast<std::size_t>(count));
    if (custom_lh) {
      struct TempLine {
        CTLineRef line;
        CGFloat raw_x;
        CFRange range;
        float top;
        float height;
        float baseline;
      };
      std::vector<TempLine> temp;
      temp.reserve(static_cast<std::size_t>(count));
      float running_top = 0.0F;
      for (CFIndex index = 0; index < count; ++index) {
        CTLineRef line = static_cast<CTLineRef>(const_cast<void*>(CFArrayGetValueAtIndex(lines, index)));
        CGFloat ascent = 0.0, descent = 0.0, leading = 0.0;
        HUXERUI_DISCARD(CTLineGetTypographicBounds(line, &ascent, &descent, &leading));
        const float shaped = static_cast<float>(ascent + descent + leading);
        const float natural_h = shaped > 0.0F ? shaped : base_natural_height;
        const float natural_a = shaped > 0.0F ? static_cast<float>(ascent) : prepared.base_ascent;
        const auto hl =
            ResolveHalfLeading(natural_h, natural_a, prepared.line_height_policy, prepared.base_font_size);
        temp.push_back({line, raw_origins[static_cast<std::size_t>(index)].x, CTLineGetStringRange(line),
                        running_top, hl.height, running_top + hl.baseline_offset});
        running_top += hl.height;
      }
      height = count > 0 ? std::ceil(running_top) : std::ceil(line_height_);
      custom_origins_.reserve(temp.size());
      for (const auto& item : temp) {
        const CGPoint draw_origin = CGPointMake(item.raw_x, height - item.baseline);
        custom_origins_.push_back(draw_origin);
        line_records_.push_back({item.line, CGPointMake(item.raw_x + horizontal_offset_, draw_origin.y),
                                 item.range, item.top, item.height});
      }
    } else {
      for (CFIndex index = 0; index < count; ++index) {
        CTLineRef line = static_cast<CTLineRef>(const_cast<void*>(CFArrayGetValueAtIndex(lines, index)));
        CGFloat ascent = 0.0, descent = 0.0, leading = 0.0;
        HUXERUI_DISCARD(CTLineGetTypographicBounds(line, &ascent, &descent, &leading));
        const float shaped_height = static_cast<float>(ascent + descent + leading);
        CGPoint shifted = raw_origins[static_cast<std::size_t>(index)];
        shifted.x += horizontal_offset_;
        line_records_.push_back({
            line,
            shifted,
            CTLineGetStringRange(line),
            height - static_cast<float>(shifted.y) - static_cast<float>(ascent),
            shaped_height > 0.0F ? shaped_height : line_height_,
        });
      }
    }
    size_ = {soft_wrap ? std::min(max_width, measured_width) : measured_width, height};
    if (line_records_.empty()) {
      line_ = CTLineCreateWithAttributedString(prepared.attributed.Get());
    }
    const float first_baseline =
        line_records_.empty() ? base_hl.baseline_offset : height - line_records_.front().origin.y;
    const float last_baseline = line_records_.empty() ? first_baseline : height - line_records_.back().origin.y;
    metrics_ = {
        size_,
        first_baseline,
        last_baseline,
        std::max<std::size_t>(1, line_records_.size()),
    };

    CGPathRelease(path);
  }

  ~MacTextLayout() override {
    if (line_ != nullptr) {
      CFRelease(line_);
    }
    if (frame_ != nullptr) {
      CFRelease(frame_);
    }
  }

  Size Measure() const override {
    return size_;
  }

  std::vector<TextLineMetrics> LineMetrics() const override {
    if (string_.length == 0) {
      return {};
    }
    if (line_records_.empty()) {
      const float width = static_cast<float>(CTLineGetTypographicBounds(line_, nullptr, nullptr, nullptr));
      return {{{0, static_cast<TextOffset>(string_.length)},
               {horizontal_offset_, 0.0F, width, size_.height}, metrics_.first_baseline}};
    }
    std::vector<TextLineMetrics> result;
    result.reserve(line_records_.size());
    const CFIndex length = static_cast<CFIndex>(string_.length);
    for (const LineRecord& record : line_records_) {
      const float width = static_cast<float>(CTLineGetTypographicBounds(record.line, nullptr, nullptr, nullptr));
      // The final empty line may include the layout-only sentinel.
      result.push_back({{record.range.location, std::min(length, record.range.location + record.range.length)},
                        {static_cast<float>(record.origin.x), record.top, width, record.height},
                        size_.height - static_cast<float>(record.origin.y)});
    }
    return result;
  }

  CTFrameRef Frame() const noexcept { return frame_; }

  CTLineRef Line() const noexcept { return line_; }

  float HorizontalOffset() const noexcept { return horizontal_offset_; }

  const TextLayoutMetrics& MetricsValue() const noexcept {
    return metrics_;
  }

  const std::vector<CGPoint>& CustomLineOrigins() const noexcept {
    return custom_origins_;
  }

  TextPosition HitTest(Point point) const override {
    CTLineRef line = line_;
    CGPoint origin{horizontal_offset_, 0.0};
    CFRange range = CFRangeMake(0, static_cast<CFIndex>(string_.length));
    std::size_t selected_line = 0;
    if (!line_records_.empty()) {
      const LineRecord* selected = &line_records_.front();
      float distance = std::numeric_limits<float>::infinity();
      for (std::size_t index = 0; index < line_records_.size(); ++index) {
        const LineRecord& candidate = line_records_[index];
        const float bottom = candidate.top + candidate.height;
        const float candidate_distance =
            point.y < candidate.top ? candidate.top - point.y : (point.y > bottom ? point.y - bottom : 0.0F);
        if (candidate_distance < distance) {
          selected = &candidate;
          selected_line = index;
          distance = candidate_distance;
        }
      }
      line = selected->line;
      origin = selected->origin;
      range = selected->range;
    }
    CFIndex index = CTLineGetStringIndexForPosition(line, CGPointMake(point.x - origin.x, 0.0));
    if (index == kCFNotFound) {
      index = point.x <= origin.x ? range.location : range.location + range.length;
    }
    const CFIndex line_end = range.location + range.length;
    CFIndex content_end = std::min(line_end, static_cast<CFIndex>(string_.length));
    NSCharacterSet* breaks = HardLineBreakCharacters();
    while (content_end > range.location &&
           [breaks characterIsMember:[string_ characterAtIndex:static_cast<NSUInteger>(content_end - 1)]]) {
      --content_end;
    }
    index = std::min(index, content_end);
    const bool upstream = index == line_end && selected_line + 1 < line_records_.size() &&
                          line_records_[selected_line + 1].range.location == line_end;
    return {
        static_cast<TextOffset>(std::clamp<CFIndex>(index, 0, static_cast<CFIndex>(string_.length))),
        upstream ? TextAffinity::Upstream : TextAffinity::Downstream,
    };
  }

  Rect CaretRect(TextOffset offset, TextAffinity affinity) const override {
    const CFIndex index = std::clamp<CFIndex>(static_cast<CFIndex>(offset), 0, static_cast<CFIndex>(string_.length));
    CTLineRef line = line_;
    CGPoint origin{horizontal_offset_, 0.0};
    float top = 0.0F;
    float height = line_height_;
    if (!line_records_.empty()) {
      const LineRecord* selected = &line_records_.back();
      for (std::size_t line_index = 0; line_index < line_records_.size(); ++line_index) {
        const LineRecord& candidate = line_records_[line_index];
        const CFIndex start = candidate.range.location;
        const CFIndex end = start + candidate.range.length;
        if (index < end ||
            (index == end && (affinity == TextAffinity::Upstream || line_index + 1 == line_records_.size()))) {
          selected = &candidate;
          break;
        }
      }
      line = selected->line;
      origin = selected->origin;
      top = selected->top;
      height = selected->height;
    }
    CGFloat secondary = 0.0;
    const CGFloat primary = CTLineGetOffsetForStringIndex(line, index, &secondary);
    const CGFloat x = affinity == TextAffinity::Upstream && secondary != primary ? secondary : primary;
    return {
        static_cast<float>(origin.x + x),
        top,
        1.0F,
        std::ceil(height),
    };
  }

  std::vector<Rect> RangeRects(TextRange range) const override {
    const CFIndex start =
        std::clamp<CFIndex>(static_cast<CFIndex>(range.start), 0, static_cast<CFIndex>(string_.length));
    const CFIndex end =
        std::clamp<CFIndex>(static_cast<CFIndex>(range.end), start, static_cast<CFIndex>(string_.length));
    if (start == end) {
      return {};
    }

    std::vector<Rect> rects;
    auto append_line = [&](CTLineRef line, CFRange line_range, CGPoint origin, float top, float height) {
      const CFIndex line_start = std::max(start, line_range.location);
      const CFIndex line_end = std::min(end, line_range.location + line_range.length);
      if (line_start >= line_end) {
        return;
      }
      CFArrayRef runs = CTLineGetGlyphRuns(line);
      const CFIndex count = CFArrayGetCount(runs);
      for (CFIndex index = 0; index < count; ++index) {
        CTRunRef run = static_cast<CTRunRef>(const_cast<void*>(CFArrayGetValueAtIndex(runs, index)));
        const CFRange run_range = CTRunGetStringRange(run);
        const CFIndex run_start = std::max(line_start, run_range.location);
        const CFIndex run_end = std::min(line_end, run_range.location + run_range.length);
        if (run_start >= run_end) {
          continue;
        }
        const CFIndex glyph_count = CTRunGetGlyphCount(run);
        if (glyph_count == 0) {
          continue;
        }
        std::vector<CGPoint> positions(static_cast<std::size_t>(glyph_count));
        std::vector<CGSize> advances(static_cast<std::size_t>(glyph_count));
        CTRunGetPositions(run, CFRangeMake(0, 0), positions.data());
        CTRunGetAdvances(run, CFRangeMake(0, 0), advances.data());
        CGFloat left = positions.front().x;
        CGFloat right = left;
        for (std::size_t glyph = 0; glyph < positions.size(); ++glyph) {
          left = std::min(left, positions[glyph].x);
          right = std::max(right, positions[glyph].x + advances[glyph].width);
        }
        const bool rtl = (CTRunGetStatus(run) & kCTRunStatusRightToLeft) != 0;
        // At bidi boundaries a logical offset has two visual edges; select the one inside this CoreText run.
        auto edge = [&](CFIndex offset) {
          if (offset == run_range.location) {
            return rtl ? right : left;
          }
          if (offset == run_range.location + run_range.length) {
            return rtl ? left : right;
          }
          CGFloat secondary = 0.0;
          const CGFloat primary = CTLineGetOffsetForStringIndex(line, offset, &secondary);
          return std::clamp(primary >= left && primary <= right ? primary : secondary, left, right);
        };
        const CGFloat first = edge(run_start);
        const CGFloat last = edge(run_end);
        rects.push_back({
            static_cast<float>(origin.x + std::min(first, last)),
            top,
            static_cast<float>(std::abs(last - first)),
            std::ceil(height),
        });
      }
    };
    if (line_records_.empty()) {
      append_line(
          line_,
          CFRangeMake(0, static_cast<CFIndex>(string_.length)),
          CGPointMake(horizontal_offset_, 0.0),
          0.0F,
          line_height_
      );
    } else {
      for (const LineRecord& line : line_records_) {
        append_line(line.line, line.range, line.origin, line.top, line.height);
      }
    }
    return rects;
  }

  std::vector<InlineObjectPlacement> InlineObjectPlacements(
      std::span<const TextInlineObject> objects, std::span<const TextLineMetrics> lines) const override {
    std::vector<InlineObjectPlacement> placements(objects.size());
    std::size_t placed = 0;
    const auto place_line = [&](CTLineRef line, CGFloat x, float baseline) {
      CFArrayRef runs = CTLineGetGlyphRuns(line);
      for (CFIndex index = 0; index < CFArrayGetCount(runs); ++index) {
        auto run = static_cast<CTRunRef>(CFArrayGetValueAtIndex(runs, index));
        if (!CFDictionaryContainsKey(CTRunGetAttributes(run), kCTRunDelegateAttributeName) ||
            CTRunGetGlyphCount(run) == 0) {
          continue;
        }
        const TextOffset offset = CTRunGetStringRange(run).location;
        const auto object = std::ranges::lower_bound(objects, offset, {}, &TextInlineObject::offset);
        if (object == objects.end() || object->offset != offset) {
          continue;
        }
        CGPoint position;
        CTRunGetPositions(run, CFRangeMake(0, 1), &position);
        const float left = static_cast<float>(x + position.x);
        const float right = left + static_cast<float>(CTRunGetTypographicBounds(run, CFRangeMake(0, 0),
                                                                               nullptr, nullptr, nullptr));
        const bool rtl = (CTRunGetStatus(run) & kCTRunStatusRightToLeft) != 0;
        placements[static_cast<std::size_t>(object - objects.begin())] = {
            rtl ? right : left, rtl ? left : right, baseline - static_cast<float>(position.y)};
        ++placed;
      }
    };
    if (line_records_.empty()) {
      place_line(line_, horizontal_offset_, lines.front().baseline);
    } else {
      for (std::size_t index = 0; index < line_records_.size(); ++index) {
        const auto& line = line_records_[index];
        place_line(line.line, line.origin.x, lines[index].baseline);
      }
    }
    if (placed != objects.size()) {
      return {};
    }
    return placements;
  }

  TextOffset PreviousCaretOffset(TextOffset offset) const override {
    const NSUInteger length = string_.length;
    const NSUInteger target = static_cast<NSUInteger>(std::clamp<TextOffset>(offset, 0, length));
    if (target == 0) {
      return 0;
    }
    return static_cast<TextOffset>([string_ rangeOfComposedCharacterSequenceAtIndex:target - 1].location);
  }

  TextOffset NextCaretOffset(TextOffset offset) const override {
    const NSUInteger length = string_.length;
    const NSUInteger target = static_cast<NSUInteger>(std::clamp<TextOffset>(offset, 0, length));
    if (target >= length) {
      return static_cast<TextOffset>(length);
    }
    return static_cast<TextOffset>(NSMaxRange([string_ rangeOfComposedCharacterSequenceAtIndex:target]));
  }

private:
  struct LineRecord {
    CTLineRef line = nullptr;
    CGPoint origin;
    CFRange range;
    float top = 0.0F;
    float height = 0.0F;
  };

  __strong NSString* string_ = nil;
  CTLineRef line_ = nullptr;
  CTFrameRef frame_ = nullptr;
  std::vector<LineRecord> line_records_;
  std::vector<CGPoint> custom_origins_;
  Size size_;
  TextLayoutMetrics metrics_;
  float line_height_ = 0.0F;
  float horizontal_offset_ = 0.0F;
};

AppKitRenderer::AppKitRenderer() : impl_(std::make_unique<Impl>()) {}

AppKitRenderer::~AppKitRenderer() = default;

FontMetrics AppKitRenderer::Metrics(const Font& font) {
  return impl_->FontFor(font).metrics;
}

TextRunMetrics
AppKitRenderer::MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options) {
  if (text.find_first_of("\r\n") != std::string_view::npos) {
    throw std::invalid_argument("HuxerUI text runs must not contain line breaks");
  }
  return impl_->RunFor(text, style, options).metrics;
}

TextLayoutMetrics AppKitRenderer::MeasureText(std::string_view text, const TextStyle& style, float max_width,
    const TextLayoutOptions& options) {
  return MeasureText(AttributedText(std::string(text)), style, max_width, options);
}

std::unique_ptr<TextLayoutBackend> AppKitRenderer::CreatePlatformTextLayout(
    std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options) {
  return CreatePlatformTextLayout(AttributedText(std::string(text)), style, max_width, options);
}

TextLayoutMetrics AppKitRenderer::MeasureText(const AttributedText& text, const TextStyle& style, float max_width,
    const TextLayoutOptions& options) {
  if (std::isfinite(max_width) && max_width <= 0.0F) {
    return {};
  }
  auto shaping = options;
  shaping.vertical_align = TextVerticalAlign::Top;
  const Size key_size{max_width, 0.0F}; // Drawing entries have a positive height.
  if (const auto cached = impl_->paragraphs.Find({text, style, shaping, key_size})) {
    return cached->metrics;
  }

  const auto prepared = impl_->PrepareParagraph(text, style, shaping);
  auto paragraph = std::make_shared<Impl::CachedParagraph>();
  MacTextLayout layout(text, max_width, shaping, *prepared);
  paragraph->metrics = layout.MetricsValue();
  if (std::isfinite(max_width)) {
    paragraph->metrics.size.width = std::min(paragraph->metrics.size.width, max_width);
  }
  // A measured CTFrame has the same line origins as drawing only for an identical frame rectangle.
  if (shaping.wrap == TextWrap::Word && std::isfinite(max_width) && max_width >= 1.0F && layout.Frame()) {
    paragraph->frame = CFRef<CTFrameRef>{static_cast<CTFrameRef>(CFRetain(layout.Frame()))};
    paragraph->frame_height = paragraph->metrics.size.height;
    paragraph->content_height = paragraph->metrics.size.height;
    paragraph->custom_origins = layout.CustomLineOrigins();
  }
  paragraph->cost = prepared->cost;
  impl_->paragraphs.Store({text, style, std::move(shaping), key_size}, paragraph, false);
  return paragraph->metrics;
}

std::unique_ptr<TextLayoutBackend> AppKitRenderer::CreatePlatformTextLayout(
    const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options) {
  PreparedParagraph prepared(text, style, options, impl_->FontFor(style.font).ct_font.Get());
  return std::make_unique<MacTextLayout>(text, max_width, options, prepared);
}

struct AppKitRenderer::CommandRange {
  std::size_t first = 0;
  std::size_t end = 0;
  std::size_t cursor = 0;
  float scale = 1.0F;
  Point pixel_origin{};
  std::vector<BackdropBatch> batches{};
  std::size_t batch_index = 0;
  std::size_t backdrop_index = 0;

  // All draws in the current batch share one filtered image positioned in backing pixels.
  CFRef<CGImageRef> filtered{};
  CGRect filtered_bounds{};
};

void AppKitRenderer::ReplayDrawing(const Drawing& drawing, CGContextRef context, CommandRange* range) {
  for (const PaintCommand& command : drawing.Commands()) {
    if (std::holds_alternative<PlacePlatformViewCommand>(command)) {
      continue;
    }
    const bool selected = range == nullptr || (range->cursor >= range->first && range->cursor < range->end);
    if (range != nullptr) {
      ++range->cursor;
    }
    if (!selected) {
      continue;
    }
    std::visit([this, context, &drawing, &command, range](const auto& value) {
      using Command = std::remove_cvref_t<decltype(value)>;
      if constexpr (std::same_as<Command, DrawTextCommand>) {
        RenderCommand(context, value, InternalAccess::TextLayoutForPaint(drawing, command));
      } else if constexpr (std::same_as<Command, DrawBackdropCommand>) {
        if (range != nullptr) {
          RenderBackdrop(context, value, *range);
        }
      } else {
        RenderCommand(context, value);
      }
    }, command);
  }
}

void AppKitRenderer::RenderSceneNode(
    const RenderNode& node, CGContextRef context, CommandRange* range, bool apply_opacity) {
  const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
  if (!node.visible || opacity <= 0.0F) {
    return;
  }

  Rect sample;
  if (apply_opacity && opacity < 1.0F && range && range->batch_index < range->batches.size()) {
    sample = BackdropGroupBounds(node, std::span{range->batches}.subspan(range->batch_index), range->scale);
    // A partial repaint stores only the damaged region. Convert scene pixels to offsets in that bitmap.
    sample.x -= range->pixel_origin.x;
    sample.y -= range->pixel_origin.y;
    sample = sample.Intersection({0, 0, static_cast<float>(CGBitmapContextGetWidth(context)),
                                 static_cast<float>(CGBitmapContextGetHeight(context))});
  }
  // Quartz transparency layers cannot expose their pixels. Seed only the readable part of the group.
  if (!sample.IsEmpty()) {
    const CGRect clip_box = CGContextGetClipBoundingBox(context);
    if (!CGRectIsEmpty(clip_box)) {
      const auto width = CGBitmapContextGetWidth(context);
      const auto height = CGBitmapContextGetHeight(context);
      CFRef<CGContextRef> group{CreateBackdropContext(width, height)};
      if (group.Get()) {
        CGContextFlush(context);
        const auto* parent = static_cast<const std::byte*>(CGBitmapContextGetData(context));
        auto* pixels = static_cast<std::byte*>(CGBitmapContextGetData(group.Get()));
        const auto source_stride = CGBitmapContextGetBytesPerRow(context);
        const auto target_stride = CGBitmapContextGetBytesPerRow(group.Get());
        const auto left = static_cast<std::size_t>(sample.x) * 4;
        const auto bottom = static_cast<std::size_t>(sample.y + sample.height);
        for (auto y = static_cast<std::size_t>(sample.y); y < bottom; ++y) {
          std::copy_n(parent + y * source_stride + left, static_cast<std::size_t>(sample.width) * 4,
                      pixels + y * target_stride + left);
        }
        CGContextConcatCTM(group.Get(), CGContextGetCTM(context));
        CGContextClipToRect(group.Get(), clip_box);
        RenderSceneNode(node, group.Get(), range, false);
        const CFRef<CGImageRef> image{CGBitmapContextCreateImage(group.Get())};
        if (!image.Get()) return;
        CGContextSaveGState(context);
        UseBackdropPixels(context, height);
        const Size size{static_cast<float>(width), static_cast<float>(height)};
        const Rect full{0, 0, size.width, size.height};
        const auto region = CGRectMake(sample.x, sample.y, sample.width, sample.height);
        // Only the sample contains the parent. Interpolate premultiplied RGBA there and use source-over elsewhere.
        CGContextSaveGState(context);
        CGContextSetBlendMode(context, kCGBlendModeDestinationOut);
        CGContextSetRGBFillColor(context, 0, 0, 0, opacity);
        CGContextFillRect(context, region);
        CGContextSetBlendMode(context, kCGBlendModePlusLighter);
        DrawCGImage(context, image.Get(), size, sample, sample, ImageSampling::Nearest, opacity);
        CGContextRestoreGState(context);
        CGContextBeginPath(context);
        CGContextAddRect(context, CGRectMake(0, 0, width, height));
        CGContextAddRect(context, region);
        CGContextEOClip(context);
        DrawCGImage(context, image.Get(), size, full, full, ImageSampling::Nearest, opacity);
        CGContextRestoreGState(context);
        return;
      }
    }
  }

  Transform2D transform = node.transform;
  transform.translate_x += node.offset.x;
  transform.translate_y += node.offset.y;
  const bool transformed = !transform.IsIdentity();
  if (transformed) {
    RenderCommand(context, PushTransformCommand{transform});
  }

  const bool translucent = apply_opacity && opacity < 1.0F;
  if (translucent) {
    CGContextSaveGState(context);
    CGContextSetAlpha(context, opacity);
    CGContextBeginTransparencyLayer(context, nullptr);
  }

  ReplayDrawing(node.content, context, range);
  for (const RenderClip& clip : node.child_clips) {
    std::visit([&](const auto& command) { RenderCommand(context, command); }, clip);
  }
  const bool children_transformed = !node.children_transform.IsIdentity();
  if (children_transformed) {
    RenderCommand(context, PushTransformCommand{node.children_transform});
  }
  for (const RenderNode* child : node.children) {
    if (child != nullptr) {
      RenderSceneNode(*child, context, range);
    }
  }
  if (children_transformed) {
    RenderCommand(context, PopTransformCommand{});
  }
  for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
    RenderCommand(context, PopClipCommand{});
  }
  ReplayDrawing(node.foreground, context, range);
  if (translucent) {
    CGContextEndTransparencyLayer(context);
    CGContextRestoreGState(context);
  }
  if (transformed) {
    RenderCommand(context, PopTransformCommand{});
  }
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawRectCommand& command) {
  if (command.rect.IsEmpty()) {
    return;
  }
  if (!command.corner_radii.IsUniform()) {
    RenderCommand(context, FillPathCommand{
        Path::RoundedRect(command.rect, command.corner_radii), command.brush, command.rect});
    return;
  }
  const float radius = command.corner_radii.top_left;
  std::visit(
      [&](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Color>) {
          SetFillColor(context, value);
          const CGRect rect = CGRectMake(command.rect.x, command.rect.y, command.rect.width, command.rect.height);
          if (radius > 0.0F) {
            const CFRef<CGPathRef> path(CGPathCreateWithRoundedRect(rect, radius, radius, nullptr));
            CGContextAddPath(context, path.Get());
            CGContextFillPath(context);
          } else {
            CGContextFillRect(context, rect);
          }
        } else {
          CGContextSaveGState(context);
          ClipGradientRect(context, command.rect, radius);
          DrawGradient(context, command.rect, value);
          CGContextRestoreGState(context);
        }
      },
      command.brush.Get()
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawTextCommand& command,
    const TextLayoutBackend* prepared) {
  if (command.rect.width <= 0.0F || command.rect.height <= 0.0F) {
    return;
  }
  const CGRect clip_rect = CGRectMake(command.rect.x, command.rect.y, command.rect.width, command.rect.height);
  if (!CGRectIntersectsRect(CGContextGetClipBoundingBox(context), clip_rect)) {
    return;
  }
  const auto* resolved = dynamic_cast<const MacTextLayout*>(prepared);
  const auto paragraph = resolved ? nullptr : impl_->ParagraphFor(command);
  const float content_height = resolved ? resolved->MetricsValue().size.height : paragraph->content_height;
  const float frame_height = resolved ? content_height : paragraph->frame_height;
  const float horizontal_offset = resolved ? resolved->HorizontalOffset() : 0.0F;
  const float remaining_height = std::max(0.0F, command.rect.height - content_height);
  float vertical_offset = 0.0F;
  if (command.options.vertical_align == TextVerticalAlign::Center) {
    vertical_offset = remaining_height * 0.5F;
  } else if (command.options.vertical_align == TextVerticalAlign::Bottom) {
    vertical_offset = remaining_height;
  }

  CGContextSaveGState(context);
  CGContextClipToRect(context, CGRectMake(command.rect.x, command.rect.y, command.rect.width, command.rect.height));
  CGContextTranslateCTM(
      context,
      command.rect.x + command.paragraph_offset.x + horizontal_offset,
      command.rect.y + frame_height + vertical_offset + command.paragraph_offset.y
  );
  CGContextScaleCTM(context, 1.0, -1.0);
  CGContextSetTextMatrix(context, CGAffineTransformIdentity);
  if (const CTLineRef line = resolved ? resolved->Line() : nullptr) {
    const CGPoint origin{0.0, frame_height - resolved->MetricsValue().first_baseline};
    DrawLineDecorations(context, line, origin, command.style.foreground, true);
    CGContextSetTextPosition(context, origin.x, origin.y);
    CTLineDraw(line, context);
    DrawLineDecorations(context, line, origin, command.style.foreground, false);
  } else if (const CTFrameRef frame = resolved ? resolved->Frame() : paragraph->frame.Get()) {
    const auto& custom_origins = resolved ? resolved->CustomLineOrigins() : paragraph->custom_origins;
    if (!custom_origins.empty()) {
      CFArrayRef lines = CTFrameGetLines(frame);
      const CFIndex count = std::min<CFIndex>(CFArrayGetCount(lines), static_cast<CFIndex>(custom_origins.size()));
      for (CFIndex i = 0; i < count; ++i) {
        CTLineRef ct_line = static_cast<CTLineRef>(CFArrayGetValueAtIndex(lines, i));
        const CGPoint origin = custom_origins[static_cast<std::size_t>(i)];
        DrawLineDecorations(context, ct_line, origin, command.style.foreground, true);
        CGContextSetTextPosition(context, origin.x, origin.y);
        CTLineDraw(ct_line, context);
        DrawLineDecorations(context, ct_line, origin, command.style.foreground, false);
      }
    } else {
      DrawParagraphDecorations(context, frame, command.style.foreground, true);
      CTFrameDraw(frame, context);
      DrawParagraphDecorations(context, frame, command.style.foreground, false);
    }
  }
  CGContextRestoreGState(context);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawTextRunsCommand& command) {
  for (const TextRun& run : command.runs) {
    if (run.text.empty() || run.style.foreground.alpha <= 0.0F) {
      continue;
    }
    const Impl::CachedRun& cached = impl_->RunFor(run.text, run.style, run.shaping);
    CGContextSaveGState(context);
    CGContextTranslateCTM(context, 0.0, run.baseline_origin.y);
    CGContextScaleCTM(context, 1.0, -1.0);
    CGContextSetTextMatrix(context, CGAffineTransformIdentity);
    SetFillColor(context, run.style.foreground);
    CGContextSetTextPosition(context, run.baseline_origin.x, 0.0);
    CTLineDraw(cached.line.Get(), context);
    CGContextRestoreGState(context);
  }
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawImageCommand& command) {
  DrawCGImage(
      context,
      impl_->ImageFor(command.image),
      RasterImageSize(command.image),
      command.source,
      command.destination,
      command.sampling,
      command.opacity
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawExternalTextureCommand& command) {
  DrawCGImage(
      context,
      impl_->ImageFor(command.texture),
      command.texture->IntrinsicSize(),
      command.source,
      command.destination,
      command.sampling,
      command.opacity
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawCircleCommand& command) {
  if (command.radius <= 0.0F || command.color.alpha <= 0.0F) {
    return;
  }
  SetFillColor(context, command.color);
  const float diameter = command.radius * 2.0F;
  CGContextFillEllipseInRect(
      context,
      CGRectMake(command.center.x - command.radius, command.center.y - command.radius, diameter, diameter)
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawLineCommand& command) {
  if (command.start == command.end || command.style.width <= 0.0F || command.color.alpha <= 0.0F) {
    return;
  }
  CGContextSaveGState(context);
  SetStrokeColor(context, command.color);
  ApplyStrokeStyle(context, command.style);
  CGContextMoveToPoint(context, command.start.x, command.start.y);
  CGContextAddLineToPoint(context, command.end.x, command.end.y);
  CGContextStrokePath(context);
  CGContextRestoreGState(context);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawArcCommand& command) {
  if (command.radius <= 0.0F || command.style.width <= 0.0F || command.color.alpha <= 0.0F ||
      !std::isfinite(command.start_angle) || !std::isfinite(command.sweep_angle) || command.sweep_angle == 0.0F) {
    return;
  }

  CGMutablePathRef path = CGPathCreateMutable();
  CGPathAddRelativeArc(
      path,
      nullptr,
      command.center.x,
      command.center.y,
      command.radius,
      command.start_angle,
      command.sweep_angle
  );
  if (std::abs(command.sweep_angle) >= 2.0F * std::numbers::pi_v<float> - 0.0001F) {
    CGPathCloseSubpath(path);
  }
  CGContextSaveGState(context);
  SetStrokeColor(context, command.color);
  ApplyStrokeStyle(context, command.style);
  CGContextAddPath(context, path);
  CGContextStrokePath(context);
  CGContextRestoreGState(context);
  CGPathRelease(path);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawBorderCommand& command) {
  if (command.style.width <= 0.0F || command.color.alpha <= 0.0F) {
    return;
  }
  if (!command.corner_radii.IsUniform() || !command.style.dash_pattern.empty() ||
      command.style.join != StrokeJoin::Miter || command.style.miter_limit != 4.0F) {
    RenderCommand(context,
                  StrokePathCommand{
                      CreateBorderStrokePath(command.rect, command.corner_radii, command.style.width),
                      command.color,
                      command.rect,
                      command.style,
                  });
    return;
  }
  const float inset = command.style.width * 0.5F;
  const CGRect rect = CGRectMake(
      command.rect.x + inset,
      command.rect.y + inset,
      std::max(0.0F, command.rect.width - command.style.width),
      std::max(0.0F, command.rect.height - command.style.width)
  );
  const float radius = std::max(0.0F, command.corner_radii.top_left - inset);
  CGPathRef path = CGPathCreateWithRoundedRect(rect, radius, radius, nullptr);
  CGContextSaveGState(context);
  SetStrokeColor(context, command.color);
  ApplyStrokeStyle(context, command.style);
  CGContextAddPath(context, path);
  CGContextStrokePath(context);
  CGContextRestoreGState(context);
  CGPathRelease(path);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawShadowCommand& command) {
  const ResolvedShadow resolved = ResolveShadow(command);
  if (resolved.IsEmpty() || command.color.alpha <= 0.0F) {
    return;
  }
  if (!command.corner_radii.IsUniform()) {
    RenderCommand(context, CreatePathShadow(command, resolved));
    return;
  }
  const Rect& rect = command.rect;
  const CGRect original = CGRectMake(rect.x, rect.y, rect.width, rect.height);
  const Rect& box = resolved.caster;
  const CGRect shifted = CGRectMake(box.x, box.y, box.width, box.height);
  const CFRef<CGPathRef> excluded_path(
      CGPathCreateWithRoundedRect(original, command.corner_radii.top_left, command.corner_radii.top_left, nullptr));
  const CFRef<CGPathRef> caster(
      CGPathCreateWithRoundedRect(shifted, resolved.corner_radii.top_left, resolved.corner_radii.top_left, nullptr));
  DrawOuterShadow(context, caster.Get(), excluded_path.Get(), PathFillRule::EvenOdd, {}, resolved.bounds, command.color,
                  resolved.standard_deviation);
}

void AppKitRenderer::RenderBackdrop(CGContextRef context, const DrawBackdropCommand& command, CommandRange& range) {
  if (range.batch_index == range.batches.size()) {
    return;
  }
  const auto& batch = range.batches[range.batch_index];
  if (batch[range.backdrop_index].command_index != range.cursor - 1) {
    return;
  }
  if (range.backdrop_index == 0) {
    range.filtered = CFRef<CGImageRef>{impl_->backdrop.Filter(context, batch, range.filtered_bounds)};
  }
  // Draw at the original position so each consumer keeps its individual clip and transform.
  if (range.filtered.Get() != nullptr) {
    const CGRect output = range.filtered_bounds;
    const float width = static_cast<float>(output.size.width);
    const float height = static_cast<float>(output.size.height);
    RenderCommand(context, PushPathClipCommand{Path::RoundedRect(command.rect, command.corner_radii)});
    UseBackdropPixels(context, CGBitmapContextGetHeight(context));
    CGContextSetBlendMode(context, kCGBlendModeCopy);
    DrawCGImage(context, range.filtered.Get(), {width, height}, {0, 0, width, height},
                {static_cast<float>(output.origin.x), static_cast<float>(output.origin.y), width, height},
                ImageSampling::Nearest, 1.0F);
    RenderCommand(context, PopClipCommand{});
  }
  if (++range.backdrop_index == batch.size()) {
    range.filtered = CFRef<CGImageRef>{};
    range.backdrop_index = 0;
    ++range.batch_index;
  }
}

void AppKitRenderer::RenderCommand(CGContextRef context, const FillPathCommand& command) {
  if (command.path.IsEmpty()) {
    return;
  }
  const CFRef<CGPathRef> path(CreatePath(command.path));
  std::visit(
      [&](const auto& value) {
        CGContextSaveGState(context);
        CGContextAddPath(context, path.Get());
        if constexpr (std::same_as<std::decay_t<decltype(value)>, Color>) {
          SetFillColor(context, value);
          FillCurrentPath(context, command.fill_rule);
        } else {
          ClipCurrentPath(context, command.fill_rule);
          DrawGradient(context, command.brush_bounds, value);
        }
        CGContextRestoreGState(context);
      },
      command.brush.Get()
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const StrokePathCommand& command) {
  if (command.path.IsEmpty() || command.style.width <= 0.0F) {
    return;
  }
  std::visit(
      [&](const auto& value) {
        CGContextSaveGState(context);
        if constexpr (std::same_as<std::decay_t<decltype(value)>, Color>) {
          const CFRef<CGPathRef> path(CreatePath(command.path));
          SetStrokeColor(context, value);
          ApplyStrokeStyle(context, command.style);
          CGContextAddPath(context, path.Get());
          CGContextStrokePath(context);
        } else {
          ClipStrokePath(context, command.path, command.style);
          DrawGradient(context, command.brush_bounds, value);
        }
        CGContextRestoreGState(context);
      },
      command.brush.Get()
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const DrawPathShadowCommand& command) {
  if (command.path.IsEmpty() || command.color.alpha <= 0.0F) {
    return;
  }
  const CFRef<CGPathRef> path(CreatePath(command.path));
  const CFRef<CGPathRef> excluded_path(command.excluded_path ? CreatePath(*command.excluded_path) : nullptr);
  DrawOuterShadow(context, path.Get(), excluded_path.Get() ? excluded_path.Get() : path.Get(), command.fill_rule,
                  command.offset, ShadowBounds(command), command.color, command.blur_radius / 3.0F);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const PushClipCommand& command) {
  if (!command.corner_radii.IsUniform()) {
    RenderCommand(context, PushPathClipCommand{Path::RoundedRect(command.rect, command.corner_radii)});
    return;
  }
  CGContextSaveGState(context);
  const CGRect rect = CGRectMake(command.rect.x, command.rect.y, command.rect.width, command.rect.height);
  if (command.corner_radii.top_left <= 0.0F) {
    CGContextClipToRect(context, rect);
    return;
  }
  const float radius = command.corner_radii.top_left;
  CGPathRef path = CGPathCreateWithRoundedRect(rect, radius, radius, nullptr);
  CGContextAddPath(context, path);
  CGContextClip(context);
  CGPathRelease(path);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const PushPathClipCommand& command) {
  CGContextSaveGState(context);
  CGPathRef path = CreatePath(command.path);
  CGContextAddPath(context, path);
  if (command.fill_rule == PathFillRule::EvenOdd) {
    CGContextEOClip(context);
  } else {
    CGContextClip(context);
  }
  CGPathRelease(path);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const PopClipCommand&) {
  CGContextRestoreGState(context);
}

void AppKitRenderer::RenderCommand(CGContextRef context, const PushTransformCommand& command) {
  CGContextSaveGState(context);
  CGContextConcatCTM(
      context,
      CGAffineTransformMake(
          command.transform.m11,
          command.transform.m12,
          command.transform.m21,
          command.transform.m22,
          command.transform.translate_x,
          command.transform.translate_y
      )
  );
}

void AppKitRenderer::RenderCommand(CGContextRef context, const PopTransformCommand&) {
  CGContextRestoreGState(context);
}

void AppKitRenderer::RenderCommand(CGContextRef, const PlacePlatformViewCommand&) {}

void AppKitRenderer::Draw(CGContextRef context, CGRect dirty_rect, const RenderFrame* frame) {
  DrawSlice(context, dirty_rect, frame, 0, std::numeric_limits<std::size_t>::max(), true, dirty_rect);
}

void AppKitRenderer::DrawSlice(
    CGContextRef context,
    CGRect dirty_rect,
    const RenderFrame* frame,
    std::size_t first_command,
    std::size_t command_count,
    bool draw_background,
    CGRect viewport
) {
  impl_->PruneExternalTextures();
  const std::size_t end_command = command_count > std::numeric_limits<std::size_t>::max() - first_command
                                      ? std::numeric_limits<std::size_t>::max()
                                      : first_command + command_count;
  if (frame != nullptr && command_count > 0 && RenderSceneHasBackdrop(frame->scene.root)) {
    // AppKit's implicit backing scale is part of the user-to-device transform.
    const auto transform = CGContextGetUserSpaceToDeviceSpaceTransform(context);
    const auto scale = std::max(std::hypot(transform.a, transform.b), std::hypot(transform.c, transform.d));
    auto batches = scale > 0.0 ? PlanBackdropBatches(*frame->scene.root, first_command, command_count,
                                                     static_cast<float>(1.0 / scale))
                               : std::vector<BackdropBatch>{};
    if (!batches.empty()) {
      const Rect viewport_bounds{
          static_cast<float>(viewport.origin.x),
          static_cast<float>(viewport.origin.y),
          static_cast<float>(viewport.size.width),
          static_cast<float>(viewport.size.height),
      };
      const Rect dirty_bounds{
          static_cast<float>(dirty_rect.origin.x),
          static_cast<float>(dirty_rect.origin.y),
          static_cast<float>(dirty_rect.size.width),
          static_cast<float>(dirty_rect.size.height),
      };
      if (const auto repaint = PlanBackdropRepaint(batches, dirty_bounds, viewport_bounds, static_cast<float>(scale))) {
        const double px_left = std::floor(static_cast<double>(repaint->x) * scale + 1e-3);
        const double px_top = std::floor(static_cast<double>(repaint->y) * scale + 1e-3);
        const double px_right = std::ceil(static_cast<double>(repaint->x + repaint->width) * scale - 1e-3);
        const double px_bottom = std::ceil(static_cast<double>(repaint->y + repaint->height) * scale - 1e-3);
        const double sub_width = px_right - px_left;
        const double sub_height = px_bottom - px_top;
        if (sub_width > 0.0 && sub_height > 0.0 && sub_width <= 16384.0 && sub_height <= 16384.0) {
          const CFRef<CGContextRef> surface{
              CreateBackdropContext(static_cast<std::size_t>(sub_width), static_cast<std::size_t>(sub_height))};
          if (surface.Get()) {
            CGContextTranslateCTM(surface.Get(), -px_left, sub_height + px_top);
            CGContextScaleCTM(surface.Get(), scale, -scale);
            const float logical_x = static_cast<float>(px_left / scale);
            const float logical_y = static_cast<float>(px_top / scale);
            const float logical_width = static_cast<float>(sub_width / scale);
            const float logical_height = static_cast<float>(sub_height / scale);
            if (draw_background) {
              SetFillColor(surface.Get(), Color::Rgb(247, 248, 250));
              CGContextFillRect(surface.Get(), CGRectMake(logical_x, logical_y, logical_width, logical_height));
            }
            CommandRange range{first_command, end_command, 0, static_cast<float>(scale),
                               {static_cast<float>(px_left), static_cast<float>(px_top)}, std::move(batches)};
            RenderSceneNode(*frame->scene.root, surface.Get(), &range);
            const CFRef<CGImageRef> image{CGBitmapContextCreateImage(surface.Get())};
            CGContextSaveGState(context);
            CGContextClipToRect(context, dirty_rect);
            DrawCGImage(context, image.Get(), {logical_width, logical_height},
                {0.0F, 0.0F, logical_width, logical_height},
                {logical_x, logical_y, logical_width, logical_height}, ImageSampling::Nearest, 1.0F);
            CGContextRestoreGState(context);
            return;
          }
        }
      }
    }
  }
  CGContextSaveGState(context);
  CGContextClipToRect(context, dirty_rect);
  if (draw_background) {
    SetFillColor(context, Color::Rgb(247, 248, 250));
    CGContextFillRect(context, dirty_rect);
  }
  if (frame != nullptr && frame->scene.root != nullptr && command_count > 0) {
    CommandRange range{first_command, end_command, 0};
    RenderSceneNode(*frame->scene.root, context, &range);
  }
  CGContextRestoreGState(context);
}

Bitmap AppKitRenderer::Rasterize(const RenderFrame& frame, Rect bounds, float scale) {
  const Size pixels = BitmapDimensions(bounds, scale);
  const CFRef<CGContextRef> context{CreateBackdropContext(static_cast<std::size_t>(pixels.width),
                                                         static_cast<std::size_t>(pixels.height))};
  if (!context.Get()) return {};
  CGContextTranslateCTM(context.Get(), 0, pixels.height);
  CGContextScaleCTM(context.Get(), scale, -scale);
  const CGRect viewport = CGRectMake(0, 0, bounds.width, bounds.height);
  DrawSlice(context.Get(), viewport, &frame, 0, std::numeric_limits<std::size_t>::max(), false, viewport);
  const CFRef<CGImageRef> image{CGBitmapContextCreateImage(context.Get())};
  return CopyCGImagePixels(image.Get(), scale);
}

std::unique_ptr<OffscreenRenderer> OffscreenRenderer::Create() {
  return std::make_unique<OffscreenRendererImpl<AppKitRenderer>>();
}

} // namespace huxerui::detail
