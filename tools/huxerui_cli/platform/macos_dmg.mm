#include "platform.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <copyfile.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include "toolchain.h"

namespace huxerui::cli::detail {
namespace {

// Slightly taller than `dmg_window_height` so the background bleeds behind modern Finder's translucent bottom chrome
// without leaving a white seam.
constexpr double dmg_canvas_width = 660.0;
constexpr double dmg_canvas_height = 452.0;
constexpr int dmg_window_left = 280;
constexpr int dmg_window_top = 200;
constexpr int dmg_window_height = 448;
constexpr std::uint32_t dmg_app_icon_x = 185;
constexpr std::uint32_t dmg_apps_icon_x = 475;
constexpr std::uint32_t dmg_visible_icon_y = 214;
// Park hidden entries off-canvas horizontally rather than below `dmg_canvas_height`: large Y coordinates expand
// Finder's vertical scroll range into blank canvas, whereas horizontal placement keeps vertical scrolling locked and
// leaves the initial viewport clean even when `AppleShowAllFiles` (`Cmd+Shift+.`) is enabled.
constexpr std::uint32_t dmg_hidden_icon_x = 920;
constexpr std::uint32_t dmg_hidden_icon_y = 180;
// Seconds between the HFS+ epoch (1904-01-01 00:00:00 UTC) and the Unix epoch (1970-01-01 00:00:00 UTC).
constexpr std::uint32_t hfs_epoch_offset = 2082844800U;

struct AccentColor {
  double r = 0.055;
  double g = 0.565;
  double b = 0.898;
};

struct DsStoreRecord {
  std::u16string sort_key;
  std::u16string filename;
  std::array<char, 4> code;
  std::vector<std::uint8_t> payload;
};

class ScopedDirectoryCleanup final {
public:
  explicit ScopedDirectoryCleanup(std::filesystem::path path) : path_(std::move(path)) {}

  ~ScopedDirectoryCleanup() {
    if (!path_.empty()) {
      std::error_code ignored;
      std::filesystem::remove_all(path_, ignored);
    }
  }

  ScopedDirectoryCleanup(const ScopedDirectoryCleanup&) = delete;
  ScopedDirectoryCleanup& operator=(const ScopedDirectoryCleanup&) = delete;

private:
  std::filesystem::path path_;
};

class ScopedMountedImage final {
public:
  explicit ScopedMountedImage(std::filesystem::path mount_point) : mount_point_(std::move(mount_point)) {}

  ~ScopedMountedImage() {
    if (mounted_) {
      RunProcessCapture({"/usr/bin/hdiutil", {"detach", mount_point_.string(), "-force"}, {}});
    }
  }

  ScopedMountedImage(const ScopedMountedImage&) = delete;
  ScopedMountedImage& operator=(const ScopedMountedImage&) = delete;

  void MarkMounted() noexcept {
    mounted_ = true;
  }

  void Detach() {
    if (!mounted_) {
      return;
    }
    ::sync();
    ProcessResult result = RunProcessCapture({"/usr/bin/hdiutil", {"detach", mount_point_.string()}, {}});
    if (result.exit_code != 0) {
      result = RunProcessCapture({"/usr/bin/hdiutil", {"detach", mount_point_.string(), "-force"}, {}});
    }
    mounted_ = false;
    if (result.exit_code != 0) {
      throw std::runtime_error("HuxerUI cannot detach temporary macOS disk image:\n" + result.output);
    }
  }

private:
  std::filesystem::path mount_point_;
  bool mounted_ = false;
};

NSString* PathToNSString(const std::filesystem::path& path) {
  return [NSString stringWithUTF8String:path.c_str()];
}

NSString* ToNSString(std::string_view text) {
  return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding];
}

NSColor* MakeSrgbColor(double r, double g, double b, double a = 1.0) {
  return [NSColor colorWithSRGBRed:r green:g blue:b alpha:a];
}

NSColor* MakeHexColor(std::uint32_t rgb, double alpha = 1.0) {
  return MakeSrgbColor(((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, alpha);
}

std::string SanitizeVolumeName(std::string_view candidate, std::string_view fallback) {
  std::string source = candidate.empty() ? std::string(fallback) : std::string(candidate);
  for (char& ch : source) {
    if (ch == '/' || ch == ':' || ch == '\0') {
      ch = '-';
    }
  }
  while (!source.empty() && source.front() == '.') {
    source.erase(source.begin());
  }
  return source.empty() ? "Application" : source;
}

std::uintmax_t EstimateDirectoryBytes(const std::filesystem::path& root) {
  std::uintmax_t total = 0;
  std::error_code error;
  for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end; it.increment(error)) {
    const std::filesystem::file_status status = it->symlink_status(error);
    total += 4096;
    if (!error && std::filesystem::is_regular_file(status)) {
      const std::uintmax_t file_size = std::filesystem::file_size(it->path(), error);
      if (!error) {
        total += file_size;
      }
    }
  }
  return total;
}

std::filesystem::path FindBundleIconPath(const std::filesystem::path& bundle_path) {
  const std::filesystem::path resources = bundle_path / "Contents/Resources";
  const std::filesystem::path plist_path = bundle_path / "Contents/Info.plist";
  if (std::filesystem::is_regular_file(plist_path)) {
    NSDictionary* plist =
        [NSDictionary dictionaryWithContentsOfURL:[NSURL fileURLWithPath:PathToNSString(plist_path)]];
    NSString* icon_entry = [plist[@"CFBundleIconFile"] isKindOfClass:[NSString class]] ? plist[@"CFBundleIconFile"]
                                                                                       : nil;
    if (icon_entry != nil && icon_entry.length > 0) {
      std::filesystem::path candidate = resources / icon_entry.UTF8String;
      if (!candidate.has_extension()) {
        candidate.replace_extension(".icns");
      }
      if (std::filesystem::is_regular_file(candidate)) {
        return candidate;
      }
    }
  }
  const std::filesystem::path default_icon = resources / "AppIcon.icns";
  if (std::filesystem::is_regular_file(default_icon)) {
    return default_icon;
  }
  std::error_code error;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(resources, error)) {
    if (entry.is_regular_file(error) && entry.path().extension() == ".icns") {
      return entry.path();
    }
  }
  return {};
}

AccentColor ExtractIconAccentColor(NSImage* icon) {
  AccentColor fallback;
  if (icon == nil) {
    return fallback;
  }
  constexpr int sample_dim = 32;
  std::array<std::uint8_t, sample_dim * sample_dim * 4> pixels{};
  CGColorSpaceRef color_space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context = CGBitmapContextCreate(pixels.data(), sample_dim, sample_dim, 8, sample_dim * 4, color_space,
                                               kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(color_space);
  if (context == nullptr) {
    return fallback;
  }

  [NSGraphicsContext saveGraphicsState];
  [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithCGContext:context flipped:NO]];
  [icon drawInRect:NSMakeRect(0, 0, sample_dim, sample_dim)
          fromRect:NSZeroRect
         operation:NSCompositingOperationCopy
          fraction:1.0];
  [NSGraphicsContext restoreGraphicsState];
  CGContextRelease(context);

  // Unpremultiply sampled sRGB pixels and weight by squared saturation so neutral white/grey icon frames do not wash
  // out the brand color; monochrome icons fall below `weight_sum` and keep the default blue accent.
  double weighted_r = 0.0;
  double weighted_g = 0.0;
  double weighted_b = 0.0;
  double weight_sum = 0.0;
  for (std::size_t i = 0; i < pixels.size(); i += 4) {
    const double a = pixels[i + 3] / 255.0;
    if (a < 0.6) {
      continue;
    }
    const double r = std::clamp((pixels[i + 0] / 255.0) / a, 0.0, 1.0);
    const double g = std::clamp((pixels[i + 1] / 255.0) / a, 0.0, 1.0);
    const double b = std::clamp((pixels[i + 2] / 255.0) / a, 0.0, 1.0);
    const double max_c = std::max({r, g, b});
    const double min_c = std::min({r, g, b});
    const double sat = max_c > 0.0 ? (max_c - min_c) / max_c : 0.0;
    if (sat < 0.24 || max_c < 0.22) {
      continue;
    }
    const double weight = sat * sat * a;
    weighted_r += r * weight;
    weighted_g += g * weight;
    weighted_b += b * weight;
    weight_sum += weight;
  }
  if (weight_sum < 1.5) {
    return fallback;
  }

  double r = weighted_r / weight_sum;
  double g = weighted_g / weight_sum;
  double b = weighted_b / weight_sum;
  // Cap relative luminance so badge text, chevrons, and dashed borders stay legible against the light canvas.
  const double luminance = 0.2126 * r + 0.7152 * g + 0.0722 * b;
  if (luminance > 0.62) {
    const double scale = 0.62 / luminance;
    r *= scale;
    g *= scale;
    b *= scale;
  }
  return {std::clamp(r, 0.05, 0.88), std::clamp(g, 0.05, 0.82), std::clamp(b, 0.08, 0.94)};
}

CGImageRef RenderBackgroundCgImage(int scale, std::string_view title_text, std::string_view version_text,
                                   const AccentColor& accent) {
  const NSInteger px_w = static_cast<NSInteger>(dmg_canvas_width * scale);
  const NSInteger px_h = static_cast<NSInteger>(dmg_canvas_height * scale);
  NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                  pixelsWide:px_w
                                                                  pixelsHigh:px_h
                                                               bitsPerSample:8
                                                             samplesPerPixel:4
                                                                    hasAlpha:YES
                                                                    isPlanar:NO
                                                              colorSpaceName:NSCalibratedRGBColorSpace
                                                                 bytesPerRow:0
                                                                bitsPerPixel:0];
  rep.size = NSMakeSize(dmg_canvas_width, dmg_canvas_height);

