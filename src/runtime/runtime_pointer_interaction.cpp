#include "ui_window_internal.h"
#include "internal_access.h"
#include "runtime_pointer_internal.h"
#include "runtime_text_internal.h"
#include "application/window_internal.h"
#include "macros_internal.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iterator>
#include <utility>

namespace huxerui::detail {

namespace {

std::vector<NodeExtensionHandle> HitTestHoverExtensions(const std::vector<MountedNode*>& route, Point position) {
  if (route.empty() || route.back()->kind == NodeKind::PlatformView) {
    return {};
  }
  for (auto node = route.rbegin(); node != route.rend(); ++node) {
    MountedNode& current = **node;
    const auto local_position = current.WindowToLocal(position);
    if (!local_position.has_value()) {
      continue;
    }
    std::vector<NodeExtensionHandle> matches;
    for (std::size_t index = 0; index < current.extensions.size(); ++index) {
      NodeExtensionEntry& entry = current.extensions[index];
      if (entry.extension && (current.interaction.enabled || entry.extension->HoverWhenDisabled()) &&
          entry.extension->HoverHitTest(current, *local_position)) {
        matches.push_back(NodeExtensionHandle{
            current.identity,
            index,
            entry.descriptor,
        });
      }
    }
    if (!matches.empty()) {
      return matches;
    }
  }
  return {};
}

std::vector<std::uint64_t> HitTestHoverEventNodes(const std::vector<MountedNode*>& route, Point window_position) {
  if (route.empty() || route.back()->kind == NodeKind::PlatformView) {
    return {};
  }
  std::vector<std::uint64_t> nodes;
  for (const MountedNode* node : route) {
    const std::optional<Point> local = node->WindowToLocal(window_position);
    const bool receives_hover = local.has_value() && node->bounds.Contains(*local) &&
                                HasEventBinding<ViewEvents::Hover>(node->event_bindings);
    if (receives_hover) {
      nodes.push_back(node->identity);
    }
  }
  return nodes;
}

HoverEvent LocalHoverEvent(const MountedNode& node, const PointerHoverState& hover, HoverEventType type) {
  Point position{
      node.bounds.x + node.bounds.width * 0.5F,
      node.bounds.y + node.bounds.height * 0.5F,
  };
  if (const std::optional<Point> local = node.WindowToLocal(hover.window_position)) {
    position = *local;
  }
  return {
      type,
      hover.pointer_id,
      hover.device_kind,
      position,
      hover.window_position,
  };
}

bool PointerSessionReferencesNode(const PointerSession& session, const MountedNode& root) {
  return std::ranges::any_of(session.route, [&root](std::uint64_t identity) {
    return ContainsNodeIdentity(root, identity);
  });
}

bool HandlesPointerEvents(const MountedNode& node) {
  return static_cast<bool>(node.activation) || HasEventBinding<ViewEvents::Click>(node.event_bindings) ||
         HasEventBinding<ViewEvents::Pointer>(node.event_bindings);
}

bool PreventsFocusChange(const std::vector<MountedNode*>& route) {
  for (auto node = route.rbegin(); node != route.rend(); ++node) {
    const auto prevent = (*node)->properties.prevent_focus_change;
    if (prevent.has_value()) {
      return *prevent;
    }
  }
  return false;
}

float PointerDelta(Point previous, Point current, Axis axis) {
  return axis == Axis::Vertical ? previous.y - current.y : previous.x - current.x;
}

bool SupportsHover(PointerDeviceKind device_kind) {
  return device_kind == PointerDeviceKind::Mouse || device_kind == PointerDeviceKind::Pen;
}

PointerEvent NormalizePointerEvent(const PointerEvent& event) noexcept {
  PointerEvent normalized = event;
  if (normalized.type == PointerEventType::Cancel) {
    normalized.changed_button = PointerButton::None;
    normalized.pressed_buttons = PointerButton::None;
    return normalized;
  }
  if ((normalized.type == PointerEventType::Down || normalized.type == PointerEventType::Up) &&
      normalized.changed_button == PointerButton::None) {
    normalized.changed_button = PointerButton::Primary;
  }
  if (normalized.type == PointerEventType::Down && normalized.pressed_buttons == PointerButton::None) {
    normalized.pressed_buttons = normalized.changed_button;
  }
  return normalized;
}

PointerEvent CancellationEvent(const PointerEvent& event) noexcept {
  PointerEvent cancellation = event;
  cancellation.type = PointerEventType::Cancel;
  cancellation.changed_button = PointerButton::None;
  cancellation.pressed_buttons = PointerButton::None;
  return cancellation;
}

bool HasMultipleButtons(PointerButton buttons) noexcept {
  return std::popcount(static_cast<std::uint32_t>(buttons)) > 1;
}

bool ResolveScrollRoute(MountedNode& root, const ScrollInputSession& session,
                        std::vector<MountedNode*>* route = nullptr) {
  // Follow identities only within their recorded parent. Sibling order can change between input packets.
  if (route) route->reserve(session.path.size());
  MountedNode* node = nullptr;
  for (const auto identity : session.path) {
    if (!node) {
      node = &root;
    } else {
      const auto child = std::ranges::find(node->children, identity, &MountedNode::identity);
      if (child == node->children.end()) return false;
      node = child->get();
    }
    if (node->identity != identity || !node->participates_in_layout || !node->local_enabled ||
        node->exclude_input || !node->pointer_events_enabled) return false;
    if (identity == session.handler && !HasEventBinding<ViewEvents::ScrollInput>(node->event_bindings)) return false;
    if (route) route->push_back(node);
  }
  return node && (node->identity == session.handler || IsScrollContainer(*node));
}

std::span<MountedNode* const> ScrollRouteTo(std::span<MountedNode* const> route, std::uint64_t target) {
  const auto end = std::ranges::find(route, target, &MountedNode::identity);
  if (end == route.end()) return {};
  return route.first(static_cast<std::size_t>(end - route.begin()) + 1);
}

bool IsValidTransformPhase(TransformInputPhase phase) noexcept {
  switch (phase) {
  case TransformInputPhase::Begin:
  case TransformInputPhase::Update:
  case TransformInputPhase::End:
  case TransformInputPhase::Cancel:
    return true;
  }
  return false;
}

bool IsValidPointerDeviceKind(PointerDeviceKind device_kind) noexcept {
  switch (device_kind) {
  case PointerDeviceKind::Mouse:
  case PointerDeviceKind::Touch:
  case PointerDeviceKind::Pen:
  case PointerDeviceKind::Trackpad:
    return true;
  }
  return false;
}

bool HasNonIdentityTransformDelta(Point pan, float scale, float rotation) noexcept {
  return pan.x != 0.0F || pan.y != 0.0F || scale != 1.0F || rotation != 0.0F;
}

TransformEvent MakeTransformEvent(
    const Transform2D& frozen_node_to_window,
    PointerDeviceKind device_kind,
    Point window_position,
    Point window_pan,
    float scale,
    float rotation
) {
  const auto local = [&](Point point) {
    return frozen_node_to_window.Inverse(point).value_or(point);
  };
  const Point local_centroid = local(window_position);
  const Point local_after_pan = local({window_position.x + window_pan.x, window_position.y + window_pan.y});
  return {
      device_kind,
      0U,
      local_centroid,
      window_position,
      {local_after_pan.x - local_centroid.x, local_after_pan.y - local_centroid.y},
      scale,
      rotation,
  };
}

void RecordScrollVelocitySample(PointerSession& session, Point position, double timestamp) {
  if (!std::isfinite(timestamp)) {
    return;
  }
  if (session.scroll_velocity_sample_count > 0) {
    ScrollVelocitySample& latest = session.scroll_velocity_samples[session.scroll_velocity_sample_count - 1];
    if (timestamp < latest.timestamp) {
      session.scroll_velocity_sample_count = 0;
    } else if (timestamp == latest.timestamp) {
      latest.position = position;
      return;
    }
  }

  if (session.scroll_velocity_sample_count == session.scroll_velocity_samples.size()) {
    for (std::size_t index = 1; index < session.scroll_velocity_samples.size(); ++index) {
      session.scroll_velocity_samples[index - 1] = session.scroll_velocity_samples[index];
    }
    --session.scroll_velocity_sample_count;
  }
  session.scroll_velocity_samples[session.scroll_velocity_sample_count++] = {position, timestamp};
}

std::optional<float> EstimateScrollVelocity(const PointerSession& session, Axis axis, double release_timestamp) {
  constexpr double maximum_sample_age = 0.1;
  if (session.scroll_velocity_sample_count < 2 || !std::isfinite(release_timestamp)) {
    return std::nullopt;
  }

  const ScrollVelocitySample& latest = session.scroll_velocity_samples[session.scroll_velocity_sample_count - 1];
  const double release_age = release_timestamp - latest.timestamp;
  if (!std::isfinite(release_age) || release_age < 0.0 || release_age > maximum_sample_age) {
    return std::nullopt;
  }

  const double cutoff = latest.timestamp - maximum_sample_age;
  std::size_t first = 0;
  while (first < session.scroll_velocity_sample_count && session.scroll_velocity_samples[first].timestamp < cutoff) {
    ++first;
  }
  const std::size_t sample_count = session.scroll_velocity_sample_count - first;
  if (sample_count < 2) {
    return std::nullopt;
  }

  const ScrollVelocitySample& previous = session.scroll_velocity_samples[session.scroll_velocity_sample_count - 2];
  const double latest_elapsed = latest.timestamp - previous.timestamp;
  if (!std::isfinite(latest_elapsed) || latest_elapsed <= 0.0) {
    return std::nullopt;
  }
  const double fallback_velocity =
      static_cast<double>(PointerDelta(previous.position, latest.position, axis)) / latest_elapsed;
  if (!std::isfinite(fallback_velocity)) {
    return std::nullopt;
  }
  if (sample_count == 2) {
    return static_cast<float>(fallback_velocity);
  }

  double weighted_velocity = 0.0;
  double weight_sum = 0.0;
  for (std::size_t index = first + 1; index < session.scroll_velocity_sample_count; ++index) {
    const ScrollVelocitySample& segment_start = session.scroll_velocity_samples[index - 1];
    const ScrollVelocitySample& segment_end = session.scroll_velocity_samples[index];
    const double elapsed = segment_end.timestamp - segment_start.timestamp;
    if (!std::isfinite(elapsed) || elapsed <= 0.0) {
      continue;
    }
    const double weight = static_cast<double>(index - first);
    weighted_velocity +=
        static_cast<double>(PointerDelta(segment_start.position, segment_end.position, axis)) / elapsed * weight;
    weight_sum += weight;
  }
  if (weight_sum <= 0.0) {
    return static_cast<float>(fallback_velocity);
  }
  const double trend_velocity = weighted_velocity / weight_sum;
  if (!std::isfinite(trend_velocity) || trend_velocity == 0.0) {
    return std::nullopt;
  }

  // A quadratic position fit estimates the derivative at release, so an accelerating gesture is not reduced to its
  // average speed. Time is normalized to the sampling window to keep the normal equation well-conditioned.
  double time_sum = 0.0;
  double time2_sum = 0.0;
  double time3_sum = 0.0;
  double time4_sum = 0.0;
  double position_sum = 0.0;
  double time_position_sum = 0.0;
  double time2_position_sum = 0.0;
  for (std::size_t index = first; index < session.scroll_velocity_sample_count; ++index) {
    const ScrollVelocitySample& sample = session.scroll_velocity_samples[index];
    const double time = (sample.timestamp - latest.timestamp) / maximum_sample_age;
    const double time2 = time * time;
    const double position = axis == Axis::Vertical ? -sample.position.y : -sample.position.x;
    time_sum += time;
    time2_sum += time2;
    time3_sum += time2 * time;
    time4_sum += time2 * time2;
    position_sum += position;
    time_position_sum += time * position;
    time2_position_sum += time2 * position;
  }

  const double count = static_cast<double>(sample_count);
  const double determinant = count * (time2_sum * time4_sum - time3_sum * time3_sum) -
                             time_sum * (time_sum * time4_sum - time2_sum * time3_sum) +
                             time2_sum * (time_sum * time3_sum - time2_sum * time2_sum);
  if (!std::isfinite(determinant) || std::abs(determinant) <= 1.0e-12) {
    return static_cast<float>(trend_velocity);
  }
  const double velocity_determinant = count * (time_position_sum * time4_sum - time3_sum * time2_position_sum) -
                                      position_sum * (time_sum * time4_sum - time2_sum * time3_sum) +
                                      time2_sum * (time_sum * time2_position_sum - time_position_sum * time2_sum);
  const double velocity = velocity_determinant / determinant / maximum_sample_age;
  if (!std::isfinite(velocity)) {
    return static_cast<float>(trend_velocity);
  }
  if (std::signbit(velocity) != std::signbit(trend_velocity)) {
    return std::signbit(fallback_velocity) == std::signbit(trend_velocity)
               ? std::optional<float>{static_cast<float>(fallback_velocity)}
               : std::nullopt;
  }

  constexpr double maximum_extrapolation_ratio = 2.0;
  const double maximum_velocity = std::abs(trend_velocity) * maximum_extrapolation_ratio;
  return static_cast<float>(std::clamp(velocity, -maximum_velocity, maximum_velocity));
}

PointerEvent LocalPointerEvent(const MountedNode& node, const PointerEvent& event) {
  PointerEvent local = event;
  if (const auto position = node.WindowToLocal(event.position)) {
    local.position = *position;
  } else {
    local.position = {
        node.bounds.x + node.bounds.width * 0.5F,
        node.bounds.y + node.bounds.height * 0.5F,
    };
  }
  return local;
}

GestureRecognizerInput GestureInput(const GestureRecognitionState& retained, const PointerEvent& event,
                                    double timestamp) {
  PointerEvent local = event;
  if (const std::optional<Point> position = retained.frozen_node_to_window.Inverse(event.position)) {
    local.position = *position;
  }
  return {local, event.position, timestamp};
}

GestureRecognizerInput GestureInput(const DragSourceRecognitionState& retained, const PointerEvent& event,
                                    double timestamp) {
  PointerEvent local = event;
  if (const std::optional<Point> position = retained.frozen_node_to_window.Inverse(event.position)) {
    local.position = *position;
  }
  return {local, event.position, timestamp};
}

DropEvent LocalDropEvent(const MountedNode& node, const DragEvent& drag) {
  Point local = drag.window_position;
  if (const std::optional<Point> position = node.WindowToLocal(drag.window_position)) {
    local = *position;
  }
  return {drag.pointer_id, drag.device_kind, local, drag.window_position};
}

LayerPlacement DragPreviewPlacement(Point position, Point grab_offset) {
  return {
      .kind = LayerPlacementKind::Positioned,
      .anchor = {position.x, position.y, 0.0F, 0.0F},
      .offset = {-grab_offset.x, -grab_offset.y},
  };
}

std::optional<std::uint64_t> PointerRecognitionNodeIdentity(const PointerRecognition& recognition) {
  if (const auto* tap = std::get_if<TapRecognitionState>(&recognition.state)) {
    return tap->node_identity;
  }
  if (const auto* context_menu = std::get_if<ContextMenuRecognitionState>(&recognition.state)) {
    return context_menu->node_identity;
  }
  if (const auto* extension = std::get_if<ExtensionRecognitionState>(&recognition.state)) {
    return extension->extension.node_identity;
  }
  if (const auto* gesture = std::get_if<GestureRecognitionState>(&recognition.state)) {
    return gesture->extension.node_identity;
  }
  if (const auto* source = std::get_if<DragSourceRecognitionState>(&recognition.state)) {
    return source->extension.node_identity;
  }
  return std::nullopt;
}

std::optional<std::size_t> RecognitionOwnerIndex(const PointerSession& session) {
  if (!session.owner.has_value()) {
    return std::nullopt;
  }
  if (const auto* index = std::get_if<std::size_t>(&*session.owner)) {
    return *index;
  }
  return std::nullopt;
}

bool TextSelectionOverlayOwnsPointer(const PointerSession& session) {
  return session.owner.has_value() && std::holds_alternative<TextSelectionOverlayOwner>(*session.owner);
}

} // namespace

void UpdateInteraction(MountedNode& node, InteractionState state, std::optional<InteractionEvent> event) {
  if (node.interaction == state && !event.has_value()) {
    return;
  }
  node.interaction = state;
  for (NodeExtensionEntry& entry : node.extensions) {
    if (entry.extension) {
      entry.extension->OnInteraction(node, node.interaction, event);
    }
  }
}

} // namespace huxerui::detail

