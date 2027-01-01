#pragma once

#include <cstddef>
#include <span>
#include <utility>
#include <vector>

#include <gdk/gdk.h>

#include <huxerui/linux/external_texture.h>

namespace huxerui::detail {

bool SupportsLinuxGlVersion(GdkGLAPI api, int major, int minor) noexcept;

// Switching contexts can drop GDK's last reference to the previous one. Keep it alive until
// restoration, including when the caller creates and binds its context lazily.
class CurrentGlContextScope final {
public:
  explicit CurrentGlContextScope(GdkGLContext* context = nullptr) : previous_(gdk_gl_context_get_current()) {
    if (previous_) g_object_ref(previous_);
    if (context) gdk_gl_context_make_current(context);
  }

  ~CurrentGlContextScope() {
    if (previous_) {
      gdk_gl_context_make_current(previous_);
      g_object_unref(previous_);
    } else {
      gdk_gl_context_clear_current();
    }
  }

  CurrentGlContextScope(const CurrentGlContextScope&) = delete;
  CurrentGlContextScope& operator=(const CurrentGlContextScope&) = delete;

private:
  GdkGLContext* previous_;
};

class LinuxPixelFrame final {
public:
  LinuxPixelFrame() noexcept = default;
  LinuxPixelFrame(int pixel_width, int pixel_height, std::vector<std::byte> pixels)
      : pixel_width_(pixel_width), pixel_height_(pixel_height), pixels_(std::move(pixels)) {}

  int PixelWidth() const noexcept {
    return pixel_width_;
  }

  int PixelHeight() const noexcept {
    return pixel_height_;
  }

  std::size_t BytesPerRow() const noexcept {
    return static_cast<std::size_t>(pixel_width_) * 4U;
  }

  std::span<const std::byte> Pixels() const noexcept {
    return pixels_;
  }

private:
  int pixel_width_ = 0;
  int pixel_height_ = 0;
  std::vector<std::byte> pixels_;
};

} // namespace huxerui::detail