  [NSGraphicsContext saveGraphicsState];
  NSGraphicsContext* ns_ctx = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];
  [NSGraphicsContext setCurrentContext:ns_ctx];
  CGContextRef ctx = ns_ctx.CGContext;

  // Draw vector geometry in top-left coordinates matching Finder's `Iloc` icon positions, then restore the unflipped
  // Quartz coordinate space below before drawing upright CoreText glyphs.
  CGContextTranslateCTM(ctx, 0.0, dmg_canvas_height);
  CGContextScaleCTM(ctx, 1.0, -1.0);

  const NSRect full_rect = NSMakeRect(0.0, 0.0, dmg_canvas_width, dmg_canvas_height);
  NSGradient* bg_grad = [[NSGradient alloc] initWithStartingColor:MakeHexColor(0xF8FAFD, 1.0)
                                                      endingColor:MakeHexColor(0xE6EEF8, 1.0)];
  [bg_grad drawInRect:full_rect angle:90.0];

  NSGradient* glow = [[NSGradient alloc] initWithStartingColor:MakeSrgbColor(accent.r, accent.g, accent.b, 0.11)
                                                   endingColor:MakeSrgbColor(accent.r, accent.g, accent.b, 0.0)];
  [glow drawFromCenter:NSMakePoint(dmg_canvas_width * 0.5, 92.0)
                radius:0.0
              toCenter:NSMakePoint(dmg_canvas_width * 0.5, 140.0)
                radius:340.0
               options:0];

  NSString* ns_title = ToNSString(title_text);
  NSString* ns_badge = nil;
  if (!version_text.empty()) {
    std::string formatted(version_text);
    if (formatted.front() != 'v' && formatted.front() != 'V') {
      formatted.insert(formatted.begin(), 'v');
    }
    ns_badge = ToNSString(formatted);
  }

  NSFont* badge_font = [NSFont monospacedDigitSystemFontOfSize:11.0 weight:NSFontWeightSemibold];
  NSDictionary* badge_attrs = @{
    NSFontAttributeName : badge_font,
    NSForegroundColorAttributeName : MakeSrgbColor(accent.r * 0.85, accent.g * 0.85, accent.b * 0.90, 1.0),
  };
  CTLineRef badge_line =
      ns_badge != nil ? CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)[[NSAttributedString alloc]
                            initWithString:ns_badge
                                attributes:badge_attrs])
                      : nullptr;
  const double badge_w =
      badge_line != nullptr ? CTLineGetTypographicBounds(badge_line, nullptr, nullptr, nullptr) : 0.0;
  const CGFloat pill_w = badge_line != nullptr ? static_cast<CGFloat>(badge_w) + 16.0 : 0.0;
  const CGFloat pill_gap = badge_line != nullptr ? 10.0 : 0.0;
  const CGFloat pill_h = 20.0;
  constexpr CGFloat header_margin = 36.0;
  const CGFloat max_title_w = dmg_canvas_width - header_margin * 2.0 - pill_gap - pill_w;

  CGFloat title_pt = 21.0;
  NSFont* title_font = nil;
  NSDictionary* title_attrs = nil;
  CTLineRef raw_title_line = nullptr;
  double raw_title_w = 0.0;
  while (title_pt >= 15.0) {
    if (raw_title_line != nullptr) {
      CFRelease(raw_title_line);
    }
    title_font = [NSFont systemFontOfSize:title_pt weight:NSFontWeightBold];
    title_attrs = @{
      NSFontAttributeName : title_font,
      NSForegroundColorAttributeName : MakeHexColor(0x0F172A, 1.0),
    };
    NSAttributedString* attr_title = [[NSAttributedString alloc] initWithString:ns_title attributes:title_attrs];
    raw_title_line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attr_title);
    raw_title_w = CTLineGetTypographicBounds(raw_title_line, nullptr, nullptr, nullptr);
    if (raw_title_w <= max_title_w || title_pt <= 15.0) {
      break;
    }
    title_pt -= 1.5;
  }

  CTLineRef title_line = raw_title_line;
  if (raw_title_w > max_title_w) {
    NSAttributedString* ellipsis_attr = [[NSAttributedString alloc] initWithString:@"…" attributes:title_attrs];
    CTLineRef ellipsis_line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)ellipsis_attr);
    CTLineRef truncated =
        CTLineCreateTruncatedLine(raw_title_line, max_title_w, kCTLineTruncationEnd, ellipsis_line);
    CFRelease(ellipsis_line);
    if (truncated != nullptr) {
      CFRelease(raw_title_line);
      title_line = truncated;
    }
  }
  const CGFloat title_w = static_cast<CGFloat>(CTLineGetTypographicBounds(title_line, nullptr, nullptr, nullptr));

  const CGFloat total_header_w = title_w + pill_gap + pill_w;
  const CGFloat title_x = (dmg_canvas_width - total_header_w) * 0.5;
  const CGFloat pill_x = title_x + title_w + pill_gap;

  // Align the pill box and its inner version label to the title's `capHeight` midpoint rather than full line-box
  // bounds, which include ascender headroom and descender depth that visually offset the badge.
  constexpr CGFloat title_baseline_top = 51.0;
  const CGFloat optical_center_top = title_baseline_top - title_font.capHeight * 0.5;
  const CGFloat pill_top = optical_center_top - pill_h * 0.5;

  if (badge_line != nullptr) {
    NSBezierPath* pill_path = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(pill_x, pill_top, pill_w, pill_h)
                                                              xRadius:pill_h * 0.5
                                                              yRadius:pill_h * 0.5];
    [MakeSrgbColor(accent.r, accent.g, accent.b, 0.11) setFill];
    [pill_path fill];
    [MakeSrgbColor(accent.r, accent.g, accent.b, 0.34) setStroke];
    pill_path.lineWidth = 1.0;
    [pill_path stroke];
  }

  const NSRect left_card = NSMakeRect(97.0, 122.0, 176.0, 204.0);
  [NSGraphicsContext saveGraphicsState];
  NSShadow* card_shadow = [[NSShadow alloc] init];
  card_shadow.shadowOffset = NSMakeSize(0.0, -6.0);
  card_shadow.shadowBlurRadius = 18.0;
  card_shadow.shadowColor = MakeHexColor(0x0F172A, 0.07);
  [card_shadow set];
  NSBezierPath* left_path = [NSBezierPath bezierPathWithRoundedRect:left_card xRadius:24.0 yRadius:24.0];
  [MakeHexColor(0xFFFFFF, 0.88) setFill];
  [left_path fill];
  [NSGraphicsContext restoreGraphicsState];
  [MakeHexColor(0xCBD5E1, 0.90) setStroke];
  left_path.lineWidth = 1.0;
  [left_path stroke];

  const NSRect right_card = NSMakeRect(387.0, 122.0, 176.0, 204.0);
  NSBezierPath* right_path = [NSBezierPath bezierPathWithRoundedRect:right_card xRadius:24.0 yRadius:24.0];
  [MakeSrgbColor(accent.r, accent.g, accent.b, 0.075) setFill];
  [right_path fill];
  const CGFloat dash_pattern[2] = {6.0, 5.0};
  [right_path setLineDash:dash_pattern count:2 phase:0.0];
  right_path.lineWidth = 1.5;
  [MakeSrgbColor(accent.r, accent.g, accent.b, 0.50) setStroke];
  [right_path stroke];

  constexpr std::array<CGFloat, 3> chevron_xs{306.0, 326.0, 346.0};
  constexpr std::array<CGFloat, 3> chevron_alphas{0.35, 0.65, 0.96};
  for (std::size_t i = 0; i < chevron_xs.size(); ++i) {
    NSBezierPath* chev = [NSBezierPath bezierPath];
    const CGFloat cx = chevron_xs[i];
    const CGFloat cy = 218.0;
    [chev moveToPoint:NSMakePoint(cx - 5.5, cy - 10.5)];
    [chev lineToPoint:NSMakePoint(cx + 5.5, cy)];
    [chev lineToPoint:NSMakePoint(cx - 5.5, cy + 10.5)];
    chev.lineWidth = 2.8;
    chev.lineCapStyle = NSLineCapStyleRound;
    chev.lineJoinStyle = NSLineJoinStyleRound;
    [MakeSrgbColor(accent.r, accent.g, accent.b, chevron_alphas[i]) setStroke];
    [chev stroke];
  }

  CGContextScaleCTM(ctx, 1.0, -1.0);
  CGContextTranslateCTM(ctx, 0.0, -dmg_canvas_height);
  CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);

  CGContextSetTextPosition(ctx, title_x, dmg_canvas_height - title_baseline_top);
  CTLineDraw(title_line, ctx);
  CFRelease(title_line);

  if (badge_line != nullptr) {
    const CGFloat badge_x = pill_x + (pill_w - static_cast<CGFloat>(badge_w)) * 0.5;
    const CGFloat badge_baseline_top = optical_center_top + badge_font.capHeight * 0.5;
    CGContextSetTextPosition(ctx, badge_x, dmg_canvas_height - badge_baseline_top);
    CTLineDraw(badge_line, ctx);
    CFRelease(badge_line);
  }

  NSMutableParagraphStyle* center_style = [[NSMutableParagraphStyle alloc] init];
  center_style.alignment = NSTextAlignmentCenter;
  NSDictionary* sub_attrs = @{
    NSFontAttributeName : [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium],
    NSForegroundColorAttributeName : MakeHexColor(0x475569, 1.0),
    NSParagraphStyleAttributeName : center_style,
  };
  [@"Drag to Applications to install" drawInRect:NSMakeRect(0.0, dmg_canvas_height - 88.0, dmg_canvas_width, 20.0)
                                  withAttributes:sub_attrs];

  [NSGraphicsContext restoreGraphicsState];
  return CGImageRetain(rep.CGImage);
}