namespace huxerui {

using namespace detail;

detail::MountedNode* detail::FindNode(detail::MountedNode& node, std::uint64_t identity) {
  if (node.identity == identity) {
    return &node;
  }
  for (auto& child : node.children) {
    if (detail::MountedNode* found = FindNode(*child, identity)) {
      return found;
    }
  }
  return nullptr;
}

NodeExtension* detail::FindExtension(detail::MountedNode& root, const NodeExtensionHandle& handle) {
  detail::MountedNode* node = FindNode(root, handle.node_identity);
  if (!node || handle.extension_index >= node->extensions.size()) {
    return nullptr;
  }
  NodeExtensionEntry& entry = node->extensions[handle.extension_index];
  if (entry.descriptor != handle.descriptor || !entry.extension) {
    return nullptr;
  }
  return entry.extension.get();
}

void detail::ActivateNode(detail::MountedNode& node) {
  if (node.activation) {
    node.activation(node.event_bindings);
  } else {
    EmitEvent<ViewEvents::Click>(node.event_bindings);
  }
}

void detail::PointerInteraction::BeginPointerInteraction(
    PointerSession& session, std::uint64_t node_identity, const PointerEvent& event
) {
  detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, node_identity);
  if (node == nullptr || !node->interaction.enabled) {
    return;
  }
  const PointerEvent local = LocalPointerEvent(*node, event);
  session.interaction = detail::ActivePointerInteraction{
      node_identity,
      runtime_state_.owner_.BeginInteraction(*node, InteractionEvent::Source::Pointer, local.position),
  };
}

void detail::PointerInteraction::EndPointerInteraction(
    PointerSession& session, InteractionEvent::Type type, const PointerEvent& event
) {
  if (!session.interaction.has_value()) {
    return;
  }
  const detail::ActivePointerInteraction interaction = *session.interaction;
  session.interaction.reset();
  if (detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, interaction.node_identity)) {
    const PointerEvent local = LocalPointerEvent(*node, event);
    runtime_state_.owner_.EndInteraction(
        *node, type, InteractionEvent::Source::Pointer, interaction.press_id, local.position
    );
  }
}

void detail::PointerInteraction::CancelPointerSession(PointerSession& session, const PointerEvent& event) {
  const std::optional<std::uint64_t> raw_target =
      session.raw_target_started ? session.raw_target_identity : std::nullopt;
  const bool overlay_owned = TextSelectionOverlayOwnsPointer(session);
  session.owner.reset();
  session.raw_target_started = false;
  session.raw_target_identity.reset();
  session.focus_pending = false;
  session.pending_focus_identity.reset();

  const PointerEvent cancellation = CancellationEvent(event);
  EndPointerInteraction(session, InteractionEvent::Type::Cancel, cancellation);
  for (PointerRecognition& recognition : session.recognitions) {
    CancelPointerRecognition(recognition, cancellation);
  }
  if (session.drag_drop.has_value()) {
    const auto source = std::ranges::find_if(session.recognitions, [&](const PointerRecognition& recognition) {
      const auto* state = std::get_if<DragSourceRecognitionState>(&recognition.state);
      return state && state->extension == session.drag_drop->source;
    });
    if (source != session.recognitions.end()) {
      const auto& source_state = std::get<DragSourceRecognitionState>(source->state);
      if (source_state.recognizer) {
        CancelDragDrop(session, source_state.recognizer->CurrentEvent());
      }
    }
  }
  if (overlay_owned) {
    runtime_state_.text_->HandleTextSelectionOverlayPointer(cancellation);
  }
  if (raw_target.has_value()) {
    if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, *raw_target)) {
      EmitEvent<ViewEvents::Pointer>(target->event_bindings, cancellation);
    }
  }
}

bool detail::PointerInteraction::BeginPointerChord(PointerSession& session, const PointerEvent& event) {
  session.chorded = true;
  session.focus_pending = false;
  session.pending_focus_identity.reset();
  if (session.quarantined) {
    return false;
  }

  const std::optional<std::size_t> owner = RecognitionOwnerIndex(session);
  if (owner.has_value() && *owner < session.recognitions.size() &&
      std::holds_alternative<PointerInterceptRecognitionState>(session.recognitions[*owner].state)) {
    return true;
  }
  const PointerEvent cancellation = CancellationEvent(event);
  if (owner.has_value()) {
    CancelPointerSession(session, cancellation);
    session.quarantined = true;
    return false;
  }

  EndPointerInteraction(session, InteractionEvent::Type::Cancel, cancellation);
  for (PointerRecognition& recognition : session.recognitions) {
    if (!std::holds_alternative<PointerInterceptRecognitionState>(recognition.state)) {
      CancelPointerRecognition(recognition, cancellation);
    }
  }
  return true;
}

void detail::PointerInteraction::DispatchChordPointerEvent(PointerSession& session, const PointerEvent& event) {
  const std::optional<std::size_t> owner = RecognitionOwnerIndex(session);
  if (owner.has_value()) {
    if (*owner < session.recognitions.size() &&
        std::holds_alternative<PointerInterceptRecognitionState>(session.recognitions[*owner].state)) {
      HUXERUI_DISCARD(UpdatePointerRecognition(session, *owner, event));
    }
    return;
  }

  for (std::size_t index = 0; index < session.recognitions.size(); ++index) {
    if (!session.recognitions[index].active ||
        !std::holds_alternative<PointerInterceptRecognitionState>(session.recognitions[index].state)) {
      continue;
    }
    if (UpdatePointerRecognition(session, index, event) == GestureDecision::Accept) {
      AcceptPointerRecognition(session, index, event);
      break;
    }
  }
  if (session.owner.has_value() || !session.raw_target_started || !session.raw_target_identity.has_value()) {
    return;
  }

  detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, *session.raw_target_identity);
  if (target == nullptr) {
    if (event.type != PointerEventType::Up) {
      CancelPointerTarget(session, event);
    }
    return;
  }
  if (event.type != PointerEventType::Cancel &&
      (event.type != PointerEventType::Up || target->interaction.enabled)) {
    EmitEvent<ViewEvents::Pointer>(target->event_bindings, event);
  }
}

void detail::PointerInteraction::QuarantinePointerSession(std::int64_t pointer_id, const PointerEvent& event) {
  const auto found = pointer_sessions_.find(pointer_id);
  if (found == pointer_sessions_.end() || found->second.quarantined) {
    return;
  }
  found->second.quarantined = true;
  CancelPointerSession(found->second, event);
}

void detail::PointerInteraction::CancelPointerTarget(PointerSession& session, const PointerEvent& event) {
  const std::optional<std::uint64_t> raw_target =
      session.raw_target_started ? session.raw_target_identity : std::nullopt;
  session.raw_target_started = false;
  session.raw_target_identity.reset();
  session.focus_pending = false;
  session.pending_focus_identity.reset();

  const PointerEvent cancellation = CancellationEvent(event);
  EndPointerInteraction(session, InteractionEvent::Type::Cancel, cancellation);
  if (raw_target.has_value()) {
    if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, *raw_target)) {
      EmitEvent<ViewEvents::Pointer>(target->event_bindings, cancellation);
    }
  }
  runtime_state_.owner_.RequestFrame();
}

detail::WindowDrag::WindowDrag(const std::shared_ptr<UiExecutionState>& source, const DragDropSession& drag,
                              const DragSourceCapability& capability, std::shared_ptr<const Environment> environment)
    : source_(source), drag_(drag.drag), payload_type_(drag.payload_type), payload_(drag.payload),
      offer_(capability.offer), preview_(capability.preview), environment_(std::move(environment)),
      grab_offset_(drag.preview_grab_offset),
      can_cross_windows_(capability.scope == DragDropScope::Application &&
                         drag_.device_kind == PointerDeviceKind::Mouse) {}

const TransferItem* detail::WindowDrag::PendingContent(UiWindow& window, std::int64_t pointer_id) {
  if (!window.IsInitialized()) return nullptr;
  const auto& sessions = window.state_->pointer_->pointer_sessions_;
  const auto found = sessions.find(pointer_id);
  if (found == sessions.end() || found->second.quarantined) return nullptr;
  for (const auto& item : found->second.recognitions) {
    const auto* source = std::get_if<DragSourceRecognitionState>(&item.state);
    if (item.active && source) return source->source.offer ? source->source.offer->Content() : nullptr;
  }
  return nullptr;
}

std::shared_ptr<detail::WindowDrag> detail::WindowDrag::Lift(UiWindow& window, std::int64_t pointer_id) {
  if (!window.IsInitialized()) return {};
  auto& state = *window.state_;
  ExecutionGuard guard(state.execution_);
  auto& pointer = *state.pointer_;
  auto found = pointer.pointer_sessions_.find(pointer_id);
  if (found == pointer.pointer_sessions_.end() || found->second.quarantined) return {};
  auto& session = found->second;
  if (!session.owner) {
    // A system long press may precede the movement threshold. Respect an outstanding explicit delay.
    for (std::size_t i = 0; i < session.recognitions.size(); ++i) {
      auto& item = session.recognitions[i];
      auto* source = std::get_if<DragSourceRecognitionState>(&item.state);
      if (!item.active || !source) continue;
      if (!source->source.offer || !source->recognizer ||
          source->recognizer->Deadline().value_or(0) > window.Now()) return {};
      const PointerEvent event{PointerEventType::Move, pointer_id, session.last_position, session.device_kind};
      if (!pointer.AcceptPointerRecognition(session, i, event)) return {};
      break;
    }
  }
  const auto owner = RecognitionOwnerIndex(session);
  if (!owner || !session.drag_drop || session.drag_drop->window_drag) return {};
  const auto& source = std::get<DragSourceRecognitionState>(session.recognitions[*owner].state);
  if (!source.source.offer) return {};
  auto& drag = *session.drag_drop;
  auto transport = std::shared_ptr<WindowDrag>(
      new WindowDrag(state.execution_->ui.lock(), drag, source.source, source.environment));
  transport->lifted_ = true;
  transport->receiver_ = transport->source_;
  transport->position_ = drag.drag.window_position;
  transport->target_ = std::exchange(drag.target, {});
  transport->preview_layer_ = std::exchange(drag.preview_layer, {});
  pointer.incoming_drag_ = transport;
  drag.window_drag = transport;
  return transport;
}

bool detail::WindowDrag::Active() const noexcept {
  const auto source = source_.lock();
  return active_ && !dropped_ && source && source->ui_window && source->ui_window->IsInitialized() &&
         source->ui_window->state_->application_->phase == ApplicationRuntimeState::Phase::Running;
}

bool detail::WindowDrag::Move(UiWindow& window, Point position) {
  try {
    const bool accepted = UpdateReceiver(window, position, true);
    if (accepted) window.RequestFrame();
    return accepted;
  } catch (...) {
    CancelAfterFailure();
    throw;
  }
}

void detail::WindowDrag::Leave(UiWindow& window) {
  const auto receiver = receiver_.lock();
  if (receiver && receiver->ui_window == &window) {
    try {
      ExitReceiver(true);
    } catch (...) {
      CancelAfterFailure();
      throw;
    }
  }
}

bool detail::WindowDrag::Drop(UiWindow& window, Point position) {
  if (!Active() || !window.IsInitialized()) return false;
  ExecutionGuard guard(window.state_->execution_);
  try {
    if (!UpdateReceiver(window, position, false)) return false;
    const auto target = *target_;
    const auto& root = window.state_->mounted_root_;
    if (!root || !target.dispatch.dropped || !FindExtension(*root, target.extension)) return false;
    dropped_ = true;
    ExitReceiver(false);
    Dispatch(window, target, target.dispatch.dropped);
    return true;
  } catch (...) {
    dropped_ = false;
    CancelAfterFailure();
    throw;
  }
}

void detail::WindowDrag::Finish(bool canceled, bool released_outside_application) {
  if (!std::exchange(active_, false)) return;
  cancel_platform_ = {};
  const auto source = source_.lock();
  try {
    ExitReceiver(true);
  } catch (...) {
    if (source && source->ui_window && source->ui_window->IsInitialized()) {
      try { source->ui_window->state_->pointer_->CompleteWindowDrag(*this, true); } catch (...) {}
    }
    throw;
  }
  if (source && source->ui_window && source->ui_window->IsInitialized()) {
    source->ui_window->state_->pointer_->CompleteWindowDrag(*this, canceled && !dropped_, released_outside_application);
  }
}

void detail::WindowDrag::FinishCopy() {
  if (Active() && offer_) {
    dropped_externally_ = true;
    dropped_ = true;
  }
  Finish(false);
}

void detail::WindowDrag::SetPlatformCancel(std::function<void()> cancel) {
  cancel_platform_ = std::move(cancel);
}

bool detail::WindowDrag::UpdateReceiver(UiWindow& window, Point position, bool moved) {
  if (!Active() || !window.IsInitialized() || !std::isfinite(position.x) || !std::isfinite(position.y)) return false;
  const auto source = source_.lock();
  auto& state = *window.state_;
  // A system offer may have started transport even for a window-local source.
  if ((!can_cross_windows_ && source->ui_window != &window) ||
      source->ui_window->state_->application_ != state.application_) return false;
  ExecutionGuard guard(state.execution_);
  const auto receiver = state.execution_->ui.lock();
  if (receiver_.lock() != receiver) {
    ExitReceiver(true);
    if (!Active() || !window.IsInitialized()) return false;
    if (const auto previous = state.pointer_->incoming_drag_.lock(); previous && previous.get() != this) {
      previous->ExitReceiver(true);
      if (!Active() || !window.IsInitialized()) return false;
    }
    receiver_ = receiver;
    state.pointer_->incoming_drag_ = shared_from_this();
    if (preview_) {
      preview_layer_ = InternalAccess::AttachCaptured(
          state.layer_controller_,
          LayerOptions{.level = LayerLevel::Notification, .pointer_policy = LayerPointerPolicy::PassThrough},
          [preview = preview_] {
            return preview().With(Semantics{.descendants = SemanticDescendantPolicy::Exclude, .hidden = true});
          },
          environment_, DragPreviewPlacement(position, grab_offset_)
      );
    }
  }
  position_ = position;
  if (moved && preview_layer_) {
    InternalAccess::UpdatePlacement(state.layer_controller_, *preview_layer_,
                                   DragPreviewPlacement(position, grab_offset_));
  }
  const auto next = window.HitTestPlatformView(position) ? std::nullopt :
      state.pointer_->ResolveDropTarget(payload_type_, payload_.get(), position, source->ui_window != &window);
  if (!Active() || !window.IsInitialized() || receiver_.lock() != receiver) return false;
  if (target_ != next) {
    const auto previous = std::exchange(target_, std::nullopt);
    if (previous) Dispatch(window, *previous, previous->dispatch.exited);
    if (!Active() || !window.IsInitialized() || receiver_.lock() != receiver) return false;
    target_ = next;
    if (next) Dispatch(window, *next, next->dispatch.entered);
  } else if (next && moved) {
    Dispatch(window, *next, next->dispatch.moved);
  }
  return Active() && window.IsInitialized() && receiver_.lock() == receiver && target_.has_value();
}

void detail::WindowDrag::Advance(const FrameInfo& frame) {
  const auto receiver = receiver_.lock();
  if (!receiver || !receiver->ui_window) return;
  auto& window = *receiver->ui_window;
  try {
    if (UpdateReceiver(window, position_, false)) {
      AutoScrollDropTarget(window, window.state_->mounted_root_, target_->extension.node_identity, position_, frame);
    }
  } catch (...) {
    CancelAfterFailure();
    throw;
  }
}

