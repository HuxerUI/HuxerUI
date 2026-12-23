#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <typeindex>
#include <variant>
#include <vector>

#include <huxerui/event.h>
#include <huxerui/gesture.h>
#include <huxerui/layer.h>
#include <huxerui/modifier.h>

namespace huxerui {

class Environment;
class UiWindow;

} // namespace huxerui

namespace huxerui::detail {

struct MountedNode;
struct UiExecutionState;

struct PointerHoverState {
  std::int64_t pointer_id = 0;
  PointerDeviceKind device_kind = PointerDeviceKind::Mouse;
  Point window_position;
  std::vector<std::uint64_t> event_nodes;
  std::vector<NodeExtensionHandle> extensions;
};

enum class GestureDecision {
  // Keep recognition pending and deliver later pointer or deadline updates.
  Continue,
  // Claim the pointer sequence. UiWindow commits this recognition as the owner before publishing output.
  Accept,
  // Remove recognition from this sequence. Rejected recognition cannot become active later.
  Reject,
};

struct GestureRecognizerInput {
  // The event position stays in the node-local coordinate space captured when the recognizer was created.
  PointerEvent event;
  // Window position remains available for payloads and behavior that must cross node transforms.
  Point window_position;
  // Monotonic platform time in seconds, using the same clock as Deadline().
  double timestamp = 0.0;
};

// Recognition and output delivery are separate so UiWindow can commit pointer ownership before application code runs.
// Update and AdvanceDeadline may mutate tentative recognizer state, but must not publish typed events or mutate the
// owning NodeExtension. Accepted, UpdateAccepted, Canceled, and TapAccepted are the output-delivery boundary.
class GestureRecognizer {
public:
  virtual ~GestureRecognizer() = default;

  // A shared-tap recognizer may reject its own sequence in Update. Acceptance still belongs to the node's
  // common tap, so other consumers keep their usual release-hit and cancellation behavior.
  virtual bool SharesTap() const noexcept {
    return false;
  }

  // UiWindow calls Update while this recognizer is pending. Down is delivered first, followed by each Move and the
  // terminal Up unless another recognizer wins. An explicit pointer Cancel uses Canceled instead. Continue preserves
  // pending recognition, Accept requests ownership, and Reject permanently removes this recognizer from the sequence.
  virtual GestureDecision Update(const GestureRecognizerInput& input) = 0;

  // Return the next absolute platform timestamp at which a pending recognizer may change its decision. UiWindow scans
  // all pending recognizers, coalesces their wake-ups, and does not poll recognizers that return no deadline.
  virtual std::optional<double> Deadline() const noexcept {
    return std::nullopt;
  }

  // UiWindow calls AdvanceDeadline only while the recognizer remains pending. The timestamp may be later than the
  // requested deadline, so implementations compare rather than require equality. Recognition therefore does not
  // depend on a synthetic pointer type or position; UiWindow supplies the last committed position only if acceptance
  // needs to be delivered afterward.
  virtual GestureDecision AdvanceDeadline(double) {
    return GestureDecision::Continue;
  }

  // UiWindow calls Accepted after storing this recognizer as the session owner, canceling every competing recognizer,
  // and canceling ordinary raw-pointer delivery. A recognizer shared by several PointerSessions may receive it again
  // after another session joins; all affected owners are committed before either callback form runs. The input is the
  // event that accepted the recognizer. For deadline acceptance, UiWindow synthesizes a Move carrying the session's
  // last committed position and device kind. Implementations must commit bookkeeping before invoking handlers because
  // a handler may recompose or unmount the owner.
  virtual void Accepted(MountedNode&, NodeExtension&, const GestureRecognizerInput&) {}

  // After acceptance, UiWindow bypasses recognition and sends subsequent Move and Up events here. Delivery remains
  // bound to the owner even outside the original node bounds. Up is the normal completion path; device or ownership
  // cancellation uses Canceled instead. Implementations normally publish Changed and Ended from this callback.
  virtual void UpdateAccepted(MountedNode&, NodeExtension&, const GestureRecognizerInput&) {}

