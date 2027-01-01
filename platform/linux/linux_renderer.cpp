#include "linux_internal.h"
#include "internal_access.h"

#include "linux_renderer.h"

#include <fontconfig/fontconfig.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <epoxy/gl.h>

#include "graphics/bitmap_internal.h"
#include "graphics/external_texture_internal.h"
#include "linux_external_texture_internal.h"
#include "linux_platform_view.h"
#include "graphics/geometry_internal.h"
#include "graphics/path_internal.h"
#include "graphics/paint_internal.h"
#include "runtime/mounted_node_internal.h"
#include "resources/resource_internal.h"
#include "graphics/shadow_internal.h"
#include "text/text_internal.h"
#include "text/font_internal.h"
#include "macros_internal.h"

namespace huxerui::detail {
namespace {

GdkPixbuf* DecodeImage(const ImageAsset& image) {
  GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
  const auto bytes = image.EncodedBytes();
  const bool wrote = gdk_pixbuf_loader_write(
      loader, reinterpret_cast<const guchar*>(bytes.data()), bytes.size(), nullptr);
  const bool closed = gdk_pixbuf_loader_close(loader, nullptr);
  GdkPixbuf* pixbuf = wrote && closed ? gdk_pixbuf_loader_get_pixbuf(loader) : nullptr;
  if (pixbuf) g_object_ref(pixbuf);
  g_object_unref(loader);
  return pixbuf;
}

GdkPixbuf* CreateBitmapPixbuf(const Bitmap& bitmap) {
  if (bitmap.PixelWidth() > static_cast<std::uint32_t>(std::numeric_limits<int>::max() / 4) ||
      bitmap.PixelHeight() > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
    return nullptr;
  }
  auto* owner = new Bitmap(bitmap);
  const auto* pixels = reinterpret_cast<const guchar*>(owner->Pixels().data());
  auto* pixbuf = gdk_pixbuf_new_from_data(
      pixels, GDK_COLORSPACE_RGB, TRUE, 8, static_cast<int>(bitmap.PixelWidth()),
      static_cast<int>(bitmap.PixelHeight()), static_cast<int>(bitmap.PixelWidth() * 4),
      [](guchar*, gpointer data) { delete static_cast<Bitmap*>(data); }, owner);
  if (!pixbuf) delete owner;
  return pixbuf;
}

Bitmap CopyPixbuf(GdkPixbuf* pixbuf, float scale) {
  const auto width = static_cast<std::uint32_t>(gdk_pixbuf_get_width(pixbuf));
  const auto height = static_cast<std::uint32_t>(gdk_pixbuf_get_height(pixbuf));
  const auto stride = static_cast<std::size_t>(gdk_pixbuf_get_rowstride(pixbuf));
  const auto* pixels = reinterpret_cast<const std::byte*>(gdk_pixbuf_read_pixels(pixbuf));
  if (gdk_pixbuf_get_has_alpha(pixbuf)) {
    return CopyBitmapRows(width, height, pixels, stride, Bitmap::PixelFormat::Rgba8888, PixelAlpha::Straight, scale);
  }
  Bytes result(BitmapByteSize(width, height));
  auto* output = result.data();
  for (std::uint32_t y = 0; y < height; ++y) {
    const auto* source = pixels + y * stride;
    for (std::uint32_t x = 0; x < width; ++x, source += 3, output += 4) {
      std::copy_n(source, 3, output);
      output[3] = std::byte{255};
    }
  }
  return Bitmap::FromRgba8(width, height, std::move(result), scale);
}

// The font map retains snapshots until its last paragraph and native font release it.
class LinuxFontStore {
public:
  struct Entry {
    std::weak_ptr<const FontFaceData> face;
    std::string path;
    bool loaded = false;
  };

  LinuxFontStore() : configuration_(FcInitLoadConfigAndFonts()) {
    if (!configuration_)
      throw std::runtime_error("HuxerUI could not create a private font configuration");
  }
  ~LinuxFontStore() {
    FcConfigDestroy(configuration_);
    for (const auto& entry : entries_)
      if (!entry.second.path.empty())
        g_unlink(entry.second.path.c_str());
  }

  FcConfig* Configuration() const noexcept {
    return configuration_;
  }

  std::string Prepare(PangoFontMap* map, const std::shared_ptr<const FontFaceData>& face) {
    if (const auto found = entries_.find(face->identity); found != entries_.end()) {
      return found->second.loaded ? Alias(face->identity) : std::string{};
    }
    bool pruned = false;
    for (auto entry = entries_.begin(); entry != entries_.end();) {
      if (entry->second.face.expired()) {
        if (!entry->second.path.empty())
          g_unlink(entry->second.path.c_str());
        entry = entries_.erase(entry);
        pruned = true;
      } else {
        ++entry;
      }
    }
    if (pruned) {
      FcConfigAppFontClear(configuration_);
      for (const auto& entry : entries_)
        if (entry.second.loaded)
          Add(entry.first, entry.second.path);
    }
    Entry entry{face, {}, false};
    gchar* path = nullptr;
    GError* error = nullptr;
    const int descriptor = g_file_open_tmp("huxerui-font-XXXXXX", &path, &error);
    if (descriptor >= 0) {
      g_close(descriptor, nullptr);
      entry.path = path;
      g_free(path);
      if (face->bytes.size() <= static_cast<std::size_t>(G_MAXSSIZE) &&
          g_file_set_contents(entry.path.c_str(), reinterpret_cast<const char*>(face->bytes.data()),
                              static_cast<gssize>(face->bytes.size()), &error)) {
        entry.loaded = Add(face->identity, entry.path);
      }
    }
    if (!entry.loaded) {
      g_warning("HuxerUI could not decode a custom font; using the system font: %s",
                error ? error->message : "font rejected");
      if (!entry.path.empty())
        g_unlink(entry.path.c_str());
      entry.path.clear();
    }
    if (error)
      g_error_free(error);
    const bool loaded = entry.loaded;
    entries_.emplace(face->identity, std::move(entry));
    pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(map));
    return loaded ? Alias(face->identity) : std::string{};
  }

private:
  static std::string Alias(std::uint64_t identity) {
    return "huxerui_font_" + std::to_string(identity);
  }

  bool Add(std::uint64_t identity, const std::string& path) {
    if (!FcConfigAppFontAddFile(configuration_, reinterpret_cast<const FcChar8*>(path.c_str())))
      return false;
    const auto alias = Alias(identity);
    FcFontSet* fonts = FcConfigGetFonts(configuration_, FcSetApplication);
    bool matched = false;
    for (int index = 0; fonts && index < fonts->nfont; ++index) {
      FcChar8* file = nullptr;
      FcPattern* pattern = fonts->fonts[index];
      if (FcPatternGetString(pattern, FC_FILE, 0, &file) == FcResultMatch &&
          path == reinterpret_cast<const char*>(file)) {
        // A private alias prevents installed fonts with the same family name from replacing this exact face.
        FcPatternDel(pattern, FC_FAMILY);
        FcPatternDel(pattern, FC_FAMILYLANG);
        if (!FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(alias.c_str())))
          return false;
        matched = true;
      }
    }
    return matched;
  }

  FcConfig* configuration_;
  std::unordered_map<std::uint64_t, Entry> entries_;
};

PangoFontMap* CreateLinuxFontMap() {
  auto store = std::make_unique<LinuxFontStore>();
  PangoFontMap* map = pango_cairo_font_map_new();
  pango_fc_font_map_set_config(PANGO_FC_FONT_MAP(map), store->Configuration());
  g_object_set_data_full(G_OBJECT(map), "huxerui-fonts", store.release(),
                         [](gpointer data) { delete static_cast<LinuxFontStore*>(data); });
  return map;
}

constexpr double kPi = 3.14159265358979323846;
constexpr double kTau = 2.0 * kPi;

float PangoUnits(int value) noexcept {
  return static_cast<float>(value) / static_cast<float>(PANGO_SCALE);
}

PangoDirection PangoTextDirection(TextDirection direction) noexcept {
  switch (direction) {
  case TextDirection::LeftToRight:
    return PANGO_DIRECTION_LTR;
  case TextDirection::RightToLeft:
    return PANGO_DIRECTION_RTL;
  case TextDirection::Auto:
    return PANGO_DIRECTION_NEUTRAL;
  }
  return PANGO_DIRECTION_NEUTRAL;
}

PangoFontDescription* CreateFontDescription(const Font& font, PangoContext* context) {
  PangoFontDescription* description = pango_font_description_new();
  const auto face = ResolveFontFace(font);
  switch (font.FamilyKind()) {
  case FontFamilyKind::Custom: {
    PangoFontMap* map = pango_context_get_font_map(context);
    auto* store = static_cast<LinuxFontStore*>(g_object_get_data(G_OBJECT(map), "huxerui-fonts"));
    const auto name = store && face ? store->Prepare(map, face) : std::string{};
    pango_font_description_set_family(description, name.empty() ? "sans-serif" : name.c_str());
    break;
  }
  case FontFamilyKind::System:
    pango_font_description_set_family(description, "sans-serif");
    break;
  case FontFamilyKind::Monospace:
    pango_font_description_set_family(description, "monospace");
    break;
  case FontFamilyKind::Named:
    pango_font_description_set_family(description, std::string(font.FamilyName()).c_str());
    break;
  }
  // Absolute Pango sizes bypass context DPI; apply text scaling once, independently of GTK's device scale.
  pango_font_description_set_absolute_size(
      description,
      std::max(0.0F, font.Size()) * (pango_cairo_context_get_resolution(context) / 96.0) * PANGO_SCALE
  );
  pango_font_description_set_weight(description, static_cast<PangoWeight>(face ? face->weight : static_cast<unsigned>(font.Weight())));
  pango_font_description_set_style(
      description,
      (face ? face->slant : font.Slant()) == FontSlant::Italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL
  );
  if (face) pango_font_description_set_stretch(description, static_cast<PangoStretch>(face->width - 1));
  return description;
}

int TargetPangoLineHeight(PangoContext* context, const TextStyle& style) {
  const double text_scale = pango_cairo_context_get_resolution(context) / 96.0;
  const float effective_font_size = static_cast<float>(std::max(0.0F, style.font.Size()) * text_scale);
  const float target = style.line_height.TargetHeight(effective_font_size);
  if (target <= 0.0F) {
    return 0;
  }
  const double scaled = std::lround(static_cast<double>(target) * PANGO_SCALE);
  if (scaled <= 0.0 || scaled > std::numeric_limits<int>::max()) {
    return 0;
  }
  return static_cast<int>(scaled);
}

int NaturalPangoFontHeight(PangoContext* context, const PangoFontDescription* description) {
  PangoFontMetrics* metrics = pango_context_get_metrics(context, description, nullptr);
  const int height = pango_font_metrics_get_height(metrics);
  pango_font_metrics_unref(metrics);
  return height;
}

PangoAttrList* CreateTextAttributes(
    PangoContext* context,
    const PangoFontDescription* description,
    const TextStyle& style,
    const TextShapingOptions& shaping
) {
  PangoAttrList* attributes = pango_attr_list_new();
  if (HasTextDecoration(style.decoration, TextDecoration::Underline)) {
    pango_attr_list_insert(attributes, pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
  }
  if (HasTextDecoration(style.decoration, TextDecoration::StrikeThrough)) {
    pango_attr_list_insert(attributes, pango_attr_strikethrough_new(TRUE));
  }
  if (!shaping.locale.empty()) {
    pango_attr_list_insert(attributes, pango_attr_language_new(pango_language_from_string(shaping.locale.c_str())));
  }
  const int target_height = TargetPangoLineHeight(context, style);
  if (target_height > 0 && target_height > NaturalPangoFontHeight(context, description)) {
    pango_attr_list_insert(attributes, pango_attr_line_height_new_absolute(target_height));
  }
  return attributes;
}

void ConfigureLayout(
    PangoLayout* layout,
    std::string_view text,
    const TextStyle& style,
    float max_width,
    const TextLayoutOptions& options
) {
  if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    throw std::invalid_argument("HuxerUI Linux text is too large");
  }
  pango_layout_set_text(layout, text.data(), static_cast<int>(text.size()));
  PangoContext* context = pango_layout_get_context(layout);
  PangoFontDescription* description = CreateFontDescription(style.font, context);
  pango_layout_set_font_description(layout, description);
  PangoAttrList* attributes = CreateTextAttributes(context, description, style, options.shaping);
  pango_font_description_free(description);
  pango_layout_set_attributes(layout, attributes);
  pango_attr_list_unref(attributes);

  const PangoDirection direction = PangoTextDirection(options.shaping.direction);
  pango_layout_set_auto_dir(layout, direction == PANGO_DIRECTION_NEUTRAL);
  pango_context_set_base_dir(context, direction == PANGO_DIRECTION_NEUTRAL ? PANGO_DIRECTION_LTR : direction);

  const bool constrained = std::isfinite(max_width) && max_width > 0.0F;
  if (constrained && options.wrap == TextWrap::Word) {
    pango_layout_set_width(layout, static_cast<int>(std::ceil(max_width * PANGO_SCALE)));
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  } else {
    pango_layout_set_width(layout, -1);
    pango_layout_set_single_paragraph_mode(layout, FALSE);
  }

  const bool rtl = direction == PANGO_DIRECTION_RTL;
  switch (options.align) {
  case TextAlign::Leading:
    pango_layout_set_alignment(layout, rtl ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
    break;
  case TextAlign::Center:
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    break;
  case TextAlign::Trailing:
    pango_layout_set_alignment(layout, rtl ? PANGO_ALIGN_LEFT : PANGO_ALIGN_RIGHT);
    break;
  }
}

void ConfigureLayout(PangoLayout* layout, const AttributedText& text, const TextStyle& style, float max_width,
    const TextLayoutOptions& options) {
  ConfigureLayout(layout, text.PlainText(), style, max_width, options);
  PangoContext* context = pango_layout_get_context(layout);
  const int target_height = TargetPangoLineHeight(context, style);
  // Copy the paragraph attributes before adding resolved overrides; range indices below are UTF-8 byte offsets.
  const std::unique_ptr<PangoAttrList, decltype(&pango_attr_list_unref)> attributes(
      pango_attr_list_copy(pango_layout_get_attributes(layout)), pango_attr_list_unref);
  for (const auto& run : ResolveTextRuns(text, style)) {
    const auto insert = [&](PangoAttribute* attribute) {
      attribute->start_index = static_cast<guint>(run.byte_start);
      attribute->end_index = static_cast<guint>(run.byte_end);
      pango_attr_list_change(attributes.get(), attribute);
    };
    PangoFontDescription* font = CreateFontDescription(run.style.font, context);
    const int natural_font_height = target_height > 0 ? NaturalPangoFontHeight(context, font) : 0;
    insert(pango_attr_font_desc_new(font));
    pango_font_description_free(font);
    insert(pango_attr_underline_new(
        HasTextDecoration(run.style.decoration, TextDecoration::Underline) ? PANGO_UNDERLINE_SINGLE
                                                                         : PANGO_UNDERLINE_NONE
    ));
    insert(pango_attr_strikethrough_new(HasTextDecoration(run.style.decoration, TextDecoration::StrikeThrough)));
    const auto channel = [](float value) { return static_cast<guint16>(std::clamp(value, 0.0F, 1.0F) * 65535.0F); };
    const Color foreground = run.style.foreground;
    insert(pango_attr_foreground_new(channel(foreground.red), channel(foreground.green), channel(foreground.blue)));
    insert(pango_attr_foreground_alpha_new(channel(foreground.alpha)));
    if (run.inline_object) {
      const auto& object = *run.inline_object;
      const double width = std::ceil(static_cast<double>(object.width) * PANGO_SCALE);
      const double ascent = std::ceil(static_cast<double>(object.ascent) * PANGO_SCALE);
      const double descent = std::ceil(static_cast<double>(object.descent) * PANGO_SCALE);
      if (std::max(width, ascent + descent) > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("HuxerUI inline object exceeds the Pango coordinate range");
      }
      const PangoRectangle ink{};
      const PangoRectangle logical{0, -static_cast<int>(ascent), static_cast<int>(width),
                                   static_cast<int>(ascent + descent)};
      // Keep the UTF-16 offset with the shape as Pango itemizes and visually reorders its byte ranges.
      insert(pango_attr_shape_new_with_data(&ink, &logical, GINT_TO_POINTER(static_cast<int>(object.offset)),
                                          nullptr, nullptr));
      // Reset inherited absolute line height on runs whose natural metrics already exceed the paragraph strut so Pango
      // expands those lines rather than clamping tall inline objects or larger spans down to target_height.
      if (target_height > 0) {
        insert(logical.height < target_height ? pango_attr_line_height_new_absolute(target_height)
                                              : pango_attr_line_height_new(0.0));
      }
    } else if (target_height > 0) {
      insert(natural_font_height < target_height ? pango_attr_line_height_new_absolute(target_height)
                                                 : pango_attr_line_height_new(0.0));
    }
  }
  pango_layout_set_attributes(layout, attributes.get());
}

std::optional<TextOffset> Utf8ByteToUtf16(std::string_view text, int byte_offset) noexcept {
  if (byte_offset < 0 || static_cast<std::size_t>(byte_offset) > text.size() ||
      !g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr)) {
    return std::nullopt;
  }
  TextOffset result = 0;
  const char* current = text.data();
  const char* end = text.data() + byte_offset;
  while (current < end) {
    const gunichar code_point = g_utf8_get_char(current);
    current = g_utf8_next_char(current);
    if (current > end) {
      return std::nullopt;
    }
    result += code_point > 0xFFFFU ? 2 : 1;
  }
  return result;
}

std::optional<int> Utf16ToUtf8Byte(std::string_view text, TextOffset offset) noexcept {
  if (offset < 0 || !g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr)) {
    return std::nullopt;
  }
  TextOffset utf16 = 0;
  const char* current = text.data();
  const char* end = text.data() + text.size();
  while (current < end && utf16 < offset) {
    const gunichar code_point = g_utf8_get_char(current);
    const TextOffset units = code_point > 0xFFFFU ? 2 : 1;
    if (utf16 + units > offset) {
      return std::nullopt;
    }
    utf16 += units;
    current = g_utf8_next_char(current);
  }
  if (utf16 != offset) {
    return std::nullopt;
  }
  return static_cast<int>(current - text.data());
}

