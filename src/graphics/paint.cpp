#include <huxerui/paint.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

#include <huxerui/render_scene.h>
#include <huxerui/vector.h>

#include "geometry_internal.h"
#include "paint_internal.h"
#include "path_internal.h"
#include "shadow_internal.h"
#include "internal_access.h"
#include "text/text_internal.h"

namespace huxerui {
namespace {

bool IsFinite(Point point) noexcept {
  return std::isfinite(point.x) && std::isfinite(point.y);
}

bool IsValid(Rect rect) noexcept {
  return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) && std::isfinite(rect.height) &&
         rect.width >= 0.0F && rect.height >= 0.0F;
}

bool IsFinite(Color color) noexcept {
  return std::isfinite(color.red) && std::isfinite(color.green) && std::isfinite(color.blue) &&
         std::isfinite(color.alpha);
}

void RequireRect(Rect rect) {
  if (!IsValid(rect)) {
    throw std::invalid_argument("HuxerUI paint rectangle must be finite with non-negative dimensions");
  }
}

void RequireColor(Color color) {
  detail::ValidateColor(color, "HuxerUI paint color must be finite");
}

void RequireTextStyle(const TextStyle& style) {
  RequireColor(style.foreground);
  if (!std::isfinite(style.font.Size()) || style.font.Size() <= 0.0F) {
    throw std::invalid_argument("HuxerUI paint font size must be finite and greater than zero");
  }
}

void RequireNonNegative(float value, const char* message) {
  if (!std::isfinite(value) || value < 0.0F) {
    throw std::invalid_argument(message);
  }
}

StrokeStyle NormalizeStrokeStyle(StrokeStyle style) {
  RequireNonNegative(style.width, "HuxerUI stroke width must be finite and non-negative");
  switch (style.cap) {
  case StrokeCap::Butt:
  case StrokeCap::Round:
  case StrokeCap::Square:
    break;
  default:
    throw std::invalid_argument("HuxerUI stroke cap is invalid");
  }
  switch (style.join) {
  case StrokeJoin::Miter:
  case StrokeJoin::Round:
  case StrokeJoin::Bevel:
    break;
  default:
    throw std::invalid_argument("HuxerUI stroke join is invalid");
  }
  if (!std::isfinite(style.miter_limit) || style.miter_limit < 1.0F) {
    throw std::invalid_argument("HuxerUI stroke miter limit must be finite and at least one");
  }
  if (!std::isfinite(style.dash_offset)) {
    throw std::invalid_argument("HuxerUI stroke dash offset must be finite");
  }

  double cycle = 0.0;
  for (const float length : style.dash_pattern) {
    if (!std::isfinite(length) || length < 0.0F) {
      throw std::invalid_argument("HuxerUI stroke dash lengths must be finite and non-negative");
    }
    cycle += length;
  }
  if (style.dash_pattern.size() % 2 != 0) {
    const std::size_t original_size = style.dash_pattern.size();
    if (original_size > style.dash_pattern.max_size() - original_size) {
      throw std::invalid_argument("HuxerUI stroke dash pattern is too large");
    }
    style.dash_pattern.reserve(original_size * 2);
    for (std::size_t index = 0; index < original_size; ++index) {
      style.dash_pattern.push_back(style.dash_pattern[index]);
    }
    cycle *= 2.0;
  }
  if (!std::isfinite(cycle) || cycle > std::numeric_limits<float>::max()) {
    throw std::invalid_argument("HuxerUI stroke dash cycle must be finite");
  }
  if (cycle == 0.0) {
    style.dash_pattern.clear();
    style.dash_offset = 0.0F;
    return style;
  }

  style.dash_offset = std::fmod(style.dash_offset, static_cast<float>(cycle));
  if (style.dash_offset < 0.0F) {
    style.dash_offset += static_cast<float>(cycle);
  }
  return style;
}

Rect StrokeBounds(const Path& path, const StrokeStyle& style) {
  const Rect bounds = path.Bounds();
  float outset_multiplier = 1.0F;
  if (style.join == StrokeJoin::Miter) {
    outset_multiplier = std::max(outset_multiplier, style.miter_limit);
  }
  if (style.cap == StrokeCap::Square) {
    outset_multiplier = std::max(outset_multiplier, 1.41421356237F);
  }
  const float outset = style.width * 0.5F * outset_multiplier;
  return {
      bounds.x - outset,
      bounds.y - outset,
      bounds.width + outset * 2.0F,
      bounds.height + outset * 2.0F,
  };
}

void RequireCornerRadii(CornerRadii corner_radii) {
  detail::ValidateCornerRadii(corner_radii, "HuxerUI paint corner radii must be finite and non-negative");
}

void RequireGradientStops(const std::vector<GradientStop>& stops) {
  if (stops.size() < 2) {
    throw std::invalid_argument("HuxerUI gradient requires at least two stops");
  }
  float previous = -1.0F;
  for (const GradientStop& stop : stops) {
    if (!std::isfinite(stop.offset) || stop.offset < 0.0F || stop.offset > 1.0F || stop.offset < previous) {
      throw std::invalid_argument("HuxerUI gradient stops must be ordered within [0, 1]");
    }
    detail::ValidateColor(stop.color, "HuxerUI gradient colors must be finite");
    previous = stop.offset;
  }
}

bool BrushUsesBounds(const Brush& brush) noexcept {
  return !std::holds_alternative<Color>(brush.Get());
}

void ApplyDefaultShapingLocale(TextShapingOptions& shaping, const std::string& default_locale) {
  if (shaping.locale.empty()) {
    shaping.locale = default_locale;
  }
}
} // namespace

