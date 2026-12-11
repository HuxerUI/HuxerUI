#pragma once

#import <UIKit/UIKit.h>

#include <cstdint>
#include <memory>

#include <huxerui/semantics.h>

namespace huxerui {
class UiWindow;
}

namespace huxerui::detail {

class UIKitPlatformViews;

class UIKitAccessibility final {
public:
  UIKitAccessibility(UiWindow& ui_window, UIView* root, UIKitPlatformViews& platform_views, id<UITextInput> text_input);
  ~UIKitAccessibility();
  UIKitAccessibility(const UIKitAccessibility&) = delete;
  UIKitAccessibility& operator=(const UIKitAccessibility&) = delete;

  void Commit(std::shared_ptr<const SemanticFrame> frame, bool platform_views_changed);

  NSArray* Elements() const noexcept;

  void Shutdown();

  bool PerformDefault(SemanticNodeId id);

  bool Perform(SemanticNodeId id, SemanticActionKind action);

  bool PerformSelection(SemanticNodeId id, bool selected);

  bool PerformCustom(SemanticNodeId id, std::uint64_t action_id);

  bool PerformScroll(SemanticNodeId id, UIAccessibilityScrollDirection direction);

  void AccessibilityFocusChanged(SemanticNodeId id);

private:
  struct State;
  std::unique_ptr<State> state_;
};

} // namespace huxerui::detail
