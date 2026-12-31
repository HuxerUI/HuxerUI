#pragma once

#include <any>
#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <utility>
#include <variant>
#include <vector>

#include <huxerui/bitmap.h>
#include <huxerui/color.h>
#include <huxerui/event.h>
#include <huxerui/external_texture.h>
#include <huxerui/geometry.h>
#include <huxerui/layout.h>
#include <huxerui/platform_registry.h>
#include <huxerui/modifier.h>
#include <huxerui/paint.h>
#include <huxerui/resource.h>
#include <huxerui/scroll.h>
#include <huxerui/state.h>
#include <huxerui/text.h>
#include <huxerui/text_input.h>
#include <huxerui/validation.h>
#include <huxerui/vector.h>
#include <huxerui/virtual_layout.h>

namespace huxerui {

class Environment;
class UiWindow;
struct TreeViewStyle;

/// Selects the theme typography role used by Text when no explicit TextStyle overrides it.
enum class TextRole {
  Body,
  Label,
  Title,
};

namespace detail {
struct ViewSpec;
struct PlatformEventDescriptor;
std::shared_ptr<ViewSpec> MakePlatformViewSpec(std::string name, PlatformValue properties);
struct InternalAccess;
struct DockConfiguration;
class VirtualMeasureSession;
} // namespace detail

/// A transient copy-on-write UI declaration.
///
/// Views describe the current UI tree; retained state belongs to composition state or mounted extensions. Fluent
/// operations consume the declaration and return its updated value.
/// @code
/// return Text("Status")
///     .Key("status")
///     .With(Padding(8.0F), Foreground(Color::Rgb(33, 111, 219)))
///     .On<ViewEvents::Pointer>([](const PointerEvent&) {});
/// @endcode
class View {
public:
  View() = default;
  View(const View&) = default;
  View(View&&) noexcept = default;
  View& operator=(const View&) = default;
  View& operator=(View&&) noexcept = default;
  ~View() = default;

  /// Handles semantic activation through the built-in Click event key.
  template <class Function> View OnClick(Function&& function) && {
    ApplyEvent<ViewEvents::Click>(std::forward<Function>(function));
    return std::move(*this);
  }

  /// Handles one typed event on this View.
  ///
  /// The event key defines both handler identity and signature. A later binding for the same key replaces the earlier
  /// binding on this declaration.
  template <class Key, class Function>
    requires detail::EventKey<Key> && std::constructible_from<std::function<typename Key::Signature>, Function>
  View On(Function&& function) && {
    ApplyEvent<Key>(std::forward<Function>(function));
    return std::move(*this);
  }

  /// Attaches typed metadata consumed by the compatible parent layout.
  ///
  /// Layout values describe parent-child participation, such as Grow, without becoming ordinary View properties.
  template <class Key> View LayoutValue(typename Key::Value value) && {
    ApplyLayoutValue<Key>(std::move(value));
    return std::move(*this);
  }

  /// Records modifiers for this View in left-to-right order.
  ///
  /// The SDK applies them when compiling the View for mount or reconciliation.
  /// @see ModifierContext
  template <ViewModifier... Modifiers> View With(Modifiers&&... modifiers) && {
    ApplyModifiers(std::forward<Modifiers>(modifiers)...);
    return std::move(*this);
  }

  /// Sets stable sibling identity used during reconciliation and state preservation.
  ///
  /// Use a semantic data identifier when stateful siblings can insert, remove, or reorder.
  /// @{
  View Key(std::int64_t value) &&;

  View Key(std::uint64_t value) &&;

  View Key(std::string value) &&;

  View Key(std::string_view value) &&;

  View Key(const char* value) &&;

  template <std::integral T>
    requires(!std::same_as<std::remove_cv_t<T>, bool>)
  View Key(T value) && {
    if constexpr (std::signed_integral<T>) {
      return std::move(*this).Key(static_cast<std::int64_t>(value));
    } else {
      return std::move(*this).Key(static_cast<std::uint64_t>(value));
    }
  }

  template <class T>
    requires std::is_enum_v<T>
  View Key(T value) && {
    using Underlying = std::underlying_type_t<T>;
    return std::move(*this).Key(static_cast<Underlying>(value));
  }
  /// @}

  /// Reports whether this declaration contains a View.
  ///
  /// An empty View is useful for conditional content and is not mounted.
  explicit operator bool() const noexcept {
    return static_cast<bool>(spec_);
  }

protected:
  explicit View(std::shared_ptr<detail::ViewSpec> spec);

  template <class Key, class Function> void ApplyEvent(Function&& function) {
    SetEventBinding(
        typeid(Key),
        std::make_shared<detail::EventHandler<typename Key::Signature>>(
            std::function<typename Key::Signature>(std::forward<Function>(function))
        )
    );
    if constexpr (std::same_as<Key, ViewEvents::Click>) {
      AddDefaultIndication();
    }
    if constexpr (detail::PlatformEventKey<Key>) {
      AddPlatformEvent(detail::MakePlatformEventDescriptor<Key>());
    }
  }

  template <class Key> void ApplyLayoutValue(typename Key::Value value) {
    SetLayoutValue(typeid(Key), std::move(value));
  }

  template <class Value> void SetLayoutValue(std::type_index key, Value&& value) {
    SetErasedLayoutValue(key, detail::MakeErasedLayoutValue(std::forward<Value>(value)));
  }

  template <ViewModifier... Modifiers> void ApplyModifiers(Modifiers&&... modifiers) {
    (AddModifier(detail::MakeModifierSpec(std::forward<Modifiers>(modifiers))), ...);
  }

  void SetEventBinding(std::type_index key, std::shared_ptr<detail::EventHandlerBase> handler);

  void AddPlatformEvent(detail::PlatformEventDescriptor descriptor);

  void SetPlatformController(PlatformValue controller);

  void SetErasedLayoutValue(std::type_index key, detail::ErasedLayoutValue value);

  void AddDefaultIndication();

  void AddModifier(detail::ModifierSpec modifier);

  void SetModifier(detail::ModifierSpec modifier);

  void SetTextStyle(TextStyle style);

  void SetTextShaping(TextShapingOptions shaping);

  void SetTextAlign(TextAlign align);

  void SetTextVerticalAlign(TextVerticalAlign align);

  void SetImageFit(ImageFit fit);

  void SetImageAlignment(HorizontalAlignment horizontal, VerticalAlignment vertical);

  void SetImageSampling(ImageSampling sampling);

  void SetImageTint(std::optional<Color> tint);

  void SetKey(std::int64_t value);

  void SetKey(std::uint64_t value);

  void SetKey(std::string value);

private:
  void EnsureUniqueSpec();

  std::shared_ptr<detail::ViewSpec> spec_;

  friend View ProvideEnvironment(Environment environment, View content);
  friend class Scope;
  friend class Text;
  friend class Button;
  friend class UiWindow;
  friend class detail::VirtualMeasureSession;
  friend struct detail::InternalAccess;
};

/// Declares a platform-owned view embedded in the shared HuxerUI tree.
///
/// The stable string name selects the registered PlatformView type. Properties and an optional controller remain
/// strongly typed in direct C++ integrations, while typed platform events use the ordinary On API.
/// @code
/// return PlatformView("map", MapProperties{.latitude = 51.5, .longitude = -0.1})
///     .Controller(MapController{})
///     .On<MapEvents::MarkerSelected>([](std::string marker) { ShowMarker(std::move(marker)); });
/// @endcode
class PlatformView final : public View {
public:
  explicit PlatformView(std::string name);

  template <class Properties>
    requires std::move_constructible<std::decay_t<Properties>> && std::equality_comparable<std::decay_t<Properties>>
  PlatformView(std::string name, Properties&& properties)
      : View(detail::MakePlatformViewSpec(std::move(name),
                                          PlatformValue::Store(std::forward<Properties>(properties)))) {}

  /// Handles an event declared by the registered PlatformView contract.
  template <class Key, class Function>
    requires detail::PlatformEventKey<Key> && std::constructible_from<std::function<typename Key::Signature>, Function>
  PlatformView On(Function&& function) && {
    ApplyEvent<Key>(std::forward<Function>(function));
    return std::move(*this);
  }

  /// Supplies the typed controller connected to this mounted PlatformView instance.
  ///
  /// Connection and disconnection follow the PlatformView lifecycle and do not imply that controllers are singletons.
  template <class ControllerValue>
    requires std::move_constructible<std::decay_t<ControllerValue>> &&
             std::equality_comparable<std::decay_t<ControllerValue>>
  PlatformView Controller(ControllerValue&& controller) && {
    SetPlatformController(PlatformValue::Store(std::forward<ControllerValue>(controller)));
    return std::move(*this);
  }
};

namespace detail {

std::shared_ptr<ViewSpec> MakeLayoutSpec(const LayoutDescriptor& layout, std::vector<View> children);

template <class Factory, class... Arguments>
concept ViewFactoryFor =
    std::copy_constructible<std::decay_t<Factory>> && (std::copy_constructible<std::decay_t<Arguments>> && ...) &&
    requires(std::decay_t<Factory>& factory, const std::decay_t<Arguments>&... arguments) {
      { std::invoke(factory, arguments...) } -> std::convertible_to<View>;
    };

template <class Factory, class... Arguments>
  requires ViewFactoryFor<Factory, Arguments...>
std::function<View()> BindViewFactory(Factory&& factory, Arguments&&... arguments) {
  using StoredFactory = std::decay_t<Factory>;
  using StoredArguments = std::tuple<std::decay_t<Arguments>...>;
  StoredFactory stored_factory(std::forward<Factory>(factory));
  StoredArguments stored_arguments(std::forward<Arguments>(arguments)...);
  return [factory = std::move(stored_factory), arguments = std::move(stored_arguments)]() mutable -> View {
    return std::apply([&factory](const auto&... values) -> View { return std::invoke(factory, values...); }, arguments);
  };
}

} // namespace detail

/// A movable group of View declarations accepted as children by layout containers.
///
/// ForEach returns this type so a dynamic range can be inserted directly beside ordinary children.
class Views {
public:
  Views() = default;
  explicit Views(std::vector<View> items) : items_(std::move(items)) {}

  /// Reserves storage without changing the number of declarations.
  void Reserve(std::size_t capacity) {
    items_.reserve(capacity);
  }

  /// Appends one declaration to the group.
  void Add(View view) {
    items_.push_back(std::move(view));
  }

  /// Returns the number of declarations in the group.
  std::size_t Size() const noexcept {
    return items_.size();
  }

  /// Returns the declarations without transferring ownership.
  const std::vector<View>& Items() const noexcept {
    return items_;
  }

