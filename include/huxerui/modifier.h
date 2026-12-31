#pragma once

#include <any>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <typeindex>
#include <type_traits>
#include <utility>
#include <vector>

#include <huxerui/color.h>
#include <huxerui/event.h>
#include <huxerui/geometry.h>
#include <huxerui/layout.h>
#include <huxerui/paint.h>
#include <huxerui/scroll.h>

namespace huxerui {

class Environment;
class ModifierContext;
class PaintContext;
class UiWindow;
class SemanticBuilder;
class TextMeasurer;
class TextInputClient;
class TextSelectionClient;
struct GestureSettings;
struct SemanticAction;

namespace detail {
struct AnchoredPresentation;
struct DragSourceCapability;
struct DropTargetCapability;
struct ExternalDropTargetCapability;
struct PaintInterception;
struct ViewHandleBinding;
class GestureRecognizer;
struct InternalAccess;
class ModifierCompiler;
class SceneTransitionService;
}

/// Describes the timing and accessibility policy for one extension frame callback.
struct FrameInfo {
  /// Monotonic frame timestamp in seconds.
  double timestamp = 0.0;

  /// Elapsed time since the preceding frame in seconds, clamped by UiWindow to a safe animation interval.
  double delta_time = 0.0;

  /// Whether motion should resolve immediately for the current mounted node.
  bool reduced_motion = false;

  bool operator==(const FrameInfo&) const = default;
};

/// Provides lazy access to one target's original drawings and records their replacements.
///
/// The context and all references it returns are borrowed for one NodeExtension::InterceptPaint() call.
/// UiWindow finishes each replacement automatically. Balance all clips and transforms before returning.
/// Mixing subtree and phase replacements or replacing after successful reuse throws std::logic_error.
class PaintInterceptContext {
public:
  PaintInterceptContext(const PaintInterceptContext&) = delete;
  PaintInterceptContext& operator=(const PaintInterceptContext&) = delete;

  /// Returns the node declaring the active interceptor, which can be an ancestor of the target.
  const ViewNode& Root() const noexcept;

  /// Returns true on first use, when the interceptor changes, or when original paint or local layout is invalidated.
  /// Movement alone can change window coordinates while leaving the original drawing valid.
  /// Check library-specific settings separately before reusing derived data in ViewNode::Cache().
  bool IsSourceDirty() const noexcept;

  /// Returns the original content, including background decorations and behind-content extensions.
  const Drawing& OriginalContent();

  /// Returns the original foreground, including the surface border, above-content extensions, and focus ring.
  const Drawing& OriginalForeground();

  /// Returns displayed line rectangles in the command's coordinate system before surrounding transforms and clips.
  /// @param drawing A drawing borrowed from OriginalContent() or OriginalForeground().
  /// @param command_index Index of a DrawTextCommand in drawing.Commands().
  /// @throws std::invalid_argument if the drawing or command does not meet these requirements.
  std::vector<Rect> TextLineBounds(const Drawing& drawing, std::size_t command_index);

  /// Starts or resumes a replacement before the children. An empty recording clears the content.
  PaintContext& ReplaceContent();

  /// Starts or resumes a replacement after the children. An empty recording clears the foreground.
  PaintContext& ReplaceForeground();

  /// Replaces both phases and all descendant drawing with one target-local recording, preserving mounted state.
  PaintContext& ReplaceSubtree();

  /// Tries to reuse the current target node's last committed paint result after interception.
  /// This preserves the final content and foreground drawings and whether to visit the children.
  /// Check your own settings and animation state first. Return from InterceptPaint() immediately on success.
  /// @return false if IsSourceDirty() is true, otherwise true.
  /// @throws std::logic_error if a replacement has already started.
  bool TryReuse();

private:
  explicit PaintInterceptContext(detail::PaintInterception& paint) : paint_(paint) {}

  detail::PaintInterception& paint_;

  friend struct detail::PaintInterception;
};

/// Adds retained lifecycle, input, semantics, or paint behavior to one mounted View node.
///
/// A custom retained modifier declares an `Extension` type derived from NodeExtension. UiWindow preserves a compatible
/// extension across recomposition and calls its `Update()` method with the latest modifier value.
/// @code
/// struct Overlay {
///   class Extension;
///   Color color;
/// };
///
/// class Overlay::Extension final : public NodeExtension {
/// public:
///   Extension(ViewNode& node, const Overlay& value) { Update(node, value); }
///   void Update(ViewNode&, const Overlay& value) {
///     color_ = value.color;
///     InvalidatePaint();
///   }
///   void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
///     context.DrawRect(node.Bounds(), color_);
///   }
///
/// private:
///   Color color_;
/// };
/// @endcode
class NodeExtension {
public:
  /// Selects which retained drawing must be recorded again.
  enum class PaintInvalidation {
    /// Keeps both retained drawings unchanged.
    None,
    /// Invalidates the drawing behind node content.
    Content,
    /// Invalidates the drawing above node content.
    Foreground,
    /// Invalidates both retained drawings.
    Both,
  };

  /// Selects the targets of InterceptPaint(). The last applicable modifier wins independently for each target.
  enum class PaintScope {
    /// Leave any inherited or previously selected interceptor in place.
    None,
    /// Intercept only the declaring node.
    Self,
    /// Intercept the declaring node and each descendant until locally overridden.
    Subtree,
  };