void detail::WindowDrag::Dispatch(UiWindow& window, const ActiveDropTarget& target, DropTargetDispatch::Function fn) {
  const auto& root = window.state_->mounted_root_;
  if (!fn || !root || !FindExtension(*root, target.extension)) return;
  if (const auto* node = FindNode(*root, target.extension.node_identity)) {
    const InteractionOriginScope origin(window.state_->current_interaction_origin_, position_, true);
    DragEvent receiver_drag = drag_;
    receiver_drag.window_position = position_;
    fn(node->event_bindings, payload_.get(), LocalDropEvent(*node, receiver_drag));
  }
}

void detail::WindowDrag::ExitReceiver(bool notify) {
  auto receiver = receiver_.lock();
  receiver_.reset();
  auto target = std::exchange(target_, std::nullopt);
  auto preview = std::exchange(preview_layer_, std::nullopt);
  if (!receiver || !receiver->ui_window) return;
  auto& window = *receiver->ui_window;
  auto& state = *window.state_;
  if (!state.pointer_) return;
  if (state.pointer_->incoming_drag_.lock().get() == this) state.pointer_->incoming_drag_.reset();
  if (preview) state.layer_controller_.Dismiss(*preview);
  if (notify && target && window.IsInitialized()) {
    ExecutionGuard guard(state.execution_);
    Dispatch(window, *target, target->dispatch.exited);
  }
}

void detail::WindowDrag::Cancel() noexcept {
  if (!std::exchange(active_, false)) return;
  auto cancel = std::exchange(cancel_platform_, {});
  try { ExitReceiver(true); } catch (...) {}
  if (cancel && !dropped_) cancel();
}

void detail::WindowDrag::CancelAfterFailure() noexcept {
  const auto source = source_.lock();
  Cancel();
  if (source && source->ui_window && source->ui_window->IsInitialized()) {
    try { source->ui_window->state_->pointer_->CompleteWindowDrag(*this, true); } catch (...) {}
  }
}

std::optional<ActiveDropTarget> detail::PointerInteraction::ResolveDropTarget(
    std::type_index type, const void* payload, Point window_position, bool cross_window
) const {
  std::vector<detail::MountedNode*> route;
  const bool has_route =
      runtime_state_.mounted_root_ && BuildPointerRoute(*runtime_state_.mounted_root_, window_position, route);
  if (!has_route) {
    return std::nullopt;
  }
  for (auto node = route.rbegin(); node != route.rend(); ++node) {
    if (!(*node)->interaction.enabled) {
      continue;
    }
    for (std::size_t index = (*node)->extensions.size(); index > 0; --index) {
      NodeExtensionEntry& entry = (*node)->extensions[index - 1];
      if (!entry.extension) {
        continue;
      }
      const DropTargetCapability* capability = InternalAccess::GetDropTargetCapability(*entry.extension);
      if (!capability || capability->payload_type != type ||
          (cross_window && capability->scope != DragDropScope::Application) ||
          !capability->accepts || !capability->accepts(payload)) {
        continue;
      }
      return ActiveDropTarget{
          NodeExtensionHandle{(*node)->identity, index - 1, entry.descriptor},
          capability->dispatch,
      };
    }
  }
  return std::nullopt;
}

void detail::PointerInteraction::BeginDragDrop(PointerSession& session, DragSourceRecognitionState& recognition) {
  const DragEvent drag = recognition.recognizer->CurrentEvent();
  session.drag_drop = DragDropSession{
      .source = recognition.extension,
      .payload_type = recognition.source.payload_type,
      .payload = recognition.source.payload,
      .drag = drag,
  };
  DragDropSession& drag_drop = *session.drag_drop;
  std::shared_ptr<const Environment> preview_environment;
  if (recognition.source.preview) {
    const std::function<View()> preview = recognition.source.preview;
    detail::MountedNode* source = FindNode(*runtime_state_.mounted_root_, recognition.extension.node_identity);
    const Point transformed_origin = recognition.frozen_node_to_window.Apply({});
    const Point transformed_grab = recognition.frozen_node_to_window.Apply(drag.origin);
    drag_drop.preview_grab_offset = transformed_grab - transformed_origin;
    preview_environment = recognition.environment ? recognition.environment :
        (source ? source->environment : runtime_state_.root_environment_);
    drag_drop.preview_layer = InternalAccess::AttachCaptured(
        runtime_state_.layer_controller_,
        LayerOptions{.level = LayerLevel::Notification, .pointer_policy = LayerPointerPolicy::PassThrough},
        [preview] {
          return preview().With(Semantics{
              .descendants = SemanticDescendantPolicy::Exclude,
              .hidden = true,
          });
        },
        preview_environment,
        DragPreviewPlacement(drag.window_position, drag_drop.preview_grab_offset)
    );
  }
  const bool cross_window = recognition.source.scope == DragDropScope::Application &&
                            drag.device_kind == PointerDeviceKind::Mouse;
  const bool use_host = (cross_window || recognition.source.offer) &&
                        session.initiating_button == PointerButton::Primary &&
                        session.pressed_buttons == PointerButton::Primary;
  if (!use_host) {
    drag_drop.target = ResolveDropTarget(drag_drop.payload_type, drag_drop.payload.get(), drag.window_position);
  }
  const auto transport = use_host ? std::shared_ptr<WindowDrag>(
      new WindowDrag(runtime_state_.execution_->ui.lock(), drag_drop, recognition.source,
                     std::move(preview_environment))) : nullptr;

  if (detail::MountedNode* source = FindNode(*runtime_state_.mounted_root_, recognition.extension.node_identity)) {
    EmitEvent<DragSourceEvents::Started>(source->event_bindings, drag);
  }
  auto current = pointer_sessions_.find(drag.pointer_id);
  if (current == pointer_sessions_.end() || &current->second != &session ||
      !current->second.drag_drop || !runtime_state_.owner_.IsInitialized()) {
    return;
  }
  auto& active_drag = *current->second.drag_drop;
  if (transport) {
    active_drag.window_drag = transport;
    if (runtime_state_.owner_.BeginApplicationDrag(transport)) {
      if (auto preview = std::exchange(active_drag.preview_layer, std::nullopt)) {
        runtime_state_.layer_controller_.Dismiss(*preview);
      }
      ClearHover();
      UpdatePointerCursor(std::nullopt);
      return;
    }
    active_drag.window_drag.reset();
    active_drag.target = ResolveDropTarget(active_drag.payload_type, active_drag.payload.get(), drag.window_position);
  }
  if (!active_drag.target) {
    return;
  }
  active_drag.target_entered = true;
  const ActiveDropTarget active = *active_drag.target;
  const NodeExtensionHandle target_handle = active.extension;
  NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, target_handle);
  detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, target_handle.node_identity);
  if (target && extension && active.dispatch.entered) {
    active.dispatch.entered(
        target->event_bindings, active_drag.payload.get(), LocalDropEvent(*target, drag)
    );
  }
  runtime_state_.owner_.RequestFrame();
}

void detail::PointerInteraction::UpdateDragDrop(PointerSession& session, const DragEvent& drag) {
  if (!session.drag_drop.has_value()) {
    return;
  }
  DragDropSession& drag_drop = *session.drag_drop;
  drag_drop.drag = drag;
  if (drag_drop.preview_layer.has_value()) {
    InternalAccess::UpdatePlacement(
        runtime_state_.layer_controller_,
        *drag_drop.preview_layer,
        DragPreviewPlacement(drag.window_position, drag_drop.preview_grab_offset)
    );
  }

  if (detail::MountedNode* source = FindNode(*runtime_state_.mounted_root_, drag_drop.source.node_identity)) {
    EmitEvent<DragSourceEvents::Changed>(source->event_bindings, drag);
  }
  if (!session.drag_drop.has_value()) {
    return;
  }

  UpdateDropTarget(session, drag, true);
  if (session.drag_drop.has_value() && session.drag_drop->target.has_value()) {
    runtime_state_.owner_.RequestFrame();
  }
}

void detail::PointerInteraction::UpdateDropTarget(PointerSession& session, const DragEvent& drag, bool emit_moved) {
  if (!session.drag_drop.has_value()) {
    return;
  }
  const std::optional<ActiveDropTarget> previous =
      session.drag_drop->target_entered ? session.drag_drop->target : std::nullopt;
  const auto next = ResolveDropTarget(session.drag_drop->payload_type, session.drag_drop->payload.get(),
                                     drag.window_position);
  const std::shared_ptr<const void> payload = session.drag_drop->payload;
  session.drag_drop->target = next;
  session.drag_drop->target_entered = false;
  const auto dispatch = [&](const ActiveDropTarget& active, DropTargetDispatch::Function function) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, active.extension);
    detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, active.extension.node_identity);
    if (target && extension && function) {
      function(target->event_bindings, payload.get(), LocalDropEvent(*target, drag));
    }
  };
  if (previous == next) {
    if (next.has_value()) {
      session.drag_drop->target_entered = true;
    }
    if (emit_moved && next.has_value()) {
      dispatch(*next, next->dispatch.moved);
    }
    return;
  }
  if (previous.has_value()) {
    dispatch(*previous, previous->dispatch.exited);
  }
  if (next.has_value() && session.drag_drop.has_value()) {
    session.drag_drop->target_entered = true;
    dispatch(*next, next->dispatch.entered);
  }
}

void detail::PointerInteraction::AdvanceDragDrop(const FrameInfo& frame) {
  if (const auto drag = incoming_drag_.lock()) drag->Advance(frame);
  std::vector<std::int64_t> pointer_ids;
  pointer_ids.reserve(pointer_sessions_.size());
  for (const auto& [pointer_id, session] : pointer_sessions_) {
    if (!session.quarantined && session.drag_drop && !session.drag_drop->window_drag) {
      pointer_ids.push_back(pointer_id);
    }
  }
  for (const std::int64_t pointer_id : pointer_ids) {
    try {
      AdvanceDragDropSession(pointer_id, frame);
    } catch (...) {
      const auto active = pointer_sessions_.find(pointer_id);
      if (active != pointer_sessions_.end() && !active->second.quarantined) {
        active->second.quarantined = true;
        try {
          CancelPointerSession(
              active->second,
              PointerEvent{
                  PointerEventType::Cancel,
                  pointer_id,
                  active->second.last_position,
                  active->second.device_kind,
              }
          );
        } catch (...) {
        }
      }
      throw;
    }
  }
}

void detail::PointerInteraction::AdvanceDragDropSession(std::int64_t pointer_id, const FrameInfo& frame) {
  auto found = pointer_sessions_.find(pointer_id);
  if (found == pointer_sessions_.end()) {
    return;
  }
  PointerSession& session = found->second;
  if (session.quarantined || !session.drag_drop || session.drag_drop->window_drag) {
    return;
  }
  const DragEvent drag = session.drag_drop->drag;
  UpdateDropTarget(session, drag, false);
  found = pointer_sessions_.find(pointer_id);
  if (found == pointer_sessions_.end() || found->second.quarantined ||
      !found->second.drag_drop.has_value() || !found->second.drag_drop->target.has_value()) {
    return;
  }
  const DragDropSession& drag_drop = *found->second.drag_drop;
  AutoScrollDropTarget(
      runtime_state_.owner_, runtime_state_.mounted_root_, drag_drop.target->extension.node_identity,
      drag_drop.drag.window_position, frame
  );
}

void detail::AutoScrollDropTarget(
    UiWindow& ui_window, const std::unique_ptr<MountedNode>& root, std::uint64_t target_identity,
    Point window_position, const FrameInfo& frame
) {
  constexpr float edge_extent = 32.0F;
  constexpr float maximum_speed = 640.0F;
  std::vector<detail::MountedNode*> route;
  const bool has_route = root && BuildPointerRoute(*root, window_position, route);
  if (!has_route) {
    return;
  }
  const auto target = std::ranges::find(route, target_identity, &detail::MountedNode::identity);
  if (target == route.end()) {
    return;
  }
  for (auto candidate = std::make_reverse_iterator(target + 1); candidate != route.rend(); ++candidate) {
    auto* node = *candidate;
    if (!node->interaction.enabled || !IsScrollContainer(*node) || !AllowsScrollSource(*node, ScrollSource::DragDrop)) {
      continue;
    }
    const auto local = node->WindowToLocal(window_position);
    if (!local) {
      continue;
    }
    const Rect viewport = ScrollViewport(*node);
    bool consumed_delta = false;
    for (Axis axis : node->scroll_state->Axes()) {
      const float position = axis == Axis::Vertical ? local->y : local->x;
      const float start = axis == Axis::Vertical ? viewport.y : viewport.x;
      const float extent = axis == Axis::Vertical ? viewport.height : viewport.width;
      const float end = start + extent;
      const float edge = std::min(edge_extent, extent * 0.5F);
      if (edge <= 0.0F) {
        continue;
      }
      float intensity = 0.0F;
      if (position < start + edge) {
        intensity = -std::clamp((start + edge - position) / edge, 0.0F, 1.0F);
      } else if (position > end - edge) {
        intensity = std::clamp((position - (end - edge)) / edge, 0.0F, 1.0F);
      }
      if (!CanScrollNode(*node, axis, intensity)) {
        continue;
      }
      if (frame.delta_time <= 0.0) {
        InternalAccess::RequestFrame(ui_window);
        return;
      }
      const float delta = intensity * maximum_speed * static_cast<float>(frame.delta_time);
      const float consumed = ScrollNodeBy(*node, axis, delta, ScrollSource::DragDrop);
      if (consumed != 0.0F) {
        InternalAccess::RequestFrame(ui_window);
      }
      consumed_delta |= std::abs(consumed - delta) < 0.001F;
    }
    if (consumed_delta) {
      return;
    }
  }
}

void detail::PointerInteraction::FinishDragDrop(PointerSession& session, const DragEvent& drag) {
  if (!session.drag_drop.has_value()) {
    return;
  }
  const std::optional<ActiveDropTarget> previous =
      session.drag_drop->target_entered ? session.drag_drop->target : std::nullopt;
  const auto target = ResolveDropTarget(session.drag_drop->payload_type, session.drag_drop->payload.get(),
                                       drag.window_position);
  DragDropSession completed = std::move(*session.drag_drop);
  completed.target = target;
  session.drag_drop.reset();
  if (completed.preview_layer.has_value()) {
    runtime_state_.layer_controller_.Dismiss(*completed.preview_layer);
  }

  const auto dispatch = [&](const ActiveDropTarget& active, DropTargetDispatch::Function function) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, active.extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, active.extension.node_identity);
    if (node && extension && function) {
      function(node->event_bindings, completed.payload.get(), LocalDropEvent(*node, drag));
    }
  };
  if (previous != target && previous.has_value()) {
    dispatch(*previous, previous->dispatch.exited);
  }
  if (previous != target && target.has_value()) {
    dispatch(*target, target->dispatch.entered);
  }

  bool dropped = false;
  if (completed.target.has_value()) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, completed.target->extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, completed.target->extension.node_identity);
    if (node && extension && completed.target->dispatch.dropped) {
      dropped = true;
      completed.target->dispatch.dropped(
          node->event_bindings, completed.payload.get(), LocalDropEvent(*node, drag)
      );
    }
  }
  if (detail::MountedNode* source = FindNode(*runtime_state_.mounted_root_, completed.source.node_identity)) {
    EmitEvent<DragSourceEvents::Ended>(source->event_bindings, DragDropResult{drag, dropped});
  }
}