TextLayoutMetrics LayoutMetrics(PangoLayout* layout) {
  PangoRectangle logical{};
  pango_layout_get_extents(layout, nullptr, &logical);
  TextLayoutMetrics result{
      .size = {std::ceil(PangoUnits(logical.width)), std::ceil(PangoUnits(logical.height))},
      .line_count = static_cast<std::size_t>(std::max(1, pango_layout_get_line_count(layout))),
  };
  PangoLayoutIter* iterator = pango_layout_get_iter(layout);
  if (iterator != nullptr) {
    result.first_baseline = PangoUnits(pango_layout_iter_get_baseline(iterator));
    result.last_baseline = result.first_baseline;
    while (pango_layout_iter_next_line(iterator)) {
      result.last_baseline = PangoUnits(pango_layout_iter_get_baseline(iterator));
    }
    pango_layout_iter_free(iterator);
  }
  return result;
}

PangoLayout* CreateTextLayout(PangoContext* context) {
  // A retained layout owns its direction and resolution independently of later measure or paint calls.
  PangoContext* layout_context = pango_font_map_create_context(pango_context_get_font_map(context));
  pango_context_set_language(layout_context, pango_context_get_language(context));
  pango_cairo_context_set_resolution(layout_context, pango_cairo_context_get_resolution(context));
  PangoLayout* layout = pango_layout_new(layout_context);
  g_object_unref(layout_context);
  return layout;
}

class PangoTextLayout final : public TextLayoutBackend {
public:
  PangoTextLayout(PangoContext* context, const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options)
      : text_(text.PlainText()), retained_text_(text), retained_font_(style.font) {
    std::unique_ptr<PangoLayout, decltype(&g_object_unref)> owned_layout(CreateTextLayout(context), g_object_unref);
    layout_ = owned_layout.get();
    ConfigureLayout(layout_, text, style, max_width, options);
    metrics_ = LayoutMetrics(layout_);
    if (options.wrap == TextWrap::NoWrap && std::isfinite(max_width) && metrics_.size.width < max_width) {
      pango_layout_set_width(layout_, static_cast<int>(std::ceil(max_width * PANGO_SCALE)));
    }
    BuildCaretOffsets();
    owned_layout.release();
  }

  ~PangoTextLayout() override {
    g_object_unref(layout_);
  }

  Size Measure() const override {
    return metrics_.size;
  }

  const TextLayoutMetrics& MetricsValue() const noexcept {
    return metrics_;
  }

  PangoLayout* Layout() const noexcept { return layout_; }

  std::vector<TextLineMetrics> LineMetrics() const override {
    std::vector<TextLineMetrics> result;
    result.reserve(metrics_.line_count);
    PangoLayoutIter* iterator = pango_layout_get_iter(layout_);
    const char* current = text_.data();
    TextOffset offset = 0;
    // Pango's line indices advance in byte order, so visit each scalar only once.
    const auto advance_to = [&](int byte) {
      while (current < text_.data() + byte) {
        offset += g_utf8_get_char(current) > 0xFFFFU ? 2 : 1;
        current = g_utf8_next_char(current);
      }
      return offset;
    };
    do {
      const PangoLayoutLine* line = pango_layout_iter_get_line_readonly(iterator);
      PangoRectangle bounds{};
      pango_layout_iter_get_line_extents(iterator, nullptr, &bounds);
      const TextOffset start = advance_to(line->start_index);
      const TextOffset end = advance_to(line->start_index + line->length);
      result.push_back({
          {start, end},
          {PangoUnits(bounds.x), PangoUnits(bounds.y), PangoUnits(bounds.width), PangoUnits(bounds.height)},
          PangoUnits(pango_layout_iter_get_baseline(iterator)),
      });
    } while (pango_layout_iter_next_line(iterator));
    pango_layout_iter_free(iterator);
    return result;
  }

  TextPosition HitTest(Point point) const override {
    int byte_index = 0;
    int trailing = 0;
    pango_layout_xy_to_index(layout_, static_cast<int>(std::lround(point.x * PANGO_SCALE)),
        static_cast<int>(std::lround(point.y * PANGO_SCALE)), &byte_index, &trailing);
    int line_index = 0;
    int ignored_x = 0;
    pango_layout_index_to_line_x(layout_, byte_index, FALSE, &line_index, &ignored_x);
    const char* current = text_.data() + std::clamp(byte_index, 0, static_cast<int>(text_.size()));
    const char* end = text_.data() + text_.size();
    // Pango's trailing count is in Unicode characters, whereas the shared selection boundary uses UTF-16 units.
    while (trailing-- > 0 && current < end) {
      current = g_utf8_next_char(current);
    }
    const TextOffset offset = Utf8ByteToUtf16(text_, static_cast<int>(current - text_.data())).value_or(0);
    const auto distance = [&](const Rect& caret) {
      return point.y >= caret.y && point.y < caret.y + caret.height
          ? std::abs(point.x - caret.x) : std::numeric_limits<float>::infinity();
    };
    // Pango's inside/outside result is not affinity; choose between visual caret candidates on the hit line.
    const float before = distance(CaretRect(offset, TextAffinity::Upstream));
    const float after = distance(CaretRect(offset, TextAffinity::Downstream));
    PangoLayoutLine* line = pango_layout_get_line_readonly(layout_, line_index);
    const int line_end = line->start_index + line->length;
    // A hit at a soft line end may name its last character rather than the boundary after it.
    if (line_end > line->start_index && line_end < static_cast<int>(text_.size()) &&
        text_[line_end - 1] != '\n' && text_[line_end - 1] != '\r') {
      const TextOffset boundary = Utf8ByteToUtf16(text_, line_end).value_or(offset);
      const float boundary_distance = distance(CaretRect(boundary, TextAffinity::Upstream));
      if (std::isfinite(boundary_distance) && boundary_distance <= std::min(before, after)) {
        return {boundary, TextAffinity::Upstream};
      }
    }
    return {offset, before < after ? TextAffinity::Upstream : TextAffinity::Downstream};
  }

  Rect CaretRect(TextOffset offset, TextAffinity affinity) const override {
    offset = std::clamp<TextOffset>(offset, 0, caret_offsets_.back());
    const int requested_byte = Utf16ToUtf8Byte(text_, offset).value_or(static_cast<int>(text_.size()));
    int byte_index = requested_byte;
    bool trailing = affinity == TextAffinity::Upstream && offset > 0;
    if (trailing) {
      const int previous = Utf16ToUtf8Byte(text_, PreviousCaretOffset(offset)).value_or(0);
      // An explicit separator advances to the next line regardless of affinity.
      trailing = text_[previous] != '\n' && text_[previous] != '\r';
      if (trailing) {
        byte_index = previous;
      }
    }
    int line_index = 0;
    int x = 0;
    pango_layout_index_to_line_x(layout_, byte_index, trailing, &line_index, &x);
    PangoLayoutLine* line = pango_layout_get_line_readonly(layout_, line_index);
    // Pango strong/weak positions share a line; a soft-wrap upstream caret needs the preceding line's edge.
    if (!trailing || requested_byte != line->start_index + line->length ||
        line_index + 1 == pango_layout_get_line_count(layout_)) {
      PangoRectangle strong{};
      PangoRectangle weak{};
      pango_layout_get_cursor_pos(layout_, requested_byte, &strong, &weak);
      const PangoRectangle& selected = trailing ? weak : strong;
      return {PangoUnits(selected.x), PangoUnits(selected.y), 1.0F, std::ceil(PangoUnits(selected.height))};
    }
    PangoLayoutIter* iterator = pango_layout_get_iter(layout_);
    for (int index = 0; index < line_index; ++index) {
      pango_layout_iter_next_line(iterator);
    }
    PangoRectangle logical{};
    pango_layout_iter_get_line_extents(iterator, nullptr, &logical);
    pango_layout_iter_free(iterator);
    return {
        PangoUnits(logical.x + x),
        PangoUnits(logical.y),
        1.0F,
        std::ceil(PangoUnits(logical.height)),
    };
  }

  std::vector<Rect> RangeRects(TextRange range) const override {
    const int start = Utf16ToUtf8Byte(text_, std::max<TextOffset>(0, range.start)).value_or(0);
    const int end = Utf16ToUtf8Byte(text_, std::max(range.start, range.end)).value_or(static_cast<int>(text_.size()));
    if (start >= end) {
      return {};
    }
    std::vector<Rect> result;
    PangoLayoutIter* iterator = pango_layout_get_iter(layout_);
    if (iterator == nullptr) {
      return result;
    }
    do {
      PangoLayoutLine* line = pango_layout_iter_get_line_readonly(iterator);
      if (line == nullptr) {
        continue;
      }
      const int line_start = line->start_index;
      const int line_end = line_start + line->length;
      const int selected_start = std::max(start, line_start);
      const int selected_end = std::min(end, line_end);
      if (selected_start >= selected_end) {
        continue;
      }
      int* ranges = nullptr;
      int range_count = 0;
      pango_layout_line_get_x_ranges(line, selected_start, selected_end, &ranges, &range_count);
      PangoRectangle logical{};
      pango_layout_iter_get_line_extents(iterator, nullptr, &logical);
      std::vector<Rect> line_rects;
      line_rects.reserve(static_cast<std::size_t>(range_count));
      // Pango's x ranges already include line alignment; adding logical.x again would shift the selection twice.
      for (int range_index = 0; range_index < range_count; ++range_index) {
        const int first_x = ranges[range_index * 2];
        const int last_x = ranges[range_index * 2 + 1];
        line_rects.push_back({
            PangoUnits(std::min(first_x, last_x)),
            PangoUnits(logical.y),
            PangoUnits(std::abs(last_x - first_x)),
            std::ceil(PangoUnits(logical.height)),
        });
      }
      g_free(ranges);
      std::ranges::sort(line_rects, {}, &Rect::x);
      for (const Rect& rect : line_rects) {
        if (!result.empty() && result.back().y == rect.y &&
            rect.x <= result.back().x + result.back().width + 1.0F / PANGO_SCALE) {
          result.back().width = std::max(result.back().x + result.back().width, rect.x + rect.width) - result.back().x;
        } else {
          result.push_back(rect);
        }
      }
    } while (pango_layout_iter_next_line(iterator));
    pango_layout_iter_free(iterator);
    return result;
  }

  std::vector<InlineObjectPlacement> InlineObjectPlacements(
      std::span<const TextInlineObject> objects, std::span<const TextLineMetrics>) const override {
    std::vector<InlineObjectPlacement> placements(objects.size());
    std::size_t placed = 0;
    PangoLayoutIter* iterator = pango_layout_get_iter(layout_);
    do {
      const PangoLayoutRun* run = pango_layout_iter_get_run_readonly(iterator);
      if (run == nullptr) {
        continue;
      }
      for (const GSList* attribute = run->item->analysis.extra_attrs; attribute != nullptr;
           attribute = attribute->next) {
        const auto* base = static_cast<const PangoAttribute*>(attribute->data);
        if (base->klass->type != PANGO_ATTR_SHAPE) {
          continue;
        }
        const auto* shape = reinterpret_cast<const PangoAttrShape*>(base);
        const TextOffset offset = GPOINTER_TO_INT(shape->data);
        const auto object = std::ranges::lower_bound(objects, offset, {}, &TextInlineObject::offset);
        if (object == objects.end() || object->offset != offset) {
          continue;
        }
        PangoRectangle logical{};
        pango_layout_iter_get_run_extents(iterator, nullptr, &logical);
        const float left = PangoUnits(logical.x);
        const float right = left + PangoUnits(logical.width);
        // Half-leading shifts run logical.y; read the iterator's line baseline directly to keep object placement exact.
        const float baseline = PangoUnits(pango_layout_iter_get_baseline(iterator));
        const bool rtl = (run->item->analysis.level & 1) != 0;
        placements[static_cast<std::size_t>(object - objects.begin())] = {
            rtl ? right : left, rtl ? left : right, baseline};
        ++placed;
      }
    } while (pango_layout_iter_next_run(iterator));
    pango_layout_iter_free(iterator);
    if (placed != objects.size()) {
      return {};
    }
    return placements;
  }

  TextOffset PreviousCaretOffset(TextOffset offset) const override {
    const auto iterator = std::lower_bound(caret_offsets_.begin(), caret_offsets_.end(), offset);
    return iterator == caret_offsets_.begin() ? 0 : *std::prev(iterator);
  }

  TextOffset NextCaretOffset(TextOffset offset) const override {
    const auto iterator = std::upper_bound(caret_offsets_.begin(), caret_offsets_.end(), offset);
    return iterator == caret_offsets_.end() ? caret_offsets_.back() : *iterator;
  }

private:
  void BuildCaretOffsets() {
    caret_offsets_.push_back(0);
    int attribute_count = 0;
    const PangoLogAttr* attributes = pango_layout_get_log_attrs_readonly(layout_, &attribute_count);
    const char* current = text_.data();
    const char* end = text_.data() + text_.size();
    // Walk scalar positions once while accumulating UTF-16 offsets; visual style splits are not extra caret stops.
    TextOffset offset = 0;
    for (int index = 1; index < attribute_count && current < end; ++index) {
      offset += g_utf8_get_char(current) > 0xFFFFU ? 2 : 1;
      current = g_utf8_next_char(current);
      if (attributes[index].is_cursor_position != 0) {
        caret_offsets_.push_back(offset);
      }
    }
    const TextOffset length = Utf8ByteToUtf16(text_, static_cast<int>(text_.size())).value_or(0);
    if (caret_offsets_.back() != length) {
      caret_offsets_.push_back(length);
    }
  }

  std::string text_;
  AttributedText retained_text_;
  Font retained_font_;
  PangoLayout* layout_ = nullptr;
  TextLayoutMetrics metrics_;
  std::vector<TextOffset> caret_offsets_;
};

void SetSourceColor(cairo_t* context, const Color& color) {
  cairo_set_source_rgba(context, color.red, color.green, color.blue, color.alpha);
}

cairo_line_cap_t CairoLineCap(StrokeCap cap) noexcept {
  switch (cap) {
  case StrokeCap::Butt:
    return CAIRO_LINE_CAP_BUTT;
  case StrokeCap::Round:
    return CAIRO_LINE_CAP_ROUND;
  case StrokeCap::Square:
    return CAIRO_LINE_CAP_SQUARE;
  }
  return CAIRO_LINE_CAP_BUTT;
}

cairo_line_join_t CairoLineJoin(StrokeJoin join) noexcept {
  switch (join) {
  case StrokeJoin::Miter:
    return CAIRO_LINE_JOIN_MITER;
  case StrokeJoin::Round:
    return CAIRO_LINE_JOIN_ROUND;
  case StrokeJoin::Bevel:
    return CAIRO_LINE_JOIN_BEVEL;
  }
  return CAIRO_LINE_JOIN_MITER;
}

void ApplyStrokeStyle(cairo_t* context, const StrokeStyle& style) {
  std::vector<double> dashes;
  dashes.reserve(style.dash_pattern.size());
  for (const float length : style.dash_pattern) {
    dashes.push_back(length);
  }
  cairo_set_line_width(context, style.width);
  cairo_set_line_cap(context, CairoLineCap(style.cap));
  cairo_set_line_join(context, CairoLineJoin(style.join));
  cairo_set_miter_limit(context, style.miter_limit);
  cairo_set_dash(context, dashes.empty() ? nullptr : dashes.data(), static_cast<int>(dashes.size()), style.dash_offset);
}

void AddRoundedRect(cairo_t* context, Rect rect, CornerRadii radii) {
  if (radii == CornerRadii{}) {
    cairo_rectangle(context, rect.x, rect.y, rect.width, rect.height);
    return;
  }
  const double right = rect.x + rect.width;
  const double bottom = rect.y + rect.height;
  const auto [tl, tr, br, bl] = radii;
  cairo_new_sub_path(context);
  cairo_arc(context, right - tr, rect.y + tr, tr, -kPi / 2.0, 0.0);
  cairo_arc(context, right - br, bottom - br, br, 0.0, kPi / 2.0);
  cairo_arc(context, rect.x + bl, bottom - bl, bl, kPi / 2.0, kPi);
  cairo_arc(context, rect.x + tl, rect.y + tl, tl, kPi, 3.0 * kPi / 2.0);
  cairo_close_path(context);
}

void AppendPathContour(cairo_t* context, const Path& path) {
  Point previous;
  for (const PathElement& element : InternalAccess::Elements(path)) {
    switch (element.verb) {
    case PathVerb::MoveTo:
      cairo_move_to(context, element.points[0].x, element.points[0].y);
      previous = element.points[0];
      break;
    case PathVerb::LineTo:
      cairo_line_to(context, element.points[0].x, element.points[0].y);
      previous = element.points[0];
      break;
    case PathVerb::QuadraticTo: {
      const Point control = element.points[0];
      const Point end = element.points[1];
      cairo_curve_to(
          context,
          previous.x + 2.0 / 3.0 * (control.x - previous.x),
          previous.y + 2.0 / 3.0 * (control.y - previous.y),
          end.x + 2.0 / 3.0 * (control.x - end.x),
          end.y + 2.0 / 3.0 * (control.y - end.y),
          end.x,
          end.y
      );
      previous = end;
      break;
    }
    case PathVerb::CubicTo:
      cairo_curve_to(
          context,
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y,
          element.points[2].x,
          element.points[2].y
      );
      previous = element.points[2];
      break;
    case PathVerb::Close:
      cairo_close_path(context);
      break;
    }
  }
}

void AppendPath(cairo_t* context, const Path& path) {
  cairo_new_path(context);
  AppendPathContour(context, path);
}

struct CairoSurfaceHandle {
  explicit CairoSurfaceHandle(cairo_surface_t* value) : surface(value) {}
  ~CairoSurfaceHandle() {
    if (surface != nullptr) {
      cairo_surface_destroy(surface);
    }
  }

  CairoSurfaceHandle(const CairoSurfaceHandle&) = delete;
  CairoSurfaceHandle& operator=(const CairoSurfaceHandle&) = delete;

  cairo_surface_t* surface = nullptr;
};

} // namespace