  /// Supplies the current presentation transform and follow-up scheduling from OnFrame().
  struct FrameResult {
    /// Requests another frame as soon as the platform can produce one.
    bool needs_frame = false;

    /// Requests a frame after this many seconds when continuous frames are unnecessary.
    std::optional<double> wake_after{};

    /// This extension's complete finite transform for the current frame. Defaults to identity.
    /// The SDK composes it after earlier modifiers, before the node's layout offset and ancestor transforms.
    /// Keep returning the final transform after motion stops. It moves the node and its descendants together for
    /// drawing, hit testing, and accessibility while preserving layout.
    Transform2D presentation_transform{};

    bool operator==(const FrameResult&) const = default;
  };

  /// Reports how an extension participates in the current pointer sequence.
  enum class PointerResult {
    /// On Down, rejects this pointer. No further events, including Up or Cancel, follow for this sequence.
    Ignored,
    /// On Down, keeps this pointer pending without claiming it. If another recognizer takes ownership,
    /// the extension receives Cancel for this pointer. Release any per-pointer state on either Up or Cancel.
    Observe,
    /// Accepts and consumes the sequence.
    Handled,
    /// Accepts the sequence and requests continued delivery outside the node bounds.
    Capture,
    /// Accepts after observation and cancels the active raw pointer target.
    CancelTarget,
  };

  /// Destroys the retained extension when its modifier is removed or its node is unmounted.
  virtual ~NodeExtension() = default;

  /// Advances retained time-based state for the current mounted node.
  ///
  /// Return a scheduling request when more work remains. Call InvalidatePaint() when recorded drawing commands change.
  /// A change confined to the returned transform reuses the recorded drawing commands.
  virtual FrameResult OnFrame(ViewNode&, const FrameInfo&) {
    return {};
  }

  /// Updates geometry-dependent retained state after final presentation geometry is resolved.
  ///
  /// The text measurer is borrowed for this callback and must not be retained. Return every paint phase whose recorded
  /// inputs changed.
  virtual PaintInvalidation PrepareGeometry(ViewNode&, TextMeasurer&) {
    return PaintInvalidation::None;
  }

  /// Observes mounted interaction state and the event that produced its latest transition, when available.
  virtual void OnInteraction(ViewNode&, const InteractionState&, const std::optional<InteractionEvent>&) {}

  /// Consumes part of an available nested scroll delta before mounted scroll offsets.
  ///
  /// UiWindow calls this only when the extension is attached to a scroll container participating in the transaction.
  /// The returned value must be finite, follow the direction of `available`, and not exceed its magnitude.
  virtual float OnPreScroll(ViewNode&, Axis, float /*available*/, ScrollSource) {
    return 0.0F;
  }

  /// Consumes part of a nested scroll delta after mounted scroll offsets.
  ///
  /// `consumed` is the amount already consumed by this transaction. The returned value follows the same invariants as
  /// OnPreScroll().
  virtual float OnPostScroll(ViewNode&, Axis, float /*consumed*/, float /*available*/, ScrollSource) {
    return 0.0F;
  }

  /// Consumes part of release velocity before retained momentum starts.
  virtual float OnPreFling(ViewNode&, Axis, float /*available_velocity*/) {
    return 0.0F;
  }

  /// Consumes velocity remaining after this node's retained momentum ends or reaches a boundary.
  virtual float OnPostFling(ViewNode&, Axis, float /*consumed_velocity*/, float /*available_velocity*/) {
    return 0.0F;
  }

  /// Observes transient mounted scroll activity for retained presentation behavior.
  virtual void OnScrollActivity(ViewNode&, const ScrollActivity&) {}

  /// Returns whether this extension makes the node an input target at a node-local position.
  ///
  /// UiWindow may call this more than once while routing an event, so the implementation must be deterministic and
  /// free of side effects.
  virtual bool HitTest(ViewNode&, Point) const {
    return false;
  }

  /// Returns whether a node-local position participates in this extension's hover affordance.
  virtual bool HoverHitTest(ViewNode&, Point) const {
    return false;
  }

  /// Returns whether hover callbacks remain available while the node is disabled.
  virtual bool HoverWhenDisabled() const noexcept {
    return false;
  }

  /// Delivers entry, movement, and departure for this extension's active hover hit-test.
  ///
  /// The event position is local to `node`. UiWindow sends Move only when the logical pointer position changes.
  virtual void OnHover(ViewNode&, const HoverEvent&) {}

  /// Notifies the extension when keyboard focus enters or leaves its node.
  ///
  /// `focused` indicates whether the node now owns focus. `reverse` is true only when focus enters through reverse
  /// keyboard traversal.
  virtual void OnFocusChanged(ViewNode&, bool /*focused*/, bool /*reverse*/) {}

  /// Delivers a keyboard event routed to the focused node and returns whether the extension consumed it.
  virtual bool OnKey(ViewNode&, const KeyEvent&) {
    return false;
  }

  /// Handles a platform back request and returns whether the extension consumed it.
  virtual bool OnBack(ViewNode&, const BackEvent&) {
    return false;
  }

  /// Returns the text-input client owned by this extension, or an empty pointer when none is active.
  virtual std::shared_ptr<TextInputClient> GetTextInputClient() noexcept {
    return {};
  }