void detail::PointerInteraction::CancelDragDrop(PointerSession& session, const DragEvent& drag) {
  if (!session.drag_drop.has_value()) {
    return;
  }
  DragDropSession canceled = std::move(*session.drag_drop);
  session.drag_drop.reset();
  if (canceled.window_drag) {
    const bool dropped = canceled.window_drag->dropped_;
    canceled.window_drag->Cancel();
    if (dropped) {
      if (auto* source = runtime_state_.mounted_root_ ?
              FindNode(*runtime_state_.mounted_root_, canceled.source.node_identity) : nullptr;
          source && FindExtension(*runtime_state_.mounted_root_, canceled.source)) {
        EmitEvent<DragSourceEvents::Ended>(source->event_bindings, DragDropResult{
            canceled.drag, true, false, canceled.window_drag->dropped_externally_,
        });
      }
      return;
    }
  }
  if (canceled.preview_layer.has_value()) {
    runtime_state_.layer_controller_.Dismiss(*canceled.preview_layer);
  }
  if (canceled.target.has_value() && canceled.target_entered) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, canceled.target->extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, canceled.target->extension.node_identity);
    if (node && extension && canceled.target->dispatch.exited) {
      canceled.target->dispatch.exited(
          node->event_bindings, canceled.payload.get(), LocalDropEvent(*node, drag)
      );
    }
  }
  if (auto* source = runtime_state_.mounted_root_ ?
          FindNode(*runtime_state_.mounted_root_, canceled.source.node_identity) : nullptr) {
    EmitEvent<DragSourceEvents::Canceled>(source->event_bindings, drag);
  }
}

void detail::PointerInteraction::CompleteWindowDrag(const WindowDrag& drag, bool canceled,
                                                   bool released_outside_application) {
  ExecutionGuard guard(runtime_state_.execution_);
  const auto found = pointer_sessions_.find(drag.drag_.pointer_id);
  if (found == pointer_sessions_.end() || !found->second.drag_drop ||
      found->second.drag_drop->window_drag.get() != &drag) return;
  const auto source = found->second.drag_drop->source;
  pointer_sessions_.erase(found);
  if (!runtime_state_.mounted_root_) return;
  if (const auto* node = FindNode(*runtime_state_.mounted_root_, source.node_identity)) {
    if (!FindExtension(*runtime_state_.mounted_root_, source)) return;
    const InteractionOriginScope origin(runtime_state_.current_interaction_origin_, drag.drag_.window_position, true);
    if (canceled) {
      EmitEvent<DragSourceEvents::Canceled>(node->event_bindings, drag.drag_);
    } else {
      EmitEvent<DragSourceEvents::Ended>(node->event_bindings, DragDropResult{
        drag.drag_, drag.dropped_, released_outside_application && !drag.dropped_, drag.dropped_externally_,
      });
    }
  }
}

void detail::PointerInteraction::CancelPointerRecognition(PointerRecognition& recognition, const PointerEvent& event) {
  if (!recognition.active) {
    return;
  }
  recognition.active = false;
  const PointerEvent cancellation = CancellationEvent(event);
  const double timestamp = runtime_state_.owner_.Now();
  const auto cancel_gesture = [&](GestureRecognitionState& retained) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, retained.extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, retained.extension.node_identity);
    if (extension && node && retained.recognizer) {
      retained.recognizer->Canceled(*node, *extension, GestureInput(retained, cancellation, timestamp));
    }
  };
  if (auto* extension_state = std::get_if<ExtensionRecognitionState>(&recognition.state)) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, extension_state->extension);
    detail::MountedNode* node =
        FindNode(*runtime_state_.mounted_root_, extension_state->extension.node_identity);
    if (extension && node) {
      extension->OnPointer(*node, LocalPointerEvent(*node, cancellation));
      runtime_state_.owner_.RequestFrame();
    }
  } else if (auto* scroll_state = std::get_if<ScrollRecognitionState>(&recognition.state)) {
    for (Axis axis : ScrollAxes(scroll_state->axis, scroll_state->both_axes)) {
      FinishDragScroll(*scroll_state, axis, ScrollPhase::Cancel);
    }
  } else if (auto* tap_state = std::get_if<TapRecognitionState>(&recognition.state)) {
    for (GestureRecognitionState& consumer : tap_state->consumers) {
      cancel_gesture(consumer);
    }
  } else if (auto* gesture_state = std::get_if<GestureRecognitionState>(&recognition.state)) {
    cancel_gesture(*gesture_state);
  } else if (auto* source_state = std::get_if<DragSourceRecognitionState>(&recognition.state)) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, source_state->extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, source_state->extension.node_identity);
    if (extension && node && source_state->recognizer) {
      source_state->recognizer->Canceled(*node, *extension, GestureInput(*source_state, cancellation, timestamp));
    }
  } else if (auto* intercept_state = std::get_if<PointerInterceptRecognitionState>(&recognition.state)) {
    if (detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, intercept_state->node_identity);
        node && node->interaction.enabled && HasEventBinding<ViewEvents::PointerIntercept>(node->event_bindings)) {
      HUXERUI_DISCARD(EmitEvent<ViewEvents::PointerIntercept>(node->event_bindings, cancellation));
    }
  } else if (auto* selection = std::get_if<TextSelectionRecognitionState>(&recognition.state)) {
    selection->recognizer.reset();
  }
}

bool detail::PointerInteraction::AcceptSharedGestureRecognition(
    const std::shared_ptr<GestureRecognizer>& recognizer, std::size_t index, const PointerEvent& event,
    std::optional<double> timestamp
) {
  struct SharedRecognition {
    std::int64_t pointer_id = 0;
    std::size_t index = 0;
    bool newly_owned = false;
  };
  std::vector<SharedRecognition> shared;
  for (const auto& [pointer_id, pointer_session] : pointer_sessions_) {
    if (const std::optional<std::size_t> owner = RecognitionOwnerIndex(pointer_session)) {
      if (*owner >= pointer_session.recognitions.size()) {
        continue;
      }
      const auto* gesture =
          std::get_if<GestureRecognitionState>(&pointer_session.recognitions[*owner].state);
      if (gesture && gesture->recognizer == recognizer) {
        shared.push_back({pointer_id, *owner, false});
      }
      continue;
    }
    for (std::size_t recognition_index = 0; recognition_index < pointer_session.recognitions.size();
         ++recognition_index) {
      const PointerRecognition& recognition = pointer_session.recognitions[recognition_index];
      const auto* gesture = std::get_if<GestureRecognitionState>(&recognition.state);
      if (recognition.active && gesture && gesture->recognizer == recognizer) {
        shared.push_back({pointer_id, recognition_index, true});
        break;
      }
    }
  }

  if (shared.size() <= 1) {
    return false;
  }

  std::ranges::sort(shared, {}, &SharedRecognition::pointer_id);
  // Commit every PointerSession owner before cancellation callbacks can observe or invalidate the mounted tree.
  for (const SharedRecognition& participant : shared) {
    const auto found = pointer_sessions_.find(participant.pointer_id);
    if (found != pointer_sessions_.end() && participant.newly_owned &&
        participant.index < found->second.recognitions.size()) {
      found->second.owner = participant.index;
      found->second.recognitions[participant.index].active = true;
    }
  }

  try {
    for (const SharedRecognition& participant : shared) {
      if (!participant.newly_owned) {
        continue;
      }
      const auto found = pointer_sessions_.find(participant.pointer_id);
      if (found == pointer_sessions_.end() || participant.index >= found->second.recognitions.size()) {
        continue;
      }
      const PointerEvent cancellation{
          PointerEventType::Cancel,
          participant.pointer_id,
          found->second.last_position,
          found->second.device_kind,
      };
      CancelPointerTarget(found->second, cancellation);
      for (std::size_t other_index = 0; other_index < found->second.recognitions.size(); ++other_index) {
        if (other_index != participant.index) {
          CancelPointerRecognition(found->second.recognitions[other_index], cancellation);
        }
      }
    }

    const auto current = pointer_sessions_.find(event.pointer_id);
    if (current == pointer_sessions_.end() || index >= current->second.recognitions.size() ||
        RecognitionOwnerIndex(current->second) != std::optional{index}) {
      return true;
    }
    auto* gesture = std::get_if<GestureRecognitionState>(&current->second.recognitions[index].state);
    if (!gesture || gesture->recognizer != recognizer) {
      return true;
    }
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, gesture->extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, gesture->extension.node_identity);
    if (extension && node) {
      gesture->recognizer->Accepted(*node, *extension,
                                    GestureInput(*gesture, event, timestamp.value_or(runtime_state_.owner_.Now())));
    }
  } catch (...) {
    for (const SharedRecognition& participant : shared) {
      const auto found = pointer_sessions_.find(participant.pointer_id);
      if (found == pointer_sessions_.end() || found->second.quarantined) {
        continue;
      }
      found->second.quarantined = true;
      try {
        const PointerEvent cancellation{
            PointerEventType::Cancel,
            participant.pointer_id,
            found->second.last_position,
            found->second.device_kind,
        };
        CancelPointerSession(found->second, cancellation);
      } catch (...) {
      }
    }
    throw;
  }
  return true;
}

bool detail::PointerInteraction::AcceptPointerRecognition(
    PointerSession& session, std::size_t index, const PointerEvent& event, std::optional<double> timestamp
) {
  if (session.quarantined || session.owner.has_value() || index >= session.recognitions.size()) {
    return false;
  }

  if (const auto* selected = std::get_if<GestureRecognitionState>(&session.recognitions[index].state);
      selected && selected->recognizer &&
      AcceptSharedGestureRecognition(selected->recognizer, index, event, timestamp)) {
    const auto current = pointer_sessions_.find(event.pointer_id);
    return current != pointer_sessions_.end() && !current->second.quarantined &&
           RecognitionOwnerIndex(current->second) == index;
  }

  const auto* selection = std::get_if<TextSelectionRecognitionState>(&session.recognitions[index].state);
  const std::shared_ptr<GestureRecognizer> selection_recognizer = selection ? selection->recognizer : nullptr;
  if (selection) {
    const MountedNode* owner =
        runtime_state_.mounted_root_ && runtime_state_.focused_node_identity_
            ? FindTextSelectionOwner(*runtime_state_.mounted_root_, *runtime_state_.focused_node_identity_)
            : nullptr;
    if (!selection_recognizer || !owner || owner->identity != selection->node_identity) {
      return false;
    }
  }

  session.owner = index;
  session.recognitions[index].active = true;
  const auto still_owned = [&] {
    const auto current = pointer_sessions_.find(event.pointer_id);
    if (current == pointer_sessions_.end() || &current->second != &session || current->second.quarantined ||
        RecognitionOwnerIndex(current->second) != index || index >= current->second.recognitions.size() ||
        !current->second.recognitions[index].active) {
      return false;
    }
    const auto* current_selection =
        std::get_if<TextSelectionRecognitionState>(&current->second.recognitions[index].state);
    return !selection_recognizer || (current_selection && current_selection->recognizer == selection_recognizer);
  };
  const bool tap = std::holds_alternative<TapRecognitionState>(session.recognitions[index].state) ||
                   std::holds_alternative<ContextMenuRecognitionState>(session.recognitions[index].state);
  const bool immediate_extension = event.type == PointerEventType::Down &&
                                   std::holds_alternative<ExtensionRecognitionState>(session.recognitions[index].state);
  if (!tap) {
    if (immediate_extension) {
      session.raw_target_identity.reset();
      session.raw_target_started = false;
      EndPointerInteraction(session, InteractionEvent::Type::Cancel, event);
    } else {
      CancelPointerTarget(session, event);
    }
    if (!still_owned()) {
      return false;
    }
  }
  const PointerEvent cancellation = CancellationEvent(event);
  for (std::size_t other_index = 0; other_index < session.recognitions.size(); ++other_index) {
    if (other_index != index) {
      CancelPointerRecognition(session.recognitions[other_index], cancellation);
      if (!still_owned()) {
        return false;
      }
    }
  }
  if (const auto* extension = std::get_if<ExtensionRecognitionState>(&session.recognitions[index].state);
      extension && event.type == PointerEventType::Down && !session.interaction.has_value()) {
    BeginPointerInteraction(session, extension->extension.node_identity, event);
    if (!still_owned()) {
      return false;
    }
  }
  if (auto* gesture = std::get_if<GestureRecognitionState>(&session.recognitions[index].state)) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, gesture->extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, gesture->extension.node_identity);
    if (extension && node && gesture->recognizer) {
      gesture->recognizer->Accepted(*node, *extension,
                                    GestureInput(*gesture, event, timestamp.value_or(runtime_state_.owner_.Now())));
    }
  } else if (auto* source = std::get_if<DragSourceRecognitionState>(&session.recognitions[index].state)) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, source->extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, source->extension.node_identity);
    if (extension && node && source->recognizer) {
      source->recognizer->Accepted(*node, *extension,
                                   GestureInput(*source, event, timestamp.value_or(runtime_state_.owner_.Now())));
      BeginDragDrop(session, *source);
    }
  } else if (const auto* accepted = std::get_if<TextSelectionRecognitionState>(&session.recognitions[index].state)) {
    runtime_state_.text_->SelectTextWord(accepted->node_identity, event.position, event.type != PointerEventType::Down);
  }
  return still_owned();
}