void detail::ValidateColor(Color color, const char* message) {
  if (!IsFinite(color)) {
    throw std::invalid_argument(message);
  }
}

void detail::ValidateCornerRadii(CornerRadii radii, const char* message) {
  if (!std::isfinite(radii.top_left) || radii.top_left < 0.0F || !std::isfinite(radii.top_right) ||
      radii.top_right < 0.0F || !std::isfinite(radii.bottom_right) || radii.bottom_right < 0.0F ||
      !std::isfinite(radii.bottom_left) || radii.bottom_left < 0.0F) {
    throw std::invalid_argument(message);
  }
}

void detail::ValidateGradient(const LinearGradient& gradient) {
  if (!IsFinite(gradient.start) || !IsFinite(gradient.end)) {
    throw std::invalid_argument("HuxerUI linear gradient endpoints must be finite");
  }
  if (!IsFiniteTransform(gradient.transform) || !InverseTransform(gradient.transform).has_value()) {
    throw std::invalid_argument("HuxerUI linear gradient transform must be finite and invertible");
  }
  RequireGradientStops(gradient.stops);
}

void detail::ValidateGradient(const RadialGradient& gradient) {
  if (!IsFinite(gradient.center) || !std::isfinite(gradient.radius.width) || !std::isfinite(gradient.radius.height) ||
      gradient.radius.width <= 0.0F || gradient.radius.height <= 0.0F) {
    throw std::invalid_argument("HuxerUI radial gradient geometry must be finite with positive radii");
  }
  if (!IsFiniteTransform(gradient.transform) || !InverseTransform(gradient.transform).has_value()) {
    throw std::invalid_argument("HuxerUI radial gradient transform must be finite and invertible");
  }
  RequireGradientStops(gradient.stops);
}

void detail::ValidateBrush(const Brush& brush) {
  std::visit(
      [](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Color>) {
          ValidateColor(value, "HuxerUI paint color must be finite");
        } else {
          ValidateGradient(value);
        }
      },
      brush.Get()
  );
}

Brush detail::ModulateBrush(const Brush& brush, std::optional<Color> tint, float opacity) {
  const auto modulate = [tint, opacity](Color color) {
    if (tint.has_value()) {
      color.red = tint->red;
      color.green = tint->green;
      color.blue = tint->blue;
      color.alpha *= tint->alpha;
    }
    color.alpha *= opacity;
    return color;
  };
  return std::visit(
      [&modulate](const auto& value) -> Brush {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Color>) {
          return modulate(value);
        } else {
          Value result = value;
          for (GradientStop& stop : result.stops) {
            stop.color = modulate(stop.color);
          }
          return result;
        }
      },
      brush.Get()
  );
}

Transform2D detail::ResolveGradientTransform(Rect rect, const LinearGradient& gradient) noexcept {
  const Transform2D destination{rect.width, 0.0F, 0.0F, rect.height, rect.x, rect.y};
  return ComposeTransform(destination, gradient.transform);
}

Transform2D detail::ResolveGradientTransform(Rect rect, const RadialGradient& gradient) noexcept {
  const Transform2D destination{rect.width, 0.0F, 0.0F, rect.height, rect.x, rect.y};
  const Transform2D ellipse = AroundOriginTransform(
      Transform2D{1.0F, 0.0F, 0.0F, gradient.radius.height / gradient.radius.width, 0.0F, 0.0F}, gradient.center
  );
  return ComposeTransform(destination, ComposeTransform(gradient.transform, ellipse));
}

struct BackdropShader::Impl {
  std::vector<detail::BackdropAccess::ShaderSource> sources;
  std::size_t parameter_count = 0;
};

BackdropShader BackdropShader::FromSources(std::span<const Source> sources, std::size_t parameter_count) {
  if (sources.empty()) {
    throw std::invalid_argument("HuxerUI backdrop shader requires at least one source");
  }
  auto impl = std::make_shared<Impl>();
  impl->parameter_count = parameter_count;
  impl->sources.reserve(sources.size());
  for (const Source& source : sources) {
    switch (source.language) {
    case Language::GlslEs100:
    case Language::GlslEs300:
    case Language::Glsl:
    case Language::Hlsl:
    case Language::Metal:
      break;
    default:
      throw std::invalid_argument("HuxerUI backdrop shader language is invalid");
    }
    if (source.code.empty() || source.code.find('\0') != std::string_view::npos) {
      throw std::invalid_argument("HuxerUI backdrop shader source must be nonempty text");
    }
    if (std::ranges::any_of(impl->sources, [&](const auto& entry) {
          return entry.language == source.language;
        })) {
      throw std::invalid_argument("HuxerUI backdrop shader language is duplicated");
    }
    impl->sources.push_back({source.language, std::string(source.code)});
  }
  // Keep structural captures independent of the caller's source declaration order.
  std::ranges::sort(impl->sources, {}, &detail::BackdropAccess::ShaderSource::language);
  return BackdropShader(std::move(impl));
}

BackdropFilter BackdropFilter::GaussianBlur(float sigma) {
  RequireNonNegative(sigma, "HuxerUI backdrop blur sigma must be finite and non-negative");
  BackdropFilter result;
  result.sampling_.blur_sigma = sigma;
  return result;
}