  /// Returns the active text-selection client owned by this extension, or nullptr when unavailable.
  virtual TextSelectionClient* GetTextSelectionClient() noexcept {
    return nullptr;
  }

  /// Handles a node-local pointer event and reports recognition or ownership of its physical sequence.
  virtual PointerResult OnPointer(ViewNode&, const PointerEvent&) {
    return PointerResult::Ignored;
  }

  /// Adds this extension's accessible semantics to the node declaration.
  virtual void BuildSemantics(SemanticBuilder&) const {}

  /// Performs an accessibility action addressed to an extension-local semantics identifier.
  ///
  /// Returns true when the action was handled.
  virtual bool OnSemanticAction(std::uint64_t /*local_id*/, const SemanticAction&) {
    return false;
  }

  /// Returns the interception scope for this extension. Ordinary paint callbacks always remain node-local.
  virtual PaintScope PaintInterceptScope() const noexcept {
    return PaintScope::None;
  }

  /// Inspects or replaces one target's drawings on its owning UI thread after layout.
  /// Leaving a phase untouched preserves its original drawing. Interceptors never chain.
  /// Use the target's Cache() for derived geometry and InvalidateInterceptedPaint() for animation updates.
  virtual void InterceptPaint(ViewNode&, PaintInterceptContext&) const {}

  /// Records node-local paint commands after the background and before content, descendants, and the border.
  virtual void PaintBehindContent(const ViewNode&, PaintContext&) const {}

  /// Records node-local paint commands after content, descendants, and the border, before the focus ring.
  virtual void PaintAboveContent(const ViewNode&, PaintContext&) const {}

protected:
  /// Emits a typed event through the owning node's current handler binding.
  ///
  /// UiWindow connects the extension after construction. Events target only `.On<Key>()` on the owning View; they do
  /// not bubble to ancestors or target an enclosing composition scope. Use an explicitly supplied EventEmitter when
  /// the event belongs to an outer component instead.
  ///
  /// Call on the owning UI thread from mounted behavior such as input, semantic actions, or frame updates. Do not
  /// emit from construction, Update(), destruction, hit testing, geometry preparation, or paint recording. This
  /// operation does not queue work or extend the extension's lifetime.
  /// @tparam Key An event key derived from Event<Result(Arguments...)>.
  /// @param arguments Arguments forwarded to the handler, matching the event key's signature.
  /// @return `void` for a notification, or `std::optional<Result>` for a value-returning event. An unconnected
  /// extension or an absent handler produces no notification or an empty optional. Handler exceptions propagate.
  /// @code
  /// EmitEvent<SliderEvents::Changed>(requested_value);
  /// const bool accepted = EmitEvent<NavigationRequested>(destination).value_or(false);
  /// @endcode
  template <class Key, class... Arguments>
    requires detail::EventKey<Key> && std::invocable<std::function<typename Key::Signature>&, Arguments...>
  auto EmitEvent(Arguments&&... arguments) const {
    using Result = detail::EventResult<Key>;
    if constexpr (std::is_void_v<Result>) {
      if (event_bindings_) {
        detail::EmitEvent<Key>(*event_bindings_, std::forward<Arguments>(arguments)...);
      }
    } else {
      if (event_bindings_) {
        return detail::EmitEvent<Key>(*event_bindings_, std::forward<Arguments>(arguments)...);
      }
      return std::optional<Result>{};
    }
  }

  /// Invalidates retained paint output after extension-owned visual state changes.
  void InvalidatePaint(PaintInvalidation invalidation = PaintInvalidation::Foreground) {
    if (invalidation != PaintInvalidation::None && invalidate_paint_) {
      invalidate_paint_(invalidation);
    }
  }

  /// Reconsiders output for all targets of this interceptor without invalidating their original paint.
  /// Call on the owning UI thread when settings or animation change. Outside a frame this also requests a frame.
  void InvalidateInterceptedPaint() {
    ++interceptor_revision_;
    if (invalidate_paint_) {
      // Request the same frame as an ordinary invalidation without dirtying either original phase.
      invalidate_paint_(PaintInvalidation::None);
    }
  }

  /// Invalidates semantics after extension-owned accessible state changes.
  void InvalidateSemantics() {
    if (invalidate_semantics_) {
      invalidate_semantics_();
    }
  }

  /// Requests the software keyboard for this node's editor when it receives or holds focus.
  void ShowKeyboard() {
    if (request_keyboard_) {
      request_keyboard_(true);
    }
  }

  /// Requests dismissal for this node's focused editor while preserving its HuxerUI focus and session.
  void HideKeyboard() {
    if (request_keyboard_) {
      request_keyboard_(false);
    }
  }

private:
  virtual std::shared_ptr<detail::GestureRecognizer> CreateGestureRecognizer(
      ViewNode& node, const PointerEvent& event, double timestamp, const GestureSettings& settings,
      Transform2D frozen_node_to_window
  );

  virtual bool AcceptsTransformInput() const noexcept;

  virtual const detail::DragSourceCapability* GetDragSourceCapability() const noexcept;

  virtual const detail::DropTargetCapability* GetDropTargetCapability() const noexcept;

  virtual const detail::ExternalDropTargetCapability* GetExternalDropTargetCapability() const noexcept;

  void BindEvents(const detail::EventBindings& bindings) {
    event_bindings_ = &bindings;
  }

