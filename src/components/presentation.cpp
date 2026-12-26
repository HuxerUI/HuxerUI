#include <huxerui/presentation.h>

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include <huxerui/animation.h>
#include <huxerui/app.h>
#include <huxerui/file.h>
#include <huxerui/task.h>
#include <huxerui/theme.h>
#include <huxerui/window.h>

#include "huxerui_builtin_resources.h"
#include "internal_access.h"
#include "macros_internal.h"
#include "runtime/profiling_internal.h"
#include "runtime/task_internal.h"
#include "runtime/transition_internal.h"
#include "runtime/ui_window_internal.h"
#include "resources/resource_internal.h"
#include "application/window_internal.h"
#include "application/application_internal.h"
#include "tooltip_internal.h"

namespace huxerui {

PresentationEffect::PresentationEffect(AnimationSpec animation) : animation_(std::move(animation)) {
  detail::ValidateTransitionTiming(animation_, 0.0);
}

PresentationEffect PresentationEffect::Opacity(float value) && {
  return std::move(*this).Opacity(value, animation_);
}

PresentationEffect PresentationEffect::Opacity(float value, AnimationSpec animation) && {
  tracks_.SetOpacity(value, 1.0F);
  SetTiming(detail::MotionTracks::Opacity, animation);
  return std::move(*this);
}

PresentationEffect PresentationEffect::Offset(Point value) && {
  return std::move(*this).Offset(value, animation_);
}

PresentationEffect PresentationEffect::Offset(Point value, AnimationSpec animation) && {
  tracks_.SetOffset(value, {});
  SetTiming(detail::MotionTracks::Offset, animation);
  return std::move(*this);
}

PresentationEffect PresentationEffect::Scale(float value) && {
  return std::move(*this).Scale(value, animation_);
}

PresentationEffect PresentationEffect::Scale(float value, AnimationSpec animation) && {
  if (value <= 0.0F) {
    throw std::invalid_argument("HuxerUI presentation scale must be positive");
  }
  tracks_.SetScale(value, 1.0F);
  SetTiming(detail::MotionTracks::Scale, animation);
  return std::move(*this);
}

PresentationEffect PresentationEffect::Rotation(float degrees) && {
  return std::move(*this).Rotation(degrees, animation_);
}

PresentationEffect PresentationEffect::Rotation(float degrees, AnimationSpec animation) && {
  tracks_.SetRotation(degrees, 0.0F);
  SetTiming(detail::MotionTracks::Rotation, animation);
  return std::move(*this);
}

PresentationEffect PresentationEffect::Origin(TransformOrigin origin) && {
  if (!std::isfinite(origin.x) || !std::isfinite(origin.y)) {
    throw std::invalid_argument("HuxerUI presentation origin must be finite");
  }
  origin_ = origin;
  return std::move(*this);
}

void PresentationEffect::SetTiming(detail::MotionTracks::Channel channel, const AnimationSpec& animation) {
  // Keep overrides in channel order so equivalent effects compare equal regardless of call order.
  // Returning to the shared timing removes the override and avoids a separate controller.
  const auto it = std::ranges::lower_bound(overrides_, channel, {}, &decltype(overrides_)::value_type::first);
  const bool found = it != overrides_.end() && it->first == channel;
  if (animation == animation_) {
    if (found) overrides_.erase(it);
    return;
  }
  detail::ValidateTransitionTiming(animation, 0.0);
  if (found) {
    it->second = animation;
  } else {
    overrides_.emplace(it, channel, animation);
  }
}

namespace detail {

class ToastService : public std::enable_shared_from_this<ToastService> {
public:
  explicit ToastService(LayerController& layers) : layers_(layers) {}

  bool Dismiss(LayerId id);

private:
  LayerId Show(StringVariant message, ToastOptions options, std::shared_ptr<const Environment> environment);

  LayerController layers_;

  friend class huxerui::ToastHandle;
};

struct SnackBarActionRequest {
  StringVariant label;
  std::function<void()> callback;
};

class SnackBarService : public std::enable_shared_from_this<SnackBarService> {
public:
  explicit SnackBarService(LayerController& layers) : layers_(layers) {}

  bool Dismiss(LayerId id);

  void Activate(LayerId id, const std::function<void()>& callback);

private:
  LayerId Show(StringVariant message, std::optional<SnackBarActionRequest> action, SnackBarOptions options,
               std::shared_ptr<const Environment> environment);

  LayerController layers_;
  std::optional<LayerId> replaceable_layer_;

  friend class huxerui::SnackBarHandle;
};

class DialogService {
public:
  explicit DialogService(LayerController& layers) : layers_(layers) {}

  bool Update(LayerId id, ViewFactory content, std::shared_ptr<const Environment> environment);

  bool Update(LayerId id, DialogFactory content, std::shared_ptr<const Environment> environment);

  bool Dismiss(LayerId id);

private:
  LayerId Show(
      StringVariant title,
      StringVariant message,
      StringVariant positive,
      std::optional<StringVariant> negative,
      std::function<void()> on_positive_click,
      std::function<void()> on_negative_click,
      DialogOptions options,
      std::shared_ptr<const Environment> environment
  );

  LayerId Show(ViewFactory content, DialogOptions options, std::shared_ptr<const Environment> environment);

  LayerId Show(DialogFactory content, DialogOptions options, std::shared_ptr<const Environment> environment);

  bool Update(
      LayerId id,
      ViewFactory content,
      const DialogOptions& options,
      std::shared_ptr<const Environment> environment
  );

  std::shared_ptr<LayerTransitionState> ReconcileTransition(
      LayerId id, const std::optional<PresentationMotion>& motion
  );

  ViewFactory PresentedContent(
      ViewFactory content,
      std::shared_ptr<LayerTransitionState> transition,
      std::shared_ptr<LayerId> id,
      bool dismissible
  ) const;

  static View StandardContent(
      const StringVariant& title,
      const StringVariant& message,
      const StringVariant& positive,
      const std::optional<StringVariant>& negative,
      const std::function<void()>& on_positive_click,
      const std::function<void()>& on_negative_click,
      const DialogStyle& style,
      const LayerController& layers,
      LayerId id
  );

  LayerController layers_;

  friend class huxerui::DialogHandle;
  friend class DialogExtension;
};

void DebugMetricsSampler::RecordCommit(double commit_time_seconds, const DamageRegion& damage, Size viewport) noexcept {
  viewport_ = viewport;
  const bool damaged = damage.full || !damage.rects.empty();
  if (!damaged) {
    return;
  }
  ++painted_frame_count_;
  if (std::isfinite(commit_time_seconds)) {
    const double non_negative_commit_time = std::max(0.0, commit_time_seconds);
    total_commit_time_seconds_ += non_negative_commit_time;
    maximum_commit_time_seconds_ = std::max(maximum_commit_time_seconds_, non_negative_commit_time);
  }

  const double viewport_area = static_cast<double>(viewport.width) * static_cast<double>(viewport.height);
  if (damage.full) {
    total_damage_ratio_ += 1.0;
  } else if (viewport_area > 0.0) {
    double damaged_area = 0.0;
    for (const Rect& rect : damage.rects) {
      damaged_area +=
          static_cast<double>(std::max(0.0F, rect.width)) * static_cast<double>(std::max(0.0F, rect.height));
    }
    total_damage_ratio_ += std::clamp(damaged_area / viewport_area, 0.0, 1.0);
  }
}

void DebugMetricsSampler::ResetSampling() noexcept {
  window_initialized_ = false;
  window_started_at_ = 0.0;
  painted_frame_count_ = 0;
  total_commit_time_seconds_ = 0.0;
  maximum_commit_time_seconds_ = 0.0;
  total_damage_ratio_ = 0.0;
  previous_process_metrics_.reset();
  previous_process_timestamp_ = 0.0;
}

DebugMetricsSnapshot DebugMetricsSampler::Sample(double timestamp) noexcept {
  DebugMetricsSnapshot snapshot;
  snapshot.viewport = viewport_;

  if (!window_initialized_) {
    window_initialized_ = true;
    window_started_at_ = timestamp;
  } else {
    snapshot.painted_frame_count = painted_frame_count_;
    const double elapsed = std::max(0.0, timestamp - window_started_at_);
    if (elapsed > 0.0) {
      snapshot.fps = static_cast<float>(static_cast<double>(painted_frame_count_) / elapsed);
    }
    if (painted_frame_count_ > 0) {
      snapshot.average_commit_time_ms =
          static_cast<float>(total_commit_time_seconds_ * 1000.0 / static_cast<double>(painted_frame_count_));
      snapshot.maximum_commit_time_ms = static_cast<float>(maximum_commit_time_seconds_ * 1000.0);
      snapshot.average_damage_ratio =
          static_cast<float>(total_damage_ratio_ / static_cast<double>(painted_frame_count_));
    }
  }

  if (runtime_ != nullptr) {
    const std::optional<ProcessMetrics> process = runtime_->QueryProcessMetrics();
    if (process.has_value()) {
      snapshot.memory_usage_bytes = process->memory_usage_bytes;
      if (previous_process_metrics_.has_value()) {
        const double elapsed = timestamp - previous_process_timestamp_;
        const double cpu_delta = process->cpu_time_seconds - previous_process_metrics_->cpu_time_seconds;
        if (elapsed > 0.0 && std::isfinite(cpu_delta) && cpu_delta >= 0.0) {
          const double processor_count = static_cast<double>(std::max<std::uint32_t>(1, process->processor_count));
          snapshot.cpu_percent =
              static_cast<float>(std::clamp(cpu_delta / elapsed / processor_count * 100.0, 0.0, 100.0));
        }
      }
      previous_process_metrics_ = process;
      previous_process_timestamp_ = timestamp;
    }
  }

  window_started_at_ = timestamp;
  painted_frame_count_ = 0;
  total_commit_time_seconds_ = 0.0;
  maximum_commit_time_seconds_ = 0.0;
  total_damage_ratio_ = 0.0;
  return snapshot;
}

} // namespace detail

namespace {

struct DismissAction {
  std::function<bool()> request;

  static const detail::ModifierDescriptor& Descriptor();
};

class DismissActionExtension final : public NodeExtension {
public:
  DismissActionExtension(ViewNode& node, const DismissAction& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const DismissAction& modifier) {
    request_ = modifier.request;
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    builder.SetOwner({});
    builder.AddAction(0, SemanticActionKind::Dismiss);
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    return local_id == 0 && action.kind == SemanticActionKind::Dismiss && request_ && request_();
  }

private:
  std::function<bool()> request_;
};

const detail::ModifierDescriptor& DismissAction::Descriptor() {
  return detail::ModifierDescriptorFor<DismissAction, DismissActionExtension>();
}

struct ToastLifetime {
  std::weak_ptr<detail::ToastService> service;
  LayerId id = 0;
  double duration = 0.0;

  static const detail::ModifierDescriptor& Descriptor();
};

class ToastLifetimeExtension final : public NodeExtension {
public:
  ToastLifetimeExtension(ViewNode& node, const ToastLifetime& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const ToastLifetime& modifier) {
    service_ = modifier.service;
    id_ = modifier.id;
    duration_ = std::max(0.0, modifier.duration);
  }

  NodeExtension::FrameResult OnFrame(ViewNode&, const FrameInfo& frame) override {
    if (dismissed_) {
      return {};
    }
    if (!started_at_.has_value()) {
      started_at_ = frame.timestamp;
    }
    const double remaining = duration_ - (frame.timestamp - *started_at_);
    if (remaining > 0.0) {
      return {
          false,
          remaining,
      };
    }
    dismissed_ = true;
    if (auto service = service_.lock()) {
      service->Dismiss(id_);
    }
    return {};
  }

private:
  std::weak_ptr<detail::ToastService> service_;
  LayerId id_ = 0;
  double duration_ = 0.0;
  std::optional<double> started_at_;
  bool dismissed_ = false;
};

const detail::ModifierDescriptor& ToastLifetime::Descriptor() {
  return detail::ModifierDescriptorFor<ToastLifetime, ToastLifetimeExtension>();
}

struct SnackBarPauseState {
  void Set(bool& target, bool value) noexcept {
    if (target == value) {
      return;
    }
    target = value;
    ++revision;
  }

  bool Paused() const noexcept {
    return !application_active || surface_hovered || action_hovered || action_focused || action_pressed;
  }

  std::uint64_t revision = 0;
  bool application_active = true;
  bool surface_hovered = false;
  bool action_hovered = false;
  bool action_focused = false;
  bool action_pressed = false;
};

struct SnackBarLifetime {
  std::weak_ptr<detail::SnackBarService> service;
  std::shared_ptr<SnackBarPauseState> pause;
  LayerId id = 0;
  std::optional<double> duration;
  bool application_active = true;

  static const detail::ModifierDescriptor& Descriptor();
};

class SnackBarLifetimeExtension final : public NodeExtension {
public:
  SnackBarLifetimeExtension(ViewNode& node, const SnackBarLifetime& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const SnackBarLifetime& modifier) {
    const bool request_changed = id_ != modifier.id;
    service_ = modifier.service;
    pause_ = modifier.pause;
    id_ = modifier.id;
    pause_->Set(pause_->application_active, modifier.application_active);
    if (request_changed) {
      remaining_ = modifier.duration;
      last_timestamp_.reset();
      pause_revision_ = pause_->revision;
      dismissed_ = false;
    }
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return node.Bounds().Contains(position);
  }

  void OnHover(ViewNode&, const HoverEvent& event) override {
    pause_->Set(pause_->surface_hovered, event.type != HoverEventType::Leave);
  }

  NodeExtension::FrameResult OnFrame(ViewNode&, const FrameInfo& frame) override {
    if (dismissed_ || !remaining_.has_value()) {
      return {};
    }
    if (!last_timestamp_.has_value() || pause_revision_ != pause_->revision) {
      last_timestamp_ = frame.timestamp;
      pause_revision_ = pause_->revision;
    } else if (!pause_->Paused()) {
      *remaining_ -= std::max(0.0, frame.timestamp - *last_timestamp_);
      last_timestamp_ = frame.timestamp;
    }
    if (pause_->Paused()) {
      return {};
    }
    if (*remaining_ > 0.0) {
      return {.wake_after = *remaining_};
    }
    dismissed_ = true;
    if (const auto service = service_.lock()) {
      service->Dismiss(id_);
    }
    return {};
  }

private:
  std::weak_ptr<detail::SnackBarService> service_;
  std::shared_ptr<SnackBarPauseState> pause_;
  LayerId id_ = 0;
  std::optional<double> remaining_;
  std::optional<double> last_timestamp_;
  std::uint64_t pause_revision_ = 0;
  bool dismissed_ = false;
};

const detail::ModifierDescriptor& SnackBarLifetime::Descriptor() {
  return detail::ModifierDescriptorFor<SnackBarLifetime, SnackBarLifetimeExtension>();
}

struct SnackBarActionPause {
  std::shared_ptr<SnackBarPauseState> pause;

  static const detail::ModifierDescriptor& Descriptor();
};

class SnackBarActionPauseExtension final : public NodeExtension {
public:
  SnackBarActionPauseExtension(ViewNode& node, const SnackBarActionPause& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const SnackBarActionPause& modifier) {
    pause_ = modifier.pause;
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return node.Bounds().Contains(position);
  }

  void OnHover(ViewNode&, const HoverEvent& event) override {
    pause_->Set(pause_->action_hovered, event.type != HoverEventType::Leave);
  }

  void OnFocusChanged(ViewNode&, bool focused, bool) override {
    pause_->Set(pause_->action_focused, focused);
  }

  void OnInteraction(ViewNode&, const InteractionState& state,
                     const std::optional<InteractionEvent>&) override {
    pause_->Set(pause_->action_pressed, state.pressed);
  }

private:
  std::shared_ptr<SnackBarPauseState> pause_;
};

const detail::ModifierDescriptor& SnackBarActionPause::Descriptor() {
  return detail::ModifierDescriptorFor<SnackBarActionPause, SnackBarActionPauseExtension>();
}

ToastStyle ResolveToastStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyle(environment, ToastStyle::Default);
}

SnackBarStyle ResolveSnackBarStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyle(environment, SnackBarStyle::Default);
}

DialogStyle ResolveDialogStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyle(environment, DialogStyle::Default);
}

BottomSheetStyle ResolveBottomSheetStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyle(environment, BottomSheetStyle::Default);
}

bool ShowsBottomSheetDragHandle(const BottomSheetStyle& style) {
  return style.drag_handle_size.width > 0.0F && style.drag_handle_size.height > 0.0F && style.drag_handle.alpha > 0.0F;
}

PopupStyle ResolvePopupStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyle(environment, PopupStyle::Default);
}

MenuStyle ResolveMenuStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyle(environment, MenuStyle::Default);
}

struct BottomSheetDragState {
  float offset = 0.0F;
  float visual_offset = 0.0F;
  float dismiss_threshold = 0.0F;
  AnimationSpec settle = SpringSpec{};
  std::function<bool()> dismiss;
  std::uint64_t revision = 0;
  bool dragging = false;
  bool dismiss_requested = false;
  bool dismissed = false;
};

struct BottomSheetDragHandle {
  std::shared_ptr<BottomSheetDragState> state;

  static const detail::ModifierDescriptor& Descriptor();
};

class BottomSheetDragHandleExtension final : public NodeExtension {
public:
  BottomSheetDragHandleExtension(ViewNode& node, const BottomSheetDragHandle& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const BottomSheetDragHandle& modifier) {
    if (state_ == modifier.state) {
      return;
    }
    state_ = modifier.state;
    pointer_id_.reset();
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return state_ && !state_->dismissed && node.IsEnabled() && node.Bounds().Contains(position);
  }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    if (!state_ || state_->dismissed || !node.IsEnabled()) {
      pointer_id_.reset();
      return PointerResult::Ignored;
    }
    const Point host_position = node.LocalToWindow(event.position);
    if (event.type == PointerEventType::Down) {
      pointer_id_ = event.pointer_id;
      pointer_origin_ = host_position.y;
      offset_origin_ = state_->visual_offset;
      state_->offset = offset_origin_;
      state_->dragging = true;
      state_->dismiss_requested = false;
      ++state_->revision;
      return PointerResult::Capture;
    }
    if (!pointer_id_.has_value() || *pointer_id_ != event.pointer_id) {
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Move) {
      state_->offset = std::max(0.0F, offset_origin_ + host_position.y - pointer_origin_);
      ++state_->revision;
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Up) {
      state_->offset = std::max(0.0F, offset_origin_ + host_position.y - pointer_origin_);
      state_->dragging = false;
      state_->dismiss_requested = state_->offset >= state_->dismiss_threshold;
      pointer_id_.reset();
      ++state_->revision;
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Cancel) {
      state_->dragging = false;
      state_->dismiss_requested = false;
      pointer_id_.reset();
      ++state_->revision;
      return PointerResult::Handled;
    }
    return PointerResult::Handled;
  }

private:
  std::shared_ptr<BottomSheetDragState> state_;
  std::optional<std::int64_t> pointer_id_;
  float pointer_origin_ = 0.0F;
  float offset_origin_ = 0.0F;
};

const detail::ModifierDescriptor& BottomSheetDragHandle::Descriptor() {
  return detail::ModifierDescriptorFor<BottomSheetDragHandle, BottomSheetDragHandleExtension>();
}