BackdropFilter BackdropFilter::FromShader(BackdropShader shader, std::span<const float> parameters, Sampling sampling) {
  if (!shader.impl_ || parameters.size() != shader.impl_->parameter_count) {
    throw std::invalid_argument("HuxerUI backdrop shader parameters must match the program's declared count");
  }
  for (const float parameter : parameters) {
    if (!std::isfinite(parameter)) {
      throw std::invalid_argument("HuxerUI backdrop shader parameters must be finite");
    }
  }
  RequireNonNegative(sampling.blur_sigma, "HuxerUI backdrop blur sigma must be finite and non-negative");
  for (const float outset : {sampling.outsets.top, sampling.outsets.right, sampling.outsets.bottom,
                             sampling.outsets.left}) {
    RequireNonNegative(outset, "HuxerUI backdrop sampling outsets must be finite and non-negative");
  }
  BackdropFilter result;
  result.shader_ = std::move(shader);
  if (!parameters.empty()) {
    result.parameters_ = std::make_shared<const std::vector<float>>(parameters.begin(), parameters.end());
  }
  result.sampling_ = sampling;
  return result;
}

bool BackdropFilter::operator==(const BackdropFilter& other) const noexcept {
  return shader_ == other.shader_ && sampling_ == other.sampling_ &&
         (parameters_ == other.parameters_ || (parameters_ && other.parameters_ && *parameters_ == *other.parameters_));
}

const BackdropFilter::Sampling& detail::BackdropAccess::Sampling(const BackdropFilter& filter) noexcept {
  return filter.sampling_;
}

const BackdropShader* detail::BackdropAccess::Shader(const BackdropFilter& filter) noexcept {
  return filter.shader_ && filter.shader_->impl_ ? &*filter.shader_ : nullptr;
}

std::span<const float> detail::BackdropAccess::Parameters(const BackdropFilter& filter) noexcept {
  return filter.parameters_ ? std::span<const float>(*filter.parameters_) : std::span<const float>{};
}

std::span<const detail::BackdropAccess::ShaderSource> detail::BackdropAccess::Sources(
    const BackdropShader& shader) noexcept {
  return shader.impl_ ? std::span<const ShaderSource>(shader.impl_->sources) : std::span<const ShaderSource>{};
}

std::string_view detail::BackdropAccess::Source(
    const BackdropShader& shader, BackdropShader::Language language) noexcept {
  for (const auto& source : Sources(shader)) {
    if (source.language == language) {
      return source.code;
    }
  }
  return {};
}

Rect detail::BackdropAccess::SampleBounds(const DrawBackdropCommand& command) noexcept {
  const auto& sampling = Sampling(command.filter);
  const float halo = sampling.blur_sigma * 3.0F;
  const auto& outsets = sampling.outsets;
  const auto& rect = command.rect;
  return {rect.x - (outsets.left + halo), rect.y - (outsets.top + halo),
          rect.width + outsets.Horizontal() + 2.0F * halo, rect.height + outsets.Vertical() + 2.0F * halo};
}

bool detail::BackdropAccess::HasCommands(const Drawing& drawing) noexcept {
  return drawing.has_backdrop_commands_;
}

detail::BackdropBlurPlan detail::PlanBackdropBlur(int width, int height, float sigma_x, float sigma_y) {
  BackdropBlurPlan plan;
  if (width <= 0 || height <= 0) {
    return plan;
  }
  const float clamped_x = std::isfinite(sigma_x) ? std::clamp(sigma_x, 0.0F, static_cast<float>(width)) : 0.0F;
  const float clamped_y = std::isfinite(sigma_y) ? std::clamp(sigma_y, 0.0F, static_cast<float>(height)) : 0.0F;
  int current_width = width;
  int current_height = height;
  float current_sigma_x = clamped_x;
  float current_sigma_y = clamped_y;
  while ((current_sigma_x > BackdropBlurPlan::kCompactMaxSigma && current_width > 1) ||
         (current_sigma_y > BackdropBlurPlan::kCompactMaxSigma && current_height > 1)) {
    const bool shrink_x = current_sigma_x > BackdropBlurPlan::kCompactMaxSigma && current_width > 1;
    const bool shrink_y = current_sigma_y > BackdropBlurPlan::kCompactMaxSigma && current_height > 1;
    const int next_width = shrink_x ? (current_width + 1) / 2 : current_width;
    const int next_height = shrink_y ? (current_height + 1) / 2 : current_height;
    plan.downsample.push_back({
        next_width,
        next_height,
        shrink_x ? 0.5F / static_cast<float>(current_width) : 0.0F,
        shrink_y ? 0.5F / static_cast<float>(current_height) : 0.0F,
    });
    current_width = next_width;
    current_height = next_height;
    current_sigma_x = clamped_x * (static_cast<float>(current_width) / static_cast<float>(width));
    current_sigma_y = clamped_y * (static_cast<float>(current_height) / static_cast<float>(height));
  }
  plan.blur_width = current_width;
  plan.blur_height = current_height;
  plan.blur_sigma_x = current_sigma_x;
  plan.blur_sigma_y = current_sigma_y;
  return plan;
}

PaintContext::PaintContext(Drawing& drawing, Rect bounds) : PaintContext(drawing, bounds, {}) {}

PaintContext detail::InternalAccess::CreatePaintContext(
    Drawing& drawing, Rect bounds, std::string default_shaping_locale
) {
  return PaintContext{drawing, bounds, std::move(default_shaping_locale)};
}

PaintContext::PaintContext(Drawing& drawing, Rect bounds, std::string default_shaping_locale)
    : drawing_(drawing), bounds_(bounds), default_shaping_locale_(std::move(default_shaping_locale)) {
  RequireRect(bounds);
  drawing_.commands_.clear();
  drawing_.prepared_text_.clear();
  drawing_.bounds_ = {};
  drawing_.has_external_texture_commands_ = false;
  drawing_.has_backdrop_commands_ = false;
}

