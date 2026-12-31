#pragma once

#include <algorithm>
#include <cstddef>
#include <concepts>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <ranges>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace huxerui {

namespace detail {

class RecomposeScope;
struct ApplicationRuntimeState;
struct LifecycleDependencyAccess;

class CompositionDependency {
public:
  virtual ~CompositionDependency() = default;

  std::unordered_map<std::uint64_t, std::weak_ptr<RecomposeScope>> subscribers;
  bool notification_pending = false;
  std::unordered_set<std::uint64_t> pending_readers;
};

/// Shared observable-cell identity with an immutable original application binding after first attachment.
/// Subscribers are weak and globally identified across windows. The weak application does not keep native facilities
/// alive; application_bound distinguishes a never-bound cell from an expired binding that must not be replaced.
class StateCellBase : public CompositionDependency {
public:
  ~StateCellBase() override = default;

  virtual std::type_index Type() const noexcept = 0;

  std::uint64_t version = 0;
  std::weak_ptr<ApplicationRuntimeState> application;
  bool application_bound = false;
};

template <class T> class StateCell final : public StateCellBase {
public:
  template <class U> explicit StateCell(U&& initial) : value(std::forward<U>(initial)) {}

  std::type_index Type() const noexcept override {
    return typeid(T);
  }

  T value;
};

template <class T> class StateListCell final : public StateCellBase {
public:
  explicit StateListCell(std::vector<T> initial) : values(std::move(initial)) {}

  std::type_index Type() const noexcept override {
    return typeid(StateListCell<T>);
  }

  std::vector<T> values;
};

template <std::ranges::input_range Range>
  requires(
      (std::is_lvalue_reference_v<Range&&> &&
       std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_reference_t<Range>>) ||
      (!std::is_lvalue_reference_v<Range&&> &&
       std::constructible_from<std::ranges::range_value_t<Range>, std::ranges::range_rvalue_reference_t<Range>>)
  )
std::vector<std::ranges::range_value_t<Range>> CollectStateListValues(Range&& range) {
  using Value = std::ranges::range_value_t<Range>;
  std::vector<Value> values;
  if constexpr (std::ranges::sized_range<Range>) {
    values.reserve(static_cast<std::size_t>(std::ranges::size(range)));
  }
  if constexpr (std::is_lvalue_reference_v<Range&&>) {
    for (auto&& value : range) {
      values.emplace_back(value);
    }
  } else {
    auto iterator = std::ranges::begin(range);
    const auto end = std::ranges::end(range);
    while (iterator != end) {
      values.emplace_back(std::ranges::iter_move(iterator));
      ++iterator;
    }
  }
  return values;
}

void ObserveState(const std::shared_ptr<StateCellBase>& cell);

/// Binds an unbound observable cell to the current application without retaining that Runtime.
/// @param cell New or already bound cell; binding it to a different application is rejected.
/// @throws std::logic_error If the current application/thread is invalid or an existing binding differs.
void BindStateLifetime(StateCellBase& cell);

/// Checks an existing cell's original application and thread before reading or mutating it.
/// @param cell Cell whose weak application binding must still be valid; never rebound by validation.
/// @throws std::logic_error If the binding expired, stopped, differs from the current context, or uses another thread.
void ValidateStateLifetime(const StateCellBase& cell);

void NotifyState(const std::shared_ptr<StateCellBase>& cell);

void ObserveDependency(const std::shared_ptr<CompositionDependency>& dependency);

void BeginDependencyChange(const std::shared_ptr<CompositionDependency>& dependency);

void CommitDependencyChange(const std::shared_ptr<CompositionDependency>& dependency);

void CancelDependencyChange(const std::shared_ptr<CompositionDependency>& dependency) noexcept;

std::shared_ptr<StateCellBase>
UseStateCell(std::type_index type, const std::source_location& location, std::shared_ptr<StateCellBase> initial);

} // namespace detail