  /// Transfers all declarations out of this group.
  std::vector<View> Take() && {
    return std::move(items_);
  }

private:
  std::vector<View> items_;
};

/// Eagerly maps an input range to a group of View declarations.
///
/// Add a stable Key to stateful results when the range can reorder.
/// @code
/// return Column {
///   ForEach(records, [](const Record& record) { return RecordRow(record).Key(record.id); }),
/// };
/// @endcode
template <std::ranges::input_range Range, class Factory>
  requires std::invocable<Factory&, std::ranges::range_reference_t<Range>> &&
           std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<Range>>, View>
Views ForEach(Range&& range, Factory&& factory) {
  Views result;
  if constexpr (std::ranges::sized_range<Range>) {
    result.Reserve(static_cast<std::size_t>(std::ranges::size(range)));
  }

  for (auto&& value : range) {
    result.Add(std::invoke(factory, value));
  }
  return result;
}

/// Eagerly maps the current value of a controlled range State to View declarations.
template <class Range, class Factory>
  requires std::ranges::input_range<const Range&> &&
           std::invocable<Factory&, std::ranges::range_reference_t<const Range&>> &&
           std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<const Range&>>, View>
Views ForEach(const State<Range>& range, Factory&& factory) {
  return ForEach(range.Get(), std::forward<Factory>(factory));
}

namespace detail {

template <class T> std::string FormatText(const T& value) {
  if constexpr (std::is_same_v<std::decay_t<T>, std::string>) {
    return value;
  } else if constexpr (std::is_same_v<std::decay_t<T>, std::string_view>) {
    return std::string(value);
  } else if constexpr (std::is_same_v<std::decay_t<T>, const char*> || std::is_same_v<std::decay_t<T>, char*>) {
    return value == nullptr ? std::string{} : std::string(value);
  } else {
    std::ostringstream stream;
    stream << value;
    return stream.str();
  }
}

template <class T> std::string FormatText(const State<T>& value) {
  return FormatText(value.Get());
}

template <class... Arguments> std::string InterpolateText(std::string_view format, const Arguments&... arguments) {
  const std::array<std::string, sizeof...(Arguments)> values{
      FormatText(arguments)...,
  };

  std::string result;
  result.reserve(format.size());
  std::size_t argument_index = 0;

  for (std::size_t index = 0; index < format.size();) {
    const char character = format[index];
    if (character == '{' && index + 1 < format.size()) {
      const char next = format[index + 1];
      if (next == '{') {
        result.push_back('{');
        index += 2;
        continue;
      }
      if (next == '}') {
        if (argument_index >= values.size()) {
          throw std::invalid_argument("HuxerUI text format has fewer arguments than placeholders");
        }
        result += values[argument_index++];
        index += 2;
        continue;
      }
    }

    if (character == '}' && index + 1 < format.size() && format[index + 1] == '}') {
      result.push_back('}');
      index += 2;
      continue;
    }

    result.push_back(character);
    ++index;
  }

  if (argument_index != values.size()) {
    throw std::invalid_argument("HuxerUI text format has more arguments than placeholders");
  }
  return result;
}

template <class T>
concept ViewChild = std::convertible_to<T, View> || std::same_as<std::remove_cvref_t<T>, Views>;

template <class Child> std::size_t ChildCount(const Child& child) {
  if constexpr (std::same_as<std::remove_cvref_t<Child>, Views>) {
    return child.Size();
  } else {
    return 1;
  }
}

template <class Child>
  requires std::convertible_to<Child, View>
void AppendChild(std::vector<View>& result, Child&& child) {
  result.emplace_back(std::forward<Child>(child));
}

inline void AppendChild(std::vector<View>& result, const Views& children) {
  result.insert(result.end(), children.Items().begin(), children.Items().end());
}

inline void AppendChild(std::vector<View>& result, Views&& children) {
  std::vector<View> items = std::move(children).Take();
  result.insert(result.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
}

template <ViewChild... Children> std::vector<View> CollectChildren(Children&&... children) {
  std::vector<View> result;
  result.reserve((ChildCount(children) + ... + 0));
  (AppendChild(result, std::forward<Children>(children)), ...);
  return result;
}

struct ViewItemSource {
  std::size_t size = 0;
  std::function<View(std::size_t)> factory;
};

struct ComboBoxSuggestionDeclaration {
  StringVariant text;
  View content;
};

struct ComboBoxSuggestionSource {
  std::size_t size = 0;
  std::function<ComboBoxSuggestionDeclaration(std::size_t)> factory;
};

template <std::ranges::input_range Range, class Factory>
  requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
           std::invocable<Factory&, std::ranges::range_reference_t<Range>> &&
           std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<Range>>, View>
ViewItemSource MakeViewItemSource(Range&& range, Factory&& factory) {
  using Value = std::ranges::range_value_t<Range>;
  auto values = std::make_shared<std::vector<Value>>();
  if constexpr (std::ranges::sized_range<Range>) {
    values->reserve(static_cast<std::size_t>(std::ranges::size(range)));
  }
  for (auto&& value : range) {
    values->emplace_back(value);
  }

  auto shared_factory = std::make_shared<std::decay_t<Factory>>(std::forward<Factory>(factory));
  return {
      values->size(),
      [values = std::move(values), shared_factory = std::move(shared_factory)](std::size_t index) -> View {
        return std::invoke(*shared_factory, (*values)[index]);
      },
  };
}

template <class Factory>
  requires std::invocable<Factory&, std::size_t> &&
           std::convertible_to<std::invoke_result_t<Factory&, std::size_t>, View>
ViewItemSource MakeViewItemSource(std::size_t item_count, Factory&& factory) {
  auto shared_factory = std::make_shared<std::decay_t<Factory>>(std::forward<Factory>(factory));
  return {
      item_count,
      [shared_factory = std::move(shared_factory)](std::size_t index) -> View {
        return std::invoke(*shared_factory, index);
      },
  };
}

template <std::ranges::input_range Range, class TextFactory, class ContentFactory>
  requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
           std::invocable<TextFactory&, std::ranges::range_reference_t<Range>> &&
           std::constructible_from<
               StringVariant,
               std::invoke_result_t<TextFactory&, std::ranges::range_reference_t<Range>>> &&
           std::invocable<ContentFactory&, std::ranges::range_reference_t<Range>> &&
           std::convertible_to<
               std::invoke_result_t<ContentFactory&, std::ranges::range_reference_t<Range>>,
               View>
ComboBoxSuggestionSource MakeComboBoxSuggestionSource(
    Range&& range, TextFactory&& text_factory, ContentFactory&& content_factory
) {
  using Value = std::ranges::range_value_t<Range>;
  auto values = std::make_shared<std::vector<Value>>();
  if constexpr (std::ranges::sized_range<Range>) {
    values->reserve(static_cast<std::size_t>(std::ranges::size(range)));
  }
  for (auto&& value : range) {
    values->emplace_back(value);
  }

  auto shared_text_factory = std::make_shared<std::decay_t<TextFactory>>(std::forward<TextFactory>(text_factory));
  auto shared_content_factory =
      std::make_shared<std::decay_t<ContentFactory>>(std::forward<ContentFactory>(content_factory));
  return {
      values->size(),
      [values = std::move(values), shared_text_factory = std::move(shared_text_factory),
       shared_content_factory = std::move(shared_content_factory)](std::size_t index) {
        auto& value = (*values)[index];
        return ComboBoxSuggestionDeclaration{
            StringVariant(std::invoke(*shared_text_factory, value)),
            std::invoke(*shared_content_factory, value),
        };
      },
  };
}

} // namespace detail

namespace detail {

std::shared_ptr<ViewSpec> MakeVirtualLayoutSpec(const VirtualLayoutDescriptor& layout, ViewItemSource source);

std::shared_ptr<ViewSpec> MakeSelectSpec(ViewItemSource source, std::size_t selected_index);

std::shared_ptr<ViewSpec> MakeComboBoxSpec(ComboBoxSuggestionSource source, TextEditingValue value);

std::shared_ptr<ViewSpec> MakeDatePickerSpec(std::chrono::year_month_day value);

std::shared_ptr<ViewSpec> MakeTimePickerSpec(std::chrono::minutes value);

template <class Derived> class TypedView : public View {
public:
  template <class Function> Derived OnClick(Function&& function) && {
    this->template ApplyEvent<ViewEvents::Click>(std::forward<Function>(function));
    return TakeDerived();
  }

  template <class Key, class Function>
    requires detail::EventKey<Key> && std::constructible_from<std::function<typename Key::Signature>, Function>
  Derived On(Function&& function) && {
    this->template ApplyEvent<Key>(std::forward<Function>(function));
    return TakeDerived();
  }

  template <class Key> Derived LayoutValue(typename Key::Value value) && {
    this->template ApplyLayoutValue<Key>(std::move(value));
    return TakeDerived();
  }

  template <ViewModifier... Modifiers> Derived With(Modifiers&&... modifiers) && {
    this->ApplyModifiers(std::forward<Modifiers>(modifiers)...);
    return TakeDerived();
  }

  Derived Key(std::int64_t value) && {
    this->SetKey(value);
    return TakeDerived();
  }

  Derived Key(std::uint64_t value) && {
    this->SetKey(value);
    return TakeDerived();
  }

  Derived Key(std::string value) && {
    this->SetKey(std::move(value));
    return TakeDerived();
  }

  Derived Key(std::string_view value) && {
    return std::move(*this).Key(std::string(value));
  }

  Derived Key(const char* value) && {
    if (value == nullptr) {
      throw std::invalid_argument("HuxerUI key string must not be null");
    }
    return std::move(*this).Key(std::string(value));
  }

  template <std::integral T>
    requires(!std::same_as<std::remove_cv_t<T>, bool>)
  Derived Key(T value) && {
    if constexpr (std::signed_integral<T>) {
      return std::move(*this).Key(static_cast<std::int64_t>(value));
    } else {
      return std::move(*this).Key(static_cast<std::uint64_t>(value));
    }
  }

  template <class T>
    requires std::is_enum_v<T>
  Derived Key(T value) && {
    using Underlying = std::underlying_type_t<T>;
    return std::move(*this).Key(static_cast<Underlying>(value));
  }

protected:
  explicit TypedView(std::shared_ptr<ViewSpec> spec) : View(std::move(spec)) {}
  explicit TypedView(View view) : View(std::move(view)) {}

private:
  Derived TakeDerived() {
    return std::move(static_cast<Derived&>(*this));
  }
};

} // namespace detail

/// Base declaration for layouts that eagerly own ordinary child Views.
///
/// A custom Derived type supplies a static Measure function. UiWindow owns reconciliation and calls the layout policy
/// with the current children and constraints.
template <class Derived> class Layout : public detail::TypedView<Derived> {
public:
  explicit Layout(std::vector<View> children)
      : detail::TypedView<Derived>(
            detail::MakeLayoutSpec(detail::LayoutDescriptorFor<Derived>(), std::move(children))
        ) {}

  template <class... Children>
    requires(detail::ViewChild<Children> && ...)
  explicit Layout(Children&&... children) : Layout(detail::CollectChildren(std::forward<Children>(children)...)) {}

protected:
  explicit Layout(std::shared_ptr<detail::ViewSpec> spec) : detail::TypedView<Derived>(std::move(spec)) {}
};

/// Base declaration for layouts that materialize logical items only when measurement requires them.
///
/// A range input is copied into one declaration snapshot. Item factories must remain declarative because
/// virtual measurement may request the same logical item more than once.
template <class Derived> class VirtualLayout : public detail::TypedView<Derived> {
public:
  /// Connects a stable controller to a single-axis layout's scrolling axis.
  Derived Controller(huxerui::ScrollController controller) && {
    this->SetLayoutValue(typeid(detail::ScrollControllerBinding), std::move(controller));
    return std::move(static_cast<Derived&>(*this));
  }

  /// Connects a stable controller to the specified axis of a two-axis layout.
  Derived Controller(Axis axis, huxerui::ScrollController controller) && {
    this->SetLayoutValue(detail::ScrollControllerBindingKey(axis), std::move(controller));
    return std::move(static_cast<Derived&>(*this));
  }

  template <std::ranges::input_range Range, class Factory>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::invocable<Factory&, std::ranges::range_reference_t<Range>> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<Range>>, View>
  explicit VirtualLayout(Range&& range, Factory&& factory)
      : VirtualLayout(detail::MakeViewItemSource(std::forward<Range>(range), std::forward<Factory>(factory))) {}

  template <class Range, class Factory>
    requires std::ranges::input_range<const Range&> &&
             std::invocable<Factory&, std::ranges::range_reference_t<const Range&>> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<const Range&>>, View>
  explicit VirtualLayout(const State<Range>& range, Factory&& factory)
      : VirtualLayout(range.Get(), std::forward<Factory>(factory)) {}

  template <class Factory>
    requires std::invocable<Factory&, std::size_t> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::size_t>, View>
  VirtualLayout(std::size_t item_count, Factory&& factory)
      : VirtualLayout(detail::MakeViewItemSource(item_count, std::forward<Factory>(factory))) {}

protected:
  explicit VirtualLayout(detail::ViewItemSource source)
      : detail::TypedView<Derived>(
            detail::MakeVirtualLayoutSpec(detail::VirtualLayoutDescriptorFor<Derived>(), std::move(source))
        ) {}

  /// Enables horizontal and vertical scrolling before measurement. Both viewport dimensions must be bounded.
  /// Define an optional static `ItemBounds(ViewNode&, std::size_t)` returning `std::optional<Rect>` to support
  /// ScrollController::ScrollToItem(). Return bounds in content coordinates, including estimates for unrealized items.
  void EnableBothAxes() {
    this->SetLayoutValue(typeid(detail::ScrollBothAxesBinding), true);
  }
};

/// Controls how Text presents content that exceeds its width or visible line limit.
enum class TextOverflow {
  /// Clips overflowing content at the view bounds.
  Clip,
  /// Omits text at the end and marks the omission with an ellipsis on the last visible line.
  Ellipsis,
  /// Omits text from the logical start of a single line.
  StartEllipsis,
  /// Omits text from the middle of a single line, keeping both ends when space permits.
  MiddleEllipsis,
};

/// Displays localized or literal text using theme typography or an explicit TextStyle.
/// @code
/// return Text("Account", TextRole::Title)
///     .Style(TextStyle{.font = Font::System(18.0F).WithWeight(FontWeight::SemiBold)})
///     .Align(TextAlign::Center);
/// @endcode
class Text final : public View {
public:
  explicit Text(StringVariant value, TextRole role = TextRole::Body);
  explicit Text(AttributedText value, TextRole role = TextRole::Body);
  explicit Text(const State<AttributedText>& value, TextRole role = TextRole::Body) : Text(value.Get(), role) {}

  /// Replaces the resolved typography for this Text declaration.
  Text Style(TextStyle style) &&;

  /// Sets the paragraph minimum line-box height policy without replacing other typography fields.
  Text LineHeight(huxerui::LineHeight height) &&;

  /// Configures text direction and an optional locale override for this Text declaration.
  Text Shaping(TextShapingOptions shaping) &&;

  /// Sets horizontal paragraph alignment inside the measured text bounds.
  Text Align(TextAlign align) &&;

  /// Sets vertical paragraph alignment when the Text receives extra height.
  Text VerticalAlign(TextVerticalAlign align) &&;

  /// Limits the number of displayed lines while sizing their height from the laid-out text.
  /// A limit of one disables automatic wrapping. Without a limit, Text wraps as needed.
  /// @throws std::invalid_argument If maximum is zero.
  Text LineLimit(std::size_t maximum) &&;