// Finder treats a multi-page TIFF carrying 72 DPI (@1x) and 144 DPI (@2x) representations as a single point-sized
// HiDPI background asset, avoiding 2x oversized rendering on Retina and non-Retina displays alike.
bool WriteMultiDpiTiff(const std::filesystem::path& destination, CGImageRef image_1x, CGImageRef image_2x) {
  NSURL* url = [NSURL fileURLWithPath:PathToNSString(destination)];
  CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("public.tiff"), 2, nullptr);
  if (dst == nullptr) {
    return false;
  }
  NSDictionary* props_1x = @{
    (__bridge NSString*)kCGImagePropertyDPIWidth : @72.0,
    (__bridge NSString*)kCGImagePropertyDPIHeight : @72.0,
  };
  NSDictionary* props_2x = @{
    (__bridge NSString*)kCGImagePropertyDPIWidth : @144.0,
    (__bridge NSString*)kCGImagePropertyDPIHeight : @144.0,
  };
  CGImageDestinationAddImage(dst, image_1x, (__bridge CFDictionaryRef)props_1x);
  CGImageDestinationAddImage(dst, image_2x, (__bridge CFDictionaryRef)props_2x);
  const bool ok = CGImageDestinationFinalize(dst);
  CFRelease(dst);
  return ok;
}

