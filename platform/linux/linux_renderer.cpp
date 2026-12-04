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
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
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

PangoAttrList* CreateTextAttributes(const TextStyle& style, const TextShapingOptions& shaping) {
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
  PangoFontDescription* description = CreateFontDescription(style.font, pango_layout_get_context(layout));
  pango_layout_set_font_description(layout, description);
  pango_font_description_free(description);
  PangoAttrList* attributes = CreateTextAttributes(style, options.shaping);
  pango_layout_set_attributes(layout, attributes);
  pango_attr_list_unref(attributes);

  const PangoDirection direction = PangoTextDirection(options.shaping.direction);
  pango_layout_set_auto_dir(layout, direction == PANGO_DIRECTION_NEUTRAL);
  PangoContext* context = pango_layout_get_context(layout);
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
  // Copy the paragraph attributes before adding resolved overrides; range indices below are UTF-8 byte offsets.
  const std::unique_ptr<PangoAttrList, decltype(&pango_attr_list_unref)> attributes(
      pango_attr_list_copy(pango_layout_get_attributes(layout)), pango_attr_list_unref);
  for (const auto& run : ResolveTextRuns(text, style)) {
    const auto insert = [&](PangoAttribute* attribute) {
      attribute->start_index = static_cast<guint>(run.byte_start);
      attribute->end_index = static_cast<guint>(run.byte_end);
      pango_attr_list_change(attributes.get(), attribute);
    };
    PangoFontDescription* font = CreateFontDescription(run.style.font, pango_layout_get_context(layout));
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
    if (run.background.alpha > 0.0F) {
      const Color background = run.background;
      insert(pango_attr_background_new(channel(background.red), channel(background.green), channel(background.blue)));
      insert(pango_attr_background_alpha_new(channel(background.alpha)));
    }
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

class PangoTextLayout final : public TextLayoutBackend {
public:
  PangoTextLayout(PangoContext* context, const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options)
      : text_(text.PlainText()), retained_text_(text), retained_font_(style.font) {
    PangoFontMap* font_map = pango_context_get_font_map(context);
    // Retained interaction geometry must not inherit later direction or locale changes on the renderer's context.
    PangoContext* layout_context = pango_font_map_create_context(font_map);
    pango_context_set_language(layout_context, pango_context_get_language(context));
    pango_cairo_context_set_resolution(layout_context, pango_cairo_context_get_resolution(context));
    std::unique_ptr<PangoLayout, decltype(&g_object_unref)> owned_layout{
        pango_layout_new(layout_context), g_object_unref};
    layout_ = owned_layout.get();
    g_object_unref(layout_context);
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
        const float baseline = PangoUnits(logical.y) - PangoUnits(shape->logical_rect.y);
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

void AddRoundedRect(cairo_t* context, Rect rect, float corner_radius) {
  const float radius = std::clamp(corner_radius, 0.0F, std::min(rect.width, rect.height) * 0.5F);
  if (radius <= 0.0F) {
    cairo_rectangle(context, rect.x, rect.y, rect.width, rect.height);
    return;
  }
  const double right = rect.x + rect.width;
  const double bottom = rect.y + rect.height;
  cairo_new_sub_path(context);
  cairo_arc(context, right - radius, rect.y + radius, radius, -kPi / 2.0, 0.0);
  cairo_arc(context, right - radius, bottom - radius, radius, 0.0, kPi / 2.0);
  cairo_arc(context, rect.x + radius, bottom - radius, radius, kPi / 2.0, kPi);
  cairo_arc(context, rect.x + radius, rect.y + radius, radius, kPi, 3.0 * kPi / 2.0);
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
    if (context_ == nullptr) return;
    auto* previous = gdk_gl_context_get_current();
    gdk_gl_context_make_current(context_);
    for (const auto& program : programs_) glDeleteProgram(program.name);
    glDeleteProgram(blur_program_);
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteTextures(3, textures_.data());
    glDeleteBuffers(1, &vertices_);
    glDeleteVertexArrays(1, &vertex_array_);
    glDeleteTextures(1, &input_);
    if (previous != nullptr && previous != context_) {
      gdk_gl_context_make_current(previous);
    } else {
      gdk_gl_context_clear_current();
    }
    g_object_unref(context_);
  }

  cairo_surface_t* Filter(cairo_surface_t* surface, Transform2D to_pixels, const BackdropBatch& batch, Point& origin) {
    if (cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE) return nullptr;
    struct CurrentContext {
      GdkGLContext* previous = gdk_gl_context_get_current();
      ~CurrentContext() {
        if (previous) gdk_gl_context_make_current(previous);
        else gdk_gl_context_clear_current();
      }
    } restore;
    if (!Prepare()) return nullptr;

    double offset_x = 0;
    double offset_y = 0;
    cairo_surface_get_device_offset(surface, &offset_x, &offset_y);
    to_pixels.translate_x += static_cast<float>(offset_x);
    to_pixels.translate_y += static_cast<float>(offset_y);
    const int width = cairo_image_surface_get_width(surface);
    const int height = cairo_image_surface_get_height(surface);
    int left = width, top = height, right = 0, bottom = 0;
    for (const auto& draw : batch) {
      const auto transform = ComposeTransform(to_pixels, draw.transform);
      const Rect read = TransformBounds(transform, BackdropAccess::SampleBounds(*draw.command));
      const auto pixel = [](double value, int limit) {
        return static_cast<int>(std::clamp(value, 0.0, double(limit)));
      };
      left = std::min(left, pixel(std::floor(read.x) - 1, width));
      top = std::min(top, pixel(std::floor(read.y) - 1, height));
      right = std::max(right, pixel(std::ceil(read.x + read.width) + 1, width));
      bottom = std::max(bottom, pixel(std::ceil(read.y + read.height) + 1, height));
    }
    if (right <= left || bottom <= top) return nullptr;
    const int capture_width = right - left, capture_height = bottom - top;
    const Point capture{static_cast<float>(left), static_cast<float>(top)};
    pixels_.resize(std::size_t(capture_width) * capture_height * 4);
    cairo_surface_flush(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const auto* data = cairo_image_surface_get_data(surface);
    for (int y = 0; y < capture_height; ++y) {
      const auto* input = reinterpret_cast<const std::uint32_t*>(data + (top + y) * stride) + left;
      auto* rgba = pixels_.data() + std::size_t(y) * capture_width * 4;
      for (int x = 0; x < capture_width; ++x) {
        auto value = input[x];
        rgba[4 * x] = value >> 16;
        rgba[4 * x + 1] = value >> 8;
        rgba[4 * x + 2] = value;
        rgba[4 * x + 3] = value >> 24;
      }
    }
    if (!Upload(input_, capture_width, capture_height, pixels_.data())) return nullptr;
    const GLuint output = FilterTexture(input_, capture_width, capture_height, capture, to_pixels, batch);
    if (!output || output == input_ || !Read(output, capture_width, capture_height, pixels_.data())) {
      return nullptr;
    }
    CairoSurfaceHandle result{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, capture_width, capture_height)};
    if (cairo_surface_status(result.surface) != CAIRO_STATUS_SUCCESS) return nullptr;
    const int result_stride = cairo_image_surface_get_stride(result.surface);
    auto* output_data = cairo_image_surface_get_data(result.surface);
    for (int y = 0; y < capture_height; ++y) {
      const auto* rgba = pixels_.data() + std::size_t(y) * capture_width * 4;
      auto* row = reinterpret_cast<std::uint32_t*>(output_data + y * result_stride);
      for (int x = 0; x < capture_width; ++x) {
        row[x] = (std::uint32_t(rgba[4 * x + 3]) << 24) | (std::uint32_t(rgba[4 * x]) << 16) |
                 (std::uint32_t(rgba[4 * x + 1]) << 8) | rgba[4 * x + 2];
      }
    }
    cairo_surface_mark_dirty(result.surface);
    origin = {static_cast<float>(left - offset_x), static_cast<float>(top - offset_y)};
    return cairo_surface_reference(result.surface);
  }

private:
  struct Program {
    BackdropShader shader;
    GLuint name;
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
    if (width <= 0 || height <= 0 || batch.empty() || !PrepareTextures(width, height)) return 0;
    const auto& filter = batch.front().command->filter;
    const auto& sampling = BackdropAccess::Sampling(filter);
    GLuint blurred = source;
    if (sampling.blur_sigma > 0.0F) {
      if (!blur_program_) blur_program_ = Compile(BlurShader(), 0);
      const auto scale = [](float x, float y) { return std::hypot(x, y); };
      const auto transform = ComposeTransform(to_pixels, batch.front().transform);
      const float sigma_x = std::min(sampling.blur_sigma * scale(transform.m11, transform.m21),
                                    static_cast<float>(width));
      const float sigma_y = std::min(sampling.blur_sigma * scale(transform.m12, transform.m22),
                                    static_cast<float>(height));
      if (blur_program_ && DrawBlur(source, textures_[0], width, height, 1.0F, 0.0F, sigma_x) &&
          DrawBlur(textures_[0], textures_[1], width, height, 0.0F, 1.0F, sigma_y)) {
        blurred = textures_[1];
      }
    }

    const auto* shader = BackdropAccess::Shader(filter);
    if (shader == nullptr) return blurred;
    const GLuint program = ProgramFor(*shader, BackdropAccess::Parameters(filter).size());
    if (!program || !Target(textures_[2], width, height)) return blurred;
    Use(program);
    Bind(program, "hui_sharp", source, 0);
    Bind(program, "hui_blurred", blurred, 1);
    glUniform2f(glGetUniformLocation(program, "hui_capture_size"), width, height);

    glEnable(GL_SCISSOR_TEST);
    for (const auto& draw : batch) {
      const Transform2D matrix = ComposeTransform(to_pixels, draw.transform);
      const auto inverse = InverseTransform(matrix);
      if (!inverse.has_value()) continue;
      const auto& command = *draw.command;
      const Rect output = TransformBounds(matrix, command.rect);
      const auto pixel = [](float value, int limit) { return static_cast<int>(std::clamp(value, 0.0F, float(limit))); };
      const int left = pixel(std::floor(output.x - capture_origin.x), width);
      const int top = pixel(std::floor(output.y - capture_origin.y), height);
      const int right = pixel(std::ceil(output.x + output.width - capture_origin.x), width);
      const int bottom = pixel(std::ceil(output.y + output.height - capture_origin.y), height);
      if (left >= right || top >= bottom) continue;
      glScissor(left, top, right - left, bottom - top);

      const auto origin = matrix.Apply({command.rect.x, command.rect.y});
      const auto& radii = command.corner_radii;
      const auto& outsets = BackdropAccess::Sampling(command.filter).outsets;
      glUniform2f(glGetUniformLocation(program, "hui_origin"),
                  origin.x - capture_origin.x, origin.y - capture_origin.y);
      glUniform2f(glGetUniformLocation(program, "hui_size"), command.rect.width, command.rect.height);
      glUniform4f(glGetUniformLocation(program, "hui_radii"), radii.top_left, radii.top_right, radii.bottom_right,
                  radii.bottom_left);
      glUniform4f(glGetUniformLocation(program, "hui_bounds"), -outsets.left, -outsets.top,
                  command.rect.width + outsets.right, command.rect.height + outsets.bottom);
      const float forward[]{matrix.m11, matrix.m12, matrix.m21, matrix.m22};
      const float backward[]{inverse->m11, inverse->m12, inverse->m21, inverse->m22};
      glUniformMatrix2fv(glGetUniformLocation(program, "hui_forward"), 1, GL_FALSE, forward);
      glUniformMatrix2fv(glGetUniformLocation(program, "hui_backward"), 1, GL_FALSE, backward);
      const auto parameters = BackdropAccess::Parameters(command.filter);
      if (!parameters.empty()) {
        glUniform1fv(glGetUniformLocation(program, "hui_parameters[0]"), parameters.size(), parameters.data());
      }
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_SCISSOR_TEST);
    return glGetError() == GL_NO_ERROR ? textures_[2] : blurred;
  }

  bool Read(GLuint texture, int width, int height, void* rgba) {
    if (!Target(texture, width, height)) return false;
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

  GLuint ProgramFor(const BackdropShader& shader, std::size_t parameter_count) {
    for (const auto& item : programs_) {
      if (item.shader == shader) return item.name;
    }
    const auto source = BackdropAccess::Source(shader, BackdropShader::Language::Glsl);
    const GLuint name = source.empty() ? 0 : Compile(source, parameter_count);
    if (programs_.size() == 32) {
      glDeleteProgram(programs_.front().name);
      programs_.erase(programs_.begin());
    }
    programs_.push_back({shader, name});
    return name;
  }

  bool PrepareTextures(int width, int height) {
    if (!framebuffer_) {
      glGenFramebuffers(1, &framebuffer_);
      glGenTextures(textures_.size(), textures_.data());
      glGenBuffers(1, &vertices_);
      glBindBuffer(GL_ARRAY_BUFFER, vertices_);
      const float strip[]{-1, -1, 1, -1, -1, 1, 1, 1};
      glBufferData(GL_ARRAY_BUFFER, sizeof(strip), strip, GL_STATIC_DRAW);
    }
    if (width != width_ || height != height_) {
      width_ = height_ = 0;
      for (GLuint texture : textures_) {
        if (!Upload(texture, width, height, nullptr)) return false;
      }
      width_ = width;
      height_ = height;
    }
    return true;
  }

  bool Target(GLuint texture, int width, int height) const {
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glViewport(0, 0, width, height);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }

  void Use(GLuint program) const {
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glUseProgram(program);
    glBindBuffer(GL_ARRAY_BUFFER, vertices_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  }

  static void Bind(GLuint program, const char* name, GLuint texture, GLint unit) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(glGetUniformLocation(program, name), unit);
  }

  void DrawTexture(GLuint program, GLuint source, int width, int height) const {
    Use(program);
    Bind(program, "hui_sharp", source, 0);
    glUniform2f(glGetUniformLocation(program, "hui_capture_size"), width, height);
    glUniform2f(glGetUniformLocation(program, "hui_size"), width, height);
    glUniform4f(glGetUniformLocation(program, "hui_bounds"), 0, 0, width, height);
    constexpr float identity[]{1, 0, 0, 1};
    glUniformMatrix2fv(glGetUniformLocation(program, "hui_forward"), 1, GL_FALSE, identity);
    glUniformMatrix2fv(glGetUniformLocation(program, "hui_backward"), 1, GL_FALSE, identity);
    glUniform2f(glGetUniformLocation(program, "hui_origin"), 0, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  bool DrawBlur(GLuint source, GLuint target, int width, int height, float x, float y, float sigma) {
    if (!Target(target, width, height)) return false;
    glUseProgram(blur_program_);
    glUniform2f(glGetUniformLocation(blur_program_, "hui_axis"), x, y);
    glUniform1f(glGetUniformLocation(blur_program_, "hui_sigma"), sigma);
    DrawTexture(blur_program_, source, width, height);
    return glGetError() == GL_NO_ERROR;
  }

  static std::string_view BlurShader() {
    return R"(
uniform vec2 hui_axis;
uniform float hui_sigma;

vec4 huxerui_backdrop(HuxerUIBackdropInput data) {
  float sigma = max(hui_sigma, 0.01);
  float step_size = max(1.0, 3.0 * sigma / 8.0);
  vec4 color = vec4(0.0);
  float total = 0.0;
  for (int i = -8; i <= 8; ++i) {
    float offset = float(i) * step_size;
    float ratio = offset / sigma;
    float weight = abs(ratio) <= 3.0 ? exp(-0.5 * ratio * ratio) : 0.0;
    color += weight * huxerui_sample_backdrop(data, data.position + hui_axis * offset);
    total += weight;
  }
  return color / total;
}
)";
  }

  static GLuint Compile(std::string_view body, std::size_t parameter_count) {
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
    return program;
  }

  GdkGLContext* context_ = nullptr;
  GLuint framebuffer_ = 0;
  GLuint vertices_ = 0;
  // Separate targets for the horizontal blur, vertical blur, and custom shader.
  std::array<GLuint, 3> textures_{};
  GLuint blur_program_ = 0;
  int width_ = 0;
  int height_ = 0;
  std::vector<Program> programs_;
  GLuint vertex_array_ = 0;
  GLuint input_ = 0;
  // Reused staging storage for pixel transfers between Cairo and GL.
  std::vector<unsigned char> pixels_;
  bool failed_ = false;
};

} // namespace

struct LinuxRenderer::Impl {
  struct SnapshotTexture {
    ::GdkTexture* texture = nullptr;
    bool flip_y = false;
  };

  struct CachedImage {
    std::uint64_t identity = 0;
    GdkPixbuf* pixbuf = nullptr;
    ::GdkTexture* gdk_texture = nullptr;
    cairo_surface_t* cairo_surface = nullptr;
    std::uint64_t bytes = 0;
  };

  struct TextRunCacheKey {
    std::string text;
    Font font;
    TextDecoration decoration = TextDecoration::None;
    TextShapingOptions shaping;

    bool operator==(const TextRunCacheKey&) const = default;
  };

  struct TextRunCacheEntry {
    TextRunCacheKey key;
    std::size_t text_hash = 0;
    PangoLayout* layout = nullptr;
    float baseline = 0.0F;
    float advance = 0.0F;
    Rect visual_bounds{};
    std::uint64_t bytes = 0;
  };

  struct FontMetricsCacheEntry {
    Font font;
    FontMetrics metrics;
  };

  struct CachedExternalTexture {
    std::weak_ptr<linux::PixelTexture> texture;
    std::shared_ptr<const LinuxPixelFrame> frame;
    ::GdkTexture* gdk_texture = nullptr;
  };

  struct ShadowMaskKey {
    float width = 0.0F;
    float height = 0.0F;
    float corner_radius = 0.0F;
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
    std::size_t text_hash = 0;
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
    for (CachedImage& image : images) {
      if (image.cairo_surface != nullptr) {
        cairo_surface_destroy(image.cairo_surface);
      }
      if (image.gdk_texture != nullptr) {
        g_object_unref(image.gdk_texture);
      }
      if (image.pixbuf != nullptr) {
        g_object_unref(image.pixbuf);
      }
    }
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
    ClearTextLayouts();
    g_object_unref(context);
  }

  void ClearTextLayouts() {
    for (TextLayoutCacheEntry& entry : text_layouts) {
      if (entry.layout != nullptr) {
        g_object_unref(entry.layout);
      }
    }
    text_layouts.clear();
    text_layout_bytes = 0;
    for (TextRunCacheEntry& entry : text_runs) {
      if (entry.layout != nullptr) {
        g_object_unref(entry.layout);
      }
    }
    text_runs.clear();
    text_run_bytes = 0;
    font_metrics.clear();
  }

  CachedImage* ImageEntryFor(const RasterImage& image) {
    const auto identity = RasterImageIdentity(image);
    if (identity == 0) return nullptr;
    const auto existing = std::find_if(images.begin(), images.end(), [identity](const CachedImage& candidate) {
      return candidate.identity == identity;
    });
    if (existing != images.end()) {
      std::rotate(existing, existing + 1, images.end());
      return &images.back();
    }
    GdkPixbuf* pixbuf = std::visit([](const auto& value) {
      if constexpr (std::same_as<std::decay_t<decltype(value)>, Bitmap>) {
        return CreateBitmapPixbuf(value);
      } else {
        return DecodeImage(value);
      }
    }, image);
    if (pixbuf == nullptr) {
      return nullptr;
    }
    const std::uint64_t decoded_bytes = gdk_pixbuf_get_byte_length(pixbuf);
    while (!images.empty() &&
           (images.size() >= kMaxImages || image_cache_bytes + decoded_bytes > kImageCacheBudget)) {
      image_cache_bytes -= images.front().bytes;
      if (images.front().cairo_surface != nullptr) {
        cairo_surface_destroy(images.front().cairo_surface);
      }
      if (images.front().gdk_texture != nullptr) {
        g_object_unref(images.front().gdk_texture);
      }
      if (images.front().pixbuf != nullptr) {
        g_object_unref(images.front().pixbuf);
      }
      images.erase(images.begin());
    }
    images.push_back({identity, pixbuf, nullptr, nullptr, decoded_bytes});
    image_cache_bytes += decoded_bytes;
    return &images.back();
  }

  GdkPixbuf* ImageFor(const RasterImage& image) {
    CachedImage* entry = ImageEntryFor(image);
    return entry != nullptr ? entry->pixbuf : nullptr;
  }

  ::GdkTexture* ImageTextureFor(const RasterImage& image) {
    CachedImage* entry = ImageEntryFor(image);
    if (entry == nullptr || entry->pixbuf == nullptr) {
      return nullptr;
    }
    if (entry->gdk_texture == nullptr) {
      GdkPixbuf* pixbuf = entry->pixbuf;
      const int width = gdk_pixbuf_get_width(pixbuf);
      const int height = gdk_pixbuf_get_height(pixbuf);
      const int channels = gdk_pixbuf_get_n_channels(pixbuf);
      const int bps = gdk_pixbuf_get_bits_per_sample(pixbuf);
      if (width > 0 && height > 0 && bps == 8 && (channels == 3 || channels == 4)) {
        const auto format = channels == 4 ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8;
        const int rowstride = gdk_pixbuf_get_rowstride(pixbuf);
        const std::size_t length = gdk_pixbuf_get_byte_length(pixbuf);
        GBytes* bytes = g_bytes_new_with_free_func(
            gdk_pixbuf_read_pixels(pixbuf),
            length,
            [](gpointer data) { g_object_unref(static_cast<GdkPixbuf*>(data)); },
            g_object_ref(pixbuf)
        );
        entry->gdk_texture = gdk_memory_texture_new(width, height, format, bytes, static_cast<gsize>(rowstride));
        g_bytes_unref(bytes);
      } else {
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        entry->gdk_texture = gdk_texture_new_for_pixbuf(pixbuf);
        G_GNUC_END_IGNORE_DEPRECATIONS
      }
    }
    return entry->gdk_texture;
  }

  cairo_surface_t* ImageSurfaceFor(const RasterImage& image) {
    CachedImage* entry = ImageEntryFor(image);
    if (entry == nullptr || entry->pixbuf == nullptr) {
      return nullptr;
    }
    if (entry->cairo_surface == nullptr) {
      const int width = gdk_pixbuf_get_width(entry->pixbuf);
      const int height = gdk_pixbuf_get_height(entry->pixbuf);
      if (width <= 0 || height <= 0) {
        return nullptr;
      }
      cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
      if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return nullptr;
      }
      cairo_t* cr = cairo_create(surface);
      G_GNUC_BEGIN_IGNORE_DEPRECATIONS
      gdk_cairo_set_source_pixbuf(cr, entry->pixbuf, 0.0, 0.0);
      G_GNUC_END_IGNORE_DEPRECATIONS
      cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
      cairo_paint(cr);
      cairo_destroy(cr);
      cairo_surface_flush(surface);
      entry->cairo_surface = surface;
    }
    return entry->cairo_surface;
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

    [[nodiscard]] PangoLayout* layout() const {
      return layout_;
    }
    [[nodiscard]] const TextLayoutMetrics& metrics() const {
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

  // Returns the shaped layout for these exact measure inputs, creating it once
  // and reusing it across frames; measurement and painting both go through
  // this cache because virtual lists re-run their item factories every frame.
  ScopedTextLayout TextLayoutFor(const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options) {
    const std::size_t text_hash = std::hash<std::string_view>{}(text.PlainText());
    const auto matches = [&](const TextLayoutCacheEntry& entry) {
      return entry.text_hash == text_hash && entry.key.max_width == max_width &&
          entry.key.style == style && entry.key.options == options && entry.key.text == text;
    };
    for (std::size_t position = 0; position < text_layouts.size(); ++position) {
      if (matches(text_layouts[position])) {
        std::rotate(text_layouts.begin() + static_cast<std::ptrdiff_t>(position),
            text_layouts.begin() + static_cast<std::ptrdiff_t>(position) + 1, text_layouts.end());
        return ScopedTextLayout::Cached(text_layouts.back());
      }
    }
    PangoFontMap* font_map = pango_context_get_font_map(context);
    // A private context freezes language, direction, and resolution for the
    // cached layout independently of later renderer-context changes.
    PangoContext* layout_context = pango_font_map_create_context(font_map);
    pango_context_set_language(layout_context, pango_context_get_language(context));
    pango_cairo_context_set_resolution(layout_context, pango_cairo_context_get_resolution(context));
    std::unique_ptr<PangoLayout, decltype(&g_object_unref)> owned_layout{
        pango_layout_new(layout_context), g_object_unref};
    PangoLayout* layout = owned_layout.get();
    g_object_unref(layout_context);
    ConfigureLayout(layout, text, style, max_width, options);

    // Cost accounting matches the Windows, UIKit, and AppKit paragraph caches:
    // ParagraphCacheCost() conservatively charges the text, its attributes,
    // metadata, and the platform's shaped-glyph bookkeeping.
    TextLayoutCacheEntry entry;
    entry.key = {text, style, max_width, options};
    entry.text_hash = text_hash;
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

  class ScopedTextRun {
  public:
    ScopedTextRun() = default;
    ScopedTextRun(const ScopedTextRun&) = delete;
    ScopedTextRun& operator=(const ScopedTextRun&) = delete;
    ScopedTextRun(ScopedTextRun&& other) noexcept
        : layout_(std::exchange(other.layout_, nullptr)),
          baseline_(other.baseline_),
          advance_(other.advance_),
          visual_bounds_(other.visual_bounds_),
          owned_(std::exchange(other.owned_, false)) {}
    ~ScopedTextRun() {
      if (owned_ && layout_ != nullptr) {
        g_object_unref(layout_);
      }
    }

    static ScopedTextRun Cached(const TextRunCacheEntry& entry) {
      ScopedTextRun handle;
      handle.layout_ = entry.layout;
      handle.baseline_ = entry.baseline;
      handle.advance_ = entry.advance;
      handle.visual_bounds_ = entry.visual_bounds;
      return handle;
    }
    static ScopedTextRun Owning(PangoLayout* layout, float baseline, float advance, Rect visual_bounds) {
      ScopedTextRun handle;
      handle.layout_ = layout;
      handle.baseline_ = baseline;
      handle.advance_ = advance;
      handle.visual_bounds_ = visual_bounds;
      handle.owned_ = true;
      return handle;
    }

    [[nodiscard]] PangoLayout* layout() const { return layout_; }
    [[nodiscard]] float baseline() const { return baseline_; }
    [[nodiscard]] float advance() const { return advance_; }
    [[nodiscard]] Rect visual_bounds() const { return visual_bounds_; }

  private:
    PangoLayout* layout_ = nullptr;
    float baseline_ = 0.0F;
    float advance_ = 0.0F;
    Rect visual_bounds_{};
    bool owned_ = false;
  };

  ScopedTextRun TextRunFor(std::string_view text, const TextStyle& style, const TextShapingOptions& shaping) {
    const std::size_t text_hash = std::hash<std::string_view>{}(text);
    for (std::size_t position = 0; position < text_runs.size(); ++position) {
      const TextRunCacheEntry& entry = text_runs[position];
      if (entry.text_hash == text_hash && entry.key.decoration == style.decoration &&
          entry.key.font == style.font && entry.key.shaping == shaping && entry.key.text == text) {
        std::rotate(text_runs.begin() + static_cast<std::ptrdiff_t>(position),
            text_runs.begin() + static_cast<std::ptrdiff_t>(position) + 1, text_runs.end());
        return ScopedTextRun::Cached(text_runs.back());
      }
    }
    PangoFontMap* font_map = pango_context_get_font_map(context);
    PangoContext* layout_context = pango_font_map_create_context(font_map);
    pango_context_set_language(layout_context, pango_context_get_language(context));
    pango_cairo_context_set_resolution(layout_context, pango_cairo_context_get_resolution(context));
    std::unique_ptr<PangoLayout, decltype(&g_object_unref)> owned_layout{
        pango_layout_new(layout_context), g_object_unref};
    PangoLayout* layout = owned_layout.get();
    g_object_unref(layout_context);
    ConfigureLayout(
        layout,
        text,
        style,
        std::numeric_limits<float>::infinity(),
        {.shaping = shaping, .wrap = TextWrap::NoWrap}
    );
    PangoRectangle ink{};
    PangoRectangle logical{};
    pango_layout_get_extents(layout, &ink, &logical);
    const float baseline = PangoUnits(pango_layout_get_baseline(layout));
    const float advance = PangoUnits(logical.width);
    const Rect visual_bounds{PangoUnits(ink.x), PangoUnits(ink.y) - baseline, PangoUnits(ink.width), PangoUnits(ink.height)};
    const std::uint64_t bytes = 1024U + static_cast<std::uint64_t>(text.size()) * 8U;
    if (bytes > paragraph_cache_budget) {
      return ScopedTextRun::Owning(owned_layout.release(), baseline, advance, visual_bounds);
    }
    while (!text_runs.empty() &&
           (text_run_bytes + bytes > paragraph_cache_budget || text_runs.size() >= kMaxTextRuns)) {
      text_run_bytes -= text_runs.front().bytes;
      if (text_runs.front().layout != nullptr) {
        g_object_unref(text_runs.front().layout);
      }
      text_runs.erase(text_runs.begin());
    }
    TextRunCacheEntry entry;
    entry.key = {std::string(text), style.font, style.decoration, shaping};
    entry.text_hash = text_hash;
    entry.layout = owned_layout.release();
    entry.baseline = baseline;
    entry.advance = advance;
    entry.visual_bounds = visual_bounds;
    entry.bytes = bytes;
    text_runs.push_back(std::move(entry));
    text_run_bytes += text_runs.back().bytes;
    return ScopedTextRun::Cached(text_runs.back());
  }

  FontMetrics FontMetricsFor(const Font& font) {
    for (const FontMetricsCacheEntry& entry : font_metrics) {
      if (entry.font == font) {
        return entry.metrics;
      }
    }
    PangoFontDescription* description = CreateFontDescription(font, context);
    PangoFontMetrics* metrics = pango_context_get_metrics(context, description, nullptr);
    pango_font_description_free(description);
    const float ascent = PangoUnits(pango_font_metrics_get_ascent(metrics));
    const float descent = PangoUnits(pango_font_metrics_get_descent(metrics));
    const float height = PangoUnits(pango_font_metrics_get_height(metrics));
    const FontMetrics result{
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
    if (font_metrics.size() >= kMaxFontMetrics) {
      font_metrics.erase(font_metrics.begin());
    }
    font_metrics.push_back({font, result});
    return result;
  }

  PangoContext* context = nullptr;
  std::vector<CachedImage> images;
  std::vector<CachedExternalTexture> external_textures;
  LinuxBackdrop backdrop;
  std::vector<ShadowMaskEntry> shadow_masks;
  std::vector<PathShadowMaskEntry> path_shadow_masks;
  std::vector<unsigned char> blur_scratch;
  std::vector<TextLayoutCacheEntry> text_layouts;
  std::vector<TextRunCacheEntry> text_runs;
  std::vector<FontMetricsCacheEntry> font_metrics;
  std::uint64_t shadow_mask_bytes = 0;
  std::uint64_t path_shadow_mask_bytes = 0;
  std::uint64_t image_cache_bytes = 0;
  std::uint64_t text_layout_bytes = 0;
  std::uint64_t text_run_bytes = 0;
  static constexpr std::uint64_t kImageCacheBudget = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxImages = 64;
  static constexpr std::uint64_t kShadowMaskBudget = 32 * 1024 * 1024;
  static constexpr std::uint64_t kPathShadowMaskBudget = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxShadowMasks = 64;
  static constexpr std::size_t kMaxPathShadowMasks = 32;
  static constexpr std::size_t kMaxTextLayouts = 512;
  static constexpr std::size_t kMaxTextRuns = 512;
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
    AddRoundedRect(context_, command.rect, command.corner_radius);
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
    cairo_save(context_);
    cairo_new_path(context_);
    cairo_rectangle(context_, command.rect.x, command.rect.y, command.rect.width, command.rect.height);
    cairo_clip(context_);
    SetSourceColor(context_, command.style.foreground);
    cairo_move_to(
        context_,
        command.rect.x + command.paragraph_offset.x,
        command.rect.y + vertical_offset + command.paragraph_offset.y
    );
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
      const auto cached = impl_.TextRunFor(run.text, run.style, run.shaping);
      SetSourceColor(context_, run.style.foreground);
      cairo_move_to(context_, run.baseline_origin.x, run.baseline_origin.y - cached.baseline());
      pango_cairo_show_layout(context_, cached.layout());
    }
  }

  void DrawCommand(const DrawImageCommand& command) {
    if (command.destination.IsEmpty() || command.source.IsEmpty() || command.opacity <= 0.0F) {
      return;
    }
    cairo_surface_t* surface = impl_.ImageSurfaceFor(command.image);
    if (surface == nullptr) {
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
    cairo_set_source_surface(
        context_, surface, -command.source.x * image_scale, -command.source.y * image_scale
    );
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
    if (!command.style.dash_pattern.empty() || command.style.join != StrokeJoin::Miter ||
        command.style.miter_limit != 4.0F) {
      DrawCommand(StrokePathCommand{
          CreateBorderStrokePath(command.rect, CornerRadii{command.corner_radius}, command.style.width),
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
    AddRoundedRect(context_, inner, std::max(0.0F, command.corner_radius - inset));
    cairo_stroke(context_);
  }

  void DrawCommand(const DrawShadowCommand& command) {
    const ResolvedShadow resolved = ResolveShadow(command);
    if (resolved.IsEmpty() || command.color.alpha <= 0.0F) {
      return;
    }
    if (command.blur_radius <= 0.0F) {
      DrawCommand(DrawRectCommand{resolved.caster, command.color, resolved.corner_radius});
      return;
    }
    const int mask_width = MaskDimension(resolved.bounds.width);
    const int mask_height = MaskDimension(resolved.bounds.height);
    if (mask_width == 0 || mask_height == 0) {
      return;
    }
    cairo_surface_t* blurred = BlurredRectMaskFor(resolved, command.blur_radius, mask_width, mask_height);
    if (blurred == nullptr) {
      return;
    }

    SetSourceColor(context_, command.color);
    cairo_save(context_);
    cairo_new_path(context_);
    cairo_rectangle(
        context_, resolved.bounds.x, resolved.bounds.y, mask_width / device_scale_, mask_height / device_scale_
    );
    AddRoundedRect(context_, resolved.caster, resolved.corner_radius);
    cairo_set_fill_rule(context_, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_clip(context_);
    cairo_translate(context_, resolved.bounds.x, resolved.bounds.y);
    cairo_scale(context_, 1.0 / device_scale_, 1.0 / device_scale_);
    cairo_pattern_t* pattern = cairo_pattern_create_for_surface(blurred);
    cairo_pattern_set_extend(pattern, CAIRO_EXTEND_NONE);
    cairo_mask(context_, pattern);
    cairo_pattern_destroy(pattern);
    cairo_restore(context_);
  }

  cairo_surface_t*
  BlurredRectMaskFor(const ResolvedShadow& shadow, float blur_radius, int width, int height) {
    const LinuxRenderer::Impl::ShadowMaskKey key{
        shadow.caster.width,
        shadow.caster.height,
        shadow.corner_radius,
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
    AddRoundedRect(mask_context, shadow.caster, shadow.corner_radius);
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
    if (command.blur_radius <= 0.0F) {
      SetSourceColor(context_, command.color);
      cairo_save(context_);
      cairo_translate(context_, command.offset.x, command.offset.y);
      AppendPath(context_, command.path);
      cairo_set_fill_rule(
          context_, command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING
      );
      cairo_fill(context_);
      cairo_restore(context_);
      return;
    }

    const Rect bounds = command.path.Bounds();
    const Rect shadow_bounds{
        bounds.x + command.offset.x - command.blur_radius,
        bounds.y + command.offset.y - command.blur_radius,
        bounds.width + command.blur_radius * 2.0F,
        bounds.height + command.blur_radius * 2.0F,
    };
    const int mask_width = MaskDimension(shadow_bounds.width);
    const int mask_height = MaskDimension(shadow_bounds.height);
    if (mask_width == 0 || mask_height == 0) {
      return;
    }
    cairo_surface_t* blurred = BlurredPathMaskFor(command, bounds, mask_width, mask_height);
    if (blurred == nullptr) {
      return;
    }

    SetSourceColor(context_, command.color);
    cairo_save(context_);
    cairo_new_path(context_);
    cairo_rectangle(
        context_, shadow_bounds.x, shadow_bounds.y, mask_width / device_scale_, mask_height / device_scale_
    );
    cairo_matrix_t previous{};
    cairo_get_matrix(context_, &previous);
    cairo_translate(context_, command.offset.x, command.offset.y);
    AppendPathContour(context_, command.path);
    cairo_set_matrix(context_, &previous);
    cairo_set_fill_rule(context_, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_clip(context_);
    cairo_translate(context_, shadow_bounds.x, shadow_bounds.y);
    cairo_scale(context_, 1.0 / device_scale_, 1.0 / device_scale_);
    cairo_pattern_t* pattern = cairo_pattern_create_for_surface(blurred);
    cairo_pattern_set_extend(pattern, CAIRO_EXTEND_NONE);
    cairo_mask(context_, pattern);
    cairo_pattern_destroy(pattern);
    cairo_restore(context_);
  }

  cairo_surface_t*
  BlurredPathMaskFor(const DrawPathShadowCommand& command, const Rect& bounds, int width, int height) {
    const LinuxRenderer::Impl::PathShadowMaskKey key{
        command.path,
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
    cairo_translate(mask_context, command.blur_radius - bounds.x, command.blur_radius - bounds.y);
    cairo_set_source_rgb(mask_context, 1.0, 1.0, 1.0);
    AppendPath(mask_context, command.path);
    cairo_set_fill_rule(
        mask_context,
        command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING
    );
    cairo_fill(mask_context);
    cairo_destroy(mask_context);

    const int radius =
        std::max(1, static_cast<int>(std::ceil(command.blur_radius * device_scale_ * 0.57735F)));
    cairo_surface_t* blurred = BoxBlurMask(mask.surface, radius);
    if (blurred == nullptr) {
      return nullptr;
    }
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
    const Rect bounds = command.path.Bounds();
    return {
        bounds.x + command.offset.x - command.blur_radius,
        bounds.y + command.offset.y - command.blur_radius,
        bounds.width + command.blur_radius * 2.0F,
        bounds.height + command.blur_radius * 2.0F,
    };
  }
}

void ApplySnapshotTransform(GtkSnapshot* snapshot, const Transform2D& transform) {
  if (transform.IsIdentity()) {
    return;
  }
  // Use gtk_snapshot_translate only for pure 2D translations (e.g. ScrollView children_transform).
  // Scaled transforms must keep gtk_snapshot_transform_matrix so GTK4 wraps gtk_snapshot_append_cairo
  // in a GskTransformNode instead of folding a 2D affine scale into Cairo recording bounds (which
  // mis-clips scaled SVG icons at large translated origins on GTK 4.22+).
  if (transform.m11 == 1.0F && transform.m12 == 0.0F && transform.m21 == 0.0F && transform.m22 == 1.0F) {
    graphene_point_t offset;
    graphene_point_init(&offset, transform.translate_x, transform.translate_y);
    gtk_snapshot_translate(snapshot, &offset);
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
    const auto sequence = [&](const PaintSequence& paint) {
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
    sequence(node.content);
    for (const auto* child : node.children) {
      if (child) self(self, *child, group_texture);
    }
    sequence(node.foreground);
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
    if (isolated) cairo_push_group(context_);
    DrawSequence(node.content);
    cairo_save(context_);
    for (const auto& clip : node.child_clips) {
      std::visit([this](const auto& value) { Clip(value); }, clip);
    }
    Transform(node.children_transform);
    for (const auto* child : node.children) {
      if (child) DrawNode(*child);
    }
    cairo_restore(context_);
    DrawSequence(node.foreground);
    if (isolated) {
      cairo_pop_group_to_source(context_);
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
      AppendPath(context_, Path::RoundedRect(command.rect, CornerRadii{command.corner_radius}));
      cairo_set_fill_rule(context_, CAIRO_FILL_RULE_WINDING);
    } else {
      AppendPath(context_, command.path);
      cairo_set_fill_rule(context_, command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD
                                                                               : CAIRO_FILL_RULE_WINDING);
    }
    cairo_clip(context_);
  }

  void DrawSequence(const PaintSequence& sequence) {
    for (const PaintCommand& command : sequence.Commands()) {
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
            painter_.Draw(value, InternalAccess::TextLayoutForPaint(sequence, command));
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
      AppendPath(context_, Path::RoundedRect(command.rect, command.corner_radii));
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

bool RectsIntersect(Rect a, Rect b) noexcept {
  if (a.IsEmpty() || b.IsEmpty()) {
    return false;
  }
  return a.x < b.x + b.width && a.x + a.width > b.x && a.y < b.y + b.height && a.y + a.height > b.y;
}

Rect IntersectRect(Rect a, Rect b) noexcept {
  if (!RectsIntersect(a, b)) {
    return {};
  }
  const float left = std::max(a.x, b.x);
  const float top = std::max(a.y, b.y);
  const float right = std::min(a.x + a.width, b.x + b.width);
  const float bottom = std::min(a.y + a.height, b.y + b.height);
  return {left, top, std::max(0.0F, right - left), std::max(0.0F, bottom - top)};
}

std::optional<Rect> MapClipInverse(const std::optional<Rect>& clip, const Transform2D& transform) noexcept {
  if (!clip) {
    return std::nullopt;
  }
  if (clip->IsEmpty()) {
    return Rect{};
  }
  if (transform.IsIdentity()) {
    return clip;
  }
  if (transform.m12 != 0.0F || transform.m21 != 0.0F || transform.m11 <= 0.0F || transform.m22 <= 0.0F) {
    return std::nullopt;
  }
  return Rect{
      (clip->x - transform.translate_x) / transform.m11,
      (clip->y - transform.translate_y) / transform.m22,
      clip->width / transform.m11,
      clip->height / transform.m22,
  };
}

class SnapshotScenePainter final {
public:
  SnapshotScenePainter(LinuxRenderer::Impl& impl, GtkSnapshot* snapshot, const LinuxPlatformViews* platform_views,
                       Size viewport = {})
      : impl_(impl), snapshot_(snapshot), platform_views_(platform_views), viewport_(viewport) {}

  void Draw(const RenderScene& scene, std::optional<RasterRange> range = std::nullopt) {
    range_ = range;
    cursor_ = 0;
    if (viewport_.width > 0.0F && viewport_.height > 0.0F) {
      active_clip_ = Rect{0.0F, 0.0F, viewport_.width, viewport_.height};
    } else {
      active_clip_.reset();
    }
    if (scene.root != nullptr) {
      DrawNode(*scene.root);
    }
  }

private:
  struct CairoBatch {
    const PaintSequence& sequence;
    std::vector<const PaintCommand*> commands;
    Rect bounds;
  };

  void IntersectActiveClip(Rect rect) noexcept {
    if (active_clip_) {
      active_clip_ = IntersectRect(*active_clip_, rect);
    } else {
      active_clip_ = rect;
    }
  }

  void DrawNode(const RenderNode& node) {
    const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
    if (!node.visible || opacity <= 0.0F || (range_ && cursor_ >= range_->end)) {
      return;
    }
    const std::optional<Rect> saved_clip = active_clip_;
    if (active_clip_ && !active_clip_->IsEmpty()) {
      active_clip_->x -= node.offset.x;
      active_clip_->y -= node.offset.y;
    }
    active_clip_ = MapClipInverse(active_clip_, node.transform);
    if (!range_ && active_clip_ && active_clip_->IsEmpty()) {
      active_clip_ = saved_clip;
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
    DrawSequence(node.content);
    const std::optional<Rect> content_clip = active_clip_;
    for (const RenderClip& clip : node.child_clips) {
      std::visit([this](const auto& value) {
        PushClip(value);
        if constexpr (std::same_as<std::decay_t<decltype(value)>, PushClipCommand>) {
          IntersectActiveClip(value.rect);
        } else {
          IntersectActiveClip(value.path.Bounds());
        }
      }, clip);
    }
    const std::optional<Rect> children_clip = MapClipInverse(active_clip_, node.children_transform);
    if (range_ || !children_clip || !children_clip->IsEmpty()) {
      active_clip_ = children_clip;
      gtk_snapshot_save(snapshot_);
      ApplySnapshotTransform(snapshot_, node.children_transform);
      for (const RenderNode* child : node.children) {
        if (child != nullptr) {
          DrawNode(*child);
        }
      }
      gtk_snapshot_restore(snapshot_);
    }
    for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
      gtk_snapshot_pop(snapshot_);
    }
    active_clip_ = content_clip;
    DrawSequence(node.foreground);
    if (opacity < 1.0F) {
      gtk_snapshot_pop(snapshot_);
    }
    gtk_snapshot_restore(snapshot_);
    active_clip_ = saved_clip;
  }

  void DrawSequence(const PaintSequence& sequence) {
    CairoBatch batch{sequence, {}, {}};
    batch.commands.reserve(sequence.Commands().size());
    std::vector<std::optional<Rect>> sequence_clip_stack;
    std::vector<std::optional<Rect>> sequence_transform_stack;
    const std::optional<Rect> saved_clip = active_clip_;
    for (const PaintCommand& command : sequence.Commands()) {
      if (range_) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
        const auto index = cursor_++;
        const bool stack_command = std::holds_alternative<PushClipCommand>(command) ||
            std::holds_alternative<PushPathClipCommand>(command) || std::holds_alternative<PopClipCommand>(command) ||
            std::holds_alternative<PushTransformCommand>(command) || std::holds_alternative<PopTransformCommand>(command);
        if (!stack_command && (index < range_->first || index >= range_->end)) continue;
      }
      std::visit([this, &batch, &command, &sequence_clip_stack, &sequence_transform_stack](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, PushClipCommand>) {
          Flush(batch);
          sequence_clip_stack.push_back(active_clip_);
          PushClip(value);
          IntersectActiveClip(value.rect);
        } else if constexpr (std::same_as<Value, PushPathClipCommand>) {
          Flush(batch);
          sequence_clip_stack.push_back(active_clip_);
          PushClip(value);
          IntersectActiveClip(value.path.Bounds());
        } else if constexpr (std::same_as<Value, PopClipCommand>) {
          Flush(batch);
          gtk_snapshot_pop(snapshot_);
          if (!sequence_clip_stack.empty()) {
            active_clip_ = sequence_clip_stack.back();
            sequence_clip_stack.pop_back();
          }
        } else if constexpr (std::same_as<Value, PushTransformCommand>) {
          Flush(batch);
          sequence_transform_stack.push_back(active_clip_);
          gtk_snapshot_save(snapshot_);
          ApplySnapshotTransform(snapshot_, value.transform);
          active_clip_ = MapClipInverse(active_clip_, value.transform);
        } else if constexpr (std::same_as<Value, PopTransformCommand>) {
          Flush(batch);
          gtk_snapshot_restore(snapshot_);
          if (!sequence_transform_stack.empty()) {
            active_clip_ = sequence_transform_stack.back();
            sequence_transform_stack.pop_back();
          }
        } else {
          DrawCommand(batch, command, value);
        }
      }, command);
    }
    Flush(batch);
    active_clip_ = saved_clip;
  }

  template <CairoPaintCommand Command>
  void DrawCommand(CairoBatch& batch, const PaintCommand& command, const Command& value) {
    const Rect bounds = CairoCommandBounds(value);
    if (bounds.IsEmpty()) {
      return;
    }
    if (active_clip_ && !RectsIntersect(*active_clip_, bounds)) {
      return;
    }
    batch.bounds = UnionRect(batch.bounds, bounds);
    batch.commands.push_back(&command);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const DrawImageCommand& command) {
    Flush(batch);
    if (command.destination.IsEmpty() || command.source.IsEmpty() || command.opacity <= 0.0F) {
      return;
    }
    if (active_clip_ && !RectsIntersect(*active_clip_, command.destination)) {
      return;
    }
    ::GdkTexture* texture = impl_.ImageTextureFor(command.image);
    if (texture == nullptr) {
      return;
    }
    const float image_scale = RasterImageScale(command.image);
    const float src_x = command.source.x * image_scale;
    const float src_y = command.source.y * image_scale;
    const float src_w = command.source.width * image_scale;
    const float src_h = command.source.height * image_scale;
    if (src_w <= 0.0F || src_h <= 0.0F) {
      return;
    }
    const float intrinsic_width = static_cast<float>(gdk_texture_get_width(texture));
    const float intrinsic_height = static_cast<float>(gdk_texture_get_height(texture));
    const float scale_x = command.destination.width / src_w;
    const float scale_y = command.destination.height / src_h;
    const Rect texture_bounds{
        command.destination.x - src_x * scale_x,
        command.destination.y - src_y * scale_y,
        intrinsic_width * scale_x,
        intrinsic_height * scale_y,
    };
    const graphene_rect_t clip = GrapheneRect(command.destination);
    const graphene_rect_t bounds = GrapheneRect(texture_bounds);
    gtk_snapshot_push_clip(snapshot_, &clip);
    if (command.opacity < 1.0F) {
      gtk_snapshot_push_opacity(snapshot_, std::clamp(command.opacity, 0.0F, 1.0F));
    }
    gtk_snapshot_append_scaled_texture(
        snapshot_,
        texture,
        command.sampling == ImageSampling::Nearest ? GSK_SCALING_FILTER_NEAREST : GSK_SCALING_FILTER_LINEAR,
        &bounds
    );
    if (command.opacity < 1.0F) {
      gtk_snapshot_pop(snapshot_);
    }
    gtk_snapshot_pop(snapshot_);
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
    if (active_clip_ && !RectsIntersect(*active_clip_, batch.bounds)) {
      batch.commands.clear();
      batch.bounds = {};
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
              const auto* prepared = InternalAccess::TextLayoutForPaint(batch.sequence, *command);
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
    if (command.corner_radius <= 0.0F) {
      gtk_snapshot_push_clip(snapshot_, &rect);
      return;
    }
    GskRoundedRect rounded;
    gsk_rounded_rect_init_from_rect(&rounded, &rect, command.corner_radius);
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
  Size viewport_{};
  std::optional<Rect> active_clip_;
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

void LinuxRenderer::Discard() noexcept {
  impl_.reset();
}

bool LinuxRenderer::UpdateTextDpi(double dpi) {
  if (!std::isfinite(dpi) || dpi <= 0.0) dpi = 96.0;
  if (pango_cairo_context_get_resolution(impl_->context) == dpi) return false;
  pango_cairo_context_set_resolution(impl_->context, dpi);
  impl_->ClearTextLayouts();
  return true;
}

FontMetrics LinuxRenderer::Metrics(const Font& font) {
  return impl_->FontMetricsFor(font);
}

TextRunMetrics LinuxRenderer::MeasureRun(
    std::string_view text, const TextStyle& style, const TextShapingOptions& options
) {
  if (text.find_first_of("\r\n") != std::string_view::npos) {
    throw std::invalid_argument("HuxerUI text runs must not contain line breaks");
  }
  const auto cached = impl_->TextRunFor(text, style, options);
  return {
      .advance = cached.advance(),
      .visual_bounds = cached.visual_bounds(),
      .font_metrics = impl_->FontMetricsFor(style.font),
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

void LinuxRenderer::Snapshot(GtkSnapshot* snapshot, const RenderFrame& frame, const LinuxPlatformViews* platform_views,
                             Size viewport, float scale) {
  if (snapshot == nullptr) {
    throw std::invalid_argument("HuxerUI Linux renderer requires a GTK snapshot");
  }
  SnapshotScenePainter painter(*impl_, snapshot, platform_views, viewport);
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
    CairoSurfaceHandle image{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height)};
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
    cairo_surface_flush(image.surface);
    const int stride = cairo_image_surface_get_stride(image.surface);
    // GBytes keeps the Cairo surface alive while GTK can still read its pixels.
    GBytes* bytes = g_bytes_new_with_free_func(
        cairo_image_surface_get_data(image.surface), std::size_t(stride) * height,
        [](void* surface) { cairo_surface_destroy(static_cast<cairo_surface_t*>(surface)); },
        cairo_surface_reference(image.surface));
    GdkTexture* texture = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
    gtk_snapshot_append_texture(snapshot, texture, &bounds);
    g_object_unref(texture);
    g_bytes_unref(bytes);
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

} // namespace huxerui::detail