  /// Sets the presentation of overflowing text. The default is TextOverflow::Clip.
  /// Ellipsizing preserves grapheme clusters and the accessible label uses the complete text.
  /// StartEllipsis and MiddleEllipsis require LineLimit(1), in either declaration order.
  /// @throws std::invalid_argument If overflow is unknown, or at composition if a required line limit is missing.
  Text Overflow(TextOverflow overflow) &&;

  /// Binds this complete paragraph to a logical block in the enclosing SelectionArea source.
  /// @param id Stable source identity, independent of the sibling Key used for reconciliation.
  Text SelectionBlock(TextBlockId id) &&;

  /// Formats a literal string by replacing each `{}` placeholder in order.
  ///
  /// Use `{{` and `}}` for literal braces. A placeholder-count mismatch throws `std::invalid_argument`.
  template <class... Arguments> static Text Format(std::string_view format, const Arguments&... arguments) {
    return Text(detail::InterpolateText(format, arguments...));
  }

  /// Formats a localized string resource with its declared arguments.
  template <class... Arguments> static Text Format(StringResource resource, const Arguments&... arguments) {
    return Text(StringVariant::Format(std::move(resource), arguments...));
  }

  /// Formats literal text and applies the requested typography role.
  template <class... Arguments>
  static Text Format(TextRole role, std::string_view format, const Arguments&... arguments) {
    return Text(detail::InterpolateText(format, arguments...), role);
  }

  /// Formats localized text and applies the requested typography role.
  template <class... Arguments>
  static Text Format(TextRole role, StringResource resource, const Arguments&... arguments) {
    return Text(StringVariant::Format(std::move(resource), arguments...), role);
  }

  template <class T>
    requires (!std::same_as<T, AttributedText>)
  explicit Text(const State<T>& value, TextRole role = TextRole::Body) : Text(detail::FormatText(value), role) {}
};

/// Selects a Button's themed surface, label and interaction feedback.
enum class ButtonVariant {
  /// Prominent filled action, used by default.
  Filled,
  /// Secondary action with a subdued fill.
  Tonal,
  /// Bordered action with no resting fill.
  Outlined,
  /// Low-emphasis action without a resting fill or border.
  Text,
};

/// Presents a labeled semantic action control.
///
/// Bind activation with OnClick and use Enabled to control interaction.
/// @code
/// return Button("Save").OnClick([] { SaveDocument(); }).With(Enabled{can_save});
/// @endcode
class Button final : public detail::TypedView<Button> {
public:
  /// Creates a button with a visible label.
  explicit Button(StringVariant label);

  /// Places a decorative icon before the label. The non-empty label is the button's accessible name.
  /// Use IconButton for an action without visible text.
  Button(ImageVariant icon, StringVariant label);

  /// Selects the base style before local modifiers, regardless of the order of Variant() and With().
  /// The last call wins. Both constructors default to ButtonVariant::Filled.
  /// @code
  /// return Button("Cancel").Variant(ButtonVariant::Outlined).OnClick(Cancel);
  /// @endcode
  Button Variant(ButtonVariant value) &&;
};

/// Presents an image-only action with a required accessible label.
class IconButton final : public detail::TypedView<IconButton> {
public:
  IconButton(ImageVariant icon, StringVariant semantic_label);
};

/// Presents a compact action or controlled selectable value, optionally with a leading icon.
///
/// Passing selected state enables toggle semantics; write OnChanged proposals back to application-owned state.
class Chip final : public detail::TypedView<Chip> {
public:
  explicit Chip(StringVariant label);
  Chip(StringVariant label, bool selected);
  Chip(ImageVariant icon, StringVariant label);
  Chip(ImageVariant icon, StringVariant label, bool selected);

  /// Handles a requested controlled selection change.
  template <class Function> Chip OnChanged(Function&& function) && {
    return std::move(*this).On<ToggleEvents::Changed>(std::forward<Function>(function));
  }
};

/// Draws a themed separator along the requested axis.
class Divider final : public View {
public:
  explicit Divider(Axis axis = Axis::Horizontal);
};

/// Describes one labeled or icon-only choice in a SegmentedButton.
class SegmentedButtonItem final {
public:
  explicit SegmentedButtonItem(StringVariant label);
  SegmentedButtonItem(ImageVariant icon, StringVariant label);

  /// Creates an icon-only item while retaining a required accessible label.
  static SegmentedButtonItem IconOnly(ImageVariant icon, StringVariant semantic_label);

private:
  std::optional<ImageVariant> icon_;
  StringVariant label_;
  bool show_label_ = true;

  friend struct detail::InternalAccess;
};

/// Presents a finite set of mutually exclusive controlled choices.
/// @code
/// View PeriodPicker(State<std::size_t> selected) {
///   return SegmentedButton({"Day", "Week", "Month"}, selected)
///       .OnChanged([selected](std::size_t index) mutable { selected = index; });
/// }
/// @endcode
class SegmentedButton final : public detail::TypedView<SegmentedButton> {
public:
  SegmentedButton(std::initializer_list<StringVariant> labels, std::size_t selected_index)
      : SegmentedButton(std::vector<StringVariant>(labels), selected_index) {}
  SegmentedButton(std::initializer_list<StringVariant> labels, const State<std::size_t>& selected_index)
      : SegmentedButton(std::vector<StringVariant>(labels), selected_index.Get()) {}
  SegmentedButton(std::vector<StringVariant> labels, std::size_t selected_index);
  SegmentedButton(std::vector<StringVariant> labels, const State<std::size_t>& selected_index)
      : SegmentedButton(std::move(labels), selected_index.Get()) {}
  SegmentedButton(std::vector<SegmentedButtonItem> items, std::size_t selected_index);
  SegmentedButton(std::vector<SegmentedButtonItem> items, const State<std::size_t>& selected_index)
      : SegmentedButton(std::move(items), selected_index.Get()) {}

  /// Handles a requested controlled selected-index change.
  template <class Function> SegmentedButton OnChanged(Function&& function) && {
    return std::move(*this).On<SegmentedButtonEvents::Changed>(std::forward<Function>(function));
  }
};

/// Describes one destination in Tabs.
class TabItem final {
public:
  explicit TabItem(StringVariant label);
  TabItem(ImageVariant icon, StringVariant label);

  /// Creates an icon-only destination while retaining a required accessible label.
  static TabItem IconOnly(ImageVariant icon, StringVariant semantic_label);

  /// Controls whether this destination can be selected.
  TabItem Enabled(bool enabled) &&;

private:
  std::optional<ImageVariant> icon_;
  StringVariant label_;
  bool show_label_ = true;
  bool enabled_ = true;

  friend struct detail::InternalAccess;
};

/// Presents controlled navigation destinations without owning page content.
///
/// Pair the selected index with IndexedPages or application navigation state when destination content is required.
class Tabs final : public detail::TypedView<Tabs> {
public:
  Tabs(std::initializer_list<StringVariant> labels, std::size_t selected_index)
      : Tabs(std::vector<StringVariant>(labels), selected_index) {}
  Tabs(std::initializer_list<StringVariant> labels, const State<std::size_t>& selected_index)
      : Tabs(std::vector<StringVariant>(labels), selected_index.Get()) {}
  Tabs(std::vector<StringVariant> labels, std::size_t selected_index);
  Tabs(std::vector<StringVariant> labels, const State<std::size_t>& selected_index)
      : Tabs(std::move(labels), selected_index.Get()) {}
  Tabs(std::vector<TabItem> items, std::size_t selected_index);
  Tabs(std::vector<TabItem> items, const State<std::size_t>& selected_index)
      : Tabs(std::move(items), selected_index.Get()) {}

  /// Handles a requested controlled selected-index change.
  template <class Function> Tabs OnChanged(Function&& function) && {
    return std::move(*this).On<TabsEvents::Changed>(std::forward<Function>(function));
  }

private:
  // The decorator receives the configured tab label and its item index. Keep the label to preserve tab behavior.
  Tabs(std::vector<TabItem> items, std::size_t selected_index, std::function<View(View, std::size_t)> decorate);
  friend struct detail::DockConfiguration;
};

/// Describes one segment in Breadcrumb.
class BreadcrumbItem final {
public:
  explicit BreadcrumbItem(StringVariant label);
  BreadcrumbItem(ImageVariant icon, StringVariant label);

  /// Creates an icon-only segment while retaining a required accessible label.
  static BreadcrumbItem IconOnly(ImageVariant icon, StringVariant semantic_label);

  /// Controls whether this segment can be activated when it is not the trailing current item.
  BreadcrumbItem Enabled(bool enabled) &&;

private:
  std::optional<ImageVariant> icon_;
  StringVariant label_;
  bool show_label_ = true;
  bool enabled_ = true;

  friend class Breadcrumb;
};

/// Presents a hierarchical navigation trail with optional icons, custom separators, and automatic overflow collapsing.
///
/// The trailing item represents the current location and is non-interactive. Preceding enabled items emit `OnSelected`
/// with their zero-based index. When items exceed the available width or `MaxVisibleItems`, intermediate segments
/// collapse into an overflow button whose anchored Menu activates collapsed items with their original indices. Empty
/// item lists render cleanly with zero size.
/// @code
/// return Breadcrumb({"Home", "Projects", "HuxerUI", "main.cpp"})
///     .MaxVisibleItems(4)
///     .OnSelected([](std::size_t index) { NavigateTo(index); });
/// @endcode
class Breadcrumb final : public detail::TypedView<Breadcrumb> {
public:
  explicit Breadcrumb(std::initializer_list<StringVariant> labels) : Breadcrumb(std::vector<StringVariant>(labels)) {}
  explicit Breadcrumb(std::vector<StringVariant> labels);
  explicit Breadcrumb(std::vector<BreadcrumbItem> items);

  /// Caps the number of visible breadcrumb items (excluding the overflow button when collapsed) to at least two.
  Breadcrumb MaxVisibleItems(std::size_t maximum) &&;

  /// Replaces the default chevron separator with text (for example, `"/"`).
  Breadcrumb Separator(StringVariant text) &&;

  /// Replaces the default chevron separator with an image or vector icon.
  Breadcrumb SeparatorIcon(ImageVariant icon) &&;

  /// Sets the accessible label exposed by the Breadcrumb navigation group.
  Breadcrumb Label(StringVariant label) &&;

  /// Handles activation of an ancestor breadcrumb item (either directly or from the overflow menu).
  template <class Function> Breadcrumb OnSelected(Function&& function) && {
    return std::move(*this).On<BreadcrumbEvents::Selected>(std::forward<Function>(function));
  }

private:
  void UpdateModifier();

  std::vector<BreadcrumbItem> items_;
  std::optional<std::size_t> max_visible_items_;
  std::optional<StringVariant> separator_text_;
  std::optional<ImageVariant> separator_icon_;
  std::optional<StringVariant> label_;
};

/// Presents a controlled, non-editable finite-choice field and anchored popup.
///
/// The item factory creates both the selected presentation and popup choices. Apply a stable Key to each result when
/// items can insert, remove, or reorder.
/// @code
/// View CityPicker(State<std::size_t> selected, const std::vector<City>& cities) {
///   return Select(cities, selected, [](const City& city) { return Text(city.name).Key(city.id); })
///       .Label("City")
///       .OnChanged([selected](std::size_t index) mutable { selected = index; });
/// }
/// @endcode
class Select final : public detail::TypedView<Select> {
public:
  template <std::ranges::input_range Range, class Factory>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::invocable<Factory&, std::ranges::range_reference_t<Range>> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<Range>>, View>
  Select(Range&& items, std::size_t selected_index, Factory&& content)
      : Select(
            detail::MakeViewItemSource(std::forward<Range>(items), std::forward<Factory>(content)), selected_index
        ) {}

  template <std::ranges::input_range Range, class Factory>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::invocable<Factory&, std::ranges::range_reference_t<Range>> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<Range>>, View>
  Select(Range&& items, const State<std::size_t>& selected_index, Factory&& content)
      : Select(std::forward<Range>(items), selected_index.Get(), std::forward<Factory>(content)) {}

  template <class Range, class Factory>
    requires std::ranges::input_range<const Range&> &&
             std::invocable<Factory&, std::ranges::range_reference_t<const Range&>> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<const Range&>>, View>
  Select(const State<Range>& items, std::size_t selected_index, Factory&& content)
      : Select(items.Get(), selected_index, std::forward<Factory>(content)) {}

  template <class Range, class Factory>
    requires std::ranges::input_range<const Range&> &&
             std::invocable<Factory&, std::ranges::range_reference_t<const Range&>> &&
             std::convertible_to<std::invoke_result_t<Factory&, std::ranges::range_reference_t<const Range&>>, View>
  Select(const State<Range>& items, const State<std::size_t>& selected_index, Factory&& content)
      : Select(items.Get(), selected_index.Get(), std::forward<Factory>(content)) {}

  /// Handles a requested controlled selected-index change.
  template <class Function> Select OnChanged(Function&& function) && {
    return std::move(*this).On<SelectEvents::Changed>(std::forward<Function>(function));
  }

  /// Observes popup opening and the start of closing.
  template <class Function> Select OnExpandedChanged(Function&& function) && {
    return std::move(*this).On<SelectEvents::ExpandedChanged>(std::forward<Function>(function));
  }

