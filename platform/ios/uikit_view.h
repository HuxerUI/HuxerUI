#pragma once

#import <UIKit/UIKit.h>

namespace huxerui {
class UiWindow;
}

namespace huxerui::detail {
class IosUiWindow;
} // namespace huxerui::detail

@interface HuxerUIView : UIView {
@public
  huxerui::UiWindow* huxeruiWindow;
  huxerui::detail::IosUiWindow* huxeruiPlatformWindow;
  __strong NSMutableSet<UITouch*>* huxeruiTouches;
  __strong NSMutableDictionary<NSNumber*, NSNumber*>* huxeruiPointerButtons;
  __strong id<UIDropInteractionDelegate, UIDragInteractionDelegate> huxeruiExternalDropDelegate;
}
- (void)commitHuxerUIFrame;

- (void)cancelHuxerUITouches;

- (void)huxeruiResourceConfigurationDidChange:(NSNotification*)notification;
@end