struct PresentationContentMotion {
  std::shared_ptr<detail::LayerTransitionState> state;
  std::shared_ptr<BottomSheetDragState> bottom_sheet_drag{};
  TransformOrigin origin{};

  static const detail::ModifierDescriptor& Descriptor();
};

class PresentationContentMotionExtension final : public NodeExtension {
public:
  PresentationContentMotionExtension(ViewNode& node, const PresentationContentMotion& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const PresentationContentMotion& modifier) {
    state_ = modifier.state;
    origin_ = modifier.origin;
    if (bottom_sheet_drag_ != modifier.bottom_sheet_drag) {
      bottom_sheet_drag_ = modifier.bottom_sheet_drag;
      drag_revision_ = 0;
      drag_offset_.Set(0.0F);
    }
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    auto& mounted = static_cast<detail::MountedNode&>(node);
    const auto sample = state_->Sample(node, origin_);
    if (!state_->FadesTogether()) mounted.presentation.local_opacity *= sample.opacity;
    mounted.presentation.local_transform =
        detail::ComposeTransform(sample.transform, mounted.presentation.local_transform);
    if (!bottom_sheet_drag_) return {};

    auto& sheet = *bottom_sheet_drag_;
    const float height = node.Bounds().height;
    sheet.dismiss_threshold = std::clamp(height / 3.0F, 56.0F, 160.0F);
    if (drag_revision_ != sheet.revision) {
      drag_revision_ = sheet.revision;
      if (sheet.dragging) {
        // A pause of 100 ms discards stale momentum. Cap short-interval spikes at three sheet heights
        // per second so the release spring behaves consistently across sheet sizes.
        const double dt = frame.timestamp - last_drag_time_;
        const float velocity = dt > 0.0 && dt < 0.1 ? (sheet.offset - sheet.visual_offset) / static_cast<float>(dt)
                                                     : 0.0F;
        drag_offset_.Seek(sheet.offset, std::clamp(velocity, -height * 3.0F, height * 3.0F));
        last_drag_time_ = frame.timestamp;
      } else {
        if (sheet.dismiss_requested) {
          drag_offset_.Set(sheet.offset);
          sheet.dismiss_requested = false;
          sheet.dismissed = sheet.dismiss && sheet.dismiss();
        }
        if (sheet.dismissed) {
          // A handle dismissal changes the target after the layer tick. Start the exit on this release frame.
          state_->Advance(frame);
        } else {
          if (frame.timestamp - last_drag_time_ >= 0.1) drag_offset_.Set(sheet.offset);
          drag_offset_.AnimateTo(0.0F, sheet.settle);
        }
      }
    }
    const MotionAdvanceResult drag = drag_offset_.Advance(frame);
    sheet.visual_offset = drag_offset_.Value();
    state_->drag_fraction = height > 0.0F ? std::clamp(drag_offset_.Value() / height, 0.0F, 1.0F) : 0.0F;
    const float offset = height * (1.0F - state_->Progress()) + drag_offset_.Value();
    mounted.presentation.local_transform =
        detail::ComposeTransform(detail::TranslationTransform({0.0F, offset}), mounted.presentation.local_transform);
    return {drag.needs_frame, drag.wake_after};
  }

private:
  std::shared_ptr<detail::LayerTransitionState> state_;
  std::shared_ptr<BottomSheetDragState> bottom_sheet_drag_;
  TransformOrigin origin_;
  MotionController drag_offset_;
  std::uint64_t drag_revision_ = 0;
  double last_drag_time_ = -1.0;
};

const detail::ModifierDescriptor& PresentationContentMotion::Descriptor() {
  return detail::ModifierDescriptorFor<PresentationContentMotion, PresentationContentMotionExtension>();
}

std::shared_ptr<detail::LayerTransitionState> PresentationTransition(
    const std::optional<PresentationMotion>& motion, bool enter_on_mount = true
) {
  if (!motion.has_value()) {
    return {};
  }
  auto state = std::make_shared<detail::LayerTransitionState>();
  state->enter_on_mount = enter_on_mount;
  state->motion = *motion;
  return state;
}

void UpdatePresentationTransition(
    const std::shared_ptr<detail::LayerTransitionState>& transition, const std::optional<PresentationMotion>& recipe
) {
  transition->motion = recipe.value_or(PresentationMotion{});
}

CrossAxisAlignment ResolveCrossAlignment(HorizontalAlignment alignment) noexcept {
  switch (alignment) {
  case HorizontalAlignment::Start:
    return CrossAxisAlignment::Start;
  case HorizontalAlignment::Center:
    return CrossAxisAlignment::Center;
  case HorizontalAlignment::End:
    return CrossAxisAlignment::End;
  case HorizontalAlignment::Stretch:
    return CrossAxisAlignment::Stretch;
  }
  return CrossAxisAlignment::Start;
}

bool ValidShadow(const Shadow& shadow) {
  return std::isfinite(shadow.offset.x) && std::isfinite(shadow.offset.y) && std::isfinite(shadow.blur_radius) &&
         shadow.blur_radius >= 0.0F && std::isfinite(shadow.spread);
}

bool ValidInsets(const EdgeInsets& insets) noexcept {
  return std::isfinite(insets.top) && insets.top >= 0.0F && std::isfinite(insets.right) && insets.right >= 0.0F &&
         std::isfinite(insets.bottom) && insets.bottom >= 0.0F && std::isfinite(insets.left) && insets.left >= 0.0F;
}

bool ValidCornerRadii(const CornerRadii& radii) noexcept {
  return std::isfinite(radii.top_left) && radii.top_left >= 0.0F && std::isfinite(radii.top_right) &&
         radii.top_right >= 0.0F && std::isfinite(radii.bottom_right) && radii.bottom_right >= 0.0F &&
         std::isfinite(radii.bottom_left) && radii.bottom_left >= 0.0F;
}

bool ValidSurfaceGeometry(const SurfaceStyle& surface) noexcept {
  return (!surface.corner_radii || ValidCornerRadii(*surface.corner_radii)) &&
         (!surface.shadow || ValidShadow(*surface.shadow));
}

void ValidateToastStyle(const ToastStyle& style) {
  if (!ValidInsets(style.padding) || !ValidInsets(style.viewport_padding) || !ValidSurfaceGeometry(style.surface) ||
      !std::isfinite(style.minimum_height) || style.minimum_height < 0.0F ||
      !std::isfinite(style.maximum_width) || style.maximum_width <= 0.0F) {
    throw std::invalid_argument("HuxerUI toast geometry and shadow must be finite with positive maximum width "
                                "and non-negative extents");
  }
}

void ValidateSnackBarStyle(const SnackBarStyle& style) {
  if (!ValidInsets(style.padding) || !ValidInsets(style.viewport_padding) || !ValidInsets(style.action_padding) ||
      !ValidSurfaceGeometry(style.surface) || !std::isfinite(style.content_spacing) ||
      style.content_spacing < 0.0F || !std::isfinite(style.minimum_height) || style.minimum_height < 0.0F ||
      !std::isfinite(style.maximum_width) || style.maximum_width <= 0.0F ||
      !std::isfinite(style.action_minimum_height) || style.action_minimum_height < 0.0F ||
      !ValidCornerRadii(style.action_corner_radii)) {
    throw std::invalid_argument("HuxerUI SnackBar geometry and shadow must be finite with positive maximum width "
                                "and non-negative extents");
  }
}

void ValidateDialogStyle(const DialogStyle& style) {
  if (!ValidInsets(style.content_padding) || !ValidInsets(style.action_padding) ||
      !ValidSurfaceGeometry(style.surface) || !std::isfinite(style.content_spacing) || style.content_spacing < 0.0F ||
      !std::isfinite(style.action_spacing) || style.action_spacing < 0.0F ||
      !std::isfinite(style.action_separator_thickness) ||
      style.action_separator_thickness < 0.0F || !ValidCornerRadii(style.action_corner_radii) ||
      !std::isfinite(style.minimum_action_height) || style.minimum_action_height < 0.0F ||
      !std::isfinite(style.minimum_width) || style.minimum_width < 0.0F || !std::isfinite(style.maximum_width) ||
      style.maximum_width <= 0.0F || style.minimum_width > style.maximum_width ||
      !std::isfinite(style.viewport_margin) || style.viewport_margin < 0.0F) {
    throw std::invalid_argument("HuxerUI dialog geometry and shadow must be finite with positive maximum width "
                                "and non-negative extents");
  }
}

PresentationMotion BottomSheetMotion(const BottomSheetStyle& style) {
  return {
      .enter = PresentationEffect{style.enter}.Opacity(style.hidden_opacity),
      .exit = PresentationEffect{style.exit}.Opacity(style.hidden_opacity),
  };
}

void ValidateBottomSheetStyle(const BottomSheetStyle& style) {
  if (!std::isfinite(style.maximum_width) || style.maximum_width <= 0.0F ||
      !std::isfinite(style.drag_handle_size.width) ||
      style.drag_handle_size.width < 0.0F || !std::isfinite(style.drag_handle_size.height) ||
      style.drag_handle_size.height < 0.0F || !ValidInsets(style.drag_handle_padding) ||
      !ValidSurfaceGeometry(style.surface)) {
    throw std::invalid_argument(
        "HuxerUI bottom sheet geometry and shadow must be finite with positive maximum width and non-negative extents"
    );
  }
}

detail::LayerPlacementKind VerticalLayerPlacementKind(VerticalPlacement placement) noexcept {
  switch (placement) {
  case VerticalPlacement::Top:
    return detail::LayerPlacementKind::TopCenter;
  case VerticalPlacement::Center:
    return detail::LayerPlacementKind::Center;
  case VerticalPlacement::Bottom:
    return detail::LayerPlacementKind::BottomCenter;
  }
  return detail::LayerPlacementKind::Center;
}

detail::LayerPlacement DialogLayerPlacement(const DialogStyle& style) {
  detail::LayerPlacement placement;
  placement.kind = VerticalLayerPlacementKind(style.placement);
  placement.viewport_margin = style.viewport_margin;
  return placement;
}

TransformOrigin VerticalMotionOrigin(VerticalPlacement placement) noexcept {
  switch (placement) {
  case VerticalPlacement::Top:
    return {0.5F, 0.0F};
  case VerticalPlacement::Center:
    return {0.5F, 0.5F};
  case VerticalPlacement::Bottom:
    return {0.5F, 1.0F};
  }
  return {0.5F, 0.5F};
}

bool IsBlankResolvedString(const std::string& value) {
  return value.find_first_not_of(" \t\n\r\f\v") == std::string::npos;
}

ViewFactory SnackBarContent(
    std::weak_ptr<detail::SnackBarService> service,
    std::shared_ptr<LayerId> id,
    StringVariant message,
    std::optional<detail::SnackBarActionRequest> action,
    std::optional<double> duration,
    std::shared_ptr<detail::LayerTransitionState> transition,
    std::shared_ptr<SnackBarPauseState> pause
) {
  return [service = std::move(service),
          id = std::move(id),
          message = std::move(message),
          action = std::move(action),
          duration,
          transition = std::move(transition),
          pause = std::move(pause)] {
    const auto style = ResolveSnackBarStyle(detail::CurrentEnvironment());
    ValidateSnackBarStyle(style);
    if (transition) UpdatePresentationTransition(transition, style.motion);
    std::string resolved_message = UseString(message);
    if (IsBlankResolvedString(resolved_message)) {
      throw std::invalid_argument("HuxerUI SnackBar message must not be empty");
    }

    const bool application_active = UseApplication().LifecycleState() == ApplicationLifecycleState::Active;
    Semantics message_semantics;
    message_semantics.live_region = SemanticLiveRegion::Polite;
    std::vector<View> children;
    children.push_back(
        Text(std::move(resolved_message))
            .Style(style.message_style)
            .With(Grow{1.0F}, detail::BuiltInSemantics{std::move(message_semantics)})
    );

    if (action.has_value()) {
      std::string resolved_action = UseString(action->label);
      if (IsBlankResolvedString(resolved_action)) {
        throw std::invalid_argument("HuxerUI SnackBar action label must not be empty");
      }
      View action_button = Button(std::move(resolved_action))
                               .With(SnackBarActionPause{pause})
                               .OnClick([service, id, callback = action->callback] {
                                 if (const auto active = service.lock()) {
                                   active->Activate(*id, callback);
                                 }
                               });
      ThemeDefinition action_theme;
      action_theme.Set(ButtonStyle{
          .normal = {.background = style.action_background, .corner_radii = style.action_corner_radii},
          .label_style = style.action_text_style,
          .padding = style.action_padding,
          .minimum_height = style.action_minimum_height,
          .indication = style.action_indication,
      });
      children.push_back(Theme {std::move(action_theme), std::move(action_button)});
    }

    Frame surface_frame;
    surface_frame.min_height = style.minimum_height;
    surface_frame.max_width = style.maximum_width;
    View bar = Flow {std::move(children)}.With(
        surface_frame,
        Spacing{style.content_spacing},
        CrossAlign{CrossAxisAlignment::Center},
        Padding{style.padding},
        style.surface,
        ClipChildren{},
        SnackBarLifetime{service, pause, *id, duration, application_active}
    );
    View result = Stack {
      std::move(bar),
    }.With(Padding{style.viewport_padding});
    if (!transition) {
      return result;
    }
    return std::move(result).With(PresentationContentMotion{
        .state = transition,
        .origin = TransformOrigin{0.5F, 1.0F},
    });
  };
}

Semantics DialogOwnerSemantics() {
  Semantics semantics;
  semantics.role = SemanticRole::Dialog;
  return semantics;
}

ViewFactory AnimatedDialogContent(
    ViewFactory content,
    std::shared_ptr<detail::LayerTransitionState> transition,
    std::function<bool()> request_dismiss
) {
  return [content = std::move(content),
          transition = std::move(transition),
          request_dismiss = std::move(request_dismiss)]() -> View {
    const auto style = ResolveDialogStyle(detail::CurrentEnvironment());
    ValidateDialogStyle(style);
    if (transition) {
      UpdatePresentationTransition(transition, style.motion);
      transition->scrim_motion = style.scrim_motion;
    }
    View result = Stack {content()};
    if (transition) {
      result = std::move(result).With(PresentationContentMotion{
          .state = transition,
          .origin = VerticalMotionOrigin(style.placement)
      });
    }
    result = std::move(result).With(detail::BuiltInSemantics{DialogOwnerSemantics()});
    if (request_dismiss) {
      result = std::move(result).With(DismissAction{request_dismiss});
    }
    return std::move(result).LayoutValue<detail::LayerPresentationValue>(
        detail::LayerPresentation{style.scrim, DialogLayerPlacement(style)}
    );
  };
}

ViewFactory BottomSheetContent(
    ViewFactory content,
    std::shared_ptr<detail::LayerTransitionState> transition,
    std::shared_ptr<BottomSheetDragState> drag,
    std::function<bool()> request_dismiss,
    bool dismiss_on_cancel
) {
  return [content = std::move(content),
          transition = std::move(transition),
          drag = std::move(drag),
          request_dismiss = std::move(request_dismiss),
          dismiss_on_cancel] {
    const auto style = ResolveBottomSheetStyle(detail::CurrentEnvironment());
    ValidateBottomSheetStyle(style);
    transition->motion = BottomSheetMotion(style);
    transition->scrim_motion = style.scrim_motion;
    drag->settle = style.settle_motion.value_or(style.enter);
    std::vector<View> children;
    if (ShowsBottomSheetDragHandle(style)) {
      Frame handle_frame;
      handle_frame.width = style.drag_handle_size.width;
      handle_frame.height = style.drag_handle_size.height;
      children.push_back(
          Row {
            Spacer().With(
                handle_frame,
                Grow{0.0F},
                Background{style.drag_handle},
                CornerRadius{style.drag_handle_size.height * 0.5F}
            ),
          }.With(
              Padding{style.drag_handle_padding},
              MainAlign{MainAxisAlignment::Center},
              CrossAlign{CrossAxisAlignment::Center},
              BottomSheetDragHandle{drag}
          )
      );
    }
    children.push_back(Scope(content).Key("sheet-content"));
    View result = Column {std::move(children)}.With(
        CrossAlign{CrossAxisAlignment::Stretch},
        style.surface,
        SafeAreaPadding{.top = false, .right = false, .left = false},
        ClipChildren{},
        PresentationContentMotion{
            .state = transition,
            .bottom_sheet_drag = drag,
        },
        detail::BuiltInSemantics{DialogOwnerSemantics()}
    );
    if (dismiss_on_cancel || ShowsBottomSheetDragHandle(style)) {
      result = std::move(result).With(DismissAction{request_dismiss});
    }
    detail::LayerPlacement placement;
    placement.kind = detail::LayerPlacementKind::BottomCenter;
    placement.safe_area_policy = detail::LayerSafeAreaPolicy::ExtendBottom;
    placement.fill_cross_axis = true;
    placement.maximum_cross_axis_extent = style.maximum_width;
    return std::move(result).LayoutValue<detail::LayerPresentationValue>(
        detail::LayerPresentation{style.scrim, placement}
    );
  };
}

std::shared_ptr<detail::DialogService> DialogServiceFor(const detail::MountedNode& node) {
  const std::any* value = detail::FindEnvironmentValue(node.environment, typeid(detail::DialogService));
  if (!value) {
    throw std::logic_error("HuxerUI dialog service is not available");
  }
  const auto* service = std::any_cast<std::shared_ptr<detail::DialogService>>(value);
  if (!service || !*service) {
    throw std::logic_error("HuxerUI dialog service environment value is invalid");
  }
  return *service;
}

LayerOptions DialogLayerOptions(DialogOptions options, Color scrim) {
  return {
      .level = LayerLevel::Presentation,
      .pointer_policy = LayerPointerPolicy::Barrier,
      .trap_focus = true,
      .dismiss_on_outside_press = options.dismiss_on_outside_press,
      .cancel_policy = options.dismiss_on_cancel ? LayerCancelPolicy::Dismiss : LayerCancelPolicy::Consume,
      .on_dismiss_request = std::move(options.on_dismiss_request),
      .barrier_color = scrim,
  };
}

void ValidateAnchoredOptions(float gap, float viewport_margin, Point offset) {
  if (!std::isfinite(gap) || gap < 0.0F) {
    throw std::invalid_argument("HuxerUI anchored presentation gap must be finite and non-negative");
  }
  if (!std::isfinite(viewport_margin) || viewport_margin < 0.0F) {
    throw std::invalid_argument("HuxerUI anchored presentation viewport margin must be finite and non-negative");
  }
  if (!std::isfinite(offset.x) || !std::isfinite(offset.y)) {
    throw std::invalid_argument("HuxerUI anchored presentation offset must be finite");
  }
}

detail::LayerAnchorSide ResolveAnchorSide(AnchorSide side) noexcept {
  switch (side) {
  case AnchorSide::Below:
    return detail::LayerAnchorSide::Below;
  case AnchorSide::Above:
    return detail::LayerAnchorSide::Above;
  case AnchorSide::Right:
    return detail::LayerAnchorSide::Right;
  case AnchorSide::Left:
    return detail::LayerAnchorSide::Left;
  }
  return detail::LayerAnchorSide::Below;
}

detail::LayerAnchorAlignment ResolveAnchorAlignment(AnchorAlignment alignment) noexcept {
  switch (alignment) {
  case AnchorAlignment::Start:
    return detail::LayerAnchorAlignment::Start;
  case AnchorAlignment::Center:
    return detail::LayerAnchorAlignment::Center;
  case AnchorAlignment::End:
    return detail::LayerAnchorAlignment::End;
  }
  return detail::LayerAnchorAlignment::Start;
}

