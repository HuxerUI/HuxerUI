#pragma once

#include <native_window/external_window.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include <huxerui/color.h>
#include <huxerui/render_scene.h>

#include "graphics/paint_internal.h"
#include "ohos_bitmap.h"

struct OH_Drawing_Canvas;

namespace huxerui::detail {

std::uint32_t OhosDrawingColor(Color color);

// The planner borrows commands from a single RenderScene. Only value keys and owned textures survive the next commit.
struct OhosBackdropPlan {
  OhosBackdropPlan() = default;
  OhosBackdropPlan(const RenderScene& scene, std::size_t first, std::size_t count, float scale);

  bool HasShader() const;

  std::vector<BackdropBatch> batches;
  BackdropReplayBounds replay;
};

class OhosRenderer final {
public:
  OhosRenderer();
  ~OhosRenderer();

  FontMetrics Metrics(const Font& font);

  TextRunMetrics MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options);

  TextLayoutMetrics MeasureText(const AttributedText& text, const TextStyle& style, float width,
                                const TextLayoutOptions& options);

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(const AttributedText& text, const TextStyle& style,
                                                              float width, const TextLayoutOptions& options);

  void PaintSlice(OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale, std::size_t first,
                  std::size_t count, const OhosBackdropPlan& plan);

  bool RenderBackdrop(const RenderScene& scene, Size pixels, float scale, std::size_t first,
                      const OhosBackdropPlan& plan, OHNativeWindow* window, std::span<std::byte> readback = {});

  void ReleaseBackdrops() noexcept;

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale);

private:
  struct CachedImage {
    std::uint64_t identity;
    std::size_t byte_size;
    OhosPixelmap pixelmap;
  };

  class ScenePainter;
  struct BackdropGpu;

  OH_PixelmapNative* PixelmapFor(const RasterImage& source);

  std::unique_ptr<BackdropGpu> backdrop_gpu_;
  std::vector<CachedImage> images_;
  std::size_t image_bytes_ = 0;
};

} // namespace huxerui::detail