  void BindPaintInvalidation(std::function<void(PaintInvalidation)> callback) {
    invalidate_paint_ = std::move(callback);
  }

  void BindSemanticsInvalidation(std::function<void()> callback) {
    invalidate_semantics_ = std::move(callback);
  }

  void BindKeyboardRequest(std::function<void(bool)> callback) {
    request_keyboard_ = std::move(callback);
  }

  // The owner outlives its extensions; reconciliation replaces the map's contents, not the map itself.
  const detail::EventBindings* event_bindings_ = nullptr;

  // Assigned on first use so cached targets can distinguish replacement extensions even at the same address.
  std::uint64_t interceptor_id_ = 0;
  // Advances independently of the target's original drawing revisions.
  std::uint64_t interceptor_revision_ = 0;

  std::function<void(PaintInvalidation)> invalidate_paint_;
  std::function<void()> invalidate_semantics_;
  std::function<void(bool)> request_keyboard_;

  friend class UiWindow;
  friend struct detail::InternalAccess;
  friend struct detail::PaintInterception;
};

namespace detail {

class AppResources;
struct ViewSpec;
struct ModifierDescriptor;

struct NodeExtensionHandle {
  std::uint64_t node_identity = 0;
  std::size_t extension_index = 0;
  const ModifierDescriptor* descriptor = nullptr;

  // An explicit comparison keeps MSVC STL 14.52 from using vectorized find on this 24-byte x64 handle.
  bool operator==(const NodeExtensionHandle& other) const noexcept {
    return node_identity == other.node_identity && extension_index == other.extension_index &&
           descriptor == other.descriptor;
  }
};

struct ModifierSpec {
  const ModifierDescriptor* descriptor = nullptr;
  std::shared_ptr<const void> value;
};

struct ModifierDescriptor {
  // Compilation applies one ordered declaration and may replace its retained value before mounted state changes.
  void (*compile)(ViewSpec&, ModifierSpec&, const std::shared_ptr<const Environment>&, AppResources&) = nullptr;
  std::unique_ptr<NodeExtension> (*create_extension)(ViewNode&, const void*) = nullptr;
  void (*update_extension)(NodeExtension&, ViewNode&, const void*) = nullptr;
  // A changed retained value can affect this node's measured size.
  bool layout_affecting = false;
  bool (*equals)(const void*, const void*) = nullptr;
  bool (*layout_equals)(const void*, const void*) = nullptr;
  void (*configure)(ModifierContext&, const void*) = nullptr;
};

template <class Value> constexpr auto ErasedEqualsFor() noexcept -> bool (*)(const void*, const void*) {
  if constexpr (std::equality_comparable<Value>) {
    return [](const void* left, const void* right) {
      return *static_cast<const Value*>(left) == *static_cast<const Value*>(right);
    };
  } else {
    return nullptr;
  }
}

template <
    class Spec,
    class Extension,
    bool LayoutAffecting = false,
    bool (*LayoutEquals)(const Spec&, const Spec&) = nullptr>
  requires std::derived_from<Extension, NodeExtension> &&
           std::constructible_from<Extension, ViewNode&, const Spec&> &&
           requires(Extension& extension, ViewNode& node, const Spec& spec) { extension.Update(node, spec); }
const ModifierDescriptor& ModifierDescriptorFor() {
  constexpr auto erased_layout_equals = []() -> bool (*)(const void*, const void*) {
    if constexpr (!LayoutAffecting) {
      return nullptr;
    } else if constexpr (LayoutEquals != nullptr) {
      return [](const void* left, const void* right) {
        return LayoutEquals(*static_cast<const Spec*>(left), *static_cast<const Spec*>(right));
      };
    } else {
      return ErasedEqualsFor<Spec>();
    }
  }();
  static const ModifierDescriptor descriptor{
      nullptr,
      [](ViewNode& node, const void* value) -> std::unique_ptr<NodeExtension> {
        return std::make_unique<Extension>(node, *static_cast<const Spec*>(value));
      },
      [](NodeExtension& extension, ViewNode& node, const void* value) {
        static_cast<Extension&>(extension).Update(node, *static_cast<const Spec*>(value));
      },
      LayoutAffecting,
      ErasedEqualsFor<Spec>(),
      erased_layout_equals,
  };
  return descriptor;
}

template <class Modifier>
concept ExplicitModifierDescriptor = requires {
  { Modifier::Descriptor() } -> std::same_as<const ModifierDescriptor&>;
};

template <class Modifier>
concept AutomaticModifierDescriptor = requires {
  ModifierDescriptorFor<Modifier, typename Modifier::Extension>();
};

template <class Modifier>
concept ConfigurableModifier = requires(const Modifier& modifier, ModifierContext& context) {
  { modifier.Configure(context) } -> std::same_as<void>;
};

template <class Modifier>
concept ModifierDeclaration = AutomaticModifierDescriptor<Modifier> ||
    (!requires { typename Modifier::Extension; } &&
     (ExplicitModifierDescriptor<Modifier> || ConfigurableModifier<Modifier>));

template <ModifierDeclaration Modifier>
const ModifierDescriptor& ResolveModifierDescriptor() {
  if constexpr (ExplicitModifierDescriptor<Modifier>) {
    return Modifier::Descriptor();
  } else if constexpr (ConfigurableModifier<Modifier>) {
    static const ModifierDescriptor descriptor = [] {
      ModifierDescriptor result;
      if constexpr (AutomaticModifierDescriptor<Modifier>) {
        result = ModifierDescriptorFor<Modifier, typename Modifier::Extension>();
      }
      result.configure = [](ModifierContext& context, const void* value) {
        static_cast<const Modifier*>(value)->Configure(context);
      };
      return result;
    }();
    return descriptor;
  } else {
    return ModifierDescriptorFor<Modifier, typename Modifier::Extension>();
  }
}

} // namespace detail

/// Identifies a copyable value accepted by View::With() and ModifierContext::Apply().
/// A declared Extension must meet NodeExtension's construction and Update() requirements.
template <class T>
concept ViewModifier =
    std::copy_constructible<std::remove_cvref_t<T>> && detail::ModifierDeclaration<std::remove_cvref_t<T>>;

namespace detail {

template <ViewModifier Modifier> ModifierSpec MakeModifierSpec(Modifier&& modifier) {
  using Value = std::remove_cvref_t<Modifier>;
  return {
      &ResolveModifierDescriptor<Value>(),
      std::make_shared<Value>(std::forward<Modifier>(modifier)),
  };
}

} // namespace detail

/// Configures the current View from a modifier's `void Configure(ModifierContext&) const` method.
///
/// The SDK calls Configure() when compiling the View for mount or reconciliation, after applying theme and component
/// defaults. Configure() can run again when an observed Environment value changes.
/// The context is borrowed for the duration of Configure().
class ModifierContext {
public:
  ModifierContext(const ModifierContext&) = delete;
  ModifierContext& operator=(const ModifierContext&) = delete;