float AnchorAlignmentOrigin(AnchorAlignment alignment) noexcept {
  switch (alignment) {
  case AnchorAlignment::Start:
    return 0.0F;
  case AnchorAlignment::Center:
    return 0.5F;
  case AnchorAlignment::End:
    return 1.0F;
  }
  return 0.0F;
}

TransformOrigin AnchorMotionOrigin(AnchorPlacement placement) noexcept {
  const float alignment = AnchorAlignmentOrigin(placement.alignment);
  switch (placement.side) {
  case AnchorSide::Below:
    return {alignment, 0.0F};
  case AnchorSide::Above:
    return {alignment, 1.0F};
  case AnchorSide::Right:
    return {0.0F, alignment};
  case AnchorSide::Left:
    return {1.0F, alignment};
  }
  return {};
}

detail::LayerPlacement AnchoredPlacement(Rect anchor, AnchorPlacement placement, float gap, float viewport_margin,
                                         Point offset, bool constrain_to_anchor_side = false) {
  return detail::LayerPlacement{
      .kind = detail::LayerPlacementKind::Anchored,
      .anchor = anchor,
      .preferred_side = ResolveAnchorSide(placement.side),
      .alignment = ResolveAnchorAlignment(placement.alignment),
      .gap = gap,
      .viewport_margin = viewport_margin,
      .offset = offset,
      .constrain_to_anchor_side = constrain_to_anchor_side,
  };
}

LayerOptions BottomSheetLayerOptions(BottomSheetOptions options, Color scrim) {
  return {
      .level = LayerLevel::Presentation,
      .pointer_policy = LayerPointerPolicy::Barrier,
      .trap_focus = true,
      .dismiss_on_outside_press = options.dismiss_on_outside_press,
      .cancel_policy = options.dismiss_on_cancel ? LayerCancelPolicy::Dismiss : LayerCancelPolicy::Consume,
      .on_dismiss_request = std::move(options.on_dismiss_request),
      .barrier_color = scrim,
  };
}

LayerOptions PopupLayerOptions(PopupOptions options) {
  return {
      .level = LayerLevel::Presentation,
      .pointer_policy = options.dismiss_on_outside_press ? LayerPointerPolicy::Barrier : LayerPointerPolicy::Content,
      .trap_focus = options.trap_focus,
      .dismiss_on_outside_press = options.dismiss_on_outside_press,
      .cancel_policy = options.dismiss_on_cancel ? LayerCancelPolicy::Dismiss : LayerCancelPolicy::Consume,
      .on_dismiss_request = std::move(options.on_dismiss_request),
      .barrier_color = std::nullopt,
  };
}

ViewFactory AnimatedPopupContent(ViewFactory content, AnchorPlacement preferred_placement,
                                 std::shared_ptr<detail::LayerTransitionState> transition) {
  return [content = std::move(content), preferred_placement, transition = std::move(transition)]() -> View {
    const PopupStyle style = ResolvePopupStyle(detail::CurrentEnvironment());
    if (transition) {
      UpdatePresentationTransition(transition, style.motion);
    }
    View result = Stack {content()};
    if (transition) {
      result = std::move(result).With(PresentationContentMotion{
          .state = transition,
          .origin = AnchorMotionOrigin(preferred_placement),
      });
    }
    return result;
  };
}

LayerOptions MenuLayerOptions(MenuOptions options, bool submenu) {
  // The root barrier owns outside dismissal; content-only descendants leave their visible ancestors interactive.
  return {
      .level = LayerLevel::Presentation,
      .pointer_policy = submenu ? LayerPointerPolicy::Content : LayerPointerPolicy::Barrier,
      .trap_focus = true,
      .dismiss_on_outside_press = !submenu && options.dismiss_on_outside_press,
      .cancel_policy = options.dismiss_on_cancel ? LayerCancelPolicy::Dismiss : LayerCancelPolicy::Consume,
      .on_dismiss_request = std::move(options.on_dismiss_request),
      .barrier_color = std::nullopt,
  };
}

void ValidateMenuStyle(const MenuStyle& style) {
  if (!std::isfinite(style.minimum_width) || style.minimum_width < 0.0F ||
      !std::isfinite(style.minimum_item_height) || style.minimum_item_height < 0.0F ||
      !std::isfinite(style.separator_thickness) || style.separator_thickness < 0.0F ||
      !std::isfinite(style.item_content_spacing) || style.item_content_spacing < 0.0F ||
      !std::isfinite(style.shortcut_spacing) || style.shortcut_spacing < 0.0F ||
      !std::isfinite(style.icon_size) || style.icon_size < 0.0F || !ValidInsets(style.separator_padding) ||
      !ValidInsets(style.content_padding) || !ValidInsets(style.item_padding) ||
      !ValidSurfaceGeometry(style.surface) || !ValidCornerRadii(style.item_corner_radii)) {
    throw std::invalid_argument("HuxerUI menu geometry and shadow must be finite and non-negative");
  }
  if (style.maximum_height.has_value() && (!std::isfinite(*style.maximum_height) || *style.maximum_height <= 0.0F)) {
    throw std::invalid_argument("HuxerUI menu maximum height must be finite and positive");
  }
}

class DebugOverlayLayout final : public Layout<DebugOverlayLayout> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const Constraints loose = constraints.Loose();
    LayoutResult result;
    if (node.ChildCount() > 0) {
      ViewNode& panel = node.ChildAt(0);
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
      Constraints panel_constraints = loose;
      panel_constraints.max_height = std::max(0.0F, panel_constraints.max_height - 16.0F);
      context.Measure(panel, panel_constraints);
#else
      context.Measure(panel, loose);
#endif
      result.Place(
          panel,
          {
              std::min(16.0F, std::max(0.0F, constraints.max_width - panel.LayoutSize().width)),
              std::min(16.0F, std::max(0.0F, constraints.max_height - panel.LayoutSize().height)),
          }
      );
    }
    if (node.ChildCount() > 1) {
      constexpr float corner_inset = 30.0F;
      ViewNode& ribbon = node.ChildAt(1);
      context.Measure(ribbon, loose);
      result.Place(
          ribbon,
          {
              constraints.max_width - corner_inset - ribbon.LayoutSize().width * 0.5F,
              corner_inset - ribbon.LayoutSize().height * 0.5F,
          }
      );
    }
    result.SetSize(constraints.Constrain({constraints.max_width, constraints.max_height}));
    return result;
  }
};

class MenuItemLayout final : public Layout<MenuItemLayout> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    if (node.ChildCount() != 2) {
      throw std::logic_error("HuxerUI menu item layout requires content and a trailing item");
    }
    const Constraints loose = constraints.Loose();
    ViewNode& content = node.ChildAt(0);
    ViewNode& trailing = node.ChildAt(1);
    const Size trailing_size = context.Measure(trailing, loose);
    const float spacing = node.Spacing();
    Constraints content_constraints = loose;
    if (content_constraints.HasBoundedWidth()) {
      content_constraints.max_width = std::max(0.0F, content_constraints.max_width - trailing_size.width - spacing);
    }
    const Size content_size = context.Measure(content, content_constraints);
    const Size size = constraints.Constrain({
        content_size.width + spacing + trailing_size.width,
        std::max(content_size.height, trailing_size.height),
    });

    LayoutResult result;
    result.Place(content, {0.0F, (size.height - content_size.height) * 0.5F});
    result.Place(trailing, {size.width - trailing_size.width, (size.height - trailing_size.height) * 0.5F});
    result.SetSize(size);
    return result;
  }
};

constexpr Color debug_ribbon_background = Color::Rgb(155, 38, 52);
constexpr Color debug_ribbon_foreground = Color::White();
constexpr Color debug_ribbon_shadow = Color::Rgb(0, 0, 0, 0.32F);
constexpr Color debug_panel_background = Color::Rgb(17, 22, 31, 0.97F);
constexpr Color debug_panel_foreground = Color::White();
constexpr Color debug_panel_secondary = Color::Rgb(164, 174, 190);
constexpr Color debug_metric_background = Color::Rgb(255, 255, 255, 0.065F);
constexpr Color debug_shadow_color = Color::Rgb(0, 0, 0, 0.42F);
constexpr Color debug_live_color = Color::Rgb(67, 209, 125);
constexpr Color debug_layout_bounds_color = Color::Rgb(45, 212, 191, 0.9F);
constexpr Color debug_layout_padding_color = Color::Rgb(251, 191, 36, 0.28F);
constexpr Color debug_layout_content_color = Color::Rgb(251, 191, 36, 0.9F);
constexpr Color debug_layout_gap_color = Color::Rgb(236, 72, 153, 0.3F);
constexpr Color debug_layout_alignment_color = Color::Rgb(74, 222, 128, 0.9F);
constexpr Color debug_layout_scroll_color = Color::Rgb(96, 165, 250, 0.95F);
constexpr Color debug_layout_clip_color = Color::Rgb(248, 113, 113, 0.95F);

struct DebugLayoutGuides {
  bool visible;

  static const detail::ModifierDescriptor& Descriptor();

  bool operator==(const DebugLayoutGuides&) const = default;
};

struct DebugGuideLine {
  Point start;
  Point end;

  bool operator==(const DebugGuideLine&) const = default;
};

struct DebugGuide {
  std::variant<Rect, DebugGuideLine> geometry;
  Rect clip;
  Color color;
  float stroke_width = 0.0F;

  bool operator==(const DebugGuide&) const = default;
};

void AppendDebugGuide(std::vector<DebugGuide>& guides, Rect bounds, Rect clip, Color color, float stroke_width = 0.0F) {
  if (bounds.Intersects(clip)) {
    guides.push_back({bounds, clip, color, stroke_width});
  }
}

void CollectDebugPadding(std::vector<DebugGuide>& guides, const detail::MountedNode& node, Rect clip) {
  if (node.resolved_padding == EdgeInsets{} || node.bounds.IsEmpty()) {
    return;
  }
  const Rect content = node.ContentBounds().Intersection(node.bounds);
  const float right = node.bounds.x + node.bounds.width;
  const float bottom = node.bounds.y + node.bounds.height;
  const float left_edge = std::clamp(content.x, node.bounds.x, right);
  const float top_edge = std::clamp(content.y, node.bounds.y, bottom);
  const float right_edge = left_edge + content.width;
  const float bottom_edge = top_edge + content.height;
  const Rect padding[] = {
      {node.bounds.x, node.bounds.y, node.bounds.width, top_edge - node.bounds.y},
      {node.bounds.x, bottom_edge, node.bounds.width, bottom - bottom_edge},
      {node.bounds.x, top_edge, left_edge - node.bounds.x, content.height},
      {right_edge, top_edge, right - right_edge, content.height},
  };
  for (const Rect band : padding) {
    if (!band.IsEmpty()) {
      AppendDebugGuide(guides, node.LocalToWindowBounds(band), clip, debug_layout_padding_color);
    }
  }
  if (!content.IsEmpty()) {
    AppendDebugGuide(guides, node.LocalToWindowBounds(content), clip, debug_layout_content_color, 1.0F);
  }
}

void CollectDebugAxisLayout(std::vector<DebugGuide>& guides, const detail::MountedNode& node, Rect clip, bool vertical) {
  const Rect content = node.ContentBounds();
  if (content.IsEmpty()) {
    return;
  }
  const float main_start = vertical ? content.y : content.x;
  const float main_extent = vertical ? content.height : content.width;
  const float cross_start = vertical ? content.x : content.y;
  const float cross_extent = vertical ? content.width : content.height;
  const auto append_gap = [&](float start, float end) {
    if (end > start) {
      const float extent = end - start;
      const Rect gap = vertical ? Rect{cross_start, start, cross_extent, extent}
                                : Rect{start, cross_start, extent, cross_extent};
      AppendDebugGuide(guides, node.LocalToWindowBounds(gap), clip, debug_layout_gap_color);
    }
  };

  std::optional<float> previous_end;
  for (const auto& child : node.children) {
    if (!child->participates_in_layout) {
      continue;
    }
    const float start = vertical ? child->layout_offset.y : child->layout_offset.x;
    const float end = start + (vertical ? child->bounds.height : child->bounds.width);
    if (previous_end.has_value()) {
      append_gap(*previous_end, start);
    }
    if (child->kind == detail::NodeKind::Spacer) {
      append_gap(start, end);
    }
    previous_end = end;
  }
  if (!previous_end.has_value()) {
    return;
  }

  const auto window_point = [&](float main, float cross) {
    return node.LocalToWindow(vertical ? Point{cross, main} : Point{main, cross});
  };
  const auto append_line = [&](Point start, Point end) {
    const Rect bounds{
        std::min(start.x, end.x) - 0.5F,
        std::min(start.y, end.y) - 0.5F,
        std::abs(start.x - end.x) + 1.0F,
        std::abs(start.y - end.y) + 1.0F,
    };
    if (start != end && bounds.Intersects(clip)) {
      guides.push_back({DebugGuideLine{start, end}, clip, debug_layout_alignment_color});
    }
  };
  const auto main_line = [&](float fraction) {
    const float main = main_start + main_extent * fraction;
    append_line(window_point(main, cross_start), window_point(main, cross_start + cross_extent));
  };
  const auto cross_line = [&](float fraction) {
    const float cross = cross_start + cross_extent * fraction;
    append_line(window_point(main_start, cross), window_point(main_start + main_extent, cross));
  };
  switch (node.MainAlignment()) {
  case MainAxisAlignment::Start:
    main_line(0.0F);
    break;
  case MainAxisAlignment::Center:
    main_line(0.5F);
    break;
  case MainAxisAlignment::End:
    main_line(1.0F);
    break;
  case MainAxisAlignment::SpaceBetween:
  case MainAxisAlignment::SpaceAround:
  case MainAxisAlignment::SpaceEvenly:
    break;
  }
  switch (node.CrossAlignment()) {
  case CrossAxisAlignment::Start:
    cross_line(0.0F);
    break;
  case CrossAxisAlignment::Center:
    cross_line(0.5F);
    break;
  case CrossAxisAlignment::End:
    cross_line(1.0F);
    break;
  case CrossAxisAlignment::Stretch:
    cross_line(0.0F);
    cross_line(1.0F);
    break;
  }
}

void CollectDebugLayout(std::vector<DebugGuide>& guides, const detail::MountedNode& node, Rect clip) {
  if (clip.IsEmpty() || !node.participates_in_layout || node.presentation.suppress_render ||
      node.PresentationOpacity() <= 0.0F) {
    return;
  }
  CollectDebugPadding(guides, node, clip);
  if (!node.bounds.IsEmpty() && node.kind != detail::NodeKind::Scope && node.kind != detail::NodeKind::Environment) {
    AppendDebugGuide(guides, node.PresentationBounds(), clip, debug_layout_bounds_color, 1.0F);
  }
  if (node.layout_descriptor != nullptr) {
    const auto type = node.layout_descriptor->type;
    if (type == typeid(Row) || type == typeid(Column)) {
      CollectDebugAxisLayout(guides, node, clip, type == typeid(Column));
    }
  }
  Rect child_clip = clip;
  const bool scrolls = detail::IsScrollContainer(node);
  const auto child_clips = detail::ResolveChildClips(node);
  for (std::size_t index = 0; index < child_clips.size(); ++index) {
    const Rect local_bounds = detail::RenderClipBounds(child_clips[index]);
    const Rect bounds = local_bounds.IsEmpty() ? Rect{} : node.LocalToWindowBounds(local_bounds);
    // ResolveChildClips appends the scroll viewport after any explicit clips.
    const Color color =
        scrolls && index + 1 == child_clips.size() ? debug_layout_scroll_color : debug_layout_clip_color;
    AppendDebugGuide(guides, bounds, clip, color, 2.0F);
    child_clip = child_clip.Intersection(bounds);
  }
  for (const auto& child : node.children) {
    CollectDebugLayout(guides, *child, child_clip);
  }
}

class DebugLayoutGuidesExtension final : public NodeExtension {
public:
  DebugLayoutGuidesExtension(ViewNode&, const DebugLayoutGuides& modifier) : visible_(modifier.visible) {}

  void Update(ViewNode&, const DebugLayoutGuides& modifier) {
    visible_ = modifier.visible;
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer&) override {
    if (!visible_) {
      if (guides_.empty()) {
        return PaintInvalidation::None;
      }
      guides_.clear();
      return PaintInvalidation::Content;
    }
    const auto& mounted = static_cast<const detail::MountedNode&>(node);
    const detail::MountedNode* root = detail::InternalAccess::RootNode(*mounted.ui_window);
    next_guides_.clear();
    if (root != nullptr) {
      // The debug overlay fills the window, so window coordinates are also its local paint coordinates.
      CollectDebugLayout(next_guides_, *root, mounted.bounds);
    }
    if (guides_ == next_guides_) {
      return PaintInvalidation::None;
    }
    guides_.swap(next_guides_);
    return PaintInvalidation::Content;
  }

  void PaintBehindContent(const ViewNode& node, PaintContext& context) const override {
    const Rect viewport = node.Bounds();
    Rect clip = viewport;
    for (const DebugGuide& guide : guides_) {
      if (clip != guide.clip) {
        if (clip != viewport) {
          context.PopClip();
        }
        clip = guide.clip;
        if (clip != viewport) {
          context.PushClip(clip);
        }
      }
      if (const auto* line = std::get_if<DebugGuideLine>(&guide.geometry)) {
        context.DrawLine(line->start, line->end, guide.color, StrokeStyle{});
      } else if (guide.stroke_width > 0.0F) {
        context.DrawBorder(std::get<Rect>(guide.geometry), guide.color, StrokeStyle{.width = guide.stroke_width});
      } else {
        context.DrawRect(std::get<Rect>(guide.geometry), guide.color);
      }
    }
    if (clip != viewport) {
      context.PopClip();
    }
  }

private:
  bool visible_;
  std::vector<DebugGuide> guides_;
  std::vector<DebugGuide> next_guides_;
};

const detail::ModifierDescriptor& DebugLayoutGuides::Descriptor() {
  return detail::ModifierDescriptorFor<DebugLayoutGuides, DebugLayoutGuidesExtension>();
}

struct DebugSampler {
  std::shared_ptr<detail::DebugMetricsSampler> metrics;
  State<detail::DebugMetricsSnapshot> snapshot;
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
  std::shared_ptr<detail::ProfileRecorder> recorder;
#endif

  static const detail::ModifierDescriptor& Descriptor();
};

class DebugSamplerExtension final : public NodeExtension {
public:
  DebugSamplerExtension(ViewNode& node, const DebugSampler& modifier) {
    Update(node, modifier);
    if (metrics_) {
      metrics_->ResetSampling();
    }
  }

  void Update(ViewNode&, const DebugSampler& modifier) {
    metrics_ = modifier.metrics;
    snapshot_ = modifier.snapshot;
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
    recorder_ = modifier.recorder;
#endif
  }