Task<Bitmap> DecodeBitmap(ImageAsset image, std::uint16_t orientation) {
  return RunWorker([orientation](ImageAsset source) {
    if (!source.HasValue()) throw std::logic_error("HuxerUI cannot decode a missing image asset");
    const std::unique_ptr<GdkPixbuf, decltype(&g_object_unref)> pixbuf(DecodeImage(source), g_object_unref);
    if (!pixbuf) throw std::runtime_error("HuxerUI could not decode image pixels");
    return ApplyEncodedOrientation(CopyPixbuf(pixbuf.get(), source.Scale()), orientation);
  }, std::move(image));
}

Task<Bytes> EncodeBitmap(Bitmap bitmap, ImageEncodeOptions options) {
  return RunWorker([](Bitmap pixels, ImageEncodeOptions settings) {
    const bool jpeg = settings.format == ImageFormat::Jpeg;
    if (jpeg) pixels = FlattenBitmap(std::move(pixels), settings.jpeg_background);
    const std::unique_ptr<GdkPixbuf, decltype(&g_object_unref)> pixbuf(CreateBitmapPixbuf(pixels), g_object_unref);
    if (!pixbuf) throw std::runtime_error("HuxerUI could not prepare bitmap encoding");
    gchar* output = nullptr;
    gsize size = 0;
    const std::string quality = std::to_string(settings.jpeg_quality);
    const bool encoded = jpeg
        ? gdk_pixbuf_save_to_buffer(pixbuf.get(), &output, &size, "jpeg", nullptr, "quality", quality.c_str(), nullptr)
        : gdk_pixbuf_save_to_buffer(pixbuf.get(), &output, &size, "png", nullptr, nullptr);
    const std::unique_ptr<gchar, decltype(&g_free)> owner(output, g_free);
    if (!encoded || !output || size == 0) throw std::runtime_error("HuxerUI could not encode the bitmap");
    const auto* bytes = reinterpret_cast<const std::byte*>(output);
    return Bytes(bytes, bytes + size);
  }, std::move(bitmap), options);
}

namespace {

class LinuxBackdrop {
public:
  LinuxBackdrop() = default;
  LinuxBackdrop(const LinuxBackdrop&) = delete;
  LinuxBackdrop& operator=(const LinuxBackdrop&) = delete;
  ~LinuxBackdrop() {
    if (context_ == nullptr) {
      return;
    }
    if (gdk_gl_context_get_current() == context_) gdk_gl_context_clear_current();
    CurrentGlContextScope current(context_);
    for (const auto& item : programs_) {
      if (item.program.id) {
        glDeleteProgram(item.program.id);
      }
    }
    if (blur_program_.id) {
      glDeleteProgram(blur_program_.id);
    }
    if (resample_program_.id) {
      glDeleteProgram(resample_program_.id);
    }
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteTextures(3, textures_.data());
    for (const auto& entry : pyramid_) {
      if (entry.texture) {
        glDeleteTextures(1, &entry.texture);
      }
    }
    if (pyramid_scratch_.texture) {
      glDeleteTextures(1, &pyramid_scratch_.texture);
    }
    glDeleteBuffers(1, &vertices_);
    glDeleteVertexArrays(1, &vertex_array_);
    glDeleteTextures(1, &input_);
    g_object_unref(context_);
  }

  cairo_surface_t* Filter(cairo_surface_t* surface, Transform2D to_pixels, const BackdropBatch& batch, Point& origin) {
    if (cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE) {
      return nullptr;
    }
    CurrentGlContextScope current;
    if (!Prepare()) {
      return nullptr;
    }

    double offset_x = 0.0;
    double offset_y = 0.0;
    cairo_surface_get_device_offset(surface, &offset_x, &offset_y);
    to_pixels.translate_x += static_cast<float>(offset_x);
    to_pixels.translate_y += static_cast<float>(offset_y);
    const int width = cairo_image_surface_get_width(surface);
    const int height = cairo_image_surface_get_height(surface);
    int left = width;
    int top = height;
    int right = 0;
    int bottom = 0;
    for (const auto& draw : batch) {
      const auto transform = ComposeTransform(to_pixels, draw.transform);
      const Rect read = TransformBounds(transform, BackdropAccess::SampleBounds(*draw.command));
      const auto pixel = [](double value, int limit) {
        return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(limit)));
      };
      left = std::min(left, pixel(std::floor(read.x) - 1.0, width));
      top = std::min(top, pixel(std::floor(read.y) - 1.0, height));
      right = std::max(right, pixel(std::ceil(read.x + read.width) + 1.0, width));
      bottom = std::max(bottom, pixel(std::ceil(read.y + read.height) + 1.0, height));
    }
    if (right <= left || bottom <= top) {
      return nullptr;
    }
    const int capture_width = right - left;
    const int capture_height = bottom - top;
    const Point capture{static_cast<float>(left), static_cast<float>(top)};
    pixels_.resize(static_cast<std::size_t>(capture_width) * static_cast<std::size_t>(capture_height) * 4U);
    cairo_surface_flush(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const auto* data = cairo_image_surface_get_data(surface);
    for (int y = 0; y < capture_height; ++y) {
      const auto* input = reinterpret_cast<const std::uint32_t*>(data + (top + y) * stride) + left;
      auto* rgba = pixels_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(capture_width) * 4U;
      for (int x = 0; x < capture_width; ++x) {
        const auto value = input[x];
        rgba[4 * x] = static_cast<unsigned char>(value >> 16);
        rgba[4 * x + 1] = static_cast<unsigned char>(value >> 8);
        rgba[4 * x + 2] = static_cast<unsigned char>(value);
        rgba[4 * x + 3] = static_cast<unsigned char>(value >> 24);
      }
    }
    if (!Upload(input_, capture_width, capture_height, pixels_.data())) {
      return nullptr;
    }
    const GLuint output = FilterTexture(input_, capture_width, capture_height, capture, to_pixels, batch);
    if (!output || output == input_ || !Read(output, capture_width, capture_height, pixels_.data())) {
      return nullptr;
    }
    const int result_stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, capture_width);
    const std::size_t result_bytes = static_cast<std::size_t>(result_stride) * static_cast<std::size_t>(capture_height);
    if (result_pixels_.size() < result_bytes) {
      result_pixels_.resize(result_bytes);
    }
    for (int y = 0; y < capture_height; ++y) {
      const auto* rgba = pixels_.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(capture_width) * 4U;
      auto* row = reinterpret_cast<std::uint32_t*>(result_pixels_.data() + y * result_stride);
      for (int x = 0; x < capture_width; ++x) {
        row[x] = (static_cast<std::uint32_t>(rgba[4 * x + 3]) << 24) |
                 (static_cast<std::uint32_t>(rgba[4 * x]) << 16) |
                 (static_cast<std::uint32_t>(rgba[4 * x + 1]) << 8) | rgba[4 * x + 2];
      }
    }
    cairo_surface_t* result = cairo_image_surface_create_for_data(
        result_pixels_.data(), CAIRO_FORMAT_ARGB32, capture_width, capture_height, result_stride);
    if (cairo_surface_status(result) != CAIRO_STATUS_SUCCESS) {
      cairo_surface_destroy(result);
      return nullptr;
    }
    cairo_surface_mark_dirty(result);
    origin = {static_cast<float>(left - offset_x), static_cast<float>(top - offset_y)};
    return result;
  }

private:
  struct CompiledProgram {
    GLuint id = 0;
    GLint sharp = -1;
    GLint blurred = -1;
    GLint capture_size = -1;
    GLint origin = -1;
    GLint size = -1;
    GLint radii = -1;
    GLint bounds = -1;
    GLint forward = -1;
    GLint backward = -1;
    GLint parameters = -1;
    GLint axis = -1;
    GLint sigma = -1;
    GLint offset = -1;
  };

  struct Program {
    BackdropShader shader;
    CompiledProgram program;
  };

  struct PyramidTexture {
    GLuint texture = 0;
    int width = 0;
    int height = 0;
  };

  bool Prepare() {
    if (context_) {
      gdk_gl_context_make_current(context_);
      return true;
    }
    if (failed_) return false;
    GdkDisplay* display = gdk_display_get_default();
    if (display == nullptr) return false;
    GError* error = nullptr;
    context_ = gdk_display_create_gl_context(display, &error);
    if (context_) {
      gdk_gl_context_set_allowed_apis(context_, GDK_GL_API_GL);
      gdk_gl_context_set_required_version(context_, 3, 2);
    }
    if (!context_ || !gdk_gl_context_realize(context_, &error)) {
      if (context_) g_clear_object(&context_);
      if (error) {
        g_warning("HuxerUI could not initialize the Linux backdrop context: %s", error->message);
        g_error_free(error);
      }
      failed_ = true;
      return false;
    }
    gdk_gl_context_make_current(context_);
    glGenVertexArrays(1, &vertex_array_);
    glBindVertexArray(vertex_array_);
    glGenTextures(1, &input_);
    return true;
  }

  // Row zero contains the top of the premultiplied sRGB capture.
  GLuint FilterTexture(GLuint source, int width, int height, Point capture_origin, Transform2D to_pixels,
                       const BackdropBatch& batch) {
    if (width <= 0 || height <= 0 || batch.empty() || !EnsurePipelineObjects()) {
      return 0;
    }
    const auto& filter = batch.front().command->filter;
    const auto& sampling = BackdropAccess::Sampling(filter);
    const auto* shader = BackdropAccess::Shader(filter);
    GLuint blurred = source;
    if (sampling.blur_sigma > 0.0F) {
      if (!blur_program_.id) {
        blur_program_ = Compile(BlurShader(), 0);
      }
      const auto scale = [](float x, float y) { return std::hypot(x, y); };
      const auto transform = ComposeTransform(to_pixels, batch.front().transform);
      const float sigma_x = sampling.blur_sigma * scale(transform.m11, transform.m21);
      const float sigma_y = sampling.blur_sigma * scale(transform.m12, transform.m22);
      GLuint candidate = 0;
      if (RunBlur(source, width, height, sigma_x, sigma_y, shader == nullptr, candidate)) {
        blurred = candidate;
      }
    }

    if (shader == nullptr) {
      return blurred;
    }
    const CompiledProgram& program = ProgramFor(*shader, BackdropAccess::Parameters(filter).size());
    if (!program.id || !EnsureOutputTexture(width, height) || !Target(textures_[2], width, height)) {
      return blurred;
    }
    Use(program);
    Bind(program.sharp, source, 0);
    Bind(program.blurred, blurred, 1);
    if (program.capture_size >= 0) {
      glUniform2f(program.capture_size, static_cast<float>(width), static_cast<float>(height));
    }

    glEnable(GL_SCISSOR_TEST);
    for (const auto& draw : batch) {
      const Transform2D matrix = ComposeTransform(to_pixels, draw.transform);
      const auto inverse = InverseTransform(matrix);
      if (!inverse.has_value()) {
        continue;
      }
      const auto& command = *draw.command;
      const Rect output = TransformBounds(matrix, command.rect);
      const auto pixel = [](float value, int limit) {
        return static_cast<int>(std::clamp(value, 0.0F, static_cast<float>(limit)));
      };
      const int left = pixel(std::floor(output.x - capture_origin.x), width);
      const int top = pixel(std::floor(output.y - capture_origin.y), height);
      const int right = pixel(std::ceil(output.x + output.width - capture_origin.x), width);
      const int bottom = pixel(std::ceil(output.y + output.height - capture_origin.y), height);
      if (left >= right || top >= bottom) {
        continue;
      }
      glScissor(left, top, right - left, bottom - top);

      const auto draw_origin = matrix.Apply({command.rect.x, command.rect.y});
      const auto& radii = command.corner_radii;
      const auto& outsets = BackdropAccess::Sampling(command.filter).outsets;
      if (program.origin >= 0) {
        glUniform2f(program.origin, draw_origin.x - capture_origin.x, draw_origin.y - capture_origin.y);
      }
      if (program.size >= 0) {
        glUniform2f(program.size, command.rect.width, command.rect.height);
      }
      if (program.radii >= 0) {
        glUniform4f(program.radii, radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left);
      }
      if (program.bounds >= 0) {
        glUniform4f(program.bounds, -outsets.left, -outsets.top,
            command.rect.width + outsets.right, command.rect.height + outsets.bottom);
      }
      const float forward[]{matrix.m11, matrix.m12, matrix.m21, matrix.m22};
      const float backward[]{inverse->m11, inverse->m12, inverse->m21, inverse->m22};
      if (program.forward >= 0) {
        glUniformMatrix2fv(program.forward, 1, GL_FALSE, forward);
      }
      if (program.backward >= 0) {
        glUniformMatrix2fv(program.backward, 1, GL_FALSE, backward);
      }
      const auto parameters = BackdropAccess::Parameters(command.filter);
      if (!parameters.empty() && program.parameters >= 0) {
        glUniform1fv(program.parameters, static_cast<GLsizei>(parameters.size()), parameters.data());
      }
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_SCISSOR_TEST);
    return glGetError() == GL_NO_ERROR ? textures_[2] : blurred;
  }

  bool Read(GLuint texture, int width, int height, void* rgba) {
    if (!Target(texture, width, height)) {
      return false;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return glGetError() == GL_NO_ERROR;
  }

  static bool Upload(GLuint texture, int width, int height, const void* rgba) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return glGetError() == GL_NO_ERROR;
  }

  const CompiledProgram& ProgramFor(const BackdropShader& shader, std::size_t parameter_count) {
    for (const auto& item : programs_) {
      if (item.shader == shader) {
        return item.program;
      }
    }
    const auto source = BackdropAccess::Source(shader, BackdropShader::Language::Glsl);
    const CompiledProgram compiled = source.empty() ? CompiledProgram{} : Compile(source, parameter_count);
    if (programs_.size() == 32) {
      if (programs_.front().program.id) {
        glDeleteProgram(programs_.front().program.id);
      }
      programs_.erase(programs_.begin());
    }
    programs_.push_back({shader, compiled});
    return programs_.back().program;
  }

  bool EnsurePipelineObjects() {
    if (!framebuffer_) {
      glGenFramebuffers(1, &framebuffer_);
      glGenTextures(static_cast<GLsizei>(textures_.size()), textures_.data());
      glGenBuffers(1, &vertices_);
      glBindBuffer(GL_ARRAY_BUFFER, vertices_);
      const float strip[]{-1.0F, -1.0F, 1.0F, -1.0F, -1.0F, 1.0F, 1.0F, 1.0F};
      glBufferData(GL_ARRAY_BUFFER, sizeof(strip), strip, GL_STATIC_DRAW);
    }
    return framebuffer_ != 0;
  }

  bool EnsureBlurTextures(int width, int height) {
    if (width != blur_width_ || height != blur_height_) {
      blur_width_ = blur_height_ = 0;
      glActiveTexture(GL_TEXTURE0);
      if (!Upload(textures_[0], width, height, nullptr) || !Upload(textures_[1], width, height, nullptr)) {
        return false;
      }
      blur_width_ = width;
      blur_height_ = height;
    }
    return true;
  }

  bool EnsureOutputTexture(int width, int height) {
    if (width > out_width_ || height > out_height_) {
      const int alloc_width = std::max(width, out_width_);
      const int alloc_height = std::max(height, out_height_);
      out_width_ = out_height_ = 0;
      glActiveTexture(GL_TEXTURE0);
      if (!Upload(textures_[2], alloc_width, alloc_height, nullptr)) {
        return false;
      }
      out_width_ = alloc_width;
      out_height_ = alloc_height;
    }
    return true;
  }

  bool EnsurePyramidTexture(PyramidTexture& slot, int width, int height) {
    if (!slot.texture) {
      glGenTextures(1, &slot.texture);
      if (!slot.texture) {
        return false;
      }
    }
    if (slot.width != width || slot.height != height) {
      slot.width = slot.height = 0;
      glActiveTexture(GL_TEXTURE0);
      if (!Upload(slot.texture, width, height, nullptr)) {
        return false;
      }
      slot.width = width;
      slot.height = height;
    }
    return true;
  }

  bool Target(GLuint texture, int width, int height) const {
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glViewport(0, 0, width, height);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }

  void Use(const CompiledProgram& program) const {
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glUseProgram(program.id);
    glBindBuffer(GL_ARRAY_BUFFER, vertices_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  }

  static void Bind(GLint location, GLuint texture, GLint unit) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    if (location >= 0) {
      glUniform1i(location, unit);
    }
  }

  void DrawTexture(const CompiledProgram& program, GLuint source, int width, int height) const {
    Use(program);
    Bind(program.sharp, source, 0);
    const auto w = static_cast<float>(width);
    const auto h = static_cast<float>(height);
    if (program.capture_size >= 0) {
      glUniform2f(program.capture_size, w, h);
    }
    if (program.size >= 0) {
      glUniform2f(program.size, w, h);
    }
    if (program.bounds >= 0) {
      glUniform4f(program.bounds, 0.0F, 0.0F, w, h);
    }
    constexpr float identity[]{1.0F, 0.0F, 0.0F, 1.0F};
    if (program.forward >= 0) {
      glUniformMatrix2fv(program.forward, 1, GL_FALSE, identity);
    }
    if (program.backward >= 0) {
      glUniformMatrix2fv(program.backward, 1, GL_FALSE, identity);
    }
    if (program.origin >= 0) {
      glUniform2f(program.origin, 0.0F, 0.0F);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  bool DrawResample(GLuint source, GLuint target, int dst_width, int dst_height, float offset_u, float offset_v) {
    if (!Target(target, dst_width, dst_height)) {
      return false;
    }
    glUseProgram(resample_program_.id);
    if (resample_program_.offset >= 0) {
      glUniform2f(resample_program_.offset, offset_u, offset_v);
    }
    DrawTexture(resample_program_, source, dst_width, dst_height);
    return glGetError() == GL_NO_ERROR;
  }

  bool DrawBlur(GLuint source, GLuint target, int width, int height, float x, float y, float sigma) {
    if (!Target(target, width, height)) {
      return false;
    }
    glUseProgram(blur_program_.id);
    if (blur_program_.axis >= 0) {
      glUniform2f(blur_program_.axis, x, y);
    }
    if (blur_program_.sigma >= 0) {
      glUniform1f(blur_program_.sigma, sigma);
    }
    DrawTexture(blur_program_, source, width, height);
    return glGetError() == GL_NO_ERROR;
  }

  bool RunBlur(
      GLuint source, int width, int height, float sigma_x, float sigma_y, bool upsample_to_full, GLuint& out_texture) {
    if (!blur_program_.id) {
      return false;
    }
    const BackdropBlurPlan plan = PlanBackdropBlur(width, height, sigma_x, sigma_y);
    if (plan.downsample.empty()) {
      if (!EnsureBlurTextures(width, height) ||
          !DrawBlur(source, textures_[0], width, height, 1.0F, 0.0F, plan.blur_sigma_x) ||
          !DrawBlur(textures_[0], textures_[1], width, height, 0.0F, 1.0F, plan.blur_sigma_y)) {
        return false;
      }
      out_texture = textures_[1];
      return true;
    }
    if (!resample_program_.id) {
      resample_program_ = Compile(ResampleShader(), 0);
    }
    if (!resample_program_.id) {
      return false;
    }
    if (pyramid_.size() < plan.downsample.size()) {
      pyramid_.resize(plan.downsample.size());
    }
    GLuint current = source;
    for (std::size_t i = 0; i < plan.downsample.size(); ++i) {
      const auto& step = plan.downsample[i];
      if (!EnsurePyramidTexture(pyramid_[i], step.width, step.height) ||
          !DrawResample(current, pyramid_[i].texture, step.width, step.height, step.offset_u, step.offset_v)) {
        return false;
      }
      current = pyramid_[i].texture;
    }
    if (!EnsurePyramidTexture(pyramid_scratch_, plan.blur_width, plan.blur_height) ||
        !DrawBlur(current, pyramid_scratch_.texture, plan.blur_width, plan.blur_height, 1.0F, 0.0F,
            plan.blur_sigma_x) ||
        !DrawBlur(pyramid_scratch_.texture, current, plan.blur_width, plan.blur_height, 0.0F, 1.0F,
            plan.blur_sigma_y)) {
      return false;
    }
    if (!upsample_to_full) {
      out_texture = current;
      return true;
    }
    if (!EnsureBlurTextures(width, height) || !DrawResample(current, textures_[1], width, height, 0.0F, 0.0F)) {
      return false;
    }
    out_texture = textures_[1];
    return true;
  }

  static std::string_view BlurShader() {
    return R"(
uniform vec2 hui_axis;
uniform float hui_sigma;

vec4 huxerui_backdrop(HuxerUIBackdropInput data) {
  float sigma = max(hui_sigma, 0.01);
  vec4 color = huxerui_sample_backdrop(data, data.position);
  float total = 1.0;
  for (int pair = 1; pair <= 6; ++pair) {
    float i0 = float(2 * pair - 1);
    float i1 = float(2 * pair);
    float r0 = i0 / sigma;
    float r1 = i1 / sigma;
    float w0 = r0 <= 3.5 ? exp(-0.5 * r0 * r0) : 0.0;
    float w1 = r1 <= 3.5 ? exp(-0.5 * r1 * r1) : 0.0;
    float weight = w0 + w1;
    float offset = i0 + (weight > 0.0 ? w1 / weight : 0.0);
    color += weight * huxerui_sample_backdrop(data, data.position + hui_axis * offset);
    color += weight * huxerui_sample_backdrop(data, data.position - hui_axis * offset);
    total += 2.0 * weight;
  }
  return color / total;
}
)";
  }

  static std::string_view ResampleShader() {
    return R"(
uniform vec2 hui_offset;

vec4 huxerui_backdrop(HuxerUIBackdropInput data) {
  vec2 uv = data.position / hui_capture_size;
  if (hui_offset.x == 0.0 && hui_offset.y == 0.0) {
    return texture(hui_sharp, uv);
  }
  vec4 color = texture(hui_sharp, uv + vec2(-hui_offset.x, -hui_offset.y));
  color += texture(hui_sharp, uv + vec2(hui_offset.x, -hui_offset.y));
  color += texture(hui_sharp, uv + vec2(-hui_offset.x, hui_offset.y));
  color += texture(hui_sharp, uv + vec2(hui_offset.x, hui_offset.y));
  return color * 0.25;
}
)";
  }

  static CompiledProgram Compile(std::string_view body, std::size_t parameter_count) {
    const std::string vertex = "#version 150\n"
        "in vec2 point; void main() { gl_Position = vec4(point, 0., 1.); }";
    std::string fragment = R"(#version 150
out vec4 hui_result;
struct HuxerUIBackdropInput { vec2 position; vec2 size; vec4 corner_radii; };
uniform sampler2D hui_sharp, hui_blurred;
uniform vec2 hui_capture_size, hui_origin, hui_size;
uniform vec4 hui_radii, hui_bounds;
uniform mat2 hui_forward, hui_backward;
)";
    fragment += "uniform float hui_parameters[" + std::to_string(std::max<std::size_t>(1, parameter_count)) + "];\n";
    fragment += "#define huxerui_parameter(data, index) hui_parameters[index]\n";
    fragment += R"(