std::pair<std::filesystem::path, NSSize> PrepareBackgroundArtwork(const MacOSDiskImageOptions& options,
                                                                  const std::filesystem::path& mount_root,
                                                                  const AccentColor& accent) {
  const std::filesystem::path background_dir = mount_root / ".background";
  std::filesystem::create_directories(background_dir);

  const std::filesystem::path shell_dir = options.project_root / "platform/macos";
  const std::filesystem::path custom_tiff = shell_dir / "dmg-background.tiff";
  const std::filesystem::path custom_png = shell_dir / "dmg-background.png";
  const std::filesystem::path custom_png_2x = shell_dir / "dmg-background@2x.png";

  if (std::filesystem::is_regular_file(custom_tiff)) {
    const std::filesystem::path target = background_dir / "background.tiff";
    std::filesystem::copy_file(custom_tiff, target, std::filesystem::copy_options::overwrite_existing);
    NSImage* loaded = [[NSImage alloc] initWithContentsOfFile:PathToNSString(target)];
    const NSSize size = (loaded != nil && loaded.size.width >= 320.0 && loaded.size.height >= 240.0)
                            ? loaded.size
                            : NSMakeSize(dmg_canvas_width, dmg_canvas_height);
    return {target, size};
  }

  if (std::filesystem::is_regular_file(custom_png)) {
    NSImage* img_1x = [[NSImage alloc] initWithContentsOfFile:PathToNSString(custom_png)];
    NSImage* img_2x = std::filesystem::is_regular_file(custom_png_2x)
                          ? [[NSImage alloc] initWithContentsOfFile:PathToNSString(custom_png_2x)]
                          : nil;
    if (img_1x != nil && img_2x != nil) {
      CGImageRef cg_1x = [img_1x CGImageForProposedRect:nullptr context:nil hints:nil];
      CGImageRef cg_2x = [img_2x CGImageForProposedRect:nullptr context:nil hints:nil];
      const std::filesystem::path target = background_dir / "background.tiff";
      if (cg_1x != nullptr && cg_2x != nullptr && WriteMultiDpiTiff(target, cg_1x, cg_2x)) {
        const NSSize size = (img_1x.size.width >= 320.0 && img_1x.size.height >= 240.0)
                                ? img_1x.size
                                : NSMakeSize(dmg_canvas_width, dmg_canvas_height);
        return {target, size};
      }
    }
    const std::filesystem::path target = background_dir / "background.png";
    std::filesystem::copy_file(custom_png, target, std::filesystem::copy_options::overwrite_existing);
    const NSSize size = (img_1x != nil && img_1x.size.width >= 320.0 && img_1x.size.height >= 240.0)
                            ? img_1x.size
                            : NSMakeSize(dmg_canvas_width, dmg_canvas_height);
    return {target, size};
  }

  const std::filesystem::path target = background_dir / "background.tiff";
  const std::string title =
      options.volume_name.empty() ? options.bundle_path.stem().string() : options.volume_name;
  CGImageRef cg_1x = RenderBackgroundCgImage(1, title, options.version, accent);
  CGImageRef cg_2x = RenderBackgroundCgImage(2, title, options.version, accent);
  const bool ok = WriteMultiDpiTiff(target, cg_1x, cg_2x);
  CGImageRelease(cg_1x);
  CGImageRelease(cg_2x);
  if (!ok) {
    throw std::runtime_error("HuxerUI cannot write macOS DMG Retina background image");
  }
  return {target, NSMakeSize(dmg_canvas_width, dmg_canvas_height)};
}

CGImageRef RenderVolumeIconCgImage(int px, NSImage* app_icon, const AccentColor& accent) {
  NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                  pixelsWide:px
                                                                  pixelsHigh:px
                                                               bitsPerSample:8
                                                             samplesPerPixel:4
                                                                    hasAlpha:YES
                                                                    isPlanar:NO
                                                              colorSpaceName:NSCalibratedRGBColorSpace
                                                                 bytesPerRow:0
                                                                bitsPerPixel:0];
  const CGFloat s = static_cast<CGFloat>(px);
  rep.size = NSMakeSize(s, s);

  [NSGraphicsContext saveGraphicsState];
  [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];

  const NSRect body_rect = NSMakeRect(s * 0.12, s * 0.14, s * 0.76, s * 0.72);
  NSBezierPath* body = [NSBezierPath bezierPathWithRoundedRect:body_rect xRadius:s * 0.17 yRadius:s * 0.17];
  NSGradient* metal = [[NSGradient alloc] initWithStartingColor:MakeHexColor(0xE2E8F0, 1.0)
                                                    endingColor:MakeHexColor(0xCBD5E1, 1.0)];
  [metal drawInBezierPath:body angle:270.0];

  const NSRect top_face = NSMakeRect(s * 0.12, s * 0.20, s * 0.76, s * 0.66);
  NSBezierPath* face = [NSBezierPath bezierPathWithRoundedRect:top_face xRadius:s * 0.17 yRadius:s * 0.17];
  NSGradient* surface = [[NSGradient alloc] initWithStartingColor:MakeHexColor(0xFFFFFF, 1.0)
                                                      endingColor:MakeHexColor(0xEEF4FB, 1.0)];
  [surface drawInBezierPath:face angle:270.0];
  [MakeHexColor(0x94A3B8, 0.55) setStroke];
  face.lineWidth = std::max<CGFloat>(1.0, s * 0.012);
  [face stroke];

  NSBezierPath* led = [NSBezierPath bezierPathWithRoundedRect:NSMakeRect(s * 0.44, s * 0.16, s * 0.12, s * 0.022)
                                                      xRadius:s * 0.011
                                                      yRadius:s * 0.011];
  [MakeSrgbColor(accent.r, accent.g, accent.b, 0.92) setFill];
  [led fill];

  if (app_icon != nil) {
    const NSRect badge_rect = NSMakeRect(s * 0.27, s * 0.30, s * 0.46, s * 0.46);
    [app_icon drawInRect:badge_rect fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1.0];
  }

  [NSGraphicsContext restoreGraphicsState];
  return CGImageRetain(rep.CGImage);
}