  NodeExtension::FrameResult OnFrame(ViewNode&, const FrameInfo& frame) override {
    constexpr double sample_interval = 1.0;
    const double remaining = next_sample_at_.value_or(frame.timestamp) - frame.timestamp;
    if (remaining > 0.0) {
      return {
          .needs_frame = false,
          .wake_after = remaining,
      };
    }
    if (metrics_) {
      auto sampled = metrics_->Sample(frame.timestamp);
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
      if (recorder_) {
        sampled.recorded_frame_count = recorder_->FrameCount();
        sampled.recording = recorder_->IsRecording();
        sampled.trace_full = recorder_->Truncated();
      }
#endif
      if (snapshot_.Get() != sampled) {
        snapshot_ = sampled;
      }
    }
    next_sample_at_ = frame.timestamp + sample_interval;
    return {
        .needs_frame = false,
        .wake_after = sample_interval,
    };
  }

private:
  std::shared_ptr<detail::DebugMetricsSampler> metrics_;
  State<detail::DebugMetricsSnapshot> snapshot_;
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
  std::shared_ptr<detail::ProfileRecorder> recorder_;
#endif
  std::optional<double> next_sample_at_;
};

const detail::ModifierDescriptor& DebugSampler::Descriptor() {
  return detail::ModifierDescriptorFor<DebugSampler, DebugSamplerExtension>();
}

std::string FormatOneDecimal(float value) {
  const int tenths = std::max(0, static_cast<int>(std::lround(value * 10.0F)));
  return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
}

std::string FormatMemory(std::uint64_t bytes) {
  constexpr double bytes_per_megabyte = 1024.0 * 1024.0;
  return FormatOneDecimal(static_cast<float>(static_cast<double>(bytes) / bytes_per_megabyte)) + " MiB";
}

View DebugMetricCard(std::string label, std::string value, std::string detail, Color accent) {
  Frame frame;
  frame.height = 64.0F;
  return Column {
    Text(std::move(label)).Style(TextStyle{Font::System(10.0F).WithWeight(FontWeight::SemiBold), accent}),
    Text(std::move(value))
        .Style(TextStyle{Font::System(18.0F).WithWeight(FontWeight::SemiBold), debug_panel_foreground}),
    Text(std::move(detail)).Style(TextStyle{Font::System(10.0F), debug_panel_secondary}),
  }.With(frame, Grow{}, Spacing{1.0F}, Padding{8.0F}, Background{debug_metric_background}, CornerRadius{8.0F});
}

#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
struct DebugTraceFile {
  explicit DebugTraceFile(File value) : file(std::move(value)) {}
  ~DebugTraceFile() { HUXERUI_DISCARD(file.Delete()); }

  File file;
};

struct DebugTraceExport {
  std::shared_ptr<DebugTraceFile> prepared;
  std::string message;
  bool busy = false;

  bool operator==(const DebugTraceExport&) const = default;
};

std::shared_ptr<DebugTraceFile> PrepareDebugTrace(const std::shared_ptr<detail::ProfileRecorder>& recorder,
                                                  const File& directory) {
  static std::atomic<std::uint64_t> next_identity{1};
  const auto timestamp = std::chrono::steady_clock::now().time_since_epoch().count();
  auto trace = std::make_shared<DebugTraceFile>(directory.Child(
      "huxerui-trace-" + std::to_string(timestamp) + "-" + std::to_string(next_identity++) + ".json"));
  recorder->WriteTraceFile(std::filesystem::u8path(trace->file.Path()));
  return trace;
}

View DebugProfileControls(const std::shared_ptr<detail::ProfileRecorder>& recorder,
                          State<DebugTraceExport> export_state, const TaskScope& tasks) {
  if (!recorder) {
    return {};
  }
  const auto application = UseApplication();
  const auto picker = UseService<FilePicker>();
  const bool can_save = picker->CanSaveFiles();
  const bool has_frames = recorder->FrameCount() != 0;
  const bool recording = recorder->IsRecording();
  const auto stop = [recorder, application, can_save, export_state, tasks] {
    if (export_state->busy) {
      return;
    }
    export_state = DebugTraceExport{.message = "Preparing trace…", .busy = true};
    HUXERUI_DISCARD(tasks.Launch([=]() -> Task<void> {
      co_await Delay({});
      recorder->Stop();
      if (!can_save || recorder->FrameCount() == 0) {
        export_state = DebugTraceExport{};
        co_return;
      }
      try {
        const File directory = application.Directories().temporary_directory;
        std::shared_ptr<DebugTraceFile> trace;
        if (detail::WorkerConcurrency() != 0) {
          trace = co_await RunWorker(PrepareDebugTrace, recorder, directory);
        } else {
          trace = PrepareDebugTrace(recorder, directory);
        }
        export_state = DebugTraceExport{.prepared = std::move(trace)};
      } catch (const std::exception&) {
        export_state = DebugTraceExport{.message = "Could not prepare the trace"};
      }
    }));
  };
  const auto start = [recorder, export_state, tasks] {
    if (export_state->busy) {
      return;
    }
    DebugTraceExport pending = export_state;
    pending.busy = true;
    export_state = pending;
    HUXERUI_DISCARD(tasks.Launch([recorder, export_state, pending = std::move(pending)]() mutable -> Task<void> {
      co_await Delay({});
      try {
        recorder->Start();
        export_state = DebugTraceExport{};
      } catch (const std::exception&) {
        pending.busy = false;
        pending.message = "Could not start recording";
        export_state = std::move(pending);
      }
    }));
  };

  const auto prepared = export_state->prepared;
  View export_button;
  if (prepared) {
    export_button = Button("Export trace").OnClick([picker, prepared, export_state, tasks] {
      if (export_state->busy || export_state->prepared != prepared) {
        return;
      }
      export_state = DebugTraceExport{.prepared = prepared, .message = "Exporting trace…", .busy = true};
      HUXERUI_DISCARD(tasks.Launch([=]() -> Task<void> {
        constexpr std::string_view filename = "huxerui-trace.json";
        SaveFileResult result;
        try {
          result = co_await picker->SaveFileAsync(prepared->file, {
            .suggested_name = std::string(filename),
            .filter = {.name = "Chrome Trace JSON", .extensions = {"json"}, .content_types = {"application/json"}},
          });
        } catch (const std::exception&) {
        }
        export_state = DebugTraceExport{
            .prepared = prepared, .message = result.saved ? "Trace exported" : "Trace not saved"};
      }));
    });
  } else if (!recording && has_frames && can_save) {
    // A full capture or a failed preparation can be prepared before a separate save gesture.
    export_button = Button("Prepare trace").OnClick(stop);
  }
  const std::string status = std::to_string(recorder->FrameCount()) + " frames" +
                             (recorder->Truncated() ? " · Buffer full" : recording ? " · Recording" : "");
  return Column {
    Text(status).Style(TextStyle{Font::System(10.0F), debug_panel_secondary}),
    Row {
      recording ? View(Button("Stop recording").OnClick(stop)) : View(Button("Start recording").OnClick(start)),
      std::move(export_button),
    }.With(Spacing{6.0F}, Enabled{!export_state->busy}),
    export_state->message.empty()
        ? View{} : Text(export_state->message).Style(TextStyle{Font::System(10.0F), debug_panel_secondary}),
  }.With(Spacing{5.0F});
}
#endif

View DebugPanel(const detail::DebugMetricsSnapshot& snapshot, DebugSampler sampler,
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
                View profiling_controls,
#endif
                State<bool> layout_guides) {
  const std::string fps =
      snapshot.painted_frame_count == 0 ? "Idle" : std::to_string(static_cast<int>(std::lround(snapshot.fps)));
  const std::string commit_time =
      snapshot.painted_frame_count == 0 ? "--" : FormatOneDecimal(snapshot.average_commit_time_ms) + " ms";
  const std::string maximum_commit_time = snapshot.painted_frame_count == 0
                                              ? "No painted frames"
                                              : "Max " + FormatOneDecimal(snapshot.maximum_commit_time_ms) + " ms";
  const std::string cpu = snapshot.cpu_percent.has_value() ? FormatOneDecimal(*snapshot.cpu_percent) + "%" : "--";
  const std::string memory =
      snapshot.memory_usage_bytes.has_value() ? FormatMemory(*snapshot.memory_usage_bytes) : "--";
  const std::string footer = "Damage " + FormatOneDecimal(snapshot.average_damage_ratio * 100.0F) + "%  /  " +
                             std::to_string(static_cast<int>(std::lround(snapshot.viewport.width))) + " x " +
                             std::to_string(static_cast<int>(std::lround(snapshot.viewport.height)));

  Frame panel_frame;
  panel_frame.width = 288.0F;
  Frame live_indicator_frame;
  live_indicator_frame.width = 8.0F;
  live_indicator_frame.height = 8.0F;
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
  const bool scroll = static_cast<bool>(profiling_controls);
#endif
  View content = Column {
    Row {
      Column {}.With(live_indicator_frame, Background{debug_live_color}, CornerRadius{4.0F}),
      Text("HuxerUI Performance")
          .Style(TextStyle{Font::System(14.0F).WithWeight(FontWeight::SemiBold), debug_panel_foreground}),
      Spacer().With(Grow{}),
      Text("LIVE").Style(TextStyle{Font::System(9.0F).WithWeight(FontWeight::SemiBold), debug_live_color}),
    }.With(Spacing{7.0F}, CrossAlign{CrossAxisAlignment::Center}),
    Row {
      DebugMetricCard("FPS", fps, "Painted frames/s", debug_live_color),
      DebugMetricCard("COMMIT", commit_time, maximum_commit_time, Color::Rgb(92, 158, 255)),
    }.With(Spacing{8.0F}, CrossAlign{CrossAxisAlignment::Stretch}),
    Row {
      DebugMetricCard("CPU", cpu, "Process / all cores", Color::Rgb(255, 183, 77)),
      DebugMetricCard("MEMORY", memory, "Process footprint", Color::Rgb(186, 132, 255)),
    }.With(Spacing{8.0F}, CrossAlign{CrossAxisAlignment::Stretch}),
    Switch("Layout guides", layout_guides)
        .With(Foreground{debug_panel_foreground}, FontSize{11.0F})
        .OnChanged([layout_guides](bool checked) { layout_guides = checked; }),
    Text(footer).Style(TextStyle{Font::System(10.0F), debug_panel_secondary}),
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
    std::move(profiling_controls),
#endif
  }.With(Spacing{8.0F});
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
  if (scroll) {
    content = ScrollView(std::move(content));
  }
#endif
  return std::move(content).With(
      panel_frame,
      Padding{12.0F},
      Background{debug_panel_background},
      Shadow{
          .color = debug_shadow_color,
          .offset = {},
          .blur_radius = 20.0F,
          .spread = -2.0F,
      },
      CornerRadius{12.0F},
      std::move(sampler)
  );
}

View DebugRibbon(State<bool> expanded, State<detail::DebugMetricsSnapshot> snapshot) {
  Frame ribbon_frame;
  ribbon_frame.width = 104.0F;
  ribbon_frame.height = 16.0F;
  return Row {
    Text("DEBUG").Style(TextStyle{Font::System(11.0F).WithWeight(FontWeight::Medium), debug_ribbon_foreground}),
  }.With(
      ribbon_frame,
      MainAlign{MainAxisAlignment::Center},
      CrossAlign{CrossAxisAlignment::Center},
      Background{debug_ribbon_background},
      Shadow{
          .color = debug_ribbon_shadow,
          .offset = {},
          .blur_radius = 12.0F,
      },
      Rotation{45.0F},
      Semantics{
          .role = SemanticRole::Button,
          .label = "DEBUG",
          .expanded = expanded.Get(),
          .descendants = SemanticDescendantPolicy::Exclude,
      }
  ).OnClick([expanded, snapshot] {
    const bool next_expanded = !expanded.Get();
    if (next_expanded) {
      snapshot = {};
    }
    expanded = next_expanded;
  });
}

} // namespace

namespace detail {

enum class LayerAnchorMode {
  NodeBounds,
  LocalRect,
  FixedWindowPoint,
};

struct LayerAnchorTarget {
  LayerAnchorMode mode = LayerAnchorMode::NodeBounds;
  Rect bounds{};
  std::optional<ViewHandle> view{};
};

void ValidateLayerAnchorTarget(const LayerAnchorTarget& target) {
  if (target.mode == LayerAnchorMode::FixedWindowPoint) {
    if (!std::isfinite(target.bounds.x) || !std::isfinite(target.bounds.y)) {
      throw std::invalid_argument("HuxerUI anchored presentation point must be finite");
    }
    return;
  }
  if (target.mode == LayerAnchorMode::LocalRect &&
      (!std::isfinite(target.bounds.x) || !std::isfinite(target.bounds.y) ||
       !std::isfinite(target.bounds.width) || !std::isfinite(target.bounds.height) || target.bounds.width < 0.0F ||
       target.bounds.height < 0.0F)) {
    throw std::invalid_argument(
        "HuxerUI local presentation anchor must have finite coordinates and finite non-negative dimensions"
    );
  }
}

struct AnchoredPresentation : std::enable_shared_from_this<AnchoredPresentation> {
  explicit AnchoredPresentation(LayerController controller) : layers(std::move(controller)) {}

  bool RefreshAnchor(bool update_geometry) {
    if (!active_layer || !active_target.view) {
      return false;
    }
    const auto& binding = active_target.view->binding_;
    if (binding->node_identity == 0) {
      return Dismiss(*active_layer);
    }
    if (update_geometry && binding->geometry) {
      const Rect next_anchor = ResolveTarget(active_target);
      if (active_placement.anchor != next_anchor) {
        active_placement.anchor = next_anchor;
        InternalAccess::UpdatePlacement(layers, *active_layer, active_placement);
      }
    }
    return false;
  }

  Rect ResolveTarget(const LayerAnchorTarget& target) const {
    if (target.mode == LayerAnchorMode::FixedWindowPoint) {
      return target.bounds;
    }
    const auto binding = target.view ? target.view->binding_ : nullptr;
    if (binding) {
      ValidateApplicationCall(binding->source);
    }
    const auto window = binding ? binding->source->ui.lock() : nullptr;
    if (!window || !window->ui_window || window->ui_window != layers.state_->ui_window ||
        binding->node_identity == 0 || !binding->geometry) {
      throw std::logic_error("HuxerUI anchored presentation requires a mounted ViewHandle in its window");
    }
    if (target.mode == LayerAnchorMode::NodeBounds) {
      return binding->geometry->bounds;
    }
    return TransformBounds(binding->geometry->local_to_window, target.bounds);
  }

  void Bind(LayerId id, LayerPlacement placement, AnchorPlacement preferred_placement, LayerAnchorTarget target) {
    if (active_layer.has_value() && *active_layer != id) {
      Dismiss(*active_layer);
    }
    active_layer = id;
    active_placement = std::move(placement);
    active_preferred_placement = preferred_placement;
    active_target = target;
  }

  bool UpdateLocalAnchor(LayerId id, Rect local_anchor) {
    const LayerAnchorTarget next_target{LayerAnchorMode::LocalRect, local_anchor, active_target.view};
    ValidateLayerAnchorTarget(next_target);
    if (active_layer != id || active_target.mode != LayerAnchorMode::LocalRect) {
      return false;
    }
    active_target = next_target;
    active_placement.anchor = ResolveTarget(active_target);
    return InternalAccess::UpdatePlacement(layers, id, active_placement);
  }

  bool Dismiss(LayerId id) {
    if (active_layer == id && dismiss_handler) {
      auto handler = std::move(dismiss_handler);
      return handler(id);
    }
    return DismissDirect(id);
  }

  bool DismissDirect(LayerId id) {
    if (active_layer == id) {
      active_layer.reset();
      active_target.view.reset();
      dismiss_handler = {};
    }
    return layers.Dismiss(id);
  }

  bool RequestDismissActive() {
    return active_layer.has_value() && InternalAccess::RequestDismiss(layers, *active_layer).handled;
  }

  void SetDismissHandler(LayerId id, std::function<bool(LayerId)> handler) {
    if (active_layer != id) {
      throw std::logic_error("HuxerUI presentation dismissal handler requires the active layer");
    }
    dismiss_handler = std::move(handler);
  }

  LayerId AttachLayer(LayerAnchorTarget target, ViewFactory content, AnchorPlacement preferred_placement, float gap,
                      float viewport_margin, Point offset, bool retain_anchor_focus, LayerOptions options,
                      std::shared_ptr<const Environment> environment,
                      std::shared_ptr<LayerTransitionState> transition = {},
                      std::shared_ptr<const SemanticModalGroupToken> semantic_modal_group = {},
                      bool constrain_to_anchor_side = false) {
    ValidateAnchoredOptions(gap, viewport_margin, offset);
    ValidateLayerAnchorTarget(target);
    const Rect anchor_bounds = ResolveTarget(target);
    LayerPlacement placement =
        AnchoredPlacement(anchor_bounds, preferred_placement, gap, viewport_margin, offset, constrain_to_anchor_side);
    auto id = std::make_shared<LayerId>(0);
    if (!options.on_dismiss_request) {
      options.on_dismiss_request = [anchor = shared_from_this(), id] { anchor->Dismiss(*id); };
    }
    const LayerId attached = InternalAccess::AttachCaptured(
        layers,
        std::move(options),
        std::move(content),
        std::move(environment),
        placement,
        std::move(transition),
        std::move(semantic_modal_group),
        retain_anchor_focus ? target.view : std::nullopt
    );
    *id = attached;
    Bind(attached, std::move(placement), preferred_placement, target);
    if (target.view) {
      const auto entry = std::ranges::find(layers.state_->entries, attached, &LayerEntry::id);
      if (entry != layers.state_->entries.end()) {
        entry->anchored_presentation = shared_from_this();
      }
    }
    return attached;
  }

  LayerController layers;
  // This identifies the layer currently owned by the anchor. It clears when dismissal begins even though the
  // LayerController may retain the same entry until its exit motion completes.
  std::optional<LayerId> active_layer;
  LayerPlacement active_placement;
  AnchorPlacement active_preferred_placement;
  LayerAnchorTarget active_target;
  // Menu installs a chain-aware command here; ordinary Popup dismissal continues directly to LayerController.
  std::function<bool(LayerId)> dismiss_handler;
};

// An open menu reads the current declaration when its layer recomposes.
using MenuEntries = std::function<std::span<const MenuEntry>()>;

struct MenuChainSession : std::enable_shared_from_this<MenuChainSession> {
  struct Level {
    std::weak_ptr<AnchoredPresentation> anchor;
    LayerId id = 0;
  };

  bool DismissFrom(std::size_t depth) {
    // Remove descendants first so focus and anchor ownership unwind in visual stacking order.
    bool dismissed = false;
    while (levels.size() > depth) {
      Level level = std::move(levels.back());
      levels.pop_back();
      if (const auto anchor = level.anchor.lock()) {
        dismissed = anchor->DismissDirect(level.id) || dismissed;
      }
    }
    if (depth == 0 && on_close) {
      std::exchange(on_close, {})();
    }
    return dismissed;
  }

  void Register(std::size_t depth, const std::shared_ptr<AnchoredPresentation>& anchor, LayerId id) {
    if (depth != levels.size()) {
      throw std::logic_error("HuxerUI menu chain levels must be registered in order");
    }
    levels.push_back(Level{anchor, id});
    anchor->SetDismissHandler(id, [chain = weak_from_this(), depth](LayerId) {
      const auto locked = chain.lock();
      return locked && locked->DismissFrom(depth);
    });
  }

  bool IsExpanded(std::size_t depth, const std::shared_ptr<AnchoredPresentation>& anchor) const {
    if (levels.size() <= depth + 1) {
      return false;
    }
    return levels[depth + 1].anchor.lock() == anchor;
  }

