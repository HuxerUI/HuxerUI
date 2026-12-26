#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <huxerui/paint.h>

namespace huxerui {
struct Border;
struct RenderFrame;
struct RenderNode;
}

namespace huxerui::detail {

class OffscreenRenderer : public TextMeasurer {
public:
  static std::unique_ptr<OffscreenRenderer> Create();

  TextLayout CreateTextLayout(const AttributedText& text, const TextStyle& style, float width,
                              const TextLayoutOptions& options) override;

  virtual std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float width, const TextLayoutOptions& options) = 0;

  void RequireThread() const;

  Result<Bitmap, SnapshotError> RenderBitmap(const RenderFrame& frame, Rect bounds, float scale,
                                             Color background = Color::Transparent());

private:
  virtual Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale) = 0;
  const std::thread::id thread_ = std::this_thread::get_id();
};

template <class Renderer> class OffscreenRendererImpl final : public OffscreenRenderer {
public:
  template <class... Args> explicit OffscreenRendererImpl(Args&&... args)
      : renderer_(std::forward<Args>(args)...) {}

private:
  FontMetrics Metrics(const Font& font) override {
    RequireThread();
    return renderer_.Metrics(font);
  }

  TextRunMetrics MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options) override {
    RequireThread();
    return renderer_.MeasureRun(text, style, options);
  }

  TextLayoutMetrics MeasureText(const AttributedText& text, const TextStyle& style, float width,
                               const TextLayoutOptions& options) override {
    RequireThread();
    return renderer_.MeasureText(text, style, width, options);
  }

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float width, const TextLayoutOptions& options) override {
    return renderer_.CreatePlatformTextLayout(text, style, width, options);
  }

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale) override {
    return renderer_.Rasterize(frame, bounds, scale);
  }

  Renderer renderer_;
};

bool CanReplayOffscreen(const RenderNode* root);

Size BitmapDimensions(Rect bounds, float scale);

Result<Bitmap, SnapshotError> RenderDrawing(const RenderNode& node, Rect bounds, float scale);

// Conservative paint bounds in the group's local coordinates, before its own offset and transform.
Rect OpacityGroupBounds(const RenderNode& group);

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

  static bool HasCommands(const Drawing& drawing) noexcept;
};

bool RenderSceneHasBackdrop(const RenderNode* root);

struct BackdropRoundedClip {
  Rect rect;
  float corner_radius = 0.0F;

  bool operator==(const BackdropRoundedClip&) const = default;
};

struct BackdropDraw {
  std::size_t command_index;
  const DrawBackdropCommand* command;
  Transform2D transform;
  std::optional<Rect> clip;
  bool complex_clip_or_isolated = false;
  float opacity = 1.0F;
  std::array<BackdropRoundedClip, 2> rounded_clips{};
  std::uint8_t rounded_clip_count = 0;
  // Opacity boundaries split batches, so only the first draw records the enclosing groups.
  // These nodes are borrowed from the current frame and must not be retained after replay.
  std::vector<const RenderNode*> opacity_groups{};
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

// Prunes batches that do not contribute to dirty_bounds and returns the pixel-aligned repaint bounds within viewport.
std::optional<Rect> PlanBackdropRepaint(
    std::span<std::vector<BackdropBatch>> slice_batches, Rect dirty_bounds, Rect viewport, float scale);

std::optional<Rect> PlanBackdropRepaint(
    std::vector<BackdropBatch>& batches, Rect dirty_bounds, Rect viewport, float scale);

// Pixel-aligned sample footprint of this group in the remaining batches of one slice.
Rect BackdropGroupBounds(const RenderNode& group, std::span<const BackdropBatch> remaining, float scale);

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

inline bool BrushIsVisible(const Brush& brush) {
  const auto* color = std::get_if<Color>(&brush.Get());
  return !color || color->alpha > 0.0F;
}

Brush ModulateBrush(const Brush& brush, std::optional<Color> tint, float opacity);

Transform2D ResolveGradientTransform(Rect rect, const LinearGradient& gradient) noexcept;

Transform2D ResolveGradientTransform(Rect rect, const RadialGradient& gradient) noexcept;

void PaintVisualFill(PaintContext& context, Rect bounds, const VisualFill& fill, CornerRadii corner_radii,
                     float opacity = 1.0F);

void PaintSurfaceBorder(PaintContext& context, Rect bounds, const Border& border, CornerRadii corner_radii = {});

} // namespace huxerui::detail