void PrepareVolumeIcon(const MacOSDiskImageOptions& options, const std::filesystem::path& mount_root, NSImage* app_icon,
                       const AccentColor& accent) {
  const std::filesystem::path destination = mount_root / ".VolumeIcon.icns";
  const std::filesystem::path custom_icon = options.project_root / "platform/macos/VolumeIcon.icns";
  if (std::filesystem::is_regular_file(custom_icon)) {
    std::filesystem::copy_file(custom_icon, destination, std::filesystem::copy_options::overwrite_existing);
  } else {
    NSURL* url = [NSURL fileURLWithPath:PathToNSString(destination)];
    constexpr std::array<int, 6> icon_sizes{16, 32, 128, 256, 512, 1024};
    CGImageDestinationRef dst = CGImageDestinationCreateWithURL((__bridge CFURLRef)url, CFSTR("com.apple.icns"),
                                                                icon_sizes.size(), nullptr);
    if (dst == nullptr) {
      return;
    }
    for (const int px : icon_sizes) {
      CGImageRef cg = RenderVolumeIconCgImage(px, app_icon, accent);
      CGImageDestinationAddImage(dst, cg, nullptr);
      CGImageRelease(cg);
    }
    const bool ok = CGImageDestinationFinalize(dst);
    CFRelease(dst);
    if (!ok) {
      return;
    }
  }

  ::chflags(destination.c_str(), UF_HIDDEN);
  // Set big-endian `kHasCustomIcon` (0x0400) in `FolderInfo.finderFlags` (bytes 8..9 of the 32-byte FinderInfo xattr)
  // on the volume root so Finder renders `.VolumeIcon.icns` instead of the generic removable-disk icon.
  std::array<std::uint8_t, 32> finder_info{};
  finder_info[8] = 0x04;
  finder_info[9] = 0x00;
  ::setxattr(mount_root.c_str(), "com.apple.FinderInfo", finder_info.data(), finder_info.size(), 0, XATTR_NOFOLLOW);
}