  /// Sets the field label and accessible name.
  Select Label(StringVariant value) &&;

  /// Presents application-owned validation state without changing selection rules.
  Select Validation(ValidationResult value) &&;

private:
  Select(detail::ViewItemSource source, std::size_t selected_index)
      : detail::TypedView<Select>(detail::MakeSelectSpec(source, selected_index)),
        source_(std::move(source)),
        selected_index_(selected_index) {
    UpdateModifier();
  }

  void UpdateModifier();

  detail::ViewItemSource source_;
  std::size_t selected_index_ = 0;
  StringVariant label_;
  ValidationResult validation_;
};

/// Presents a controlled, localized calendar date selector.
///
/// Range endpoints are inclusive. DisabledDates affects user proposals but does not replace application-owned
/// validation or mutate the controlled value.
class DatePicker final : public detail::TypedView<DatePicker> {
public:
  explicit DatePicker(std::chrono::year_month_day value);
  explicit DatePicker(const State<std::chrono::year_month_day>& value) : DatePicker(value.Get()) {}

  /// Handles a requested controlled date change.
  template <class Function> DatePicker OnChanged(Function&& function) && {
    return std::move(*this).On<DatePickerEvents::Changed>(std::forward<Function>(function));
  }

  /// Restricts selectable dates to an inclusive range.
  DatePicker Range(std::chrono::year_month_day minimum, std::chrono::year_month_day maximum) &&;

  /// Sets the inclusive minimum selectable date.
  DatePicker Minimum(std::chrono::year_month_day value) &&;

  /// Sets the inclusive maximum selectable date.
  DatePicker Maximum(std::chrono::year_month_day value) &&;

  /// Supplies a predicate that returns true for dates that cannot be selected.
  DatePicker DisabledDates(std::function<bool(std::chrono::year_month_day)> predicate) &&;

  /// Sets the visible field label and accessible name.
  DatePicker Label(StringVariant value) &&;

  /// Presents application-owned validation state without changing selection rules.
  DatePicker Validation(ValidationResult value) &&;

private:
  void UpdateModifier();

  std::chrono::year_month_day value_;
  std::optional<std::chrono::year_month_day> minimum_;
  std::optional<std::chrono::year_month_day> maximum_;
  std::function<bool(std::chrono::year_month_day)> disabled_dates_;
  StringVariant label_;
  ValidationResult validation_;
};

/// Presents a controlled, localized clock-face selector for a local time of day.
///
/// Values are minutes since midnight in the half-open interval [0h, 24h). Step must divide one hour exactly.
class TimePicker final : public detail::TypedView<TimePicker> {
public:
  explicit TimePicker(std::chrono::minutes value);
  explicit TimePicker(const State<std::chrono::minutes>& value) : TimePicker(value.Get()) {}

  /// Handles a requested controlled time change.
  template <class Function> TimePicker OnChanged(Function&& function) && {
    return std::move(*this).On<TimePickerEvents::Changed>(std::forward<Function>(function));
  }

  /// Sets the selectable minute interval.
  TimePicker Step(std::chrono::minutes value) &&;

  /// Supplies a predicate that returns true for times that cannot be selected.
  TimePicker DisabledTimes(std::function<bool(std::chrono::minutes)> predicate) &&;

  /// Sets the visible field label and accessible name.
  TimePicker Label(StringVariant value) &&;

  /// Presents application-owned validation state without changing selection rules.
  TimePicker Validation(ValidationResult value) &&;

private:
  void UpdateModifier();

  std::chrono::minutes value_;
  std::chrono::minutes step_{1};
  std::function<bool(std::chrono::minutes)> disabled_times_;
  StringVariant label_;
  ValidationResult validation_;
};

/// Displays an image resource, vector asset, encoded image, bitmap, or ExternalTexture.
/// @code
/// return Image(images::avatar).Fit(ImageFit::Cover).Align(HorizontalAlignment::Center, VerticalAlignment::Center);
/// @endcode
class Image final : public View {
public:
  explicit Image(ImageVariant image);
  explicit Image(std::shared_ptr<ExternalTexture> texture);

  /// Selects how source content scales into the measured bounds.
  Image Fit(ImageFit fit) &&;

  /// Positions fitted content inside the bounds; Stretch is not a valid content alignment.
  Image Align(HorizontalAlignment horizontal, VerticalAlignment vertical) &&;

  /// Selects raster filtering; vector sources reject raster sampling configuration.
  Image Sampling(ImageSampling sampling) &&;

  /// Applies a color tint to vector images and vector-backed image resources.
  Image Tint(Color tint) &&;
};

/// Records platform-neutral drawing commands through a PaintContext.
/// @code
/// return Canvas([](PaintContext& context, Size size) {
///   context.DrawRect(Rect{0.0F, 0.0F, size.width, size.height}, Color::Rgb(33, 111, 219));
/// });
/// @endcode
class Canvas final : public View {
public:
  explicit Canvas(CanvasPainter painter);
};

/// Selects the themed TextField surface treatment.
enum class TextFieldVariant {
  Filled,
  Outlined,
  Standard,
  /// Leaves the surrounding surface to the parent. The editor has no themed padding or minimum height.
  /// The label remains accessible without taking up space. Placeholder and validation text remain visible.
  Plain,
};

/// Defines single-line behavior or the intrinsic visible-line range of a multiline TextField.
///
/// Parent constraints remain authoritative. Content beyond a multiline maximum remains internally scrollable.
class TextFieldLineLimits final {
public:
  /// Uses one non-wrapping line and the default non-newline input action.
  static TextFieldLineLimits SingleLine() noexcept;

  /// Enables multiline input with a minimum number of visible lines and no intrinsic maximum.
  static TextFieldLineLimits MultiLine(std::size_t minimum = 1);

  /// Enables multiline input with an inclusive intrinsic visible-line range.
  static TextFieldLineLimits MultiLine(std::size_t minimum, std::size_t maximum);

  /// Reports whether newline input and multiline layout are enabled.
  bool IsMultiline() const noexcept {
    return multiline_;
  }

  /// Returns the minimum number of intrinsic visible lines.
  std::size_t Minimum() const noexcept {
    return minimum_;
  }

  /// Returns the intrinsic visible-line maximum, or no value when unconstrained.
  std::optional<std::size_t> Maximum() const noexcept {
    return maximum_;
  }

  bool operator==(const TextFieldLineLimits&) const = default;

private:
  TextFieldLineLimits(bool multiline, std::size_t minimum, std::optional<std::size_t> maximum) noexcept
      : multiline_(multiline), minimum_(minimum), maximum_(maximum) {}

  bool multiline_ = false;
  std::size_t minimum_ = 1;
  std::optional<std::size_t> maximum_;
};

/// Presents a controlled text editor backed by a complete TextEditingValue.
///
/// The application owns text, selection, affinity, and composition. OnChanged proposes the next complete value; write
/// it back to preserve the native input session and editing state.
/// @code
/// View SearchBox(State<TextEditingValue> query) {
///   return TextField(query)
///       .Label("Search")
///       .Placeholder("Type a query")
///       .OnChanged([query](const TextEditingValue& value) mutable { query = value; })
///       .OnSubmitted([] { RunSearch(); });
/// }
/// @endcode
class TextField final : public detail::TypedView<TextField> {
public:
  explicit TextField(TextEditingValue value);
  explicit TextField(const State<TextEditingValue>& value) : TextField(value.Get()) {}

  /// Sets the field label and accessible name.
  TextField Label(StringVariant value) &&;

  /// Sets text shown when the controlled value is empty.
  TextField Placeholder(StringVariant value) &&;

  /// Adds a decorative image before the editable text.
  TextField LeadingIcon(ImageVariant icon) &&;

  /// Adds a decorative image after the editable text.
  TextField TrailingIcon(ImageVariant icon) &&;

  /// Adds an image action after the editable text with an accessible label.
  TextField TrailingIcon(ImageVariant icon, StringVariant semantic_label) &&;

  /// Selects the editor surface. Use Plain to embed the editor in a custom surface.
  TextField Variant(TextFieldVariant value) &&;

  /// Configures single-line behavior or intrinsic multiline height limits.
  TextField LineLimits(TextFieldLineLimits value) &&;

  /// Configures text direction and an optional locale override for editable text and supporting labels.
  TextField Shaping(TextShapingOptions value) &&;

  /// Sets horizontal paragraph alignment inside the editor viewport.
  TextField Align(TextAlign value) &&;

  /// Sets vertical paragraph alignment inside the editor viewport.
  TextField VerticalAlign(TextVerticalAlign value) &&;

  /// Limits accepted edits to a maximum number of grapheme clusters.
  TextField MaxLength(std::size_t value) &&;

  /// Presents application-owned validation state without filtering edits.
  TextField Validation(ValidationResult value) &&;

  /// Configures secure entry, which prevents copying or exposing the controlled text through semantics.
  TextField Secure(bool secure = true) &&;

  /// Replaces platform input configuration and synchronizes its multiline mode with LineLimits.
  TextField InputConfiguration(TextInputConfiguration configuration) &&;

  /// Handles a proposed complete editing value after text, selection, or composition changes.
  template <class Function> TextField OnChanged(Function&& function) && {
    return std::move(*this).On<TextFieldEvents::Changed>(std::forward<Function>(function));
  }

  /// Handles the configured platform submission action.
  template <class Function> TextField OnSubmitted(Function&& function) && {
    return std::move(*this).On<TextFieldEvents::Submitted>(std::forward<Function>(function));
  }

  /// Handles activation of a trailing icon configured with an accessible label.
  template <class Function> TextField OnTrailingIconClick(Function&& function) && {
    return std::move(*this).On<TextFieldEvents::TrailingIconClick>(std::forward<Function>(function));
  }

private:
  void UpdateModifier();

  TextEditingValue value_;
  StringVariant label_;
  StringVariant placeholder_;
  std::optional<ImageVariant> leading_icon_;
  std::optional<ImageVariant> trailing_icon_;
  std::optional<StringVariant> trailing_icon_semantic_label_;
  std::optional<TextFieldVariant> variant_;
  TextInputConfiguration configuration_;
  TextFieldLineLimits line_limits_ = TextFieldLineLimits::SingleLine();
  TextShapingOptions text_shaping_;
  TextAlign text_align_ = TextAlign::Leading;
  std::optional<TextVerticalAlign> text_vertical_align_;
  std::optional<std::size_t> max_length_;
  ValidationResult validation_;
};

/// Presents a controlled single-line text editor with an application-provided suggestion popup.
///
/// The application owns the complete editing value and suggestion range. Direct edits emit `OnChanged`; accepting a
/// suggestion emits `OnSelected` with its index and proposed complete replacement value.
/// @code
/// View ProjectPicker(State<TextEditingValue> query) {
///   return ComboBox(query, std::vector<std::string>{"Alpha", "Beta"})
///       .Label("Project")
///       .OnChanged([query](const TextEditingValue& value) mutable { query = value; })
///       .OnSelected([query](std::size_t, const TextEditingValue& value) mutable { query = value; });
/// }
/// @endcode
class ComboBox final : public detail::TypedView<ComboBox> {
public:
  template <std::ranges::input_range Range>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::constructible_from<StringVariant, std::ranges::range_reference_t<Range>>
  ComboBox(TextEditingValue value, Range&& suggestions)
      : ComboBox(
            std::move(value),
            detail::MakeComboBoxSuggestionSource(
                std::forward<Range>(suggestions),
                [](const auto& suggestion) { return StringVariant(suggestion); },
                [](const auto& suggestion) { return Text(StringVariant(suggestion)); }
            )
        ) {}

  template <std::ranges::input_range Range>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::constructible_from<StringVariant, std::ranges::range_reference_t<Range>>
  ComboBox(const State<TextEditingValue>& value, Range&& suggestions)
      : ComboBox(value.Get(), std::forward<Range>(suggestions)) {}

  ComboBox(TextEditingValue value, std::initializer_list<StringVariant> suggestions)
      : ComboBox(std::move(value), std::vector<StringVariant>(suggestions)) {}
  ComboBox(const State<TextEditingValue>& value, std::initializer_list<StringVariant> suggestions)
      : ComboBox(value.Get(), std::vector<StringVariant>(suggestions)) {}

  template <std::ranges::input_range Range, class TextFactory, class ContentFactory>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::invocable<TextFactory&, std::ranges::range_reference_t<Range>> &&
             std::constructible_from<
                 StringVariant,
                 std::invoke_result_t<TextFactory&, std::ranges::range_reference_t<Range>>> &&
             std::invocable<ContentFactory&, std::ranges::range_reference_t<Range>> &&
             std::convertible_to<
                 std::invoke_result_t<ContentFactory&, std::ranges::range_reference_t<Range>>,
                 View>
  ComboBox(TextEditingValue value, Range&& suggestions, TextFactory&& text, ContentFactory&& content)
      : ComboBox(
            std::move(value),
            detail::MakeComboBoxSuggestionSource(
                std::forward<Range>(suggestions), std::forward<TextFactory>(text), std::forward<ContentFactory>(content)
            )
        ) {}