  bool Navigate(const KeyEvent& event, std::size_t depth, const std::function<void()>& expand = {}) {
    if (event.type != KeyEventType::Down || event.modifiers != KeyModifiers{}) return false;
    if (event.key == Key::ArrowDown || event.key == Key::ArrowUp) {
      if (const auto window = editing_window.lock()) {
        window->MoveMenuFocus(event.key == Key::ArrowUp);
        return true;
      }
      return false;
    }
    if (event.key == Key::ArrowRight && expand) {
      if (!event.repeat) expand();
      return true;
    }
    if (event.key == Key::ArrowLeft && depth != 0) {
      return !event.repeat ? DismissFrom(depth) : true;
    }
    return navigate && navigate(event);
  }

  // Layer semantics compare this token without depending on MenuChainSession or its operational menu state.
  std::shared_ptr<const SemanticModalGroupToken> semantic_modal_group = std::make_shared<SemanticModalGroupToken>();
  // Levels contains operationally open menus only. DismissFrom removes them before their retained Layer entries finish
  // exit motion, which lets submenu ownership and expansion state settle immediately.
  std::vector<Level> levels;
  std::function<bool(const KeyEvent&)> navigate;
  std::function<void()> on_close;
  std::weak_ptr<WindowService> editing_window;
  std::optional<std::uint64_t> editing_focus;
  std::array<bool, 4> editing_enabled{};
};

struct MenuExpansionAction {
  std::weak_ptr<MenuChainSession> chain;
  std::weak_ptr<AnchoredPresentation> submenu_anchor;
  std::size_t depth = 0;
  std::function<void()> expand;

  static const ModifierDescriptor& Descriptor();
};

class MenuExpansionActionExtension final : public NodeExtension {
public:
  MenuExpansionActionExtension(huxerui::ViewNode& node, const MenuExpansionAction& modifier) {
    Update(node, modifier);
  }

  void Update(huxerui::ViewNode&, const MenuExpansionAction& modifier) {
    chain_ = modifier.chain;
    submenu_anchor_ = modifier.submenu_anchor;
    depth_ = modifier.depth;
    expand_ = modifier.expand;
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    const std::shared_ptr<MenuChainSession> chain = chain_.lock();
    const std::shared_ptr<AnchoredPresentation> anchor = submenu_anchor_.lock();
    const bool expanded = chain && anchor && chain->IsExpanded(depth_, anchor);
    Semantics semantics;
    semantics.expanded = expanded;
    builder.SetOwner(std::move(semantics));
    builder.AddAction(0, expanded ? SemanticActionKind::Collapse : SemanticActionKind::Expand);
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    if (local_id != 0) {
      return false;
    }
    const std::shared_ptr<MenuChainSession> chain = chain_.lock();
    const std::shared_ptr<AnchoredPresentation> anchor = submenu_anchor_.lock();
    if (!chain || !anchor) {
      return false;
    }
    const bool expanded = chain->IsExpanded(depth_, anchor);
    if (action.kind == SemanticActionKind::Expand && !expanded && expand_) {
      expand_();
      return true;
    }
    if (action.kind == SemanticActionKind::Collapse && expanded) {
      return chain->DismissFrom(depth_ + 1);
    }
    return false;
  }

private:
  std::weak_ptr<MenuChainSession> chain_;
  std::weak_ptr<AnchoredPresentation> submenu_anchor_;
  std::size_t depth_ = 0;
  std::function<void()> expand_;
};

const ModifierDescriptor& MenuExpansionAction::Descriptor() {
  return ModifierDescriptorFor<MenuExpansionAction, MenuExpansionActionExtension>();
}

struct MenuScrollBehavior {
  std::weak_ptr<MenuChainSession> chain;
  std::size_t depth = 0;
  EdgeInsets content_padding;

  static const ModifierDescriptor& Descriptor();
};

class MenuScrollBehaviorExtension final : public NodeExtension {
public:
  MenuScrollBehaviorExtension(huxerui::ViewNode& node, const MenuScrollBehavior& modifier) {
    Update(node, modifier);
  }

  void Update(huxerui::ViewNode&, const MenuScrollBehavior& modifier) {
    chain_ = modifier.chain;
    depth_ = modifier.depth;
    content_padding_ = modifier.content_padding;
  }

  FrameResult OnFrame(huxerui::ViewNode& node, const FrameInfo&) override {
    if (node.ChildCount() == 0) {
      last_focused_identity_.reset();
      return {};
    }
    const huxerui::ViewNode& column = node.ChildAt(0);
    const huxerui::ViewNode* focused_item = nullptr;
    for (std::size_t i = 0; i < column.ChildCount(); ++i) {
      const huxerui::ViewNode& candidate = column.ChildAt(i);
      if (candidate.Interaction().focused) {
        focused_item = &candidate;
        break;
      }
    }
    if (!focused_item) {
      last_focused_identity_.reset();
      return {};
    }
    const std::uint64_t identity = static_cast<const MountedNode*>(focused_item)->identity;
    const bool changed = last_focused_identity_ != identity;
    last_focused_identity_ = identity;
    if (!changed || !focused_item->Interaction().focus_visible) {
      return {};
    }

    auto& mounted = static_cast<MountedNode&>(node);
    const ScrollMetrics metrics = ResolveScrollMetrics(mounted, Axis::Vertical);
    if (metrics.maximum_offset <= 0.0F || metrics.viewport_extent <= 0.0F) {
      return {};
    }
    float top = focused_item->LayoutOffset().y;
    float bottom = top + focused_item->LayoutSize().height;
    if (top <= content_padding_.top + 0.5F) {
      top = 0.0F;
    }
    if (bottom + content_padding_.bottom + 0.5F >= metrics.content_extent) {
      bottom = metrics.content_extent;
    }
    float delta = 0.0F;
    if (top < metrics.offset) {
      delta = top - metrics.offset;
    } else if (bottom > metrics.offset + metrics.viewport_extent) {
      delta = bottom - (metrics.offset + metrics.viewport_extent);
    }
    if (delta != 0.0F) {
      StopScrollNodeMotion(mounted, Axis::Vertical);
      HUXERUI_DISCARD(ScrollNodeBy(mounted, Axis::Vertical, delta, ScrollSource::FocusReveal));
      mounted.foreground_paint_dirty = true;
    }
    return {};
  }

  void OnScrollActivity(huxerui::ViewNode&, const ScrollActivity& activity) override {
    if (activity.phase != ScrollPhase::Update || activity.delta == 0.0F) {
      return;
    }
    if (const auto chain = chain_.lock(); chain && chain->levels.size() > depth_ + 1) {
      chain->DismissFrom(depth_ + 1);
    }
  }

private:
  std::weak_ptr<MenuChainSession> chain_;
  std::size_t depth_ = 0;
  EdgeInsets content_padding_;
  std::optional<std::uint64_t> last_focused_identity_;
};

const ModifierDescriptor& MenuScrollBehavior::Descriptor() {
  return ModifierDescriptorFor<MenuScrollBehavior, MenuScrollBehaviorExtension>();
}

class BottomSheetService {
public:
  explicit BottomSheetService(LayerController& layers) : layers_(layers) {}

  LayerId Show(ViewFactory content, BottomSheetOptions options, std::shared_ptr<const Environment> environment);

  LayerId Show(BottomSheetFactory content, BottomSheetOptions options, std::shared_ptr<const Environment> environment);

  bool Dismiss(LayerId id);

private:
  LayerController layers_;
};

class PopupService {
public:
  explicit PopupService(LayerController& layers) : layers_(layers) {}

  std::shared_ptr<AnchoredPresentation> CreatePresentation() const {
    return std::make_shared<AnchoredPresentation>(layers_);
  }

  LayerId Show(
      const std::shared_ptr<AnchoredPresentation>& anchor,
      LayerAnchorTarget target,
      ViewFactory content,
      PopupOptions options,
      std::shared_ptr<const Environment> environment
  );

  LayerId Show(
      const std::shared_ptr<AnchoredPresentation>& anchor,
      LayerAnchorTarget target,
      PopupFactory content,
      PopupOptions options,
      std::shared_ptr<const Environment> environment
  );

  bool Update(const std::shared_ptr<AnchoredPresentation>& anchor, LayerId id, ViewFactory content,
              std::shared_ptr<const Environment> environment);

  bool Update(const std::shared_ptr<AnchoredPresentation>& anchor, LayerId id, PopupFactory content,
              std::shared_ptr<const Environment> environment);

private:
  std::shared_ptr<LayerTransitionState> ReconcileTransition(LayerId id, const std::optional<PresentationMotion>& motion);

  LayerController layers_;
};

class MenuService {
public:
  explicit MenuService(LayerController& layers) : layers_(layers) {}

  std::shared_ptr<AnchoredPresentation> CreatePresentation() const {
    return std::make_shared<AnchoredPresentation>(layers_);
  }

  LayerId Show(
      const std::shared_ptr<AnchoredPresentation>& anchor,
      LayerAnchorTarget target,
      std::vector<MenuEntry> entries,
      MenuOptions options,
      std::shared_ptr<const Environment> environment
  );

  LayerId Show(const std::shared_ptr<AnchoredPresentation>& anchor, LayerAnchorTarget target, MenuEntries entries,
               MenuOptions options, std::shared_ptr<const Environment> environment,
               std::function<bool(const KeyEvent&)> switch_heading, std::optional<std::uint64_t> original_focus,
               std::function<void()> on_close = {}, bool constrain_to_anchor_side = false);

private:
  struct ItemColumns {
    bool icon = false;
    bool indicator = false;
  };

  LayerId ShowLevel(const std::shared_ptr<AnchoredPresentation>& anchor, LayerAnchorTarget target, MenuEntries entries,
                    MenuOptions options, std::shared_ptr<const Environment> environment,
                    const std::shared_ptr<MenuChainSession>& chain, std::size_t depth, bool submenu,
                    bool constrain_to_anchor_side = false);

  static void ValidateEntries(std::span<const MenuEntry> entries);

  static void PrepareEditingItem(MenuItem& item, const MenuChainSession& chain);

  static View ItemView(
      MenuItem item,
      MenuEntries submenu_entries,
      ItemColumns columns,
      const MenuStyle& style,
      const std::shared_ptr<MenuChainSession>& chain,
      std::size_t depth,
      std::size_t index
  );

  static View SeparatorView(const MenuStyle& style);

  static View Surface(const MenuEntries& entries, std::span<const MenuEntry> items, MenuStyle style,
                      std::optional<float> width, std::optional<float> max_height,
                      const std::shared_ptr<MenuChainSession>& chain, std::size_t depth,
                      std::function<bool()> request_dismiss);

