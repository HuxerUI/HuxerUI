#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

#include <gtk/gtk.h>

#include <huxerui/render_scene.h>
#include <huxerui/text.h>

namespace huxerui::detail {

class LinuxPlatformViews;
class TextLayoutBackend;

// Records the platform-neutral scene into GTK Snapshot nodes, preferring native GSK GPU nodes
// and retained render-node caches while falling back to Cairo for complex vector primitives.
class LinuxRenderer final {
public:
  struct CacheStats {
    std::uint64_t drawing_node_hits = 0;
    std::uint64_t drawing_node_misses = 0;
    std::uint64_t subtree_node_hits = 0;
    std::uint64_t subtree_node_misses = 0;
    std::uint64_t text_layout_hits = 0;
    std::uint64_t text_layout_misses = 0;
    std::uint64_t text_run_hits = 0;
    std::uint64_t text_run_misses = 0;
    std::uint64_t image_hits = 0;
    std::uint64_t image_misses = 0;
    std::uint64_t shadow_mask_hits = 0;
    std::uint64_t shadow_mask_misses = 0;
  };

  LinuxRenderer();
  ~LinuxRenderer();
  LinuxRenderer(const LinuxRenderer&) = delete;
  LinuxRenderer& operator=(const LinuxRenderer&) = delete;

  void Initialize();

  void Discard() noexcept;

  CacheStats Stats() const noexcept;

  void ResetStats() noexcept;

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