void AppendBigEndian16(std::vector<std::uint8_t>& buffer, std::uint16_t value) {
  buffer.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
  buffer.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

void AppendBigEndian32(std::vector<std::uint8_t>& buffer, std::uint32_t value) {
  buffer.push_back(static_cast<std::uint8_t>((value >> 24) & 0xFF));
  buffer.push_back(static_cast<std::uint8_t>((value >> 16) & 0xFF));
  buffer.push_back(static_cast<std::uint8_t>((value >> 8) & 0xFF));
  buffer.push_back(static_cast<std::uint8_t>(value & 0xFF));
}

std::u16string ToUtf16(std::string_view utf8) {
  NSString* str = ToNSString(utf8);
  const NSUInteger len = str.length;
  std::u16string out(len, u'\0');
  if (len > 0) {
    [str getCharacters:reinterpret_cast<unichar*>(out.data()) range:NSMakeRange(0, len)];
  }
  return out;
}

std::u16string ToLowerUtf16(std::string_view utf8) {
  NSString* lower = [ToNSString(utf8) lowercaseString];
  const NSUInteger len = lower.length;
  std::u16string out(len, u'\0');
  if (len > 0) {
    [lower getCharacters:reinterpret_cast<unichar*>(out.data()) range:NSMakeRange(0, len)];
  }
  return out;
}

// Serializes a classic Carbon `AliasRecord` v2 pointing at `.background/<file>` on the mounted HFS+ volume for
// `icvp["backgroundImageAlias"]` compatibility with older Finder releases.
std::vector<std::uint8_t> BuildClassicAliasRecord(const std::filesystem::path& mount_root,
                                                  const std::filesystem::path& background_file,
                                                  std::string_view volume_name) {
  struct stat vol_st{};
  struct stat dir_st{};
  struct stat file_st{};
  if (::stat(mount_root.c_str(), &vol_st) != 0 ||
      ::stat(background_file.parent_path().c_str(), &dir_st) != 0 ||
      ::stat(background_file.c_str(), &file_st) != 0) {
    return {};
  }

  const auto vol_ctime = static_cast<std::uint32_t>(vol_st.st_birthtimespec.tv_sec) + hfs_epoch_offset;
  const auto file_ctime = static_cast<std::uint32_t>(file_st.st_birthtimespec.tv_sec) + hfs_epoch_offset;
  const auto parent_cnid = static_cast<std::uint32_t>(dir_st.st_ino);
  const auto file_cnid = static_cast<std::uint32_t>(file_st.st_ino);
  const std::string fname = background_file.filename().string();

  std::vector<std::uint8_t> record(150, 0);
  record[6] = 0;
  record[7] = 2; // AliasRecord v2
  const std::size_t vol_len = std::min<std::size_t>(volume_name.size(), 27);
  record[10] = static_cast<std::uint8_t>(vol_len);
  std::memcpy(record.data() + 11, volume_name.data(), vol_len);

  const auto write_u32 = [&](std::size_t offset, std::uint32_t val) {
    record[offset + 0] = static_cast<std::uint8_t>((val >> 24) & 0xFF);
    record[offset + 1] = static_cast<std::uint8_t>((val >> 16) & 0xFF);
    record[offset + 2] = static_cast<std::uint8_t>((val >> 8) & 0xFF);
    record[offset + 3] = static_cast<std::uint8_t>(val & 0xFF);
  };
  write_u32(38, vol_ctime);
  record[42] = 'H';
  record[43] = '+';
  record[44] = 0;
  record[45] = 5;
  write_u32(46, parent_cnid);
  const std::size_t fn_len = std::min<std::size_t>(fname.size(), 63);
  record[50] = static_cast<std::uint8_t>(fn_len);
  std::memcpy(record.data() + 51, fname.data(), fn_len);
  write_u32(114, file_cnid);
  write_u32(118, file_ctime);
  record[130] = 0xFF;
  record[131] = 0xFF;
  record[132] = 0xFF;
  record[133] = 0xFF;
  write_u32(134, 0x00000D02U);

  const auto append_tag = [&](std::int16_t tag, const void* bytes, std::size_t len) {
    AppendBigEndian16(record, static_cast<std::uint16_t>(tag));
    AppendBigEndian16(record, static_cast<std::uint16_t>(len));
    const auto* ptr = static_cast<const std::uint8_t*>(bytes);
    record.insert(record.end(), ptr, ptr + len);
    if ((len & 1U) != 0U) {
      record.push_back(0);
    }
  };
  const auto append_utf16_tag = [&](std::int16_t tag, std::string_view text) {
    const std::u16string u16 = ToUtf16(text);
    std::vector<std::uint8_t> payload;
    AppendBigEndian16(payload, static_cast<std::uint16_t>(u16.size()));
    for (const char16_t ch : u16) {
      AppendBigEndian16(payload, static_cast<std::uint16_t>(ch));
    }
    append_tag(tag, payload.data(), payload.size());
  };

  constexpr std::string_view parent_name = ".background";
  append_tag(0, parent_name.data(), parent_name.size());
  std::vector<std::uint8_t> cnid_bytes;
  AppendBigEndian32(cnid_bytes, parent_cnid);
  append_tag(1, cnid_bytes.data(), cnid_bytes.size());

  // Carbon path tag 2 embeds a NUL byte before the leaf filename when the parent directory starts with '.'.
  std::string carbon_path = std::string(volume_name) + ":.background:";
  carbon_path.push_back('\0');
  carbon_path += fname;
  append_tag(2, carbon_path.data(), carbon_path.size());
  append_utf16_tag(14, fname);
  append_utf16_tag(15, volume_name);

  const std::string posix_rel = "/.background/" + fname;
  append_tag(18, posix_rel.data(), posix_rel.size());
  // Tag 19 records the canonical end-user mount root rather than the build host's temporary staging path.
  const std::string canonical_mount = "/Volumes/" + std::string(volume_name);
  append_tag(19, canonical_mount.data(), canonical_mount.size());
  AppendBigEndian16(record, 0xFFFFU);
  AppendBigEndian16(record, 0);

  const auto total_size = static_cast<std::uint16_t>(record.size());
  record[4] = static_cast<std::uint8_t>((total_size >> 8) & 0xFF);
  record[5] = static_cast<std::uint8_t>(total_size & 0xFF);
  return record;
}

DsStoreRecord MakeBlobRecord(std::string_view filename, std::array<char, 4> code,
                             const std::uint8_t* bytes, std::size_t size) {
  std::vector<std::uint8_t> payload;
  payload.reserve(8 + size);
  payload.insert(payload.end(), {'b', 'l', 'o', 'b'});
  AppendBigEndian32(payload, static_cast<std::uint32_t>(size));
  payload.insert(payload.end(), bytes, bytes + size);
  return {ToLowerUtf16(filename), ToUtf16(filename), code, std::move(payload)};
}

DsStoreRecord MakeLongRecord(std::string_view filename, std::array<char, 4> code, std::uint32_t value) {
  std::vector<std::uint8_t> payload{'l', 'o', 'n', 'g'};
  AppendBigEndian32(payload, value);
  return {ToLowerUtf16(filename), ToUtf16(filename), code, std::move(payload)};
}

DsStoreRecord MakeBoolRecord(std::string_view filename, std::array<char, 4> code, bool value) {
  std::vector<std::uint8_t> payload{'b', 'o', 'o', 'l', static_cast<std::uint8_t>(value ? 1 : 0)};
  return {ToLowerUtf16(filename), ToUtf16(filename), code, std::move(payload)};
}

DsStoreRecord MakeIlocRecord(std::string_view filename, std::uint32_t x, std::uint32_t y) {
  // Finder's 16-byte `Iloc` payload stores the icon center `(x, y)` followed by 8 reserved sentinel bytes.
  std::vector<std::uint8_t> coords;
  coords.reserve(16);
  AppendBigEndian32(coords, x);
  AppendBigEndian32(coords, y);
  AppendBigEndian32(coords, 0xFFFFFFFFU);
  AppendBigEndian32(coords, 0xFFFF0000U);
  return MakeBlobRecord(filename, {'I', 'l', 'o', 'c'}, coords.data(), coords.size());
}

NSData* SerializeBinaryPlist(NSDictionary* dict) {
  NSError* error = nil;
  NSData* data = [NSPropertyListSerialization dataWithPropertyList:dict
                                                            format:NSPropertyListBinaryFormat_v1_0
                                                           options:0
                                                             error:&error];
  if (data == nil) {
    throw std::runtime_error("HuxerUI cannot serialize macOS DMG Finder property list");
  }
  return data;
}

void WriteDsStore(const std::filesystem::path& mount_root, const std::filesystem::path& background_file,
                  std::string_view volume_name, std::string_view bundle_name, NSSize canvas_size) {
  const int win_w = static_cast<int>(std::lround(canvas_size.width));
  const int win_h = (std::abs(canvas_size.height - dmg_canvas_height) < 1.0)
                        ? dmg_window_height
                        : static_cast<int>(std::lround(canvas_size.height));
  NSString* bounds_string =
      [NSString stringWithFormat:@"{{%d, %d}, {%d, %d}}", dmg_window_left, dmg_window_top, win_w, win_h];

  NSData* bwsp_plist = SerializeBinaryPlist(@{
    @"ContainerShowSidebar" : @NO,
    @"ShowPathbar" : @NO,
    @"ShowSidebar" : @NO,
    @"ShowStatusBar" : @NO,
    @"ShowTabView" : @NO,
    @"ShowToolbar" : @NO,
    @"SidebarWidth" : @0,
    @"WindowBounds" : bounds_string,
  });

  const std::vector<std::uint8_t> alias_bytes = BuildClassicAliasRecord(mount_root, background_file, volume_name);
  NSMutableDictionary* icvp_dict = [@{
    @"arrangeBy" : @"none",
    @"backgroundColorRed" : @0.918,
    @"backgroundColorGreen" : @0.945,
    @"backgroundColorBlue" : @0.980,
    @"backgroundType" : @2,
    @"gridOffsetX" : @0.0,
    @"gridOffsetY" : @0.0,
    @"gridSpacing" : @100.0,
    @"iconSize" : @108.0,
    @"labelOnBottom" : @YES,
    @"scrollPositionX" : @0.0,
    @"scrollPositionY" : @0.0,
    @"showIconPreview" : @YES,
    @"showItemInfo" : @NO,
    @"textSize" : @13.0,
    @"viewOptionsVersion" : @1,
  } mutableCopy];
  if (!alias_bytes.empty()) {
    icvp_dict[@"backgroundImageAlias"] = [NSData dataWithBytes:alias_bytes.data() length:alias_bytes.size()];
  }
  NSData* icvp_plist = SerializeBinaryPlist(icvp_dict);

  NSURL* bg_url = [NSURL fileURLWithPath:PathToNSString(background_file)];
  NSData* bookmark = [bg_url bookmarkDataWithOptions:NSURLBookmarkCreationSuitableForBookmarkFile
                      includingResourceValuesForKeys:nil
                                       relativeToURL:nil
                                               error:nil];

  std::vector<DsStoreRecord> records;
  records.push_back(MakeBoolRecord(".", {'I', 'C', 'V', 'O'}, true));
  records.push_back(MakeBlobRecord(".", {'b', 'w', 's', 'p'}, static_cast<const std::uint8_t*>(bwsp_plist.bytes),
                                   bwsp_plist.length));

  std::vector<std::uint8_t> fwi0;
  AppendBigEndian16(fwi0, static_cast<std::uint16_t>(dmg_window_top));
  AppendBigEndian16(fwi0, static_cast<std::uint16_t>(dmg_window_left));
  AppendBigEndian16(fwi0, static_cast<std::uint16_t>(dmg_window_top + win_h));
  AppendBigEndian16(fwi0, static_cast<std::uint16_t>(dmg_window_left + win_w));
  fwi0.insert(fwi0.end(), {'i', 'c', 'n', 'v', 0, 0, 0, 0});
  records.push_back(MakeBlobRecord(".", {'f', 'w', 'i', '0'}, fwi0.data(), fwi0.size()));
  records.push_back(MakeLongRecord(".", {'f', 'w', 's', 'w'}, 0));
  records.push_back(MakeBlobRecord(".", {'i', 'c', 'v', 'p'}, static_cast<const std::uint8_t*>(icvp_plist.bytes),
                                   icvp_plist.length));

  // Modern Finder resolves Icon View background images from a bookmark blob split across 1,500-byte `.DS_Store`
  // records (`pBBk` followed by `pBB0`..`pBB9`), falling back to `icvp["backgroundImageAlias"]` on older releases.
  if (bookmark != nil && bookmark.length > 0) {
    constexpr std::size_t chunk_limit = 1500;
    const auto* bm_bytes = static_cast<const std::uint8_t*>(bookmark.bytes);
    const std::size_t bm_len = bookmark.length;
    records.push_back(
        MakeBlobRecord(".", {'p', 'B', 'B', 'k'}, bm_bytes, std::min<std::size_t>(chunk_limit, bm_len)));
    for (std::size_t offset = chunk_limit, index = 0; offset < bm_len && index < 10;
         offset += chunk_limit, ++index) {
      const char suffix = static_cast<char>('0' + index);
      records.push_back(MakeBlobRecord(".", {'p', 'B', 'B', suffix}, bm_bytes + offset,
                                       std::min<std::size_t>(chunk_limit, bm_len - offset)));
    }
  }
  records.push_back(MakeLongRecord(".", {'v', 'S', 'r', 'n'}, 1));

  const bool custom_size = std::abs(canvas_size.width - dmg_canvas_width) >= 1.0 ||
                           std::abs(canvas_size.height - dmg_canvas_height) >= 1.0;
  const std::uint32_t app_x =
      custom_size ? static_cast<std::uint32_t>(std::lround(canvas_size.width * 0.28)) : dmg_app_icon_x;
  const std::uint32_t apps_x =
      custom_size ? static_cast<std::uint32_t>(std::lround(canvas_size.width * 0.72)) : dmg_apps_icon_x;
  const std::uint32_t icon_y =
      custom_size ? static_cast<std::uint32_t>(std::lround(canvas_size.height * 0.48)) : dmg_visible_icon_y;
  const std::uint32_t hidden_x =
      std::max<std::uint32_t>(dmg_hidden_icon_x, static_cast<std::uint32_t>(win_w) + 260U);

  records.push_back(MakeIlocRecord(bundle_name, app_x, icon_y));
  records.push_back(MakeIlocRecord("Applications", apps_x, icon_y));
  static constexpr std::array<std::string_view, 5> hidden_names{
      ".background", ".fseventsd", ".VolumeIcon.icns", ".DS_Store", ".Trashes"};
  for (const std::string_view hidden_name : hidden_names) {
    records.push_back(MakeIlocRecord(hidden_name, hidden_x, dmg_hidden_icon_y));
  }

  // `.DS_Store` B-tree keys order filenames case-insensitively in UTF-16 code-unit order, then by 4-char record code.
  std::sort(records.begin(), records.end(), [](const DsStoreRecord& lhs, const DsStoreRecord& rhs) {
    if (lhs.sort_key != rhs.sort_key) {
      return lhs.sort_key < rhs.sort_key;
    }
    return lhs.code < rhs.code;
  });

  std::vector<std::uint8_t> leaf;
  AppendBigEndian32(leaf, 0);
  AppendBigEndian32(leaf, static_cast<std::uint32_t>(records.size()));
  for (const DsStoreRecord& rec : records) {
    AppendBigEndian32(leaf, static_cast<std::uint32_t>(rec.filename.size()));
    for (const char16_t ch : rec.filename) {
      AppendBigEndian16(leaf, static_cast<std::uint16_t>(ch));
    }
    leaf.insert(leaf.end(), rec.code.begin(), rec.code.end());
    leaf.insert(leaf.end(), rec.payload.begin(), rec.payload.end());
  }

  // Pack a single-leaf `Bud1` buddy-allocator arena (after the 4-byte file header):
  //   0x0000..0x001F: Bud1 allocator header (points to directory block at 0x0800, size 2048)
  //   0x0040..0x005F: block 1 (`DSDB` B-tree superblock, 32 bytes, root = block 2)
  //   0x0800..0x0FFF: block 0 (allocator directory + 32 power-of-two buddy free lists, 2048 bytes)
  //   0x1000..0x1FFF (or 0x2000..0x3FFF when > 4 KB): block 2 (B-tree leaf node)
  // Block descriptors encode `(arena_offset | log2(block_size))`; unused buddy slices below `leaf_offset` are listed
  // in their matching width buckets so Finder's allocator check accepts the file.
  const bool large_leaf = leaf.size() > 4096;
  const std::uint32_t leaf_log2 = large_leaf ? 13U : 12U;
  const std::uint32_t leaf_size = 1U << leaf_log2;
  const std::uint32_t leaf_offset = large_leaf ? 0x2000U : 0x1000U;
  const std::uint32_t arena_size = leaf_offset + leaf_size;
  if (leaf.size() > leaf_size) {
    throw std::runtime_error("HuxerUI macOS DMG Finder metadata exceeded single-page B-tree limit");
  }
  leaf.resize(leaf_size, 0);

  std::vector<std::uint8_t> super_block;
  AppendBigEndian32(super_block, 2);
  AppendBigEndian32(super_block, 0);
  AppendBigEndian32(super_block, static_cast<std::uint32_t>(records.size()));
  AppendBigEndian32(super_block, 1);
  AppendBigEndian32(super_block, leaf_size);
  super_block.resize(32, 0);

  std::array<std::uint32_t, 256> addresses{};
  addresses[0] = 0x0800U | 11U;
  addresses[1] = 0x0040U | 5U;
  addresses[2] = leaf_offset | leaf_log2;

  std::vector<std::uint8_t> directory;
  AppendBigEndian32(directory, 3);
  AppendBigEndian32(directory, 0);
  for (const std::uint32_t addr : addresses) {
    AppendBigEndian32(directory, addr);
  }
  AppendBigEndian32(directory, 1);
  directory.push_back(4);
  directory.insert(directory.end(), {'D', 'S', 'D', 'B'});
  AppendBigEndian32(directory, 1);

  for (std::uint32_t width = 0; width < 32; ++width) {
    if (width == 5) {
      AppendBigEndian32(directory, 2);
      AppendBigEndian32(directory, 0x0020U);
      AppendBigEndian32(directory, 0x0060U);
    } else if (width == 7) {
      AppendBigEndian32(directory, 1);
      AppendBigEndian32(directory, 0x0080U);
    } else if (width == 8) {
      AppendBigEndian32(directory, 1);
      AppendBigEndian32(directory, 0x0100U);
    } else if (width == 9) {
      AppendBigEndian32(directory, 1);
      AppendBigEndian32(directory, 0x0200U);
    } else if (width == 10) {
      AppendBigEndian32(directory, 1);
      AppendBigEndian32(directory, 0x0400U);
    } else if (width == 12 && large_leaf) {
      AppendBigEndian32(directory, 1);
      AppendBigEndian32(directory, 0x1000U);
    } else {
      AppendBigEndian32(directory, 0);
    }
  }
  directory.resize(2048, 0);

  std::vector<std::uint8_t> file_bytes(4 + arena_size, 0);
  file_bytes[3] = 1;
  std::memcpy(file_bytes.data() + 4, "Bud1", 4);
  const auto write_arena_u32 = [&](std::size_t offset, std::uint32_t val) {
    file_bytes[4 + offset + 0] = static_cast<std::uint8_t>((val >> 24) & 0xFF);
    file_bytes[4 + offset + 1] = static_cast<std::uint8_t>((val >> 16) & 0xFF);
    file_bytes[4 + offset + 2] = static_cast<std::uint8_t>((val >> 8) & 0xFF);
    file_bytes[4 + offset + 3] = static_cast<std::uint8_t>(val & 0xFF);
  };
  write_arena_u32(4, 0x0800U);
  write_arena_u32(8, 2048U);
  write_arena_u32(12, 0x0800U);

  std::memcpy(file_bytes.data() + 4 + 0x0040U, super_block.data(), super_block.size());
  std::memcpy(file_bytes.data() + 4 + 0x0800U, directory.data(), directory.size());
  std::memcpy(file_bytes.data() + 4 + leaf_offset, leaf.data(), leaf.size());

  const std::filesystem::path ds_path = mount_root / ".DS_Store";
  std::ofstream out(ds_path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(file_bytes.data()), static_cast<std::streamsize>(file_bytes.size()));
  if (!out) {
    throw std::runtime_error("HuxerUI cannot write macOS DMG .DS_Store metadata");
  }
}

} // namespace