  LayerController layers_;
};

MenuBarModel::Item MenuBarModel::Inspect(const MenuItem& item) {
  const auto* children = std::get_if<std::vector<MenuEntry>>(&item.destination_);
  const auto* editing_action = std::get_if<TextEditingAction>(&item.destination_);
  return {
      item.label_, item.role_, item.enabled_, item.checked_, item.shortcut_,
      children ? std::span<const MenuEntry>(*children) : std::span<const MenuEntry>{},
      std::get_if<std::function<void()>>(&item.destination_),
      editing_action ? std::optional{*editing_action} : std::nullopt,
  };
}

const MenuItem* MenuBarModel::AsItem(const MenuEntry& entry) {
  return std::get_if<MenuItem>(&entry.value_);
}

Key MenuBarModel::EditingKey(TextEditingAction action) noexcept {
  switch (action) {
  case TextEditingAction::Cut: return Key::X;
  case TextEditingAction::Copy: return Key::C;
  case TextEditingAction::Paste: return Key::V;
  case TextEditingAction::SelectAll: return Key::A;
  }
  return Key::Unknown;
}

void MenuBarModel::Validate(std::span<const MenuItem> menus, bool application,
                            std::span<const MenuItem> application_menus) {
  std::vector<MenuRole> roles;
  std::vector<std::pair<Key, KeyModifiers>> shortcuts;
  const auto validate = [&](const auto& self, const MenuItem& menu, bool top_level) -> void {
    const auto item = Inspect(menu);
    if ((top_level || (!item.action && !item.editing_action)) && item.children.empty()) {
      throw std::invalid_argument("HuxerUI menu bar submenus must contain items");
    }
    if (item.role) {
      if (!top_level || (*item.role == MenuRole::Application && !application) ||
          std::ranges::find(roles, *item.role) != roles.end()) {
        throw std::invalid_argument("HuxerUI menu role must be unique and declared at its owning menu bar level");
      }
      roles.push_back(*item.role);
    }
    if (item.action && !*item.action) {
      throw std::invalid_argument("HuxerUI menu action item must provide an action");
    }
    if (item.shortcut) {
      const auto [key, modifiers] = *item.shortcut;
      if (std::ranges::find(shortcuts, *item.shortcut) != shortcuts.end() ||
          FindShortcut(application_menus, key, modifiers, true)) {
        throw std::logic_error("HuxerUI menu shortcut is already bound");
      }
      shortcuts.push_back(*item.shortcut);
    }
    bool previous_was_section = true;
    for (const auto& entry : item.children) {
      if (const auto* child = AsItem(entry)) {
        self(self, *child, false);
        previous_was_section = false;
      } else if (std::exchange(previous_was_section, true)) {
        throw std::invalid_argument("HuxerUI menu section must separate two items");
      }
    }
    if (!item.children.empty() && previous_was_section) {
      throw std::invalid_argument("HuxerUI menu section must separate two items");
    }
  };
  for (const auto& menu : menus) validate(validate, menu, true);
}

const MenuItem* MenuBarModel::FindShortcut(std::span<const MenuItem> menus, Key key, KeyModifiers modifiers,
                                          bool application_only, bool enabled_only) {
  const auto find = [&](const auto& self, const MenuItem& menu) -> const MenuItem* {
    const auto item = Inspect(menu);
    if (enabled_only && !item.enabled) return nullptr;
    if (item.shortcut == std::pair{key, modifiers}) return &menu;
    for (const auto& entry : item.children) {
      if (const auto* child = AsItem(entry)) {
        if (const auto* match = self(self, *child)) return match;
      }
    }
    return nullptr;
  };
  for (const auto& menu : menus) {
    if (application_only && Inspect(menu).role != MenuRole::Application) continue;
    if (const auto* match = find(find, menu)) return match;
  }
  return nullptr;
}

bool MenuBarModel::Invoke(const MenuItem& menu, UiWindow* window, const std::shared_ptr<ExecutionContext>& context) {
  const auto item = Inspect(menu);
  if (!item.enabled) return false;
  ExecutionGuard guard(context);
  if (item.action) {
    (*item.action)();
    return true;
  }
  return item.editing_action && window && window->CanPerformTextEditingAction(*item.editing_action) &&
         window->PerformTextEditingAction(*item.editing_action);
}

Semantics MenuContainerSemantics(std::size_t item_count) {
  Semantics semantics;
  semantics.role = SemanticRole::Menu;
  semantics.collection.emplace();
  semantics.collection->item_count = item_count;
  return semantics;
}

Semantics MenuEntrySemantics(const std::string& label, const std::optional<bool>& checked, std::size_t index) {
  Semantics semantics;
  semantics.role = SemanticRole::MenuItem;
  semantics.label = label;
  if (checked.has_value()) {
    semantics.checked = *checked ? SemanticCheckedState::Checked : SemanticCheckedState::Unchecked;
  }
  semantics.collection_item.emplace();
  semantics.collection_item->index = index;
  semantics.descendants = SemanticDescendantPolicy::Exclude;
  return semantics;
}

LayerId MenuService::Show(
    const std::shared_ptr<AnchoredPresentation>& anchor,
    LayerAnchorTarget target,
    std::vector<MenuEntry> entries,
    MenuOptions options,
    std::shared_ptr<const Environment> environment
) {
  return Show(anchor, target, [entries = std::move(entries)] { return std::span<const MenuEntry>(entries); },
              std::move(options), std::move(environment), {}, std::nullopt);
}

LayerId MenuService::Show(const std::shared_ptr<AnchoredPresentation>& anchor, LayerAnchorTarget target,
                          MenuEntries entries, MenuOptions options, std::shared_ptr<const Environment> environment,
                          std::function<bool(const KeyEvent&)> switch_heading,
                          std::optional<std::uint64_t> original_focus, std::function<void()> on_close,
                          bool constrain_to_anchor_side) {
  auto chain = std::make_shared<MenuChainSession>();
  const auto* value = FindEnvironmentValue(environment, typeid(WindowService));
  if (const auto* window = std::any_cast<std::shared_ptr<WindowService>>(value)) {
    chain->editing_window = *window;
    chain->editing_focus = original_focus ? original_focus : (*window)->FocusedNodeId();
    // Navigation moves focus into the menu. Keep the editing target and its command availability from opening.
    if (chain->editing_focus) {
      for (std::size_t index = 0; index < chain->editing_enabled.size(); ++index) {
        chain->editing_enabled[index] = (*window)->CanEditTextFromMenu(static_cast<TextEditingAction>(index));
      }
    }
  }
  chain->navigate = std::move(switch_heading);
  chain->on_close = std::move(on_close);
  return ShowLevel(anchor, target, std::move(entries), std::move(options), std::move(environment), std::move(chain), 0,
                   false, constrain_to_anchor_side);
}

LayerId MenuService::ShowLevel(const std::shared_ptr<AnchoredPresentation>& anchor, LayerAnchorTarget target,
                               MenuEntries entries, MenuOptions options, std::shared_ptr<const Environment> environment,
                               const std::shared_ptr<MenuChainSession>& chain, std::size_t depth, bool submenu,
                               bool constrain_to_anchor_side) {
  ValidateEntries(entries());
  const MenuStyle style = ResolveMenuStyle(environment);
  ValidateMenuStyle(style);
  if (options.width.has_value() && (!std::isfinite(*options.width) || *options.width <= 0.0F)) {
    throw std::invalid_argument("HuxerUI menu width must be finite and positive");
  }
  if (options.max_height.has_value() && (!std::isfinite(*options.max_height) || *options.max_height <= 0.0F)) {
    throw std::invalid_argument("HuxerUI menu max height must be finite and positive");
  }
  const AnchorPlacement preferred_placement = options.placement;
  const float gap = options.gap;
  const float viewport_margin = options.viewport_margin;
  const Point offset = options.offset;
  const std::optional<float> width = options.width;
  const std::optional<float> max_height = options.max_height;
  const bool dismissible = options.dismiss_on_cancel;
  const std::shared_ptr<detail::LayerTransitionState> transition = PresentationTransition(style.motion);
  if (submenu) {
    chain->DismissFrom(depth);
  }
  const LayerId attached = anchor->AttachLayer(
      target,
      [entries = std::move(entries), width, max_height, chain, depth, preferred_placement, transition, dismissible,
       anchor = std::weak_ptr<AnchoredPresentation>(anchor)]() -> View {
        const auto items = entries();
        if (items.empty()) {
          chain->DismissFrom(depth);
          return {};
        }
        const auto style = ResolveMenuStyle(detail::CurrentEnvironment());
        ValidateMenuStyle(style);
        if (transition) UpdatePresentationTransition(transition, style.motion);
        std::function<bool()> request_dismiss;
        if (dismissible) {
          request_dismiss = [anchor] {
            const std::shared_ptr<AnchoredPresentation> locked = anchor.lock();
            return locked && locked->RequestDismissActive();
          };
        }
        const std::optional<float> effective_max_height = max_height.has_value() ? max_height : style.maximum_height;
        View result = Stack {
          Surface(entries, items, style, width, effective_max_height, chain, depth, std::move(request_dismiss)),
        };
        if (transition) {
          result = std::move(result).With(PresentationContentMotion{
              .state = transition,
              .origin = AnchorMotionOrigin(preferred_placement),
          });
        }
        return result;
      },
      preferred_placement, gap, viewport_margin, offset, false, MenuLayerOptions(std::move(options), submenu),
      std::move(environment), transition, chain->semantic_modal_group, constrain_to_anchor_side);
  chain->Register(depth, anchor, attached);
  return attached;
}

void MenuService::ValidateEntries(std::span<const MenuEntry> entries) {
  if (entries.empty()) {
    throw std::invalid_argument("HuxerUI menu must contain at least one item");
  }

  bool previous_was_section = true;
  for (const MenuEntry& entry : entries) {
    if (std::holds_alternative<MenuSection>(entry.value_)) {
      if (previous_was_section) {
        throw std::invalid_argument("HuxerUI menu section must separate two items");
      }
      previous_was_section = true;
      continue;
    }

    const MenuItem& item = std::get<MenuItem>(entry.value_);
    if (detail::IsEmptyStringVariantLiteral(item.label_)) {
      throw std::invalid_argument("HuxerUI menu item label must not be empty");
    }
    if (const auto* action = std::get_if<std::function<void()>>(&item.destination_)) {
      if (!*action) {
        throw std::invalid_argument("HuxerUI menu action item must provide an action");
      }
    } else if (const auto* submenu = std::get_if<std::vector<MenuEntry>>(&item.destination_)) {
      ValidateEntries(*submenu);
    }
    previous_was_section = false;
  }

  if (previous_was_section) {
    throw std::invalid_argument("HuxerUI menu section must separate two items");
  }
}

void MenuService::PrepareEditingItem(MenuItem& item, const MenuChainSession& chain) {
  const auto* editing = std::get_if<TextEditingAction>(&item.destination_);
  if (!editing) return;
  const auto command = *editing;
  item.enabled_ = item.enabled_ && chain.editing_enabled[static_cast<std::size_t>(command)];
  item.shortcut_ = std::pair{MenuBarModel::EditingKey(command), KeyModifiers{.control = true}};
  item.destination_ = std::function<void()>([weak = chain.editing_window, command, focus = chain.editing_focus] {
    if (const auto window = weak.lock()) window->EditTextFromMenu(command, focus);
  });
}

std::string MenuShortcutLabel(Key key, KeyModifiers modifiers) {
  std::string label;
  if (modifiers.control) label += "Ctrl+";
  if (modifiers.alt) label += "Alt+";
  if (modifiers.shift) label += "Shift+";
  if (modifiers.meta) label += "Meta+";
  if (key >= Key::A && key <= Key::Z) {
    return label + static_cast<char>('A' + static_cast<int>(key) - static_cast<int>(Key::A));
  }
  if (key >= Key::Digit0 && key <= Key::Digit9) {
    return label + static_cast<char>('0' + static_cast<int>(key) - static_cast<int>(Key::Digit0));
  }
  if (key >= Key::F1 && key <= Key::F24) {
    return label + 'F' + std::to_string(1 + static_cast<int>(key) - static_cast<int>(Key::F1));
  }
  switch (key) {
  case Key::Enter: return label + "Enter";
  case Key::Backspace: return label + "Backspace";
  case Key::Tab: return label + "Tab";
  case Key::Escape: return label + "Esc";
  case Key::Space: return label + "Space";
  case Key::Delete: return label + "Delete";
  case Key::Home: return label + "Home";
  case Key::End: return label + "End";
  case Key::ArrowLeft: return label + "←";
  case Key::ArrowRight: return label + "→";
  case Key::ArrowUp: return label + "↑";
  case Key::ArrowDown: return label + "↓";
  case Key::Minus: return label + '-';
  case Key::Equal: return label + '=';
  case Key::Comma: return label + ',';
  case Key::Period: return label + '.';
  case Key::Slash: return label + '/';
  default: return {};
  }
}

View MenuService::ItemView(
    MenuItem item,
    MenuEntries submenu_entries,
    ItemColumns columns,
    const MenuStyle& style,
    const std::shared_ptr<MenuChainSession>& chain,
    std::size_t depth,
    std::size_t index
) {
  const Frame icon_frame{.width = style.icon_size, .height = style.icon_size};
  View icon;
  std::optional<detail::ResolvedImageAsset> resolved_icon;
  if (item.icon_.has_value()) {
    resolved_icon = detail::UseImageVariant(*item.icon_);
  }
  if (resolved_icon.has_value()) {
    if (auto* vector = std::get_if<VectorAsset>(&*resolved_icon)) {
      icon = Image(std::move(*vector)).Fit(ImageFit::Contain).Tint(item.icon_tint_.value_or(style.icon_tint));
    } else {
      if (item.icon_tint_.has_value()) {
        throw std::invalid_argument("HuxerUI raster menu item icons do not support tint");
      }
      icon = std::visit([](auto&& image) { return Image(std::move(image)).Fit(ImageFit::Contain); },
                        std::move(*resolved_icon));
    }
  } else if (columns.icon) {
    icon = Stack {};
  }
  if (icon) {
    icon = std::move(icon).With(icon_frame, LayoutPriority{1.0F});
  }

  std::string label = UseString(std::move(item.label_));
  if (label.empty()) {
    throw std::invalid_argument("HuxerUI menu item label must not be empty");
  }
  View item_view = Row {
    std::move(icon),
    Text(label).With(Foreground{style.foreground}),
  }.With(Spacing{style.item_content_spacing}, CrossAlign{CrossAxisAlignment::Center});

  View trailing;
  float spacing = style.item_content_spacing;
  if (item.shortcut_) {
    const auto [key, modifiers] = *item.shortcut_;
    auto shortcut = MenuShortcutLabel(key, modifiers);
    if (!shortcut.empty()) {
      const auto& theme = UseTheme();
      const TextStyle shortcut_style{
          Font::FromFamily(theme.typography.family, theme.typography.body_small),
          style.shortcut_foreground,
      };
      trailing = Text(std::move(shortcut)).Style(shortcut_style);
      spacing = style.shortcut_spacing;
    }
  }

  if (columns.indicator) {
    // Checks and arrows share the last column. Only a checkable submenu needs both slots.
    const auto append = [&](View indicator) {
      if (trailing) {
        trailing = MenuItemLayout {
          std::move(trailing),
          std::move(indicator),
        }.With(Spacing{style.item_content_spacing});
      } else {
        trailing = std::move(indicator);
      }
    };
    if (item.checked_.value_or(false)) {
      append(Image(images::check).Fit(ImageFit::Contain).Tint(style.icon_tint).With(icon_frame));
    } else if (!submenu_entries || item.checked_.has_value()) {
      append(Stack {}.With(icon_frame));
    }
    if (submenu_entries) {
      append(Image(images::chevron_right).Fit(ImageFit::Contain).Tint(style.icon_tint).With(icon_frame));
    }
  }
  if (trailing) {
    item_view = MenuItemLayout {std::move(item_view), std::move(trailing)}.With(Spacing{spacing});
  }
  item_view = std::move(item_view).With(
      Frame{.min_height = style.minimum_item_height},
      Padding{style.item_padding},
      Enabled{item.enabled_},
      style.item_indication,
      Focusable{},
      detail::BuiltInSemantics{MenuEntrySemantics(label, item.checked_, index)}
  );

  if (submenu_entries) {
    auto submenu = UseMenu();
    auto submenu_target = UseViewHandle();
    std::function<void()> expand = [submenu, submenu_target, entries = std::move(submenu_entries), chain, depth] {
      if (entries().empty()) return;
      MenuOptions options;
      options.placement = {
          .side = AnchorSide::Right,
          .alignment = AnchorAlignment::Start,
      };
      options.gap = 2.0F;
      submenu.service_->ShowLevel(
          submenu.presentation_,
          LayerAnchorTarget{.view = submenu_target},
          entries,
          std::move(options),
          submenu.environment_,
          chain,
          depth + 1,
          true
      );
    };
    return std::move(item_view)
        .With(
            submenu_target,
            MenuExpansionAction{
                .chain = chain,
                .submenu_anchor = submenu.presentation_,
                .depth = depth,
                .expand = expand,
            }
        )
        .On<ViewEvents::KeyDown>([chain, depth, expand](const KeyEvent& event) {
          return chain->Navigate(event, depth, expand);
        })
        .OnClick(std::move(expand));
  }

  std::function<void()> action = std::get<std::function<void()>>(std::move(item.destination_));
  if (style.item_corner_radii != CornerRadii{}) {
    item_view = std::move(item_view).With(CornerRadius{style.item_corner_radii});
  }
  return std::move(item_view)
      .On<ViewEvents::KeyDown>([chain, depth](const KeyEvent& event) { return chain->Navigate(event, depth); })
      .OnClick([chain, action = std::move(action)] {
        chain->DismissFrom(0);
        action();
      });
}

View MenuService::SeparatorView(const MenuStyle& style) {
  Frame line_frame;
  line_frame.height = style.separator_thickness;
  return Column {
    Row {}.With(line_frame, Background{style.separator_color}),
  }.With(Padding{style.separator_padding}, CrossAlign{CrossAxisAlignment::Stretch});
}

View MenuService::Surface(const MenuEntries& entries, std::span<const MenuEntry> items, MenuStyle style,
                          std::optional<float> width, std::optional<float> max_height,
                          const std::shared_ptr<MenuChainSession>& chain, std::size_t depth,
                          std::function<bool()> request_dismiss) {
  ItemColumns columns;
  for (const auto& entry : items) {
    const auto* item = MenuBarModel::AsItem(entry);
    if (!item) continue;
    columns.icon |= item->icon_.has_value();
    columns.indicator |= item->checked_.has_value() ||
                         std::holds_alternative<std::vector<MenuEntry>>(item->destination_);
    if (columns.icon && columns.indicator) break;
  }

  std::vector<View> children;
  std::size_t item_index = 0;
  bool has_enabled_item = false;
  bool pending_section = false;
  for (std::size_t position = 0; position < items.size(); ++position) {
    const auto* source = MenuBarModel::AsItem(items[position]);
    if (!source) {
      pending_section = true;
      continue;
    }
    if (item_index != 0 &&
        (style.separator_mode == MenuSeparatorMode::BetweenItems ||
         (style.separator_mode == MenuSeparatorMode::BetweenSections && pending_section))) {
      children.push_back(SeparatorView(style));
    }
    pending_section = false;
    MenuEntries submenu_entries;
    if (std::holds_alternative<std::vector<MenuEntry>>(source->destination_)) {
      submenu_entries = [entries, position, label = source->label_]() -> std::span<const MenuEntry> {
        const auto parent = entries();
        if (position >= parent.size()) return {};
        const auto* item = MenuBarModel::AsItem(parent[position]);
        if (!item || !item->enabled_ || item->label_ != label) return {};
        return MenuBarModel::Inspect(*item).children;
      };
    }
    MenuItem item = *source;
    PrepareEditingItem(item, *chain);
    has_enabled_item = has_enabled_item || item.enabled_;
    children.push_back(ItemView(std::move(item), std::move(submenu_entries), columns, style, chain, depth, item_index));
    ++item_index;
  }

  Frame surface_frame;
  if (width.has_value()) {
    surface_frame.width = *width;
  } else {
    surface_frame.min_width = style.minimum_width;
  }
  if (max_height.has_value()) {
    surface_frame.max_height = *max_height;
  }
  // Keep content padding inside the scrolled Column so the ScrollView's content clip aligns with the rounded surface
  // edges and item focus rings are not truncated by an inner rectangular padding clip.
  View content = Column {std::move(children)}.With(
      Padding{style.content_padding}, CrossAlign{CrossAxisAlignment::Stretch}
  );
  View result = ScrollView(std::move(content)).ScrollAxis(Axis::Vertical).With(
      surface_frame, style.surface, ClipChildren{}, ScrollBar{},
      MenuScrollBehavior{.chain = chain, .depth = depth, .content_padding = style.content_padding},
      detail::BuiltInSemantics{MenuContainerSemantics(item_index)}
  );
  if (request_dismiss) {
    result = std::move(result).With(DismissAction{std::move(request_dismiss)});
  }
  if ((depth != 0 || chain->navigate) && !has_enabled_item) {
    // The menu still needs a keyboard target when every command is disabled.
    result = std::move(result).With(Focusable{}).On<ViewEvents::KeyDown>([chain, depth](const KeyEvent& event) {
      return chain->Navigate(event, depth);
    });
  }
  return result;
}

class MenuBarPresentation final : public std::enable_shared_from_this<MenuBarPresentation> {
public:
  MenuBarPresentation(State<std::shared_ptr<const MenuBarModel>> model, std::shared_ptr<WindowService> window,
                      std::shared_ptr<MenuService> service)
      : model_(std::move(model)), window_(std::move(window)), service_(std::move(service)),
        presentation_(service_->CreatePresentation()) {}

  std::optional<std::size_t> OpenHeading() const {
    return open_heading_;
  }

  void Update(std::shared_ptr<const MenuBarModel> model, std::vector<ViewHandle> headings,
              std::shared_ptr<const Environment> environment) {
    if (const auto current = OpenHeading()) {
      const bool same_heading = *current < model->menus.size() && environment_ == environment &&
          MenuBarModel::Inspect(model->menus[*current]).enabled &&
          MenuBarModel::Inspect(model->menus[*current]).label ==
              MenuBarModel::Inspect(model_.Get()->menus[*current]).label;
      if (!same_heading) Close();
    }
    model_ = std::move(model);
    headings_ = std::move(headings);
    environment_ = std::move(environment);
  }

  bool Toggle() {
    if (OpenHeading().has_value()) return Close();
    for (std::size_t index = 0; index < headings_.size(); ++index) {
      if (Open(index)) return true;
    }
    return false;
  }

  bool Open(std::size_t index, bool switching = false) {
    const auto& menus = model_.Get()->menus;
    if (index >= menus.size()) return false;
    const auto item = MenuBarModel::Inspect(menus[index]);
    if (!item.enabled) return false;
    if (!switching) {
      if (OpenHeading() == index) return Close();
      original_focus_ = window_->FocusedNodeId();
    }
    Close();
    if (switching) HUXERUI_DISCARD(window_->RestoreMenuFocus(original_focus_));
    auto navigate = [weak = weak_from_this()](const KeyEvent& event) {
      const auto self = weak.lock();
      return self && self->Navigate(event);
    };
    MenuOptions options;
    options.placement = {.side = AnchorSide::Below, .alignment = AnchorAlignment::Start};
    options.on_dismiss_request = [weak = weak_from_this()] {
      if (const auto self = weak.lock()) self->DismissOrSwitch();
    };
    auto entries = [model = model_, index]() -> std::span<const MenuEntry> {
      const auto& menus = model.Get()->menus;
      return index < menus.size() ? MenuBarModel::Inspect(menus[index]).children : std::span<const MenuEntry>{};
    };
    service_->Show(presentation_, {.view = headings_[index]}, std::move(entries), std::move(options), environment_,
                   std::move(navigate), original_focus_, [heading = open_heading_] { heading = std::nullopt; }, true);
    open_heading_ = index;
    return true;
  }

  bool Close() {
    return presentation_->active_layer && presentation_->Dismiss(*presentation_->active_layer);
  }

private:
  void DismissOrSwitch() {
    if (const auto origin = window_->MenuInteractionOrigin()) {
      const auto current = OpenHeading();
      for (std::size_t index = 0; index < headings_.size(); ++index) {
        if (index != current && presentation_->ResolveTarget({.view = headings_[index]}).Contains(*origin) &&
            Open(index, true)) return;
      }
    }
    Close();
  }

  bool Navigate(const KeyEvent& event) {
    if (event.type != KeyEventType::Down || event.modifiers != KeyModifiers{}) return false;
    if (event.key == Key::ArrowDown || event.key == Key::ArrowUp) {
      window_->MoveMenuFocus(event.key == Key::ArrowUp);
      return true;
    }
    if (event.key != Key::ArrowRight && event.key != Key::ArrowLeft) return false;
    const auto current = OpenHeading();
    if (!current) return false;
    const std::size_t count = headings_.size();
    const std::size_t delta = event.key == Key::ArrowRight ? 1 : count - 1;
    for (std::size_t offset = 1; offset < count; ++offset) {
      if (Open((*current + offset * delta) % count, true)) return true;
    }
    return false;
  }

