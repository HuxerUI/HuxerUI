#pragma once

#include <cstdint>
#include <memory>

#include <gtk/gtk.h>

#include <huxerui/geometry.h>

namespace huxerui {

class PlacePlatformViewCommand;
class UiWindow;
struct RenderFrame;

namespace detail {

class PlatformRegistry;

class LinuxPlatformViews final {
public:
  LinuxPlatformViews(UiWindow& ui, PlatformRegistry& registry, GtkWindow* window, GtkWidget* canvas,
                     GtkWidget* input);
  ~LinuxPlatformViews();

  // Returns true when an embedded widget or its placement changed.
  bool Commit(const RenderFrame& frame);

  void Allocate(int width, int height);

  void SnapshotView(GtkSnapshot* snapshot, const PlacePlatformViewCommand& command, bool world_coordinates = false,
                    float subpixel_y = 0.0F) const;

  bool TargetsHuxerUI(Point point) const;

  void SynchronizeFocusFromGtk();

  void ApplyFocusToGtk(bool reverse);

  bool HandleTab(bool reverse);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace detail
} // namespace huxerui