  template <std::ranges::input_range Range, class TextFactory, class ContentFactory>
    requires std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>> &&
             std::invocable<TextFactory&, std::ranges::range_reference_t<Range>> &&
             std::constructible_from<
                 StringVariant,
                 std::invoke_result_t<TextFactory&, std::ranges::range_reference_t<Range>>> &&
             std::invocable<ContentFactory&, std::ranges::range_reference_t<Range>> &&
             std::convertible_to<
                 std::invoke_result_t<ContentFactory&, std::ranges::range_reference_t<Range>>,
                 View>
  ComboBox(const State<TextEditingValue>& value, Range&& suggestions, TextFactory&& text, ContentFactory&& content)
      : ComboBox(
            value.Get(), std::forward<Range>(suggestions), std::forward<TextFactory>(text),
            std::forward<ContentFactory>(content)
        ) {}

  /// Sets the field label and accessible name.
  ComboBox Label(StringVariant value) &&;

  /// Sets text shown when the controlled value is empty.
  ComboBox Placeholder(StringVariant value) &&;

  /// Adds an image before the editable text.
  ComboBox LeadingIcon(ImageVariant icon) &&;

  /// Replaces the decorative dropdown indicator shown after the editable text.
  ComboBox TrailingIcon(ImageVariant icon) &&;

  /// Selects a TextField visual variant without changing popup behavior.
  ComboBox Variant(TextFieldVariant value) &&;

  /// Sets horizontal text alignment inside the field.
  ComboBox Align(TextAlign value) &&;

  /// Limits direct edits to a maximum number of grapheme clusters.
  ComboBox MaxLength(std::size_t value) &&;

  /// Presents application-owned validation state without filtering suggestions.
  ComboBox Validation(ValidationResult value) &&;

  /// Configures the single-line, non-secure, editable platform input session.
  ComboBox InputConfiguration(TextInputConfiguration configuration) &&;

  /// Sets non-interactive popup content used only when the suggestion range is empty.
  ComboBox EmptyContent(std::function<View()> content) &&;

  /// Handles a proposed complete editing value after direct text input.
  template <class Function> ComboBox OnChanged(Function&& function) && {
    return std::move(*this).On<ComboBoxEvents::Changed>(std::forward<Function>(function));
  }

  /// Handles an accepted suggestion index and its proposed complete replacement value.
  template <class Function> ComboBox OnSelected(Function&& function) && {
    return std::move(*this).On<ComboBoxEvents::Selected>(std::forward<Function>(function));
  }

  /// Handles submission when no active suggestion is accepted.
  template <class Function> ComboBox OnSubmitted(Function&& function) && {
    return std::move(*this).On<ComboBoxEvents::Submitted>(std::forward<Function>(function));
  }

  /// Handles actual suggestion-popup open and close transitions without controlling them.
  template <class Function> ComboBox OnExpandedChanged(Function&& function) && {
    return std::move(*this).On<ComboBoxEvents::ExpandedChanged>(std::forward<Function>(function));
  }

private:
  ComboBox(TextEditingValue value, detail::ComboBoxSuggestionSource source)
      : detail::TypedView<ComboBox>(detail::MakeComboBoxSpec(source, value)), value_(std::move(value)),
        source_(std::move(source)) {
    UpdateModifier();
  }

  void UpdateModifier();

  TextEditingValue value_;
  detail::ComboBoxSuggestionSource source_;
  StringVariant label_;
  StringVariant placeholder_;
  std::optional<ImageVariant> leading_icon_;
  std::optional<ImageVariant> trailing_icon_;
  std::optional<TextFieldVariant> variant_;
  TextAlign text_align_ = TextAlign::Leading;
  std::optional<std::size_t> max_length_;
  ValidationResult validation_;
  TextInputConfiguration configuration_;
  std::function<View()> empty_content_;
};

/// Presents an independently controlled checked value, optionally with a label.
/// @code
/// return Checkbox("Remember me", remembered)
///     .OnChanged([remembered](bool checked) mutable { remembered = checked; });
/// @endcode
class Checkbox final : public detail::TypedView<Checkbox> {
public:
  explicit Checkbox(bool checked);
  explicit Checkbox(const State<bool>& checked) : Checkbox(checked.Get()) {}
  Checkbox(StringVariant label, bool checked);
  Checkbox(StringVariant label, const State<bool>& checked) : Checkbox(std::move(label), checked.Get()) {}

  /// Shows a dash and exposes a mixed check state while value is true.
  /// Activation still proposes the inverse of the supplied checked value. The owner controls both values.
  Checkbox Indeterminate(bool value = true) &&;

  /// Handles a requested controlled checked-state change.
  template <class Function> Checkbox OnChanged(Function&& function) && {
    return std::move(*this).On<ToggleEvents::Changed>(std::forward<Function>(function));
  }
};

/// Presents one controlled choice intended for an application-owned mutually exclusive group.
///
/// RadioButton emits a boolean proposal but does not create or own a group selection model.
class RadioButton final : public detail::TypedView<RadioButton> {
public:
  explicit RadioButton(bool selected);
  explicit RadioButton(const State<bool>& selected) : RadioButton(selected.Get()) {}
  RadioButton(StringVariant label, bool selected);
  RadioButton(StringVariant label, const State<bool>& selected) : RadioButton(std::move(label), selected.Get()) {}

  /// Handles a requested controlled selected-state change.
  template <class Function> RadioButton OnChanged(Function&& function) && {
    return std::move(*this).On<ToggleEvents::Changed>(std::forward<Function>(function));
  }
};

/// Presents a controlled on/off setting, optionally with a label.
class Switch final : public detail::TypedView<Switch> {
public:
  explicit Switch(bool checked);
  explicit Switch(const State<bool>& checked) : Switch(checked.Get()) {}
  Switch(StringVariant label, bool checked);
  Switch(StringVariant label, const State<bool>& checked) : Switch(std::move(label), checked.Get()) {}

  /// Handles a requested controlled checked-state change.
  template <class Function> Switch OnChanged(Function&& function) && {
    return std::move(*this).On<ToggleEvents::Changed>(std::forward<Function>(function));
  }
};

/// Displays circular progress.
///
/// The parameterless form is indeterminate. A float or State value is determinate and is normalized by the component.
class ProgressCircle final : public detail::TypedView<ProgressCircle> {
public:
  ProgressCircle();
  explicit ProgressCircle(float progress);
  explicit ProgressCircle(const State<float>& progress) : ProgressCircle(progress.Get()) {}
};

/// Displays linear progress.
///
/// The parameterless form is indeterminate. A float or State value is determinate and is normalized by the component.
class ProgressBar final : public detail::TypedView<ProgressBar> {
public:
  ProgressBar();
  explicit ProgressBar(float progress);
  explicit ProgressBar(const State<float>& progress) : ProgressBar(progress.Get()) {}
};

/// Presents a controlled continuous value with optional range and step constraints.
/// @code
/// return Slider(volume)
///     .Range(0.0F, 100.0F)
///     .Step(5.0F)
///     .OnChanged([volume](float value) mutable { volume = value; });
/// @endcode
class Slider final : public detail::TypedView<Slider> {
public:
  explicit Slider(float value);
  explicit Slider(const State<float>& value) : Slider(value.Get()) {}

  /// Sets the finite increasing value range.
  Slider Range(float minimum, float maximum) &&;

  /// Quantizes interaction proposals to a positive finite step from the range minimum.
  Slider Step(float step) &&;

  /// Handles a requested controlled value change.
  template <class Function> Slider OnChanged(Function&& function) && {
    return std::move(*this).On<SliderEvents::Changed>(std::forward<Function>(function));
  }

  /// Observes the displayed controlled value at the start of an adjustment.
  template <class Function> Slider OnStarted(Function&& function) && {
    return std::move(*this).On<SliderEvents::Started>(std::forward<Function>(function));
  }

  /// Handles the final proposal; key repeats commit independently and pointer clicks may commit unchanged values.
  template <class Function> Slider OnCommitted(Function&& function) && {
    return std::move(*this).On<SliderEvents::Committed>(std::forward<Function>(function));
  }

  /// Observes pointer adjustment cancellation without automatic rollback or a guaranteed event on unmount.
  template <class Function> Slider OnCanceled(Function&& function) && {
    return std::move(*this).On<SliderEvents::Canceled>(std::forward<Function>(function));
  }

private:
  void UpdateModifier();

  float value_ = 0.0F;
  float minimum_ = 0.0F;
  float maximum_ = 1.0F;
  std::optional<float> step_;
};

/// Presents a controlled continuous interval with two non-crossing thumbs and optional range, step, and separation
/// constraints.
///
/// Reuses `SliderStyle` from the active theme. Finite ordered inputs (`start <= end`) outside `[minimum, maximum]` are
/// clamped for display and interaction; non-finite values, `start > end`, non-increasing bounds, non-positive steps, or
/// invalid separation throw `std::invalid_argument`.
/// @code
/// return RangeSlider(min_price, max_price)
///     .Range(0.0F, 100.0F)
///     .Step(5.0F)
///     .MinSeparation(10.0F)
///     .OnChanged([min_price, max_price](float start, float end) mutable {
///       min_price = start;
///       max_price = end;
///     });
/// @endcode
class RangeSlider final : public detail::TypedView<RangeSlider> {
public:
  RangeSlider(float start, float end);
  RangeSlider(const State<float>& start, const State<float>& end) : RangeSlider(start.Get(), end.Get()) {}
  RangeSlider(const State<float>& start, float end) : RangeSlider(start.Get(), end) {}
  RangeSlider(float start, const State<float>& end) : RangeSlider(start, end.Get()) {}

  /// Sets the finite increasing value range.
  RangeSlider Range(float minimum, float maximum) &&;

  /// Quantizes interaction proposals to a positive finite step from the range minimum.
  RangeSlider Step(float step) &&;

  /// Sets the non-negative finite minimum distance kept between start and end thumbs.
  RangeSlider MinSeparation(float separation) &&;

  /// Overrides the accessible label exposed by the start thumb.
  RangeSlider StartLabel(StringVariant label) &&;

  /// Overrides the accessible label exposed by the end thumb.
  RangeSlider EndLabel(StringVariant label) &&;

  /// Handles a requested controlled start and end value change.
  template <class Function> RangeSlider OnChanged(Function&& function) && {
    return std::move(*this).On<RangeSliderEvents::Changed>(std::forward<Function>(function));
  }

  /// Observes the displayed controlled start and end values at the start of an adjustment.
  template <class Function> RangeSlider OnStarted(Function&& function) && {
    return std::move(*this).On<RangeSliderEvents::Started>(std::forward<Function>(function));
  }

  /// Handles the final proposal; key repeats commit independently and pointer clicks may commit unchanged values.
  template <class Function> RangeSlider OnCommitted(Function&& function) && {
    return std::move(*this).On<RangeSliderEvents::Committed>(std::forward<Function>(function));
  }

  /// Observes pointer adjustment cancellation without automatic rollback or a guaranteed event on unmount.
  template <class Function> RangeSlider OnCanceled(Function&& function) && {
    return std::move(*this).On<RangeSliderEvents::Canceled>(std::forward<Function>(function));
  }

private:
  void UpdateModifier();

  float start_ = 0.0F;
  float end_ = 1.0F;
  float minimum_ = 0.0F;
  float maximum_ = 1.0F;
  std::optional<float> step_;
  float min_separation_ = 0.0F;
  std::optional<StringVariant> start_label_;
  std::optional<StringVariant> end_label_;
};

/// Selects how SpinBox arranges its increment and decrement buttons.
enum class SpinBoxButtonPlacement {
  /// Stacks increment above decrement on the trailing side of the field.
  Compact,
  /// Places decrement on the leading side and increment on the trailing side.
  Split,
  /// Hides step buttons while keeping keyboard, semantic, and optional wheel stepping active.
  Hidden,
};

/// Presents a controlled numeric input with step buttons, keyboard stepping, and optional affixes.
///
/// The application owns the authoritative double value. Finite out-of-range values are clamped to `[minimum, maximum]`
/// for display and stepping, while non-finite inputs, inverted bounds, non-positive steps, and `decimals > 15` throw
/// `std::invalid_argument`. Direct text edits remain in a mounted draft until confirmed with Enter, focus loss, or
/// stepping; Escape reverts an uncommitted draft.
/// @code
/// return SpinBox(font_size)
///     .Label("Font size")
///     .Range(8.0, 72.0)
///     .Step(1.0)
///     .Decimals(0)
///     .Suffix("px")
///     .OnChanged([font_size](double value) mutable { font_size = value; });
/// @endcode
class SpinBox final : public detail::TypedView<SpinBox> {
public:
  explicit SpinBox(double value);
  explicit SpinBox(const State<double>& value) : SpinBox(value.Get()) {}

  /// Sets the field label and accessible name.
  SpinBox Label(StringVariant value) &&;

  /// Sets text shown when the draft is cleared during editing.
  SpinBox Placeholder(StringVariant value) &&;

  /// Sets the inclusive finite value range.
  SpinBox Range(double minimum, double maximum) &&;

  /// Sets the inclusive finite lower bound.
  SpinBox Minimum(double minimum) &&;

  /// Sets the inclusive finite upper bound.
  SpinBox Maximum(double maximum) &&;

