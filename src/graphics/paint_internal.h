#pragma once

#include <string>

#include <huxerui/paint.h>

namespace huxerui {
struct RenderNode;
}

namespace huxerui::detail {

struct BackdropAccess {
  struct ShaderSource {
    BackdropShader::Language language;
    std::string code;
  };

  static const BackdropFilter::Sampling& Sampling(const BackdropFilter& filter) noexcept;
  static const BackdropShader* Shader(const BackdropFilter& filter) noexcept;
  static std::span<const float> Parameters(const BackdropFilter& filter) noexcept;
  static std::span<const ShaderSource> Sources(const BackdropShader& shader) noexcept;
  static std::string_view Source(const BackdropShader& shader, BackdropShader::Language language) noexcept;
  static Rect SampleBounds(const DrawBackdropCommand& command) noexcept;
  static bool HasCommands(const PaintSequence& sequence) noexcept;
};

bool RenderSceneHasBackdrop(const RenderNode* root);

struct BackdropDraw {
  std::size_t command_index;
  const DrawBackdropCommand* command;
  Transform2D transform;
  std::optional<Rect> clip;
  bool complex_clip_or_isolated = false;
};

using BackdropBatch = std::vector<BackdropDraw>;

struct BackdropReplayBounds {
  struct Ordinary {
    Rect bounds;
    bool isolated = false;
  };

  struct SolidFill {
    std::size_t command_index;
    Rect bounds;
    Color color;
  };

  // Indexed by raster command relative to the start of the slice. Stack commands and effects have empty bounds.
  std::vector<Ordinary> ordinary;
  std::vector<SolidFill> leading_fills;
};

// The indices count raster commands in the same order as RenderComposition. A batch never crosses the supplied slice.
std::vector<BackdropBatch> PlanBackdropBatches(
    const RenderNode& root, std::size_t first, std::size_t count, float pixel_padding,
    BackdropReplayBounds* replay = nullptr);

struct BackdropBlurStep {
  int width = 0;
  int height = 0;
  // Source-UV half-texel offsets for 4-tap box downsampling along each reduced axis.
  float offset_u = 0.0F;
  float offset_v = 0.0F;
};

struct BackdropBlurPlan {
  // Maximum residual sigma in texels covered continuously by the 6-pair bilinear Gaussian kernel (radius 12 = 3*sigma).
  static constexpr float kCompactMaxSigma = 4.0F;

  std::vector<BackdropBlurStep> downsample;
  int blur_width = 0;
  int blur_height = 0;
  float blur_sigma_x = 0.0F;
  float blur_sigma_y = 0.0F;
};

BackdropBlurPlan PlanBackdropBlur(int width, int height, float sigma_x, float sigma_y);

using RasterImage = decltype(DrawImageCommand::image);

inline Size RasterImageSize(const RasterImage& image) noexcept {
  return std::visit([](const auto& value) { return value.IntrinsicSize(); }, image);
}

inline float RasterImageScale(const RasterImage& image) noexcept {
  return std::visit([](const auto& value) { return value.Scale(); }, image);
}

std::uint64_t RasterImageIdentity(const RasterImage& image) noexcept;

void ValidateColor(Color color, const char* message);
void ValidateCornerRadii(CornerRadii radii, const char* message);
void ValidateGradient(const LinearGradient& gradient);
void ValidateGradient(const RadialGradient& gradient);
void ValidateBrush(const Brush& brush);
Brush ModulateBrush(const Brush& brush, std::optional<Color> tint, float opacity);
Transform2D ResolveGradientTransform(Rect rect, const LinearGradient& gradient) noexcept;
Transform2D ResolveGradientTransform(Rect rect, const RadialGradient& gradient) noexcept;
void PaintVisualFill(PaintContext& context, Rect bounds, const VisualFill& fill, CornerRadii corner_radii,
                     float opacity = 1.0F);

} // namespace huxerui::detail