void PaintContext::DrawRect(Rect rect, Brush brush, CornerRadii corner_radii) {
  RequireOpen();
  RequireRect(rect);
  RequireCornerRadii(corner_radii);
  corner_radii = detail::NormalizeCornerRadii(rect, corner_radii);
  if (!corner_radii.IsUniform()) {
    FillPath(Path::RoundedRect(rect, corner_radii), std::move(brush), rect);
    return;
  }
  detail::ValidateBrush(brush);
  drawing_.commands_.emplace_back(DrawRectCommand{rect, std::move(brush), corner_radii.top_left});
  Include(rect);
}

void PaintContext::DrawText(Rect rect, std::string text, TextStyle style, TextLayoutOptions options,
    Point paragraph_offset) {
  DrawText(rect, AttributedText(std::move(text)), std::move(style), std::move(options), paragraph_offset);
}

void PaintContext::DrawText(Rect rect, AttributedText text, TextStyle style, TextLayoutOptions options,
    Point paragraph_offset) {
  RequireOpen();
  RequireRect(rect);
  RequireTextStyle(style);
  if (!IsFinite(paragraph_offset)) {
    throw std::invalid_argument("HuxerUI text paragraph offset must be finite");
  }
  ApplyDefaultShapingLocale(options.shaping, default_shaping_locale_);
  drawing_.commands_.emplace_back(
      DrawTextCommand{rect, std::move(text), std::move(style), std::move(options), paragraph_offset}
  );
  Include(rect);
}

void PaintContext::DrawText(Point origin, const TextLayout& layout) {
  RequireOpen();
  const auto& data = *layout.data_;
  const Rect rect{origin.x, origin.y, data.width, data.metrics.size.height};
  RequireRect(rect);
  RequireTextStyle(data.style);
  // The retained layout already resolved shaping. Do not inherit the Canvas locale here.
  drawing_.commands_.emplace_back(DrawTextCommand{rect, data.text, data.style, data.options, {}});
  RetainTextLayout(std::shared_ptr<const detail::TextLayoutBackend>(layout.data_, data.backend.get()));
  Include(rect);
}

void PaintContext::RetainTextLayout(std::shared_ptr<const detail::TextLayoutBackend> layout) {
  drawing_.prepared_text_.push_back({drawing_.commands_.size() - 1, std::move(layout)});
}

const detail::TextLayoutBackend* detail::InternalAccess::TextLayoutForPaint(
    const Drawing& drawing, const PaintCommand& command) noexcept {
  const auto& layouts = drawing.prepared_text_;
  if (layouts.empty()) {
    return nullptr;
  }
  const auto index = static_cast<std::size_t>(&command - drawing.commands_.data());
  const auto entry = std::ranges::lower_bound(layouts, index, {}, &Drawing::PreparedText::command_index);
  return entry != layouts.end() && entry->command_index == index ? entry->layout.get() : nullptr;
}

void PaintContext::DrawTextRun(
    Rect bounds, Point baseline_origin, std::string text, TextStyle style, TextShapingOptions shaping
) {
  RequireOpen();
  RequireRect(bounds);
  if (!IsFinite(baseline_origin)) {
    throw std::invalid_argument("HuxerUI text run baseline origin must be finite");
  }
  RequireTextStyle(style);
  detail::RequireSingleLineTextRun(text);
  if (text.empty() || bounds.IsEmpty()) {
    return;
  }
  ApplyDefaultShapingLocale(shaping, default_shaping_locale_);
  TextRun run{bounds, baseline_origin, std::move(text), std::move(style), std::move(shaping)};
  if (!drawing_.commands_.empty()) {
    if (auto* command = std::get_if<DrawTextRunsCommand>(&drawing_.commands_.back())) {
      command->runs.push_back(std::move(run));
      Include(bounds);
      return;
    }
  }
  drawing_.commands_.emplace_back(DrawTextRunsCommand{{std::move(run)}});
  Include(bounds);
}

void PaintContext::DrawTextRuns(std::vector<TextRun> runs) {
  RequireOpen();
  if (runs.empty()) {
    return;
  }
  for (const TextRun& run : runs) {
    RequireRect(run.bounds);
    if (!IsFinite(run.baseline_origin)) {
      throw std::invalid_argument("HuxerUI text run baseline origin must be finite");
    }
    RequireTextStyle(run.style);
    detail::RequireSingleLineTextRun(run.text);
  }
  for (TextRun& run : runs) {
    ApplyDefaultShapingLocale(run.shaping, default_shaping_locale_);
  }
  std::erase_if(runs, [](const TextRun& run) { return run.text.empty() || run.bounds.IsEmpty(); });
  if (runs.empty()) {
    return;
  }
  for (const TextRun& run : runs) {
    Include(run.bounds);
  }
  if (!drawing_.commands_.empty()) {
    if (auto* command = std::get_if<DrawTextRunsCommand>(&drawing_.commands_.back())) {
      command->runs
          .insert(command->runs.end(), std::make_move_iterator(runs.begin()), std::make_move_iterator(runs.end()));
      return;
    }
  }
  drawing_.commands_.emplace_back(DrawTextRunsCommand{std::move(runs)});
}

std::uint64_t detail::RasterImageIdentity(const RasterImage& image) noexcept {
  return std::visit([](const auto& value) { return InternalAccess::ImageIdentity(value); }, image);
}

void PaintContext::DrawImage(ImageAsset image, Rect destination, ImageSampling sampling, float opacity) {
  const Size intrinsic = image.IntrinsicSize();
  DrawImageRect(std::move(image), {0.0F, 0.0F, intrinsic.width, intrinsic.height}, destination, sampling, opacity);
}