  State<std::shared_ptr<const MenuBarModel>> model_;
  std::shared_ptr<WindowService> window_;
  std::shared_ptr<MenuService> service_;
  std::shared_ptr<AnchoredPresentation> presentation_;
  std::vector<ViewHandle> headings_;
  std::shared_ptr<const Environment> environment_;
  std::optional<std::uint64_t> original_focus_;
  State<std::optional<std::size_t>> open_heading_{std::nullopt};
};

View DialogService::StandardContent(
    const StringVariant& title,
    const StringVariant& message,
    const StringVariant& positive,
    const std::optional<StringVariant>& negative,
    const std::function<void()>& on_positive_click,
    const std::function<void()>& on_negative_click,
    const DialogStyle& style,
    const LayerController& layers,
    LayerId id
) {
  std::string resolved_title = UseString(title);
  std::string resolved_message = UseString(message);
  std::string resolved_positive = UseString(positive);
  if (resolved_positive.empty()) {
    resolved_positive = UseString(strings::dialog_ok);
  }
  std::optional<std::string> resolved_negative;
  if (negative.has_value()) {
    resolved_negative = UseString(*negative);
    if (resolved_negative->empty()) {
      *resolved_negative = UseString(strings::dialog_cancel);
    }
  }
  if (resolved_title.empty()) {
    throw std::invalid_argument("HuxerUI dialog title must not be empty");
  }
  if (resolved_message.empty()) {
    throw std::invalid_argument("HuxerUI dialog message must not be empty");
  }
  std::vector<View> action_views;
  action_views.reserve(resolved_negative.has_value() ? 3 : 1);
  const auto append_action = [&](std::string label, bool is_positive, std::function<void()> on_click) {
    if (!action_views.empty() && style.action_separator_thickness > 0.0F) {
      Frame separator_frame;
      if (style.action_layout == Axis::Horizontal) {
        separator_frame.width = style.action_separator_thickness;
        separator_frame.height = style.minimum_action_height;
      } else {
        separator_frame.height = style.action_separator_thickness;
      }
      action_views.push_back(Row {}.With(separator_frame, Background{style.action_separator_color}));
    }

    const TextStyle& text_style = is_positive ? style.positive_action_style : style.negative_action_style;
    const VisualFill& background = is_positive ? style.positive_action_background : style.negative_action_background;
    const Indication& indication =
        is_positive ? style.positive_action_indication : style.negative_action_indication;

    Frame action_frame;
    action_frame.min_height = style.minimum_action_height;
    Semantics action_semantics;
    action_semantics.role = SemanticRole::Button;
    View action_view = Text(std::move(label))
                           .Style(text_style)
                           .With(
                               action_frame,
                               Padding{style.action_padding},
                               Background{background},
                               CornerRadius{style.action_corner_radii},
                               indication,
                               Focusable{},
                               detail::BuiltInSemantics{std::move(action_semantics)}
                           )
                           .OnClick([layers, id, on_click = std::move(on_click)] {
                             layers.Dismiss(id);
                             if (on_click) {
                               on_click();
                             }
                           });
    if (is_positive && style.positive_action_shadow.has_value()) {
      action_view = std::move(action_view).With(*style.positive_action_shadow);
    }
    if (!is_positive && style.negative_action_border.has_value()) {
      action_view = std::move(action_view).With(*style.negative_action_border);
    }
    if (style.action_layout == Axis::Horizontal && style.action_alignment == HorizontalAlignment::Stretch) {
      action_view = std::move(action_view).With(Grow{});
    }
    action_views.push_back(std::move(action_view));
  };
  if (resolved_negative.has_value()) {
    append_action(std::move(*resolved_negative), false, std::move(on_negative_click));
  }
  append_action(std::move(resolved_positive), true, std::move(on_positive_click));

  View actions;
  if (style.action_layout == Axis::Horizontal) {
    View action_flow =
        Flow {std::move(action_views)}.With(Spacing{style.action_spacing}, CrossAlign{CrossAxisAlignment::Center});
    actions = Stack {
      std::move(action_flow),
    }.With(Align{style.action_alignment, VerticalAlignment::Center});
  } else {
    actions = Column {std::move(action_views)}.With(
        Spacing{style.action_spacing},
        CrossAlign{ResolveCrossAlignment(style.action_alignment)}
    );
  }

  View body = Column {
    Text(std::move(resolved_title)).Style(style.title_style),
    Text(std::move(resolved_message)).Style(style.message_style),
  }.With(Spacing{style.content_spacing}, CrossAlign{ResolveCrossAlignment(style.content_alignment)});

  Frame surface_frame;
  surface_frame.min_width = style.minimum_width;
  surface_frame.max_width = style.maximum_width;
  View surface = Column {
    std::move(body),
    std::move(actions),
  }.With(
      surface_frame,
      Padding{style.content_padding},
      Spacing{style.content_spacing},
      CrossAlign{CrossAxisAlignment::Stretch},
      style.surface
  );
  return surface;
}

class DebugOverlayInstaller {
public:
  static void Install(WindowContext& root, std::shared_ptr<DebugMetricsSampler> metrics) {
    LayerPlacement placement;
    placement.kind = LayerPlacementKind::Fill;
    placement.safe_area_policy = LayerSafeAreaPolicy::Ignore;
    InternalAccess::AttachCaptured(
        root.Layers(),
        LayerOptions{
            .level = LayerLevel::System,
            .pointer_policy = LayerPointerPolicy::Content,
            .trap_focus = false,
            .dismiss_on_outside_press = false,
            .cancel_policy = LayerCancelPolicy::PassThrough,
            .on_dismiss_request = {},
            .barrier_color = std::nullopt,
        },
        [metrics = std::move(metrics)] {
          auto expanded = UseState(false);
          auto snapshot = UseState(DebugMetricsSnapshot{});
          auto layout_guides = UseState(false);
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
          const auto* existing = std::any_cast<std::shared_ptr<ProfileRecorder>>(FindEnvironmentValue(
              CurrentEnvironment(), typeid(ProfileRecorder)));
          const std::shared_ptr<ProfileRecorder> recorder = existing ? *existing : nullptr;
          const auto export_state = UseState(DebugTraceExport{});
          const auto tasks = UseTaskScope();
#endif
          std::vector<View> children;
          if (expanded.Get()) {
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
            children.push_back(DebugPanel(snapshot, {metrics, snapshot, recorder},
                                          DebugProfileControls(recorder, export_state, tasks), layout_guides));
#else
            children.push_back(DebugPanel(snapshot, {metrics, snapshot}, layout_guides));
#endif
          } else {
            children.push_back(Spacer());
          }
          children.push_back(DebugRibbon(expanded, snapshot));
          return DebugOverlayLayout {std::move(children)}.With(DebugLayoutGuides{layout_guides});
        },
        {},
        std::move(placement)
    );
  }
};

class DialogExtension final : public NodeExtension {
public:
  DialogExtension(huxerui::ViewNode& node, const Dialog& modifier) {
    Update(node, modifier);
  }

  ~DialogExtension() override {
    if (service_ && layer_.has_value()) {
      try {
        service_->Dismiss(*layer_);
      } catch (...) {
      }
    }
  }

  void Update(huxerui::ViewNode& node, const Dialog& modifier) {
    auto& mounted = static_cast<detail::MountedNode&>(node);
    if (!service_) {
      service_ = DialogServiceFor(mounted);
    }

    if (!modifier.visible) {
      if (layer_.has_value()) {
        service_->Dismiss(*layer_);
      }
      return;
    }
    if (!modifier.content) {
      throw std::invalid_argument("HuxerUI visible Dialog modifier content must not be empty");
    }
    if ((modifier.dismiss_on_outside_press || modifier.dismiss_on_cancel) && !modifier.on_dismiss_request) {
      throw std::invalid_argument(
          "HuxerUI dismissible Dialog modifier requires "
          "on_dismiss_request"
      );
    }
    DialogOptions options{
        .dismiss_on_outside_press = modifier.dismiss_on_outside_press,
        .dismiss_on_cancel = modifier.dismiss_on_cancel,
        .on_dismiss_request = modifier.on_dismiss_request,
    };
    if (layer_.has_value()) {
      if (service_->Update(*layer_, modifier.content, options, mounted.environment)) {
        return;
      }
      layer_.reset();
    }
    layer_ = service_->Show(modifier.content, std::move(options), mounted.environment);
  }

private:
  std::shared_ptr<DialogService> service_;
  std::optional<LayerId> layer_;
};

void InstallBuiltinPresentation(WindowContext& root) {
  root.Provide(std::make_shared<ToastService>(root.Layers()));
  root.Provide(std::make_shared<SnackBarService>(root.Layers()));
  root.Provide(std::make_shared<DialogService>(root.Layers()));
  root.Provide(std::make_shared<BottomSheetService>(root.Layers()));
  root.Provide(std::make_shared<PopupService>(root.Layers()));
  root.Provide(std::make_shared<MenuService>(root.Layers()));
  InstallTooltip(root);
}

void InstallDebugOverlay(WindowContext& root, std::shared_ptr<DebugMetricsSampler> metrics) {
  DebugOverlayInstaller::Install(root, std::move(metrics));
}

} // namespace detail

bool LayerController::RefreshAnchors(bool update_geometry) const {
  std::vector<std::shared_ptr<detail::AnchoredPresentation>> anchored;
  for (const detail::LayerEntry& entry : state_->entries) {
    if (entry.anchored_presentation && entry.anchored_presentation->active_layer == entry.id) {
      anchored.push_back(entry.anchored_presentation);
    }
  }
  // Dismissing a menu anchor may remove several entries from the controller.
  bool dismissed = false;
  for (const auto& presentation : anchored) {
    dismissed = presentation->RefreshAnchor(update_geometry) || dismissed;
  }
  return dismissed;
}

namespace {

void ValidateMenuItemDeclaration(const StringVariant& label, const std::optional<ImageVariant>& icon) {
  if (detail::IsBlankStringVariantLiteral(label)) {
    throw std::invalid_argument("HuxerUI menu item label must not be empty");
  }
  if (icon.has_value()) {
    detail::ValidateImageVariant(*icon);
  }
}

} // namespace

MenuItem::MenuItem(TextEditingAction action) : destination_(action) {
  switch (action) {
  case TextEditingAction::Cut: label_ = strings::text_selection_cut; break;
  case TextEditingAction::Copy: label_ = strings::text_selection_copy; break;
  case TextEditingAction::Paste: label_ = strings::text_selection_paste; break;
  case TextEditingAction::SelectAll: label_ = strings::text_selection_select_all; break;
  default: throw std::invalid_argument("HuxerUI menu editing action is invalid");
  }
}

MenuItem::MenuItem(StringVariant label, std::function<void()> on_item_click)
    : label_(std::move(label)), destination_(std::move(on_item_click)) {
  ValidateMenuItemDeclaration(label_, icon_);
}

MenuItem::MenuItem(ImageVariant icon, StringVariant label, std::function<void()> on_item_click)
    : label_(std::move(label)), icon_(std::move(icon)), destination_(std::move(on_item_click)) {
  ValidateMenuItemDeclaration(label_, icon_);
}

MenuItem::MenuItem(StringVariant label, std::vector<MenuEntry> children)
    : label_(std::move(label)), destination_(std::move(children)) {
  ValidateMenuItemDeclaration(label_, icon_);
}

MenuItem::MenuItem(ImageVariant icon, StringVariant label, std::vector<MenuEntry> children)
    : label_(std::move(label)), icon_(std::move(icon)), destination_(std::move(children)) {
  ValidateMenuItemDeclaration(label_, icon_);
}

MenuItem::MenuItem(const MenuItem& other) = default;

MenuItem::MenuItem(MenuItem&& other) noexcept = default;

MenuItem& MenuItem::operator=(const MenuItem& other) = default;

MenuItem& MenuItem::operator=(MenuItem&& other) noexcept = default;

MenuItem::~MenuItem() = default;

MenuItem MenuItem::Enabled(bool enabled) && {
  enabled_ = enabled;
  return std::move(*this);
}

MenuItem MenuItem::Checked(bool checked) && {
  checked_ = checked;
  return std::move(*this);
}

MenuItem MenuItem::IconTint(Color tint) && {
  icon_tint_ = tint;
  return std::move(*this);
}

MenuItem MenuItem::Role(MenuRole role) && {
  if (!std::holds_alternative<std::vector<MenuEntry>>(destination_) ||
      (role != MenuRole::Application && role != MenuRole::Window && role != MenuRole::Help)) {
    throw std::invalid_argument("HuxerUI a menu role requires a top-level submenu");
  }
  role_ = role;
  return std::move(*this);
}

MenuItem MenuItem::Shortcut(Key key, KeyModifiers modifiers) && {
  if (!std::holds_alternative<std::function<void()>>(destination_) || key <= Key::Unknown || key > Key::NumpadClear) {
    throw std::invalid_argument("HuxerUI a menu shortcut requires an action and a known key");
  }
  shortcut_ = std::pair{key, modifiers};
  return std::move(*this);
}

LayerId ToastHandle::Show(StringVariant message, ToastOptions options) const {
  return service_->Show(std::move(message), options, environment_);
}

bool ToastHandle::Dismiss(LayerId id) const {
  return service_->Dismiss(id);
}

LayerId detail::ToastService::Show(
    StringVariant message, ToastOptions options, std::shared_ptr<const Environment> environment
) {
  if (!std::isfinite(options.duration) || options.duration < 0.0) {
    throw std::invalid_argument("HuxerUI toast duration must be finite and non-negative");
  }
  if (detail::IsEmptyStringVariantLiteral(message)) {
    throw std::invalid_argument("HuxerUI toast message must not be empty");
  }
  const ToastStyle style = ResolveToastStyle(environment);
  ValidateToastStyle(style);
  const std::shared_ptr<detail::LayerTransitionState> transition = PresentationTransition(style.motion);
  auto id = std::make_shared<LayerId>(0);
  std::weak_ptr<ToastService> service = weak_from_this();
  detail::LayerPlacement placement;
  placement.kind = VerticalLayerPlacementKind(style.placement);
  const LayerId attached = InternalAccess::AttachCaptured(
      layers_,
      LayerOptions{
          .level = LayerLevel::Notification,
          .pointer_policy = LayerPointerPolicy::PassThrough,
          .trap_focus = false,
          .dismiss_on_outside_press = false,
          .cancel_policy = LayerCancelPolicy::PassThrough,
          .on_dismiss_request = {},
          .barrier_color = std::nullopt,
      },
      [service, id, message = std::move(message), options, transition]() -> View {
        const auto style = ResolveToastStyle(detail::CurrentEnvironment());
        ValidateToastStyle(style);
        if (transition) UpdatePresentationTransition(transition, style.motion);
        std::string resolved_message = UseString(message);
        if (resolved_message.empty()) {
          throw std::invalid_argument("HuxerUI toast message must not be empty");
        }
        Frame surface_frame;
        surface_frame.min_height = style.minimum_height;
        surface_frame.max_width = style.maximum_width;
        Semantics toast_semantics;
        toast_semantics.live_region = SemanticLiveRegion::Polite;
        View pill = Text(std::move(resolved_message))
                        .Style(style.text_style)
                        .With(
                            surface_frame,
                            Padding{style.padding},
                            style.surface,
                            ToastLifetime{
                                service,
                                *id,
                                options.duration,
                            },
                            detail::BuiltInSemantics{std::move(toast_semantics)}
                        );
        View result = Stack {
          std::move(pill),
        }.With(Padding{style.viewport_padding});
        detail::LayerPlacement placement;
        placement.kind = VerticalLayerPlacementKind(style.placement);
        result = std::move(result).LayoutValue<detail::LayerPresentationValue>(
            detail::LayerPresentation{std::nullopt, placement}
        );
        if (!transition) {
          return result;
        }
        return std::move(result).With(PresentationContentMotion{.state = transition});
      },
      std::move(environment),
      std::move(placement),
      transition
  );
  *id = attached;
  return attached;
}

bool detail::ToastService::Dismiss(LayerId id) {
  return layers_.Dismiss(id);
}

ToastHandle UseToast() {
  return ToastHandle{
      UseService<detail::ToastService>(),
      detail::CurrentEnvironment(),
  };
}

LayerId SnackBarHandle::Show(StringVariant message, SnackBarOptions options) const {
  return service_->Show(std::move(message), std::nullopt, options, environment_);
}

LayerId SnackBarHandle::Show(StringVariant message, StringVariant action, std::function<void()> on_action,
                             SnackBarOptions options) const {
  detail::SnackBarActionRequest request{std::move(action), std::move(on_action)};
  return service_->Show(std::move(message), std::move(request), options, environment_);
}

bool SnackBarHandle::Dismiss(LayerId id) const {
  return service_->Dismiss(id);
}

LayerId detail::SnackBarService::Show(StringVariant message, std::optional<SnackBarActionRequest> action,
                                      SnackBarOptions options, std::shared_ptr<const Environment> environment) {
  if (options.duration.has_value() &&
      (!std::isfinite(*options.duration) || *options.duration <= 0.0)) {
    throw std::invalid_argument("HuxerUI SnackBar duration must be finite and positive when specified");
  }
  if (detail::IsBlankStringVariantLiteral(message)) {
    throw std::invalid_argument("HuxerUI SnackBar message must not be empty");
  }
  if (action.has_value() && detail::IsBlankStringVariantLiteral(action->label)) {
    throw std::invalid_argument("HuxerUI SnackBar action label must not be empty");
  }
  if (action.has_value() && !action->callback) {
    throw std::invalid_argument("HuxerUI SnackBar action callback must not be empty");
  }

  SnackBarStyle style = ResolveSnackBarStyle(environment);
  ValidateSnackBarStyle(style);
  auto transition = PresentationTransition(style.motion);
  auto id = std::make_shared<LayerId>(0);
  auto pause = std::make_shared<SnackBarPauseState>();
  detail::LayerPlacement placement;
  placement.kind = detail::LayerPlacementKind::BottomCenter;
  const LayerId attached = InternalAccess::AttachCapturedReplacing(
      layers_,
      replaceable_layer_,
      LayerOptions{
          .level = LayerLevel::Notification,
          .pointer_policy = LayerPointerPolicy::Content,
          .trap_focus = false,
          .dismiss_on_outside_press = false,
          .cancel_policy = LayerCancelPolicy::PassThrough,
          .on_dismiss_request = {},
          .barrier_color = std::nullopt,
      },
      SnackBarContent(
          weak_from_this(), id, std::move(message), std::move(action), options.duration, transition, pause
      ),
      std::move(environment),
      std::move(placement),
      std::move(transition)
  );
  *id = attached;
  replaceable_layer_ = attached;
  return attached;
}

bool detail::SnackBarService::Dismiss(LayerId id) {
  return layers_.Dismiss(id);
}

void detail::SnackBarService::Activate(LayerId id, const std::function<void()>& callback) {
  if (!Dismiss(id)) {
    return;
  }
  callback();
}

SnackBarHandle UseSnackBar() {
  return SnackBarHandle{
      UseService<detail::SnackBarService>(),
      detail::CurrentEnvironment(),
  };
}

LayerId DialogHandle::Show(ViewFactory content, DialogOptions options) const {
  return service_->Show(std::move(content), std::move(options), environment_);
}

LayerId DialogHandle::Show(DialogFactory content, DialogOptions options) const {
  return service_->Show(std::move(content), std::move(options), environment_);
}

LayerId DialogHandle::Show(
    StringVariant title,
    StringVariant message,
    StringVariant positive,
    std::function<void()> on_positive_click,
    DialogOptions options
) const {
  return service_->Show(
      std::move(title),
      std::move(message),
      std::move(positive),
      std::nullopt,
      std::move(on_positive_click),
      {},
      std::move(options),
      environment_
  );
}

LayerId DialogHandle::Show(
    StringVariant title,
    StringVariant message,
    StringVariant positive,
    StringVariant negative,
    std::function<void()> on_positive_click,
    std::function<void()> on_negative_click,
    DialogOptions options
) const {
  return service_->Show(
      std::move(title),
      std::move(message),
      std::move(positive),
      std::move(negative),
      std::move(on_positive_click),
      std::move(on_negative_click),
      std::move(options),
      environment_
  );
}

bool DialogHandle::Update(LayerId id, ViewFactory content) const {
  return service_->Update(id, std::move(content), environment_);
}

bool DialogHandle::Update(LayerId id, DialogFactory content) const {
  return service_->Update(id, std::move(content), environment_);
}

bool DialogHandle::Dismiss(LayerId id) const {
  return service_->Dismiss(id);
}

std::shared_ptr<detail::LayerTransitionState> detail::DialogService::ReconcileTransition(
    LayerId id, const std::optional<PresentationMotion>& motion
) {
  if (!motion.has_value()) {
    return {};
  }
  std::shared_ptr<detail::LayerTransitionState> transition = InternalAccess::LayerTransitionFor(layers_, id);
  if (transition) {
    UpdatePresentationTransition(transition, *motion);
    return transition;
  }
  transition = PresentationTransition(motion, false);
  return transition;
}

ViewFactory detail::DialogService::PresentedContent(
    ViewFactory content,
    std::shared_ptr<LayerTransitionState> transition,
    std::shared_ptr<LayerId> id,
    bool dismissible
) const {
  std::function<bool()> request_dismiss;
  if (dismissible) {
    request_dismiss = [layers = layers_, id = std::move(id)] { return InternalAccess::RequestDismiss(layers, *id).handled; };
  }
  return AnimatedDialogContent(std::move(content), std::move(transition), std::move(request_dismiss));
}