  /// Sets the positive finite increment applied by step buttons, arrow keys, and wheel stepping.
  SpinBox Step(double step) &&;

  /// Sets the positive finite increment applied by PageUp and PageDown; defaults to ten times Step.
  SpinBox PageStep(double step) &&;

  /// Fixes the displayed fractional digit count (0 through 15) and rounds committed/stepped values to that precision.
  SpinBox Decimals(unsigned int digits) &&;

  /// Sets non-editable text displayed before the numeric value inside the field.
  SpinBox Prefix(StringVariant value) &&;

  /// Sets non-editable text displayed after the numeric value inside the field.
  SpinBox Suffix(StringVariant value) &&;

  /// Selects a TextField visual variant for the outer field surface.
  SpinBox Variant(TextFieldVariant value) &&;

  /// Sets horizontal alignment of the numeric text inside the input viewport.
  SpinBox Align(TextAlign value) &&;

  /// Overrides the themed step-button placement.
  SpinBox ButtonPlacement(SpinBoxButtonPlacement placement) &&;

  /// Wraps between minimum and maximum when stepping past a finite range boundary.
  SpinBox Wrap(bool wrap = true) &&;

  /// Enables stepping with the mouse wheel while the field holds keyboard focus.
  SpinBox WheelStep(bool enabled = true) &&;

  /// Presents application-owned validation state without filtering edits.
  SpinBox Validation(ValidationResult value) &&;

  /// Handles a requested controlled numeric value change.
  template <class Function> SpinBox OnChanged(Function&& function) && {
    return std::move(*this).On<SpinBoxEvents::Changed>(std::forward<Function>(function));
  }

  /// Handles the final constrained numeric proposal after committing an edit or finishing a step interaction.
  template <class Function> SpinBox OnCommitted(Function&& function) && {
    return std::move(*this).On<SpinBoxEvents::Committed>(std::forward<Function>(function));
  }

private:
  void UpdateModifier();

  double value_ = 0.0;
  std::optional<double> minimum_;
  std::optional<double> maximum_;
  double step_ = 1.0;
  std::optional<double> page_step_;
  std::optional<unsigned int> decimals_;
  StringVariant label_;
  StringVariant placeholder_;
  StringVariant prefix_;
  StringVariant suffix_;
  std::optional<TextFieldVariant> variant_;
  TextAlign text_align_ = TextAlign::Leading;
  std::optional<SpinBoxButtonPlacement> button_placement_;
  bool wrap_ = false;
  bool wheel_step_ = false;
  ValidationResult validation_;
};

namespace detail {

/// Source metadata emitted by hcg for an instrumented composable definition.
struct ProfileSource {
  std::string_view function;
  std::string_view file;
  std::size_t line = 0;

  bool operator==(const ProfileSource&) const = default;
};

} // namespace detail

/// Establishes an independently recomposable child declaration from a copyable factory and captured arguments.
///
/// Prefer ordinary composable functions for reusable UI. Scope is useful when a declaration explicitly needs a child
/// composition boundary or must defer creation until that boundary composes.
/// @code
/// return Scope([](UserId id) { return UserCard(id); }, user_id);
/// @endcode
class Scope final : public View {
public:
  explicit Scope(std::function<View()> factory);

  /// Constructs a scope with hcg-generated metadata. The source strings must have static storage duration.
  Scope(detail::ProfileSource source, std::function<View()> factory);

  template <class Factory, class... Arguments>
    requires detail::ViewFactoryFor<Factory, Arguments...>
  explicit Scope(Factory&& factory, Arguments&&... arguments)
      : Scope(detail::BindViewFactory(std::forward<Factory>(factory), std::forward<Arguments>(arguments)...)) {}
};

/// Enables retained selection, Copy, and Select All across descendant static Text nodes.
///
/// SelectionArea does not create an editable text input session.
/// @code
/// return SelectionArea(Column {Text("First paragraph"), Text("Second paragraph")});
/// @endcode
class SelectionArea final : public View {
public:
  explicit SelectionArea(View content);

  /// Supplies an immutable logical document, including paragraphs outside a virtual viewport.
  /// Unbound Text descendants are excluded. Publish source and Text values from the same block snapshots.
  /// @param source Read-only snapshot. A null pointer restores automatic descendant discovery.
  SelectionArea Source(std::shared_ptr<const TextSelectionSource> source) &&;
};

/// Consumes remaining main-axis space inside compatible Row and Column layouts.
class Spacer final : public View {
public:
  Spacer();
};

/// Measures and places children vertically in declaration order.
class Column final : public Layout<Column> {
public:
  using Layout::Layout;

  /// Implements Column measurement for UiWindow and custom layout composition.
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints);
};

/// Measures and places children horizontally in declaration order.
class Row final : public Layout<Row> {
public:
  using Layout::Layout;

  /// Implements Row measurement for UiWindow and custom layout composition.
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints);
};

/// Proposes the complete configuration of one pane after a separator adjustment.
struct SplitChange {
  /// Index in the current flattened nonempty child order, excluding separators.
  std::size_t index = 0;
  /// Proposed Frame; bounds and cross-axis fields retain their declared values.
  Frame frame{};
  /// Proposed growth weight, with zero selecting preferred or natural sizing.
  Grow grow{0.0F};
};

/// Arranges controlled, resizable panes along one axis, using their Frame and Grow modifiers.
///
/// Separators emit proposals; only owner writeback changes pane sizes. Use stable keys for dynamic stateful panes.
class SplitLayout final : public detail::TypedView<SplitLayout> {
public:
  /// Creates a horizontal split; empty Views are ignored and fewer than two panes have no separator.
  explicit SplitLayout(std::vector<View> children);
  SplitLayout(std::initializer_list<View> children) : SplitLayout(std::vector<View>(children)) {}

  template <class... Children>
    requires((detail::ViewChild<Children> && ...) &&
             !(sizeof...(Children) == 1 && (std::same_as<std::remove_cvref_t<Children>, SplitLayout> && ...)))
  explicit SplitLayout(Children&&... children)
      : SplitLayout(detail::CollectChildren(std::forward<Children>(children)...)) {}

  /// Selects the pane arrangement and resize axis. Defaults to Horizontal.
  SplitLayout Orientation(Axis axis) &&;

  /// Shows lines between panes using DividerStyle by default. Hiding them removes the gaps and preserves resizing.
  SplitLayout ShowSeparators(bool show) &&;

  /// Handles one resize proposal. Apply entries together; indices belong to this callback's child order.
  /// Write back both Frame and Grow: a proposal may coordinate other panes or convert growth to fixed sizing.
  /// Programmatic sizing and window resizing do not emit this event; ignored proposals leave sizes unchanged.
  template <class Function> SplitLayout OnChanged(Function&& function) && {
    return std::move(*this).On<SplitEvents::Changed>(std::forward<Function>(function));
  }

private:
  void UpdateConfiguration();

  std::vector<View> children_;
  Axis axis_ = Axis::Horizontal;
  bool show_separators_ = true;
};

/// Tab placements insert within the target's group. Edge placements put the panel in a new pane beside that group.
enum class DockPlacement {
  TabBefore,
  TabAfter,
  Left,
  Right,
  Top,
  Bottom,
};

/// Describes one proposed panel transfer to a different DockLayout in the same workspace.
struct DockTransferRequest {
  /// Places the transferred panel relative to an existing panel in the receiving layout.
  struct Target {
    /// ID of the existing panel that anchors the placement.
    std::string panel_id;
    /// Insertion or split relative to the anchor's group.
    DockPlacement placement = DockPlacement::TabAfter;
  };

  /// ID of the panel to move.
  std::string panel_id;
  /// Workspace-local ID of the layout that currently contains the panel.
  std::string source_layout_id;
  /// Workspace-local ID of the receiving layout.
  std::string target_layout_id;
  /// Placement in the receiving layout. An empty value requests its first tab group.
  std::optional<Target> target;
};

/// Describes the ordered splits, tab groups, and sizing of a DockLayout.
///
/// Panel IDs are nonempty and unique throughout the tree. Select(), Remove(), and Dock() return new values.
/// Spans, string views, and references borrow from the source tree and are valid while it stays alive and unchanged.
class DockTree final {
public:
  /// Creates a tree with no panels.
  DockTree() = default;

  /// Creates a nonempty tab group. An empty selected ID selects the first panel.
  /// @throws std::invalid_argument If the group is empty, IDs are empty or repeated, or a specified selection
  /// is absent.
  static DockTree Tabs(std::vector<std::string> panels, std::string selected = {});

  /// Creates a split from children in layout order.
  /// @throws std::invalid_argument If the axis is invalid, there are fewer than two children, any child is empty,
  /// or a panel ID appears in multiple children.
  static DockTree Split(Axis axis, std::vector<DockTree> children);

  /// Applies Frame and Grow from left to right. Each Frame replaces only populated fields.
  /// The last Grow sets the weight.
  /// @throws std::invalid_argument If a merged Frame or Grow factor is invalid under the View sizing rules.
  template <class... Modifiers>
    requires((std::same_as<std::remove_cvref_t<Modifiers>, Frame> ||
              std::same_as<std::remove_cvref_t<Modifiers>, Grow>) && ...)
  DockTree With(Modifiers&&... modifiers) && {
    (ApplySizing(modifiers), ...);
    return std::move(*this);
  }

  /// Returns the size preferences and bounds for the whole region, including the tab strip for a tab group.
  const Frame& GetFrame() const noexcept { return frame_; }

  /// Returns the region's weight in its parent layout.
  Grow GetGrow() const noexcept { return grow_; }

  bool Empty() const noexcept;

  /// Searches all tab groups in this subtree for the panel ID.
  bool Contains(std::string_view panel) const;

  /// Returns the ordered panel IDs of a tab group, or an empty span for other nodes.
  std::span<const std::string> Panels() const noexcept;

  /// Returns the active panel ID of a tab group, or an empty string for other nodes.
  std::string_view Selected() const noexcept;

  /// Returns the split axis, or nullopt for an empty tree or tab group.
  std::optional<Axis> SplitAxis() const noexcept;

  /// Returns the ordered regions of a split, or an empty span for other nodes.
  std::span<const DockTree> Children() const noexcept;

  /// Selects an existing panel in its group.
  /// @throws std::invalid_argument If the panel ID is absent.
  [[nodiscard]] DockTree Select(std::string_view panel) const;

  /// Removes a panel. An absent ID returns the same tree value.
  ///
  /// If other tabs remain, removing the selected tab selects the next tab or the previous one at the end.
  /// Empty groups disappear. A split with one remaining child passes its Frame and Grow to that child.
  [[nodiscard]] DockTree Remove(std::string_view panel) const;

  /// Moves or inserts a panel relative to an existing target ID and selects it in the destination group.
  ///
  /// An edge placement gives the new split the target region's Frame and Grow and starts its children
  /// with equal Grow weights. Docking a panel before or after itself returns the same tree value, as does
  /// docking it beside its own single-panel group.
  /// @throws std::invalid_argument If the panel ID is empty, the target is absent, or the placement is invalid.
  [[nodiscard]] DockTree Dock(std::string panel, std::string_view target, DockPlacement placement) const;

  bool operator==(const DockTree&) const = default;

private:
  struct TabGroup {
    std::vector<std::string> panels;
    std::size_t selected = 0;
    bool operator==(const TabGroup&) const = default;
  };
  struct SplitGroup {
    Axis axis;
    std::vector<DockTree> children;
    bool operator==(const SplitGroup&) const = default;
  };

  void ApplySizing(const Frame& frame);

  void ApplySizing(Grow grow);

  template <class Tree> static Tree* FindGroup(Tree& tree, std::string_view panel);

  bool RemovePanel(std::string_view panel);

  Frame frame_{};
  Grow grow_{0.0F};
  std::variant<std::monostate, TabGroup, SplitGroup> content_;

  friend struct detail::DockConfiguration;
};

/// Declares the title and retained content associated with a stable dock panel ID.
class DockItem final {
public:
  /// Associates a title and View with the ID used by DockTree.
  /// @throws std::invalid_argument If the ID or content is empty, or the title is a blank literal.
  DockItem(std::string id, StringVariant title, View content);

  /// Controls the tab's close button and menu command. Defaults to true.
  /// Use DockTree::Remove() for programmatic removal regardless of this setting.
  DockItem Closable(bool closable) &&;

private:
  std::string id_;
  StringVariant title_;
  View content_;
  bool closable_ = true;

  friend struct detail::DockConfiguration;
};

/// Describes a panel in the current tab bar, in DockTree order. Strings are borrowed for the tab bar factory call.
struct DockTabBarItem {
  std::string_view id;
  std::string_view title;
  bool closable = true;
};

namespace detail {

struct DockTabBarBinding;

} // namespace detail

/// Provides the panel declarations and docking bindings for one group during tab bar composition.
/// Use the context only during the factory call. Returned Views retain their own bindings.
class DockTabBarContext final {
public:
  DockTabBarContext(const DockTabBarContext&) = delete;
  DockTabBarContext& operator=(const DockTabBarContext&) = delete;

  /// Returns the panels in visual docking order, including inactive panels.
  std::span<const DockTabBarItem> Items() const noexcept;