  /// Applies modifiers to this View from left to right at the calling modifier's position in With().
  /// Any extensions from these modifiers come before the calling modifier's own optional extension.
  template <ViewModifier... Modifiers> void Apply(Modifiers&&... modifiers) {
    (ApplyModifier(detail::MakeModifierSpec(std::forward<Modifiers>(modifiers))), ...);
  }

  /// Reads the effective inherited value for this View and observes it for recomposition.
  /// @tparam Value Environment value type with a static Default() convertible to Value.
  /// @return The inherited value or the type's default. The reference is valid for the duration of Configure().
  template <class Value>
    requires requires { { Value::Default() } -> std::convertible_to<Value>; }
  const Value& GetEnvironment() const {
    if (const auto* value = FindEnvironment(typeid(Value))) {
      if (const auto* typed = std::any_cast<Value>(value)) {
        return *typed;
      }
      throw std::logic_error("HuxerUI environment value has an invalid stored type");
    }
    static const Value fallback = Value::Default();
    return fallback;
  }

private:
  explicit ModifierContext(detail::ModifierCompiler& compiler) : compiler_(compiler) {}

  void ApplyModifier(detail::ModifierSpec modifier);

  const std::any* FindEnvironment(std::type_index type) const;

  detail::ModifierCompiler& compiler_;

  friend class detail::ModifierCompiler;
};

/// Configures the geometry, motion, and colors of a ScrollBar.
///
/// Supplying no explicit style to ScrollBar resolves the current Theme style instead.
/// @code
/// ScrollView(content).With(ScrollBar{ScrollBarStyle{
///     .thickness = 8.0F,
///     .thumb_color = Color::Rgb(90, 90, 100),
/// }});
/// @endcode
struct ScrollBarStyle {
  /// Width of a vertical bar or height of a horizontal bar, in logical pixels.
  float thickness = 6.0F;

  /// Smallest thumb length along the scrolling axis, in logical pixels.
  float minimum_thumb_extent = 24.0F;

  /// Distance between the bar track and its nearest View edge, in logical pixels.
  float margin = 3.0F;

  /// Corner radius shared by the track and thumb, in logical pixels.
  float corner_radius = 3.0F;

  /// Duration of the fade-in animation in seconds.
  float fade_in_duration = 0.12F;

  /// Idle delay before fade-out begins, in seconds.
  float fade_out_delay = 0.7F;

  /// Duration of the fade-out animation in seconds.
  float fade_out_duration = 0.22F;

  /// Color painted behind the thumb for the complete scroll range.
  Color track_color = Color::Transparent();

  /// Color of the movable scroll thumb.
  Color thumb_color = Color::Rgb(137, 143, 152, 0.8F);

  /// Returns the Huxer Design scroll bar used without a theme override.
  static ScrollBarStyle Default();

  bool operator==(const ScrollBarStyle&) const = default;
};

/// Enables or disables interaction for a View subtree.
///
/// @code
/// Button("Save").With(Enabled(can_save));
/// @endcode
struct Enabled {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Whether the modified View and its descendants may interact.
  bool value = true;

  bool operator==(const Enabled&) const = default;
};

/// Makes a View eligible for keyboard focus independently of component defaults.
///
/// @code
/// Canvas([](PaintContext&, Size) {}).With(Focusable(true));
/// @endcode
struct Focusable {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Whether the modified View participates in focus traversal and focus requests.
  bool value = true;