vec2 hui_uv(vec2 position) {
  vec2 point = clamp(position, hui_bounds.xy, hui_bounds.zw);
  return (hui_forward * point + hui_origin) / hui_capture_size;
}
vec4 huxerui_sample_backdrop(HuxerUIBackdropInput data, vec2 position) {
  return texture(hui_sharp, hui_uv(position));
}
vec4 huxerui_sample_blurred_backdrop(HuxerUIBackdropInput data, vec2 position) {
  return texture(hui_blurred, hui_uv(position));
}
)";
    fragment.append(body);
    fragment += R"(
void main() {
  vec2 position = hui_backward * (gl_FragCoord.xy - hui_origin);
  HuxerUIBackdropInput data = HuxerUIBackdropInput(position, hui_size, hui_radii);
  hui_result = huxerui_backdrop(data);
}
)";
    auto compile_stage = [](GLenum kind, const std::string& source) {
      GLuint shader = glCreateShader(kind);
      const char* ptr = source.c_str();
      glShaderSource(shader, 1, &ptr, nullptr);
      glCompileShader(shader);
      GLint compiled = 0;
      glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
      if (compiled == GL_TRUE) return shader;
      char error[1024]{};
      glGetShaderInfoLog(shader, sizeof(error), nullptr, error);
      std::fprintf(stderr, "HuxerUI could not compile a GL backdrop shader: %s\n", error);
      glDeleteShader(shader);
      return GLuint{0};
    };
    GLuint vs = compile_stage(GL_VERTEX_SHADER, vertex);
    GLuint fs = compile_stage(GL_FRAGMENT_SHADER, fragment);
    GLuint program = 0;
    if (vs && fs) {
      program = glCreateProgram();
      glAttachShader(program, vs);
      glAttachShader(program, fs);
      glBindAttribLocation(program, 0, "point");
      glLinkProgram(program);
      GLint linked = 0;
      glGetProgramiv(program, GL_LINK_STATUS, &linked);
      if (linked != GL_TRUE) {
        char error[1024]{};
        glGetProgramInfoLog(program, sizeof(error), nullptr, error);
        std::fprintf(stderr, "HuxerUI could not link a GL backdrop shader: %s\n", error);
        glDeleteProgram(program);
        program = 0;
      }
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    CompiledProgram compiled{};
    compiled.id = program;
    if (program) {
      compiled.sharp = glGetUniformLocation(program, "hui_sharp");
      compiled.blurred = glGetUniformLocation(program, "hui_blurred");
      compiled.capture_size = glGetUniformLocation(program, "hui_capture_size");
      compiled.origin = glGetUniformLocation(program, "hui_origin");
      compiled.size = glGetUniformLocation(program, "hui_size");
      compiled.radii = glGetUniformLocation(program, "hui_radii");
      compiled.bounds = glGetUniformLocation(program, "hui_bounds");
      compiled.forward = glGetUniformLocation(program, "hui_forward");
      compiled.backward = glGetUniformLocation(program, "hui_backward");
      compiled.parameters = glGetUniformLocation(program, "hui_parameters[0]");
      compiled.axis = glGetUniformLocation(program, "hui_axis");
      compiled.sigma = glGetUniformLocation(program, "hui_sigma");
      compiled.offset = glGetUniformLocation(program, "hui_offset");
    }
    return compiled;
  }

  GdkGLContext* context_ = nullptr;
  GLuint framebuffer_ = 0;
  GLuint vertices_ = 0;
  // Separate targets for the horizontal blur, vertical blur, and custom shader.
  std::array<GLuint, 3> textures_{};
  std::vector<PyramidTexture> pyramid_;
  PyramidTexture pyramid_scratch_{};
  CompiledProgram blur_program_{};
  CompiledProgram resample_program_{};
  int blur_width_ = 0;
  int blur_height_ = 0;
  int out_width_ = 0;
  int out_height_ = 0;
  std::vector<Program> programs_;
  GLuint vertex_array_ = 0;
  GLuint input_ = 0;
  // Reused staging storage for pixel transfers and synchronously blitted filtered surfaces.
  std::vector<unsigned char> pixels_;
  std::vector<unsigned char> result_pixels_;
  bool failed_ = false;
};

} // namespace

struct LinuxRenderer::Impl {
  struct RetainedNode {
    struct Dependency {
      std::uint64_t id;
      std::uint64_t revision;

      bool operator==(const Dependency&) const = default;
    };

    std::unique_ptr<GskRenderNode, decltype(&gsk_render_node_unref)> output{nullptr, gsk_render_node_unref};
    std::vector<Dependency> descendants;
    std::uint64_t content_revision = 0;
    std::uint64_t foreground_revision = 0;
    std::size_t bytes = 0;
    bool used = false;
  };

  struct SnapshotTexture {
    ::GdkTexture* texture = nullptr;
    bool flip_y = false;
  };

  struct CachedImage {
    std::uint64_t identity = 0;
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface;
    std::uint64_t bytes = 0;
  };

  struct CachedTextRun {
    std::string text;
    Font font;
    TextDecoration decoration;
    TextShapingOptions shaping;
    std::shared_ptr<PangoLayout> layout;
  };

  struct CachedExternalTexture {
    std::weak_ptr<linux::PixelTexture> texture;
    std::shared_ptr<const LinuxPixelFrame> frame;
    ::GdkTexture* gdk_texture = nullptr;
  };

  struct ShadowMaskKey {
    float width = 0.0F;
    float height = 0.0F;
    CornerRadii corner_radii{};
    float blur_radius = 0.0F;
    float scale = 1.0F;

    bool operator==(const ShadowMaskKey&) const = default;
  };

  struct ShadowMaskEntry {
    ShadowMaskKey key;
    cairo_surface_t* surface = nullptr;
    std::uint64_t bytes = 0;
  };

  struct PathShadowMaskKey {
    Path path;
    std::optional<Path> excluded_path;
    Point offset;
    PathFillRule fill_rule = PathFillRule::NonZero;
    float blur_radius = 0.0F;
    float scale = 1.0F;

    bool operator==(const PathShadowMaskKey&) const = default;
  };

  struct PathShadowMaskEntry {
    PathShadowMaskKey key;
    cairo_surface_t* surface = nullptr;
    std::uint64_t bytes = 0;
  };

  // Text layouts are re-requested for every measure and paint of every visible
  // row (VirtualList re-runs item factories each frame), and Pango shaping is
  // far too expensive for that cadence. Cache shaped layouts keyed by the full
  // measure inputs so repeated frames reuse the shaped layout instead.
  struct TextLayoutCacheKey {
    AttributedText text;
    TextStyle style;
    float max_width = 0.0F;
    TextLayoutOptions options;

    bool operator==(const TextLayoutCacheKey&) const = default;
  };

  struct TextLayoutCacheEntry {
    TextLayoutCacheKey key;
    PangoLayout* layout = nullptr;
    TextLayoutMetrics metrics;
    std::uint64_t bytes = 0;
  };

  Impl() {
    PangoFontMap* font_map = CreateLinuxFontMap();
    context = pango_font_map_create_context(font_map);
    g_object_unref(font_map);
    pango_cairo_context_set_resolution(context, 96.0);
  }

  ~Impl() {
    for (CachedExternalTexture& texture : external_textures) {
      if (texture.gdk_texture != nullptr) {
        g_object_unref(texture.gdk_texture);
      }
    }
    for (ShadowMaskEntry& shadow : shadow_masks) {
      cairo_surface_destroy(shadow.surface);
    }
    for (PathShadowMaskEntry& shadow : path_shadow_masks) {
      cairo_surface_destroy(shadow.surface);
    }
    for (cairo_surface_t* surface : snapshot_surfaces) {
      if (surface != nullptr) {
        cairo_surface_destroy(surface);
      }
    }
    retained.clear();
    ClearTextLayouts();
    g_object_unref(context);
  }