GestureDecision detail::PointerInteraction::UpdatePointerRecognition(
    PointerSession& session, std::size_t index, const PointerEvent& event
) {
  if (index >= session.recognitions.size()) {
    return GestureDecision::Reject;
  }
  PointerRecognition& recognition = session.recognitions[index];
  if (auto* intercept_state = std::get_if<PointerInterceptRecognitionState>(&recognition.state)) {
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, intercept_state->node_identity);
    if (!node || !node->interaction.enabled ||
        !HasEventBinding<ViewEvents::PointerIntercept>(node->event_bindings)) {
      return GestureDecision::Reject;
    }
    recognition.active = true;
    const std::optional<bool> intercept = EmitEvent<ViewEvents::PointerIntercept>(node->event_bindings, event);
    if (RecognitionOwnerIndex(session) == std::optional{index}) {
      return event.type == PointerEventType::Up || event.type == PointerEventType::Cancel
                 ? GestureDecision::Reject
                 : GestureDecision::Continue;
    }
    if (event.type == PointerEventType::Cancel) {
      return GestureDecision::Reject;
    }
    if (intercept.value_or(false)) {
      return GestureDecision::Accept;
    }
    return event.type == PointerEventType::Up ? GestureDecision::Reject : GestureDecision::Continue;
  }
  if (auto* context_menu = std::get_if<ContextMenuRecognitionState>(&recognition.state)) {
    recognition.active = true;
    if (event.type != PointerEventType::Up) {
      return event.type == PointerEventType::Cancel ? GestureDecision::Reject : GestureDecision::Continue;
    }
    std::vector<detail::MountedNode*> route;
    if (!BuildContextMenuRoute(*runtime_state_.mounted_root_, event.position, route)) {
      return GestureDecision::Reject;
    }
    const auto target = std::ranges::find(route, context_menu->node_identity, &detail::MountedNode::identity);
    return target != route.end() && (*target)->interaction.enabled &&
                   HasEventBinding<ViewEvents::ContextMenuRequested>((*target)->event_bindings)
               ? GestureDecision::Accept
               : GestureDecision::Reject;
  }
  if (auto* extension_state = std::get_if<ExtensionRecognitionState>(&recognition.state)) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, extension_state->extension);
    detail::MountedNode* node =
        FindNode(*runtime_state_.mounted_root_, extension_state->extension.node_identity);
    if (!extension || !node || !node->interaction.enabled) {
      return GestureDecision::Reject;
    }
    recognition.active = true;
    const NodeExtension::PointerResult result = extension->OnPointer(*node, LocalPointerEvent(*node, event));
    if (result != NodeExtension::PointerResult::Ignored) {
      runtime_state_.owner_.RequestFrame();
    }
    if (event.type == PointerEventType::Down) {
      if (result == NodeExtension::PointerResult::Capture || result == NodeExtension::PointerResult::Handled ||
          result == NodeExtension::PointerResult::CancelTarget) {
        return GestureDecision::Accept;
      }
      return result == NodeExtension::PointerResult::Observe ? GestureDecision::Continue : GestureDecision::Reject;
    }
    if (result == NodeExtension::PointerResult::CancelTarget) {
      return GestureDecision::Accept;
    }
    return event.type == PointerEventType::Cancel || event.type == PointerEventType::Up
               ? GestureDecision::Reject
               : GestureDecision::Continue;
  }
  if (auto* gesture_state = std::get_if<GestureRecognitionState>(&recognition.state)) {
    GestureRecognitionState& retained = *gesture_state;
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, retained.extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, retained.extension.node_identity);
    if (!extension || !node || !node->interaction.enabled || !retained.recognizer) {
      return GestureDecision::Reject;
    }
    recognition.active = true;
    const GestureRecognizerInput input = GestureInput(retained, event, runtime_state_.owner_.Now());
    if (RecognitionOwnerIndex(session) == std::optional{index}) {
      retained.recognizer->UpdateAccepted(*node, *extension, input);
      return event.type == PointerEventType::Up || event.type == PointerEventType::Cancel
                 ? GestureDecision::Reject
                 : GestureDecision::Continue;
    }
    return retained.recognizer->Update(input);
  }
  if (auto* source_state = std::get_if<DragSourceRecognitionState>(&recognition.state)) {
    DragSourceRecognitionState& retained = *source_state;
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, retained.extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, retained.extension.node_identity);
    if (!extension || !node || !node->interaction.enabled || !retained.recognizer) {
      return GestureDecision::Reject;
    }
    recognition.active = true;
    const GestureRecognizerInput input = GestureInput(retained, event, runtime_state_.owner_.Now());
    if (RecognitionOwnerIndex(session) == std::optional{index}) {
      retained.recognizer->UpdateAccepted(*node, *extension, input);
      if (event.type == PointerEventType::Move) {
        UpdateDragDrop(session, retained.recognizer->CurrentEvent());
      } else if (event.type == PointerEventType::Up) {
        FinishDragDrop(session, retained.recognizer->CurrentEvent());
      }
      return event.type == PointerEventType::Up || event.type == PointerEventType::Cancel
                 ? GestureDecision::Reject
                 : GestureDecision::Continue;
    }
    return retained.recognizer->Update(input);
  }
  if (auto* scroll_state = std::get_if<ScrollRecognitionState>(&recognition.state)) {
    recognition.active = true;
    if (event.type != PointerEventType::Move) {
      return event.type == PointerEventType::Up || event.type == PointerEventType::Cancel
                 ? GestureDecision::Reject
                 : GestureDecision::Continue;
    }
    const float distance_x = event.position.x - session.down_position.x;
    const float distance_y = event.position.y - session.down_position.y;
    if (std::max(std::abs(distance_x), std::abs(distance_y)) < detail::touch_gesture_slop) {
      return GestureDecision::Continue;
    }
    const Axis dominant_axis = std::abs(distance_y) >= std::abs(distance_x) ? Axis::Vertical : Axis::Horizontal;
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, scroll_state->node_identity);
    if (!node || !node->interaction.enabled) {
      return GestureDecision::Continue;
    }
    for (Axis axis : ScrollAxes(scroll_state->axis, scroll_state->both_axes)) {
      const float delta = PointerDelta(session.down_position, event.position, axis);
      if ((!scroll_state->both_axes && axis != dominant_axis) || std::abs(delta) < detail::touch_gesture_slop) {
        continue;
      }
      if (CanScrollNode(*node, axis, delta) ||
          (session.device_kind == PointerDeviceKind::Touch && CanOverscrollNode(*node, axis, delta))) {
        return GestureDecision::Accept;
      }
    }
    return GestureDecision::Continue;
  }
  if (auto* tap_state = std::get_if<TapRecognitionState>(&recognition.state)) {
    recognition.active = true;
    std::erase_if(tap_state->consumers, [&](const GestureRecognitionState& consumer) {
      return consumer.recognizer->Update(GestureInput(consumer, event, runtime_state_.owner_.Now())) ==
             GestureDecision::Reject;
    });
    if (event.type != PointerEventType::Up) {
      return event.type == PointerEventType::Cancel ? GestureDecision::Reject : GestureDecision::Continue;
    }

    std::vector<detail::MountedNode*> route;
    const bool has_route = BuildPointerPressRoute(*runtime_state_.mounted_root_, event.position, route);
    if (tap_state->activates) {
      const auto released = std::find_if(route.rbegin(), route.rend(), [](const MountedNode* node) {
        return HandlesPointerEvents(*node);
      });
      tap_state->activates = released != route.rend() && (*released)->interaction.enabled &&
                             (*released)->identity == tap_state->node_identity;
    }
    const auto owner = has_route
                           ? std::ranges::find_if(route, [&](const detail::MountedNode* node) {
                               return node->identity == tap_state->node_identity;
                             })
                           : route.end();
    std::erase_if(tap_state->consumers, [&](const GestureRecognitionState& consumer) {
      NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, consumer.extension);
      detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, consumer.extension.node_identity);
      const bool remains_on_route = owner != route.end() && *owner == node;
      const auto local_position = remains_on_route ? node->WindowToLocal(event.position) : std::nullopt;
      const bool valid = remains_on_route && node->interaction.enabled && extension &&
                         local_position.has_value() && extension->HitTest(**owner, *local_position);
      if (!valid && extension && node && consumer.recognizer) {
        const PointerEvent cancellation = CancellationEvent(event);
        consumer.recognizer->Canceled(*node, *extension,
                                      GestureInput(consumer, cancellation, runtime_state_.owner_.Now()));
      }
      return !valid;
    });
    return tap_state->activates || !tap_state->consumers.empty() ? GestureDecision::Accept
                                                                 : GestureDecision::Reject;
  }
  recognition.active = true;
  return event.type == PointerEventType::Cancel ? GestureDecision::Reject : GestureDecision::Continue;
}

void detail::PointerInteraction::PublishTap(TapRecognitionState& tap, const PointerEvent& event) {
  const double timestamp = runtime_state_.owner_.Now();
  for (GestureRecognitionState& consumer : tap.consumers) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, consumer.extension);
    detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, consumer.extension.node_identity);
    if (extension && node && consumer.recognizer) {
      consumer.recognizer->TapAccepted(*node, *extension, GestureInput(consumer, event, timestamp));
    }
  }
  if (tap.activates) {
    if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, tap.node_identity);
        target && target->interaction.enabled) {
      ActivateNode(*target);
    }
  }
}

void detail::PointerInteraction::PublishContextMenu(
    ContextMenuRecognitionState& context_menu, const PointerEvent& event
) {
  if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, context_menu.node_identity);
      target && target->interaction.enabled) {
    EmitEvent<ViewEvents::ContextMenuRequested>(target->event_bindings, event.position);
  }
}

void detail::PointerInteraction::AdvancePointerRecognition(double timestamp) {
  struct RecognitionDeadline {
    double deadline = 0.0;
    std::int64_t pointer_id = 0;
    std::size_t recognition_index = 0;
  };

  while (true) {
    std::optional<RecognitionDeadline> due;
    std::optional<double> next_deadline;
    for (const auto& [pointer_id, session] : pointer_sessions_) {
      if (session.quarantined || session.owner.has_value()) {
        continue;
      }
      for (std::size_t index = 0; index < session.recognitions.size(); ++index) {
        const PointerRecognition& recognition = session.recognitions[index];
        const GestureRecognizer* recognizer = nullptr;
        if (const auto* gesture = std::get_if<GestureRecognitionState>(&recognition.state)) {
          recognizer = gesture->recognizer.get();
        } else if (const auto* source = std::get_if<DragSourceRecognitionState>(&recognition.state)) {
          recognizer = source->recognizer.get();
        }
        if (!recognition.active || !recognizer) {
          continue;
        }
        const std::optional<double> deadline = recognizer->Deadline();
        if (!deadline.has_value()) {
          continue;
        }
        if (*deadline <= timestamp) {
          const RecognitionDeadline current{*deadline, pointer_id, index};
          if (!due.has_value() || current.deadline < due->deadline ||
              (current.deadline == due->deadline && current.pointer_id < due->pointer_id) ||
              (current.deadline == due->deadline && current.pointer_id == due->pointer_id &&
               current.recognition_index < due->recognition_index)) {
            due = current;
          }
        } else if (!next_deadline.has_value() || *deadline < *next_deadline) {
          next_deadline = *deadline;
        }
      }
    }

    if (!due.has_value()) {
      if (next_deadline.has_value()) {
        runtime_state_.owner_.RequestFrameAfter(*next_deadline - runtime_state_.owner_.Now());
      }
      return;
    }

    const auto session = pointer_sessions_.find(due->pointer_id);
    if (session == pointer_sessions_.end() || session->second.quarantined ||
        session->second.owner.has_value() || due->recognition_index >= session->second.recognitions.size()) {
      continue;
    }
    PointerRecognition& recognition = session->second.recognitions[due->recognition_index];
    GestureRecognizer* recognizer = nullptr;
    if (auto* gesture = std::get_if<GestureRecognitionState>(&recognition.state)) {
      recognizer = gesture->recognizer.get();
    } else if (auto* source = std::get_if<DragSourceRecognitionState>(&recognition.state)) {
      recognizer = source->recognizer.get();
    }
    if (!recognition.active || !recognizer) {
      continue;
    }
    const GestureDecision decision = recognizer->AdvanceDeadline(timestamp);
    PointerEvent event{
        PointerEventType::Move,
        due->pointer_id,
        session->second.last_position,
        session->second.device_kind,
    };
    if (decision == GestureDecision::Accept) {
      AcceptPointerRecognition(session->second, due->recognition_index, event, timestamp);
    } else if (decision == GestureDecision::Reject) {
      CancelPointerRecognition(recognition, CancellationEvent(event));
    } else if (recognizer->Deadline().has_value() && *recognizer->Deadline() <= timestamp) {
      throw std::logic_error("HuxerUI gesture recognizer did not consume its elapsed deadline");
    }
  }
}

void detail::PointerInteraction::ApplyDragScroll(
    const PointerSession& session, ScrollRecognitionState& scroll, Point previous, Point position
) {
  if (previous == position) {
    return;
  }

  const auto origin = std::ranges::find(session.route, scroll.node_identity);
  if (origin == session.route.end()) {
    return;
  }
  std::vector<detail::MountedNode*> route;
  route.reserve(static_cast<std::size_t>(origin - session.route.begin()) + 1);
  for (auto identity = session.route.begin(); identity != origin + 1; ++identity) {
    if (auto* candidate = FindNode(*runtime_state_.mounted_root_, *identity)) {
      route.push_back(candidate);
    }
  }
  for (Axis axis : ScrollAxes(scroll.axis, scroll.both_axes)) {
    const bool allow_overscroll = session.device_kind == PointerDeviceKind::Touch;
    ApplyScrollTransaction(route, axis, PointerDelta(previous, position, axis), ScrollSource::Drag,
                           &scroll.active_nodes[ScrollAxisIndex(axis)], allow_overscroll);
  }
}

bool detail::PointerInteraction::FinishDragScroll(ScrollRecognitionState& scroll, Axis axis, ScrollPhase phase,
                                                  float velocity) {
  bool settling = false;
  for (std::uint64_t identity : std::exchange(scroll.active_nodes[ScrollAxisIndex(axis)], {})) {
    if (auto* node = FindNode(*runtime_state_.mounted_root_, identity); node && IsScrollContainer(*node)) {
      NotifyScrollNodeActivity(*node, axis, ScrollSource::Drag, phase, 0.0F, velocity);
      if (node->scroll_state->Supports(axis) && node->scroll_state->Motion(axis).overscroll_offset != 0.0F) {
        settling |= node->scroll_state->Motion(axis).StartOverscrollSettlement(*node, axis, velocity);
      }
    }
  }
  if (settling) {
    runtime_state_.scroll_motion_active_ = true;
    runtime_state_.owner_.RequestFrame();
  }
  return settling;
}

bool detail::PointerInteraction::HasContextMenuHandler(Point position) const {
  if (!runtime_state_.mounted_root_) {
    return false;
  }
  std::vector<detail::MountedNode*> route;
  if (!BuildContextMenuRoute(*runtime_state_.mounted_root_, position, route)) {
    return false;
  }
  return std::ranges::any_of(route.rbegin(), route.rend(), [](const detail::MountedNode* node) {
    return node->interaction.enabled && HasEventBinding<ViewEvents::ContextMenuRequested>(node->event_bindings);
  });
}

void detail::PointerInteraction::UpdatePointerCursor(std::optional<Point> position) {
  PointerCursorKind kind = PointerCursorKind::Default;
  if (position.has_value() && runtime_state_.mounted_root_ && runtime_state_.window_->metrics.viewport.width > 0.0F &&
      runtime_state_.window_->metrics.viewport.height > 0.0F) {
    std::vector<detail::MountedNode*> route;
    if (BuildPointerCursorRoute(*runtime_state_.mounted_root_, *position, route) && !route.empty() &&
        route.back()->kind != detail::NodeKind::PlatformView) {
      for (auto node = route.rbegin(); node != route.rend(); ++node) {
        if ((*node)->properties.pointer_cursor.has_value()) {
          kind = *(*node)->properties.pointer_cursor;
          break;
        }
      }
    }
  }
  if (kind == pointer_cursor_kind_) {
    return;
  }
  pointer_cursor_kind_ = kind;
  runtime_state_.owner_.SetPointerCursor(kind);
}

void detail::PointerInteraction::HandlePointerEvent(const PointerEvent& input_event) {
  if (!runtime_state_.mounted_root_) {
    return;
  }

  const PointerEvent event = NormalizePointerEvent(input_event);
  if (const auto active = pointer_sessions_.find(event.pointer_id);
      active != pointer_sessions_.end() && active->second.drag_drop && active->second.drag_drop->window_drag &&
      (event.type != PointerEventType::Cancel || active->second.drag_drop->window_drag->lifted_)) {
    // A system lift cancels the underlying touch. The drag delegate now owns terminal delivery.
    return;
  }
  auto interaction_origin = InteractionOriginScope(runtime_state_.current_interaction_origin_, event.position, true);
  try {
    bool hover_moved = false;
    if (SupportsHover(event.device_kind)) {
      if (event.type == PointerEventType::Cancel) {
        ClearHover();
        UpdatePointerCursor(std::nullopt);
      } else {
        hover_moved = TrackHoverPointer(event);
      }
    }
    const auto active = pointer_sessions_.find(event.pointer_id);
    if (active != pointer_sessions_.end() && TextSelectionOverlayOwnsPointer(active->second)) {
      if (SupportsHover(event.device_kind) && event.type != PointerEventType::Cancel) {
        ClearHover();
        UpdatePointerCursor(std::nullopt);
      }
      PointerSession& session = active->second;
      session.pressed_buttons = event.pressed_buttons;
      const bool chorded = event.type == PointerEventType::Down &&
                           (event.changed_button != session.initiating_button ||
                            HasMultipleButtons(event.pressed_buttons));
      if (chorded) {
        CancelPointerSession(session, event);
        session.quarantined = true;
        runtime_state_.text_->RefreshTextInputSession();
        return;
      }
      runtime_state_.text_->HandleTextSelectionOverlayPointer(event);
      if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
        pointer_sessions_.erase(active);
      }
      runtime_state_.text_->RefreshTextInputSession();
      return;
    }
    const bool primary_down = event.type != PointerEventType::Down ||
                              (event.changed_button == PointerButton::Primary &&
                               !HasMultipleButtons(event.pressed_buttons));
    const bool selection_overlay_handled = active == pointer_sessions_.end() && primary_down &&
                                           runtime_state_.text_->HandleTextSelectionOverlayPointer(event);
    if (selection_overlay_handled) {
      if (SupportsHover(event.device_kind) && event.type != PointerEventType::Cancel) {
        ClearHover();
        UpdatePointerCursor(std::nullopt);
      }
      if (event.type == PointerEventType::Down) {
        CancelScrollInput();
        PointerSession session;
        session.down_position = event.position;
        session.last_position = event.position;
        session.device_kind = event.device_kind;
        session.initiating_button = event.changed_button;
        session.pressed_buttons = event.pressed_buttons;
        session.owner = TextSelectionOverlayOwner{};
        pointer_sessions_.insert_or_assign(event.pointer_id, std::move(session));
      }
      runtime_state_.text_->RefreshTextInputSession();
      return;
    }

    switch (event.type) {
    case PointerEventType::Down:
      HandlePointerDown(event);
      break;
    case PointerEventType::Move:
      HandlePointerMove(event, hover_moved);
      break;
    case PointerEventType::Cancel:
      HandlePointerCancel(event);
      break;
    case PointerEventType::Up:
      HandlePointerUp(event);
      break;
    }
    runtime_state_.text_->RefreshTextInputSession();
  } catch (...) {
    const PointerEvent cancellation = CancellationEvent(event);
    try {
      QuarantinePointerSession(event.pointer_id, cancellation);
    } catch (...) {
    }
    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
      pointer_sessions_.erase(event.pointer_id);
    }
    throw;
  }
}