  bool operator==(const Focusable&) const = default;
};

/// Prevents pointer input on this View or its descendants from automatically moving or clearing keyboard focus.
///
/// The deepest explicit declaration on the hit route wins. Clicks, keyboard traversal, and explicit
/// ViewHandle::RequestFocus() calls still work. The modifier does not create a pointer target.
/// @code
/// Row {
///   Button("Undo").OnClick(undo),
///   TextField(query).With(PreventFocusChange(false)),
/// }.With(PreventFocusChange{});
/// @endcode
struct PreventFocusChange {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Set to false to restore normal pointer focus handling inside a protected subtree.
  bool value = true;

  bool operator==(const PreventFocusChange&) const = default;
};

/// A copyable, non-owning target in the window where UseViewHandle() created it.
///
/// Pass the handle to With() to bind it to one View. Copies share the same target and may be passed to multiple
/// consumers. Reconciliation can transfer the binding to a replacement node. Removing the binding disconnects it.
class ViewHandle final {
public:
  /// Returns the property modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Requests logical focus for the currently bound control on the original application's thread.
  ///
  /// Returns true when that control owns focus after the request, including an already-focused control. Returns
  /// false without changing focus when the target is unmounted, unavailable, disabled, excluded from input, outside
  /// the active modal scope, or a focus-change notification is running. Requests are not retained for future mounts.
  /// Text input and keyboard presentation use the existing window dispatch boundary; logical success does not
  /// guarantee that the operating system displays a software keyboard.
  /// @param focus_visible Whether to show focus indication after an accepted request. Defaults to false.
  /// @throws std::logic_error If called during composition, from another thread, or in another application's context.
  bool RequestFocus(bool focus_visible = false) const;

  bool operator==(const ViewHandle&) const = default;

private:
  explicit ViewHandle(std::shared_ptr<detail::ViewHandleBinding> binding) : binding_(std::move(binding)) {}

  std::shared_ptr<detail::ViewHandleBinding> binding_;

  friend ViewHandle UseViewHandle(const std::source_location&);
  friend class UiWindow;
  friend struct detail::AnchoredPresentation;
  friend class detail::SceneTransitionService;
};

/// Retains one handle at this composition location and occurrence.
/// @param location Hook identity within the current RecomposeScope; normally supplied automatically.
/// @return A handle bound to the composing window's lifetime.
/// @throws std::logic_error If there is no active window composition.
/// Binding the handle does not make the View focusable. Binding the handle to multiple mounted Views or to a View
/// in another window throws std::logic_error.
/// @code
/// auto email_focus = UseViewHandle();
/// return TextField(email).With(email_focus);
/// @endcode
ViewHandle UseViewHandle(const std::source_location& location = std::source_location::current());

/// Selects the pointer cursor while a mouse or pen points at a View.
///
/// The deepest explicit declaration in the hit route wins. PointerCursorKind::Default is an explicit declaration and
/// therefore prevents an ancestor cursor from applying to that View.
/// @code
/// Text("Open details").With(PointerCursor(PointerCursorKind::Hand));
/// @endcode
struct PointerCursor {
  /// Creates a pointer-cursor modifier with the requested portable kind.
  explicit PointerCursor(PointerCursorKind kind) : kind(kind) {}

  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Portable cursor requested by the modified View.
  PointerCursorKind kind = PointerCursorKind::Default;

  bool operator==(const PointerCursor&) const = default;
};

/// Insets a View's content while preserving the outer frame as the node's layout and paint bounds.
///
/// @code
/// Column {
///   Text("Profile"),
/// }.With(Padding(16.0F));
/// @endcode
struct Padding {
  /// Creates uniform padding on every edge.
  explicit Padding(float value) : insets(EdgeInsets::All(value)) {}

  /// Creates independently configured edge padding.
  explicit Padding(EdgeInsets value) : insets(value) {}

  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Insets applied to the content area.
  EdgeInsets insets;

  bool operator==(const Padding&) const = default;
};

/// Filters the existing backdrop inside the View's resolved corner shape, before its background fill and content.
///
/// @code
/// panel.With(Backdrop(BackdropFilter::GaussianBlur(8.0F)), CornerRadius(16.0F));
/// @endcode
struct Backdrop {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Filter applied to pixels already composited behind the View.
  BackdropFilter filter;

  bool operator==(const Backdrop&) const = default;
};

/// Paints a solid color, gradient, or other VisualFill behind a View's content.
///
/// @code
/// Text("Status").With(Background(Color::Rgb(240, 244, 255)));
/// @endcode
struct Background {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Fill painted inside the node's resolved corner shape.
  VisualFill fill;

  bool operator==(const Background&) const = default;
};

/// Paints a border inside a View's resolved bounds and corner shape.
///
/// Borders paint in the foreground above the View's content and clipped descendants, below any FocusRing, and do not
/// inset child layout. Uniform widths stroke the resolved rounded outline; per-edge widths draw each positive edge
/// inside the resolved corner shape.
/// @code
/// Text("Outlined").With(Border(Color::Rgb(100, 110, 130), 1.0F));
/// Column {Text("Quote")}.With(Border::Left(Color::Rgb(59, 130, 246), 3.0F), Padding(12.0F));
/// @endcode
struct Border {
  /// Creates an empty border with zero width on every edge.
  constexpr Border() noexcept = default;

  /// Creates a 1-DIP uniform border on every edge.
  constexpr explicit Border(Color border_color) noexcept
      : color(border_color), widths(EdgeInsets::All(1.0F)) {}

