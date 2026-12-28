#pragma once

#include <arkui/native_node.h>

#include <functional>
#include <memory>

#include <huxerui/render_scene.h>

namespace huxerui {
class UiWindow;
struct SemanticFrame;

namespace detail {

class PlatformRegistry;
class OhosRenderer;

class OhosPlatformViews final {
public:
  using ForwardTouch = std::function<void(const ArkUI_UIInputEvent*, Point)>;

  OhosPlatformViews(ArkUI_NativeNodeAPI_1& api, ArkUI_NodeHandle root, UiWindow& window,
                    PlatformRegistry& registry, OhosRenderer& renderer, ForwardTouch forward_touch);
  ~OhosPlatformViews();

  // Uses visible semantic anchors to decide which embedded views are accessible. A null snapshot uses ArkUI defaults.
  void Commit(const RenderFrame& frame, const SemanticFrame* semantics, Size viewport, float scale);

  // Drop GPU targets without detaching hosted views or resetting their state.
  void ReleaseBackdrops() noexcept;

  void Clear() noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace detail
} // namespace huxerui