void detail::PointerInteraction::CancelScrollInput() {
  auto session = std::exchange(scroll_input_, {});
  auto& root = runtime_state_.mounted_root_;
  if (!root) return;
  if (runtime_state_.scroll_motion_active_) CancelGestureMomentum(*root);
  if (!session) return;

  ScrollInputEvent cancel{
      .position = session->last.position,
      .modifiers = session->last.modifiers,
      .kind = session->last.kind,
      .phase = ScrollPhase::Cancel,
  };
  // An End handler may dismiss its own layer before the affected containers have finished.
  FinishScrollInput(*session, cancel, {});
  if (session->handler && session->last.phase != ScrollPhase::End) {
    if (auto* node = FindNode(*root, session->handler)) {
      HUXERUI_DISCARD(EmitEvent<ViewEvents::ScrollInput>(node->event_bindings, cancel));
    }
  }
}

void detail::PointerInteraction::FinishScrollInput(ScrollInputSession& session, const ScrollInputEvent& event,
                                                    const std::vector<MountedNode*>& route) {
  const bool gesture = event.kind == ScrollInputKind::Gesture;
  const auto source = gesture ? ScrollSource::Gesture : ScrollSource::Momentum;
  for (Axis axis : scroll_axes) {
    const auto index = ScrollAxisIndex(axis);
    const auto target = session.momentum_targets[index];
    const float velocity = axis == Axis::Horizontal ? event.release_velocity.x : event.release_velocity.y;
    for (auto identity : std::exchange(session.active_nodes[index], {})) {
      auto* node = FindNode(*runtime_state_.mounted_root_, identity);
      if (!node || !node->scroll_state || !node->scroll_state->Supports(axis)) continue;
      const float speed = gesture && identity == target && event.phase == ScrollPhase::End ? velocity : 0.0F;
      NotifyScrollNodeActivity(*node, axis, source, event.phase, 0.0F, speed);
    }
    if (!gesture || !target || event.phase != ScrollPhase::End || event.platform_momentum || velocity == 0.0F) {
      continue;
    }
    const auto path = ScrollRouteTo(route, target);
    if (!path.empty() && AllowsScrollSource(*path.back(), ScrollSource::Momentum) &&
        StartScrollMomentum(path, axis, velocity, source)) {
      runtime_state_.scroll_motion_active_ = true;
      runtime_state_.owner_.RequestFrame();
    }
  }
}

Point detail::PointerInteraction::HandleScrollInput(const ScrollInputEvent& event) {
  if (!std::isfinite(event.position.x) || !std::isfinite(event.position.y) || !std::isfinite(event.delta_x) ||
      !std::isfinite(event.delta_y) || !std::isfinite(event.release_velocity.x) ||
      !std::isfinite(event.release_velocity.y)) {
    throw std::invalid_argument("HuxerUI scroll input values must be finite");
  }
  const bool wheel = event.kind == ScrollInputKind::Wheel;
  const bool gesture = event.kind == ScrollInputKind::Gesture;
  const bool begin = event.phase == ScrollPhase::Begin;
  const bool end = event.phase == ScrollPhase::End;
  if ((!wheel && !gesture && event.kind != ScrollInputKind::Momentum) ||
      (wheel && event.phase != ScrollPhase::Update) ||
      (!begin && !end && event.phase != ScrollPhase::Update && event.phase != ScrollPhase::Cancel)) {
    throw std::invalid_argument("HuxerUI scroll input kind or phase is invalid");
  }
  auto& root = runtime_state_.mounted_root_;
  if (!root) return {};

  InteractionOriginScope origin(runtime_state_.current_interaction_origin_, event.position, true);
  std::vector<MountedNode*> route;
  MountedNode* handler = nullptr;
  if (wheel || (gesture && begin)) {
    CancelScrollInput();
    if (!BuildScrollInputRoute(*root, event.position, route) || route.empty() ||
        route.back()->kind == NodeKind::PlatformView) return {};
    for (auto it = route.rbegin(); it != route.rend(); ++it) {
      if ((*it)->interaction.enabled && HasEventBinding<ViewEvents::ScrollInput>((*it)->event_bindings)) {
        handler = *it;
        break;
      }
    }
    if (gesture) {
      while (!route.empty() && route.back() != handler && !IsScrollContainer(*route.back())) route.pop_back();
      if (route.empty()) return {};
      scroll_input_ = std::make_shared<ScrollInputSession>();
      scroll_input_->handler = handler ? handler->identity : 0;
      for (auto* node : route) {
        scroll_input_->path.push_back(node->identity);
        if (IsScrollContainer(*node)) StopScrollNodeMotion(*node);
      }
    }
  } else {
    // Only a matching platform continuation can resume an ended gesture. Never re-hit-test a late packet.
    if (!scroll_input_) return {};
    const auto& last = scroll_input_->last;
    if (begin) {
      if (last.kind != ScrollInputKind::Gesture || last.phase != ScrollPhase::End || !last.platform_momentum) return {};
    } else if (last.kind != event.kind || last.phase == ScrollPhase::End) {
      return {};
    }
    if (event.phase == ScrollPhase::Cancel) scroll_input_->last = event;
    if (event.phase == ScrollPhase::Cancel || !ResolveScrollRoute(*root, *scroll_input_, &route)) {
      CancelScrollInput();
      return {};
    }
    if (scroll_input_->handler) handler = ScrollRouteTo(route, scroll_input_->handler).back();
  }

  // Input callbacks may synchronously dismiss their layer and cancel this session.
  const auto session = scroll_input_;
  if (session) session->last = event;
  try {
    const bool handled = handler && EmitEvent<ViewEvents::ScrollInput>(handler->event_bindings, event).value_or(false);
    if (scroll_input_ != session) return {};
    const auto apply = [&](Axis axis, float delta) {
      if (wheel) {
        if (handled || delta == 0.0F) return delta;
        for (auto* node : route) {
          if (node->interaction.enabled && IsScrollContainer(*node) && node->scroll_state->Supports(axis)) {
            StopScrollNodeMotion(*node, axis);
          }
        }
        return ApplyScrollTransaction(route, axis, delta, ScrollSource::Wheel);
      }
      const auto index = ScrollAxisIndex(axis);
      auto& target = session->momentum_targets[index];
      if (handled) {
        if (delta != 0.0F || end) target = 0;
        return delta;
      }
      if (delta == 0.0F) return 0.0F;
      auto& active = session->active_nodes[index];
      if (gesture) {
        const float consumed = ApplyScrollTransaction(route, axis, delta, ScrollSource::Gesture, &active);
        if (!active.empty()) target = active.back();
        return consumed;
      }
      const auto path = ScrollRouteTo(route, target);
      if (path.empty() || !AllowsScrollSource(*path.back(), ScrollSource::Momentum) ||
          path.back()->reduced_motion || !ResolveScrollPhysics(*path.back()).fling_enabled) return 0.0F;
      return ApplyScrollTransaction(path, axis, delta, ScrollSource::Momentum, &active);
    };
    const Point consumed{apply(Axis::Horizontal, event.delta_x), apply(Axis::Vertical, event.delta_y)};
    if (session && end && scroll_input_ == session) {
      if (!gesture || !event.platform_momentum) scroll_input_.reset();
      FinishScrollInput(*session, event, route);
    }
    return consumed;
  } catch (...) {
    if (session && scroll_input_ == session) {
      try {
        CancelScrollInput();
      } catch (...) {
        // Preserve the original dispatch failure.
      }
    }
    throw;
  }
}

void detail::PointerInteraction::CancelTransformInput(std::optional<Point> position) {
  if (!transform_input_.has_value()) {
    return;
  }
  const TransformInputSession session = *transform_input_;
  transform_input_.reset();
  if (!runtime_state_.mounted_root_) {
    return;
  }
  MountedNode* node = FindNode(*runtime_state_.mounted_root_, session.extension.node_identity);
  if (!node || !FindExtension(*runtime_state_.mounted_root_, session.extension)) {
    return;
  }
  const Point window_position = position.value_or(session.last_position);
  detail::InteractionOriginScope interaction_origin(runtime_state_.current_interaction_origin_, window_position, true);
  EmitEvent<TransformEvents::Canceled>(
      node->event_bindings,
      MakeTransformEvent(session.frozen_node_to_window, session.device_kind, window_position, {}, 1.0F, 0.0F)
  );
}

bool detail::PointerInteraction::HandleTransformInput(const TransformInputEvent& event) {
  if (!IsValidTransformPhase(event.phase)) {
    throw std::invalid_argument("HuxerUI transform input phase is invalid");
  }
  if (!IsValidPointerDeviceKind(event.device_kind)) {
    throw std::invalid_argument("HuxerUI transform input device kind is invalid");
  }
  if (!std::isfinite(event.position.x) || !std::isfinite(event.position.y) || !std::isfinite(event.pan.x) ||
      !std::isfinite(event.pan.y) || !std::isfinite(event.scale) || event.scale <= 0.0F ||
      !std::isfinite(event.rotation)) {
    throw std::invalid_argument("HuxerUI transform input values must be finite with positive scale");
  }
  if (!runtime_state_.mounted_root_) {
    transform_input_.reset();
    return false;
  }

  if (event.phase == TransformInputPhase::Begin) {
    CancelScrollInput();
    if (transform_input_.has_value()) {
      CancelTransformInput();
    }
    std::vector<MountedNode*> route;
    if (!BuildPointerRoute(*runtime_state_.mounted_root_, event.position, route) || route.empty() ||
        route.back()->kind == NodeKind::PlatformView) {
      return false;
    }
    for (auto target = route.rbegin(); target != route.rend(); ++target) {
      MountedNode& node = **target;
      if (!node.interaction.enabled) {
        continue;
      }
      const std::optional<Point> local_position = node.WindowToLocal(event.position);
      if (!local_position.has_value()) {
        continue;
      }
      for (std::size_t index = node.extensions.size(); index > 0; --index) {
        NodeExtensionEntry& entry = node.extensions[index - 1];
        if (!entry.extension || !InternalAccess::AcceptsTransformInput(*entry.extension) ||
            !entry.extension->HitTest(node, *local_position)) {
          continue;
        }
        transform_input_ = TransformInputSession{
            NodeExtensionHandle{node.identity, index - 1, entry.descriptor},
            event.device_kind,
            node.presentation.resolved_transform,
            event.position,
        };
        detail::InteractionOriginScope interaction_origin(
            runtime_state_.current_interaction_origin_, event.position, true
        );
        try {
          EmitEvent<TransformEvents::Started>(
              node.event_bindings,
              MakeTransformEvent(
                  transform_input_->frozen_node_to_window, event.device_kind, event.position, {}, 1.0F, 0.0F
              )
          );
          if (transform_input_.has_value() && HasNonIdentityTransformDelta(event.pan, event.scale, event.rotation)) {
            MountedNode* live_node = FindNode(*runtime_state_.mounted_root_, transform_input_->extension.node_identity);
            if (live_node && live_node->interaction.enabled &&
                FindExtension(*runtime_state_.mounted_root_, transform_input_->extension)) {
              EmitEvent<TransformEvents::Changed>(
                  live_node->event_bindings,
                  MakeTransformEvent(
                      transform_input_->frozen_node_to_window,
                      transform_input_->device_kind,
                      event.position,
                      event.pan,
                      event.scale,
                      event.rotation
                  )
              );
            }
          }
        } catch (...) {
          transform_input_.reset();
          throw;
        }
        return true;
      }
    }
    return false;
  }

  if (!transform_input_.has_value()) {
    return false;
  }
  if (event.phase == TransformInputPhase::Cancel) {
    CancelTransformInput(event.position);
    return true;
  }

  MountedNode* node = FindNode(*runtime_state_.mounted_root_, transform_input_->extension.node_identity);
  if (!node || !FindExtension(*runtime_state_.mounted_root_, transform_input_->extension)) {
    transform_input_.reset();
    return false;
  }
  if (!node->interaction.enabled) {
    CancelTransformInput();
    return false;
  }

  detail::InteractionOriginScope interaction_origin(runtime_state_.current_interaction_origin_, event.position, true);
  if (event.phase == TransformInputPhase::Update) {
    transform_input_->last_position = event.position;
    try {
      EmitEvent<TransformEvents::Changed>(
          node->event_bindings,
          MakeTransformEvent(
              transform_input_->frozen_node_to_window,
              transform_input_->device_kind,
              event.position,
              event.pan,
              event.scale,
              event.rotation
          )
      );
    } catch (...) {
      transform_input_.reset();
      throw;
    }
    return true;
  }

  const TransformInputSession session = *transform_input_;
  transform_input_.reset();
  if (HasNonIdentityTransformDelta(event.pan, event.scale, event.rotation)) {
    EmitEvent<TransformEvents::Changed>(
        node->event_bindings,
        MakeTransformEvent(
            session.frozen_node_to_window, session.device_kind, event.position, event.pan, event.scale, event.rotation
        )
    );
    node = FindNode(*runtime_state_.mounted_root_, session.extension.node_identity);
    if (!node || !node->interaction.enabled || !FindExtension(*runtime_state_.mounted_root_, session.extension)) {
      return true;
    }
  }
  EmitEvent<TransformEvents::Ended>(
      node->event_bindings,
      MakeTransformEvent(session.frozen_node_to_window, session.device_kind, event.position, {}, 1.0F, 0.0F)
  );
  return true;
}

bool detail::PointerInteraction::CommitPendingPointerFocus(PointerSession& session, const PointerEvent& event) {
  if (!session.focus_pending) {
    return false;
  }
  session.focus_pending = false;
  const std::optional<std::uint64_t> pending = std::exchange(session.pending_focus_identity, std::nullopt);

  std::vector<detail::MountedNode*> route;
  // A move or recomposition can change the route before touch focus commits.
  std::optional<std::uint64_t> released;
  if (runtime_state_.mounted_root_ && BuildPointerPressRoute(*runtime_state_.mounted_root_, event.position, route)) {
    if (PreventsFocusChange(route)) {
      return false;
    }
    released = runtime_state_.owner_.ResolvePointerFocusTarget(route);
  }
  if (released != pending) {
    return false;
  }

  if (session.device_kind != PointerDeviceKind::Touch) {
    if (pending && runtime_state_.focused_node_identity_ == pending &&
        std::hypot(event.position.x - session.down_position.x, event.position.y - session.down_position.y) <=
            runtime_state_.gesture_settings_.pointer_slop) {
      runtime_state_.text_->RequestAutomaticKeyboard(*pending);
    }
    return false;
  }

  if (event.type == PointerEventType::Up) {
    runtime_state_.text_->HandleTextSelectionTap(pending);
    const auto current = pointer_sessions_.find(event.pointer_id);
    if (current == pointer_sessions_.end() || &current->second != &session || current->second.quarantined ||
        current->second.pressed_buttons != PointerButton::None) {
      return false;
    }
  }
  const bool refocusing = pending.has_value() && runtime_state_.focused_node_identity_ == pending;
  runtime_state_.owner_.SetFocusedNode(pending, false);
  if (refocusing) {
    runtime_state_.text_->RequestAutomaticKeyboard(*pending);
  }
  return true;
}