  /// Returns the selected panel ID in this group.
  std::string_view Selected() const noexcept;

  /// Builds the standard tab bar with built-in selection, closing, keyboard navigation, and drop targets.
  View DefaultBar() const;

  /// Binds the given View as the drag source for a panel in this group. Ordinary click handlers are preserved.
  /// @throws std::invalid_argument If the ID is absent from this group or the View is empty.
  View BindTabDrag(std::string_view panel_id, View view) const;

  /// Uses the View's left and right halves as insertion targets before and after the given panel.
  /// @throws std::invalid_argument If the ID is absent from this group or the View is empty.
  View BindTabDrop(std::string_view panel_id, View view) const;

private:
  explicit DockTabBarContext(const detail::DockTabBarBinding& binding) : binding_(binding) {}

  const detail::DockTabBarBinding& binding_;

  friend struct detail::DockConfiguration;
};

/// Presents a controlled docking workspace with retained, keyed panel content.
///
/// Each tab group lays out its selected panel. Keeping a DockItem declaration retains compatible mounted content
/// across tab changes, moves within this layout, and removal from the tree. Transferring to another layout mounts its
/// own content. Keep document data in shared application state when it must survive a transfer.
class DockLayout final : public detail::TypedView<DockLayout> {
public:
  /// Creates a workspace and applies the tree root's Frame and Grow as View modifiers.
  /// @throws std::invalid_argument If an item is invalid, item IDs repeat, or a tree ID has no declaration.
  DockLayout(std::vector<DockItem> items, DockTree tree);

  /// Builds the bar above each group's panel content. Return an empty View to leave the slot hidden.
  /// Custom bars own selection, closing, and keyboard and accessibility behavior. Only their explicitly bound
  /// drop targets accept docking within the bar. An empty factory restores the built-in tabs for every group.
  DockLayout TabBar(std::function<View(const DockTabBarContext&)> factory) &&;

  /// Shows lines at all splits using DividerStyle by default. Hiding them removes the gaps and preserves resizing.
  DockLayout ShowSeparators(bool show) &&;

  /// Allows panel transfers between layouts that share a workspace ID in the same application.
  /// Use a stable, distinct layout ID for each participating DockLayout. A receiving layout must handle
  /// DockEvents::TransferRequested. Bind DockEvents::DetachRequested to opt into releases outside the application.
  /// @throws std::invalid_argument If either ID is empty.
  DockLayout Workspace(std::string workspace_id, std::string layout_id) &&;

  /// Handles DockEvents::Changed proposals from selection, closing, resizing, and moves within this layout.
  template <class Function> DockLayout OnChanged(Function&& function) && {
    return std::move(*this).On<DockEvents::Changed>(std::forward<Function>(function));
  }

private:
  void SetConfiguration(std::shared_ptr<const detail::DockConfiguration> configuration);

  std::shared_ptr<const detail::DockConfiguration> configuration_;
};

/// Places children in wrapping lines according to the configured Flow modifiers.
class Flow final : public Layout<Flow> {
public:
  using Layout::Layout;

  /// Implements Flow measurement for UiWindow and custom layout composition.
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints);
};

/// Overlays children in declaration order within shared bounds.
class Stack final : public Layout<Stack> {
public:
  using Layout::Layout;

  /// Implements Stack measurement for UiWindow and custom layout composition.
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints);
};

/// Retains all declared pages while measuring and presenting only the controlled selected page.
///
/// Use stable page order and keep the selected index within the non-empty page range.
class IndexedPages final : public Layout<IndexedPages> {
public:
  IndexedPages(std::initializer_list<View> pages, std::size_t selected_index)
      : IndexedPages(std::vector<View>(pages), selected_index) {}
  IndexedPages(std::initializer_list<View> pages, const State<std::size_t>& selected_index)
      : IndexedPages(std::vector<View>(pages), selected_index.Get()) {}
  IndexedPages(std::vector<View> pages, std::size_t selected_index);
  IndexedPages(std::vector<View> pages, const State<std::size_t>& selected_index)
      : IndexedPages(std::move(pages), selected_index.Get()) {}

  /// Implements selected-page measurement for UiWindow.
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints);
};

/// Retains peer pages while presenting controlled animated and directly draggable paging.
///
/// The selected index remains application-owned. Direct manipulation proposes one adjacent index through OnChanged,
/// while programmatic selected-index changes animate without emitting Changed. Settled observes completed movement.
class Pager final : public detail::TypedView<Pager> {
public:
  Pager(std::initializer_list<View> pages, std::size_t selected_index)
      : Pager(std::vector<View>(pages), selected_index) {}
  Pager(std::initializer_list<View> pages, const State<std::size_t>& selected_index)
      : Pager(std::vector<View>(pages), selected_index.Get()) {}
  Pager(std::vector<View> pages, std::size_t selected_index);
  Pager(std::vector<View> pages, const State<std::size_t>& selected_index)
      : Pager(std::move(pages), selected_index.Get()) {}

  /// Selects the paging axis.
  Pager ScrollAxis(Axis axis) &&;

  /// Applies an additional direction inversion after the natural layout direction is resolved.
  Pager Reverse(bool reverse = true) &&;

  /// Enables pointer drags and continuous scroll gestures for paging. Wheel updates never turn pages.
  /// Disabling gestures preserves controlled selection and accessibility actions.
  Pager DragEnabled(bool enabled) &&;

  /// Handles a requested controlled selected-index change.
  template <class Function> Pager OnChanged(Function&& function) && {
    return std::move(*this).On<PagerEvents::Changed>(std::forward<Function>(function));
  }

  /// Observes the displayed index after movement and layout settle, including rebound to the same index.
  template <class Function> Pager OnSettled(Function&& function) && {
    return std::move(*this).On<PagerEvents::Settled>(std::forward<Function>(function));
  }

private:
  void UpdateBehavior();

  std::size_t selected_index_ = 0;
  std::size_t page_count_ = 0;
  Axis axis_ = Axis::Horizontal;
  bool reverse_ = false;
  bool drag_enabled_ = true;
};

/// Coordinates leading-edge pull, refresh indication, and controlled refresh state around one content View.
///
/// The application owns `refreshing`. An armed direct pull or accessibility action emits OnRefresh; changing the
/// controlled value programmatically never emits an event.
class RefreshBox final : public detail::TypedView<RefreshBox> {
public:
  RefreshBox(View content, bool refreshing);
  RefreshBox(View content, const State<bool>& refreshing) : RefreshBox(std::move(content), refreshing.Get()) {}

  /// Handles a requested refresh without making the event system aware of asynchronous work.
  template <class Function> RefreshBox OnRefresh(Function&& function) && {
    return std::move(*this).On<RefreshEvents::Requested>(std::forward<Function>(function));
  }
};

/// Makes one ordinary content subtree scrollable within a clipped viewport.
///
/// ScrollView owns clipping, direct drag, wheel and trackpad consumption, nested scrolling, fling, overscroll, focus
/// reveal, and semantic scrolling through the shared scroll state.
/// @code
/// return ScrollView(Column {Header(), Content()}.With(Spacing(12.0F)))
///     .ScrollAxis(Axis::Vertical)
///     .Controller(scroll_controller);
/// @endcode
class ScrollView final : public detail::TypedView<ScrollView> {
public:
  explicit ScrollView(View content);

  /// Selects one scrolling axis. The default is vertical.
  ScrollView ScrollAxis(Axis axis) &&;

  /// Enables horizontal and vertical scrolling in the same viewport.
  ScrollView ScrollBothAxes() &&;

  /// Connects a stable controller to the selected single axis.
  ScrollView Controller(huxerui::ScrollController controller) &&;

  /// Connects a stable controller to one axis selected by ScrollBothAxes(). Use a distinct controller for each axis.
  ScrollView Controller(Axis axis, huxerui::ScrollController controller) &&;

  /// Raises the content's minimum extent along every enabled scroll axis.
  /// Uses the bounded viewport extent or the incoming minimum on an unbounded axis.
  /// Larger content can still scroll normally.
  ScrollView FillViewport() &&;
};

/// Virtualizes a one-dimensional logical item source with fixed, estimated, or measured item extents.
/// @code
/// return VirtualList(records, [](const Record& record) {
///   return RecordRow(record).Key(record.id);
/// });
/// @endcode
class VirtualList final : public VirtualLayout<VirtualList> {
public:
  using VirtualLayout::VirtualLayout;

  /// Selects the scrolling and placement axis.
  VirtualList ScrollAxis(Axis axis) &&;

  /// Uses one positive fixed extent for every logical item.
  VirtualList ItemExtent(float extent) &&;

  /// Supplies a positive initial extent estimate for variable-size items.
  VirtualList EstimatedItemExtent(float extent) &&;

  /// Sets the non-negative offscreen extent retained around the viewport.
  VirtualList CacheExtent(float extent) &&;

  /// Implements virtual range measurement and placement for UiWindow.
  static VirtualLayoutResult Measure(VirtualLayoutContext& context, ViewNode& node, Constraints constraints);

  /// Resolves the content offset required to align a logical item in the viewport.
  static std::optional<float>
  ScrollOffsetForItem(ViewNode& node, std::size_t index, ScrollAlignment alignment, float viewport_extent);
};

/// Virtualizes a vertically scrolling grid with adaptive or fixed columns and optional item spans.
/// @code
/// return VirtualGrid(items, [](const Item& item) { return Tile(item).Key(item.id); })
///     .Columns(GridColumns::Adaptive(160.0F))
///     .EstimatedRowExtent(120.0F)
///     .ColumnSpacing(12.0F)
///     .RowSpacing(12.0F);
/// @endcode
class VirtualGrid final : public VirtualLayout<VirtualGrid> {
public:
  using VirtualLayout::VirtualLayout;

  /// Selects fixed-count or adaptive column geometry.
  VirtualGrid Columns(GridColumns columns) &&;

  /// Uses one positive fixed extent for every grid row.
  VirtualGrid RowExtent(float extent) &&;

  /// Supplies a positive initial estimate for variable row extents.
  VirtualGrid EstimatedRowExtent(float extent) &&;

  /// Sets non-negative spacing between rows.
  VirtualGrid RowSpacing(float spacing) &&;

  /// Sets non-negative spacing between columns.
  VirtualGrid ColumnSpacing(float spacing) &&;

  /// Sets the non-negative offscreen extent retained around the viewport.
  VirtualGrid CacheExtent(float extent) &&;

  /// Assigns each item a positive span that is clamped to the resolved column count.
  VirtualGrid ItemSpans(std::vector<std::size_t> spans) &&;

  /// Implements virtual grid range measurement and placement for UiWindow.
  static VirtualLayoutResult Measure(VirtualLayoutContext& context, ViewNode& node, Constraints constraints);

  /// Resolves the content offset required to align a logical item row in the viewport.
  static std::optional<float>
  ScrollOffsetForItem(ViewNode& node, std::size_t index, ScrollAlignment alignment, float viewport_extent);
};

/// Application-owned meaning and state of one tree item.
struct TreeItemInfo {
  /// Nonempty accessible name resolved for the logical item.
  StringVariant label;
  /// Controls pointer, keyboard, and semantic actions for the item and its expanded descendants.
  bool enabled = true;
  /// Declares whether the item owns a controlled disclosure state and may expose children.
  bool expandable = false;
  /// Controlled disclosure state; true requires expandable to also be true.
  bool expanded = false;
  /// Absence makes the item nonselectable; false and true enable controlled selection.
  std::optional<bool> selected{};
};

namespace detail {

enum class TreeItemAction { Expansion, Selection, Activation };

struct TreeItemDeclaration {
  View content;
  TreeItemInfo info;
  std::size_t parent = static_cast<std::size_t>(-1);
  std::function<void(const EventEmitter&, TreeItemAction, bool)> dispatch;
  std::function<View(bool)> disclosure;
};

struct TreeConfiguration {
  static const ModifierDescriptor& Descriptor();
  std::function<std::vector<TreeItemDeclaration>()> items;
  StringVariant label;
  std::optional<ImageVariant> disclosure_icon;
  bool has_custom_disclosure = false;
  std::optional<float> item_extent;
  std::optional<float> item_spacing;
  std::optional<float> item_inset;
  float cache_extent = 0.0F;
  std::optional<bool> show_disclosure;
  std::optional<bool> show_focus_indicator;
  std::optional<bool> show_indent_guides;
  bool expand_on_single_click = false;
  std::optional<ScrollController> controller;
  std::shared_ptr<const TreeViewStyle> style;
};

std::shared_ptr<ViewSpec> MakeTreeSpec();

std::shared_ptr<const TreeViewStyle> CopyTreeStyle(const TreeViewStyle& style);

void ValidateTreeDisclosureIcon(const ImageVariant& icon);

void ValidateTreeExtent(float value, bool positive);

} // namespace detail

