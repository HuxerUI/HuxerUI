#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include <huxerui/bitmap.h>
#include <huxerui/geometry.h>
#include <huxerui/task.h>

namespace huxerui {

namespace detail {
class ExternalTextureFrameRequester;
} // namespace detail

/// Identifies one live platform texture shared by application code, RenderScene, and the matching platform renderer.
///
/// ExternalTexture owns the platform-neutral identity, immutable logical size, frame revision, and committed-visibility
/// state. A platform-specific subclass owns the actual frame mailbox. Share an instance through std::shared_ptr; the
/// object itself is intentionally non-copyable.
///
/// Publishing a frame does not recompose the View or rerecord its Drawing. Active Runtimes observe Revision(),
/// damage the visible destination, and let their renderer acquire the newest platform frame.
/// Subclassing alone does not add rendering support: the active platform renderer must explicitly recognize the
/// concrete texture type and its mailbox contract.
///
/// @code
/// std::shared_ptr<ExternalTexture> preview = camera->PreviewTexture();
/// return Image(preview)
///     .Fit(ImageFit::Cover);
/// @endcode
class ExternalTexture {
public:
  /// Keeps one frame handler registered until cancellation or destruction. Moving transfers the subscription.
  /// The subscription can outlive the texture. Serialize operations on the same subscription handle.
  class FrameSubscription final {
  public:
    FrameSubscription() noexcept = default;
    FrameSubscription(const FrameSubscription&) = delete;
    FrameSubscription& operator=(const FrameSubscription&) = delete;
    FrameSubscription(FrameSubscription&&) noexcept;
    FrameSubscription& operator=(FrameSubscription&&) noexcept;
    ~FrameSubscription();

    /// Cancels future notifications without waiting for a callback that has already passed its cancellation check.
    /// Safe to call repeatedly, including from the handler itself.
    void Cancel() noexcept;

  private:
    struct Impl;
    explicit FrameSubscription(std::shared_ptr<Impl> impl) noexcept;
    std::shared_ptr<Impl> impl_;

    friend class ExternalTexture;
  };

  /// Releases the shared texture identity after its final std::shared_ptr owner is released.
  virtual ~ExternalTexture() = 0;

  /// ExternalTexture identities cannot be copied; copy their std::shared_ptr instead.
  ExternalTexture(const ExternalTexture&) = delete;
  ExternalTexture& operator=(const ExternalTexture&) = delete;

  /// Returns the immutable logical size used by Image measurement and source rectangles, expressed in DIPs.
  ///
  /// Pixel dimensions may differ from this value. A producer whose logical size changes creates a new texture.
  Size IntrinsicSize() const noexcept {
    return intrinsic_size_;
  }

  /// Returns the monotonically increasing publication revision.
  ///
  /// The value advances after each frame has been committed to the concrete texture's mailbox. It does not identify a
  /// platform resource and should only be used to detect a newer publication from the same texture identity.
  std::uint64_t Revision() const noexcept {
    return revision_.load(std::memory_order_acquire);
  }

  /// Returns whether at least one live UiWindow currently displays this texture in its committed RenderScene.
  ///
  /// This is a production hint, not an ownership or lifecycle signal. It may change after any frame commit, and the
  /// producer remains responsible for starting, pausing, and finishing its own work.
  bool IsActive() const noexcept;

  /// Observes new publications even when no window displays the texture. Subscribing does not change IsActive().
  /// @param handler A short, nonblocking callback invoked on the publishing thread after Revision() advances.
  /// Concurrent or nested publications can overlap. Handler exceptions are isolated from the publisher.
  /// @return A move-only subscription. Keep it alive for as long as notifications are needed.
  /// @throws std::invalid_argument If handler is empty.
  ///
  /// There is no initial replay. To include an existing frame, subscribe first, then check Revision() and coalesce
  /// pending work. A concurrent publication may invoke the handler before this call returns. Use weak captures
  /// for consumers that may be destroyed during delivery. Acquire the latest frame on a compatible thread.
  FrameSubscription SubscribeFrameAvailable(std::function<void()> handler) const;

  /// Retains the latest published frame at the call site and returns a lazy pixel readback task.
  /// Call from the owning UI thread, including the browser main thread on Web.
  /// The selected frame survives later publications and Finish().
  /// @return A task yielding a bitmap at the frame's pixel dimensions with Scale() == 1, or std::nullopt before
  /// the first publication.
  /// @throws std::runtime_error When awaited if the texture cannot provide a pixel readback.
  virtual Task<std::optional<Bitmap>> SnapshotAsync() const;

protected:
  /// Creates a texture with a finite, strictly positive immutable logical size.
  ///
  /// Platform subclasses call this once from their constructor. Invalid dimensions throw std::invalid_argument.
  explicit ExternalTexture(Size intrinsic_size);

  /// Commits one already-published mailbox frame to the shared revision and schedules every active UiWindow.
  ///
  /// A concrete Publish operation first stores a complete stable frame, then calls this function exactly once. The
  /// function calls subscribers synchronously, so release mailbox and publication locks before calling it.
  void NotifyFrameAvailable();

private:
  using FrameListeners = std::vector<std::weak_ptr<FrameSubscription::Impl>>;

  void SetActive(const std::shared_ptr<detail::ExternalTextureFrameRequester>& requester, bool active);

  Size intrinsic_size_;
  std::atomic<std::uint64_t> revision_ = 0;
  mutable std::mutex mutex_;
  std::vector<std::weak_ptr<detail::ExternalTextureFrameRequester>> active_requesters_;
  mutable std::shared_ptr<const FrameListeners> frame_listeners_;

  friend class detail::ExternalTextureFrameRequester;
};

} // namespace huxerui