  // UiWindow calls Canceled when another recognizer wins, the platform cancels the pointer, or UiWindow quarantines the
  // sequence after an exception. It may run before or after Accepted. A pending recognizer only discards tentative
  // state; a recognizer that published Started must publish at most one matching Canceled and clear ownership first.
  // If reconciliation removed the owning extension, its normal destruction is responsible for retained cleanup.
  virtual void Canceled(MountedNode&, NodeExtension&, const GestureRecognizerInput&) {}

  // UiWindow calls TapAccepted only when SharesTap returned true and the node's common Tap recognizer won on Up. A new
  // consumer recognizer is created for every pointer sequence, so accumulation across taps belongs to the compatible
  // NodeExtension rather than this per-sequence object.
  virtual void TapAccepted(MountedNode&, NodeExtension&, const GestureRecognizerInput&) {}
};

// DragSource recognizers expose their latest immutable event snapshot so UiWindow can order source and target output
// around session ownership, preview dismissal, and drop completion without adding callbacks to the generic recognizer.
class DragSourceRecognizer : public GestureRecognizer {
public:
  virtual const DragEvent& CurrentEvent() const noexcept = 0;
};

/// FromContent and FromFiles alias the immutable offer as the typed payload without copying it.
struct DragOffer {
  std::variant<TransferItem, std::vector<File>, std::vector<FileReference>, std::vector<FilePromise>> entries;

  const TransferItem* Content() const noexcept {
    return std::get_if<TransferItem>(&entries);
  }

  const std::vector<FilePromise>* Promises() const noexcept {
    return std::get_if<std::vector<FilePromise>>(&entries);
  }

  /// Returns paths only if every entry has a local path. Never reads or copies file contents.
  std::optional<std::vector<File>> LocalPaths() const;
};

/// Writes one promised file independently of its source view.
class FilePromiseWriter final : public std::enable_shared_from_this<FilePromiseWriter> {
public:
  using Completion = std::function<void(std::optional<File>)>;

  explicit FilePromiseWriter(FilePromise promise);
  ~FilePromiseWriter();

  /// Safe on provider threads. Requests without a destination share one staging write and cache success or failure.
  /// Each supplied destination gets a separate write. The receiver owns it and the SDK never removes it.
  void Request(Completion completion, std::optional<File> destination = {});

private:
  TaskScope tasks_;
  FilePromise promise_;
  std::optional<File> temporary_directory_;
  std::optional<File> result_;
  std::vector<Completion> waiting_;
  bool finished_ = false;
};

struct DragSourceCapability {
  std::type_index payload_type = typeid(void);
  std::shared_ptr<const void> payload;
  std::function<View()> preview;
  std::shared_ptr<const DragOffer> offer;
  DragDropScope scope = DragDropScope::Window;
};

struct DropTargetCapability {
  std::type_index payload_type = typeid(void);
  std::function<bool(const void*)> accepts;
  DropTargetDispatch dispatch;
  DragDropScope scope = DragDropScope::Window;
};

struct GestureRecognitionState {
  NodeExtensionHandle extension;
  std::shared_ptr<GestureRecognizer> recognizer;
  Transform2D frozen_node_to_window;
};

struct DragSourceRecognitionState {
  NodeExtensionHandle extension;
  std::shared_ptr<DragSourceRecognizer> recognizer;
  Transform2D frozen_node_to_window;
  DragSourceCapability source;
  std::shared_ptr<const Environment> environment;
};

struct TapRecognitionState {
  std::uint64_t node_identity = 0;
  bool activates = false;
  std::vector<GestureRecognitionState> consumers{};
};

struct ScrollRecognitionState {
  std::uint64_t node_identity = 0;
  Axis axis = Axis::Vertical;
  bool both_axes = false;
  std::array<std::vector<std::uint64_t>, 2> active_nodes{};
};

struct ExtensionRecognitionState {
  NodeExtensionHandle extension;
};

struct PointerInterceptRecognitionState {
  std::uint64_t node_identity = 0;
};

struct ContextMenuRecognitionState {
  std::uint64_t node_identity = 0;
};

struct TextSelectionRecognitionState {
  std::uint64_t node_identity = 0;
  // Text recognition uses the common protocol but resolves after deferred touch focus and before overlay geometry.
  std::shared_ptr<GestureRecognizer> recognizer{};
};

// Mutable overlay drag state stays in the text-selection subsystem; this marker only identifies its pre-route owner.
struct TextSelectionOverlayOwner {};

using PointerRecognitionState = std::variant<
    TapRecognitionState,
    ScrollRecognitionState,
    PointerInterceptRecognitionState,
    ContextMenuRecognitionState,
    ExtensionRecognitionState,
    GestureRecognitionState,
    DragSourceRecognitionState,
    TextSelectionRecognitionState>;

struct PointerRecognition {
  PointerRecognitionState state;
  // Active recognitions still receive updates, either as pending candidates or as the session owner.
  bool active = false;
};

// An index owns one entry in PointerSession::recognitions; the overlay owns the sequence without entering recognition.
using PointerOwner = std::variant<std::size_t, TextSelectionOverlayOwner>;

struct ActivePointerInteraction {
  std::uint64_t node_identity = 0;
  std::uint64_t press_id = 0;
};

struct ScrollVelocitySample {
  Point position;
  double timestamp = 0.0;
};

struct ActiveDropTarget {
  NodeExtensionHandle extension;
  // Exited must retain the event type that admitted this target even if compatible reconciliation changes its type.
  DropTargetDispatch dispatch;