  cairo_surface_t* AcquireSnapshotSurface(int width, int height) {
    for (cairo_surface_t*& slot : snapshot_surfaces) {
      if (slot != nullptr && cairo_surface_get_reference_count(slot) == 1 &&
          cairo_image_surface_get_width(slot) == width && cairo_image_surface_get_height(slot) == height) {
        const int stride = cairo_image_surface_get_stride(slot);
        cairo_surface_flush(slot);
        std::memset(
            cairo_image_surface_get_data(slot), 0, static_cast<std::size_t>(stride) * static_cast<std::size_t>(height));
        cairo_surface_mark_dirty(slot);
        return cairo_surface_reference(slot);
      }
    }
    cairo_surface_t* created = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(created) != CAIRO_STATUS_SUCCESS) {
      return created;
    }
    for (cairo_surface_t*& slot : snapshot_surfaces) {
      if (slot == nullptr) {
        slot = created;
        return cairo_surface_reference(slot);
      }
      if (cairo_surface_get_reference_count(slot) == 1) {
        cairo_surface_destroy(slot);
        slot = created;
        return cairo_surface_reference(slot);
      }
    }
    return created;
  }

  void ClearTextLayouts() {
    for (TextLayoutCacheEntry& entry : text_layouts) {
      if (entry.layout != nullptr) {
        g_object_unref(entry.layout);
      }
    }
    text_layouts.clear();
    text_layout_bytes = 0;
    text_runs.clear();
    font_metrics.clear();
  }

  FontMetrics Metrics(const Font& font) {
    // Registering a custom face can change font selection without changing the text DPI.
    const guint serial = pango_font_map_get_serial(pango_context_get_font_map(context));
    if (std::exchange(font_map_serial, serial) != serial) font_metrics.clear();
    const auto hit = std::ranges::find(font_metrics, font, &std::pair<Font, FontMetrics>::first);
    if (hit != font_metrics.end()) return hit->second;
    PangoFontDescription* description = CreateFontDescription(font, context);
    PangoFontMetrics* metrics = pango_context_get_metrics(context, description, nullptr);
    pango_font_description_free(description);
    const float ascent = PangoUnits(pango_font_metrics_get_ascent(metrics));
    const float descent = PangoUnits(pango_font_metrics_get_descent(metrics));
    const float height = PangoUnits(pango_font_metrics_get_height(metrics));
    FontMetrics result{
        .ascent = ascent,
        .descent = descent,
        .leading = std::max(0.0F, height - ascent - descent),
        .underline_position = std::abs(PangoUnits(pango_font_metrics_get_underline_position(metrics))),
        .underline_thickness = std::max(1.0F, PangoUnits(pango_font_metrics_get_underline_thickness(metrics))),
        .strike_through_position = PangoUnits(pango_font_metrics_get_strikethrough_position(metrics)),
        .strike_through_thickness =
            std::max(1.0F, PangoUnits(pango_font_metrics_get_strikethrough_thickness(metrics))),
    };
    pango_font_metrics_unref(metrics);
    if (font_metrics.size() == kMaxFontMetrics) font_metrics.erase(font_metrics.begin());
    font_metrics.emplace_back(font, result);
    return result;
  }

  cairo_surface_t* ImageSurfaceFor(const RasterImage& image) {
    const auto identity = RasterImageIdentity(image);
    if (identity == 0) return nullptr;
    const auto existing = std::find_if(images.begin(), images.end(), [identity](const CachedImage& candidate) {
      return candidate.identity == identity;
    });
    if (existing != images.end()) {
      std::rotate(existing, existing + 1, images.end());
      return images.back().surface.get();
    }
    GdkPixbuf* pixbuf = std::visit([](const auto& value) {
      if constexpr (std::same_as<std::decay_t<decltype(value)>, Bitmap>) {
        return CreateBitmapPixbuf(value);
      } else {
        return DecodeImage(value);
      }
    }, image);
    if (!pixbuf) return nullptr;
    const int width = gdk_pixbuf_get_width(pixbuf);
    const int height = gdk_pixbuf_get_height(pixbuf);
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height), cairo_surface_destroy);
    if (cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS) {
      g_object_unref(pixbuf);
      return nullptr;
    }
    // Convert the decoded CPU pixels once, before the atlas is cropped and sampled by individual draws.
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    ::GdkTexture* texture = gdk_texture_new_for_pixbuf(pixbuf);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_object_unref(pixbuf);
    const int stride = cairo_image_surface_get_stride(surface.get());
    gdk_texture_download(texture, cairo_image_surface_get_data(surface.get()), stride);
    g_object_unref(texture);
    cairo_surface_mark_dirty(surface.get());

    const auto bytes = static_cast<std::uint64_t>(stride) * height;
    while (!images.empty() && (images.size() >= kMaxImages || image_cache_bytes + bytes > kImageCacheBudget)) {
      image_cache_bytes -= images.front().bytes;
      images.erase(images.begin());
    }
    images.push_back({identity, std::move(surface), bytes});
    image_cache_bytes += bytes;
    return images.back().surface.get();
  }

  SnapshotTexture AcquireSnapshotTexture(const std::shared_ptr<ExternalTexture>& texture) {
    const std::shared_ptr<linux::GdkTexture> gdk_texture = std::dynamic_pointer_cast<linux::GdkTexture>(texture);
    if (gdk_texture) {
      const std::shared_ptr<const linux::GdkFrame> frame = gdk_texture->AcquireFrame();
      return {frame ? GDK_TEXTURE(g_object_ref(frame->Texture())) : nullptr, false};
    }

    const std::shared_ptr<linux::GlTexture> gl_texture = std::dynamic_pointer_cast<linux::GlTexture>(texture);
    if (gl_texture) {
      const std::shared_ptr<const linux::GdkFrame> frame = gl_texture->AcquireFrame();
      return {
          frame ? GDK_TEXTURE(g_object_ref(frame->Texture())) : nullptr,
          frame && frame->TextureOrigin() == linux::GlTexture::Origin::BottomLeft,
      };
    }

    const std::shared_ptr<linux::PixelTexture> pixel_texture = std::dynamic_pointer_cast<linux::PixelTexture>(texture);
    if (!pixel_texture) {
      throw std::logic_error("HuxerUI external texture is incompatible with the Linux renderer");
    }
    for (auto iterator = external_textures.begin(); iterator != external_textures.end();) {
      const std::shared_ptr<linux::PixelTexture> retained = iterator->texture.lock();
      if (retained && retained->IsActive()) {
        ++iterator;
        continue;
      }
      if (iterator->gdk_texture != nullptr) {
        g_object_unref(iterator->gdk_texture);
      }
      iterator = external_textures.erase(iterator);
    }
    auto entry =
        std::find_if(external_textures.begin(), external_textures.end(), [&pixel_texture](const auto& candidate) {
          return candidate.texture.lock() == pixel_texture;
        });
    if (entry == external_textures.end()) {
      entry = external_textures.insert(
          external_textures.end(),
          CachedExternalTexture{
              .texture = pixel_texture,
              .frame = {},
              .gdk_texture = nullptr,
          }
      );
    }
    const std::shared_ptr<const LinuxPixelFrame> frame = GetPixelFrame(*pixel_texture);
    if (frame && frame != entry->frame) {
      entry->frame = frame;
      if (entry->gdk_texture != nullptr) {
        g_object_unref(entry->gdk_texture);
      }
      auto* retained_frame = new std::shared_ptr<const LinuxPixelFrame>(frame);
      GBytes* bytes = g_bytes_new_with_free_func(
          frame->Pixels().data(),
          frame->Pixels().size(),
          [](gpointer data) { delete static_cast<std::shared_ptr<const LinuxPixelFrame>*>(data); },
          retained_frame
      );
#if G_BYTE_ORDER == G_LITTLE_ENDIAN
      constexpr GdkMemoryFormat format = GDK_MEMORY_B8G8R8A8_PREMULTIPLIED;
#else
      constexpr GdkMemoryFormat format = GDK_MEMORY_A8R8G8B8_PREMULTIPLIED;
#endif
      entry->gdk_texture =
          gdk_memory_texture_new(frame->PixelWidth(), frame->PixelHeight(), format, bytes, frame->BytesPerRow());
      g_bytes_unref(bytes);
    }
    return {entry->gdk_texture != nullptr ? GDK_TEXTURE(g_object_ref(entry->gdk_texture)) : nullptr, false};
  }

  // Shaped layout handed to callers. Cache hits borrow the retained layout;
  // oversized paragraphs bypass the cache and come back as an owning handle
  // that releases its Pango resources when the measure or paint scope ends.
  class ScopedTextLayout {
  public:
    ScopedTextLayout() = default;
    ScopedTextLayout(const ScopedTextLayout&) = delete;
    ScopedTextLayout& operator=(const ScopedTextLayout&) = delete;
    ScopedTextLayout(ScopedTextLayout&& other) noexcept
        : layout_(other.layout_), metrics_(other.metrics_), owned_(other.owned_) {
      other.layout_ = nullptr;
      other.owned_ = false;
    }
    ScopedTextLayout& operator=(ScopedTextLayout&& other) noexcept {
      if (this != &other) {
        Release();
        layout_ = std::exchange(other.layout_, nullptr);
        metrics_ = other.metrics_;
        owned_ = std::exchange(other.owned_, false);
      }
      return *this;
    }
    ~ScopedTextLayout() {
      Release();
    }

    static ScopedTextLayout Cached(const TextLayoutCacheEntry& entry) {
      ScopedTextLayout handle;
      handle.layout_ = entry.layout;
      handle.metrics_ = entry.metrics;
      return handle;
    }

    static ScopedTextLayout Owning(PangoLayout* layout, const TextLayoutMetrics& metrics) {
      ScopedTextLayout handle;
      handle.layout_ = layout;
      handle.metrics_ = metrics;
      handle.owned_ = true;
      return handle;
    }

    PangoLayout* layout() const {
      return layout_;
    }

    const TextLayoutMetrics& metrics() const {
      return metrics_;
    }

  private:
    void Release() {
      if (owned_ && layout_ != nullptr) {
        g_object_unref(layout_);
      }
      layout_ = nullptr;
      owned_ = false;
    }

    PangoLayout* layout_ = nullptr;
    TextLayoutMetrics metrics_{};
    bool owned_ = false;
  };

  std::shared_ptr<PangoLayout> TextRunFor(std::string_view text, const TextStyle& style,
                                          const TextShapingOptions& shaping) {
    const bool cacheable = text.size() <= kMaxTextRunBytes && shaping.locale.size() <= kMaxTextRunBytes;
    if (cacheable) {
      const auto hit = std::ranges::find_if(text_runs, [&](const CachedTextRun& run) {
        return run.text == text && run.font == style.font && run.decoration == style.decoration &&
               run.shaping == shaping;
      });
      if (hit != text_runs.end()) {
        text_runs.splice(text_runs.begin(), text_runs, hit);
        return hit->layout;
      }
    }
    std::shared_ptr<PangoLayout> layout(CreateTextLayout(context), g_object_unref);
    ConfigureLayout(layout.get(), text, style, std::numeric_limits<float>::infinity(),
                    {.shaping = shaping, .wrap = TextWrap::NoWrap});
    if (cacheable) {
      text_runs.push_front({std::string(text), style.font, style.decoration, shaping, layout});
      if (text_runs.size() > kMaxTextRuns) text_runs.pop_back();
    }
    return layout;
  }

  // Returns the shaped layout for these exact measure inputs, creating it once
  // and reusing it across frames; measurement and painting both go through
  // this cache because virtual lists re-run their item factories every frame.
  ScopedTextLayout TextLayoutFor(const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options) {
    const auto matches = [&](const TextLayoutCacheEntry& entry) {
      return entry.key.max_width == max_width && entry.key.style == style && entry.key.options == options &&
          entry.key.text == text;
    };
    for (std::size_t position = 0; position < text_layouts.size(); ++position) {
      if (matches(text_layouts[position])) {
        std::rotate(text_layouts.begin() + static_cast<std::ptrdiff_t>(position),
            text_layouts.begin() + static_cast<std::ptrdiff_t>(position) + 1, text_layouts.end());
        return ScopedTextLayout::Cached(text_layouts.back());
      }
    }
    std::unique_ptr<PangoLayout, decltype(&g_object_unref)> owned_layout(CreateTextLayout(context), g_object_unref);
    PangoLayout* layout = owned_layout.get();
    ConfigureLayout(layout, text, style, max_width, options);

    // Cost accounting matches the Windows, UIKit, and AppKit paragraph caches:
    // ParagraphCacheCost() conservatively charges the text, its attributes,
    // metadata, and the platform's shaped-glyph bookkeeping.
    TextLayoutCacheEntry entry;
    entry.key = {text, style, max_width, options};
    entry.layout = layout;
    entry.metrics = LayoutMetrics(layout);
    entry.bytes = ParagraphCacheCost(text);
    // ParagraphCacheCost() marks oversized paragraphs with a cost above the
    // shared budget; hand those to the caller as an owning handle so their
    // memory is released after this measure or paint instead of pinning the
    // layout outside the budget, and skip eviction so one oversized entry
    // cannot displace the entire reusable working set.
    if (entry.bytes > paragraph_cache_budget) {
      return ScopedTextLayout::Owning(owned_layout.release(), entry.metrics);
    }
    while (!text_layouts.empty() &&
           (text_layout_bytes + entry.bytes > paragraph_cache_budget ||
               text_layouts.size() >= kMaxTextLayouts)) {
      text_layout_bytes -= text_layouts.front().bytes;
      if (text_layouts.front().layout != nullptr) {
        g_object_unref(text_layouts.front().layout);
      }
      text_layouts.erase(text_layouts.begin());
    }
    text_layouts.push_back(std::move(entry));
    text_layout_bytes += text_layouts.back().bytes;
    owned_layout.release();
    return ScopedTextLayout::Cached(text_layouts.back());
  }

  PangoContext* context = nullptr;
  std::unordered_map<std::uint64_t, RetainedNode> retained;
  float raster_scale = 0;
  guint raster_font_serial = 0;
  std::vector<CachedImage> images;
  std::vector<CachedExternalTexture> external_textures;
  LinuxBackdrop backdrop;
  std::vector<ShadowMaskEntry> shadow_masks;
  std::vector<PathShadowMaskEntry> path_shadow_masks;
  std::array<cairo_surface_t*, 4> snapshot_surfaces{};
  std::vector<unsigned char> blur_scratch;
  std::vector<TextLayoutCacheEntry> text_layouts;
  std::list<CachedTextRun> text_runs;
  std::vector<std::pair<Font, FontMetrics>> font_metrics;
  guint font_map_serial = 0;
  std::uint64_t shadow_mask_bytes = 0;
  std::uint64_t path_shadow_mask_bytes = 0;
  std::uint64_t image_cache_bytes = 0;
  std::uint64_t text_layout_bytes = 0;
  static constexpr std::uint64_t kImageCacheBudget = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxImages = 64;
  static constexpr std::uint64_t kShadowMaskBudget = 32 * 1024 * 1024;
  static constexpr std::uint64_t kPathShadowMaskBudget = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxShadowMasks = 64;
  static constexpr std::size_t kMaxPathShadowMasks = 32;
  static constexpr std::size_t kMaxTextLayouts = 128;
  static constexpr std::size_t kMaxTextRuns = 128;
  static constexpr std::size_t kMaxTextRunBytes = 512;
  static constexpr std::size_t kMaxFontMetrics = 64;
};

namespace {

template <class Command>
concept CairoPaintCommand = std::same_as<Command, DrawRectCommand> || std::same_as<Command, DrawTextCommand> ||
                            std::same_as<Command, DrawTextRunsCommand> || std::same_as<Command, DrawImageCommand> ||
                            std::same_as<Command, DrawCircleCommand> || std::same_as<Command, DrawLineCommand> ||
                            std::same_as<Command, DrawArcCommand> || std::same_as<Command, DrawBorderCommand> ||
                            std::same_as<Command, DrawShadowCommand> || std::same_as<Command, FillPathCommand> ||
                            std::same_as<Command, StrokePathCommand> || std::same_as<Command, DrawPathShadowCommand>;

class CairoCommandPainter final {
public:
  CairoCommandPainter(LinuxRenderer::Impl& impl, cairo_t* context) : impl_(impl), context_(context) {
    double horizontal_x = 1.0;
    double horizontal_y = 0.0;
    double vertical_x = 0.0;
    double vertical_y = 1.0;
    cairo_user_to_device_distance(context_, &horizontal_x, &horizontal_y);
    cairo_user_to_device_distance(context_, &vertical_x, &vertical_y);
    device_scale_ = static_cast<float>(std::max(
        std::hypot(horizontal_x, horizontal_y),
        std::hypot(vertical_x, vertical_y)
    ));
    device_scale_ = std::max(device_scale_, 0.001F);
  }

  template <CairoPaintCommand Command> void Draw(const Command& command) {
    DrawCommand(command);
  }

  void Draw(const DrawTextCommand& command, const TextLayoutBackend* prepared) {
    DrawCommand(command, dynamic_cast<const PangoTextLayout*>(prepared));
  }

private:
  int MaskDimension(float length) const noexcept {
    const double pixels = std::ceil(static_cast<double>(length) * device_scale_);
    if (!std::isfinite(pixels) || pixels <= 0.0 || pixels > std::numeric_limits<int>::max()) {
      return 0;
    }
    return std::max(1, static_cast<int>(pixels));
  }

  static void AddStops(cairo_pattern_t* pattern, const std::vector<GradientStop>& stops) {
    for (const GradientStop& stop : stops) {
      cairo_pattern_add_color_stop_rgba(
          pattern, stop.offset, stop.color.red, stop.color.green, stop.color.blue, stop.color.alpha
      );
    }
    cairo_pattern_set_extend(pattern, CAIRO_EXTEND_PAD);
  }

  template <class Gradient>
  static void ApplyGradientTransform(cairo_pattern_t* pattern, Rect rect, const Gradient& gradient) {
    const Transform2D transform = ResolveGradientTransform(rect, gradient);
    cairo_matrix_t matrix{};
    cairo_matrix_init(&matrix, transform.m11, transform.m12, transform.m21, transform.m22, transform.translate_x,
                      transform.translate_y);
    HUXERUI_DISCARD(cairo_matrix_invert(&matrix));
    cairo_pattern_set_matrix(pattern, &matrix);
  }

  void ApplyBrush(Rect bounds, const Brush& brush) {
    std::visit(
        [this, bounds](const auto& value) {
          using Value = std::decay_t<decltype(value)>;
          if constexpr (std::same_as<Value, Color>) {
            SetSourceColor(context_, value);
          } else {
            cairo_pattern_t* pattern = nullptr;
            if constexpr (std::same_as<Value, LinearGradient>) {
              pattern = cairo_pattern_create_linear(value.start.x, value.start.y, value.end.x, value.end.y);
            } else {
              pattern = cairo_pattern_create_radial(value.center.x, value.center.y, 0.0, value.center.x,
                                                    value.center.y, value.radius.width);
            }
            AddStops(pattern, value.stops);
            ApplyGradientTransform(pattern, bounds, value);
            cairo_set_source(context_, pattern);
            cairo_pattern_destroy(pattern);
          }
        },
        brush.Get()
    );
  }

  void DrawCommand(const DrawRectCommand& command) {
    if (command.rect.IsEmpty()) {
      return;
    }
    ApplyBrush(command.rect, command.brush);
    cairo_new_path(context_);
    AddRoundedRect(context_, command.rect, command.corner_radii);
    cairo_fill(context_);
  }

  void DrawCommand(const DrawTextCommand& command, const PangoTextLayout* prepared) {
    if (command.text.PlainText().empty() || command.rect.IsEmpty()) {
      return;
    }
    auto shaped = prepared ? LinuxRenderer::Impl::ScopedTextLayout{}
                           : impl_.TextLayoutFor(command.text, command.style, command.rect.width, command.options);
    PangoLayout* layout = prepared ? prepared->Layout() : shaped.layout();
    PangoRectangle logical{};
    pango_layout_get_extents(layout, nullptr, &logical);
    if (!prepared && command.options.wrap == TextWrap::NoWrap && PangoUnits(logical.width) < command.rect.width) {
      pango_layout_set_width(layout, static_cast<int>(std::ceil(command.rect.width * PANGO_SCALE)));
    }
    const float remaining_height = std::max(0.0F, command.rect.height - PangoUnits(logical.height));
    float vertical_offset = 0.0F;
    if (command.options.vertical_align == TextVerticalAlign::Center) {
      vertical_offset = remaining_height * 0.5F;
    } else if (command.options.vertical_align == TextVerticalAlign::Bottom) {
      vertical_offset = remaining_height;
    }
    const float origin_x = command.rect.x + command.paragraph_offset.x;
    const float origin_y = command.rect.y + vertical_offset + command.paragraph_offset.y;
    cairo_save(context_);
    cairo_new_path(context_);
    cairo_rectangle(context_, command.rect.x, command.rect.y, command.rect.width, command.rect.height);
    cairo_clip(context_);
    const bool has_background = std::ranges::any_of(command.text.StyleRanges(), [](const auto& item) {
      return item.style.background && item.style.background->IsVisible();
    });
    if (has_background) {
      const auto runs = ResolveTextRuns(command.text, command.style);
      PangoLayoutIter* iterator = pango_layout_get_iter(layout);
      if (iterator != nullptr) {
        do {
          PangoLayoutLine* line = pango_layout_iter_get_line_readonly(iterator);
          if (line == nullptr || line->length <= 0) {
            continue;
          }
          const auto line_start = static_cast<std::size_t>(line->start_index);
          const auto line_end = line_start + static_cast<std::size_t>(line->length);
          const float line_baseline = origin_y + PangoUnits(pango_layout_iter_get_baseline(iterator));
          for (std::size_t index = 0; index < runs.size();) {
            if (!runs[index].background.IsVisible()) {
              ++index;
              continue;
            }
            const TextSpanBackground& bg = runs[index].background;
            std::size_t group_end = index + 1;
            while (group_end < runs.size() && runs[group_end].background == bg) {
              ++group_end;
            }
            const std::size_t seg_start = std::max(runs[index].byte_start, line_start);
            const std::size_t seg_end = std::min(runs[group_end - 1].byte_end, line_end);
            if (seg_start < seg_end) {
              float max_ascent = 0.0F;
              float max_descent = 0.0F;
              for (std::size_t member = index; member < group_end; ++member) {
                if (runs[member].byte_end <= seg_start || runs[member].byte_start >= seg_end) {
                  continue;
                }
                if (runs[member].inline_object) {
                  max_ascent = std::max(max_ascent, runs[member].inline_object->ascent);
                  max_descent = std::max(max_descent, runs[member].inline_object->descent);
                } else {
                  const FontMetrics fm = impl_.Metrics(runs[member].style.font);
                  max_ascent = std::max(max_ascent, fm.ascent);
                  max_descent = std::max(max_descent, fm.descent);
                }
              }
              int* x_ranges = nullptr;
              int range_count = 0;
              pango_layout_line_get_x_ranges(
                  line, static_cast<int>(seg_start), static_cast<int>(seg_end), &x_ranges, &range_count);
              std::vector<std::pair<float, float>> intervals;
              intervals.reserve(static_cast<std::size_t>(range_count));
              for (int range_index = 0; range_index < range_count; ++range_index) {
                const int first_x = x_ranges[range_index * 2];
                const int last_x = x_ranges[range_index * 2 + 1];
                if (first_x != last_x) {
                  intervals.emplace_back(
                      origin_x + PangoUnits(std::min(first_x, last_x)),
                      origin_x + PangoUnits(std::max(first_x, last_x))
                  );
                }
              }
              g_free(x_ranges);
              std::ranges::sort(intervals, {}, &std::pair<float, float>::first);
              std::vector<std::pair<float, float>> merged;
              for (const auto& interval : intervals) {
                if (!merged.empty() && interval.first <= merged.back().second + 0.5F) {
                  merged.back().second = std::max(merged.back().second, interval.second);
                } else {
                  merged.push_back(interval);
                }
              }
              for (const auto& [frag_left, frag_right] : merged) {
                const Rect box{
                    frag_left - bg.outset.left,
                    line_baseline - max_ascent - bg.outset.top,
                    (frag_right - frag_left) + bg.outset.Horizontal(),
                    (max_ascent + max_descent) + bg.outset.Vertical(),
                };
                if (box.IsEmpty()) {
                  continue;
                }
                const float radius = std::min(bg.corner_radius, std::min(box.width, box.height) * 0.5F);
                if (bg.color.alpha > 0.0F) {
                  SetSourceColor(context_, bg.color);
                  cairo_new_path(context_);
                  AddRoundedRect(context_, box, CornerRadii{radius});
                  cairo_fill(context_);
                }
                if (bg.border_color.alpha > 0.0F && bg.border_width > 0.0F) {
                  const float stroke = std::min(bg.border_width, std::min(box.width, box.height));
                  const float inset = stroke * 0.5F;
                  const Rect stroke_box{
                      box.x + inset,
                      box.y + inset,
                      std::max(0.0F, box.width - stroke),
                      std::max(0.0F, box.height - stroke),
                  };
                  const float stroke_radius = std::max(0.0F, radius - inset);
                  SetSourceColor(context_, bg.border_color);
                  cairo_set_line_width(context_, stroke);
                  cairo_set_dash(context_, nullptr, 0, 0.0);
                  cairo_new_path(context_);
                  AddRoundedRect(context_, stroke_box, CornerRadii{stroke_radius});
                  cairo_stroke(context_);
                }
              }
            }
            index = group_end;
          }
        } while (pango_layout_iter_next_line(iterator));
        pango_layout_iter_free(iterator);
      }
    }
    SetSourceColor(context_, command.style.foreground);
    cairo_move_to(context_, origin_x, origin_y);
    pango_cairo_show_layout(context_, layout);
    cairo_restore(context_);
    // Cached layouts stay owned by the text layout cache; oversized layouts are
    // released when the handle above leaves scope, so nothing is unref'd here.
  }

