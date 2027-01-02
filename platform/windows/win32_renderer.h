#pragma once

#include <windows.h>

#include <memory>
#include <string_view>

#include <huxerui/geometry.h>
#include <huxerui/render_scene.h>
#include <huxerui/text.h>

namespace huxerui::detail {

class TextLayoutBackend;

enum class Win32RenderResult {
  Presented,
  Skipped,
  Retry,
  Recreate,
};

class Win32Renderer final {
public:
  struct Offscreen {};

  Win32Renderer();
  explicit Win32Renderer(Offscreen);
  ~Win32Renderer();
  Win32Renderer(const Win32Renderer&) = delete;
  Win32Renderer& operator=(const Win32Renderer&) = delete;

  void Initialize(bool transparent_background = false);

  void Discard() noexcept;

  void ResetDeviceResources() noexcept;

  void UpdateTextLocale();

  void Resize(HWND window, float dpi);

  void DpiChanged(HWND window, float dpi);

  bool EnablePlatformComposition(HWND window);

  FontMetrics Metrics(const Font& font);

  TextRunMetrics
  MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options);

  TextLayoutMetrics
  MeasureText(std::string_view text, const TextStyle& style, float max_width, const TextLayoutOptions& options);

  TextLayoutMetrics
  MeasureText(const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options);

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float max_width, const TextLayoutOptions& options);

  Win32RenderResult Render(HWND window, float dpi, const RenderFrame& frame, const RECT& paint_rect);

  // Waits for queued GPU drawing commands. Presentation by the desktop compositor is a separate step.
  bool WaitForPendingDraws(DWORD timeout_ms) const noexcept;

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale);

  // Copies the last rendered scene into a CPU-readable bitmap, including for a hidden window.
  Bitmap ReadScene(float scale) const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace huxerui::detail