void detail::PointerInteraction::HandlePointerDown(const PointerEvent& event) {
  auto captured = pointer_sessions_.find(event.pointer_id);
  if (captured != pointer_sessions_.end()) {
    PointerSession& active = captured->second;
    const PointerButton changed_button = event.changed_button;
    const bool additional_button = changed_button != PointerButton::None &&
                                   (active.pressed_buttons & changed_button) == PointerButton::None;
    if (!additional_button) {
      if (!active.quarantined) {
        CancelPointerSession(active, event);
      }
      pointer_sessions_.erase(captured);
    } else {
      active.pressed_buttons = event.pressed_buttons;
      active.last_position = event.position;
      if (!BeginPointerChord(active, event)) {
        return;
      }
      DispatchChordPointerEvent(active, event);
      return;
    }
  }

  const PointerButton initiating_button = event.changed_button;
  const PointerButton pressed_buttons = event.pressed_buttons;
  const bool primary = initiating_button == PointerButton::Primary && !HasMultipleButtons(pressed_buttons);
  const bool secondary = initiating_button == PointerButton::Secondary && !HasMultipleButtons(pressed_buttons);
  std::vector<detail::MountedNode*> route;
  const auto build_route = secondary ? BuildContextMenuRoute : BuildPointerPressRoute;
  if (!build_route(*runtime_state_.mounted_root_, event.position, route) &&
      (event.device_kind != PointerDeviceKind::Touch || initiating_button != PointerButton::Primary)) {
    CancelScrollInput();
    return;
  }
  if (!primary) {
    runtime_state_.text_->ResetSelectionGesture();
  }

  PointerSession session;
  session.route.reserve(route.size());
  for (detail::MountedNode* node : route) {
    if (primary && IsScrollContainer(*node)) {
      session.interrupted_momentum |= StopScrollNodeMotion(*node);
      if (scroll_input_ && scroll_input_->last.kind == ScrollInputKind::Momentum) {
        session.interrupted_momentum |= std::ranges::any_of(scroll_input_->active_nodes, [node](const auto& active) {
          return std::ranges::find(active, node->identity) != active.end();
        });
      }
    }
    session.route.push_back(node->identity);
  }
  // Test for interrupted inertia on the press route before canceling the full scroll session.
  CancelScrollInput();
  session.down_position = event.position;
  session.last_position = event.position;
  session.device_kind = event.device_kind;
  session.initiating_button = initiating_button;
  session.pressed_buttons = pressed_buttons;
  session.chorded = HasMultipleButtons(pressed_buttons);
  const double timestamp = runtime_state_.owner_.Now();
  if (event.device_kind == PointerDeviceKind::Touch) {
    RecordScrollVelocitySample(session, event.position, timestamp);
  }
  std::optional<std::uint64_t> focus_target;
  if (primary && !PreventsFocusChange(route)) {
    focus_target = runtime_state_.owner_.ResolvePointerFocusTarget(route);
    if (event.device_kind == PointerDeviceKind::Touch) {
      session.focus_pending = true;
      session.pending_focus_identity = focus_target;
    } else {
      if (focus_target && runtime_state_.focused_node_identity_ == focus_target && runtime_state_.text_->HasSession()) {
        session.focus_pending = true;
        session.pending_focus_identity = focus_target;
      }
      runtime_state_.owner_.SetFocusedNode(focus_target, false);
    }
  }

  std::optional<std::uint64_t> raw_target;
  for (auto node = route.rbegin(); node != route.rend(); ++node) {
    if (!raw_target.has_value() && (*node)->interaction.enabled && HandlesPointerEvents(**node)) {
      raw_target = (*node)->identity;
    }
  }
  session.raw_target_identity = raw_target;

  bool context_menu_candidate = false;
  for (auto node = route.rbegin(); node != route.rend(); ++node) {
    TapRecognitionState tap{
        .node_identity = (*node)->identity,
        .activates = raw_target == std::optional{(*node)->identity} &&
                     (static_cast<bool>((*node)->activation) ||
                      HasEventBinding<ViewEvents::Click>((*node)->event_bindings)),
    };
    if ((*node)->interaction.enabled &&
        HasEventBinding<ViewEvents::PointerIntercept>((*node)->event_bindings)) {
      session.recognitions.push_back(PointerRecognition{
          PointerInterceptRecognitionState{.node_identity = (*node)->identity},
      });
    }
    if (secondary && !context_menu_candidate && (*node)->interaction.enabled &&
        HasEventBinding<ViewEvents::ContextMenuRequested>((*node)->event_bindings)) {
      session.recognitions.push_back(PointerRecognition{
          ContextMenuRecognitionState{.node_identity = (*node)->identity},
      });
      context_menu_candidate = true;
    }
    if (!primary) {
      continue;
    }
    for (std::size_t index = (*node)->extensions.size(); index > 0; --index) {
      if (!(*node)->interaction.enabled) {
        continue;
      }
      NodeExtensionEntry& entry = (*node)->extensions[index - 1];
      const auto local_position = (*node)->WindowToLocal(event.position);
      if (!entry.extension || !local_position.has_value() || !entry.extension->HitTest(**node, *local_position)) {
        continue;
      }
      const NodeExtensionHandle handle{
          (*node)->identity,
          index - 1,
          entry.descriptor,
      };
      PointerEvent local_event = event;
      local_event.position = *local_position;
      std::shared_ptr<GestureRecognizer> gesture = InternalAccess::CreateGestureRecognizer(
          *entry.extension, **node, local_event, timestamp,
          runtime_state_.gesture_settings_, (*node)->presentation.resolved_transform
      );
      if (gesture) {
        const DragSourceCapability* source = InternalAccess::GetDragSourceCapability(*entry.extension);
        std::shared_ptr<DragSourceRecognizer> source_recognizer =
            source ? std::dynamic_pointer_cast<DragSourceRecognizer>(gesture) : nullptr;
        if (source && source_recognizer) {
          session.recognitions.push_back(PointerRecognition{DragSourceRecognitionState{
              handle,
              std::move(source_recognizer),
              (*node)->presentation.resolved_transform,
              *source,
              (*node)->environment,
          }});
        } else {
          GestureRecognitionState retained{
              handle,
              std::move(gesture),
              (*node)->presentation.resolved_transform,
          };
          if (retained.recognizer->SharesTap()) {
            tap.consumers.push_back(std::move(retained));
          } else {
            session.recognitions.push_back(PointerRecognition{std::move(retained)});
          }
        }
      } else if (InternalAccess::GetDropTargetCapability(*entry.extension)) {
        continue;
      } else {
        session.recognitions.push_back(PointerRecognition{ExtensionRecognitionState{handle}});
      }
    }
    if (focus_target &&
        detail::FindTextSelectionOwner(*runtime_state_.mounted_root_, *focus_target) == *node) {
      session.recognitions.push_back(PointerRecognition{
          TextSelectionRecognitionState{.node_identity = (*node)->identity},
      });
    }
    if (tap.activates || !tap.consumers.empty()) {
      session.recognitions.push_back(PointerRecognition{std::move(tap)});
    }
    if ((*node)->interaction.enabled && IsScrollContainer(**node) && AllowsScrollSource(**node, ScrollSource::Drag) &&
        (!(*node)->scroll_state->touch_drag_only || event.device_kind == PointerDeviceKind::Touch)) {
      session.recognitions.push_back(PointerRecognition{ScrollRecognitionState{
          .node_identity = (*node)->identity,
          .axis = ScrollAxis(**node),
          .both_axes = (*node)->scroll_state->both_axes,
      }});
    }
  }

  if (!session.raw_target_identity.has_value() && session.recognitions.empty() && !session.focus_pending) {
    if (primary) {
      runtime_state_.text_->ResetSelectionGesture();
    }
    return;
  }

  auto [inserted, unused] = pointer_sessions_.insert_or_assign(event.pointer_id, std::move(session));
  if (primary) {
    HandleTextSelectionPointerDown(event);
  }
  inserted = pointer_sessions_.find(event.pointer_id);
  if (inserted == pointer_sessions_.end() || inserted->second.quarantined ||
      inserted->second.owner.has_value()) {
    return;
  }
  const std::size_t recognition_count = inserted->second.recognitions.size();
  for (std::size_t index = 0; index < recognition_count; ++index) {
    const GestureDecision decision = UpdatePointerRecognition(inserted->second, index, event);
    inserted = pointer_sessions_.find(event.pointer_id);
    if (inserted == pointer_sessions_.end() || inserted->second.quarantined) {
      return;
    }
    if (decision == GestureDecision::Accept) {
      AcceptPointerRecognition(inserted->second, index, event);
      break;
    }
    if (decision == GestureDecision::Reject) {
      inserted->second.recognitions[index].active = false;
    }
  }
  inserted = pointer_sessions_.find(event.pointer_id);
  if (inserted == pointer_sessions_.end() || inserted->second.quarantined) {
    return;
  }
  if (!inserted->second.owner.has_value()) {
    std::optional<std::uint64_t> interaction_identity = inserted->second.raw_target_identity;
    if (!interaction_identity.has_value()) {
      const auto recognition = std::ranges::find_if(
          inserted->second.recognitions,
          [](const PointerRecognition& recognition) {
            return recognition.active && PointerRecognitionNodeIdentity(recognition).has_value();
          }
      );
      if (recognition != inserted->second.recognitions.end()) {
        interaction_identity = PointerRecognitionNodeIdentity(*recognition);
      }
    }
    if (primary && interaction_identity.has_value()) {
      BeginPointerInteraction(inserted->second, *interaction_identity, event);
    }
    if (inserted->second.raw_target_identity.has_value()) {
      const std::uint64_t target_identity = *inserted->second.raw_target_identity;
      inserted->second.raw_target_started = true;
      if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, target_identity)) {
        EmitEvent<ViewEvents::Pointer>(target->event_bindings, event);
      }
    }
  }
  AdvancePointerRecognition(timestamp);
}

void detail::PointerInteraction::HandlePointerMove(const PointerEvent& event, bool hover_moved) {
  auto captured = pointer_sessions_.find(event.pointer_id);
  if (captured == pointer_sessions_.end()) {
    if (SupportsHover(event.device_kind)) {
      RefreshHover(hover_moved);
    }
    if (detail::MountedNode* target = HitTestPointer(*runtime_state_.mounted_root_, event.position);
        target && target->interaction.enabled) {
      EmitEvent<ViewEvents::Pointer>(target->event_bindings, event);
    }
    return;
  }

  PointerSession& session = captured->second;
  session.pressed_buttons = event.pressed_buttons;
  if (!session.chorded && HasMultipleButtons(session.pressed_buttons) && !BeginPointerChord(session, event)) {
    return;
  }
  if (session.quarantined) {
    return;
  }

  if (session.chorded) {
    DispatchChordPointerEvent(session, event);
    session.last_position = event.position;
    return;
  }

  if (session.device_kind == PointerDeviceKind::Touch) {
    RecordScrollVelocitySample(session, event.position, runtime_state_.owner_.Now());
    const float distance_x = event.position.x - session.down_position.x;
    const float distance_y = event.position.y - session.down_position.y;
    if (!session.owner.has_value() &&
        std::max(std::abs(distance_x), std::abs(distance_y)) >= detail::touch_gesture_slop) {
      session.focus_pending = false;
      session.pending_focus_identity.reset();
    }
  } else if (session.focus_pending &&
             std::hypot(event.position.x - session.down_position.x, event.position.y - session.down_position.y) >
                 runtime_state_.gesture_settings_.pointer_slop) {
    session.focus_pending = false;
    session.pending_focus_identity.reset();
  }

  if (const std::optional<std::size_t> owner = RecognitionOwnerIndex(session)) {
    PointerRecognition& recognition = session.recognitions[*owner];
    if (auto* scroll = std::get_if<ScrollRecognitionState>(&recognition.state)) {
      ApplyDragScroll(session, *scroll, session.last_position, event.position);
    } else {
      HUXERUI_DISCARD(UpdatePointerRecognition(session, *owner, event));
    }
    session.last_position = event.position;
    return;
  }

  if (std::ranges::any_of(session.recognitions, [](const PointerRecognition& recognition) {
        return recognition.active && std::holds_alternative<TextSelectionRecognitionState>(recognition.state);
      })) {
    TrackTextSelectionGesture(event);
  }
  for (std::size_t index = 0; index < session.recognitions.size(); ++index) {
    if (!session.recognitions[index].active) {
      continue;
    }
    const GestureDecision decision = UpdatePointerRecognition(session, index, event);
    if (decision == GestureDecision::Reject) {
      session.recognitions[index].active = false;
      continue;
    }
    if (decision != GestureDecision::Accept) {
      continue;
    }
    AcceptPointerRecognition(session, index, event);
    if (auto* scroll = std::get_if<ScrollRecognitionState>(&session.recognitions[index].state)) {
      ApplyDragScroll(session, *scroll, session.down_position, event.position);
    }
    break;
  }
  if (!session.owner.has_value() && session.raw_target_started && session.raw_target_identity.has_value()) {
    if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, *session.raw_target_identity)) {
      EmitEvent<ViewEvents::Pointer>(target->event_bindings, event);
    } else {
      CancelPointerTarget(session, event);
    }
  }
  session.last_position = event.position;
}

void detail::PointerInteraction::HandlePointerCancel(const PointerEvent& event) {
  auto captured = pointer_sessions_.find(event.pointer_id);
  if (captured == pointer_sessions_.end()) {
    return;
  }
  auto cancelled = pointer_sessions_.extract(captured);
  if (!cancelled.mapped().quarantined) {
    CancelPointerSession(cancelled.mapped(), event);
  }
}