  bool operator==(const ActiveDropTarget& other) const noexcept {
    return extension == other.extension;
  }
};

class WindowDrag;

struct DragDropSession {
  NodeExtensionHandle source;
  std::type_index payload_type = typeid(void);
  std::shared_ptr<const void> payload;
  DragEvent drag;
  std::optional<ActiveDropTarget> target{};
  // A target is committed before Entered is invoked; this flag prevents cancellation from publishing Exited when an
  // earlier source or target callback failed before Entered began.
  bool target_entered = false;
  std::optional<LayerId> preview_layer{};
  // Layer placement is window-relative, so the frozen source transform resolves the local grab point once.
  Point preview_grab_offset{};
  std::shared_ptr<WindowDrag> window_drag{};
};

/// Coordinates one recognized typed drag within the source Runtime after the platform takes over pointer delivery.
/// The source PointerSession owns the drag. The platform retains the session identity, and HuxerUI keeps the payload.
/// Deliver platform callbacks on the application thread after UiWindow::BeginApplicationDrag returns.
class WindowDrag final : public std::enable_shared_from_this<WindowDrag> {
public:
  ~WindowDrag() = default;

  /// Lets a browser arm dragging on pointer down without accepting the gesture before dragstart.
  static const TransferItem* PendingContent(UiWindow& window, std::int64_t pointer_id);

  /// Joins a host-initiated lift to the original pointer recognizer without starting a second drag.
  static std::shared_ptr<WindowDrag> Lift(UiWindow& window, std::int64_t pointer_id);

  /// Reports whether the source is live and the drag can still accept receiver updates.
  bool Active() const noexcept;

  const std::shared_ptr<const DragOffer>& Offer() const noexcept { return offer_; }

  bool CanCrossWindows() const noexcept { return can_cross_windows_; }

  std::int64_t PointerId() const noexcept { return drag_.pointer_id; }

  /// Updates the receiver on pointer enter or motion. Position is in the receiving window's logical coordinates.
  /// Returns true when a compatible target accepts the payload at that position.
  bool Move(UiWindow& window, Point position);

  /// Clears the current receiver's preview and sends Exited to its active target if the receiver matches window.
  /// The source session can continue in another window.
  void Leave(UiWindow& window);

  /// Resolves the target again at the release position in the receiving window's logical coordinates.
  /// On success, records the drop and withdraws the preview before delivering Dropped. Returns true once per drag.
  bool Drop(UiWindow& window, Point position);

