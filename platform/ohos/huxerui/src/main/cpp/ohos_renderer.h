#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include <huxerui/color.h>
#include <huxerui/render_scene.h>

#include "graphics/paint_internal.h"
#include "ohos_bitmap.h"

struct OH_Drawing_Canvas;

namespace huxerui::detail {

std::uint32_t OhosDrawingColor(Color color);

class OhosRenderer final {
public:
  FontMetrics Metrics(const Font& font);

  TextRunMetrics MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options);

  TextLayoutMetrics MeasureText(const AttributedText& text, const TextStyle& style, float width,
                                const TextLayoutOptions& options);

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(const AttributedText& text, const TextStyle& style,
                                                              float width, const TextLayoutOptions& options);

  void Paint(OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale);

  void PaintSlice(OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale,
                  std::size_t first_command, std::size_t command_count);

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale);

private:
  struct CachedImage {
    std::uint64_t identity;
    std::size_t byte_size;
    OhosPixelmap pixelmap;
  };

  class ScenePainter;

  OH_PixelmapNative* PixelmapFor(const RasterImage& source);

  std::vector<CachedImage> images_;
  std::size_t image_bytes_ = 0;
};

} // namespace huxerui::detail