  void DrawCommand(const DrawTextRunsCommand& command) {
    for (const TextRun& run : command.runs) {
      if (run.text.empty() || run.bounds.IsEmpty() || run.style.foreground.alpha <= 0.0F) {
        continue;
      }
      const auto layout = impl_.TextRunFor(run.text, run.style, run.shaping);
      SetSourceColor(context_, run.style.foreground);
      const float baseline = PangoUnits(pango_layout_get_baseline(layout.get()));
      cairo_move_to(context_, run.baseline_origin.x, run.baseline_origin.y - baseline);
      pango_cairo_show_layout(context_, layout.get());
    }
  }

  void DrawCommand(const DrawImageCommand& command) {
    if (command.destination.IsEmpty() || command.source.IsEmpty() || command.opacity <= 0.0F) {
      return;
    }
    cairo_surface_t* surface = impl_.ImageSurfaceFor(command.image);
    if (!surface) {
      return;
    }
    cairo_save(context_);
    cairo_new_path(context_);
    cairo_rectangle(
        context_, command.destination.x, command.destination.y, command.destination.width, command.destination.height
    );
    cairo_clip(context_);
    const float image_scale = RasterImageScale(command.image);
    const double scale_x = command.destination.width / (command.source.width * image_scale);
    const double scale_y = command.destination.height / (command.source.height * image_scale);
    cairo_translate(context_, command.destination.x, command.destination.y);
    cairo_scale(context_, scale_x, scale_y);
    cairo_set_source_surface(context_, surface, -command.source.x * image_scale, -command.source.y * image_scale);
    cairo_pattern_set_filter(
        cairo_get_source(context_),
        command.sampling == ImageSampling::Nearest ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_BILINEAR
    );
    cairo_paint_with_alpha(context_, std::clamp(command.opacity, 0.0F, 1.0F));
    cairo_restore(context_);
  }

  void DrawCommand(const DrawCircleCommand& command) {
    if (command.radius <= 0.0F || command.color.alpha <= 0.0F) {
      return;
    }
    SetSourceColor(context_, command.color);
    cairo_new_path(context_);
    cairo_arc(context_, command.center.x, command.center.y, command.radius, 0.0, kTau);
    cairo_fill(context_);
  }

  void DrawCommand(const DrawLineCommand& command) {
    if (command.start == command.end || command.style.width <= 0.0F || command.color.alpha <= 0.0F) {
      return;
    }
    SetSourceColor(context_, command.color);
    ApplyStrokeStyle(context_, command.style);
    cairo_new_path(context_);
    cairo_move_to(context_, command.start.x, command.start.y);
    cairo_line_to(context_, command.end.x, command.end.y);
    cairo_stroke(context_);
  }

  void DrawCommand(const DrawArcCommand& command) {
    if (command.radius <= 0.0F || command.style.width <= 0.0F || command.color.alpha <= 0.0F ||
        !std::isfinite(command.start_angle) || !std::isfinite(command.sweep_angle) || command.sweep_angle == 0.0F) {
      return;
    }
    SetSourceColor(context_, command.color);
    ApplyStrokeStyle(context_, command.style);
    cairo_new_path(context_);
    if (std::abs(command.sweep_angle) >= kTau - 0.0001) {
      const double end_angle = command.start_angle + std::copysign(kTau, command.sweep_angle);
      if (command.sweep_angle > 0.0F) {
        cairo_arc(context_, command.center.x, command.center.y, command.radius, command.start_angle, end_angle);
      } else {
        cairo_arc_negative(
            context_, command.center.x, command.center.y, command.radius, command.start_angle, end_angle
        );
      }
      cairo_close_path(context_);
    } else if (command.sweep_angle > 0.0F) {
      cairo_arc(
          context_, command.center.x, command.center.y, command.radius, command.start_angle,
          command.start_angle + command.sweep_angle
      );
    } else {
      cairo_arc_negative(
          context_, command.center.x, command.center.y, command.radius, command.start_angle,
          command.start_angle + command.sweep_angle
      );
    }
    cairo_stroke(context_);
  }

  void DrawCommand(const DrawBorderCommand& command) {
    if (command.rect.IsEmpty() || command.style.width <= 0.0F || command.color.alpha <= 0.0F) {
      return;
    }
    if (!command.corner_radii.IsUniform() || !command.style.dash_pattern.empty() ||
        command.style.join != StrokeJoin::Miter || command.style.miter_limit != 4.0F) {
      DrawCommand(StrokePathCommand{
          CreateBorderStrokePath(command.rect, command.corner_radii, command.style.width),
          command.color,
          command.rect,
          command.style,
      });
      return;
    }
    const float inset = command.style.width * 0.5F;
    const Rect inner{
        command.rect.x + inset,
        command.rect.y + inset,
        std::max(0.0F, command.rect.width - command.style.width),
        std::max(0.0F, command.rect.height - command.style.width),
    };
    SetSourceColor(context_, command.color);
    ApplyStrokeStyle(context_, command.style);
    cairo_new_path(context_);
    AddRoundedRect(context_, inner, std::max(0.0F, command.corner_radii.top_left - inset));
    cairo_stroke(context_);
  }

  void DrawCommand(const DrawShadowCommand& command) {
    const ResolvedShadow resolved = ResolveShadow(command);
    if (resolved.IsEmpty() || command.color.alpha <= 0.0F) {
      return;
    }

    const int width = MaskDimension(resolved.bounds.width);
    const int height = MaskDimension(resolved.bounds.height);
    if (width == 0 || height == 0) {
      return;
    }
    cairo_save(context_);
    cairo_new_path(context_);
    cairo_rectangle(context_, resolved.bounds.x, resolved.bounds.y, width / device_scale_, height / device_scale_);
    AddRoundedRect(context_, command.rect, command.corner_radii);
    cairo_set_fill_rule(context_, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_clip(context_);
    if (command.blur_radius <= 0.0F) {
      DrawCommand(DrawRectCommand{resolved.caster, command.color, resolved.corner_radii});
    } else if (auto* mask = BlurredRectMaskFor(resolved, command.blur_radius, width, height)) {
      DrawShadowMask(mask, resolved.bounds, command.color);
    }
    cairo_restore(context_);
  }

  void DrawCommand(const FillPathCommand& command) {
    if (command.path.IsEmpty()) {
      return;
    }
    ApplyBrush(command.brush_bounds, command.brush);
    AppendPath(context_, command.path);
    cairo_set_fill_rule(
        context_, command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING
    );
    cairo_fill(context_);
  }

  void DrawCommand(const StrokePathCommand& command) {
    if (command.path.IsEmpty() || command.style.width <= 0.0F) {
      return;
    }
    ApplyBrush(command.brush_bounds, command.brush);
    AppendPath(context_, command.path);
    ApplyStrokeStyle(context_, command.style);
    cairo_stroke(context_);
  }

  void DrawCommand(const DrawPathShadowCommand& command) {
    if (command.path.IsEmpty() || command.color.alpha <= 0.0F) {
      return;
    }
    const Rect bounds = ShadowBounds(command);
    const int width = MaskDimension(bounds.width);
    const int height = MaskDimension(bounds.height);
    if (width == 0 || height == 0) {
      return;
    }
    if (auto* mask = PathShadowMaskFor(command, bounds, width, height)) {
      cairo_save(context_);
      DrawShadowMask(mask, bounds, command.color);
      cairo_restore(context_);
    }
  }

  void DrawShadowMask(cairo_surface_t* mask, Rect bounds, Color color) {
    SetSourceColor(context_, color);
    cairo_translate(context_, bounds.x, bounds.y);
    cairo_scale(context_, 1.0 / device_scale_, 1.0 / device_scale_);
    cairo_mask_surface(context_, mask, 0.0, 0.0);
  }

  cairo_surface_t*
  BlurredRectMaskFor(const ResolvedShadow& shadow, float blur_radius, int width, int height) {
    const LinuxRenderer::Impl::ShadowMaskKey key{
        shadow.caster.width,
        shadow.caster.height,
        shadow.corner_radii,
        blur_radius,
        device_scale_,
    };
    const auto cached = std::find_if(
        impl_.shadow_masks.begin(),
        impl_.shadow_masks.end(),
        [&key](const LinuxRenderer::Impl::ShadowMaskEntry& entry) { return entry.key == key; }
    );
    if (cached != impl_.shadow_masks.end()) {
      std::rotate(cached, cached + 1, impl_.shadow_masks.end());
      return impl_.shadow_masks.back().surface;
    }

    CairoSurfaceHandle mask{cairo_image_surface_create(CAIRO_FORMAT_A8, width, height)};
    if (cairo_surface_status(mask.surface) != CAIRO_STATUS_SUCCESS) {
      return nullptr;
    }
    cairo_t* mask_context = cairo_create(mask.surface);
    cairo_scale(mask_context, device_scale_, device_scale_);
    cairo_translate(mask_context, blur_radius - shadow.caster.x, blur_radius - shadow.caster.y);
    cairo_set_source_rgb(mask_context, 1.0, 1.0, 1.0);
    AddRoundedRect(mask_context, shadow.caster, shadow.corner_radii);
    cairo_fill(mask_context);
    cairo_destroy(mask_context);

    const int radius = std::max(1, static_cast<int>(std::ceil(blur_radius * device_scale_ * 0.57735F)));
    cairo_surface_t* blurred = BoxBlurMask(mask.surface, radius);
    if (blurred == nullptr) {
      return nullptr;
    }
    const std::uint64_t bytes =
        static_cast<std::uint64_t>(cairo_image_surface_get_stride(blurred)) * static_cast<std::uint64_t>(height);
    while (!impl_.shadow_masks.empty() &&
           (impl_.shadow_masks.size() >= LinuxRenderer::Impl::kMaxShadowMasks ||
            impl_.shadow_mask_bytes + bytes > LinuxRenderer::Impl::kShadowMaskBudget)) {
      impl_.shadow_mask_bytes -= impl_.shadow_masks.front().bytes;
      cairo_surface_destroy(impl_.shadow_masks.front().surface);
      impl_.shadow_masks.erase(impl_.shadow_masks.begin());
    }
    impl_.shadow_masks.push_back({key, blurred, bytes});
    impl_.shadow_mask_bytes += bytes;
    return blurred;
  }

  cairo_surface_t* PathShadowMaskFor(const DrawPathShadowCommand& command, Rect bounds, int width, int height) {
    const LinuxRenderer::Impl::PathShadowMaskKey key{
        command.path,
        command.excluded_path,
        command.offset,
        command.fill_rule,
        command.blur_radius,
        device_scale_,
    };
    const auto cached = std::find_if(
        impl_.path_shadow_masks.begin(),
        impl_.path_shadow_masks.end(),
        [&key](const LinuxRenderer::Impl::PathShadowMaskEntry& entry) { return entry.key == key; }
    );
    if (cached != impl_.path_shadow_masks.end()) {
      std::rotate(cached, cached + 1, impl_.path_shadow_masks.end());
      return impl_.path_shadow_masks.back().surface;
    }

    CairoSurfaceHandle mask{cairo_image_surface_create(CAIRO_FORMAT_A8, width, height)};
    if (cairo_surface_status(mask.surface) != CAIRO_STATUS_SUCCESS) {
      return nullptr;
    }
    cairo_t* mask_context = cairo_create(mask.surface);
    cairo_scale(mask_context, device_scale_, device_scale_);
    cairo_translate(mask_context, command.offset.x - bounds.x, command.offset.y - bounds.y);
    cairo_set_source_rgb(mask_context, 1.0, 1.0, 1.0);
    AppendPath(mask_context, command.path);
    cairo_set_fill_rule(
        mask_context,
        command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING
    );
    cairo_fill(mask_context);
    cairo_destroy(mask_context);

    const int radius = static_cast<int>(std::ceil(command.blur_radius * device_scale_ * 0.57735F));
    cairo_surface_t* blurred = radius > 0 ? BoxBlurMask(mask.surface, radius) : cairo_surface_reference(mask.surface);
    if (blurred == nullptr) {
      return nullptr;
    }
    // Clear the original silhouette in the cached mask. An even-odd inverse clip would change winding fills.
    cairo_t* clear_context = cairo_create(blurred);
    cairo_scale(clear_context, device_scale_, device_scale_);
    cairo_translate(clear_context, -bounds.x, -bounds.y);
    cairo_set_operator(clear_context, CAIRO_OPERATOR_CLEAR);
    AppendPath(clear_context, command.excluded_path ? *command.excluded_path : command.path);
    cairo_set_fill_rule(
        clear_context, command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING
    );
    cairo_fill(clear_context);
    cairo_destroy(clear_context);
    const std::uint64_t bytes =
        static_cast<std::uint64_t>(cairo_image_surface_get_stride(blurred)) * static_cast<std::uint64_t>(height);
    while (!impl_.path_shadow_masks.empty() &&
           (impl_.path_shadow_masks.size() >= LinuxRenderer::Impl::kMaxPathShadowMasks ||
            impl_.path_shadow_mask_bytes + bytes > LinuxRenderer::Impl::kPathShadowMaskBudget)) {
      impl_.path_shadow_mask_bytes -= impl_.path_shadow_masks.front().bytes;
      cairo_surface_destroy(impl_.path_shadow_masks.front().surface);
      impl_.path_shadow_masks.erase(impl_.path_shadow_masks.begin());
    }
    impl_.path_shadow_masks.push_back({key, blurred, bytes});
    impl_.path_shadow_mask_bytes += bytes;
    return blurred;
  }

  cairo_surface_t* BoxBlurMask(cairo_surface_t* mask, int radius) {
    cairo_surface_flush(mask);
    const int width = cairo_image_surface_get_width(mask);
    const int height = cairo_image_surface_get_height(mask);
    const unsigned char* source = cairo_image_surface_get_data(mask);
    const int source_stride = cairo_image_surface_get_stride(mask);
    impl_.blur_scratch.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const int window = radius * 2 + 1;
    for (int y = 0; y < height; ++y) {
      int sum = 0;
      for (int x = -radius; x <= radius; ++x) {
        sum += source[y * source_stride + std::clamp(x, 0, width - 1)];
      }
      for (int x = 0; x < width; ++x) {
        impl_.blur_scratch[static_cast<std::size_t>(y) * width + x] = static_cast<unsigned char>(sum / window);
        sum += source[y * source_stride + std::clamp(x + radius + 1, 0, width - 1)] -
               source[y * source_stride + std::clamp(x - radius, 0, width - 1)];
      }
    }
    cairo_surface_t* result = cairo_image_surface_create(CAIRO_FORMAT_A8, width, height);
    if (cairo_surface_status(result) != CAIRO_STATUS_SUCCESS) {
      cairo_surface_destroy(result);
      return nullptr;
    }
    unsigned char* destination = cairo_image_surface_get_data(result);
    const int destination_stride = cairo_image_surface_get_stride(result);
    for (int x = 0; x < width; ++x) {
      int sum = 0;
      for (int y = -radius; y <= radius; ++y) {
        sum += impl_.blur_scratch[static_cast<std::size_t>(std::clamp(y, 0, height - 1)) * width + x];
      }
      for (int y = 0; y < height; ++y) {
        destination[y * destination_stride + x] = static_cast<unsigned char>(sum / window);
        sum += impl_.blur_scratch[static_cast<std::size_t>(std::clamp(y + radius + 1, 0, height - 1)) * width + x] -
               impl_.blur_scratch[static_cast<std::size_t>(std::clamp(y - radius, 0, height - 1)) * width + x];
      }
    }
    cairo_surface_mark_dirty(result);
    return result;
  }

  LinuxRenderer::Impl& impl_;
  cairo_t* context_;
  float device_scale_ = 1.0F;
};

graphene_rect_t GrapheneRect(Rect rect) noexcept {
  graphene_rect_t result;
  graphene_rect_init(&result, rect.x, rect.y, rect.width, rect.height);
  return result;
}

Rect ExpandRect(Rect rect, float amount) noexcept {
  return {
      rect.x - amount,
      rect.y - amount,
      rect.width + amount * 2.0F,
      rect.height + amount * 2.0F,
  };
}

Rect UnionRect(Rect first, Rect second) noexcept {
  if (first.IsEmpty()) {
    return second;
  }
  if (second.IsEmpty()) {
    return first;
  }
  const float left = std::min(first.x, second.x);
  const float top = std::min(first.y, second.y);
  const float right = std::max(first.x + first.width, second.x + second.width);
  const float bottom = std::max(first.y + first.height, second.y + second.height);
  return {left, top, right - left, bottom - top};
}

template <CairoPaintCommand Command> Rect CairoCommandBounds(const Command& command) noexcept {
  if constexpr (std::same_as<Command, DrawRectCommand>) {
    return command.rect;
  } else if constexpr (std::same_as<Command, DrawTextCommand>) {
    return command.rect;
  } else if constexpr (std::same_as<Command, DrawTextRunsCommand>) {
    Rect result;
    for (const TextRun& run : command.runs) {
      result = UnionRect(result, run.bounds);
    }
    return result;
  } else if constexpr (std::same_as<Command, DrawImageCommand>) {
    return command.destination;
  } else if constexpr (std::same_as<Command, DrawCircleCommand>) {
    return {
        command.center.x - command.radius,
        command.center.y - command.radius,
        command.radius * 2.0F,
        command.radius * 2.0F
    };
  } else if constexpr (std::same_as<Command, DrawLineCommand>) {
    const float amount = command.style.width;
    return ExpandRect(
        {std::min(command.start.x, command.end.x),
         std::min(command.start.y, command.end.y),
         std::abs(command.end.x - command.start.x),
         std::abs(command.end.y - command.start.y)},
        amount
    );
  } else if constexpr (std::same_as<Command, DrawArcCommand>) {
    return ExpandRect(
        {command.center.x - command.radius,
         command.center.y - command.radius,
         command.radius * 2.0F,
         command.radius * 2.0F},
        command.style.width
    );
  } else if constexpr (std::same_as<Command, DrawBorderCommand>) {
    return command.rect;
  } else if constexpr (std::same_as<Command, DrawShadowCommand>) {
    return ResolveShadow(command).bounds;
  } else if constexpr (std::same_as<Command, FillPathCommand>) {
    return command.path.Bounds();
  } else if constexpr (std::same_as<Command, StrokePathCommand>) {
    return ExpandRect(command.path.Bounds(), command.style.width * std::max(1.0F, command.style.miter_limit));
  } else {
    static_assert(std::same_as<Command, DrawPathShadowCommand>);
    return ShadowBounds(command);
  }
}

void ApplySnapshotTransform(GtkSnapshot* snapshot, const Transform2D& transform) {
  if (transform.IsIdentity()) {
    return;
  }
  graphene_matrix_t matrix;
  graphene_matrix_init_from_2d(
      &matrix,
      transform.m11,
      transform.m12,
      transform.m21,
      transform.m22,
      transform.translate_x,
      transform.translate_y
  );
  gtk_snapshot_transform_matrix(snapshot, &matrix);
}

GskPath* CreateGskPath(const Path& path) {
  GskPathBuilder* builder = gsk_path_builder_new();
  for (const PathElement& element : InternalAccess::Elements(path)) {
    switch (element.verb) {
    case PathVerb::MoveTo:
      gsk_path_builder_move_to(builder, element.points[0].x, element.points[0].y);
      break;
    case PathVerb::LineTo:
      gsk_path_builder_line_to(builder, element.points[0].x, element.points[0].y);
      break;
    case PathVerb::QuadraticTo:
      gsk_path_builder_quad_to(
          builder,
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y
      );
      break;
    case PathVerb::CubicTo:
      gsk_path_builder_cubic_to(
          builder,
          element.points[0].x,
          element.points[0].y,
          element.points[1].x,
          element.points[1].y,
          element.points[2].x,
          element.points[2].y
      );
      break;
    case PathVerb::Close:
      gsk_path_builder_close(builder);
      break;
    }
  }
  return gsk_path_builder_free_to_path(builder);
}

struct RasterRange {
  std::size_t first;
  std::size_t end;
};

std::vector<RasterRange> SnapshotTextureRanges(const RenderNode& root, std::vector<std::size_t>& backdrops) {
  std::vector<RasterRange> ranges;
  std::size_t cursor = 0;
  const auto visit = [&](auto&& self, const RenderNode& node, bool* group_texture) -> void {
    if (!node.visible || node.opacity <= 0.0F) return;
    const std::size_t first = cursor;
    const bool starts_group = group_texture == nullptr && node.opacity < 1.0F;
    bool contains_texture = false;
    if (starts_group) group_texture = &contains_texture;
    const auto visit_drawing = [&](const Drawing& paint) {
      for (const auto& command : paint.Commands()) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
        if (std::holds_alternative<DrawExternalTextureCommand>(command)) {
          if (group_texture) *group_texture = true;
          else ranges.push_back({cursor, cursor + 1});
        } else if (std::holds_alternative<DrawBackdropCommand>(command)) {
          backdrops.push_back(cursor);
        }
        ++cursor;
      }
    };
    visit_drawing(node.content);
    for (const auto* child : node.children) {
      if (child) self(self, *child, group_texture);
    }
    visit_drawing(node.foreground);
    // GTK composites an opacity group once, including textures and paint that overlap within it.
    if (starts_group && contains_texture) ranges.push_back({first, cursor});
  };
  visit(visit, root, nullptr);
  return ranges;
}

// Only ranges with a readable backdrop need Cairo image storage. GTK composes the intervening textures and widgets.
class BackdropScenePainter {
public:
  BackdropScenePainter(LinuxRenderer::Impl& impl, cairo_t* context, RasterRange range, float scale,
                       const std::vector<BackdropBatch>& batches)
      : impl_(impl), context_(context), range_(range), scale_(scale), batches_(batches), painter_(impl, context) {}