PackageArtifact PackageMacOSDiskImage(const MacOSDiskImageOptions& options) {
  if (!std::filesystem::is_directory(options.bundle_path)) {
    throw std::runtime_error("macOS application bundle is missing: " + options.bundle_path.string());
  }

  @autoreleasepool {
    const std::filesystem::path output_parent = options.output_path.parent_path();
    std::filesystem::create_directories(output_parent);
    const std::filesystem::path work_dir = output_parent / (options.output_path.stem().string() + ".dmg-staging");
    std::error_code cleanup_error;
    std::filesystem::remove_all(work_dir, cleanup_error);
    ScopedDirectoryCleanup cleanup(work_dir);
    std::filesystem::create_directories(work_dir);

    // Mount under `/private/tmp` rather than the project directory so `NSURL` bookmark records in `.DS_Store` never
    // embed the developer's local macOS username or workspace path.
    std::string mount_template = "/private/tmp/huxerui-dmg-XXXXXX";
    if (::mkdtemp(mount_template.data()) == nullptr) {
      throw std::system_error(errno, std::generic_category(),
                              "HuxerUI cannot create temporary macOS DMG mount directory");
    }
    const std::filesystem::path mount_dir(mount_template);
    ScopedDirectoryCleanup mount_cleanup(mount_dir);

    const std::string bundle_filename = options.bundle_path.filename().string();
    const std::string volume_name = SanitizeVolumeName(options.volume_name, options.bundle_path.stem().string());
    const std::uintmax_t bundle_bytes = EstimateDirectoryBytes(options.bundle_path);
    const std::uintmax_t image_mb = std::max<std::uintmax_t>(32, (bundle_bytes * 13 / 10) / (1024 * 1024) + 24);
    const std::filesystem::path rw_dmg = work_dir / "stage.dmg";

    // Stage on HFS+ so `.background/<file>` gets stable 32-bit CNIDs for `AliasRecord` and converts cleanly to `UDZO`.
    const ProcessResult create_result = RunProcessCapture(
        {"/usr/bin/hdiutil",
         {"create", "-size", std::to_string(image_mb) + "m", "-fs", "HFS+", "-volname", volume_name, "-ov",
          rw_dmg.string()},
         work_dir});
    if (create_result.exit_code != 0) {
      throw std::runtime_error("HuxerUI cannot create staging macOS disk image:\n" + create_result.output);
    }

    // Mount privately (`-nobrowse -noautoopen -mountpoint`) so Finder never opens a window during headless/CI builds
    // and never flushes a competing `.DS_Store` when the staging image detaches.
    ScopedMountedImage mounted(mount_dir);
    const ProcessResult attach_result = RunProcessCapture(
        {"/usr/bin/hdiutil",
         {"attach", "-readwrite", "-noverify", "-noautoopen", "-nobrowse", "-mountpoint", mount_dir.string(),
          rw_dmg.string()},
         work_dir});
    if (attach_result.exit_code != 0) {
      throw std::runtime_error("HuxerUI cannot mount staging macOS disk image:\n" + attach_result.output);
    }
    mounted.MarkMounted();

    // Preserve internal `.framework` symlinks and `com.apple.cs.*` code-signing extended attributes.
    const std::filesystem::path mounted_bundle = mount_dir / bundle_filename;
    if (::copyfile(options.bundle_path.c_str(), mounted_bundle.c_str(), nullptr,
                   COPYFILE_ALL | COPYFILE_RECURSIVE | COPYFILE_NOFOLLOW) != 0) {
      throw std::system_error(errno, std::generic_category(),
                              "HuxerUI cannot copy application bundle into macOS disk image");
    }
    std::filesystem::create_directory_symlink("/Applications", mount_dir / "Applications");

    const std::filesystem::path icon_path = FindBundleIconPath(options.bundle_path);
    NSImage* app_icon =
        icon_path.empty() ? nil : [[NSImage alloc] initWithContentsOfFile:PathToNSString(icon_path)];
    const AccentColor accent = ExtractIconAccentColor(app_icon);

    const auto [background_path, canvas_size] = PrepareBackgroundArtwork(options, mount_dir, accent);
    ::chflags(background_path.parent_path().c_str(), UF_HIDDEN);
    PrepareVolumeIcon(options, mount_dir, app_icon, accent);
    WriteDsStore(mount_dir, background_path, volume_name, bundle_filename, canvas_size);

    mounted.Detach();

    const std::filesystem::path converted_dmg = work_dir / "converted.dmg";
    const ProcessResult convert_result = RunProcessCapture(
        {"/usr/bin/hdiutil",
         {"convert", rw_dmg.string(), "-format", "UDZO", "-imagekey", "zlib-level=9", "-ov", "-o",
          converted_dmg.string()},
         work_dir});
    if (convert_result.exit_code != 0) {
      throw std::runtime_error("HuxerUI cannot compress macOS disk image:\n" + convert_result.output);
    }

    std::error_code remove_error;
    std::filesystem::remove(options.output_path, remove_error);
    std::filesystem::rename(converted_dmg, options.output_path);
  }
  return {options.output_path, options.output_path.filename()};
}

} // namespace huxerui::cli::detail