void PaintContext::DrawImageRect(
    ImageAsset image, Rect source, Rect destination, ImageSampling sampling, float opacity
) {
  DrawRasterImage(std::move(image), source, destination, sampling, opacity);
}

void PaintContext::DrawImage(Bitmap bitmap, Rect destination, ImageSampling sampling, float opacity) {
  const Size intrinsic = bitmap.IntrinsicSize();
  DrawImageRect(std::move(bitmap), {0.0F, 0.0F, intrinsic.width, intrinsic.height}, destination, sampling, opacity);
}

void PaintContext::DrawImageRect(Bitmap bitmap, Rect source, Rect destination, ImageSampling sampling, float opacity) {
  DrawRasterImage(std::move(bitmap), source, destination, sampling, opacity);
}

void PaintContext::DrawRasterImage(
    detail::RasterImage image, Rect source, Rect destination, ImageSampling sampling, float opacity
) {
  RequireOpen();
  if (!std::visit([](const auto& value) { return value.HasValue(); }, image)) {
    throw std::invalid_argument("HuxerUI paint image must not be empty");
  }
  RequireRect(source);
  RequireRect(destination);
  const Size intrinsic = detail::RasterImageSize(image);
  if (source.x < 0.0F || source.y < 0.0F || source.x + source.width > intrinsic.width ||
      source.y + source.height > intrinsic.height) {
    throw std::invalid_argument("HuxerUI image source rectangle must be inside the intrinsic image bounds");
  }
  if (!std::isfinite(opacity) || opacity < 0.0F || opacity > 1.0F) {
    throw std::invalid_argument("HuxerUI image opacity must be finite and between zero and one");
  }
  if (source.IsEmpty() || destination.IsEmpty() || opacity <= 0.0F) {
    return;
  }
  drawing_.commands_.emplace_back(
      DrawImageCommand{
          std::move(image),
          source,
          destination,
          sampling,
          opacity,
      }
  );
  Include(destination);
}

void PaintContext::DrawImage(
    std::shared_ptr<ExternalTexture> texture, Rect destination, ImageSampling sampling, float opacity
) {
  if (!texture) {
    throw std::invalid_argument("HuxerUI paint external texture must not be empty");
  }
  const Size intrinsic = texture->IntrinsicSize();
  DrawImageRect(
      std::move(texture), {0.0F, 0.0F, intrinsic.width, intrinsic.height}, destination, sampling, opacity
  );
}

void PaintContext::DrawImageRect(std::shared_ptr<ExternalTexture> texture, Rect source, Rect destination,
                                 ImageSampling sampling, float opacity) {
  RequireOpen();
  if (!texture) {
    throw std::invalid_argument("HuxerUI paint external texture must not be empty");
  }
  RequireRect(source);
  RequireRect(destination);
  const Size intrinsic = texture->IntrinsicSize();
  if (source.x < 0.0F || source.y < 0.0F || source.x + source.width > intrinsic.width ||
      source.y + source.height > intrinsic.height) {
    throw std::invalid_argument("HuxerUI external texture source rectangle must be inside the intrinsic bounds");
  }
  if (!std::isfinite(opacity) || opacity < 0.0F || opacity > 1.0F) {
    throw std::invalid_argument("HuxerUI external texture opacity must be finite and between zero and one");
  }
  if (source.IsEmpty() || destination.IsEmpty() || opacity <= 0.0F) {
    return;
  }
  drawing_.has_external_texture_commands_ = true;
  drawing_.commands_.emplace_back(
      DrawExternalTextureCommand{
          std::move(texture),
          source,
          destination,
          sampling,
          opacity,
      }
  );
  Include(destination);
}

void PaintContext::DrawImage(VectorAsset image, Rect destination, std::optional<Color> tint, float opacity) {
  const Size intrinsic = image.IntrinsicSize();
  DrawImageRect(std::move(image), {0.0F, 0.0F, intrinsic.width, intrinsic.height}, destination, tint, opacity);
}

void PaintContext::DrawImageRect(
    VectorAsset image, Rect source, Rect destination, std::optional<Color> tint, float opacity
) {
  RequireOpen();
  if (!image.HasValue()) {
    throw std::invalid_argument("HuxerUI paint vector image must not be empty");
  }
  RequireRect(source);
  RequireRect(destination);
  if (tint.has_value()) {
    RequireColor(*tint);
  }
  const Size intrinsic = image.IntrinsicSize();
  if (source.x < 0.0F || source.y < 0.0F || source.x + source.width > intrinsic.width ||
      source.y + source.height > intrinsic.height) {
    throw std::invalid_argument("HuxerUI vector image source rectangle must be inside the intrinsic image bounds");
  }
  if (!std::isfinite(opacity) || opacity < 0.0F || opacity > 1.0F) {
    throw std::invalid_argument("HuxerUI vector image opacity must be finite and between zero and one");
  }
  if (source.IsEmpty() || destination.IsEmpty() || opacity <= 0.0F) {
    return;
  }

  const Rect view_box = image.ViewBox();
  const float scale_x = intrinsic.width / view_box.width * destination.width / source.width;
  const float scale_y = intrinsic.height / view_box.height * destination.height / source.height;
  const Transform2D placement{
      scale_x,
      0.0F,
      0.0F,
      scale_y,
      destination.x - source.x * destination.width / source.width - view_box.x * scale_x,
      destination.y - source.y * destination.height / source.height - view_box.y * scale_y,
  };
  PushClip(destination);
  PushTransform(placement);
  for (const PaintCommand& command : detail::InternalAccess::VectorDrawing(image).Commands()) {
    std::visit(
        [this, tint, opacity](const auto& value) {
          using Command = std::decay_t<decltype(value)>;
          if constexpr (std::same_as<Command, FillPathCommand>) {
            FillPath(value.path, detail::ModulateBrush(value.brush, tint, opacity), value.brush_bounds,
                     value.fill_rule);
          } else if constexpr (std::same_as<Command, StrokePathCommand>) {
            StrokePath(value.path, detail::ModulateBrush(value.brush, tint, opacity), value.brush_bounds, value.style);
          } else if constexpr (std::same_as<Command, PushPathClipCommand>) {
            PushPathClip(value.path, value.fill_rule);
          } else if constexpr (std::same_as<Command, PopClipCommand>) {
            PopClip();
          } else if constexpr (std::same_as<Command, PushTransformCommand>) {
            PushTransform(value.transform);
          } else if constexpr (std::same_as<Command, PopTransformCommand>) {
            PopTransform();
          } else {
            throw std::logic_error("HuxerUI vector image contains an unsupported paint command");
          }
        },
        command
    );
  }
  PopTransform();
  PopClip();
  Include(destination);
}

