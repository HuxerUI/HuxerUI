#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <emscripten/val.h>

#include <huxerui/render_scene.h>
#include <huxerui/text.h>

namespace huxerui::detail {

class TextLayoutBackend;
class WebTextLayout;
void ResetWebFonts();

struct WebViewportMetrics {
  Size viewport{};
  float display_scale = 1.0F;
  std::uint32_t pixel_width = 0;
  std::uint32_t pixel_height = 0;
  double scale_x = 1.0;
  double scale_y = 1.0;

  bool operator==(const WebViewportMetrics&) const = default;
};

WebViewportMetrics ResolveWebViewportMetrics(Size viewport, float display_scale, std::uint32_t device_pixel_width = 0,
                                             std::uint32_t device_pixel_height = 0) noexcept;

class WebRenderer final {
public:
  WebRenderer(std::uintptr_t session_id, emscripten::val canvas);
  ~WebRenderer();

  void SetViewport(Size viewport, float display_scale, std::uint32_t pixel_width = 0, std::uint32_t pixel_height = 0);

  void Invalidate() noexcept;

  void InvalidateTextMetrics() noexcept;

  bool TakeInvalidation() noexcept;

  void BeginFrame();

  FontMetrics Metrics(const Font& font);

  TextRunMetrics
  MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options = {});

  TextLayoutMetrics MeasureText(const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options = {});

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options = {});

  void Draw(const RenderFrame& frame);

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale);

  Bitmap ReadCanvas() const;

  void DrawSlice(
      const emscripten::val& canvas,
      const RenderFrame& frame,
      std::size_t first_command,
      std::size_t command_count,
      bool draw_background,
      bool force_redraw
  );

private:
  struct CachedExternalTexture;
  struct CachedFontMetrics;
  struct CommandRange;

  const emscripten::val* FrameFor(const std::shared_ptr<ExternalTexture>& texture);

  FontMetrics CachedMetrics(const Font& font);

  std::shared_ptr<WebTextLayout> ParagraphFor(const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options, bool drawing);

  void ResetCommandBuffer();

  void FlushCommands();

  std::uint32_t InternFrameString(std::string_view value);

  std::uint32_t InternFrameFont(const Font& font);

  void EncodeBrush(Rect bounds, const Brush& brush, bool stroke);

  void EncodeStrokeStyle(const StrokeStyle& style);

  void EncodePath(const Path& path);

  void DrawTarget(
      const emscripten::val& canvas,
      const RenderFrame& frame,
      CommandRange* range,
      bool draw_background,
      bool force_redraw
  );

  void RenderSceneNode(const RenderNode& node, CommandRange* range, bool apply_opacity = true);

  void ReplayDrawing(const Drawing& drawing, CommandRange* range);

  void RenderCommand(const DrawRectCommand& command);

  void RenderCommand(const DrawTextCommand& command, const TextLayoutBackend* prepared);

  void RenderCommand(const DrawTextRunsCommand& command);

  void RenderCommand(const DrawImageCommand& command);

  void RenderCommand(const DrawExternalTextureCommand& command);

  void RenderCommand(const DrawCircleCommand& command);

  void RenderCommand(const DrawLineCommand& command);

  void RenderCommand(const DrawArcCommand& command);

  void RenderCommand(const DrawBorderCommand& command);

  void RenderCommand(const DrawShadowCommand& command);

  void RenderBackdrop(const DrawBackdropCommand& command, CommandRange& range);

  void RenderCommand(const FillPathCommand& command);

  void RenderCommand(const StrokePathCommand& command);

  void RenderCommand(const DrawPathShadowCommand& command);

  void RenderCommand(const PushClipCommand& command);

  void RenderCommand(const PushPathClipCommand& command);

  void RenderCommand(const PopClipCommand& command);

  void RenderCommand(const PushTransformCommand& command);

  void RenderCommand(const PopTransformCommand& command);

  void RenderCommand(const PlacePlatformViewCommand& command);

  emscripten::val canvas_;
  emscripten::val base_context_;
  emscripten::val context_;
  emscripten::val shadow_canvas_ = emscripten::val::undefined();
  // Resolve on the first backdrop draw. Null records that WebGL could not be initialized.
  emscripten::val backdrop_ = emscripten::val::undefined();
  std::vector<std::shared_ptr<WebTextLayout>> measured_paragraphs_;
  std::vector<std::shared_ptr<WebTextLayout>> drawn_paragraphs_;
  std::vector<CachedFontMetrics> font_metrics_;
  std::size_t paragraph_bytes_ = 0;
  std::size_t drawn_paragraph_bytes_ = 0;
  std::vector<std::unique_ptr<CachedExternalTexture>> external_textures_;
  std::vector<std::uint32_t> command_ops_;
  std::vector<float> command_floats_;
  std::vector<char> command_strings_;
  std::vector<std::pair<std::string, std::uint32_t>> frame_fonts_;
  Size viewport_;
  float display_scale_ = 1.0F;
  std::uint32_t pixel_width_ = 0;
  std::uint32_t pixel_height_ = 0;
  double scale_x_ = 1.0;
  double scale_y_ = 1.0;
  std::uintptr_t session_id_ = 0;
  std::uint64_t external_texture_draw_epoch_ = 0;
  std::uint64_t command_flush_count_ = 0;
  bool has_viewport_size_ = false;
  bool force_redraw_ = true;
  bool offscreen_image_unavailable_ = false;
};

} // namespace huxerui::detail