  void DrawNode(const RenderNode& node) {
    if (!node.visible || node.opacity <= 0.0F || cursor_ >= range_.end) return;
    cairo_save(context_);
    cairo_translate(context_, node.offset.x, node.offset.y);
    Transform(node.transform);
    const bool isolated = node.opacity < 1.0F;
    Rect sample;
    if (isolated) {
      sample = BackdropGroupBounds(node, std::span{batches_}.subspan(batch_), scale_);
      auto* parent = cairo_get_group_target(context_);
      cairo_push_group(context_);
      if (!sample.IsEmpty()) {
        cairo_save(context_);
        cairo_identity_matrix(context_);
        cairo_set_source_surface(context_, parent, 0, 0);
        cairo_rectangle(context_, sample.x, sample.y, sample.width, sample.height);
        cairo_fill(context_);
        cairo_restore(context_);
      }
    }
    ReplayDrawing(node.content);
    cairo_save(context_);
    for (const auto& clip : node.child_clips) {
      std::visit([this](const auto& value) { Clip(value); }, clip);
    }
    Transform(node.children_transform);
    for (const auto* child : node.children) {
      if (child) DrawNode(*child);
    }
    cairo_restore(context_);
    ReplayDrawing(node.foreground);
    if (isolated) {
      cairo_pop_group_to_source(context_);
      if (!sample.IsEmpty()) {
        cairo_identity_matrix(context_);
        cairo_save(context_);
        cairo_rectangle(context_, sample.x, sample.y, sample.width, sample.height);
        cairo_clip(context_);
        // SOURCE with a constant mask interpolates the inherited region, including its alpha.
        cairo_set_operator(context_, CAIRO_OPERATOR_SOURCE);
        cairo_paint_with_alpha(context_, node.opacity);
        cairo_restore(context_);
        double left, top, right, bottom;
        cairo_clip_extents(context_, &left, &top, &right, &bottom);
        cairo_rectangle(context_, left, top, right - left, bottom - top);
        cairo_rectangle(context_, sample.x, sample.y, sample.width, sample.height);
        cairo_set_fill_rule(context_, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_clip(context_);
      }
      cairo_paint_with_alpha(context_, node.opacity);
    }
    cairo_restore(context_);
  }

private:
  void Transform(const Transform2D& value) {
    const cairo_matrix_t matrix{value.m11, value.m12, value.m21, value.m22, value.translate_x, value.translate_y};
    cairo_transform(context_, &matrix);
  }

  template<class ClipCommand> void Clip(const ClipCommand& command) {
    cairo_new_path(context_);
    if constexpr (std::same_as<ClipCommand, PushClipCommand>) {
      AddRoundedRect(context_, command.rect, command.corner_radii);
      cairo_set_fill_rule(context_, CAIRO_FILL_RULE_WINDING);
    } else {
      AppendPath(context_, command.path);
      cairo_set_fill_rule(context_, command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD
                                                                               : CAIRO_FILL_RULE_WINDING);
    }
    cairo_clip(context_);
  }

  void ReplayDrawing(const Drawing& drawing) {
    for (const PaintCommand& command : drawing.Commands()) {
      if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
      const auto index = cursor_++;
      const bool visible = index >= range_.first && index < range_.end;
      std::visit([&](const auto& value) {
        using Command = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Command, PushClipCommand> || std::same_as<Command, PushPathClipCommand>) {
          cairo_save(context_);
          Clip(value);
        } else if constexpr (std::same_as<Command, PushTransformCommand>) {
          cairo_save(context_);
          Transform(value.transform);
        } else if constexpr (std::same_as<Command, PopClipCommand> || std::same_as<Command, PopTransformCommand>) {
          cairo_restore(context_);
        } else if (visible) {
          if constexpr (std::same_as<Command, DrawBackdropCommand>) {
            DrawBackdrop(value, index);
          } else if constexpr (std::same_as<Command, DrawTextCommand>) {
            painter_.Draw(value, InternalAccess::TextLayoutForPaint(drawing, command));
          } else if constexpr (CairoPaintCommand<Command>) {
            painter_.Draw(value);
          }
        }
      }, command);
    }
  }

  void DrawBackdrop(const DrawBackdropCommand& command, std::size_t index) {
    if (batch_ >= batches_.size() || batches_[batch_][draw_].command_index != index) return;
    const auto& current = batches_[batch_];
    if (draw_ == 0) {
      cached_.surface = impl_.backdrop.Filter(cairo_get_group_target(context_),
          Transform2D{scale_, 0, 0, scale_, 0, 0}, current, origin_);
    }
    if (cached_.surface) {
      cairo_save(context_);
      AddRoundedRect(context_, command.rect, command.corner_radii);
      cairo_set_fill_rule(context_, CAIRO_FILL_RULE_WINDING);
      cairo_clip(context_);
      cairo_identity_matrix(context_);
      cairo_set_operator(context_, CAIRO_OPERATOR_SOURCE);
      cairo_set_source_surface(context_, cached_.surface, origin_.x, origin_.y);
      cairo_paint(context_);
      cairo_restore(context_);
    }
    if (++draw_ == current.size()) {
      if (cached_.surface) cairo_surface_destroy(cached_.surface);
      cached_.surface = nullptr;
      draw_ = 0;
      ++batch_;
    }
  }

  LinuxRenderer::Impl& impl_;
  cairo_t* context_;
  RasterRange range_;
  float scale_;
  const std::vector<BackdropBatch>& batches_;
  CairoCommandPainter painter_;

  // The filtered surface is shared by the current batch at its device-pixel origin.
  CairoSurfaceHandle cached_{nullptr};
  Point origin_;
  std::size_t cursor_ = 0;
  std::size_t batch_ = 0;
  std::size_t draw_ = 0;
};

GdkTexture* CreateSnapshotTexture(cairo_surface_t* image) {
  cairo_surface_flush(image);
  const int width = cairo_image_surface_get_width(image);
  const int height = cairo_image_surface_get_height(image);
  const int stride = cairo_image_surface_get_stride(image);
  // GTK can still read these immutable pixels after the painter or its cache has released the surface.
  GBytes* bytes = g_bytes_new_with_free_func(
      cairo_image_surface_get_data(image), std::size_t(stride) * height,
      [](void* surface) { cairo_surface_destroy(static_cast<cairo_surface_t*>(surface)); },
      cairo_surface_reference(image));
  GdkTexture* texture = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
  g_bytes_unref(bytes);
  return texture;
}

class SnapshotScenePainter final {
public:
  SnapshotScenePainter(LinuxRenderer::Impl& impl, GtkSnapshot* snapshot, const LinuxPlatformViews* platform_views,
                       Size viewport, float scale)
      : impl_(impl), snapshot_(snapshot), platform_views_(platform_views), scale_(scale) {
    const auto serial = pango_font_map_get_serial(pango_context_get_font_map(impl_.context));
    if (scale != impl_.raster_scale || serial != impl_.raster_font_serial) {
      impl_.retained.clear();
      impl_.raster_scale = scale;
      impl_.raster_font_serial = serial;
    }
    for (auto& [id, entry] : impl_.retained) entry.used = false;
    if (viewport.width > 0 && viewport.height > 0 && scale > 0 && std::isfinite(scale)) {
      // Split large containers so a local change cannot invalidate a whole page. Allow both
      // sides of a transition to rasterize in one snapshot, with room for one more screen of hits.
      max_area_ = viewport.width * viewport.height * kMaxGroupAreaFraction;
      const double screen_bytes = 4.0 * viewport.width * viewport.height * scale * scale;
      cache_budget_ = static_cast<std::size_t>(std::min<double>(kCacheViewports * screen_bytes, kMaxCacheBytes));
      raster_budget_ = static_cast<std::size_t>(std::min<double>(kRasterViewports * screen_bytes, cache_budget_));
    }
  }

  ~SnapshotScenePainter() {
    std::erase_if(impl_.retained, [](const auto& pair) { return !pair.second.used; });
  }

  void Draw(const RenderScene& scene, std::optional<RasterRange> range = std::nullopt) {
    range_ = range;
    cursor_ = 0;
    position_ = 0;
    if (scene.root && scene.root->visible && scene.root->opacity > 0) {
      if (groups_.empty()) Analyze(*scene.root, true);
      DrawNode(*scene.root);
    }
  }

private:
  using RetainedNode = LinuxRenderer::Impl::RetainedNode;

  static constexpr float kMaxGroupAreaFraction = 0.25F;
  static constexpr std::size_t kMinRasterDrawings = 4;
  static constexpr std::size_t kRasterViewports = 2;
  static constexpr std::size_t kCacheViewports = 3;
  static constexpr std::size_t kMaxCacheBytes = 32 * 1024 * 1024;

  struct Group {
    RetainedNode::Dependency dependency;
    Rect bounds;
    std::size_t end = 0;
    std::size_t commands = 0;
    std::size_t drawings = 0;
    bool independent = false;
    bool raster = false;
  };

  struct CairoBatch {
    const Drawing& drawing;
    std::vector<const PaintCommand*> commands;
    Rect bounds;
  };

  // A contiguous span of visible nodes describes a subtree for this snapshot only. A moving child,
  // a viewport or live platform content separates groups without excluding independent siblings.
  const Group& Analyze(const RenderNode& node, bool translation) {
    const auto index = groups_.size();
    groups_.emplace_back();
    Group group;
    group.dependency = {node.id, node.revision};
    const bool viewport = !node.child_clips.empty() || !node.children_transform.IsIdentity();
    group.independent = node.id != 0 && (node.children.empty() || !viewport);
    translation = translation && IsTranslation(node.transform);
    group.raster = translation;
    AnalyzeDrawing(group, node.content);
    AnalyzeDrawing(group, node.foreground);
    for (const auto* child : node.children) {
      if (!child || !child->visible || child->opacity <= 0) continue;
      const auto& nested = Analyze(*child, translation && IsTranslation(node.children_transform));
      if (!nested.independent || !child->transform.IsIdentity() || child->opacity != 1) group.independent = false;
      group.raster = group.raster && nested.raster;
      Rect bounds = nested.bounds;
      bounds.x += child->offset.x;
      bounds.y += child->offset.y;
      group.bounds = UnionRect(group.bounds, bounds);
      group.commands += nested.commands;
      group.drawings += nested.drawings;
    }
    group.end = groups_.size();
    groups_[index] = group;
    return groups_[index];
  }

  static void AnalyzeDrawing(Group& group, const Drawing& drawing) {
    if (drawing.Commands().empty()) return;
    ++group.drawings;
    group.commands += drawing.Commands().size();
    group.bounds = UnionRect(group.bounds, drawing.Bounds());
    if (drawing.HasExternalTextureCommands() || BackdropAccess::HasCommands(drawing)) group.independent = false;
    for (const auto& command : drawing.Commands()) {
      if (std::holds_alternative<PlacePlatformViewCommand>(command)) group.independent = false;
      // A cached texture would introduce a second linear sampling step for pixel art.
      const auto* image = std::get_if<DrawImageCommand>(&command);
      if (image && image->sampling == ImageSampling::Nearest) group.raster = false;
      if (std::holds_alternative<PushTransformCommand>(command)) group.raster = false;
    }
  }

  static bool IsTranslation(const Transform2D& transform) {
    return transform.m11 == 1 && transform.m22 == 1 && transform.m12 == 0 && transform.m21 == 0;
  }

  void DrawNode(const RenderNode& node) {
    const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
    if (!node.visible || opacity <= 0.0F || (range_ && cursor_ >= range_->end)) {
      return;
    }
    gtk_snapshot_save(snapshot_);
    graphene_point_t offset;
    graphene_point_init(&offset, node.offset.x, node.offset.y);
    gtk_snapshot_translate(snapshot_, &offset);
    ApplySnapshotTransform(snapshot_, node.transform);
    if (opacity < 1.0F) {
      gtk_snapshot_push_opacity(snapshot_, opacity);
    }
    const auto& group = groups_[position_++];
    if (!DrawRetained(node, group)) DrawLocal(node);
    if (opacity < 1.0F) {
      gtk_snapshot_pop(snapshot_);
    }
    gtk_snapshot_restore(snapshot_);
  }