  /// Creates a uniform border on every edge.
  constexpr Border(Color border_color, float border_width) noexcept
      : color(border_color), widths(EdgeInsets::All(border_width)) {}

  /// Creates a border with independently configured edge widths.
  constexpr Border(Color border_color, EdgeInsets edge_widths) noexcept
      : color(border_color), widths(edge_widths) {}

  /// Creates a top-only border.
  static constexpr Border Top(Color border_color, float border_width = 1.0F) noexcept {
    return Border(border_color, EdgeInsets{.top = border_width});
  }

  /// Creates a right-only border.
  static constexpr Border Right(Color border_color, float border_width = 1.0F) noexcept {
    return Border(border_color, EdgeInsets{.right = border_width});
  }

  /// Creates a bottom-only border.
  static constexpr Border Bottom(Color border_color, float border_width = 1.0F) noexcept {
    return Border(border_color, EdgeInsets{.bottom = border_width});
  }

  /// Creates a left-only border.
  static constexpr Border Left(Color border_color, float border_width = 1.0F) noexcept {
    return Border(border_color, EdgeInsets{.left = border_width});
  }

  /// Creates equal left and right borders.
  static constexpr Border Horizontal(Color border_color, float border_width = 1.0F) noexcept {
    return Border(border_color, EdgeInsets{.right = border_width, .left = border_width});
  }

  /// Creates equal top and bottom borders.
  static constexpr Border Vertical(Color border_color, float border_width = 1.0F) noexcept {
    return Border(border_color, EdgeInsets{.top = border_width, .bottom = border_width});
  }

  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Returns whether every edge uses the same width.
  constexpr bool IsUniform() const noexcept {
    return widths.top == widths.right && widths.top == widths.bottom && widths.top == widths.left;
  }

  /// Returns whether at least one edge has a positive width and visible alpha.
  constexpr bool IsVisible() const noexcept {
    return color.alpha > 0.0F &&
           (widths.top > 0.0F || widths.right > 0.0F || widths.bottom > 0.0F || widths.left > 0.0F);
  }

  /// Returns the largest configured edge width.
  constexpr float MaxWidth() const noexcept {
    const float horizontal = widths.left > widths.right ? widths.left : widths.right;
    const float vertical = widths.top > widths.bottom ? widths.top : widths.bottom;
    return horizontal > vertical ? horizontal : vertical;
  }

  /// Border color.
  Color color{};

  /// Per-edge border widths in logical pixels.
  EdgeInsets widths{};

  bool operator==(const Border&) const = default;
};

/// Paints an outer shadow behind a View without changing measurement.
///
/// @code
/// Text("Elevated").With(Shadow{
///     .color = Color::Rgb(0, 0, 0, 0.2F),
///     .blur_radius = 12.0F,
/// });
/// @endcode
struct Shadow {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Shadow color including opacity.
  Color color;

  /// Translation of the shadow caster in logical pixels.
  Point offset{};

  /// Conservative outer blur falloff in logical pixels.
  float blur_radius = 0.0F;

  /// Signed expansion of the shadow caster before blur, in logical pixels.
  float spread = 0.0F;

  bool operator==(const Shadow&) const = default;
};

/// Sets the foreground color of text on this View and supplies a color to descendants using InheritForeground.
///
/// @code
/// Text("Ready").With(Foreground(Color::Rgb(30, 120, 70)));
/// @endcode
struct Foreground {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Text foreground color.
  Color color;

  bool operator==(const Foreground&) const = default;
};

/// Uses the nearest available ancestor foreground for text or a vector Image.
///
/// The ancestor's active indication color takes precedence within its interaction boundary. Otherwise the nearest
/// ancestor Foreground is used. If neither supplies a color, the View uses its own text color or image tint.
struct InheritForeground {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  bool operator==(const InheritForeground&) const = default;
};

/// Sets the text font size on the modified View.
///
/// @code
/// Text("Overview").With(FontSize(24.0F));
/// @endcode
struct FontSize {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Font size in logical pixels.
  float value;

  bool operator==(const FontSize&) const = default;
};

/// Constrains the outer size of a View without introducing a wrapper node.
///
/// Each populated field updates that part of the current frame declaration, so separate Frame modifiers may constrain
/// independent axes. A preferred size or maximum can reduce a control's default minimum on that axis. An explicit
/// minimum replaces the default. Preferred sizes remain subject to explicit bounds and parent constraints.
/// @code
/// Image(icon).With(Frame{
///     .width = 48.0F,
///     .height = 48.0F,
///     .min_width = 32.0F,
/// });
/// @endcode
struct Frame {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Preferred outer width in logical pixels.
  std::optional<float> width{};

  /// Preferred outer height in logical pixels.
  std::optional<float> height{};

  /// Minimum outer width in logical pixels.
  std::optional<float> min_width{};

  /// Maximum outer width in logical pixels.
  std::optional<float> max_width{};

  /// Minimum outer height in logical pixels.
  std::optional<float> min_height{};

  /// Maximum outer height in logical pixels.
  std::optional<float> max_height{};