void PaintContext::DrawCircle(Point center, float radius, Color color) {
  RequireOpen();
  if (!IsFinite(center)) {
    throw std::invalid_argument("HuxerUI paint circle center must be finite");
  }
  RequireNonNegative(radius, "HuxerUI paint circle radius must be finite and non-negative");
  RequireColor(color);
  drawing_.commands_.emplace_back(DrawCircleCommand{center, radius, color});
  Include({
      center.x - radius,
      center.y - radius,
      radius * 2.0F,
      radius * 2.0F,
  });
}

void PaintContext::DrawLine(Point start, Point end, Color color, StrokeStyle style) {
  RequireOpen();
  if (!IsFinite(start) || !IsFinite(end)) {
    throw std::invalid_argument("HuxerUI paint line endpoints must be finite");
  }
  RequireColor(color);
  style = NormalizeStrokeStyle(std::move(style));
  drawing_.commands_.emplace_back(DrawLineCommand{start, end, color, std::move(style)});
  const auto& command = std::get<DrawLineCommand>(drawing_.commands_.back());
  if (start == end || command.style.width <= 0.0F) {
    return;
  }
  const float outset = command.style.width *
                        (command.style.cap == StrokeCap::Square ? 0.70710678118F : 0.5F);
  Include({
      std::min(start.x, end.x) - outset,
      std::min(start.y, end.y) - outset,
      std::abs(end.x - start.x) + outset * 2.0F,
      std::abs(end.y - start.y) + outset * 2.0F,
  });
}

void PaintContext::DrawArc(Point center, float radius, float start_angle, float sweep_angle, Color color,
                           StrokeStyle style) {
  RequireOpen();
  if (!IsFinite(center)) {
    throw std::invalid_argument("HuxerUI paint arc center must be finite");
  }
  RequireNonNegative(radius, "HuxerUI paint arc radius must be finite and non-negative");
  if (!std::isfinite(start_angle) || !std::isfinite(sweep_angle)) {
    throw std::invalid_argument("HuxerUI paint arc angles must be finite radians");
  }
  RequireColor(color);
  style = NormalizeStrokeStyle(std::move(style));
  drawing_.commands_.emplace_back(
      DrawArcCommand{
          center,
          radius,
          start_angle,
          sweep_angle,
          color,
          std::move(style),
      }
  );
  const auto& command = std::get<DrawArcCommand>(drawing_.commands_.back());
  if (command.style.width <= 0.0F || radius <= 0.0F || sweep_angle == 0.0F) {
    return;
  }
  const float cap_outset =
      command.style.cap == StrokeCap::Square ? command.style.width * 0.70710678118F : command.style.width * 0.5F;
  const float extent = std::max(0.0F, radius) + cap_outset;
  Include({
      center.x - extent,
      center.y - extent,
      extent * 2.0F,
      extent * 2.0F,
  });
}

void PaintContext::DrawBorder(Rect rect, Color color, StrokeStyle style, CornerRadii corner_radii) {
  RequireOpen();
  RequireRect(rect);
  RequireColor(color);
  style = NormalizeStrokeStyle(std::move(style));
  RequireCornerRadii(corner_radii);
  corner_radii = detail::NormalizeCornerRadii(rect, corner_radii);
  if (!corner_radii.IsUniform()) {
    StrokePath(detail::CreateBorderStrokePath(rect, corner_radii, style.width), color, std::move(style));
    return;
  }
  const float width = style.width;
  drawing_.commands_.emplace_back(DrawBorderCommand{rect, color, std::move(style), corner_radii.top_left});
  if (width <= 0.0F || rect.IsEmpty()) {
    return;
  }
  const float outset = width * 0.5F;
  Include({
      rect.x - outset,
      rect.y - outset,
      rect.width + outset * 2.0F,
      rect.height + outset * 2.0F,
  });
}