  bool DrawRetained(const RenderNode& node, const Group& group) {
    if (recording_ || !group.independent || !group.drawings ||
        (group.bounds.width * group.bounds.height > max_area_ && !node.children.empty()) ||
        (range_ && (cursor_ < range_->first || cursor_ + group.commands > range_->end))) {
      return false;
    }

    auto& entry = impl_.retained[node.id];
    const auto descendants = std::span(groups_).subspan(position_, group.end - position_);
    // The root's placement and opacity are applied by DrawNode. Descendant changes do not
    // necessarily advance the root revision, so compare their identities and revisions in paint order.
    const bool reuse = entry.output && entry.content_revision == node.content.Revision() &&
        entry.foreground_revision == node.foreground.Revision() &&
        std::ranges::equal(entry.descendants, descendants, {}, {}, &Group::dependency) &&
        (!entry.bytes || (group.raster && entry.bytes <= cache_budget_));
    if (reuse) {
      position_ = group.end;
      if (range_) cursor_ += group.commands;
    } else {
      entry.content_revision = node.content.Revision();
      entry.foreground_revision = node.foreground.Revision();
      entry.descendants.clear();
      for (const auto& child : descendants) entry.descendants.push_back(child.dependency);
      std::unique_ptr<GtkSnapshot, decltype(&g_object_unref)> local(gtk_snapshot_new(), g_object_unref);
      auto* parent = std::exchange(snapshot_, local.get());
      recording_ = true;
      DrawLocal(node);
      recording_ = false;
      snapshot_ = parent;
      entry.output.reset(gtk_snapshot_free_to_node(local.release()));
      entry.bytes = 0;
    }
    if (!entry.output) return true;
    // Keep the current GSK recording when the raster budget is exhausted. A later snapshot
    // can promote it without replaying the original paint commands or requesting another frame.
    if (!entry.bytes && group.raster && group.drawings >= kMinRasterDrawings) RasterizeGroup(entry);
    entry.used = true;
    cache_budget_ -= entry.bytes;
    gtk_snapshot_append_node(snapshot_, entry.output.get());
    return true;
  }

  void RasterizeGroup(RetainedNode& entry) {
    graphene_rect_t bounds;
    gsk_render_node_get_bounds(entry.output.get(), &bounds);
    const float x = std::floor(bounds.origin.x * scale_);
    const float y = std::floor(bounds.origin.y * scale_);
    const float w = std::ceil((bounds.origin.x + bounds.size.width) * scale_) - x;
    const float h = std::ceil((bounds.origin.y + bounds.size.height) * scale_) - y;
    if (!(w > 0 && h > 0 && w <= 16384 && h <= 16384)) return;
    const int width = static_cast<int>(w);
    const int height = static_cast<int>(h);
    const std::size_t bytes = std::size_t(width) * height * 4;
    if (bytes > raster_budget_ || bytes > cache_budget_) return;

    CairoSurfaceHandle surface{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height)};
    cairo_surface_set_device_scale(surface.surface, scale_, scale_);
    cairo_t* context = cairo_create(surface.surface);
    cairo_translate(context, -x / scale_, -y / scale_);
    gsk_render_node_draw(entry.output.get(), context);
    const auto status = cairo_status(context);
    cairo_destroy(context);
    if (status != CAIRO_STATUS_SUCCESS) return;

    auto* texture = CreateSnapshotTexture(surface.surface);
    graphene_rect_init(&bounds, x / scale_, y / scale_, w / scale_, h / scale_);
    entry.output.reset(gsk_texture_node_new(texture, &bounds));
    g_object_unref(texture);
    entry.bytes = bytes;
    raster_budget_ -= bytes;
  }

  void DrawLocal(const RenderNode& node) {
    ReplayDrawing(node.content);
    for (const RenderClip& clip : node.child_clips) {
      std::visit([this](const auto& value) { PushClip(value); }, clip);
    }
    gtk_snapshot_save(snapshot_);
    ApplySnapshotTransform(snapshot_, node.children_transform);
    for (const RenderNode* child : node.children) {
      if (child != nullptr) {
        DrawNode(*child);
      }
    }
    gtk_snapshot_restore(snapshot_);
    for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
      gtk_snapshot_pop(snapshot_);
    }
    ReplayDrawing(node.foreground);
  }

  void ReplayDrawing(const Drawing& drawing) {
    CairoBatch batch{drawing, {}, {}};
    batch.commands.reserve(drawing.Commands().size());
    for (const PaintCommand& command : drawing.Commands()) {
      if (range_) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
        const auto index = cursor_++;
        const bool stack_command = std::holds_alternative<PushClipCommand>(command) ||
            std::holds_alternative<PushPathClipCommand>(command) || std::holds_alternative<PopClipCommand>(command) ||
            std::holds_alternative<PushTransformCommand>(command) || std::holds_alternative<PopTransformCommand>(command);
        if (!stack_command && (index < range_->first || index >= range_->end)) continue;
      }
      std::visit([this, &batch, &command](const auto& value) { DrawCommand(batch, command, value); }, command);
    }
    Flush(batch);
  }

  template <CairoPaintCommand Command>
  void DrawCommand(CairoBatch& batch, const PaintCommand& command, const Command& value) {
    const Rect bounds = CairoCommandBounds(value);
    if (bounds.IsEmpty()) {
      return;
    }
    if constexpr (std::same_as<Command, DrawRectCommand>) {
      // A standalone fill needs no Cairo surface. Keep adjacent commands in the same batch.
      const auto* color = std::get_if<Color>(&value.brush.Get());
      if (color && value.corner_radii == CornerRadii{} && batch.drawing.Commands().size() == 1) {
        const GdkRGBA rgba{color->red, color->green, color->blue, color->alpha};
        const auto rect = GrapheneRect(bounds);
        gtk_snapshot_append_color(snapshot_, &rgba, &rect);
        return;
      }
    }
    batch.bounds = UnionRect(batch.bounds, bounds);
    batch.commands.push_back(&command);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const DrawExternalTextureCommand& command) {
    Flush(batch);
    if (command.destination.IsEmpty() || command.source.IsEmpty() || command.opacity <= 0.0F) {
      return;
    }
    LinuxRenderer::Impl::SnapshotTexture acquired = impl_.AcquireSnapshotTexture(command.texture);
    if (acquired.texture == nullptr) {
      return;
    }
    const Size intrinsic = command.texture->IntrinsicSize();
    const float scale_x = command.destination.width / command.source.width;
    const float scale_y = command.destination.height / command.source.height;
    const Rect texture_bounds{
        command.destination.x - command.source.x * scale_x,
        command.destination.y - command.source.y * scale_y,
        intrinsic.width * scale_x,
        intrinsic.height * scale_y,
    };
    const graphene_rect_t clip = GrapheneRect(command.destination);
    const graphene_rect_t bounds = GrapheneRect(texture_bounds);
    gtk_snapshot_push_clip(snapshot_, &clip);
    if (command.opacity < 1.0F) {
      gtk_snapshot_push_opacity(snapshot_, std::clamp(command.opacity, 0.0F, 1.0F));
    }
    if (acquired.flip_y) {
      gtk_snapshot_save(snapshot_);
      graphene_point_t flip_offset;
      graphene_point_init(&flip_offset, 0.0F, texture_bounds.y * 2.0F + texture_bounds.height);
      gtk_snapshot_translate(snapshot_, &flip_offset);
      gtk_snapshot_scale(snapshot_, 1.0F, -1.0F);
    }
    gtk_snapshot_append_scaled_texture(
        snapshot_,
        acquired.texture,
        command.sampling == ImageSampling::Nearest ? GSK_SCALING_FILTER_NEAREST : GSK_SCALING_FILTER_LINEAR,
        &bounds
    );
    if (acquired.flip_y) {
      gtk_snapshot_restore(snapshot_);
    }
    if (command.opacity < 1.0F) {
      gtk_snapshot_pop(snapshot_);
    }
    gtk_snapshot_pop(snapshot_);
    g_object_unref(acquired.texture);
  }

  void DrawCommand(CairoBatch&, const PaintCommand&, const DrawBackdropCommand&) {}

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PushClipCommand& command) {
    Flush(batch);
    PushClip(command);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PushPathClipCommand& command) {
    Flush(batch);
    PushClip(command);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PopClipCommand&) {
    Flush(batch);
    gtk_snapshot_pop(snapshot_);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PushTransformCommand& command) {
    Flush(batch);
    gtk_snapshot_save(snapshot_);
    ApplySnapshotTransform(snapshot_, command.transform);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PopTransformCommand&) {
    Flush(batch);
    gtk_snapshot_restore(snapshot_);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PlacePlatformViewCommand& command) {
    Flush(batch);
    if (!platform_views_) {
      throw std::logic_error("HuxerUI GTK PlatformView composition requires its window host");
    }
    platform_views_->SnapshotView(snapshot_, command);
  }

  void Flush(CairoBatch& batch) {
    if (batch.commands.empty()) {
      return;
    }
    const graphene_rect_t cairo_bounds = GrapheneRect(batch.bounds);
    cairo_t* context = gtk_snapshot_append_cairo(snapshot_, &cairo_bounds);
    CairoCommandPainter painter(impl_, context);
    for (const PaintCommand* command : batch.commands) {
      std::visit(
          [&painter, &batch, command](const auto& value) {
            using Value = std::decay_t<decltype(value)>;
            if constexpr (std::same_as<Value, DrawTextCommand>) {
              const auto* prepared = InternalAccess::TextLayoutForPaint(batch.drawing, *command);
              painter.Draw(value, prepared);
            } else if constexpr (CairoPaintCommand<Value>) {
              painter.Draw(value);
            } else {
              throw std::logic_error("HuxerUI GTK snapshot contains a non-Cairo command in a Cairo batch");
            }
          },
          *command
      );
    }
    cairo_destroy(context);
    batch.commands.clear();
    batch.bounds = {};
  }

  void PushClip(const PushClipCommand& command) {
    const graphene_rect_t rect = GrapheneRect(command.rect);
    if (command.corner_radii == CornerRadii{}) {
      gtk_snapshot_push_clip(snapshot_, &rect);
      return;
    }
    const auto [tl, tr, br, bl] = command.corner_radii;
    const graphene_size_t top_left{tl, tl}, top_right{tr, tr}, bottom_right{br, br}, bottom_left{bl, bl};
    GskRoundedRect rounded;
    gsk_rounded_rect_init(&rounded, &rect, &top_left, &top_right, &bottom_right, &bottom_left);
    gtk_snapshot_push_rounded_clip(snapshot_, &rounded);
  }

  void PushClip(const PushPathClipCommand& command) {
    GskPath* path = CreateGskPath(command.path);
    gtk_snapshot_push_fill(
        snapshot_,
        path,
        command.fill_rule == PathFillRule::EvenOdd ? GSK_FILL_RULE_EVEN_ODD : GSK_FILL_RULE_WINDING
    );
    gsk_path_unref(path);
  }

  LinuxRenderer::Impl& impl_;
  GtkSnapshot* snapshot_ = nullptr;
  const LinuxPlatformViews* platform_views_;
  float scale_;
  float max_area_ = 0;
  std::size_t cache_budget_ = 0;
  std::size_t raster_budget_ = 0;
  std::vector<Group> groups_;
  std::size_t position_ = 0;
  bool recording_ = false;
  std::optional<RasterRange> range_;
  std::size_t cursor_ = 0;
};

} // namespace

LinuxRenderer::LinuxRenderer() : impl_(std::make_unique<Impl>()) {}

LinuxRenderer::~LinuxRenderer() = default;

void LinuxRenderer::Initialize() {
  if (!impl_) {
    impl_ = std::make_unique<Impl>();
  }
}

void LinuxRenderer::ClearSnapshotCache() noexcept {
  if (impl_) impl_->retained.clear();
}

void LinuxRenderer::Discard() noexcept {
  impl_.reset();
}

bool LinuxRenderer::UpdateTextDpi(double dpi) {
  if (!std::isfinite(dpi) || dpi <= 0.0) dpi = 96.0;
  if (pango_cairo_context_get_resolution(impl_->context) == dpi) return false;
  pango_cairo_context_set_resolution(impl_->context, dpi);
  ClearSnapshotCache();
  impl_->ClearTextLayouts();
  return true;
}

FontMetrics LinuxRenderer::Metrics(const Font& font) {
  return impl_->Metrics(font);
}

TextRunMetrics LinuxRenderer::MeasureRun(
    std::string_view text, const TextStyle& style, const TextShapingOptions& options
) {
  if (text.find_first_of("\r\n") != std::string_view::npos) {
    throw std::invalid_argument("HuxerUI text runs must not contain line breaks");
  }
  const auto layout = impl_->TextRunFor(text, style, options);
  PangoRectangle ink{};
  PangoRectangle logical{};
  pango_layout_get_extents(layout.get(), &ink, &logical);
  const float baseline = PangoUnits(pango_layout_get_baseline(layout.get()));
  return {
      .advance = PangoUnits(logical.width),
      .visual_bounds = {PangoUnits(ink.x), PangoUnits(ink.y) - baseline, PangoUnits(ink.width), PangoUnits(ink.height)},
      .font_metrics = Metrics(style.font),
  };
}

TextLayoutMetrics LinuxRenderer::MeasureText(std::string_view text, const TextStyle& style, float max_width,
    const TextLayoutOptions& options) {
  return MeasureText(AttributedText(std::string(text)), style, max_width, options);
}

std::unique_ptr<TextLayoutBackend> LinuxRenderer::CreatePlatformTextLayout(
    std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options) {
  return CreatePlatformTextLayout(AttributedText(std::string(text)), style, max_width, options);
}

TextLayoutMetrics LinuxRenderer::MeasureText(const AttributedText& text, const TextStyle& style, float max_width,
    const TextLayoutOptions& options) {
  if (std::isfinite(max_width) && max_width <= 0.0F) {
    return {};
  }
  TextLayoutMetrics metrics = impl_->TextLayoutFor(text, style, max_width, options).metrics();
  if (std::isfinite(max_width)) {
    metrics.size.width = std::min(metrics.size.width, max_width);
  }
  return metrics;
}

std::unique_ptr<TextLayoutBackend> LinuxRenderer::CreatePlatformTextLayout(
    const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options) {
  return std::make_unique<PangoTextLayout>(impl_->context, text, style, max_width, options);
}

Bitmap LinuxRenderer::Rasterize(const RenderFrame& frame, Rect bounds, float scale) {
  const Size pixels = BitmapDimensions(bounds, scale);
  const auto width = static_cast<int>(pixels.width);
  const auto height = static_cast<int>(pixels.height);
  CairoSurfaceHandle surface{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height)};
  const std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(cairo_create(surface.surface), cairo_destroy);
  cairo_scale(context.get(), scale, scale);
  if (frame.scene.root) {
    const auto batches = PlanBackdropBatches(*frame.scene.root, 0, std::numeric_limits<std::size_t>::max(),
                                             1.0F / scale);
    BackdropScenePainter(*impl_, context.get(), {0, std::numeric_limits<std::size_t>::max()}, scale, batches)
        .DrawNode(*frame.scene.root);
  }
  cairo_surface_flush(surface.surface);
  if (cairo_status(context.get()) != CAIRO_STATUS_SUCCESS ||
      cairo_surface_status(surface.surface) != CAIRO_STATUS_SUCCESS) return {};
  constexpr auto format = std::endian::native == std::endian::little ? Bitmap::PixelFormat::Bgra8888
                                                                    : Bitmap::PixelFormat::Argb8888;
  return CopyBitmapRows(width, height, reinterpret_cast<const std::byte*>(cairo_image_surface_get_data(surface.surface)),
                        cairo_image_surface_get_stride(surface.surface), format, PixelAlpha::Premultiplied, scale);
}

void LinuxRenderer::Snapshot(GtkSnapshot* snapshot, const RenderFrame& frame, const LinuxPlatformViews* platform_views,
                             Size viewport, float scale) {
  if (snapshot == nullptr) {
    throw std::invalid_argument("HuxerUI Linux renderer requires a GTK snapshot");
  }
  SnapshotScenePainter painter(*impl_, snapshot, platform_views, viewport, scale);
  if (!RenderSceneHasBackdrop(frame.scene.root) || viewport.width <= 0 || viewport.height <= 0 ||
      scale <= 0 || viewport.width * scale > 16384 || viewport.height * scale > 16384) {
    painter.Draw(frame.scene);
    return;
  }

  const auto composition = BuildRenderComposition(frame.scene);
  const auto width = static_cast<int>(std::ceil(viewport.width * scale));
  const auto height = static_cast<int>(std::ceil(viewport.height * scale));
  const auto bounds = GrapheneRect({0, 0, viewport.width, viewport.height});
  std::vector<std::size_t> backdrops;
  const auto texture_ranges = SnapshotTextureRanges(*frame.scene.root, backdrops);
  const auto draw_raster = [&](std::size_t first, std::size_t end, std::size_t& snapshot_start) {
    const auto candidate = std::ranges::lower_bound(backdrops, first);
    if (candidate == backdrops.end() || *candidate >= end) return;
    const RasterRange range{first, end};
    const auto batches = PlanBackdropBatches(*frame.scene.root, first, end - first, 1.0F / scale);
    if (batches.empty()) return;
    CairoSurfaceHandle image{impl_->AcquireSnapshotSurface(width, height)};
    if (cairo_surface_status(image.surface) != CAIRO_STATUS_SUCCESS) return;
    // Replay ordinary paint and intervening textures together until a readable surface is needed.
    if (snapshot_start < first) {
      painter.Draw(frame.scene, RasterRange{snapshot_start, first});
    }
    snapshot_start = end;
    auto* context = cairo_create(image.surface);
    cairo_scale(context, scale, scale);
    BackdropScenePainter(*impl_, context, range, scale, batches).DrawNode(*frame.scene.root);
    cairo_destroy(context);
    GdkTexture* texture = CreateSnapshotTexture(image.surface);
    gtk_snapshot_append_texture(snapshot, texture, &bounds);
    g_object_unref(texture);
  };

  auto texture = texture_ranges.begin();
  for (const auto& layer : composition.layers) {
    if (const auto* native = std::get_if<PlatformViewPlacement>(&layer)) {
      if (!platform_views) throw std::logic_error("HuxerUI GTK PlatformView composition requires its window host");
      platform_views->SnapshotView(snapshot, *native->command, true);
      continue;
    }
    const auto& slice = std::get<RenderSlice>(layer);
    std::size_t first = slice.first_command;
    const std::size_t end = first + slice.command_count;
    std::size_t snapshot_start = first;
    while (texture != texture_ranges.end() && texture->first < end) {
      if (texture->end <= first) {
        ++texture;
        continue;
      }
      draw_raster(first, std::max(first, texture->first), snapshot_start);
      first = std::min(end, texture->end);
      if (first == end) break;
      ++texture;
    }
    draw_raster(first, end, snapshot_start);
    if (snapshot_start < end) {
      painter.Draw(frame.scene, RasterRange{snapshot_start, end});
    }
  }
}

std::unique_ptr<OffscreenRenderer> OffscreenRenderer::Create() {
  return std::make_unique<OffscreenRendererImpl<LinuxRenderer>>();
}

} // namespace huxerui::detail