void detail::PointerInteraction::HandlePointerUp(const PointerEvent& event) {
  auto captured = pointer_sessions_.find(event.pointer_id);
  if (captured == pointer_sessions_.end()) {
    if (detail::MountedNode* target = HitTestPointer(*runtime_state_.mounted_root_, event.position);
        target && target->interaction.enabled) {
      EmitEvent<ViewEvents::Pointer>(target->event_bindings, event);
    }
    if (SupportsHover(event.device_kind)) {
      RefreshHover(false);
    }
    return;
  }
  PointerSession& session = captured->second;
  session.pressed_buttons = event.pressed_buttons;
  const bool final_release = session.pressed_buttons == PointerButton::None;
  if (!session.chorded &&
      (session.pressed_buttons != PointerButton::None || event.changed_button != session.initiating_button)) {
    const bool chord_started = BeginPointerChord(session, event);
    captured = pointer_sessions_.find(event.pointer_id);
    if (captured == pointer_sessions_.end() || &captured->second != &session) {
      return;
    }
    if (!chord_started) {
      if (final_release) {
        pointer_sessions_.erase(captured);
      }
      return;
    }
  }
  if (captured->second.quarantined) {
    if (final_release) {
      pointer_sessions_.erase(captured);
    }
    if (final_release && SupportsHover(event.device_kind)) {
      RefreshHover(false);
    }
    return;
  }

  if (session.chorded) {
    DispatchChordPointerEvent(session, event);
    captured = pointer_sessions_.find(event.pointer_id);
    if (captured == pointer_sessions_.end() || &captured->second != &session) {
      return;
    }
    session.last_position = event.position;
    if (final_release) {
      pointer_sessions_.erase(captured);
      if (SupportsHover(event.device_kind)) {
        RefreshHover(false);
      }
    }
    return;
  }

  // Wait until release so a drag, long press or transform can still claim the touch.
  if (session.device_kind == PointerDeviceKind::Touch && session.interrupted_momentum && !session.owner) {
    auto stopped = pointer_sessions_.extract(captured);
    CancelPointerSession(stopped.mapped(), event);
    return;
  }

  // Selection updates may cancel this sequence or start another with the same pointer ID.
  const auto continue_release = [&] {
    captured = pointer_sessions_.find(event.pointer_id);
    if (captured != pointer_sessions_.end() && &captured->second == &session && !captured->second.quarantined &&
        captured->second.pressed_buttons == PointerButton::None) {
      return true;
    }
    if (captured != pointer_sessions_.end() && captured->second.quarantined &&
        captured->second.pressed_buttons == PointerButton::None) {
      pointer_sessions_.erase(captured);
    }
    return false;
  };
  std::array<std::optional<float>, 2> scroll_velocity;
  std::optional<std::uint64_t> scroll_origin;
  if (const std::optional<std::size_t> owner = RecognitionOwnerIndex(session)) {
    if (auto* scroll = std::get_if<ScrollRecognitionState>(&session.recognitions[*owner].state)) {
      if (scroll->both_axes) {
        scroll_origin = scroll->node_identity;
      }
      const Axis scroll_axis = scroll->axis;
      const bool both_axes = scroll->both_axes;
      for (Axis axis : ScrollAxes(scroll_axis, both_axes)) {
        auto& active_scroll = std::get<ScrollRecognitionState>(session.recognitions[*owner].state);
        auto& velocity = scroll_velocity[ScrollAxisIndex(axis)];
        if (session.device_kind == PointerDeviceKind::Touch) {
          velocity = EstimateScrollVelocity(session, axis, runtime_state_.owner_.Now());
        }
        if (FinishDragScroll(active_scroll, axis, ScrollPhase::End, velocity.value_or(0.0F))) velocity.reset();
        if (!continue_release()) {
          return;
        }
      }
    } else {
      HUXERUI_DISCARD(UpdatePointerRecognition(session, *owner, event));
      if (!continue_release()) {
        return;
      }
      if (std::holds_alternative<ExtensionRecognitionState>(session.recognitions[*owner].state)) {
        CommitPendingPointerFocus(session, event);
        if (!continue_release()) {
          return;
        }
      }
    }
    EndPointerInteraction(session, InteractionEvent::Type::Release, event);
    if (!continue_release()) {
      return;
    }
    session.recognitions[*owner].active = false;
  } else {
    EndPointerInteraction(session, InteractionEvent::Type::Release, event);
    if (!continue_release()) {
      return;
    }
    for (std::size_t index = 0; index < session.recognitions.size(); ++index) {
      PointerRecognition& recognition = session.recognitions[index];
      if (!recognition.active || std::holds_alternative<TapRecognitionState>(recognition.state) ||
          std::holds_alternative<ContextMenuRecognitionState>(recognition.state) ||
          std::holds_alternative<TextSelectionRecognitionState>(recognition.state) ||
          std::holds_alternative<ScrollRecognitionState>(recognition.state)) {
        continue;
      }
      const GestureDecision decision = UpdatePointerRecognition(session, index, event);
      if (!continue_release()) {
        return;
      }
      if (decision == GestureDecision::Accept) {
        const bool accepted = AcceptPointerRecognition(session, index, event);
        if (!continue_release()) {
          return;
        }
        if (accepted) {
          break;
        }
      }
      session.recognitions[index].active = false;
    }
    if (!session.owner.has_value()) {
      CommitPendingPointerFocus(session, event);
      if (!continue_release()) {
        return;
      }
      const auto text_selection =
          std::ranges::find_if(session.recognitions, [](const PointerRecognition& recognition) {
            return recognition.active &&
                   std::holds_alternative<TextSelectionRecognitionState>(recognition.state);
          });
      if (text_selection != session.recognitions.end() && TrackTextSelectionGesture(event)) {
        const std::size_t index = static_cast<std::size_t>(text_selection - session.recognitions.begin());
        if (!AcceptPointerRecognition(session, index, event)) {
          // Cancellation may quarantine this released sequence or replace it with a still-pressed one.
          const auto current = pointer_sessions_.find(event.pointer_id);
          if (final_release && current != pointer_sessions_.end() &&
              current->second.pressed_buttons == PointerButton::None) {
            pointer_sessions_.erase(current);
          }
          return;
        }
      }
    }
    if (!session.owner.has_value()) {
      const std::optional<std::uint64_t> raw_target = session.raw_target_identity;
      if (session.raw_target_started && raw_target.has_value()) {
        if (detail::MountedNode* target = FindNode(*runtime_state_.mounted_root_, *raw_target);
            target && target->interaction.enabled) {
          EmitEvent<ViewEvents::Pointer>(target->event_bindings, event);
          if (!continue_release()) {
            return;
          }
        }
      }
      for (std::size_t index = 0; index < session.recognitions.size(); ++index) {
        if (!session.recognitions[index].active ||
            (!std::holds_alternative<TapRecognitionState>(session.recognitions[index].state) &&
             !std::holds_alternative<ContextMenuRecognitionState>(session.recognitions[index].state))) {
          continue;
        }
        const GestureDecision decision = UpdatePointerRecognition(session, index, event);
        if (!continue_release()) {
          return;
        }
        if (decision == GestureDecision::Accept) {
          const bool accepted = AcceptPointerRecognition(session, index, event);
          if (!continue_release()) {
            return;
          }
          if (!accepted) {
            break;
          }
          if (const auto* tap = std::get_if<TapRecognitionState>(&session.recognitions[index].state)) {
            TapRecognitionState tap_copy = *tap;
            PublishTap(tap_copy, event);
          } else {
            ContextMenuRecognitionState context_menu_copy =
                std::get<ContextMenuRecognitionState>(session.recognitions[index].state);
            PublishContextMenu(context_menu_copy, event);
          }
          if (!continue_release()) {
            return;
          }
          break;
        } else {
          const PointerEvent cancellation = CancellationEvent(event);
          CancelPointerRecognition(session.recognitions[index], cancellation);
          if (!continue_release()) {
            return;
          }
        }
      }
    }
  }

  if (final_release) {
    RecordTextSelectionTap(session, event);
  }
  if (scroll_velocity[0] || scroll_velocity[1]) {
    std::vector<detail::MountedNode*> route;
    route.reserve(session.route.size());
    for (std::uint64_t identity : session.route) {
      if (auto* node = FindNode(*runtime_state_.mounted_root_, identity)) {
        route.push_back(node);
      }
      if (identity == scroll_origin) {
        break;
      }
    }
    for (Axis axis : scroll_axes) {
      const auto requested = scroll_velocity[ScrollAxisIndex(axis)];
      if (!requested) {
        continue;
      }
      if (StartScrollMomentum(route, axis, *requested, ScrollSource::Drag)) {
        runtime_state_.scroll_motion_active_ = true;
        runtime_state_.owner_.RequestFrame();
      }
    }
  }
  if (!continue_release()) {
    return;
  }
  if (final_release) {
    pointer_sessions_.erase(captured);
  }
  if (final_release && SupportsHover(event.device_kind)) {
    RefreshHover(false);
  }
}

bool detail::PointerInteraction::TrackHoverPointer(const PointerEvent& event) {
  if (pointer_hover_ &&
      (pointer_hover_->pointer_id != event.pointer_id ||
       pointer_hover_->device_kind != event.device_kind)) {
    ClearHover();
  }
  const bool moved = pointer_hover_ && pointer_hover_->window_position != event.position;
  if (!pointer_hover_) {
    pointer_hover_.emplace();
  }
  pointer_hover_->pointer_id = event.pointer_id;
  pointer_hover_->device_kind = event.device_kind;
  pointer_hover_->window_position = event.position;
  UpdatePointerCursor(event.position);
  return moved;
}

void detail::PointerInteraction::RefreshHover(bool moved) {
  if (!pointer_hover_ || pointer_sessions_.contains(pointer_hover_->pointer_id)) {
    return;
  }

  detail::PointerHoverState next = *pointer_hover_;
  std::vector<detail::MountedNode*> route;
  if (runtime_state_.mounted_root_ && runtime_state_.window_->metrics.viewport.width > 0.0F &&
      runtime_state_.window_->metrics.viewport.height > 0.0F &&
      BuildHoverRoute(*runtime_state_.mounted_root_, next.window_position, route)) {
    next.event_nodes = HitTestHoverEventNodes(route, next.window_position);
    next.extensions = HitTestHoverExtensions(route, next.window_position);
  } else {
    next.event_nodes.clear();
    next.extensions.clear();
  }
  UpdateHoverRoute(std::move(next), moved);
}

void detail::PointerInteraction::UpdateHoverRoute(detail::PointerHoverState next, bool moved) {
  if (!pointer_hover_) {
    return;
  }
  detail::PointerHoverState previous = std::move(*pointer_hover_);
  const detail::PointerHoverState current = std::move(next);
  *pointer_hover_ = current;
  if (previous.event_nodes == current.event_nodes && previous.extensions == current.extensions && !moved) {
    return;
  }
  if (!runtime_state_.mounted_root_) {
    return;
  }

  for (const NodeExtensionHandle& handle : previous.extensions) {
    if (std::ranges::find(current.extensions, handle) != current.extensions.end()) {
      continue;
    }
    if (NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, handle)) {
      if (detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, handle.node_identity)) {
        extension->OnHover(*node, LocalHoverEvent(*node, previous, HoverEventType::Leave));
      }
    }
    const bool node_remains_hovered = std::ranges::any_of(current.extensions, [&](const NodeExtensionHandle& next) {
      return next.node_identity == handle.node_identity;
    });
    if (!node_remains_hovered) {
      if (detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, handle.node_identity)) {
        InteractionState interaction = node->interaction;
        interaction.hovered = false;
        UpdateInteraction(*node, interaction);
      }
    }
  }

  for (const NodeExtensionHandle& handle : current.extensions) {
    const bool entered = std::ranges::find(previous.extensions, handle) == previous.extensions.end();
    if (entered || moved) {
      if (NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, handle)) {
        if (detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, handle.node_identity)) {
          const HoverEventType event_type = entered ? HoverEventType::Enter : HoverEventType::Move;
          extension->OnHover(*node, LocalHoverEvent(*node, current, event_type));
        }
      }
    }
    const bool node_was_hovered = std::ranges::any_of(previous.extensions, [&](const NodeExtensionHandle& old) {
      return old.node_identity == handle.node_identity;
    });
    if (entered && !node_was_hovered) {
      if (detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, handle.node_identity)) {
        InteractionState interaction = node->interaction;
        interaction.hovered = true;
        UpdateInteraction(*node, interaction);
      }
    }
  }

  for (auto node = previous.event_nodes.rbegin(); node != previous.event_nodes.rend(); ++node) {
    if (std::ranges::find(current.event_nodes, *node) != current.event_nodes.end()) {
      continue;
    }
    if (detail::MountedNode* mounted = FindNode(*runtime_state_.mounted_root_, *node)) {
      EmitEvent<ViewEvents::Hover>(mounted->event_bindings,
                                   LocalHoverEvent(*mounted, previous, HoverEventType::Leave));
    }
  }
  for (const std::uint64_t node : current.event_nodes) {
    const bool entered = std::ranges::find(previous.event_nodes, node) == previous.event_nodes.end();
    if (entered || moved) {
      if (detail::MountedNode* mounted = FindNode(*runtime_state_.mounted_root_, node)) {
        const HoverEventType event_type = entered ? HoverEventType::Enter : HoverEventType::Move;
        EmitEvent<ViewEvents::Hover>(mounted->event_bindings, LocalHoverEvent(*mounted, current, event_type));
      }
    }
  }

  if (previous.extensions != current.extensions || (moved && !current.extensions.empty())) {
    runtime_state_.owner_.RequestFrame();
  }
}

void detail::PointerInteraction::ClearHover() {
  if (!pointer_hover_) {
    return;
  }
  detail::PointerHoverState next = *pointer_hover_;
  next.event_nodes.clear();
  next.extensions.clear();
  UpdateHoverRoute(std::move(next), false);
  pointer_hover_.reset();
}

void detail::PointerInteraction::Disconnect() noexcept {
  if (const auto drag = incoming_drag_.lock()) {
    try { drag->ExitReceiver(false); } catch (...) {}
  }
  auto sessions = std::exchange(pointer_sessions_, {});
  for (auto& [pointer_id, session] : sessions) {
    if (session.drag_drop && session.drag_drop->window_drag) session.drag_drop->window_drag->Cancel();
  }
  pointer_hover_.reset();
  scroll_input_.reset();
  transform_input_.reset();
}

void detail::PointerInteraction::RefreshCursor() {
  UpdatePointerCursor(pointer_hover_ ? std::optional{pointer_hover_->window_position} : std::nullopt);
}

void detail::PointerInteraction::ValidateTargets() {
  if (!runtime_state_.mounted_root_) {
    if (pointer_hover_) {
      pointer_hover_->event_nodes.clear();
      pointer_hover_->extensions.clear();
    }
    scroll_input_.reset();
    transform_input_.reset();
    return;
  }
  // Losing the target between Gesture End and Momentum Begin also ends ownership.
  if (scroll_input_ && !ResolveScrollRoute(*runtime_state_.mounted_root_, *scroll_input_)) CancelScrollInput();
  std::vector<PointerEvent> cancellations;
  for (const auto& [pointer_id, session] : pointer_sessions_) {
    const bool references_inactive = std::ranges::any_of(session.route, [this](std::uint64_t identity) {
      return !DeclaredEnabled(*runtime_state_.mounted_root_, identity).value_or(false);
    });
    const bool recognition_removed =
        std::ranges::any_of(session.recognitions, [this](const PointerRecognition& recognition) {
          if (!recognition.active) {
            return false;
          }
          if (const auto* intercept = std::get_if<PointerInterceptRecognitionState>(&recognition.state)) {
            const detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, intercept->node_identity);
            return node == nullptr || !HasEventBinding<ViewEvents::PointerIntercept>(node->event_bindings);
          }
          if (const auto* extension = std::get_if<ExtensionRecognitionState>(&recognition.state)) {
            return FindExtension(*runtime_state_.mounted_root_, extension->extension) == nullptr;
          }
          if (const auto* gesture = std::get_if<GestureRecognitionState>(&recognition.state)) {
            return FindExtension(*runtime_state_.mounted_root_, gesture->extension) == nullptr;
          }
          if (const auto* source = std::get_if<DragSourceRecognitionState>(&recognition.state)) {
            return FindExtension(*runtime_state_.mounted_root_, source->extension) == nullptr;
          }
          if (const auto* tap = std::get_if<TapRecognitionState>(&recognition.state)) {
            return std::ranges::any_of(
                tap->consumers,
                [this](const GestureRecognitionState& consumer) {
                  return FindExtension(*runtime_state_.mounted_root_, consumer.extension) == nullptr;
                }
            );
          }
          if (const auto* selection = std::get_if<TextSelectionRecognitionState>(&recognition.state)) {
            detail::MountedNode* node = FindNode(*runtime_state_.mounted_root_, selection->node_identity);
            return node == nullptr || FindTextSelectionClient(*node) == nullptr;
          }
          return false;
        });
    if (!session.quarantined && (references_inactive || recognition_removed)) {
      cancellations.push_back(
          PointerEvent{
              PointerEventType::Cancel,
              pointer_id,
              session.last_position,
              session.device_kind,
          }
      );
    }
  }
  for (const PointerEvent& cancellation : cancellations) {
    QuarantinePointerSession(cancellation.pointer_id, cancellation);
  }
  if (transform_input_.has_value()) {
    if (!FindExtension(*runtime_state_.mounted_root_, transform_input_->extension)) {
      transform_input_.reset();
    } else if (!DeclaredEnabled(*runtime_state_.mounted_root_, transform_input_->extension.node_identity)
                    .value_or(false)) {
      CancelTransformInput();
    }
  }
}

void detail::PointerInteraction::DeactivateSubtree(MountedNode& root) {
  if (scroll_input_ && ContainsNodeIdentity(root, scroll_input_->path.back())) CancelScrollInput();
  if (runtime_state_.scroll_motion_active_) CancelGestureMomentum(root);
  std::vector<PointerEvent> cancellations;
  for (const auto& [pointer_id, session] : pointer_sessions_) {
    if (PointerSessionReferencesNode(session, root)) {
      cancellations.push_back(PointerEvent{
          PointerEventType::Cancel,
          pointer_id,
          session.last_position,
          session.device_kind,
      });
    }
  }
  for (const PointerEvent& cancellation : cancellations) {
    QuarantinePointerSession(cancellation.pointer_id, cancellation);
  }
  if (transform_input_.has_value() && ContainsNodeIdentity(root, transform_input_->extension.node_identity)) {
    CancelTransformInput();
  }

  if (pointer_hover_) {
    detail::PointerHoverState next = *pointer_hover_;
    std::erase_if(next.event_nodes, [&](std::uint64_t node) { return ContainsNodeIdentity(root, node); });
    std::erase_if(next.extensions, [&](const NodeExtensionHandle& extension) {
      return ContainsNodeIdentity(root, extension.node_identity);
    });
    UpdateHoverRoute(std::move(next), false);
  }
}

} // namespace huxerui