void PaintContext::DrawShadow(
    Rect rect, Color color, Point offset, float blur_radius, float spread, CornerRadii corner_radii
) {
  RequireOpen();
  RequireRect(rect);
  RequireColor(color);
  if (!IsFinite(offset)) {
    throw std::invalid_argument("HuxerUI paint shadow offset must be finite");
  }
  RequireNonNegative(blur_radius, "HuxerUI paint shadow blur radius must be finite and non-negative");
  if (!std::isfinite(spread)) {
    throw std::invalid_argument("HuxerUI paint shadow spread must be finite");
  }
  RequireCornerRadii(corner_radii);
  corner_radii = detail::NormalizeCornerRadii(rect, corner_radii);
  if (!corner_radii.IsUniform()) {
    const CornerRadii original = corner_radii;
    const Rect shadow_rect{
        rect.x - spread,
        rect.y - spread,
        std::max(0.0F, rect.width + spread * 2.0F),
        std::max(0.0F, rect.height + spread * 2.0F),
    };
    corner_radii.top_left = std::max(0.0F, corner_radii.top_left + spread);
    corner_radii.top_right = std::max(0.0F, corner_radii.top_right + spread);
    corner_radii.bottom_right = std::max(0.0F, corner_radii.bottom_right + spread);
    corner_radii.bottom_left = std::max(0.0F, corner_radii.bottom_left + spread);
    DrawPathShadowCommand command{Path::RoundedRect(shadow_rect, corner_radii), color, offset, blur_radius};
    if (spread != 0.0F) {
      command.excluded_path = Path::RoundedRect(rect, original);
    }
    RecordPathShadow(std::move(command));
    return;
  }
  const DrawShadowCommand command{rect, color, offset, blur_radius, spread, corner_radii.top_left};
  drawing_.commands_.emplace_back(command);
  const detail::ResolvedShadow resolved = detail::ResolveShadow(command);
  if (!resolved.IsEmpty()) {
    Include(resolved.bounds);
  }
}

void PaintContext::DrawBackdrop(Rect rect, BackdropFilter filter, CornerRadii corner_radii) {
  RequireOpen();
  RequireRect(rect);
  RequireCornerRadii(corner_radii);
  if (rect.IsEmpty() ||
      (!detail::BackdropAccess::Shader(filter) && detail::BackdropAccess::Sampling(filter).blur_sigma == 0.0F)) {
    return;
  }
  corner_radii = detail::NormalizeCornerRadii(rect, corner_radii);
  drawing_.commands_.emplace_back(DrawBackdropCommand{rect, std::move(filter), corner_radii});
  drawing_.has_backdrop_commands_ = true;
  Include(rect);
}

void PaintContext::FillPath(Path path, Brush brush, PathFillRule fill_rule) {
  const Rect brush_bounds = path.Bounds();
  FillPath(std::move(path), std::move(brush), brush_bounds, fill_rule);
}

void PaintContext::FillPath(Path path, Brush brush, Rect brush_bounds, PathFillRule fill_rule) {
  RequireOpen();
  detail::ValidateBrush(brush);
  RequireRect(brush_bounds);
  if (path.IsEmpty() || (BrushUsesBounds(brush) && brush_bounds.IsEmpty())) {
    return;
  }
  const Rect path_bounds = path.Bounds();
  drawing_.commands_.emplace_back(FillPathCommand{std::move(path), std::move(brush), brush_bounds, fill_rule});
  Include(path_bounds);
}

void PaintContext::StrokePath(Path path, Brush brush, StrokeStyle style) {
  const Rect brush_bounds = path.Bounds();
  StrokePath(std::move(path), std::move(brush), brush_bounds, std::move(style));
}

void PaintContext::StrokePath(Path path, Brush brush, Rect brush_bounds, StrokeStyle style) {
  RequireOpen();
  detail::ValidateBrush(brush);
  RequireRect(brush_bounds);
  style = NormalizeStrokeStyle(std::move(style));
  if (path.IsEmpty() || style.width == 0.0F || (BrushUsesBounds(brush) && brush_bounds.IsEmpty())) {
    return;
  }
  const Rect bounds = StrokeBounds(path, style);
  drawing_.commands_.emplace_back(
      StrokePathCommand{std::move(path), std::move(brush), brush_bounds, std::move(style)}
  );
  Include(bounds);
}

void PaintContext::DrawPathShadow(Path path, Color color, Point offset, float blur_radius, PathFillRule fill_rule) {
  RequireOpen();
  RequireColor(color);
  if (!IsFinite(offset)) {
    throw std::invalid_argument("HuxerUI path shadow offset must be finite");
  }
  RequireNonNegative(blur_radius, "HuxerUI path shadow blur radius must be finite and non-negative");
  RecordPathShadow({std::move(path), color, offset, blur_radius, fill_rule});
}

void PaintContext::RecordPathShadow(DrawPathShadowCommand command) {
  if (!command.path.IsEmpty()) {
    Include(detail::ShadowBounds(command));
  }
  drawing_.commands_.emplace_back(std::move(command));
}

void PaintContext::PushClip(Rect rect, CornerRadii corner_radii) {
  RequireOpen();
  RequireRect(rect);
  RequireCornerRadii(corner_radii);
  corner_radii = detail::NormalizeCornerRadii(rect, corner_radii);
  if (!corner_radii.IsUniform()) {
    PushPathClip(Path::RoundedRect(rect, corner_radii));
    return;
  }
  drawing_.commands_.emplace_back(PushClipCommand{rect, corner_radii.top_left});
  clip_stack_.push_back(clip_);
  command_stack_.push_back(StackEntry::Clip);
  const Rect transformed = detail::TransformBounds(transform_, rect);
  clip_ = clip_.has_value() ? std::optional<Rect>{clip_->Intersection(transformed)} : transformed;
}

void PaintContext::PushPathClip(Path path, PathFillRule fill_rule) {
  RequireOpen();
  const Rect bounds = path.Bounds();
  drawing_.commands_.emplace_back(PushPathClipCommand{std::move(path), fill_rule});
  clip_stack_.push_back(clip_);
  command_stack_.push_back(StackEntry::Clip);
  const Rect transformed = detail::TransformBounds(transform_, bounds);
  clip_ = clip_.has_value() ? std::optional<Rect>{clip_->Intersection(transformed)} : transformed;
}

