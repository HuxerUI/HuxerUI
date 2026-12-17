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
    glDeleteProgram(resample_program_);
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteTextures(3, textures_.data());
    for (const auto& entry : pyramid_) {
      if (entry.texture) glDeleteTextures(1, &entry.texture);
    }
    if (pyramid_scratch_.texture) glDeleteTextures(1, &pyramid_scratch_.texture);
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
    if (width <= 0 || height <= 0 || batch.empty() || !PrepareTextures(width, height)) return 0;
    const auto& filter = batch.front().command->filter;
    const auto& sampling = BackdropAccess::Sampling(filter);
    GLuint blurred = source;
    if (sampling.blur_sigma > 0.0F) {
      if (!blur_program_) blur_program_ = Compile(BlurShader(), 0);
      const auto scale = [](float x, float y) { return std::hypot(x, y); };
      const auto transform = ComposeTransform(to_pixels, batch.front().transform);
      const float sigma_x = sampling.blur_sigma * scale(transform.m11, transform.m21);
      const float sigma_y = sampling.blur_sigma * scale(transform.m12, transform.m22);
      if (RunBlur(source, textures_[0], textures_[1], width, height, sigma_x, sigma_y)) {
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

  bool EnsurePyramidTexture(PyramidTexture& slot, int width, int height) {
    if (!slot.texture) {
      glGenTextures(1, &slot.texture);
      if (!slot.texture) return false;
    }
    if (slot.width != width || slot.height != height) {
      slot.width = slot.height = 0;
      glActiveTexture(GL_TEXTURE0);
      if (!Upload(slot.texture, width, height, nullptr)) return false;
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

  bool DrawResample(GLuint source, GLuint target, int dst_width, int dst_height, float offset_u, float offset_v) {
    if (!Target(target, dst_width, dst_height)) return false;
    glUseProgram(resample_program_);
    glUniform2f(glGetUniformLocation(resample_program_, "hui_offset"), offset_u, offset_v);
    DrawTexture(resample_program_, source, dst_width, dst_height);
    return glGetError() == GL_NO_ERROR;
  }

  bool DrawBlur(GLuint source, GLuint target, int width, int height, float x, float y, float sigma) {
    if (!Target(target, width, height)) return false;
    glUseProgram(blur_program_);
    glUniform2f(glGetUniformLocation(blur_program_, "hui_axis"), x, y);
    glUniform1f(glGetUniformLocation(blur_program_, "hui_sigma"), sigma);
    DrawTexture(blur_program_, source, width, height);
    return glGetError() == GL_NO_ERROR;
  }

  bool RunBlur(GLuint source, GLuint target0, GLuint target1, int width, int height, float sigma_x, float sigma_y) {
    if (!blur_program_) return false;
    const BackdropBlurPlan plan = PlanBackdropBlur(width, height, sigma_x, sigma_y);
    if (plan.downsample.empty()) {
      return DrawBlur(source, target0, width, height, 1.0F, 0.0F, plan.blur_sigma_x) &&
             DrawBlur(target0, target1, width, height, 0.0F, 1.0F, plan.blur_sigma_y);
    }
    if (!resample_program_) resample_program_ = Compile(ResampleShader(), 0);
    if (!resample_program_) return false;
    if (pyramid_.size() < plan.downsample.size()) pyramid_.resize(plan.downsample.size());
    GLuint current = source;
    for (std::size_t i = 0; i < plan.downsample.size(); ++i) {
      const auto& step = plan.downsample[i];
      if (!EnsurePyramidTexture(pyramid_[i], step.width, step.height) ||
          !DrawResample(current, pyramid_[i].texture, step.width, step.height, step.offset_u, step.offset_v)) {
        return false;
      }
      current = pyramid_[i].texture;
    }
    if (!EnsurePyramidTexture(pyramid_scratch_, plan.blur_width, plan.blur_height)) return false;
    return DrawBlur(current, pyramid_scratch_.texture, plan.blur_width, plan.blur_height, 1.0F, 0.0F,
                    plan.blur_sigma_x) &&
           DrawBlur(pyramid_scratch_.texture, current, plan.blur_width, plan.blur_height, 0.0F, 1.0F,
                    plan.blur_sigma_y) &&
           DrawResample(current, target1, width, height, 0.0F, 0.0F);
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
  std::vector<PyramidTexture> pyramid_;
  PyramidTexture pyramid_scratch_{};
  GLuint blur_program_ = 0;
  GLuint resample_program_ = 0;
  int width_ = 0;
  int height_ = 0;
  std::vector<Program> programs_;
  GLuint vertex_array_ = 0;
  GLuint input_ = 0;
  // Reused staging storage for pixel transfers between Cairo and GL.
  std::vector<unsigned char> pixels_;
  bool failed_ = false;
};

std::uint32_t FloatBits(float value) noexcept {
  return std::bit_cast<std::uint32_t>(value == 0.0F ? 0.0F : value);
}

void CombineHash(std::size_t& seed, std::size_t value) noexcept {
  seed ^= value + static_cast<std::size_t>(0x9e3779b9U) + (seed << 6U) + (seed >> 2U);
}

std::size_t HashFloat(float value) noexcept {
  return std::hash<std::uint32_t>{}(FloatBits(value));
}

std::size_t HashColor(Color color) noexcept {
  std::size_t result = HashFloat(color.red);
  CombineHash(result, HashFloat(color.green));
  CombineHash(result, HashFloat(color.blue));
  CombineHash(result, HashFloat(color.alpha));
  return result;
}

std::size_t HashFont(const Font& font) noexcept {
  std::size_t result = HashFontFamily(font.Family());
  CombineHash(result, HashFloat(font.Size()));
  CombineHash(result, std::hash<FontWeight>{}(font.Weight()));
  CombineHash(result, std::hash<FontSlant>{}(font.Slant()));
  return result;
}

std::size_t HashShaping(const TextShapingOptions& shaping) noexcept {
  std::size_t result = std::hash<TextDirection>{}(shaping.direction);
  CombineHash(result, std::hash<std::string_view>{}(shaping.locale));
  return result;
}

std::size_t HashTextStyle(const TextStyle& style) noexcept {
  std::size_t result = HashFont(style.font);
  CombineHash(result, HashColor(style.foreground));
  CombineHash(result, std::hash<TextDecoration>{}(style.decoration));
  return result;
}

std::size_t HashTextLayoutOptions(const TextLayoutOptions& options) noexcept {
  std::size_t result = HashShaping(options.shaping);
  CombineHash(result, std::hash<TextAlign>{}(options.align));
  CombineHash(result, std::hash<TextVerticalAlign>{}(options.vertical_align));
  CombineHash(result, std::hash<TextWrap>{}(options.wrap));
  return result;
}

std::size_t HashPath(const Path& path) noexcept {
  const auto& elements = InternalAccess::Elements(path);
  std::size_t result = std::hash<std::size_t>{}(elements.size());
  for (const PathElement& element : elements) {
    CombineHash(result, std::hash<PathVerb>{}(element.verb));
    for (const Point& point : element.points) {
      CombineHash(result, HashFloat(point.x));
      CombineHash(result, HashFloat(point.y));
    }
  }
  return result;
}

struct Fingerprint128 {
  std::uint64_t hi = 0x9e3779b97f4a7c15ULL;
  std::uint64_t lo = 0xbf58476d1ce4e5b9ULL;

  static std::uint64_t SplitMix64(std::uint64_t x) noexcept {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27U)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31U);
  }

  void Mix(std::uint64_t value) noexcept {
    hi = SplitMix64(hi ^ value);
    lo = SplitMix64(lo ^ (value * 0x94d049bb133111ebULL + 0x517cc1b727220a95ULL));
  }

  void MixFloat(float value) noexcept {
    Mix(FloatBits(value));
  }

  void MixRect(Rect rect) noexcept {
    MixFloat(rect.x);
    MixFloat(rect.y);
    MixFloat(rect.width);
    MixFloat(rect.height);
  }

  void MixTransform(const Transform2D& transform) noexcept {
    MixFloat(transform.m11);
    MixFloat(transform.m12);
    MixFloat(transform.m21);
    MixFloat(transform.m22);
    MixFloat(transform.translate_x);
    MixFloat(transform.translate_y);
  }

  void MixPath(const Path& path) noexcept {
    const auto& elements = InternalAccess::Elements(path);
    Mix(elements.size());
    for (const PathElement& element : elements) {
      Mix(static_cast<std::uint64_t>(element.verb));
      for (const Point& point : element.points) {
        MixFloat(point.x);
        MixFloat(point.y);
      }
    }
  }

  void MixClip(const RenderClip& clip) noexcept {
    Mix(clip.index());
    std::visit(
        [this](const auto& value) {
          using Clip = std::decay_t<decltype(value)>;
          if constexpr (std::same_as<Clip, PushClipCommand>) {
            MixRect(value.rect);
            MixFloat(value.corner_radius);
          } else {
            MixPath(value.path);
            Mix(static_cast<std::uint64_t>(value.fill_rule));
          }
        },
        clip
    );
  }
};

} // namespace

struct LinuxRenderer::Impl {
  struct SnapshotTexture {
    ::GdkTexture* texture = nullptr;
    bool flip_y = false;
  };

  struct CachedImage {
    std::uint64_t identity = 0;
    ::GdkTexture* texture = nullptr;
    std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface{nullptr, cairo_surface_destroy};
    std::uint64_t bytes = 0;
  };

  struct TextRunKey {
    std::string text;
    Font font;
    TextDecoration decoration = TextDecoration::None;
    TextShapingOptions shaping;

    bool operator==(const TextRunKey&) const = default;
  };

  struct TextRunKeyView {
    std::string_view text;
    const Font& font;
    TextDecoration decoration;
    const TextShapingOptions& shaping;
  };

  struct TextRunKeyHash {
    using is_transparent = void;

    std::size_t operator()(const TextRunKey* key) const noexcept {
      return Hash(key->text, key->font, key->decoration, key->shaping);
    }

    std::size_t operator()(const TextRunKeyView& key) const noexcept {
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

  struct TextRunKeyEqual {
    using is_transparent = void;

    bool operator()(const TextRunKey* left, const TextRunKey* right) const noexcept {
      return *left == *right;
    }

    bool operator()(const TextRunKey* left, const TextRunKeyView& right) const noexcept {
      return std::string_view(left->text) == right.text && left->font == right.font &&
             left->decoration == right.decoration && left->shaping == right.shaping;
    }

    bool operator()(const TextRunKeyView& left, const TextRunKey* right) const noexcept {
      return (*this)(right, left);
    }
  };

  struct CachedTextRun {
    TextRunKey key;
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
    float corner_radius = 0.0F;
    float blur_radius = 0.0F;
    float scale = 1.0F;

    bool operator==(const ShadowMaskKey&) const = default;
  };

  struct ShadowMaskKeyHash {
    using is_transparent = void;

    std::size_t operator()(const ShadowMaskKey* key) const noexcept {
      return (*this)(*key);
    }

    std::size_t operator()(const ShadowMaskKey& key) const noexcept {
      std::size_t result = HashFloat(key.width);
      CombineHash(result, HashFloat(key.height));
      CombineHash(result, HashFloat(key.corner_radius));
      CombineHash(result, HashFloat(key.blur_radius));
      CombineHash(result, HashFloat(key.scale));
      return result;
    }
  };

  struct ShadowMaskKeyEqual {
    using is_transparent = void;

    bool operator()(const ShadowMaskKey* left, const ShadowMaskKey* right) const noexcept {
      return *left == *right;
    }

    bool operator()(const ShadowMaskKey* left, const ShadowMaskKey& right) const noexcept {
      return *left == right;
    }

    bool operator()(const ShadowMaskKey& left, const ShadowMaskKey* right) const noexcept {
      return left == *right;
    }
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

  struct PathShadowMaskKeyHash {
    using is_transparent = void;

    std::size_t operator()(const PathShadowMaskKey* key) const noexcept {
      return (*this)(*key);
    }

    std::size_t operator()(const PathShadowMaskKey& key) const noexcept {
      std::size_t result = HashPath(key.path);
      CombineHash(result, std::hash<PathFillRule>{}(key.fill_rule));
      CombineHash(result, HashFloat(key.blur_radius));
      CombineHash(result, HashFloat(key.scale));
      return result;
    }
  };

  struct PathShadowMaskKeyEqual {
    using is_transparent = void;

    bool operator()(const PathShadowMaskKey* left, const PathShadowMaskKey* right) const noexcept {
      return *left == *right;
    }

    bool operator()(const PathShadowMaskKey* left, const PathShadowMaskKey& right) const noexcept {
      return *left == right;
    }

    bool operator()(const PathShadowMaskKey& left, const PathShadowMaskKey* right) const noexcept {
      return left == *right;
    }
  };

  struct PathShadowMaskEntry {
    PathShadowMaskKey key;
    cairo_surface_t* surface = nullptr;
    std::uint64_t bytes = 0;
  };

  // Text layouts are re-requested for every measure and paint of every visible
  // row (VirtualList re-runs item factories each frame), and Pango shaping is
  // far too expensive for that cadence. Cache shaped layouts in an O(1) hash-LRU
  // keyed by the full measure inputs so repeated frames reuse shaped layouts.
  struct TextLayoutCacheKey {
    AttributedText text;
    TextStyle style;
    float max_width = 0.0F;
    TextLayoutOptions options;

    bool operator==(const TextLayoutCacheKey&) const = default;
  };

  struct TextLayoutCacheKeyView {
    const AttributedText& text;
    const TextStyle& style;
    float max_width;
    const TextLayoutOptions& options;
  };

  struct TextLayoutKeyHash {
    using is_transparent = void;

    std::size_t operator()(const TextLayoutCacheKey* key) const noexcept {
      return Hash(key->text, key->style, key->max_width, key->options);
    }

    std::size_t operator()(const TextLayoutCacheKeyView& key) const noexcept {
      return Hash(key.text, key.style, key.max_width, key.options);
    }

  private:
    static std::size_t Hash(
        const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options
    ) noexcept {
      std::size_t result = InternalAccess::BodyHash(text);
      CombineHash(result, HashTextStyle(style));
      CombineHash(result, HashFloat(max_width));
      CombineHash(result, HashTextLayoutOptions(options));
      return result;
    }
  };

  struct TextLayoutKeyEqual {
    using is_transparent = void;

    bool operator()(const TextLayoutCacheKey* left, const TextLayoutCacheKey* right) const noexcept {
      return *left == *right;
    }

    bool operator()(const TextLayoutCacheKey* left, const TextLayoutCacheKeyView& right) const noexcept {
      return left->max_width == right.max_width && left->style == right.style && left->options == right.options &&
             left->text == right.text;
    }

    bool operator()(const TextLayoutCacheKeyView& left, const TextLayoutCacheKey* right) const noexcept {
      return (*this)(right, left);
    }
  };

  struct TextLayoutCacheEntry {
    TextLayoutCacheKey key;
    PangoLayout* layout = nullptr;
    TextLayoutMetrics metrics;
    std::uint64_t bytes = 0;
  };

  struct FontKeyHash {
    using is_transparent = void;

    std::size_t operator()(const Font* key) const noexcept {
      return HashFont(*key);
    }

    std::size_t operator()(const Font& key) const noexcept {
      return HashFont(key);
    }
  };

  struct FontKeyEqual {
    using is_transparent = void;

    bool operator()(const Font* left, const Font* right) const noexcept {
      return *left == *right;
    }

    bool operator()(const Font* left, const Font& right) const noexcept {
      return *left == right;
    }

    bool operator()(const Font& left, const Font* right) const noexcept {
      return left == *right;
    }
  };

  struct FontMetricsEntry {
    Font font;
    FontMetrics metrics;
  };

  struct DrawingNodeKey {
    std::uint64_t node_id = 0;
    bool foreground = false;

    bool operator==(const DrawingNodeKey&) const = default;
  };

  struct DrawingNodeKeyHash {
    std::size_t operator()(const DrawingNodeKey& key) const noexcept {
      std::size_t result = std::hash<std::uint64_t>{}(key.node_id);
      CombineHash(result, std::hash<bool>{}(key.foreground));
      return result;
    }
  };

  struct DrawingNodeEntry {
    DrawingNodeKey key;
    std::uint64_t revision = 0;
    std::size_t command_count = 0;
    Rect bounds;
    float subpixel_y = 0.0F;
    GskRenderNode* node = nullptr;
    std::uint64_t bytes = 0;
  };

  struct SubtreeNodeEntry {
    std::uint64_t node_id = 0;
    std::uint64_t hash_hi = 0;
    std::uint64_t hash_lo = 0;
    std::uint32_t visible_children = 0;
    float subpixel_y = 0.0F;
    GskRenderNode* node = nullptr;
    std::uint64_t bytes = 0;
  };

  struct SubtreePlan {
    bool cacheable = false;
    std::uint64_t hash_hi = 0;
    std::uint64_t hash_lo = 0;
    std::uint32_t visible_children = 0;
    std::size_t first_command = 0;
    std::size_t end_command = 0;
    std::size_t next_sibling_plan = 0;
  };

  Impl() {
    PangoFontMap* font_map = CreateLinuxFontMap();
    context = pango_font_map_create_context(font_map);
    g_object_unref(font_map);
    pango_cairo_context_set_resolution(context, 96.0);
    font_map_serial = pango_font_map_get_serial(pango_context_get_font_map(context));
  }

  ~Impl() {
    ClearRenderNodes();
    for (CachedExternalTexture& texture : external_textures) {
      if (texture.gdk_texture != nullptr) {
        g_object_unref(texture.gdk_texture);
      }
    }
    images_map.clear();
    for (CachedImage& image : images_lru) {
      if (image.texture != nullptr) {
        g_object_unref(image.texture);
      }
    }
    images_lru.clear();
    shadow_masks_map.clear();
    for (ShadowMaskEntry& shadow : shadow_masks_lru) {
      cairo_surface_destroy(shadow.surface);
    }
    shadow_masks_lru.clear();
    path_shadow_masks_map.clear();
    for (PathShadowMaskEntry& shadow : path_shadow_masks_lru) {
      cairo_surface_destroy(shadow.surface);
    }
    path_shadow_masks_lru.clear();
    ClearTextLayouts();
    g_object_unref(context);
  }

  void ClearRenderNodes() noexcept {
    drawing_nodes_map.clear();
    for (DrawingNodeEntry& entry : drawing_nodes_lru) {
      if (entry.node != nullptr) {
        gsk_render_node_unref(entry.node);
      }
    }
    drawing_nodes_lru.clear();
    drawing_node_bytes = 0;

    subtree_nodes_map.clear();
    for (SubtreeNodeEntry& entry : subtree_nodes_lru) {
      if (entry.node != nullptr) {
        gsk_render_node_unref(entry.node);
      }
    }
    subtree_nodes_lru.clear();
    subtree_node_bytes = 0;
  }

  void ClearTextLayouts() {
    text_layouts_map.clear();
    for (TextLayoutCacheEntry& entry : text_layouts_lru) {
      if (entry.layout != nullptr) {
        g_object_unref(entry.layout);
      }
    }
    text_layouts_lru.clear();
    text_layout_bytes = 0;
    text_runs_map.clear();
    text_runs_lru.clear();
    font_metrics_map.clear();
    font_metrics_lru.clear();
    ClearRenderNodes();
  }

  bool SyncFontMapSerial() {
    const guint serial = pango_font_map_get_serial(pango_context_get_font_map(context));
    if (std::exchange(font_map_serial, serial) != serial) {
      font_metrics_map.clear();
      font_metrics_lru.clear();
      ClearRenderNodes();
      return true;
    }
    return false;
  }

  bool FindDrawingNode(
      DrawingNodeKey key, std::uint64_t revision, std::size_t command_count, Rect bounds, float subpixel_y,
      GskRenderNode*& out_node
  ) {
    const auto found = drawing_nodes_map.find(key);
    if (found != drawing_nodes_map.end()) {
      auto entry = found->second;
      if (entry->revision == revision && entry->command_count == command_count && entry->bounds == bounds &&
          entry->subpixel_y == subpixel_y) {
        drawing_nodes_lru.splice(drawing_nodes_lru.begin(), drawing_nodes_lru, entry);
        out_node = entry->node;
        ++stats.drawing_node_hits;
        return true;
      }
    }
    ++stats.drawing_node_misses;
    return false;
  }

  void StoreDrawingNode(
      DrawingNodeKey key, std::uint64_t revision, std::size_t command_count, Rect bounds, float subpixel_y,
      GskRenderNode* node, std::uint64_t bytes
  ) {
    if (bytes > kDrawingNodeBudget) {
      return;
    }
    if (const auto existing = drawing_nodes_map.find(key); existing != drawing_nodes_map.end()) {
      auto entry = existing->second;
      drawing_node_bytes -= entry->bytes;
      if (entry->node != nullptr) {
        gsk_render_node_unref(entry->node);
      }
      entry->revision = revision;
      entry->command_count = command_count;
      entry->bounds = bounds;
      entry->subpixel_y = subpixel_y;
      entry->node = node != nullptr ? gsk_render_node_ref(node) : nullptr;
      entry->bytes = bytes;
      drawing_nodes_lru.splice(drawing_nodes_lru.begin(), drawing_nodes_lru, entry);
      drawing_node_bytes += bytes;
    } else {
      drawing_nodes_lru.push_front({
          key,
          revision,
          command_count,
          bounds,
          subpixel_y,
          node != nullptr ? gsk_render_node_ref(node) : nullptr,
          bytes,
      });
      drawing_nodes_map.emplace(key, drawing_nodes_lru.begin());
      drawing_node_bytes += bytes;
    }
    while (drawing_nodes_lru.size() > kMaxDrawingNodes || drawing_node_bytes > kDrawingNodeBudget) {
      DrawingNodeEntry& victim = drawing_nodes_lru.back();
      drawing_node_bytes -= victim.bytes;
      if (victim.node != nullptr) {
        gsk_render_node_unref(victim.node);
      }
      drawing_nodes_map.erase(victim.key);
      drawing_nodes_lru.pop_back();
    }
  }

  bool FindSubtreeNode(
      std::uint64_t node_id, std::uint64_t hash_hi, std::uint64_t hash_lo, std::uint32_t visible_children,
      float subpixel_y, GskRenderNode*& out_node
  ) {
    const auto found = subtree_nodes_map.find(node_id);
    if (found != subtree_nodes_map.end()) {
      auto entry = found->second;
      if (entry->hash_hi == hash_hi && entry->hash_lo == hash_lo && entry->visible_children == visible_children &&
          entry->subpixel_y == subpixel_y) {
        subtree_nodes_lru.splice(subtree_nodes_lru.begin(), subtree_nodes_lru, entry);
        out_node = entry->node;
        ++stats.subtree_node_hits;
        return true;
      }
    }
    ++stats.subtree_node_misses;
    return false;
  }

  void StoreSubtreeNode(
      std::uint64_t node_id, std::uint64_t hash_hi, std::uint64_t hash_lo, std::uint32_t visible_children,
      float subpixel_y, GskRenderNode* node, std::uint64_t bytes
  ) {
    if (bytes > kSubtreeNodeBudget) {
      return;
    }
    if (const auto existing = subtree_nodes_map.find(node_id); existing != subtree_nodes_map.end()) {
      auto entry = existing->second;
      subtree_node_bytes -= entry->bytes;
      if (entry->node != nullptr) {
        gsk_render_node_unref(entry->node);
      }
      entry->hash_hi = hash_hi;
      entry->hash_lo = hash_lo;
      entry->visible_children = visible_children;
      entry->subpixel_y = subpixel_y;
      entry->node = node != nullptr ? gsk_render_node_ref(node) : nullptr;
      entry->bytes = bytes;
      subtree_nodes_lru.splice(subtree_nodes_lru.begin(), subtree_nodes_lru, entry);
      subtree_node_bytes += bytes;
    } else {
      subtree_nodes_lru.push_front({
          node_id,
          hash_hi,
          hash_lo,
          visible_children,
          subpixel_y,
          node != nullptr ? gsk_render_node_ref(node) : nullptr,
          bytes,
      });
      subtree_nodes_map.emplace(node_id, subtree_nodes_lru.begin());
      subtree_node_bytes += bytes;
    }
    while (subtree_nodes_lru.size() > kMaxSubtreeNodes || subtree_node_bytes > kSubtreeNodeBudget) {
      SubtreeNodeEntry& victim = subtree_nodes_lru.back();
      subtree_node_bytes -= victim.bytes;
      if (victim.node != nullptr) {
        gsk_render_node_unref(victim.node);
      }
      subtree_nodes_map.erase(victim.node_id);
      subtree_nodes_lru.pop_back();
    }
  }

  CachedImage* EnsureImageEntry(const RasterImage& image) {
    const auto identity = RasterImageIdentity(image);
    if (identity == 0) return nullptr;
    if (const auto existing = images_map.find(identity); existing != images_map.end()) {
      images_lru.splice(images_lru.begin(), images_lru, existing->second);
      ++stats.image_hits;
      return &(*existing->second);
    }
    ++stats.image_misses;
    GdkPixbuf* pixbuf = std::visit([](const auto& value) {
      if constexpr (std::same_as<std::decay_t<decltype(value)>, Bitmap>) {
        return CreateBitmapPixbuf(value);
      } else {
        return DecodeImage(value);
      }
    }, image);
    if (!pixbuf) return nullptr;
    // Retain the immutable GdkTexture directly for GPU GSK draws; download to Cairo lazily if needed.
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    ::GdkTexture* texture = gdk_texture_new_for_pixbuf(pixbuf);
    G_GNUC_END_IGNORE_DEPRECATIONS
    g_object_unref(pixbuf);
    if (!texture) return nullptr;

    const auto bytes = static_cast<std::uint64_t>(gdk_texture_get_width(texture)) *
                       static_cast<std::uint64_t>(gdk_texture_get_height(texture)) * 4ULL;
    while (!images_lru.empty() && (images_lru.size() >= kMaxImages || image_cache_bytes + bytes > kImageCacheBudget)) {
      CachedImage& victim = images_lru.back();
      image_cache_bytes -= victim.bytes;
      if (victim.texture != nullptr) {
        g_object_unref(victim.texture);
      }
      images_map.erase(victim.identity);
      images_lru.pop_back();
    }
    images_lru.push_front({identity, texture, {nullptr, cairo_surface_destroy}, bytes});
    images_map.emplace(identity, images_lru.begin());
    image_cache_bytes += bytes;
    return &images_lru.front();
  }

  ::GdkTexture* ImageTextureFor(const RasterImage& image) {
    CachedImage* entry = EnsureImageEntry(image);
    return entry ? entry->texture : nullptr;
  }

  cairo_surface_t* ImageSurfaceFor(const RasterImage& image) {
    CachedImage* entry = EnsureImageEntry(image);
    if (!entry || !entry->texture) return nullptr;
    if (!entry->surface) {
      const int width = gdk_texture_get_width(entry->texture);
      const int height = gdk_texture_get_height(entry->texture);
      std::unique_ptr<cairo_surface_t, decltype(&cairo_surface_destroy)> surface(
          cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height), cairo_surface_destroy);
      if (cairo_surface_status(surface.get()) != CAIRO_STATUS_SUCCESS) {
        return nullptr;
      }
      const int stride = cairo_image_surface_get_stride(surface.get());
      gdk_texture_download(entry->texture, cairo_image_surface_get_data(surface.get()), stride);
      cairo_surface_mark_dirty(surface.get());
      entry->surface = std::move(surface);
    }
    return entry->surface.get();
  }

  cairo_surface_t* FindShadowMask(const ShadowMaskKey& key) {
    if (const auto found = shadow_masks_map.find(key); found != shadow_masks_map.end()) {
      shadow_masks_lru.splice(shadow_masks_lru.begin(), shadow_masks_lru, found->second);
      ++stats.shadow_mask_hits;
      return found->second->surface;
    }
    ++stats.shadow_mask_misses;
    return nullptr;
  }

  void StoreShadowMask(const ShadowMaskKey& key, cairo_surface_t* surface, std::uint64_t bytes) {
    while (!shadow_masks_lru.empty() &&
           (shadow_masks_lru.size() >= kMaxShadowMasks || shadow_mask_bytes + bytes > kShadowMaskBudget)) {
      ShadowMaskEntry& victim = shadow_masks_lru.back();
      shadow_mask_bytes -= victim.bytes;
      cairo_surface_destroy(victim.surface);
      shadow_masks_map.erase(&victim.key);
      shadow_masks_lru.pop_back();
    }
    shadow_masks_lru.push_front({key, surface, bytes});
    shadow_masks_map.emplace(&shadow_masks_lru.front().key, shadow_masks_lru.begin());
    shadow_mask_bytes += bytes;
  }

  cairo_surface_t* FindPathShadowMask(const PathShadowMaskKey& key) {
    if (const auto found = path_shadow_masks_map.find(key); found != path_shadow_masks_map.end()) {
      path_shadow_masks_lru.splice(path_shadow_masks_lru.begin(), path_shadow_masks_lru, found->second);
      ++stats.shadow_mask_hits;
      return found->second->surface;
    }
    ++stats.shadow_mask_misses;
    return nullptr;
  }

  void StorePathShadowMask(PathShadowMaskKey key, cairo_surface_t* surface, std::uint64_t bytes) {
    while (!path_shadow_masks_lru.empty() &&
           (path_shadow_masks_lru.size() >= kMaxPathShadowMasks ||
            path_shadow_mask_bytes + bytes > kPathShadowMaskBudget)) {
      PathShadowMaskEntry& victim = path_shadow_masks_lru.back();
      path_shadow_mask_bytes -= victim.bytes;
      cairo_surface_destroy(victim.surface);
      path_shadow_masks_map.erase(&victim.key);
      path_shadow_masks_lru.pop_back();
    }
    path_shadow_masks_lru.push_front({std::move(key), surface, bytes});
    path_shadow_masks_map.emplace(&path_shadow_masks_lru.front().key, path_shadow_masks_lru.begin());
    path_shadow_mask_bytes += bytes;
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
      const TextRunKeyView view{text, style.font, style.decoration, shaping};
      if (const auto hit = text_runs_map.find(view); hit != text_runs_map.end()) {
        text_runs_lru.splice(text_runs_lru.begin(), text_runs_lru, hit->second);
        ++stats.text_run_hits;
        return hit->second->layout;
      }
    }
    ++stats.text_run_misses;
    std::shared_ptr<PangoLayout> layout(CreateTextLayout(context), g_object_unref);
    ConfigureLayout(layout.get(), text, style, std::numeric_limits<float>::infinity(),
                    {.shaping = shaping, .wrap = TextWrap::NoWrap});
    if (cacheable) {
      while (text_runs_lru.size() >= kMaxTextRuns) {
        text_runs_map.erase(&text_runs_lru.back().key);
        text_runs_lru.pop_back();
      }
      text_runs_lru.push_front({{std::string(text), style.font, style.decoration, shaping}, layout});
      text_runs_map.emplace(&text_runs_lru.front().key, text_runs_lru.begin());
    }
    return layout;
  }

  // Returns the shaped layout for these exact measure inputs, creating it once
  // and reusing it across frames; measurement and painting both go through
  // this cache because virtual lists re-run their item factories every frame.
  ScopedTextLayout TextLayoutFor(const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options) {
    const TextLayoutCacheKeyView view{text, style, max_width, options};
    if (const auto hit = text_layouts_map.find(view); hit != text_layouts_map.end()) {
      text_layouts_lru.splice(text_layouts_lru.begin(), text_layouts_lru, hit->second);
      ++stats.text_layout_hits;
      return ScopedTextLayout::Cached(*hit->second);
    }
    ++stats.text_layout_misses;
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
    while (!text_layouts_lru.empty() &&
           (text_layout_bytes + entry.bytes > paragraph_cache_budget ||
               text_layouts_lru.size() >= kMaxTextLayouts)) {
      TextLayoutCacheEntry& victim = text_layouts_lru.back();
      text_layout_bytes -= victim.bytes;
      if (victim.layout != nullptr) {
        g_object_unref(victim.layout);
      }
      text_layouts_map.erase(&victim.key);
      text_layouts_lru.pop_back();
    }
    text_layouts_lru.push_front(std::move(entry));
    text_layouts_map.emplace(&text_layouts_lru.front().key, text_layouts_lru.begin());
    text_layout_bytes += text_layouts_lru.front().bytes;
    owned_layout.release();
    return ScopedTextLayout::Cached(text_layouts_lru.front());
  }

  PangoContext* context = nullptr;
  std::list<CachedImage> images_lru;
  std::unordered_map<std::uint64_t, std::list<CachedImage>::iterator> images_map;
  std::vector<CachedExternalTexture> external_textures;
  LinuxBackdrop backdrop;
  std::list<ShadowMaskEntry> shadow_masks_lru;
  std::unordered_map<const ShadowMaskKey*, std::list<ShadowMaskEntry>::iterator, ShadowMaskKeyHash, ShadowMaskKeyEqual>
      shadow_masks_map;
  std::list<PathShadowMaskEntry> path_shadow_masks_lru;
  std::unordered_map<const PathShadowMaskKey*, std::list<PathShadowMaskEntry>::iterator, PathShadowMaskKeyHash,
                     PathShadowMaskKeyEqual>
      path_shadow_masks_map;
  std::vector<unsigned char> blur_scratch;
  std::list<TextLayoutCacheEntry> text_layouts_lru;
  std::unordered_map<const TextLayoutCacheKey*, std::list<TextLayoutCacheEntry>::iterator, TextLayoutKeyHash,
                     TextLayoutKeyEqual>
      text_layouts_map;
  std::list<CachedTextRun> text_runs_lru;
  std::unordered_map<const TextRunKey*, std::list<CachedTextRun>::iterator, TextRunKeyHash, TextRunKeyEqual>
      text_runs_map;
  std::list<FontMetricsEntry> font_metrics_lru;
  std::unordered_map<const Font*, std::list<FontMetricsEntry>::iterator, FontKeyHash, FontKeyEqual> font_metrics_map;
  std::list<DrawingNodeEntry> drawing_nodes_lru;
  std::unordered_map<DrawingNodeKey, std::list<DrawingNodeEntry>::iterator, DrawingNodeKeyHash> drawing_nodes_map;
  std::list<SubtreeNodeEntry> subtree_nodes_lru;
  std::unordered_map<std::uint64_t, std::list<SubtreeNodeEntry>::iterator> subtree_nodes_map;
  std::vector<SubtreePlan> subtree_plans;
  LinuxRenderer::CacheStats stats;
  guint font_map_serial = 0;
  float cached_node_scale = 1.0F;
  std::uint64_t shadow_mask_bytes = 0;
  std::uint64_t path_shadow_mask_bytes = 0;
  std::uint64_t image_cache_bytes = 0;
  std::uint64_t text_layout_bytes = 0;
  std::uint64_t drawing_node_bytes = 0;
  std::uint64_t subtree_node_bytes = 0;
  static constexpr std::uint64_t kImageCacheBudget = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxImages = 128;
  static constexpr std::uint64_t kShadowMaskBudget = 32 * 1024 * 1024;
  static constexpr std::uint64_t kPathShadowMaskBudget = 32 * 1024 * 1024;
  static constexpr std::size_t kMaxShadowMasks = 128;
  static constexpr std::size_t kMaxPathShadowMasks = 64;
  static constexpr std::size_t kMaxTextLayouts = 512;
  static constexpr std::size_t kMaxTextRuns = 512;
  static constexpr std::size_t kMaxTextRunBytes = 512;
  static constexpr std::size_t kMaxFontMetrics = 128;
  static constexpr std::uint64_t kDrawingNodeBudget = 16 * 1024 * 1024;
  static constexpr std::size_t kMaxDrawingNodes = 1024;
  static constexpr std::uint64_t kSubtreeNodeBudget = 16 * 1024 * 1024;
  static constexpr std::size_t kMaxSubtreeNodes = 512;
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
    const int previous_width = pango_layout_get_width(layout);
    const bool widened =
        !prepared && command.options.wrap == TextWrap::NoWrap && PangoUnits(logical.width) < command.rect.width;
    if (widened) {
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
    if (widened) {
      pango_layout_set_width(layout, previous_width);
    }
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
    if (cairo_surface_t* cached = impl_.FindShadowMask(key)) {
      return cached;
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
    impl_.StoreShadowMask(key, blurred, bytes);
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
    LinuxRenderer::Impl::PathShadowMaskKey key{
        command.path,
        command.fill_rule,
        command.blur_radius,
        device_scale_,
    };
    if (cairo_surface_t* cached = impl_.FindPathShadowMask(key)) {
      return cached;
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
    impl_.StorePathShadowMask(std::move(key), blurred, bytes);
    return blurred;
  }

  LinuxRenderer::Impl& impl_;
  cairo_t* context_;
  float device_scale_ = 1.0F;
};

GdkRGBA ToGdkRgba(Color color) noexcept {
  return GdkRGBA{color.red, color.green, color.blue, color.alpha};
}

graphene_rect_t GrapheneRect(Rect rect) noexcept {
  graphene_rect_t result;
  graphene_rect_init(&result, rect.x, rect.y, rect.width, rect.height);
  return result;
}

GskRoundedRect MakeRoundedRect(Rect rect, float corner_radius) noexcept {
  const graphene_rect_t bounds = GrapheneRect(rect);
  const float radius = std::clamp(corner_radius, 0.0F, std::min(rect.width, rect.height) * 0.5F);
  GskRoundedRect rounded;
  gsk_rounded_rect_init_from_rect(&rounded, &bounds, radius);
  gsk_rounded_rect_normalize(&rounded);
  return rounded;
}

GskRoundedRect MakeRoundedRect(Rect rect, CornerRadii radii) noexcept {
  const graphene_rect_t bounds = GrapheneRect(rect);
  const graphene_size_t top_left{std::max(0.0F, radii.top_left), std::max(0.0F, radii.top_left)};
  const graphene_size_t top_right{std::max(0.0F, radii.top_right), std::max(0.0F, radii.top_right)};
  const graphene_size_t bottom_right{std::max(0.0F, radii.bottom_right), std::max(0.0F, radii.bottom_right)};
  const graphene_size_t bottom_left{std::max(0.0F, radii.bottom_left), std::max(0.0F, radii.bottom_left)};
  GskRoundedRect rounded;
  gsk_rounded_rect_init(&rounded, &bounds, &top_left, &top_right, &bottom_right, &bottom_left);
  gsk_rounded_rect_normalize(&rounded);
  return rounded;
}

bool RectIntersects(Rect first, Rect second) noexcept {
  if (first.IsEmpty() || second.IsEmpty()) {
    return false;
  }
  return first.x <= second.x + second.width && first.x + first.width >= second.x &&
         first.y <= second.y + second.height && first.y + first.height >= second.y;
}

bool RectCovers(Rect outer, Rect inner) noexcept {
  if (outer.IsEmpty() || inner.IsEmpty()) {
    return false;
  }
  return outer.x <= inner.x && outer.y <= inner.y && outer.x + outer.width >= inner.x + inner.width &&
         outer.y + outer.height >= inner.y + inner.height;
}

bool DrawingIsCacheable(const Drawing& drawing) noexcept {
  if (drawing.Commands().empty()) {
    return true;
  }
  if (drawing.Revision() == 0 || drawing.HasExternalTextureCommands() || BackdropAccess::HasCommands(drawing)) {
    return false;
  }
  return std::ranges::none_of(drawing.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<PlacePlatformViewCommand>(command);
  });
}

std::size_t RasterCommandCount(const Drawing& drawing) noexcept {
  std::size_t count = 0;
  for (const PaintCommand& command : drawing.Commands()) {
    if (!std::holds_alternative<PlacePlatformViewCommand>(command)) {
      ++count;
    }
  }
  return count;
}

std::uint64_t EstimateDrawingBytes(const Drawing& drawing) noexcept {
  return 256ULL + static_cast<std::uint64_t>(drawing.Commands().size()) * 128ULL;
}

std::uint64_t EstimateSubtreeBytes(const LinuxRenderer::Impl::SubtreePlan& plan) noexcept {
  const std::uint64_t commands =
      plan.end_command >= plan.first_command ? static_cast<std::uint64_t>(plan.end_command - plan.first_command) : 0ULL;
  return 512ULL + static_cast<std::uint64_t>(plan.visible_children) * 64ULL + commands * 64ULL;
}

void PrepareSubtreePlans(const RenderNode& root, std::vector<LinuxRenderer::Impl::SubtreePlan>& plans) {
  plans.clear();
  std::size_t cursor = 0;
  const auto visit = [&](auto&& self, const RenderNode& node) -> std::size_t {
    const std::size_t index = plans.size();
    plans.emplace_back();
    const std::size_t first_command = cursor;
    cursor += RasterCommandCount(node.content);

    bool cacheable = node.id != 0 && DrawingIsCacheable(node.content) && DrawingIsCacheable(node.foreground);
    Fingerprint128 fingerprint;
    fingerprint.Mix(node.id);
    fingerprint.Mix(node.content.Revision());
    fingerprint.Mix(node.content.Commands().size());
    fingerprint.MixRect(node.content.Bounds());
    fingerprint.Mix(node.foreground.Revision());
    fingerprint.Mix(node.foreground.Commands().size());
    fingerprint.MixRect(node.foreground.Bounds());
    fingerprint.Mix(node.child_clips.size());
    for (const RenderClip& clip : node.child_clips) {
      fingerprint.MixClip(clip);
    }
    fingerprint.MixTransform(node.children_transform);

    std::uint32_t visible_children = 0;
    for (const RenderNode* child : node.children) {
      if (child == nullptr) continue;
      const float opacity = std::clamp(child->opacity, 0.0F, 1.0F);
      if (!child->visible || opacity <= 0.0F) continue;
      ++visible_children;
      const std::size_t child_index = self(self, *child);
      const auto& child_plan = plans[child_index];
      cacheable = cacheable && child_plan.cacheable;
      fingerprint.Mix(child->id);
      fingerprint.MixFloat(child->offset.x);
      fingerprint.MixFloat(child->offset.y);
      fingerprint.MixTransform(child->transform);
      fingerprint.MixFloat(opacity);
      fingerprint.Mix(child_plan.hash_hi);
      fingerprint.Mix(child_plan.hash_lo);
    }

    cursor += RasterCommandCount(node.foreground);
    auto& plan = plans[index];
    plan.cacheable = cacheable;
    plan.hash_hi = fingerprint.hi;
    plan.hash_lo = fingerprint.lo;
    plan.visible_children = visible_children;
    plan.first_command = first_command;
    plan.end_command = cursor;
    plan.next_sibling_plan = plans.size();
    return index;
  };
  if (root.visible && std::clamp(root.opacity, 0.0F, 1.0F) > 0.0F) {
    visit(visit, root);
  }
}

bool SurfaceIsFullyOpaque(cairo_surface_t* surface) noexcept {
  if (!surface || cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE) {
    return false;
  }
  cairo_surface_flush(surface);
  const int width = cairo_image_surface_get_width(surface);
  const int height = cairo_image_surface_get_height(surface);
  const int stride = cairo_image_surface_get_stride(surface);
  const auto* data = cairo_image_surface_get_data(surface);
  for (int y = 0; y < height; ++y) {
    const auto* row = reinterpret_cast<const std::uint32_t*>(data + y * stride);
    for (int x = 0; x < width; ++x) {
      if ((row[x] >> 24U) != 0xFFU) {
        return false;
      }
    }
  }
  return true;
}

GdkTexture* WrapCairoSurfaceTexture(cairo_surface_t* surface) {
  cairo_surface_flush(surface);
  const int width = cairo_image_surface_get_width(surface);
  const int height = cairo_image_surface_get_height(surface);
  const int stride = cairo_image_surface_get_stride(surface);
  GBytes* bytes = g_bytes_new_with_free_func(
      cairo_image_surface_get_data(surface), static_cast<std::size_t>(stride) * static_cast<std::size_t>(height),
      [](void* raw) { cairo_surface_destroy(static_cast<cairo_surface_t*>(raw)); },
      cairo_surface_reference(surface));
  GdkTexture* texture = gdk_memory_texture_new(width, height, GDK_MEMORY_DEFAULT, bytes, stride);
  g_bytes_unref(bytes);
  return texture;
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

struct SplitTranslationY {
  float int_y = 0.0F;
  float subpixel_y = 0.0F;
};

// Splits a vertical pure-translation step into an exact integer component pushed onto GtkSnapshot
// and a normalized fractional phase in [0, 1) carried into child geometry/caches. This guarantees
// GTK4 never sees a 2D_TRANSLATE GskTransformNode with fractional dy (working around GTK 4.22.5's
// gsk_transform_node_diff integer-truncation bug when dx is integer and dy is fractional).
SplitTranslationY SplitSubpixelY(float current_subpixel_y, float dy) noexcept {
  const double total_y = static_cast<double>(current_subpixel_y) + static_cast<double>(dy);
  if (!std::isfinite(total_y)) {
    return {0.0F, 0.0F};
  }
  double int_y = std::floor(total_y);
  float frac_y = static_cast<float>(total_y - int_y);
  if (frac_y >= 1.0F) {
    int_y += 1.0;
    frac_y = 0.0F;
  } else if (frac_y <= 0.0F) {
    frac_y = 0.0F;
  }
  const float int_y_f = static_cast<float>(int_y);
  return {int_y_f == 0.0F ? 0.0F : int_y_f, frac_y == 0.0F ? 0.0F : frac_y};
}

Rect ShiftRectY(Rect rect, float dy) noexcept {
  return dy == 0.0F ? rect : Rect{rect.x, rect.y + dy, rect.width, rect.height};
}

bool HasNonTranslateLinear(const Transform2D& transform) noexcept {
  return transform.m11 != 1.0F || transform.m12 != 0.0F || transform.m21 != 0.0F || transform.m22 != 1.0F;
}

void ApplySnapshotTransform(GtkSnapshot* snapshot, const Transform2D& transform) {
  if (transform.IsIdentity()) {
    return;
  }
  // Keep 2D transforms in GSK's 2D categories instead of falling back to an opaque 3D matrix node.
  if (transform.m12 == 0.0F && transform.m21 == 0.0F) {
    if (transform.translate_x != 0.0F || transform.translate_y != 0.0F) {
      graphene_point_t offset;
      graphene_point_init(&offset, transform.translate_x, transform.translate_y);
      gtk_snapshot_translate(snapshot, &offset);
    }
    if (transform.m11 != 1.0F || transform.m22 != 1.0F) {
      gtk_snapshot_scale(snapshot, transform.m11, transform.m22);
    }
    return;
  }
#if GTK_CHECK_VERSION(4, 20, 0)
  GskTransform* affine = gsk_transform_matrix_2d(
      nullptr,
      transform.m11,
      transform.m12,
      transform.m21,
      transform.m22,
      transform.translate_x,
      transform.translate_y
  );
  gtk_snapshot_transform(snapshot, affine);
  gsk_transform_unref(affine);
#else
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
#endif
}

GskPath* CreateGskPath(const Path& path, float offset_y = 0.0F) {
  GskPathBuilder* builder = gsk_path_builder_new();
  for (const PathElement& element : InternalAccess::Elements(path)) {
    switch (element.verb) {
    case PathVerb::MoveTo:
      gsk_path_builder_move_to(builder, element.points[0].x, element.points[0].y + offset_y);
      break;
    case PathVerb::LineTo:
      gsk_path_builder_line_to(builder, element.points[0].x, element.points[0].y + offset_y);
      break;
    case PathVerb::QuadraticTo:
      gsk_path_builder_quad_to(
          builder,
          element.points[0].x,
          element.points[0].y + offset_y,
          element.points[1].x,
          element.points[1].y + offset_y
      );
      break;
    case PathVerb::CubicTo:
      gsk_path_builder_cubic_to(
          builder,
          element.points[0].x,
          element.points[0].y + offset_y,
          element.points[1].x,
          element.points[1].y + offset_y,
          element.points[2].x,
          element.points[2].y + offset_y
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
    if (isolated) cairo_push_group(context_);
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

class LocalBackdropCapturePainter final {
public:
  LocalBackdropCapturePainter(
      LinuxRenderer::Impl& impl, cairo_t* context, std::size_t slice_first, RasterRange capture_range,
      Rect logical_capture, const BackdropReplayBounds& replay_bounds
  )
      : impl_(impl),
        context_(context),
        slice_first_(slice_first),
        capture_range_(capture_range),
        logical_capture_(logical_capture),
        replay_bounds_(replay_bounds),
        painter_(impl, context) {}

  void Draw(const RenderNode& root) {
    if (!root.visible || std::clamp(root.opacity, 0.0F, 1.0F) <= 0.0F || impl_.subtree_plans.empty()) {
      return;
    }
    DrawNode(root, 0);
  }

private:
  void DrawNode(const RenderNode& node, std::size_t plan_index) {
    const auto& plan = impl_.subtree_plans[plan_index];
    if (plan.end_command <= capture_range_.first || plan.first_command >= capture_range_.end) {
      cursor_ = plan.end_command;
      return;
    }
    const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
    cairo_save(context_);
    cairo_translate(context_, node.offset.x, node.offset.y);
    Transform(node.transform);
    const bool isolated = opacity < 1.0F;
    if (isolated) cairo_push_group(context_);
    ReplayDrawing(node.content);
    cairo_save(context_);
    for (const auto& clip : node.child_clips) {
      std::visit([this](const auto& value) { Clip(value); }, clip);
    }
    Transform(node.children_transform);
    std::size_t child_plan = plan_index + 1;
    for (const auto* child : node.children) {
      if (child == nullptr) continue;
      if (!child->visible || std::clamp(child->opacity, 0.0F, 1.0F) <= 0.0F) continue;
      DrawNode(*child, child_plan);
      child_plan = impl_.subtree_plans[child_plan].next_sibling_plan;
    }
    cairo_restore(context_);
    ReplayDrawing(node.foreground);
    if (isolated) {
      cairo_pop_group_to_source(context_);
      cairo_paint_with_alpha(context_, opacity);
    }
    cairo_restore(context_);
  }

  void Transform(const Transform2D& value) {
    if (value.IsIdentity()) return;
    const cairo_matrix_t matrix{value.m11, value.m12, value.m21, value.m22, value.translate_x, value.translate_y};
    cairo_transform(context_, &matrix);
  }

  template <class ClipCommand> void Clip(const ClipCommand& command) {
    cairo_new_path(context_);
    if constexpr (std::same_as<ClipCommand, PushClipCommand>) {
      AppendPath(context_, Path::RoundedRect(command.rect, CornerRadii{command.corner_radius}));
      cairo_set_fill_rule(context_, CAIRO_FILL_RULE_WINDING);
    } else {
      AppendPath(context_, command.path);
      cairo_set_fill_rule(
          context_,
          command.fill_rule == PathFillRule::EvenOdd ? CAIRO_FILL_RULE_EVEN_ODD : CAIRO_FILL_RULE_WINDING
      );
    }
    cairo_clip(context_);
  }

  void ReplayDrawing(const Drawing& drawing) {
    for (const PaintCommand& command : drawing.Commands()) {
      if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
      const auto index = cursor_++;
      const bool in_range = index >= capture_range_.first && index < capture_range_.end;
      std::visit(
          [&](const auto& value) {
            using Command = std::decay_t<decltype(value)>;
            if constexpr (std::same_as<Command, PushClipCommand> || std::same_as<Command, PushPathClipCommand>) {
              cairo_save(context_);
              Clip(value);
            } else if constexpr (std::same_as<Command, PushTransformCommand>) {
              cairo_save(context_);
              Transform(value.transform);
            } else if constexpr (std::same_as<Command, PopClipCommand> || std::same_as<Command, PopTransformCommand>) {
              cairo_restore(context_);
            } else if (in_range) {
              if constexpr (CairoPaintCommand<Command>) {
                const std::size_t slot = index - slice_first_;
                if (slot < replay_bounds_.ordinary.size() &&
                    !RectIntersects(replay_bounds_.ordinary[slot].bounds, logical_capture_)) {
                  return;
                }
                if constexpr (std::same_as<Command, DrawTextCommand>) {
                  painter_.Draw(value, InternalAccess::TextLayoutForPaint(drawing, command));
                } else {
                  painter_.Draw(value);
                }
              }
            }
          },
          command
      );
    }
  }

  LinuxRenderer::Impl& impl_;
  cairo_t* context_;
  std::size_t slice_first_;
  RasterRange capture_range_;
  Rect logical_capture_;
  const BackdropReplayBounds& replay_bounds_;
  CairoCommandPainter painter_;
  std::size_t cursor_ = 0;
};

void EmitBackdropDraw(
    GtkSnapshot* snapshot, const BackdropDraw& draw, GdkTexture* texture, const graphene_rect_t& tex_bounds
) {
  if (texture == nullptr) return;
  const auto& command = *draw.command;
  const CornerRadii& radii = command.corner_radii;
  const bool rounded =
      radii.top_left > 0.0F || radii.top_right > 0.0F || radii.bottom_right > 0.0F || radii.bottom_left > 0.0F;
  if (draw.clip.has_value()) {
    const graphene_rect_t outer = GrapheneRect(*draw.clip);
    gtk_snapshot_push_clip(snapshot, &outer);
  }
  if (!HasNonTranslateLinear(draw.transform)) {
    // Shift pure-translation backdrop clips into world coordinates directly so GTK never emits a
    // fractional-Y 2D_TRANSLATE GskTransformNode pair around the already-world-space texture.
    const Rect shifted{
        command.rect.x + draw.transform.translate_x,
        command.rect.y + draw.transform.translate_y,
        command.rect.width,
        command.rect.height,
    };
    if (rounded) {
      const GskRoundedRect clip = MakeRoundedRect(shifted, radii);
      gtk_snapshot_push_rounded_clip(snapshot, &clip);
    } else {
      const graphene_rect_t clip = GrapheneRect(shifted);
      gtk_snapshot_push_clip(snapshot, &clip);
    }
    gtk_snapshot_append_texture(snapshot, texture, &tex_bounds);
    gtk_snapshot_pop(snapshot);
  } else if (const auto inverse = InverseTransform(draw.transform); inverse.has_value()) {
    gtk_snapshot_save(snapshot);
    ApplySnapshotTransform(snapshot, draw.transform);
    if (rounded) {
      const GskRoundedRect clip = MakeRoundedRect(command.rect, radii);
      gtk_snapshot_push_rounded_clip(snapshot, &clip);
    } else {
      const graphene_rect_t clip = GrapheneRect(command.rect);
      gtk_snapshot_push_clip(snapshot, &clip);
    }
    gtk_snapshot_save(snapshot);
    ApplySnapshotTransform(snapshot, *inverse);
    gtk_snapshot_append_texture(snapshot, texture, &tex_bounds);
    gtk_snapshot_restore(snapshot);
    gtk_snapshot_pop(snapshot);
    gtk_snapshot_restore(snapshot);
  }
  if (draw.clip.has_value()) {
    gtk_snapshot_pop(snapshot);
  }
}

class SnapshotScenePainter final {
public:
  SnapshotScenePainter(LinuxRenderer::Impl& impl, GtkSnapshot* snapshot, const LinuxPlatformViews* platform_views)
      : impl_(impl), snapshot_(snapshot), platform_views_(platform_views) {}

  void Prepare(const RenderScene& scene) {
    if (scene.root != nullptr) {
      PrepareSubtreePlans(*scene.root, impl_.subtree_plans);
    } else {
      impl_.subtree_plans.clear();
    }
    prepared_ = true;
  }

  void Draw(const RenderScene& scene, std::optional<RasterRange> range = std::nullopt) {
    if (!prepared_) {
      Prepare(scene);
    }
    range_ = range;
    cursor_ = 0;
    subpixel_y_ = 0.0F;
    if (scene.root != nullptr && scene.root->visible && std::clamp(scene.root->opacity, 0.0F, 1.0F) > 0.0F &&
        !impl_.subtree_plans.empty()) {
      DrawNode(*scene.root, 0);
    }
  }

private:
  struct CairoBatch {
    const Drawing& drawing;
    std::vector<const PaintCommand*> commands;
    Rect bounds;
  };

  void ApplyNodeTransform(Point offset, const Transform2D& transform) {
    if (!HasNonTranslateLinear(transform)) {
      const float dx = offset.x + transform.translate_x;
      const float dy = offset.y + transform.translate_y;
      const SplitTranslationY split = SplitSubpixelY(subpixel_y_, dy);
      if (dx != 0.0F || split.int_y != 0.0F) {
        const graphene_point_t pt{dx, split.int_y};
        gtk_snapshot_translate(snapshot_, &pt);
      }
      subpixel_y_ = split.subpixel_y;
      return;
    }
    // Flush pending vertical subpixel phase before a non-translate linear transform because
    // T(0, subpixel_y) * M does not commute with M * T(0, subpixel_y). The combined snapshot
    // transform becomes 2D_AFFINE / 2D rather than 2D_TRANSLATE, so GTK4 diff stays exact.
    const float tx = offset.x;
    const float ty = static_cast<float>(static_cast<double>(subpixel_y_) + static_cast<double>(offset.y));
    if (tx != 0.0F || ty != 0.0F) {
      const graphene_point_t pt{tx, ty};
      gtk_snapshot_translate(snapshot_, &pt);
    }
    ApplySnapshotTransform(snapshot_, transform);
    subpixel_y_ = 0.0F;
  }

  void DrawNode(const RenderNode& node, std::size_t plan_index) {
    const auto& plan = impl_.subtree_plans[plan_index];
    if (range_ && (plan.end_command <= range_->first || plan.first_command >= range_->end)) {
      cursor_ = plan.end_command;
      return;
    }
    const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
    const float saved_subpixel_y = subpixel_y_;
    gtk_snapshot_save(snapshot_);
    ApplyNodeTransform(node.offset, node.transform);
    if (opacity < 1.0F) {
      gtk_snapshot_push_opacity(snapshot_, opacity);
    }

    const bool full_node = !range_ || (plan.first_command >= range_->first && plan.end_command <= range_->end);
    if (full_node && plan.cacheable && !node.children.empty()) {
      GskRenderNode* cached = nullptr;
      if (impl_.FindSubtreeNode(node.id, plan.hash_hi, plan.hash_lo, plan.visible_children, subpixel_y_, cached)) {
        if (cached != nullptr) {
          gtk_snapshot_append_node(snapshot_, cached);
        }
        cursor_ = plan.end_command;
      } else {
        GtkSnapshot* local = gtk_snapshot_new();
        GtkSnapshot* saved_snapshot = std::exchange(snapshot_, local);
        std::optional<RasterRange> saved_range = std::exchange(range_, std::nullopt);
        try {
          DrawNodeInner(node, plan_index);
        } catch (...) {
          snapshot_ = saved_snapshot;
          range_ = saved_range;
          g_object_unref(local);
          if (opacity < 1.0F) {
            gtk_snapshot_pop(snapshot_);
          }
          gtk_snapshot_restore(snapshot_);
          subpixel_y_ = saved_subpixel_y;
          throw;
        }
        snapshot_ = saved_snapshot;
        range_ = saved_range;
        cursor_ = plan.end_command;
        GskRenderNode* built = gtk_snapshot_free_to_node(local);
        impl_.StoreSubtreeNode(
            node.id, plan.hash_hi, plan.hash_lo, plan.visible_children, subpixel_y_, built, EstimateSubtreeBytes(plan)
        );
        if (built != nullptr) {
          gtk_snapshot_append_node(snapshot_, built);
          gsk_render_node_unref(built);
        }
      }
    } else {
      DrawNodeInner(node, plan_index);
    }

    if (opacity < 1.0F) {
      gtk_snapshot_pop(snapshot_);
    }
    gtk_snapshot_restore(snapshot_);
    subpixel_y_ = saved_subpixel_y;
  }

  void DrawNodeInner(const RenderNode& node, std::size_t plan_index) {
    ReplayDrawing(node.id, node.content, false);
    for (const RenderClip& clip : node.child_clips) {
      std::visit([this](const auto& value) { PushClip(value); }, clip);
    }
    const float saved_subpixel_y = subpixel_y_;
    gtk_snapshot_save(snapshot_);
    ApplyNodeTransform(Point{}, node.children_transform);
    std::size_t child_plan = plan_index + 1;
    for (const RenderNode* child : node.children) {
      if (child == nullptr) continue;
      if (!child->visible || std::clamp(child->opacity, 0.0F, 1.0F) <= 0.0F) continue;
      DrawNode(*child, child_plan);
      child_plan = impl_.subtree_plans[child_plan].next_sibling_plan;
    }
    gtk_snapshot_restore(snapshot_);
    subpixel_y_ = saved_subpixel_y;
    for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
      gtk_snapshot_pop(snapshot_);
    }
    ReplayDrawing(node.id, node.foreground, true);
  }

  void ReplayDrawing(std::uint64_t node_id, const Drawing& drawing, bool is_foreground) {
    if (drawing.Commands().empty()) {
      return;
    }
    std::size_t raster_count = 0;
    bool full_drawing = !range_.has_value();
    if (range_) {
      raster_count = RasterCommandCount(drawing);
      if (cursor_ + raster_count <= range_->first || cursor_ >= range_->end) {
        cursor_ += raster_count;
        return;
      }
      full_drawing = cursor_ >= range_->first && cursor_ + raster_count <= range_->end;
    }

    if (full_drawing && node_id != 0 && DrawingIsCacheable(drawing)) {
      const LinuxRenderer::Impl::DrawingNodeKey key{node_id, is_foreground};
      GskRenderNode* cached = nullptr;
      if (impl_.FindDrawingNode(
              key, drawing.Revision(), drawing.Commands().size(), drawing.Bounds(), subpixel_y_, cached
          )) {
        if (cached != nullptr) {
          gtk_snapshot_append_node(snapshot_, cached);
        }
        if (range_) {
          cursor_ += raster_count;
        }
        return;
      }
      GtkSnapshot* local = gtk_snapshot_new();
      GtkSnapshot* saved_snapshot = std::exchange(snapshot_, local);
      std::optional<RasterRange> saved_range = std::exchange(range_, std::nullopt);
      try {
        ReplayDrawingDirect(drawing);
      } catch (...) {
        snapshot_ = saved_snapshot;
        range_ = saved_range;
        g_object_unref(local);
        throw;
      }
      snapshot_ = saved_snapshot;
      range_ = saved_range;
      if (range_) {
        cursor_ += raster_count;
      }
      GskRenderNode* built = gtk_snapshot_free_to_node(local);
      impl_.StoreDrawingNode(
          key, drawing.Revision(), drawing.Commands().size(), drawing.Bounds(), subpixel_y_, built,
          EstimateDrawingBytes(drawing)
      );
      if (built != nullptr) {
        gtk_snapshot_append_node(snapshot_, built);
        gsk_render_node_unref(built);
      }
      return;
    }

    ReplayDrawingDirect(drawing);
  }

  void ReplayDrawingDirect(const Drawing& drawing) {
    CairoBatch batch{drawing, {}, {}};
    batch.commands.reserve(drawing.Commands().size());
    std::vector<float> transform_subpixel_stack;
    const float saved_subpixel_y = subpixel_y_;
    for (const PaintCommand& command : drawing.Commands()) {
      if (range_) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
        const auto index = cursor_++;
        const bool stack_command = std::holds_alternative<PushClipCommand>(command) ||
            std::holds_alternative<PushPathClipCommand>(command) || std::holds_alternative<PopClipCommand>(command) ||
            std::holds_alternative<PushTransformCommand>(command) || std::holds_alternative<PopTransformCommand>(command);
        if (!stack_command && (index < range_->first || index >= range_->end)) continue;
      }
      std::visit(
          [this, &batch, &command, &transform_subpixel_stack](const auto& value) {
            using Value = std::decay_t<decltype(value)>;
            if constexpr (std::same_as<Value, PushTransformCommand>) {
              Flush(batch);
              transform_subpixel_stack.push_back(subpixel_y_);
              gtk_snapshot_save(snapshot_);
              ApplyNodeTransform(Point{}, value.transform);
            } else if constexpr (std::same_as<Value, PopTransformCommand>) {
              Flush(batch);
              gtk_snapshot_restore(snapshot_);
              if (!transform_subpixel_stack.empty()) {
                subpixel_y_ = transform_subpixel_stack.back();
                transform_subpixel_stack.pop_back();
              }
            } else {
              DrawCommand(batch, command, value);
            }
          },
          command
      );
    }
    Flush(batch);
    subpixel_y_ = saved_subpixel_y;
  }

  void AppendSolidRoundedRect(Rect rect, float corner_radius, Color color) {
    if (rect.IsEmpty() || color.alpha <= 0.0F) {
      return;
    }
    const GdkRGBA rgba = ToGdkRgba(color);
    const graphene_rect_t bounds = GrapheneRect(rect);
    const float radius = std::clamp(corner_radius, 0.0F, std::min(rect.width, rect.height) * 0.5F);
    if (radius > 0.0F) {
      const GskRoundedRect rounded = MakeRoundedRect(rect, radius);
      gtk_snapshot_push_rounded_clip(snapshot_, &rounded);
      gtk_snapshot_append_color(snapshot_, &rgba, &bounds);
      gtk_snapshot_pop(snapshot_);
    } else {
      gtk_snapshot_append_color(snapshot_, &rgba, &bounds);
    }
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand& command, const DrawRectCommand& value) {
    if (value.rect.IsEmpty()) {
      return;
    }
    if (const auto* color = std::get_if<Color>(&value.brush.Get())) {
      if (color->alpha <= 0.0F) {
        return;
      }
      Flush(batch);
      AppendSolidRoundedRect(ShiftRectY(value.rect, subpixel_y_), value.corner_radius, *color);
      return;
    }
    QueueCairoCommand(batch, command, value);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const DrawCircleCommand& value) {
    if (value.radius <= 0.0F || value.color.alpha <= 0.0F) {
      return;
    }
    Flush(batch);
    const Rect rect{
        value.center.x - value.radius,
        value.center.y - value.radius + subpixel_y_,
        value.radius * 2.0F,
        value.radius * 2.0F,
    };
    AppendSolidRoundedRect(rect, value.radius, value.color);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand& command, const DrawBorderCommand& value) {
    if (value.rect.IsEmpty() || value.style.width <= 0.0F || value.color.alpha <= 0.0F) {
      return;
    }
    if (!value.style.dash_pattern.empty() || value.style.join != StrokeJoin::Miter ||
        value.style.miter_limit != 4.0F || value.style.width * 2.0F > std::min(value.rect.width, value.rect.height)) {
      QueueCairoCommand(batch, command, value);
      return;
    }
    Flush(batch);
    const GskRoundedRect outline = MakeRoundedRect(ShiftRectY(value.rect, subpixel_y_), value.corner_radius);
    const float widths[4]{value.style.width, value.style.width, value.style.width, value.style.width};
    const GdkRGBA rgba = ToGdkRgba(value.color);
    const GdkRGBA colors[4]{rgba, rgba, rgba, rgba};
    gtk_snapshot_append_border(snapshot_, &outline, widths, colors);
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const DrawShadowCommand& value) {
    const ResolvedShadow resolved = ResolveShadow(value);
    if (resolved.IsEmpty() || value.color.alpha <= 0.0F) {
      return;
    }
    Flush(batch);
    const Rect caster = ShiftRectY(resolved.caster, subpixel_y_);
    if (value.blur_radius <= 0.0F) {
      AppendSolidRoundedRect(caster, resolved.corner_radius, value.color);
      return;
    }
    const GskRoundedRect outline = MakeRoundedRect(caster, resolved.corner_radius);
    const GdkRGBA rgba = ToGdkRgba(value.color);
    // GTK outset shadows use CSS blur-radius (2 * sigma); ResolveShadow supplies sigma = blur_radius / 3.
    gtk_snapshot_append_outset_shadow(
        snapshot_, &outline, &rgba, 0.0F, 0.0F, 0.0F, resolved.standard_deviation * 2.0F
    );
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const DrawImageCommand& value) {
    if (value.destination.IsEmpty() || value.source.IsEmpty() || value.opacity <= 0.0F) {
      return;
    }
    Flush(batch);
    ::GdkTexture* texture = impl_.ImageTextureFor(value.image);
    if (texture == nullptr) {
      return;
    }
    const float image_scale = RasterImageScale(value.image);
    const float scale_x = value.destination.width / (value.source.width * image_scale);
    const float scale_y = value.destination.height / (value.source.height * image_scale);
    const Rect destination = ShiftRectY(value.destination, subpixel_y_);
    const Rect texture_bounds{
        destination.x - value.source.x * image_scale * scale_x,
        destination.y - value.source.y * image_scale * scale_y,
        static_cast<float>(gdk_texture_get_width(texture)) * scale_x,
        static_cast<float>(gdk_texture_get_height(texture)) * scale_y,
    };
    const bool needs_clip =
        texture_bounds.x < destination.x - 0.001F || texture_bounds.y < destination.y - 0.001F ||
        texture_bounds.x + texture_bounds.width > destination.x + destination.width + 0.001F ||
        texture_bounds.y + texture_bounds.height > destination.y + destination.height + 0.001F;
    const float opacity = std::clamp(value.opacity, 0.0F, 1.0F);
    const graphene_rect_t bounds = GrapheneRect(texture_bounds);
    if (needs_clip) {
      const graphene_rect_t clip = GrapheneRect(destination);
      gtk_snapshot_push_clip(snapshot_, &clip);
    }
    if (opacity < 1.0F) {
      gtk_snapshot_push_opacity(snapshot_, opacity);
    }
    gtk_snapshot_append_scaled_texture(
        snapshot_,
        texture,
        value.sampling == ImageSampling::Nearest ? GSK_SCALING_FILTER_NEAREST : GSK_SCALING_FILTER_LINEAR,
        &bounds
    );
    if (opacity < 1.0F) {
      gtk_snapshot_pop(snapshot_);
    }
    if (needs_clip) {
      gtk_snapshot_pop(snapshot_);
    }
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand& command, const DrawTextCommand& value) {
    if (value.text.PlainText().empty() || value.rect.IsEmpty()) {
      return;
    }
    Flush(batch);
    const auto* prepared =
        dynamic_cast<const PangoTextLayout*>(InternalAccess::TextLayoutForPaint(batch.drawing, command));
    auto shaped = prepared ? LinuxRenderer::Impl::ScopedTextLayout{}
                           : impl_.TextLayoutFor(value.text, value.style, value.rect.width, value.options);
    PangoLayout* layout = prepared ? prepared->Layout() : shaped.layout();
    PangoRectangle logical{};
    pango_layout_get_extents(layout, nullptr, &logical);
    const int previous_width = pango_layout_get_width(layout);
    const bool widened =
        !prepared && value.options.wrap == TextWrap::NoWrap && PangoUnits(logical.width) < value.rect.width;
    if (widened) {
      pango_layout_set_width(layout, static_cast<int>(std::ceil(value.rect.width * PANGO_SCALE)));
    }
    const float remaining_height = std::max(0.0F, value.rect.height - PangoUnits(logical.height));
    float vertical_offset = 0.0F;
    if (value.options.vertical_align == TextVerticalAlign::Center) {
      vertical_offset = remaining_height * 0.5F;
    } else if (value.options.vertical_align == TextVerticalAlign::Bottom) {
      vertical_offset = remaining_height;
    }
    const graphene_rect_t clip = GrapheneRect(ShiftRectY(value.rect, subpixel_y_));
    const GdkRGBA rgba = ToGdkRgba(value.style.foreground);
    gtk_snapshot_push_clip(snapshot_, &clip);
    gtk_snapshot_save(snapshot_);
    graphene_point_t origin;
    graphene_point_init(
        &origin,
        value.rect.x + value.paragraph_offset.x,
        value.rect.y + vertical_offset + value.paragraph_offset.y + subpixel_y_
    );
    // gtk_snapshot_append_layout folds pure 2D translation directly into GskTextNode / decoration
    // primitive coordinates rather than emitting a 2D_TRANSLATE GskTransformNode.
    gtk_snapshot_translate(snapshot_, &origin);
    gtk_snapshot_append_layout(snapshot_, layout, &rgba);
    gtk_snapshot_restore(snapshot_);
    gtk_snapshot_pop(snapshot_);
    if (widened) {
      pango_layout_set_width(layout, previous_width);
    }
  }

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const DrawTextRunsCommand& value) {
    Flush(batch);
    for (const TextRun& run : value.runs) {
      if (run.text.empty() || run.bounds.IsEmpty() || run.style.foreground.alpha <= 0.0F) {
        continue;
      }
      const auto layout = impl_.TextRunFor(run.text, run.style, run.shaping);
      const float baseline = PangoUnits(pango_layout_get_baseline(layout.get()));
      const GdkRGBA rgba = ToGdkRgba(run.style.foreground);
      gtk_snapshot_save(snapshot_);
      graphene_point_t origin;
      graphene_point_init(&origin, run.baseline_origin.x, run.baseline_origin.y - baseline + subpixel_y_);
      gtk_snapshot_translate(snapshot_, &origin);
      gtk_snapshot_append_layout(snapshot_, layout.get(), &rgba);
      gtk_snapshot_restore(snapshot_);
    }
  }

  template <CairoPaintCommand Command>
  void QueueCairoCommand(CairoBatch& batch, const PaintCommand& command, const Command& value) {
    const Rect bounds = CairoCommandBounds(value);
    if (bounds.IsEmpty()) {
      return;
    }
    batch.bounds = UnionRect(batch.bounds, bounds);
    batch.commands.push_back(&command);
  }

  template <CairoPaintCommand Command>
  void DrawCommand(CairoBatch& batch, const PaintCommand& command, const Command& value) {
    QueueCairoCommand(batch, command, value);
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
    const Rect destination = ShiftRectY(command.destination, subpixel_y_);
    const Rect texture_bounds{
        destination.x - command.source.x * scale_x,
        destination.y - command.source.y * scale_y,
        intrinsic.width * scale_x,
        intrinsic.height * scale_y,
    };
    const graphene_rect_t clip = GrapheneRect(destination);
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

  void DrawCommand(CairoBatch& batch, const PaintCommand&, const PlacePlatformViewCommand& command) {
    Flush(batch);
    if (!platform_views_) {
      throw std::logic_error("HuxerUI GTK PlatformView composition requires its window host");
    }
    platform_views_->SnapshotView(snapshot_, command, false, subpixel_y_);
  }

  void Flush(CairoBatch& batch) {
    if (batch.commands.empty()) {
      return;
    }
    const graphene_rect_t cairo_bounds = GrapheneRect(ShiftRectY(batch.bounds, subpixel_y_));
    // Record Cairo commands into a standalone node in local coordinates and attach it via append_node;
    // gtk_snapshot_append_cairo can mis-scale active translate+scale transforms in GTK 4.22.
    std::unique_ptr<GskRenderNode, decltype(&gsk_render_node_unref)> node(
        gsk_cairo_node_new(&cairo_bounds), gsk_render_node_unref);
    {
      std::unique_ptr<cairo_t, decltype(&cairo_destroy)> context(
          gsk_cairo_node_get_draw_context(node.get()), cairo_destroy);
      if (subpixel_y_ != 0.0F) {
        cairo_translate(context.get(), 0.0, subpixel_y_);
      }
      CairoCommandPainter painter(impl_, context.get());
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
    }
    gtk_snapshot_append_node(snapshot_, node.get());
    batch.commands.clear();
    batch.bounds = {};
  }

  void PushClip(const PushClipCommand& command) {
    const Rect shifted = ShiftRectY(command.rect, subpixel_y_);
    const graphene_rect_t rect = GrapheneRect(shifted);
    if (command.corner_radius <= 0.0F) {
      gtk_snapshot_push_clip(snapshot_, &rect);
      return;
    }
    const GskRoundedRect rounded = MakeRoundedRect(shifted, command.corner_radius);
    gtk_snapshot_push_rounded_clip(snapshot_, &rounded);
  }

  void PushClip(const PushPathClipCommand& command) {
    GskPath* path = CreateGskPath(command.path, subpixel_y_);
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
  std::optional<RasterRange> range_;
  std::size_t cursor_ = 0;
  float subpixel_y_ = 0.0F;
  bool prepared_ = false;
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

LinuxRenderer::CacheStats LinuxRenderer::Stats() const noexcept {
  return impl_ ? impl_->stats : CacheStats{};
}

void LinuxRenderer::ResetStats() noexcept {
  if (impl_) {
    impl_->stats = {};
  }
}

bool LinuxRenderer::UpdateTextDpi(double dpi) {
  if (!std::isfinite(dpi) || dpi <= 0.0) dpi = 96.0;
  if (pango_cairo_context_get_resolution(impl_->context) == dpi) return false;
  pango_cairo_context_set_resolution(impl_->context, dpi);
  impl_->ClearTextLayouts();
  return true;
}

FontMetrics LinuxRenderer::Metrics(const Font& font) {
  // Registering a custom face can change font selection without changing the text DPI.
  impl_->SyncFontMapSerial();
  if (const auto hit = impl_->font_metrics_map.find(font); hit != impl_->font_metrics_map.end()) {
    impl_->font_metrics_lru.splice(impl_->font_metrics_lru.begin(), impl_->font_metrics_lru, hit->second);
    return hit->second->metrics;
  }
  PangoFontDescription* description = CreateFontDescription(font, impl_->context);
  PangoFontMetrics* metrics = pango_context_get_metrics(impl_->context, description, nullptr);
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
  while (impl_->font_metrics_lru.size() >= Impl::kMaxFontMetrics) {
    impl_->font_metrics_map.erase(&impl_->font_metrics_lru.back().font);
    impl_->font_metrics_lru.pop_back();
  }
  impl_->font_metrics_lru.push_front({font, result});
  impl_->font_metrics_map.emplace(&impl_->font_metrics_lru.front().font, impl_->font_metrics_lru.begin());
  return result;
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
  impl_->SyncFontMapSerial();
  const float effective_scale = (std::isfinite(scale) && scale > 0.0F) ? scale : 1.0F;
  if (impl_->cached_node_scale != effective_scale) {
    impl_->ClearRenderNodes();
    impl_->cached_node_scale = effective_scale;
  }

  SnapshotScenePainter painter(*impl_, snapshot, platform_views);
  painter.Prepare(frame.scene);
  if (!RenderSceneHasBackdrop(frame.scene.root) || viewport.width <= 0 || viewport.height <= 0 ||
      scale <= 0 || viewport.width * scale > 16384 || viewport.height * scale > 16384) {
    painter.Draw(frame.scene);
    return;
  }

  const auto composition = BuildRenderComposition(frame.scene);
  const auto width = static_cast<int>(std::ceil(viewport.width * scale));
  const auto height = static_cast<int>(std::ceil(viewport.height * scale));
  const auto bounds = GrapheneRect({0, 0, viewport.width, viewport.height});
  const Transform2D to_pixels{scale, 0.0F, 0.0F, scale, 0.0F, 0.0F};
  std::vector<std::size_t> backdrops;
  const auto texture_ranges = SnapshotTextureRanges(*frame.scene.root, backdrops);

  const auto try_local_backdrop_batches = [&](std::size_t first,
                                              const std::vector<BackdropBatch>& batches,
                                              const BackdropReplayBounds& replay_bounds,
                                              std::size_t& snapshot_start) -> bool {
    std::vector<Rect> batch_outputs;
    batch_outputs.reserve(batches.size());
    for (const auto& batch : batches) {
      Rect sample_union;
      Rect output_union;
      for (const auto& draw : batch) {
        if (draw.complex_clip_or_isolated || !InverseTransform(draw.transform).has_value()) {
          return false;
        }
        const Rect sample = TransformBounds(draw.transform, BackdropAccess::SampleBounds(*draw.command));
        const Rect output = TransformBounds(draw.transform, draw.command->rect);
        sample_union = UnionRect(sample_union, ExpandRect(sample, 1.0F / scale));
        output_union = UnionRect(output_union, output);
      }
      for (const Rect& prior_output : batch_outputs) {
        if (RectIntersects(prior_output, sample_union)) {
          return false;
        }
      }
      batch_outputs.push_back(output_union);
    }

    struct PreparedBatch {
      GdkTexture* texture = nullptr;
      graphene_rect_t tex_bounds{};
    };
    std::vector<PreparedBatch> prepared;
    prepared.reserve(batches.size());
    const auto release_prepared = [&]() {
      for (PreparedBatch& item : prepared) {
        if (item.texture != nullptr) {
          g_object_unref(item.texture);
          item.texture = nullptr;
        }
      }
    };

    for (const auto& batch : batches) {
      int cap_left = width;
      int cap_top = height;
      int cap_right = 0;
      int cap_bottom = 0;
      for (const auto& draw : batch) {
        const auto transform = ComposeTransform(to_pixels, draw.transform);
        const Rect read = TransformBounds(transform, BackdropAccess::SampleBounds(*draw.command));
        const auto clamp_px = [](double value, int limit) {
          return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(limit)));
        };
        cap_left = std::min(cap_left, clamp_px(std::floor(read.x) - 1.0, width));
        cap_top = std::min(cap_top, clamp_px(std::floor(read.y) - 1.0, height));
        cap_right = std::max(cap_right, clamp_px(std::ceil(read.x + read.width) + 1.0, width));
        cap_bottom = std::max(cap_bottom, clamp_px(std::ceil(read.y + read.height) + 1.0, height));
      }
      if (cap_right <= cap_left || cap_bottom <= cap_top) {
        prepared.push_back({});
        continue;
      }
      const int cap_width = cap_right - cap_left;
      const int cap_height = cap_bottom - cap_top;
      CairoSurfaceHandle local_surface{cairo_image_surface_create(CAIRO_FORMAT_ARGB32, cap_width, cap_height)};
      if (cairo_surface_status(local_surface.surface) != CAIRO_STATUS_SUCCESS) {
        release_prepared();
        return false;
      }
      cairo_surface_set_device_offset(
          local_surface.surface, -static_cast<double>(cap_left), -static_cast<double>(cap_top)
      );
      const Rect logical_capture{
          static_cast<float>(cap_left) / scale - 1.0F / scale,
          static_cast<float>(cap_top) / scale - 1.0F / scale,
          static_cast<float>(cap_width) / scale + 2.0F / scale,
          static_cast<float>(cap_height) / scale + 2.0F / scale,
      };

      std::size_t capture_first = first;
      const std::size_t capture_end = batch.front().command_index;
      std::optional<Color> opaque_fill;
      for (const auto& fill : replay_bounds.leading_fills) {
        if (fill.command_index < capture_end && RectCovers(fill.bounds, logical_capture)) {
          opaque_fill = fill.color;
          capture_first = fill.command_index + 1;
        }
      }

      auto* context = cairo_create(local_surface.surface);
      if (opaque_fill.has_value()) {
        cairo_save(context);
        cairo_identity_matrix(context);
        cairo_set_operator(context, CAIRO_OPERATOR_SOURCE);
        SetSourceColor(context, *opaque_fill);
        cairo_paint(context);
        cairo_restore(context);
      }
      cairo_scale(context, scale, scale);
      LocalBackdropCapturePainter(*impl_, context, first, {capture_first, capture_end}, logical_capture, replay_bounds)
          .Draw(*frame.scene.root);
      cairo_destroy(context);

      // GtkSnapshot composites textures with SOURCE-OVER; fall back to full-slice SOURCE replacement when
      // semi-transparent pixels underlie the backdrop so alpha is never double-blended.
      if (!opaque_fill.has_value() && !SurfaceIsFullyOpaque(local_surface.surface)) {
        release_prepared();
        return false;
      }

      Point origin;
      CairoSurfaceHandle filtered{impl_->backdrop.Filter(local_surface.surface, to_pixels, batch, origin)};
      if (!filtered.surface) {
        prepared.push_back({});
        continue;
      }
      const bool has_custom_shader = BackdropAccess::Shader(batch.front().command->filter) != nullptr;
      if (has_custom_shader && !SurfaceIsFullyOpaque(filtered.surface)) {
        release_prepared();
        return false;
      }

      const graphene_rect_t tex_bounds = GrapheneRect({
          origin.x / scale,
          origin.y / scale,
          static_cast<float>(cairo_image_surface_get_width(filtered.surface)) / scale,
          static_cast<float>(cairo_image_surface_get_height(filtered.surface)) / scale,
      });
      prepared.push_back({WrapCairoSurfaceTexture(filtered.surface), tex_bounds});
    }

    for (std::size_t batch_index = 0; batch_index < batches.size(); ++batch_index) {
      const auto& batch = batches[batch_index];
      const PreparedBatch& item = prepared[batch_index];
      for (const auto& draw : batch) {
        if (snapshot_start < draw.command_index) {
          painter.Draw(frame.scene, RasterRange{snapshot_start, draw.command_index});
        }
        EmitBackdropDraw(snapshot, draw, item.texture, item.tex_bounds);
        snapshot_start = draw.command_index + 1;
      }
    }
    release_prepared();
    return true;
  };

  const auto draw_raster = [&](std::size_t first, std::size_t end, std::size_t& snapshot_start) {
    const auto candidate = std::ranges::lower_bound(backdrops, first);
    if (candidate == backdrops.end() || *candidate >= end) return;
    const RasterRange range{first, end};
    BackdropReplayBounds replay_bounds;
    const auto batches = PlanBackdropBatches(*frame.scene.root, first, end - first, 1.0F / scale, &replay_bounds);
    if (batches.empty()) return;
    if (try_local_backdrop_batches(first, batches, replay_bounds, snapshot_start)) {
      return;
    }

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
    GdkTexture* texture = WrapCairoSurfaceTexture(image.surface);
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
