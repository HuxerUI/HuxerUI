#pragma once

#include <memory>
#include <string_view>

#include <gtk/gtk.h>

#include <huxerui/render_scene.h>
#include <huxerui/text.h>

namespace huxerui::detail {

class LinuxPlatformViews;
class TextLayoutBackend;

// Retains local GSK nodes and bounded raster results across window snapshots.
// Live platform content and backdrop reads keep their original composition order.
class LinuxRenderer final {
public:
  LinuxRenderer();
  ~LinuxRenderer();
  LinuxRenderer(const LinuxRenderer&) = delete;
  LinuxRenderer& operator=(const LinuxRenderer&) = delete;

  void Initialize();

  void ClearSnapshotCache() noexcept;

  void Discard() noexcept;

  // Updates logical text scaling and clears shaped paragraphs only when the effective DPI changes.
  // Invalid or unspecified DPI falls back to 96; retained TextLayouts keep their original geometry.
  bool UpdateTextDpi(double dpi);

  FontMetrics Metrics(const Font& font);

  TextRunMetrics
  MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options);

  TextLayoutMetrics
  MeasureText(std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options = {});

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options = {});

  TextLayoutMetrics
  MeasureText(const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options);

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options);

  void Snapshot(GtkSnapshot* snapshot, const RenderFrame& frame, const LinuxPlatformViews* platform_views = nullptr,
                Size viewport = {}, float scale = 1.0F);

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale);

public:
  struct Impl;

private:
  std::unique_ptr<Impl> impl_;
};

} // namespace huxerui::detail
