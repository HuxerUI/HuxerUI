#pragma once

#include <windows.h>
#include <directmanipulation.h>

#include <optional>

namespace huxerui::detail {

class Win32ManipulationFrames final {
public:
  void Contact(double now) noexcept {
    // SetContact can precede RUNNING by several updates. Bound that wait independently of display refresh.
    if (!active_) pending_until_ = now + 0.25;
  }

  void StatusChanged(DIRECTMANIPULATION_STATUS status) noexcept {
    if (status == DIRECTMANIPULATION_RUNNING || status == DIRECTMANIPULATION_INERTIA) {
      active_ = true;
      pending_until_.reset();
    } else if (status != DIRECTMANIPULATION_READY || active_) {
      Cancel();
    }
  }

  void Cancel() noexcept {
    pending_until_.reset();
    active_ = false;
  }

  bool NeedsFrame(double now) const noexcept {
    return active_ || (pending_until_ && now < *pending_until_);
  }

  bool SuppressWheel(double now, INPUT_MESSAGE_DEVICE_TYPE device, bool control) const noexcept {
    return device == IMDT_TOUCHPAD && !control && NeedsFrame(now);
  }

private:
  std::optional<double> pending_until_;
  bool active_ = false;
};

} // namespace huxerui::detail