  /// Ends platform delivery and completes the source session if it is still live. Duplicate completions are ignored.
  /// Pass true for an explicit cancellation or platform failure. A normal release without a target reports
  /// Ended with dropped set to false. Report a release outside the application only when the platform confirms it.
  void Finish(bool canceled, bool released_outside_application = false);

  /// A system copy result can also describe our own typed drop. Never report both.
  void FinishCopy();

  /// Registers a nonthrowing callback to stop platform delivery if HuxerUI cancels the drag before a drop commits.
  void SetPlatformCancel(std::function<void()> cancel);

private:
  WindowDrag(const std::shared_ptr<UiExecutionState>& source, const DragDropSession& drag,
             const DragSourceCapability& capability, std::shared_ptr<const Environment> environment);

  bool UpdateReceiver(UiWindow& window, Point position, bool moved);

  void Advance(const FrameInfo& frame);

  void Dispatch(UiWindow& window, const ActiveDropTarget& target, DropTargetDispatch::Function function);

  void ExitReceiver(bool notify);

  void Cancel() noexcept;

  void CancelAfterFailure() noexcept;

  // The platform may retain the drag beyond either window's lifetime.
  std::weak_ptr<UiExecutionState> source_;
  std::weak_ptr<UiExecutionState> receiver_;
  // Frozen at handoff for source events. Receiver events use position_ in the current receiver's coordinates.
  DragEvent drag_;
  std::type_index payload_type_;
  std::shared_ptr<const void> payload_;
  std::shared_ptr<const DragOffer> offer_;
  std::function<View()> preview_;
  std::shared_ptr<const Environment> environment_;
  Point grab_offset_;
  Point position_;
  std::optional<ActiveDropTarget> target_;
  std::optional<LayerId> preview_layer_;
  std::function<void()> cancel_platform_;
  bool lifted_ = false;
  bool can_cross_windows_;
  bool active_ = true;
  bool dropped_ = false;
  bool dropped_externally_ = false;

  friend class PointerInteraction;
};

struct PointerSession {
  // The committed Down route is retained for ownership validation and ancestor-based recognition.
  std::vector<std::uint64_t> route;
  std::optional<std::uint64_t> raw_target_identity;
  // Cancel is emitted only after the raw target has observed its matching Down.
  bool raw_target_started = false;
  // Recognitions retain deterministic deepest-node and reverse-modifier order; an indexed owner refers to this list.
  std::vector<PointerRecognition> recognitions;
  std::optional<PointerOwner> owner;
  std::optional<ActivePointerInteraction> interaction;
  std::optional<DragDropSession> drag_drop;
  std::optional<std::uint64_t> pending_focus_identity;
  Point down_position;
  Point last_position;
  PointerDeviceKind device_kind = PointerDeviceKind::Mouse;
  PointerButton initiating_button = PointerButton::None;
  PointerButton pressed_buttons = PointerButton::None;
  std::array<ScrollVelocitySample, 8> scroll_velocity_samples;
  std::size_t scroll_velocity_sample_count = 0;
  bool interrupted_momentum = false;
  bool focus_pending = false;
  bool chorded = false;
  // Deactivation preserves the host pointer sequence without retaining any mounted output target.
  bool quarantined = false;
};

struct ScrollInputSession {
  // Keep only the path to the deepest handler or container, so recycling an item does not end the gesture.
  std::vector<std::uint64_t> path;
  std::uint64_t handler = 0;
  // Active containers need an End or Cancel for the current phase sequence.
  std::array<std::vector<std::uint64_t>, 2> active_nodes;
  // Each axis keeps its last consumer across Gesture End for optional platform momentum.
  std::array<std::uint64_t, 2> momentum_targets{};
  ScrollInputEvent last;
};

struct TransformInputSession {
  NodeExtensionHandle extension;
  PointerDeviceKind device_kind = PointerDeviceKind::Trackpad;
  Transform2D frozen_node_to_window;
  Point last_position;
};

void ValidateGestureSettings(const GestureSettings& settings);

} // namespace huxerui::detail
