#include <huxerui/external_texture.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <ranges>
#include <stdexcept>
#include <utility>
#include <vector>

#include <huxerui/app.h>

#include "external_texture_internal.h"

namespace huxerui {

struct ExternalTexture::FrameSubscription::Impl {
  std::function<void()> handler;
  std::atomic<bool> canceled = false;
};

ExternalTexture::FrameSubscription::FrameSubscription(std::shared_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
ExternalTexture::FrameSubscription::FrameSubscription(FrameSubscription&&) noexcept = default;

ExternalTexture::FrameSubscription& ExternalTexture::FrameSubscription::operator=(FrameSubscription&& other) noexcept {
  if (this != &other) {
    Cancel();
    impl_ = std::move(other.impl_);
  }
  return *this;
}

ExternalTexture::FrameSubscription::~FrameSubscription() {
  Cancel();
}

void ExternalTexture::FrameSubscription::Cancel() noexcept {
  if (impl_) {
    // An in-flight handler can keep the weak entry lockable during a concurrent or nested publication.
    impl_->canceled.store(true, std::memory_order_release);
    impl_.reset();
  }
}

ExternalTexture::ExternalTexture(Size intrinsic_size) : intrinsic_size_(intrinsic_size) {
  if (!std::isfinite(intrinsic_size.width) || !std::isfinite(intrinsic_size.height) || intrinsic_size.width <= 0.0F ||
      intrinsic_size.height <= 0.0F) {
    throw std::invalid_argument("HuxerUI external texture intrinsic size must be finite and greater than zero");
  }
}

ExternalTexture::~ExternalTexture() = default;

bool detail::ExternalTextureFrameRequester::CanRequestFrames() {
  std::lock_guard lock(mutex_);
  return !closed_ && static_cast<bool>(dispatch_to_ui_thread_);
}

void detail::ExternalTextureFrameRequester::SetActive(const std::shared_ptr<ExternalTexture>& texture, bool active) {
  if (!texture) {
    throw std::logic_error("HuxerUI external texture must not be empty");
  }
  texture->SetActive(shared_from_this(), active);
}

void detail::ExternalTextureFrameRequester::RequestFrame() {
  UiThreadDispatcher dispatch;
  {
    std::lock_guard lock(mutex_);
    if (closed_ || request_pending_ || !dispatch_to_ui_thread_) {
      return;
    }
    request_pending_ = true;
    dispatch = dispatch_to_ui_thread_;
  }

  const std::weak_ptr<ExternalTextureFrameRequester> weak = weak_from_this();
  try {
    dispatch([weak] {
      const std::shared_ptr<ExternalTextureFrameRequester> requester = weak.lock();
      if (!requester) {
        return;
      }
      std::lock_guard lock(requester->mutex_);
      requester->request_pending_ = false;
      if (requester->closed_) {
        return;
      }
      try {
        requester->ui_window_->RequestFrameAt(requester->ui_window_->Now());
      } catch (...) {
      }
    });
  } catch (...) {
    std::lock_guard lock(mutex_);
    request_pending_ = false;
  }
}

void detail::ExternalTextureFrameRequester::Close() noexcept {
  std::lock_guard lock(mutex_);
  closed_ = true;
  request_pending_ = false;
  ui_window_ = nullptr;
  dispatch_to_ui_thread_ = {};
}

void ExternalTexture::SetActive(
    const std::shared_ptr<detail::ExternalTextureFrameRequester>& requester, bool active
) {
  if (!requester) {
    throw std::logic_error("HuxerUI external texture frame requester must not be empty");
  }
  if (active && !requester->CanRequestFrames()) {
    throw std::logic_error("HuxerUI external texture requires a UI thread dispatcher");
  }
  std::lock_guard lock(mutex_);
  std::erase_if(active_requesters_, [](const auto& entry) { return entry.expired(); });
  const auto found = std::ranges::find_if(active_requesters_, [&requester](const auto& entry) {
    return !entry.owner_before(requester) && !requester.owner_before(entry);
  });
  if (active && found == active_requesters_.end()) {
    active_requesters_.push_back(requester);
  } else if (!active && found != active_requesters_.end()) {
    active_requesters_.erase(found);
  }
}

bool ExternalTexture::IsActive() const noexcept {
  std::lock_guard lock(mutex_);
  return std::ranges::any_of(active_requesters_, [](const auto& entry) {
    const auto requester = entry.lock();
    return requester && requester->CanRequestFrames();
  });
}

ExternalTexture::FrameSubscription ExternalTexture::SubscribeFrameAvailable(std::function<void()> handler) const {
  if (!handler) {
    throw std::invalid_argument("HuxerUI external texture frame handler must not be empty");
  }
  auto listener = std::make_shared<FrameSubscription::Impl>(std::move(handler));
  // Only registration copies the list. Publishers share an immutable snapshot without retaining idle handlers.
  auto next = std::make_shared<FrameListeners>();
  std::lock_guard lock(mutex_);
  if (frame_listeners_) {
    next->reserve(frame_listeners_->size() + 1);
    for (const auto& entry : *frame_listeners_) {
      if (!entry.expired()) {
        next->push_back(entry);
      }
    }
  }
  next->push_back(listener);
  frame_listeners_ = std::move(next);
  return FrameSubscription(std::move(listener));
}

Task<std::optional<Bitmap>> ExternalTexture::SnapshotAsync() const {
  throw std::runtime_error("HuxerUI external texture does not support pixel readback");
  co_return std::nullopt;
}

void ExternalTexture::NotifyFrameAvailable() {
  std::vector<std::shared_ptr<detail::ExternalTextureFrameRequester>> requesters;
  std::shared_ptr<const FrameListeners> listeners;
  {
    std::lock_guard lock(mutex_);
    // Registration and revision advancement share a boundary so a subscriber can check for an existing frame.
    revision_.fetch_add(1, std::memory_order_release);
    if (frame_listeners_ && std::ranges::all_of(*frame_listeners_, [](const auto& entry) { return entry.expired(); })) {
      frame_listeners_.reset();
    }
    listeners = frame_listeners_;
    requesters.reserve(active_requesters_.size());
    for (const auto& entry : active_requesters_) {
      if (auto requester = entry.lock()) {
        requesters.push_back(std::move(requester));
      }
    }
  }
  for (const auto& requester : requesters) {
    requester->RequestFrame();
  }
  if (listeners) {
    for (const auto& entry : *listeners) {
      if (auto listener = entry.lock(); listener && !listener->canceled.load(std::memory_order_acquire)) {
        try {
          listener->handler();
        } catch (...) {
          // A consumer cannot roll back a published frame or interrupt delivery to other consumers.
        }
      }
    }
  }
}

} // namespace huxerui