  bool operator==(const Frame&) const = default;
};

/// Rounds a View's background, border, descendant clip, and pointer containment shape.
///
/// @code
/// Text("Rounded").With(Background(Color::White()), CornerRadius(12.0F));
/// @endcode
struct CornerRadius {
  CornerRadius() = default;
  explicit CornerRadius(float value) : value(value) {}
  explicit CornerRadius(CornerRadii value) : value(value) {}
  CornerRadius(float top_left, float top_right, float bottom_right, float bottom_left)
      : value(top_left, top_right, bottom_right, bottom_left) {}

  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Per-corner radii in logical pixels.
  CornerRadii value;

  bool operator==(const CornerRadius&) const = default;
};

/// Visual properties of a View's surface. Omitted fields preserve earlier values.
/// @code
/// auto panel = SurfaceStyle{
///     .background = Color::White(),
///     .corner_radii = CornerRadii{12.0F},
/// };
/// return Column {Text("Settings")}.With(panel, Padding(16.0F));
/// @endcode
struct SurfaceStyle {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Fill drawn over the filtered background.
  std::optional<VisualFill> background{};
  /// Content tint, also available to descendants using InheritForeground.
  std::optional<Color> foreground{};
  /// Inner outline. A zero width removes an inherited outline.
  std::optional<Border> border{};
  /// Shape of the surface and its optional descendant clip.
  std::optional<CornerRadii> corner_radii{};
  /// Outer shadow. A transparent shadow suppresses a previous shadow.
  std::optional<Shadow> shadow{};
  /// Filter applied to already painted content behind the surface.
  std::optional<BackdropFilter> backdrop{};

  /// Returns the unstyled surface when no surface is supplied by the environment.
  static SurfaceStyle Default() {
    return {};
  }

  bool operator==(const SurfaceStyle&) const = default;
};

/// Clips descendants to the modified View's resolved bounds and corner shape.
///
/// @code
/// Stack {
///   oversized_content,
/// }.With(Frame{120.0F, 80.0F}, CornerRadius(12.0F), ClipChildren());
/// @endcode
struct ClipChildren {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  bool operator==(const ClipChildren&) const = default;
};

/// Sets the gap between children of Row, Column, Flow, and compatible custom layouts.
///
/// @code
/// Row {
///   Button("Back"),
///   Button("Next"),
/// }.With(Spacing(8.0F));
/// @endcode
struct Spacing {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Gap between adjacent children in logical pixels.
  float value;

  bool operator==(const Spacing&) const = default;
};

/// Aligns a layout's children and remaining space along its main axis.
///
/// @code
/// Row {
///   cancel,
///   confirm,
/// }.With(MainAlign(MainAxisAlignment::End));
/// @endcode
struct MainAlign {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Main-axis alignment consumed by a compatible layout.
  MainAxisAlignment alignment;

  bool operator==(const MainAlign&) const = default;
};

/// Aligns children across the main axis of Row, Column, Flow, and compatible custom layouts.
///
/// @code
/// Column {
///   title,
///   content,
/// }.With(CrossAlign(CrossAxisAlignment::Stretch));
/// @endcode
struct CrossAlign {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Cross-axis alignment consumed by a compatible layout.
  CrossAxisAlignment alignment;

  bool operator==(const CrossAlign&) const = default;
};

/// Aligns children horizontally and vertically inside a Stack or compatible custom layout.
///
/// @code
/// Stack {
///   content,
/// }.With(Align(HorizontalAlignment::Center, VerticalAlignment::Center));
/// @endcode
struct Align {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Horizontal child alignment.
  HorizontalAlignment horizontal;

  /// Vertical child alignment.
  VerticalAlignment vertical;

  bool operator==(const Align&) const = default;
};

/// Assigns a child a proportional share of finite remaining main-axis space in a compatible parent layout.
///
/// Grow is parent-child layout metadata. It has no expansion effect when the parent's main axis is unbounded.
/// @code
/// Row {
///   Text("Name").With(Grow(1.0F)),
///   Button("Edit"),
/// };
/// @endcode
struct Grow {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Relative share of remaining main-axis space; zero opts out of growth.
  float factor = 1.0F;

  bool operator==(const Grow&) const = default;
};

/// Sets how strongly a child keeps its measured main-axis size when a Row or Column is short of space.
///
/// Higher values shrink later. Unspecified children have priority zero. One explicit priority, including zero,
/// enables this policy for the parent when its main axis is bounded. Grow distributes surplus above the measured
/// sizes in that layout. Custom layouts can read this value with ViewNode::LayoutValue<LayoutPriority>().
/// @code
/// Row {
///   Text(title).LineLimit(1).Overflow(TextOverflow::Ellipsis),
///   Button("Open").With(LayoutPriority(1.0F)),
/// };
/// @endcode
struct LayoutPriority {
  /// Stored layout value for the parent to read.
  using Value = float;

  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Relative priority. Applying a nonfinite value throws std::invalid_argument.
  float value = 0.0F;

  bool operator==(const LayoutPriority&) const = default;
};

/// Adds a themed, interactive scroll indicator to each axis with a scroll range.
///
/// The bar appears during scrolling, supports direct thumb dragging, and fades when idle. Leave style empty to resolve
/// the active Theme value, or provide an explicit ScrollBarStyle for this View.
/// @code
/// ScrollView(content).With(Frame{.height = 240.0F}, ScrollBar());
/// @endcode
struct ScrollBar {
  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Explicit style, or std::nullopt to resolve the current Theme style.
  std::optional<ScrollBarStyle> style;

  bool operator==(const ScrollBar&) const = default;
};

} // namespace huxerui