/// Presents controlled hierarchical data with fixed-height virtual rows.
///
/// Item factories run once per expanded logical item during snapshot composition. Only realized row Scope bodies
/// run during scrolling. Put stable sibling keys on the factory's returned root View. Children returns the current
/// synchronous snapshot; applications start asynchronous loading from their event handlers or lifecycle scopes.
/// TreeView requires bounded vertical constraints and permits at most one selected item in its expanded snapshot.
///
/// @code
/// return TreeView<Node>(roots, [](const Node& node) {
///   return FileRow(node).Key(node->id);
/// }, [selected](const Node& node) {
///   const Node& current = selected;
///   return TreeItemInfo{
///       .label = node->name,
///       .expandable = node->is_directory,
///       .expanded = node->expanded,
///       .selected = current == node,
///   };
/// }).Children([](const Node& node) {
///   return node->children;
/// }).OnExpandedChanged([](const Node& node, bool expanded) {
///   node->expanded = expanded;
/// }).With(Frame{.height = 320.0F});
/// @endcode
/// @tparam Node Application-owned value or owning handle representing one logical item.
template <class Node> class TreeView final : public detail::TypedView<TreeView<Node>> {
public:
  /// Creates a tree from the current root snapshot, declarative row factory, and item-info provider.
  /// @tparam Factory Callable compatible with `View(const Node&)`.
  /// @tparam Info Callable compatible with `TreeItemInfo(const Node&)`.
  /// @param roots Current ordered root items; later application changes require a new TreeView declaration.
  /// @param factory Produces one nonempty row View for each expanded logical item.
  /// @param item_info Supplies the accessible label and controlled state for each expanded logical item.
  /// @throws std::invalid_argument If either converted callable is empty, or during composition if an item label is
  /// blank, an expanded item is not expandable, or more than one expanded item is selected.
  template <class Factory, class Info>
  TreeView(std::vector<Node> roots, Factory&& factory, Info&& item_info)
      : detail::TypedView<TreeView<Node>>(detail::MakeTreeSpec()),
        roots_(std::make_shared<const std::vector<Node>>(std::move(roots))),
        factory_(std::forward<Factory>(factory)), item_info_(std::forward<Info>(item_info)) {
    if (!factory_) {
      throw std::invalid_argument("HuxerUI TreeView item factory must not be empty");
    }
    if (!item_info_) {
      throw std::invalid_argument("HuxerUI TreeView item info provider must not be empty");
    }
    UpdateConfiguration();
  }

  /// Supplies the current ordered child snapshot for expanded, expandable items.
  ///
  /// The callable is not invoked for collapsed or nonexpandable items. It must return promptly; asynchronous loading
  /// belongs in application lifecycle or expansion-event handling and publishes a later snapshot. Together with the
  /// roots, returned children must form a finite hierarchy.
  /// @tparam Function Callable compatible with `std::vector<Node>(const Node&)`.
  /// @param function Synchronous child-snapshot provider.
  template <class Function> TreeView Children(Function&& function) && {
    children_ = std::forward<Function>(function);
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Handles requests to change an item's controlled expansion state.
  /// @param function Handler compatible with `void(const Node&, bool)`.
  template <class Function> TreeView OnExpandedChanged(Function&& function) && {
    return std::move(*this).template On<typename TreeViewEvents<Node>::ExpandedChanged>(
        std::forward<Function>(function));
  }

  /// Handles requests to change an item's controlled selection state.
  ///
  /// Selecting another item emits one true proposal for that item; it does not also clear the previous item.
  /// @param function Handler compatible with `void(const Node&, bool)`.
  template <class Function> TreeView OnSelectionChanged(Function&& function) && {
    return std::move(*this).template On<typename TreeViewEvents<Node>::SelectionChanged>(
        std::forward<Function>(function));
  }

  /// Handles item activation independently of expansion and selection.
  /// @param function Handler compatible with `void(const Node&)`.
  template <class Function> TreeView OnActivated(Function&& function) && {
    return std::move(*this).template On<typename TreeViewEvents<Node>::Activated>(std::forward<Function>(function));
  }

  /// Sets the accessible name of the tree container.
  /// @param label Literal or localized container label.
  TreeView Label(StringVariant label) && {
    configuration_.label = std::move(label);
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Replaces the right-facing disclosure icon used by expandable items.
  ///
  /// TreeView rotates the supplied image clockwise by 90 degrees while an item is expanded. Clears any custom
  /// `Disclosure` View factory previously set on this declaration.
  /// @param icon Image used for the collapsed state.
  /// @throws std::invalid_argument If icon is empty or invalid.
  TreeView DisclosureIcon(ImageVariant icon) && {
    detail::ValidateTreeDisclosureIcon(icon);
    disclosure_ = {};
    configuration_.has_custom_disclosure = false;
    configuration_.disclosure_icon = std::move(icon);
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Replaces the leading disclosure indicator View rendered for realized expandable items.
  ///
  /// Accepts either `View(bool expanded)` or `View(const Node& item, bool expanded)`. The factory runs lazily only
  /// for realized visible expandable rows while `show_disclosure` is enabled; `TreeView` still owns the leading
  /// disclosure slot alignment across expandable and leaf rows, click toggling without changing row selection, and
  /// `Semantics{.hidden = true}` on the indicator slot. Returning an empty `View` keeps the alignment spacer for that
  /// row without binding a disclosure click target; use `ShowDisclosure(false)` to remove the leading column across
  /// the entire tree.
  /// @tparam Function Callable compatible with `View(bool)` or `View(const Node&, bool)`.
  /// @param function Lazy disclosure View factory.
  /// @throws std::invalid_argument If the converted callable is empty.
  template <class Function>
    requires (std::invocable<std::decay_t<Function>&, const Node&, bool> &&
              std::convertible_to<std::invoke_result_t<std::decay_t<Function>&, const Node&, bool>, View>) ||
             (std::invocable<std::decay_t<Function>&, bool> &&
              std::convertible_to<std::invoke_result_t<std::decay_t<Function>&, bool>, View>)
  TreeView Disclosure(Function&& function) && {
    using Decayed = std::decay_t<Function>;
    if constexpr (std::invocable<Decayed&, const Node&, bool>) {
      std::function<View(const Node&, bool)> converted(std::forward<Function>(function));
      if (!converted) {
        throw std::invalid_argument("HuxerUI TreeView disclosure factory must not be empty");
      }
      disclosure_ = std::move(converted);
    } else {
      std::function<View(bool)> converted(std::forward<Function>(function));
      if (!converted) {
        throw std::invalid_argument("HuxerUI TreeView disclosure factory must not be empty");
      }
      disclosure_ = [fn = std::move(converted)](const Node&, bool expanded) -> View { return fn(expanded); };
    }
    configuration_.disclosure_icon.reset();
    configuration_.has_custom_disclosure = true;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Shows or hides the leading disclosure indicator column across every row in this tree.
  ///
  /// Overrides `TreeViewStyle::show_disclosure`. When false, both expandable and leaf rows omit the leading
  /// disclosure slot while preserving depth indentation, keyboard expansion, and accessibility actions.
  /// @param show Whether to reserve and render the leading disclosure column.
  TreeView ShowDisclosure(bool show) && {
    configuration_.show_disclosure = show;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Overrides the positive fixed logical height shared by all rows.
  /// @param extent Row height in logical pixels.
  /// @throws std::invalid_argument If extent is nonfinite or not positive.
  TreeView ItemExtent(float extent) && {
    detail::ValidateTreeExtent(extent, true);
    configuration_.item_extent = extent;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Overrides the nonnegative vertical gap placed between adjacent rows.
  /// @param spacing Vertical spacing in logical pixels.
  /// @throws std::invalid_argument If spacing is nonfinite or negative.
  TreeView ItemSpacing(float spacing) && {
    detail::ValidateTreeExtent(spacing, false);
    configuration_.item_spacing = spacing;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Overrides the nonnegative horizontal inset applied to both sides of each row highlight box within the viewport.
  /// @param inset Horizontal inset in logical pixels.
  /// @throws std::invalid_argument If inset is nonfinite or negative.
  TreeView ItemInset(float inset) && {
    detail::ValidateTreeExtent(inset, false);
    configuration_.item_inset = inset;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Sets the nonnegative offscreen extent retained before and after the viewport.
  /// @param extent Cache extent in logical pixels.
  /// @throws std::invalid_argument If extent is nonfinite or negative.
  TreeView CacheExtent(float extent) && {
    detail::ValidateTreeExtent(extent, false);
    configuration_.cache_extent = extent;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Shows or hides vertical indentation guide lines aligned beneath ancestor levels.
  ///
  /// Overrides `TreeViewStyle::show_indent_guides` for this tree.
  /// @param show Whether to draw vertical indentation guide lines.
  TreeView ShowIndentGuides(bool show = true) && {
    configuration_.show_indent_guides = show;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Shows or hides the leading vertical focus indicator bar on the active row while the tree holds focus.
  ///
  /// Overrides `TreeViewStyle::show_focus_indicator` for this tree while preserving `selected_background`,
  /// `active_background`, and keyboard navigation.
  /// @param show Whether to draw the leading focus indicator bar.
  TreeView ShowFocusIndicator(bool show) && {
    configuration_.show_focus_indicator = show;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Toggles expandable rows on a single mouse or pen click in addition to touch taps.
  ///
  /// When false (the default), mouse and pen clicks select a row on single click and toggle expandable rows on
  /// double click, while touch taps toggle expandable rows immediately. Leaf rows continue to select on single
  /// click and emit `OnActivated` on double click.
  /// @param enabled Whether single-clicking an expandable row toggles its expansion state.
  TreeView ExpandOnSingleClick(bool enabled = true) && {
    configuration_.expand_on_single_click = enabled;
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Connects a stable controller for programmatic scrolling and metric observation.
  /// @param controller Controller retained by this declaration.
  TreeView Controller(ScrollController controller) && {
    configuration_.controller = std::move(controller);
    UpdateConfiguration();
    return std::move(*this);
  }

  /// Overrides the inherited TreeViewStyle for this tree.
  /// @param style Style copied into this declaration.
  /// @throws std::invalid_argument During composition if item_extent is not finite and positive, indent_guide is
  /// nonfinite, or item_spacing, item_inset, indentation, indicator_size, or item_padding is not finite and
  /// nonnegative.
  TreeView Style(const TreeViewStyle& style) && {
    configuration_.style = detail::CopyTreeStyle(style);
    UpdateConfiguration();
    return std::move(*this);
  }

private:
  void UpdateConfiguration() {
    configuration_.items = [roots = roots_, factory = factory_, children = children_, item_info = item_info_,
                            disclosure = disclosure_]() {
      struct Cursor {
        std::shared_ptr<const std::vector<Node>> siblings;
        std::size_t parent;
        std::size_t next = 0;
      };
      std::vector<Cursor> stack{{roots, static_cast<std::size_t>(-1)}};
      std::vector<detail::TreeItemDeclaration> result;
      while (!stack.empty()) {
        Cursor& cursor = stack.back();
        if (cursor.next == cursor.siblings->size()) {
          stack.pop_back();
          continue;
        }
        const auto siblings = cursor.siblings;
        const std::size_t index = cursor.next++;
        const Node& node = (*siblings)[index];
        TreeItemInfo current_info = item_info(node);
        const bool expandable = current_info.expandable;
        const bool expanded = expandable && current_info.expanded;
        const std::size_t parent = result.size();
        std::function<View(bool)> item_disclosure;
        if (disclosure && expandable) {
          item_disclosure = [disclosure, siblings, index](bool is_expanded) {
            return disclosure((*siblings)[index], is_expanded);
          };
        }
        result.push_back({
            factory(node), std::move(current_info), cursor.parent,
            [siblings, index](const EventEmitter& events, detail::TreeItemAction action, bool value) {
              const Node& item = (*siblings)[index];
              switch (action) {
              case detail::TreeItemAction::Expansion:
                events.Emit<typename TreeViewEvents<Node>::ExpandedChanged>(item, value);
                break;
              case detail::TreeItemAction::Selection:
                events.Emit<typename TreeViewEvents<Node>::SelectionChanged>(item, value);
                break;
              case detail::TreeItemAction::Activation:
                events.Emit<typename TreeViewEvents<Node>::Activated>(item);
                break;
              }
            },
            std::move(item_disclosure),
        });
        if (expanded && children) {
          stack.push_back({std::make_shared<const std::vector<Node>>(children(node)), parent});
        }
      }
      return result;
    };
    this->SetModifier(detail::MakeModifierSpec(configuration_));
  }

  std::shared_ptr<const std::vector<Node>> roots_;
  std::function<View(const Node&)> factory_;
  std::function<std::vector<Node>(const Node&)> children_;
  std::function<TreeItemInfo(const Node&)> item_info_;
  std::function<View(const Node&, bool)> disclosure_;
  detail::TreeConfiguration configuration_;
};

} // namespace huxerui

// clang-format off
/// Returns a Scope from the current function using one expression-style factory body.
#define HUXERUI_SCOPE(...) return ::huxerui::Scope([=]() -> ::huxerui::View __VA_ARGS__)

/// Begins a multiline Scope return when an expression-style HUXERUI_SCOPE body is not practical.
#define HUXERUI_SCOPE_BEGIN \
  return ::huxerui::Scope([=]() -> ::huxerui::View {

/// Ends a multiline Scope started by HUXERUI_SCOPE_BEGIN.
#define HUXERUI_SCOPE_END \
  });
// clang-format on