/// A shared observable cell bound to the original application's lifetime and thread.
/// @tparam T Stored value type. Copies of State share the same cell rather than duplicating the value.
/// Prefer implicit conversion to `const T&` for value reads and `state->member` for member access. Reads subscribe an
/// active composition, and writes invalidate its observers. Ordinary application-thread reads do not require composition.
/// Retaining a cell does not keep its Runtime alive or let it bind to a new Runtime.
///
/// Construct State values in application models during application_hooks or later application work. An empty State
/// needs no Runtime; directly creating a value creates a fresh cell each time, while UseState remembers composition
/// identity.
/// @code{.cpp}
/// struct DemoViewModel {
///   State<int> count{0};
/// };
/// // During an ApplicationHook or later application-thread work:
/// auto model = std::make_shared<DemoViewModel>();
/// UseApplicationTaskScope().Post([model] { ++model->count; });
/// @endcode
template <class T> class State {
public:
  using ValueType = T;

  State() = default;

  explicit State(T initial) : State(std::make_shared<detail::StateCell<T>>(std::move(initial))) {}

  explicit State(std::shared_ptr<detail::StateCell<T>> cell) : cell_(std::move(cell)) {
    if (cell_) {
      detail::BindStateLifetime(*cell_);
    }
  }

  State(const State&) = default;
  State(State&&) noexcept = default;
  State& operator=(const State&) = default;
  State& operator=(State&&) noexcept = default;

  /// Reads the current cell and subscribes the active composition, if any.
  /// @return A borrowed reference to the cell's current value; mutation or cell destruction may invalidate it.
  /// @throws std::logic_error If empty, accessed from another thread/application, or its original application has
  /// stopped.
  const T& Get() const {
    EnsureValid();
    detail::ObserveState(cell_);
    return cell_->value;
  }

  const State& operator=(T value) const {
    Write(std::move(value));
    return *this;
  }

  template <class Function> void Update(Function&& function) const {
    EnsureValid();
    if constexpr (std::copy_constructible<T> && std::assignable_from<T&, T>) {
      T next = cell_->value;
      std::forward<Function>(function)(next);
      Write(std::move(next));
    } else {
      std::forward<Function>(function)(cell_->value);
      CommitMutation();
    }
  }

  /// Reports whether this handle contains a cell, not whether its application lifetime is still active.
  bool IsValid() const noexcept {
    return static_cast<bool>(cell_);
  }

  operator const T&() const {
    return Get();
  }

  const T* operator->() const {
    return &Get();
  }

  template <class U>
  const State& operator+=(U&& value) const
    requires requires(const T& current, U&& delta) { T(current + std::forward<U>(delta)); }
  {
    Write(T(Get() + std::forward<U>(value)));
    return *this;
  }

  template <class U>
  const State& operator-=(U&& value) const
    requires requires(T& current, U&& delta) { current -= std::forward<U>(delta); }
  {
    Update([&](T& current) { current -= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator*=(U&& value) const
    requires requires(T& current, U&& factor) { current *= std::forward<U>(factor); }
  {
    Update([&](T& current) { current *= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator/=(U&& value) const
    requires requires(T& current, U&& divisor) { current /= std::forward<U>(divisor); }
  {
    Update([&](T& current) { current /= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator%=(U&& value) const
    requires requires(T& current, U&& divisor) { current %= std::forward<U>(divisor); }
  {
    Update([&](T& current) { current %= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator&=(U&& value) const
    requires requires(T& current, U&& mask) { current &= std::forward<U>(mask); }
  {
    Update([&](T& current) { current &= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator|=(U&& value) const
    requires requires(T& current, U&& mask) { current |= std::forward<U>(mask); }
  {
    Update([&](T& current) { current |= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator^=(U&& value) const
    requires requires(T& current, U&& mask) { current ^= std::forward<U>(mask); }
  {
    Update([&](T& current) { current ^= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator<<=(U&& value) const
    requires requires(T& current, U&& count) { current <<= std::forward<U>(count); }
  {
    Update([&](T& current) { current <<= std::forward<U>(value); });
    return *this;
  }

  template <class U>
  const State& operator>>=(U&& value) const
    requires requires(T& current, U&& count) { current >>= std::forward<U>(count); }
  {
    Update([&](T& current) { current >>= std::forward<U>(value); });
    return *this;
  }

  const State& operator++() const
    requires requires(T& value) { ++value; }
  {
    Update([](T& value) { ++value; });
    return *this;
  }

  T operator++(int) const
    requires std::copy_constructible<T> && requires(T& value) { ++value; }
  {
    return UpdateAndReturnPrevious([](T& value) { ++value; });
  }

  const State& operator--() const
    requires requires(T& value) { --value; }
  {
    Update([](T& value) { --value; });
    return *this;
  }

  T operator--(int) const
    requires std::copy_constructible<T> && requires(T& value) { --value; }
  {
    return UpdateAndReturnPrevious([](T& value) { --value; });
  }

private:
  friend struct detail::LifecycleDependencyAccess;

  template <class Function> T UpdateAndReturnPrevious(Function&& function) const {
    EnsureValid();
    T previous = cell_->value;
    std::forward<Function>(function)(cell_->value);
    if constexpr (std::equality_comparable<T>) {
      if (previous == cell_->value) {
        return previous;
      }
    }
    CommitMutation();
    return previous;
  }

  void CommitMutation() const {
    ++cell_->version;
    detail::NotifyState(cell_);
  }

  void Write(T value) const {
    EnsureValid();
    if constexpr (std::equality_comparable<T>) {
      if (cell_->value == value) {
        return;
      }
    }
    cell_->value = std::move(value);
    CommitMutation();
  }

  void EnsureValid() const {
    if (!cell_) {
      throw std::logic_error("HuxerUI state is empty");
    }
    detail::ValidateStateLifetime(*cell_);
  }

  std::shared_ptr<detail::StateCell<T>> cell_;
};

template <class T> class StateList {
public:
  using ValueType = T;
  using ConstIterator = typename std::vector<T>::const_iterator;

  StateList() = default;

  explicit StateList(std::shared_ptr<detail::StateListCell<T>> cell) : cell_(std::move(cell)) {
    if (cell_) {
      detail::BindStateLifetime(*cell_);
    }
  }

  StateList(const StateList&) = default;
  StateList(StateList&&) noexcept = default;
  StateList& operator=(const StateList&) = default;
  StateList& operator=(StateList&&) noexcept = default;

  bool IsValid() const noexcept {
    return static_cast<bool>(cell_);
  }

  std::size_t Size() const {
    Observe();
    return cell_->values.size();
  }

  bool Empty() const {
    Observe();
    return cell_->values.empty();
  }

  const T& At(std::size_t index) const {
    Observe();
    EnsureIndex(index);
    return cell_->values[index];
  }

  const T& operator[](std::size_t index) const {
    return At(index);
  }

  ConstIterator begin() const {
    Observe();
    return cell_->values.cbegin();
  }

  ConstIterator end() const {
    Observe();
    return cell_->values.cend();
  }

  void PushBack(T value) const {
    EnsureValid();
    cell_->values.push_back(std::move(value));
    NotifyChanged();
  }

  void Insert(std::size_t index, T value) const {
    EnsureValid();
    if (index > cell_->values.size()) {
      throw std::out_of_range("HuxerUI StateList insertion index is out of range");
    }
    cell_->values.insert(cell_->values.begin() + static_cast<std::ptrdiff_t>(index), std::move(value));
    NotifyChanged();
  }

  void Set(std::size_t index, T value) const {
    EnsureValid();
    EnsureIndex(index);
    if constexpr (std::equality_comparable<T>) {
      if (cell_->values[index] == value) {
        return;
      }
    }
    cell_->values[index] = std::move(value);
    NotifyChanged();
  }

  void Erase(std::size_t index) const {
    EnsureValid();
    EnsureIndex(index);
    cell_->values.erase(cell_->values.begin() + static_cast<std::ptrdiff_t>(index));
    NotifyChanged();
  }

  void Move(std::size_t from, std::size_t to) const {
    EnsureValid();
    EnsureIndex(from);
    EnsureIndex(to);
    if (from == to) {
      return;
    }
    const auto begin = cell_->values.begin();
    const auto source = begin + static_cast<std::ptrdiff_t>(from);
    const auto destination = begin + static_cast<std::ptrdiff_t>(to);
    if (from < to) {
      std::rotate(source, source + 1, destination + 1);
    } else {
      std::rotate(destination, source, source + 1);
    }
    NotifyChanged();
  }

  void PopBack() const {
    EnsureValid();
    if (cell_->values.empty()) {
      throw std::out_of_range("HuxerUI StateList cannot pop an empty list");
    }
    cell_->values.pop_back();
    NotifyChanged();
  }

  void Clear() const {
    EnsureValid();
    if (cell_->values.empty()) {
      return;
    }
    cell_->values.clear();
    NotifyChanged();
  }

private:
  friend struct detail::LifecycleDependencyAccess;

  void Observe() const {
    EnsureValid();
    detail::ObserveState(cell_);
  }

  void NotifyChanged() const {
    ++cell_->version;
    detail::NotifyState(cell_);
  }

  void EnsureValid() const {
    if (!cell_) {
      throw std::logic_error("HuxerUI StateList is invalid");
    }
    detail::ValidateStateLifetime(*cell_);
  }

  void EnsureIndex(std::size_t index) const {
    if (index >= cell_->values.size()) {
      throw std::out_of_range("HuxerUI StateList index is out of range");
    }
  }

  std::shared_ptr<detail::StateListCell<T>> cell_;
};

namespace detail {

template <class T> StateList<T> UseStateListValues(std::vector<T> initial, const std::source_location& location) {
  auto candidate = std::make_shared<StateListCell<T>>(std::move(initial));
  auto cell = UseStateCell(typeid(StateListCell<T>), location, std::move(candidate));
  return StateList<T>{std::static_pointer_cast<StateListCell<T>>(std::move(cell))};
}

} // namespace detail

/// Remembers the initial value across recompositions at this call site in the current scope.
/// Deduced arguments are stored by value. Rvalues can initialize move-only state.
template <class T>
State<std::decay_t<T>> UseState(T&& initial, const std::source_location& location = std::source_location::current()) {
  using Value = std::decay_t<T>;
  auto candidate = std::make_shared<detail::StateCell<Value>>(std::forward<T>(initial));
  auto cell = detail::UseStateCell(typeid(Value), location, std::move(candidate));
  return State<Value>{std::static_pointer_cast<detail::StateCell<Value>>(std::move(cell))};
}

/// Copies an lvalue when the state type is explicit, as in UseState<std::size_t>(index).
/// The non-deduced parameter leaves ordinary UseState(value) calls on the forwarding overload.
template <class T>
  requires std::is_copy_constructible_v<T>
State<std::decay_t<T>> UseState(const std::type_identity_t<T>& initial,
                                const std::source_location& location = std::source_location::current()) {
  return UseState(initial, location);
}

template <class T> StateList<T> UseStateList(const std::source_location& location = std::source_location::current()) {
  return detail::UseStateListValues<T>({}, location);
}

template <std::ranges::input_range Range>
  requires requires(Range&& range) { detail::CollectStateListValues(std::forward<Range>(range)); }

StateList<std::ranges::range_value_t<Range>>
UseStateList(Range&& initial, const std::source_location& location = std::source_location::current()) {
  using Value = std::ranges::range_value_t<Range>;
  return detail::UseStateListValues<Value>(detail::CollectStateListValues(std::forward<Range>(initial)), location);
}

template <class T>
StateList<T>
UseStateList(std::initializer_list<T> initial, const std::source_location& location = std::source_location::current()) {
  return detail::UseStateListValues<T>(std::vector<T>(initial), location);
}

} // namespace huxerui