void PaintContext::PopClip() {
  RequireOpen();
  if (clip_stack_.empty() || command_stack_.empty() || command_stack_.back() != StackEntry::Clip) {
    throw std::logic_error("HuxerUI paint clip stack is unbalanced");
  }
  drawing_.commands_.emplace_back(PopClipCommand{});
  clip_ = clip_stack_.back();
  clip_stack_.pop_back();
  command_stack_.pop_back();
}

void PaintContext::PushTransform(Transform2D transform) {
  RequireOpen();
  if (!detail::IsFiniteTransform(transform)) {
    throw std::invalid_argument("HuxerUI paint transform must be finite");
  }
  drawing_.commands_.emplace_back(PushTransformCommand{transform});
  transform_stack_.push_back(transform_);
  command_stack_.push_back(StackEntry::Transform);
  transform_ = detail::ComposeTransform(transform_, transform);
}

void PaintContext::PopTransform() {
  RequireOpen();
  if (transform_stack_.empty() || command_stack_.empty() || command_stack_.back() != StackEntry::Transform) {
    throw std::logic_error("HuxerUI paint transform stack is unbalanced");
  }
  drawing_.commands_.emplace_back(PopTransformCommand{});
  transform_ = transform_stack_.back();
  transform_stack_.pop_back();
  command_stack_.pop_back();
}

void PaintContext::Finish() {
  RequireOpen();
  if (!command_stack_.empty()) {
    throw std::logic_error("HuxerUI paint command stack is unbalanced");
  }
  ++drawing_.revision_;
  finished_ = true;
}

void PaintContext::Include(Rect rect) noexcept {
  rect = detail::TransformBounds(transform_, rect);
  if (clip_.has_value()) {
    rect = rect.Intersection(*clip_);
  }
  if (rect.IsEmpty()) {
    return;
  }
  if (drawing_.bounds_.IsEmpty()) {
    drawing_.bounds_ = rect;
    return;
  }
  const float left = std::min(drawing_.bounds_.x, rect.x);
  const float top = std::min(drawing_.bounds_.y, rect.y);
  const float right = std::max(drawing_.bounds_.x + drawing_.bounds_.width, rect.x + rect.width);
  const float bottom = std::max(drawing_.bounds_.y + drawing_.bounds_.height, rect.y + rect.height);
  drawing_.bounds_ = {
      left,
      top,
      right - left,
      bottom - top,
  };
}

void PaintContext::RequireOpen() const {
  if (finished_) {
    throw std::logic_error("HuxerUI paint context is already finished");
  }
}

bool detail::CanReplayOffscreen(const RenderNode* node) {
  if (!node || !node->visible || node->opacity <= 0.0F) return true;
  const auto replayable = [](const Drawing& paint) {
    return !paint.HasExternalTextureCommands() &&
           std::ranges::none_of(paint.Commands(), [](const PaintCommand& command) {
             return std::holds_alternative<PlacePlatformViewCommand>(command);
           });
  };
  return replayable(node->content) && replayable(node->foreground) &&
         std::ranges::all_of(node->children, CanReplayOffscreen);
}

Size detail::BitmapDimensions(Rect bounds, float scale) {
  const double width = std::ceil(static_cast<double>(bounds.width) * scale);
  const double height = std::ceil(static_cast<double>(bounds.height) * scale);
  if (!IsValid(bounds) || bounds.width == 0.0F || bounds.height == 0.0F ||
      !std::isfinite(scale) || scale <= 0.0F || width > 16384 || height > 16384) {
    throw std::invalid_argument("HuxerUI bitmap dimensions must be positive and at most 16384 pixels per axis");
  }
  return {static_cast<float>(width), static_cast<float>(height)};
}

Result<Bitmap, SnapshotError> detail::RenderDrawing(const RenderNode& node, Rect bounds, float scale) {
  RenderFrame frame;
  frame.scene.root = &node;
  return OffscreenRenderer::Create()->RenderBitmap(frame, bounds, scale);
}

Result<Bitmap, SnapshotError> Drawing::RenderBitmap(Size size, float scale) const {
  RenderNode node;
  node.content = *this;
  return detail::RenderDrawing(node, {0, 0, size.width, size.height}, scale);
}

void detail::OffscreenRenderer::RequireThread() const {
  if (thread_ != std::this_thread::get_id()) {
    throw std::logic_error("HuxerUI offscreen renderer must be used on its creating thread");
  }
}

Result<Bitmap, SnapshotError> detail::OffscreenRenderer::RenderBitmap(const RenderFrame& frame, Rect bounds,
                                                                    float scale, Color background) {
  RequireThread();
  detail::BitmapDimensions(bounds, scale);
  if (!detail::CanReplayOffscreen(frame.scene.root)) {
    return Result<Bitmap, SnapshotError>::Failure(SnapshotError::UnsupportedContent);
  }
  RenderFrame target = frame;
  RenderNode translated;
  if (background.alpha > 0.0F || (frame.scene.root && (bounds.x != 0.0F || bounds.y != 0.0F))) {
    translated.offset = {-bounds.x, -bounds.y};
    if (background.alpha > 0.0F) {
      PaintContext paint(translated.content, bounds);
      paint.DrawRect(bounds, background);
      paint.Finish();
    }
    if (frame.scene.root) translated.children.push_back(frame.scene.root);
    target.scene.root = &translated;
  }
  Bitmap bitmap = Rasterize(target, {0, 0, bounds.width, bounds.height}, scale);
  if (!bitmap.HasValue()) return Result<Bitmap, SnapshotError>::Failure(SnapshotError::BackendFailure);
  return Result<Bitmap, SnapshotError>::Success(std::move(bitmap));
}

} // namespace huxerui