LayerId detail::DialogService::Show(
    StringVariant title,
    StringVariant message,
    StringVariant positive,
    std::optional<StringVariant> negative,
    std::function<void()> on_positive_click,
    std::function<void()> on_negative_click,
    DialogOptions options,
    std::shared_ptr<const Environment> environment
) {
  if (detail::IsEmptyStringVariantLiteral(title)) {
    throw std::invalid_argument("HuxerUI dialog title must not be empty");
  }
  if (detail::IsEmptyStringVariantLiteral(message)) {
    throw std::invalid_argument("HuxerUI dialog message must not be empty");
  }
  const DialogStyle style = ResolveDialogStyle(environment);
  ValidateDialogStyle(style);
  const std::shared_ptr<detail::LayerTransitionState> transition = PresentationTransition(style.motion);
  auto id = std::make_shared<LayerId>(0);
  auto initial_focus = std::move(options.initial_focus);
  LayerOptions layer_options = DialogLayerOptions(std::move(options), style.scrim);
  const bool dismissible = layer_options.cancel_policy == LayerCancelPolicy::Dismiss;
  const LayerId attached = InternalAccess::AttachCaptured(
      layers_,
      std::move(layer_options),
      PresentedContent(
          [title = std::move(title),
           message = std::move(message),
           positive = std::move(positive),
           negative = std::move(negative),
           on_positive_click = std::move(on_positive_click),
           on_negative_click = std::move(on_negative_click),
           layers = layers_,
           id] {
            return StandardContent(
                title,
                message,
                positive,
                negative,
                on_positive_click,
                on_negative_click,
                ResolveDialogStyle(detail::CurrentEnvironment()),
                layers,
                *id
            );
          },
          transition,
          id,
          dismissible
      ),
      std::move(environment),
      DialogLayerPlacement(style),
      transition,
      {},
      std::nullopt,
      std::move(initial_focus)
  );
  *id = attached;
  return attached;
}

LayerId detail::DialogService::Show(
    ViewFactory content, DialogOptions options, std::shared_ptr<const Environment> environment
) {
  if (!content) {
    throw std::invalid_argument("HuxerUI dialog content factory must not be empty");
  }
  const DialogStyle style = ResolveDialogStyle(environment);
  ValidateDialogStyle(style);
  const std::shared_ptr<detail::LayerTransitionState> transition = PresentationTransition(style.motion);
  auto id = std::make_shared<LayerId>(0);
  auto initial_focus = std::move(options.initial_focus);
  LayerOptions layer_options = DialogLayerOptions(std::move(options), style.scrim);
  const bool dismissible = layer_options.cancel_policy == LayerCancelPolicy::Dismiss;
  const LayerId attached = InternalAccess::AttachCaptured(
      layers_,
      std::move(layer_options),
      PresentedContent(std::move(content), transition, id, dismissible),
      std::move(environment),
      DialogLayerPlacement(style),
      transition,
      {},
      std::nullopt,
      std::move(initial_focus)
  );
  *id = attached;
  return attached;
}

LayerId detail::DialogService::Show(
    DialogFactory content, DialogOptions options, std::shared_ptr<const Environment> environment
) {
  if (!content) {
    throw std::invalid_argument("HuxerUI dialog content factory must not be empty");
  }
  auto id = std::make_shared<LayerId>(0);
  const LayerId attached = Show(
      [layers = layers_, id, content = std::move(content)] { return content(DialogContext{layers, *id}); },
      std::move(options),
      std::move(environment)
  );
  *id = attached;
  return attached;
}

bool detail::DialogService::Update(LayerId id, ViewFactory content, std::shared_ptr<const Environment> environment) {
  if (!content) {
    throw std::invalid_argument("HuxerUI dialog content factory must not be empty");
  }
  const DialogStyle style = ResolveDialogStyle(environment);
  ValidateDialogStyle(style);
  std::optional<LayerOptions> layer_options = InternalAccess::EntryOptions(layers_, id);
  if (!layer_options.has_value()) {
    return false;
  }
  layer_options->barrier_color = style.scrim;
  const std::shared_ptr<detail::LayerTransitionState> transition = ReconcileTransition(id, style.motion);
  const bool dismissible = layer_options->cancel_policy == LayerCancelPolicy::Dismiss;
  return InternalAccess::UpdateCaptured(
      layers_,
      id,
      std::move(*layer_options),
      PresentedContent(std::move(content), transition, std::make_shared<LayerId>(id), dismissible),
      std::move(environment),
      DialogLayerPlacement(style),
      transition
  );
}

bool detail::DialogService::Update(
    LayerId id, ViewFactory content, const DialogOptions& options, std::shared_ptr<const Environment> environment
) {
  const DialogStyle style = ResolveDialogStyle(environment);
  ValidateDialogStyle(style);
  LayerOptions layer_options = DialogLayerOptions(options, style.scrim);
  const std::shared_ptr<detail::LayerTransitionState> transition = ReconcileTransition(id, style.motion);
  const bool dismissible = layer_options.cancel_policy == LayerCancelPolicy::Dismiss;
  return InternalAccess::UpdateCaptured(
      layers_,
      id,
      std::move(layer_options),
      PresentedContent(std::move(content), transition, std::make_shared<LayerId>(id), dismissible),
      std::move(environment),
      DialogLayerPlacement(style),
      transition
  );
}

bool detail::DialogService::Update(LayerId id, DialogFactory content, std::shared_ptr<const Environment> environment) {
  if (!content) {
    throw std::invalid_argument("HuxerUI dialog content factory must not be empty");
  }
  return Update(
      id,
      [layers = layers_, id, content = std::move(content)] { return content(DialogContext{layers, id}); },
      std::move(environment)
  );
}

bool detail::DialogService::Dismiss(LayerId id) {
  return layers_.Dismiss(id);
}

DialogHandle UseDialog() {
  return DialogHandle{
      UseService<detail::DialogService>(),
      detail::CurrentEnvironment(),
  };
}

LayerId BottomSheetHandle::Show(ViewFactory content, BottomSheetOptions options) const {
  return service_->Show(std::move(content), std::move(options), environment_);
}

LayerId BottomSheetHandle::Show(BottomSheetFactory content, BottomSheetOptions options) const {
  return service_->Show(std::move(content), std::move(options), environment_);
}

bool BottomSheetHandle::Dismiss(LayerId id) const {
  return service_->Dismiss(id);
}

LayerId detail::BottomSheetService::Show(
    ViewFactory content, BottomSheetOptions options, std::shared_ptr<const Environment> environment
) {
  if (!content) {
    throw std::invalid_argument("HuxerUI bottom sheet content factory must not be empty");
  }
  const BottomSheetStyle style = ResolveBottomSheetStyle(environment);
  ValidateBottomSheetStyle(style);
  const std::shared_ptr<detail::LayerTransitionState> transition = PresentationTransition(BottomSheetMotion(style));
  const bool dismiss_on_cancel = options.dismiss_on_cancel;
  auto id_value = std::make_shared<LayerId>(0);
  auto request_dismiss = [layers = layers_, id_value] {
    return InternalAccess::RequestDismiss(layers, *id_value).handled;
  };
  auto drag = std::make_shared<BottomSheetDragState>();
  LayerOptions layer_options = BottomSheetLayerOptions(std::move(options), style.scrim);
  detail::LayerPlacement placement;
  placement.kind = detail::LayerPlacementKind::BottomCenter;
  placement.safe_area_policy = detail::LayerSafeAreaPolicy::ExtendBottom;
  placement.fill_cross_axis = true;
  placement.maximum_cross_axis_extent = style.maximum_width;
  const LayerId id = InternalAccess::AttachCaptured(
      layers_,
      std::move(layer_options),
      BottomSheetContent(std::move(content), transition, drag, std::move(request_dismiss), dismiss_on_cancel),
      std::move(environment),
      std::move(placement),
      transition
  );
  *id_value = id;
  drag->dismiss = [layers = layers_, id] { return InternalAccess::RequestDismiss(layers, id).dismissed; };
  return id;
}

LayerId detail::BottomSheetService::Show(
    BottomSheetFactory content, BottomSheetOptions options, std::shared_ptr<const Environment> environment
) {
  if (!content) {
    throw std::invalid_argument("HuxerUI bottom sheet content factory must not be empty");
  }
  auto id = std::make_shared<LayerId>(0);
  const LayerId attached = Show(
      [layers = layers_, id, content = std::move(content)] { return content(BottomSheetContext{layers, *id}); },
      std::move(options),
      std::move(environment)
  );
  *id = attached;
  return attached;
}

bool detail::BottomSheetService::Dismiss(LayerId id) {
  return layers_.Dismiss(id);
}

BottomSheetHandle UseBottomSheet() {
  return BottomSheetHandle{
      UseService<detail::BottomSheetService>(),
      detail::CurrentEnvironment(),
  };
}

LayerId PopupHandle::Show(const ViewHandle& target, ViewFactory content, PopupOptions options) const {
  return service_->Show(
      presentation_, {.view = target}, std::move(content), std::move(options), environment_);
}

LayerId PopupHandle::Show(const ViewHandle& target, PopupFactory content, PopupOptions options) const {
  return service_->Show(
      presentation_, {.view = target}, std::move(content), std::move(options), environment_);
}

LayerId PopupHandle::ShowAtAnchor(
    const ViewHandle& target, Rect local_anchor, ViewFactory content, PopupOptions options
) const {
  return service_->Show(
      presentation_,
      detail::LayerAnchorTarget{detail::LayerAnchorMode::LocalRect, local_anchor, target},
      std::move(content),
      std::move(options),
      environment_
  );
}

LayerId PopupHandle::ShowAtAnchor(
    const ViewHandle& target, Rect local_anchor, PopupFactory content, PopupOptions options
) const {
  return service_->Show(
      presentation_,
      detail::LayerAnchorTarget{detail::LayerAnchorMode::LocalRect, local_anchor, target},
      std::move(content),
      std::move(options),
      environment_
  );
}

bool PopupHandle::Update(LayerId id, ViewFactory content) const {
  return service_->Update(presentation_, id, std::move(content), environment_);
}

bool PopupHandle::Update(LayerId id, PopupFactory content) const {
  return service_->Update(presentation_, id, std::move(content), environment_);
}

bool PopupHandle::UpdateAnchor(LayerId id, Rect local_anchor) const {
  return presentation_ && presentation_->UpdateLocalAnchor(id, local_anchor);
}

LayerId PopupHandle::ShowAt(Point point, ViewFactory content, PopupOptions options) const {
  return service_->Show(
      presentation_,
      detail::LayerAnchorTarget{
          detail::LayerAnchorMode::FixedWindowPoint,
          {point.x, point.y, 0.0F, 0.0F},
      },
      std::move(content),
      std::move(options),
      environment_
  );
}

LayerId PopupHandle::ShowAt(Point point, PopupFactory content, PopupOptions options) const {
  return service_->Show(
      presentation_,
      detail::LayerAnchorTarget{
          detail::LayerAnchorMode::FixedWindowPoint,
          {point.x, point.y, 0.0F, 0.0F},
      },
      std::move(content),
      std::move(options),
      environment_
  );
}

bool PopupHandle::Dismiss(LayerId id) const {
  return presentation_ && presentation_->Dismiss(id);
}

LayerId detail::PopupService::Show(const std::shared_ptr<detail::AnchoredPresentation>& anchor,
                                   LayerAnchorTarget target, ViewFactory content, PopupOptions options,
                                   std::shared_ptr<const Environment> environment) {
  if (!content) {
    throw std::invalid_argument("HuxerUI popup content factory must not be empty");
  }
  const PopupStyle style = ResolvePopupStyle(environment);
  const AnchorPlacement preferred_placement = options.placement;
  const float gap = options.gap;
  const float viewport_margin = options.viewport_margin;
  const Point offset = options.offset;
  const bool retain_anchor_focus = options.retain_anchor_focus;
  const std::shared_ptr<detail::LayerTransitionState> transition = PresentationTransition(style.motion);
  return anchor->AttachLayer(target, AnimatedPopupContent(std::move(content), preferred_placement, transition),
                             preferred_placement, gap, viewport_margin, offset, retain_anchor_focus,
                             PopupLayerOptions(std::move(options)), std::move(environment), transition);
}

LayerId detail::PopupService::Show(const std::shared_ptr<detail::AnchoredPresentation>& anchor,
                                   LayerAnchorTarget target, PopupFactory content, PopupOptions options,
                                   std::shared_ptr<const Environment> environment) {
  if (!content) {
    throw std::invalid_argument("HuxerUI popup content factory must not be empty");
  }
  auto id = std::make_shared<LayerId>(0);
  const LayerId attached =
      Show(anchor, target, [anchor, id, content = std::move(content)] { return content(PopupContext{anchor, *id}); },
           std::move(options), std::move(environment));
  *id = attached;
  return attached;
}

bool detail::PopupService::Update(const std::shared_ptr<detail::AnchoredPresentation>& anchor, LayerId id,
                                  ViewFactory content, std::shared_ptr<const Environment> environment) {
  if (!content) {
    throw std::invalid_argument("HuxerUI popup content factory must not be empty");
  }
  const PopupStyle style = ResolvePopupStyle(environment);
  if (!anchor || anchor->active_layer != id) {
    return false;
  }
  std::optional<LayerOptions> layer_options = InternalAccess::EntryOptions(layers_, id);
  if (!layer_options.has_value()) {
    return false;
  }
  const std::shared_ptr<detail::LayerTransitionState> transition = ReconcileTransition(id, style.motion);
  return InternalAccess::UpdateCaptured(
      layers_, id, std::move(*layer_options),
      AnimatedPopupContent(std::move(content), anchor->active_preferred_placement, transition), std::move(environment),
      anchor->active_placement, transition);
}

bool detail::PopupService::Update(const std::shared_ptr<detail::AnchoredPresentation>& anchor, LayerId id,
                                  PopupFactory content, std::shared_ptr<const Environment> environment) {
  if (!content) {
    throw std::invalid_argument("HuxerUI popup content factory must not be empty");
  }
  return Update(anchor, id,
                [anchor, id, content = std::move(content)] { return content(PopupContext{anchor, id}); },
                std::move(environment));
}

std::shared_ptr<detail::LayerTransitionState>
detail::PopupService::ReconcileTransition(LayerId id, const std::optional<PresentationMotion>& motion) {
  if (!motion.has_value()) {
    return {};
  }
  std::shared_ptr<detail::LayerTransitionState> transition = InternalAccess::LayerTransitionFor(layers_, id);
  if (transition) {
    UpdatePresentationTransition(transition, *motion);
    return transition;
  }
  return PresentationTransition(motion, false);
}

PopupHandle UsePopup() {
  const std::shared_ptr<detail::PopupService> service = UseService<detail::PopupService>();
  auto presentation = UseState(service->CreatePresentation());
  return PopupHandle{
      service,
      detail::CurrentEnvironment(),
      presentation,
  };
}

bool PopupContext::Dismiss() const {
  return presentation_ && presentation_->Dismiss(id_);
}

LayerId MenuHandle::Show(const ViewHandle& target, std::vector<MenuEntry> entries, MenuOptions options) const {
  return service_->Show(presentation_, {.view = target}, std::move(entries), std::move(options), environment_);
}

LayerId MenuHandle::ShowAt(Point point, std::vector<MenuEntry> entries, MenuOptions options) const {
  return service_->Show(
      presentation_,
      {detail::LayerAnchorMode::FixedWindowPoint, {point.x, point.y, 0.0F, 0.0F}},
      std::move(entries),
      std::move(options),
      environment_
  );
}

bool MenuHandle::Dismiss(LayerId id) const {
  return presentation_ && presentation_->Dismiss(id);
}

MenuHandle UseMenu() {
  const std::shared_ptr<detail::MenuService> service = UseService<detail::MenuService>();
  auto presentation = UseState(service->CreatePresentation());
  return MenuHandle{
      service,
      detail::CurrentEnvironment(),
      presentation,
  };
}

View MenuBar(std::vector<MenuItem> menus) {
  using detail::MenuBarModel;
  const auto window = UseService<detail::WindowService>();
  MenuBarModel::Validate(menus, false, window->ApplicationMenus());
  auto context = std::make_shared<detail::ExecutionContext>(*detail::CurrentExecutionContext());
  context->environment = detail::CurrentEnvironment();
  auto model = std::make_shared<const MenuBarModel>(MenuBarModel{std::move(menus), context});
  if (window->UsesSystemMenuBar()) {
    Lifecycle([window, model] { return window->ConnectMenuBar(model); }, model);
    return {};
  }
  return Scope([window, model]() -> View {
    const auto service = UseService<detail::MenuService>();
    const auto live_model = UseState(model);
    const auto menu = UseState(std::make_shared<detail::MenuBarPresentation>(live_model, window, service)).Get();
    std::vector<ViewHandle> headings;
    headings.reserve(model->menus.size());
    for (std::size_t index = 0; index < model->menus.size(); ++index) headings.push_back(UseViewHandle());
    const auto environment = detail::CurrentEnvironment();
    Lifecycle([window, model, menu, headings, environment] {
      menu->Update(model, headings, environment);
      return window->ConnectMenuBar(model, [weak = std::weak_ptr{menu}] {
        const auto presentation = weak.lock();
        return presentation && presentation->Toggle();
      });
    }, model, environment);
    Lifecycle([menu] { return [menu] { HUXERUI_DISCARD(menu->Close()); }; }, menu);
    if (headings.empty()) return View{};

    const auto& theme = UseTheme();
    const auto style = ResolveMenuStyle(environment);
    auto indication = style.item_indication;
    indication.ripple.reset();
    Color disabled_label = style.foreground;
    disabled_label.alpha *= theme.interactions.disabled_opacity;
    ThemeDefinition heading_theme;
    heading_theme.Set(ButtonStyle{
        .normal = {.background = Color::Transparent(), .corner_radii = CornerRadii{theme.shapes.extra_small}},
        .disabled = {.foreground = disabled_label},
        .label_style = {Font::FromFamily(theme.typography.family, theme.typography.label_large), style.foreground},
        .padding = EdgeInsets::Symmetric(10.0F, 4.0F),
        .minimum_height = 28.0F,
        .indication = indication,
    });
    Color expanded_color = style.foreground;
    expanded_color.alpha *= 0.10F;
    const auto& hover = indication.hover;
    const VisualFill expanded_fill = hover && hover->fill ? *hover->fill : VisualFill(expanded_color);
    const auto open_heading = menu->OpenHeading();

    std::vector<View> children;
    children.reserve(headings.size());
    for (std::size_t index = 0; index < headings.size(); ++index) {
      const auto item = MenuBarModel::Inspect(model->menus[index]);
      auto label = UseString(item.label);
      auto heading = Button(label).OnClick([menu, index] { HUXERUI_DISCARD(menu->Open(index)); })
          .With(headings[index], Enabled(item.enabled),
                Semantics{.role = SemanticRole::MenuItem, .label = label, .expanded = open_heading == index},
                PreventFocusChange{});
      if (open_heading == index) {
        auto expanded_indication = indication;
        expanded_indication.hover.reset();
        heading = std::move(heading).With(Background{expanded_fill}, std::move(expanded_indication));
      }
      children.push_back(std::move(heading));
    }
    // Leave room for the focus ring inside the horizontal scroll clip.
    const auto& ring = theme.interactions.focus_ring;
    const float focus_outset = ring.width > 0.0F ? ring.offset + ring.width : 0.0F;
    return Theme {
      std::move(heading_theme),
      ScrollView(Row {std::move(children)}.With(Spacing(2.0F), Padding(focus_outset)))
          .ScrollAxis(Axis::Horizontal)
          .With(Semantics{.role = SemanticRole::Menu}),
    };
  });
}

const detail::ModifierDescriptor& Dialog::Descriptor() {
  return detail::ModifierDescriptorFor<Dialog, detail::DialogExtension>();
}

} // namespace huxerui
