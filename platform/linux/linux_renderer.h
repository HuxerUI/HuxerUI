#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>

#include <gtk/gtk.h>

#include <huxerui/render_scene.h>
#include <huxerui/text.h>

namespace huxerui::detail {

class LinuxPlatformViews;
class TextLayoutBackend;

struct LinuxRendererStats {
  std::size_t cached_sequence_nodes = 0;
  std::size_t cached_subtree_nodes = 0;
  std::size_t cached_backdrops = 0;
  std::uint64_t sequence_cache_hits = 0;
  std::uint64_t sequence_cache_misses = 0;
  std::uint64_t subtree_cache_hits = 0;
  std::uint64_t subtree_cache_misses = 0;
  std::uint64_t backdrop_cache_hits = 0;
  std::uint64_t backdrop_filter_executions = 0;
  std::uint64_t native_blur_backdrop_executions = 0;
  std::uint64_t last_backdrop_capture_pixels = 0;
};

// Records the platform-neutral scene into GTK Snapshot nodes, using native GSK
// GPU nodes where equivalent, cached RenderNode subtrees/sequences across frames,
// and Cairo fallbacks where required.
class LinuxRenderer final {
public:
  LinuxRenderer();
  ~LinuxRenderer();

  LinuxRenderer(const LinuxRenderer&) = delete;
  LinuxRenderer& operator=(const LinuxRenderer&) = delete;

  void Initialize();
  void Discard() noexcept;

  // Updates logical text scaling and clears shaped paragraphs only when the effective DPI changes.
  // Invalid or unspecified DPI falls back to 96; retained TextLayouts keep their original geometry.
  [[nodiscard]] bool UpdateTextDpi(double dpi);

  [[nodiscard]] FontMetrics Metrics(const Font& font);
  [[nodiscard]] TextRunMetrics
  MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options);
  [[nodiscard]] TextLayoutMetrics
  MeasureText(std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options = {});
  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options = {});
  [[nodiscard]] TextLayoutMetrics
  MeasureText(const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options);
  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options);

  void Snapshot(GtkSnapshot* snapshot, const RenderFrame& frame, const LinuxPlatformViews* platform_views = nullptr,
                Size viewport = {}, float scale = 1.0F);

  [[nodiscard]] LinuxRendererStats Stats() const noexcept;

public:
  struct Impl;

private:
  std::unique_ptr<Impl> impl_;
};

} // namespace huxerui::detail
