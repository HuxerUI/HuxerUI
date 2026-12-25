#pragma once

#include <cstdint>
#include <memory>

#include <emscripten/val.h>

#include <huxerui/geometry.h>
#include <huxerui/platform_registry.h>
#include <huxerui/render_scene.h>

namespace huxerui {
class UiWindow;
}

namespace huxerui::detail {

class WebRenderer;

class WebPlatformViews final {
public:
  WebPlatformViews(WebRenderer& renderer, PlatformRegistry& registry, UiWindow& ui_window,
                   emscripten::val root, emscripten::val base_canvas);
  ~WebPlatformViews();
  WebPlatformViews(const WebPlatformViews&) = delete;
  WebPlatformViews& operator=(const WebPlatformViews&) = delete;

  void SetViewport(Size viewport, float display_scale, std::uint32_t pixel_width = 0, std::uint32_t pixel_height = 0);

  void Commit(const RenderFrame& frame);

  bool HitTest(std::uint32_t token, Point point) const;

  void SynchronizeFocus(std::uint32_t token, bool focus_visible);

  void MoveFocus(std::uint32_t token, bool reverse);

  void Shutdown() noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace huxerui::detail
