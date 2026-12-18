#include <huxerui/view.h>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <vector>

#include <huxerui/environment.h>
#include <huxerui/semantics.h>
#include <huxerui/state.h>
#include <huxerui/theme.h>
#include <huxerui/vector.h>

#include "graphics/paint_internal.h"
#include "huxerui_builtin_resources.h"
#include "resources/resource_internal.h"
#include "runtime/mounted_node_internal.h"
#include "text_field_internal.h"

namespace huxerui {

namespace {

constexpr unsigned int max_spin_box_decimals = 15U;
constexpr double boundary_epsilon = 1e-12;

struct SpinBoxConfiguration {
  static const detail::ModifierDescriptor& Descriptor();

  double value = 0.0;
  std::optional<double> minimum;
  std::optional<double> maximum;
  double step = 1.0;
  std::optional<double> page_step;
  std::optional<unsigned int> decimals;
  StringVariant label;
  StringVariant placeholder;
  StringVariant prefix;
  StringVariant suffix;
  std::optional<TextFieldVariant> variant;
  TextAlign text_align = TextAlign::Leading;
  std::optional<SpinBoxButtonPlacement> button_placement;
  bool wrap = false;
  bool wheel_step = false;
  ValidationResult validation;
};

double NormalizeZero(double value) noexcept {
  return value == 0.0 ? 0.0 : value;
}

unsigned int InferStepDecimals(double step) noexcept {
  if (!std::isfinite(step) || step <= 0.0) {
    return 0;
  }
  char buffer[64]{};
  const int written = std::snprintf(buffer, sizeof(buffer), "%.12f", step);
  if (written <= 0) {
    return 0;
  }
  std::string_view text(buffer, static_cast<std::size_t>(written));
  const std::size_t dot = text.find('.');
  if (dot == std::string_view::npos) {
    return 0;
  }
  while (text.size() > dot + 1 && text.back() == '0') {
    text.remove_suffix(1);
  }
  return text.size() > dot + 1 ? static_cast<unsigned int>(text.size() - dot - 1) : 0U;
}

double RoundToDecimals(double value, unsigned int decimals) noexcept {
  if (!std::isfinite(value)) {
    return value;
  }
  const double scale = std::pow(10.0, static_cast<int>(decimals));
  if (!std::isfinite(scale) || scale <= 0.0 || std::abs(value) >= 1e14 / scale) {
    return NormalizeZero(value);
  }
  return NormalizeZero(std::round(value * scale) / scale);
}

double ClampValue(double value, const SpinBoxConfiguration& config) noexcept {
  if (config.minimum.has_value() && value < *config.minimum) {
    value = *config.minimum;
  }
  if (config.maximum.has_value() && value > *config.maximum) {
    value = *config.maximum;
  }
  return NormalizeZero(value);
}

double NormalizeCommittedValue(double value, const SpinBoxConfiguration& config) noexcept {
  value = ClampValue(value, config);
  if (config.decimals.has_value()) {
    value = RoundToDecimals(value, *config.decimals);
    value = ClampValue(value, config);
  }
  return NormalizeZero(value);
}

double QuantizeSteppedValue(double value, const SpinBoxConfiguration& config, double step_basis) noexcept {
  if (config.decimals.has_value()) {
    return RoundToDecimals(value, *config.decimals);
  }
  const unsigned int inferred = std::max(InferStepDecimals(config.step), InferStepDecimals(step_basis));
  // Snap tiny floating-point addition drift (e.g. 0.1 + 0.2) back to the decimal grid.
  const double rounded = RoundToDecimals(value, inferred);
  const double tolerance = std::max(1e-12, std::abs(value) * 1e-11);
  if (std::abs(value - rounded) <= tolerance) {
    return rounded;
  }
  return RoundToDecimals(value, 12U);
}

std::string FormatSpinBoxValue(double value, const SpinBoxConfiguration& config) {
  value = NormalizeZero(value);
  char buffer[96]{};
  if (config.decimals.has_value()) {
    const int written = std::snprintf(buffer, sizeof(buffer), "%.*f", static_cast<int>(*config.decimals), value);
    if (written > 0) {
      std::string result(buffer, static_cast<std::size_t>(written));
      if (result == "-0" || result.starts_with("-0.") && value == 0.0) {
        result.erase(result.begin());
      }
      return result;
    }
  }
  if (std::abs(value) >= 1e15) {
    const int written = std::snprintf(buffer, sizeof(buffer), "%.15g", value);
    return written > 0 ? std::string(buffer, static_cast<std::size_t>(written)) : std::string("0");
  }
  const int written = std::snprintf(buffer, sizeof(buffer), "%.12f", value);
  if (written <= 0) {
    return "0";
  }
  std::string result(buffer, static_cast<std::size_t>(written));
  const std::size_t dot = result.find('.');
  if (dot != std::string::npos) {
    while (!result.empty() && result.back() == '0') {
      result.pop_back();
    }
    if (!result.empty() && result.back() == '.') {
      result.pop_back();
    }
  }
  if (result == "-0" || result.empty()) {
    return "0";
  }
  return result;
}

std::optional<double> ParseSpinBoxText(std::string_view raw) {
  std::size_t start = 0;
  std::size_t end = raw.size();
  while (start < end && (raw[start] == ' ' || raw[start] == '\t')) {
    ++start;
  }
  while (end > start && (raw[end - 1] == ' ' || raw[end - 1] == '\t')) {
    --end;
  }
  const std::string_view trimmed = raw.substr(start, end - start);
  if (trimmed.empty()) {
    return std::nullopt;
  }
  std::size_t index = 0;
  if (trimmed[index] == '+' || trimmed[index] == '-') {
    ++index;
  }
  bool has_digits = false;
  while (index < trimmed.size() && trimmed[index] >= '0' && trimmed[index] <= '9') {
    has_digits = true;
    ++index;
  }
  if (index < trimmed.size() && trimmed[index] == '.') {
    ++index;
    while (index < trimmed.size() && trimmed[index] >= '0' && trimmed[index] <= '9') {
      has_digits = true;
      ++index;
    }
  }
  if (!has_digits || index != trimmed.size()) {
    return std::nullopt;
  }
  std::istringstream stream{std::string(trimmed)};
  stream.imbue(std::locale::classic());
  double parsed = 0.0;
  stream >> parsed;
  if (!stream || !stream.eof() || !std::isfinite(parsed)) {
    return std::nullopt;
  }
  return NormalizeZero(parsed);
}

bool HasEffectiveRange(const SpinBoxConfiguration& config) noexcept {
  return config.minimum.has_value() && config.maximum.has_value();
}

bool CanStepDirection(double current, int direction, const SpinBoxConfiguration& config) noexcept {
  if (direction == 0) {
    return false;
  }
  if (config.wrap && HasEffectiveRange(config)) {
    return *config.maximum > *config.minimum;
  }
  if (direction > 0 && config.maximum.has_value()) {
    return current < *config.maximum - boundary_epsilon;
  }
  if (direction < 0 && config.minimum.has_value()) {
    return current > *config.minimum + boundary_epsilon;
  }
  return true;
}

double ComputeSteppedValue(double base, double delta, const SpinBoxConfiguration& config) noexcept {
  if (config.wrap && HasEffectiveRange(config) && *config.maximum > *config.minimum) {
    if (delta > 0.0 && base >= *config.maximum - boundary_epsilon) {
      return NormalizeCommittedValue(*config.minimum, config);
    }
    if (delta < 0.0 && base <= *config.minimum + boundary_epsilon) {
      return NormalizeCommittedValue(*config.maximum, config);
    }
  }
  const double raw_next = base + delta;
  const double quantized = QuantizeSteppedValue(raw_next, config, std::abs(delta));
  return NormalizeCommittedValue(quantized, config);
}

void ValidateSpinBoxStyle(const SpinBoxStyle& style) {
  if (!std::isfinite(style.minimum_height) || style.minimum_height < 0.0F) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle minimum_height must be non-negative and finite");
  }
  if (!std::isfinite(style.padding.left) || !std::isfinite(style.padding.top) ||
      !std::isfinite(style.padding.right) || !std::isfinite(style.padding.bottom) || style.padding.left < 0.0F ||
      style.padding.top < 0.0F || style.padding.right < 0.0F || style.padding.bottom < 0.0F) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle padding must be non-negative and finite");
  }
  if (!std::isfinite(style.button_width) || style.button_width <= 0.0F) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle button_width must be positive and finite");
  }
  if (!std::isfinite(style.split_button_width) || style.split_button_width <= 0.0F) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle split_button_width must be positive and finite");
  }
  if (!std::isfinite(style.icon_size) || style.icon_size <= 0.0F) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle icon_size must be positive and finite");
  }
  if (!std::isfinite(style.affix_spacing) || style.affix_spacing < 0.0F) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle affix_spacing must be non-negative and finite");
  }
  if (!std::isfinite(style.repeat_delay) || style.repeat_delay <= 0.0) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle repeat_delay must be positive and finite");
  }
  if (!std::isfinite(style.repeat_interval) || style.repeat_interval <= 0.0) {
    throw std::invalid_argument("HuxerUI SpinBoxStyle repeat_interval must be positive and finite");
  }
}

SpinBoxStyle ResolveSpinBoxStyle(const std::shared_ptr<const Environment>& environment) {
  if (const std::any* value = detail::FindThemeStyleValue(environment, typeid(SpinBoxStyle))) {
    if (const auto* style = std::any_cast<SpinBoxStyle>(value)) {
      return *style;
    }
    throw std::logic_error("HuxerUI SpinBox style environment value has an invalid type");
  }
  return detail::DefaultSpinBoxStyle(detail::ResolveThemeSpec(environment));
}

TextFieldStyle ResolveTextFieldStyle(const std::shared_ptr<const Environment>& environment) {
  return detail::ResolveStyleOverride<TextFieldStyle>(environment)
      .value_or(detail::DefaultTextFieldStyle(detail::ResolveThemeSpec(environment)));
}

TextFieldStyle MakeEmbeddedTextFieldStyle(const TextFieldStyle& outer) {
  TextFieldStyle embedded = outer;
  embedded.show_label = false;
  embedded.border_width = 0.0F;
  embedded.focused_border_width = 0.0F;
  embedded.validation_border_width = 0.0F;
  embedded.focused_validation_border_width = 0.0F;
  embedded.padding = {};
  embedded.standard.background = Color::Transparent();
  embedded.standard.disabled_background = Color::Transparent();
  embedded.standard.minimum_height = 0.0F;
  embedded.standard.corner_radii = {};
  embedded.filled.background = Color::Transparent();
  embedded.filled.disabled_background = Color::Transparent();
  embedded.filled.minimum_height = 0.0F;
  embedded.filled.corner_radii = {};
  embedded.outlined.background = Color::Transparent();
  embedded.outlined.disabled_background = Color::Transparent();
  embedded.outlined.minimum_height = 0.0F;
  embedded.outlined.corner_radii = {};
  return embedded;
}

struct SpinBoxSession {
  SpinBoxConfiguration config;
  SpinBoxStyle style;
  EventEmitter events;
  double controlled_value = 0.0;
  double last_controlled_prop = 0.0;
  // Bridges same-frame proposals (such as blur-commit immediately followed by a step-button press) until recomposition
  // supplies the next authoritative controlled_value; cleared on recomposition so read-only owners stay authoritative.
  std::optional<double> pending_value;
  bool has_baseline = false;
  std::optional<TextEditingValue> draft;
  float touchpad_scroll_accumulator = 0.0F;
  bool focused = false;
  bool field_hovered = false;
  bool enabled = true;
  std::optional<State<std::uint64_t>> revision;
  std::function<void()> invalidate_surface;

  void BumpRevision() const {
    if (revision.has_value()) {
      *revision = revision->Get() + 1;
    }
  }

  double EffectiveBaseValue() const {
    if (draft.has_value()) {
      if (const std::optional<double> parsed = ParseSpinBoxText(draft->text)) {
        return ClampValue(*parsed, config);
      }
    }
    return pending_value.value_or(controlled_value);
  }

  void NotifyVisualChanged() const {
    if (invalidate_surface) {
      invalidate_surface();
    }
  }

  double StepBy(double delta, bool commit) {
    const double base = EffectiveBaseValue();
    const double next = ComputeSteppedValue(base, delta, config);
    const double current = pending_value.value_or(controlled_value);
    const bool had_draft = draft.has_value();
    draft.reset();
    if (had_draft) {
      BumpRevision();
    }
    if (next != current) {
      pending_value = next;
      events.Emit<SpinBoxEvents::Changed>(next);
    }
    if (commit) {
      events.Emit<SpinBoxEvents::Committed>(next);
    }
    return next;
  }

  void CommitDraft() {
    const double current = pending_value.value_or(controlled_value);
    if (!draft.has_value()) {
      events.Emit<SpinBoxEvents::Committed>(current);
      return;
    }
    const std::optional<double> parsed = ParseSpinBoxText(draft->text);
    draft.reset();
    BumpRevision();
    if (parsed.has_value()) {
      const double next = NormalizeCommittedValue(*parsed, config);
      if (next != current) {
        pending_value = next;
        events.Emit<SpinBoxEvents::Changed>(next);
      }
      events.Emit<SpinBoxEvents::Committed>(next);
      return;
    }
    events.Emit<SpinBoxEvents::Committed>(current);
  }

  void RevertDraft() {
    if (!draft.has_value()) {
      return;
    }
    draft.reset();
    BumpRevision();
  }

  void ApplySemanticValue(double requested) {
    const double next = NormalizeCommittedValue(requested, config);
    const double current = pending_value.value_or(controlled_value);
    const bool had_draft = draft.has_value();
    draft.reset();
    if (had_draft) {
      BumpRevision();
    }
    if (next != current) {
      pending_value = next;
      events.Emit<SpinBoxEvents::Changed>(next);
    }
    events.Emit<SpinBoxEvents::Committed>(next);
  }
};

struct SpinBoxSurfaceModifier {
  static const detail::ModifierDescriptor& Descriptor();

  std::shared_ptr<SpinBoxSession> session;
  TextFieldStyle field_style;
  TextFieldVariant variant = TextFieldVariant::Outlined;
  SpinBoxStyle spin_style;
  SpinBoxButtonPlacement placement = SpinBoxButtonPlacement::Compact;
  bool invalid = false;
  bool has_label = false;
  bool has_affix = false;
  StringVariant label;
  double current_value = 0.0;
  std::optional<double> minimum;
  std::optional<double> maximum;
  double step = 1.0;

  bool operator==(const SpinBoxSurfaceModifier& other) const {
    return session == other.session && field_style == other.field_style && variant == other.variant &&
           spin_style == other.spin_style && placement == other.placement && invalid == other.invalid &&
           has_label == other.has_label && has_affix == other.has_affix && label == other.label &&
           current_value == other.current_value && minimum == other.minimum && maximum == other.maximum &&
           step == other.step;
  }
};

class SpinBoxSurfaceExtension final : public NodeExtension {
public:
  SpinBoxSurfaceExtension(ViewNode& node, const SpinBoxSurfaceModifier& modifier) {
    Update(node, modifier);
  }

  ~SpinBoxSurfaceExtension() override {
    if (session_) {
      session_->invalidate_surface = nullptr;
    }
  }

  void Update(ViewNode& node, const SpinBoxSurfaceModifier& modifier) {
    const bool semantics_changed = current_value_ != modifier.current_value || minimum_ != modifier.minimum ||
                                   maximum_ != modifier.maximum || step_ != modifier.step ||
                                   invalid_ != modifier.invalid || label_ != modifier.label;
    const bool previous_enabled = session_ ? session_->enabled : true;
    const bool next_enabled = node.IsEnabled();
    session_ = modifier.session;
    field_style_ = modifier.field_style;
    variant_ = modifier.variant;
    spin_style_ = modifier.spin_style;
    placement_ = modifier.placement;
    invalid_ = modifier.invalid;
    has_label_ = modifier.has_label;
    has_affix_ = modifier.has_affix;
    label_ = modifier.label;
    current_value_ = modifier.current_value;
    minimum_ = modifier.minimum;
    maximum_ = modifier.maximum;
    step_ = modifier.step;
    if (session_) {
      session_->enabled = next_enabled;
      session_->invalidate_surface = [this] {
        InvalidatePaint(PaintInvalidation::Both);
        InvalidateSemantics();
      };
      if (previous_enabled != next_enabled && (has_label_ || has_affix_)) {
        session_->BumpRevision();
      }
    }
    if (!next_enabled) {
      hovered_ = false;
    }
    InvalidatePaint(PaintInvalidation::Both);
    if (semantics_changed) {
      InvalidateSemantics();
    }
  }

  void OnInteraction(ViewNode&, const InteractionState& interaction, const std::optional<InteractionEvent>&) override {
    const bool previous_enabled = session_ ? session_->enabled : true;
    const bool next_enabled = interaction.enabled;
    if (session_) {
      session_->enabled = next_enabled;
    }
    if (!next_enabled) {
      hovered_ = false;
    }
    if (previous_enabled != next_enabled) {
      InvalidatePaint(PaintInvalidation::Both);
      if (session_ && (has_label_ || has_affix_)) {
        session_->BumpRevision();
      }
    }
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

  void OnHover(ViewNode&, const HoverEvent& event) override {
    const bool next_hovered = event.type != HoverEventType::Leave;
    if (hovered_ != next_hovered) {
      hovered_ = next_hovered;
      if (session_) {
        session_->field_hovered = hovered_;
      }
      InvalidatePaint(PaintInvalidation::Both);
    }
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    Semantics semantics;
    if (has_label_) {
      semantics.label = label_;
    }
    if (invalid_) {
      semantics.invalid = true;
    }
    if (minimum_.has_value() && maximum_.has_value() && *minimum_ <= *maximum_) {
      semantics.range = SemanticRange{
          *minimum_,
          *maximum_,
          std::clamp(current_value_, *minimum_, *maximum_),
          step_,
      };
    }
    builder.SetOwner(std::move(semantics));
    builder.AddAction(0, SemanticActionKind::Increment);
    builder.AddAction(0, SemanticActionKind::Decrement);
    builder.AddAction(0, SemanticActionKind::SetValue);
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    if (local_id != 0 || !session_ || !session_->enabled) {
      return false;
    }
    if (action.kind == SemanticActionKind::Increment) {
      if (!CanStepDirection(session_->EffectiveBaseValue(), 1, session_->config)) {
        return false;
      }
      session_->StepBy(session_->config.step, true);
      return true;
    }
    if (action.kind == SemanticActionKind::Decrement) {
      if (!CanStepDirection(session_->EffectiveBaseValue(), -1, session_->config)) {
        return false;
      }
      session_->StepBy(-session_->config.step, true);
      return true;
    }
    if (action.kind == SemanticActionKind::SetValue) {
      const auto* value = std::get_if<double>(&action.value);
      if (value == nullptr || !std::isfinite(*value)) {
        return false;
      }
      session_->ApplySemanticValue(*value);
      return true;
    }
    return false;
  }

  void PaintBehindContent(const ViewNode& node, PaintContext& context) const override {
    const Rect bounds = node.Bounds();
    if (bounds.width <= 0.0F || bounds.height <= 0.0F) {
      return;
    }
    const TextFieldVariantStyle& variant_style = detail::ResolveTextFieldVariantStyle(field_style_, variant_);
    const VisualFill& fill = (!node.IsEnabled() && variant_style.disabled_background.has_value())
                                 ? *variant_style.disabled_background
                                 : variant_style.background;
    detail::PaintVisualFill(context, bounds, fill, variant_style.corner_radii);
  }

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
    const Rect bounds = node.Bounds();
    if (bounds.width <= 0.0F || bounds.height <= 0.0F) {
      return;
    }
    const bool enabled = node.IsEnabled();
    const bool focused = session_ && session_->focused;
    const TextFieldVariantStyle& variant_style = detail::ResolveTextFieldVariantStyle(field_style_, variant_);

    // Draw subtle vertical/horizontal separators between the field and step buttons.
    if (spin_style_.divider.alpha > 0.0F && placement_ != SpinBoxButtonPlacement::Hidden) {
      Color divider = spin_style_.divider;
      if (!enabled) {
        divider.alpha *= 0.5F;
      }
      if (placement_ == SpinBoxButtonPlacement::Compact) {
        const float x = std::max(0.0F, bounds.width - spin_style_.button_width);
        context.DrawLine({x, 1.0F}, {x, std::max(1.0F, bounds.height - 1.0F)}, divider, StrokeStyle{.width = 1.0F});
        const float mid_y = bounds.height * 0.5F;
        context.DrawLine({x, mid_y}, {bounds.width - 1.0F, mid_y}, divider, StrokeStyle{.width = 1.0F});
      } else if (placement_ == SpinBoxButtonPlacement::Split) {
        const float left_x = std::min(bounds.width, spin_style_.split_button_width);
        const float right_x = std::max(left_x, bounds.width - spin_style_.split_button_width);
        context.DrawLine({left_x, 1.0F}, {left_x, std::max(1.0F, bounds.height - 1.0F)}, divider,
                         StrokeStyle{.width = 1.0F});
        context.DrawLine({right_x, 1.0F}, {right_x, std::max(1.0F, bounds.height - 1.0F)}, divider,
                         StrokeStyle{.width = 1.0F});
      }
    }

    Color border = variant_style.border;
    float border_width = std::max(0.0F, field_style_.border_width);
    if (!enabled) {
      border = variant_style.disabled_border;
    } else if (invalid_) {
      border = field_style_.validation_error;
      border_width = std::max(0.0F, focused ? field_style_.focused_validation_border_width
                                            : field_style_.validation_border_width);
    } else if (focused) {
      border = variant_style.focused_border;
      border_width = std::max(0.0F, field_style_.focused_border_width);
    } else if (hovered_) {
      border = variant_style.hovered_border;
    }

    if (border_width <= 0.0F || border.alpha <= 0.0F) {
      return;
    }
    if (variant_ == TextFieldVariant::Standard || variant_ == TextFieldVariant::Filled) {
      const float indicator_height = std::min(bounds.height, border_width);
      context.DrawRect({0.0F, bounds.height - indicator_height, bounds.width, indicator_height}, border);
    } else {
      context.DrawBorder(bounds, border, StrokeStyle{.width = border_width}, variant_style.corner_radii);
    }
  }

private:
  std::shared_ptr<SpinBoxSession> session_;
  TextFieldStyle field_style_;
  TextFieldVariant variant_ = TextFieldVariant::Outlined;
  SpinBoxStyle spin_style_;
  SpinBoxButtonPlacement placement_ = SpinBoxButtonPlacement::Compact;
  bool invalid_ = false;
  bool has_label_ = false;
  bool has_affix_ = false;
  StringVariant label_;
  double current_value_ = 0.0;
  std::optional<double> minimum_;
  std::optional<double> maximum_;
  double step_ = 1.0;
  bool hovered_ = false;
};

const detail::ModifierDescriptor& SpinBoxSurfaceModifier::Descriptor() {
  return detail::ModifierDescriptorFor<SpinBoxSurfaceModifier, SpinBoxSurfaceExtension>();
}

struct SpinBoxStepButtonModifier {
  static const detail::ModifierDescriptor& Descriptor();

  std::shared_ptr<SpinBoxSession> session;
  SpinBoxStyle style;
  SpinBoxButtonPlacement placement = SpinBoxButtonPlacement::Compact;
  int direction = 1;
  bool can_step = true;
  StringVariant semantic_label;

  bool operator==(const SpinBoxStepButtonModifier& other) const {
    return session == other.session && style == other.style && placement == other.placement &&
           direction == other.direction && can_step == other.can_step && semantic_label == other.semantic_label;
  }
};

class SpinBoxStepButtonExtension final : public NodeExtension {
public:
  SpinBoxStepButtonExtension(ViewNode& node, const SpinBoxStepButtonModifier& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode& node, const SpinBoxStepButtonModifier& modifier) {
    const bool previous_can_step = can_step_;
    session_ = modifier.session;
    style_ = modifier.style;
    placement_ = modifier.placement;
    direction_ = modifier.direction;
    can_step_ = modifier.can_step;
    semantic_label_ = modifier.semantic_label;
    if (!node.IsEnabled() || !can_step_) {
      hovered_ = false;
      if (pressed_) {
        CancelPress();
      }
    }
    InvalidatePaint();
    if (previous_can_step != can_step_) {
      InvalidateSemantics();
    }
  }

  void OnInteraction(ViewNode&, const InteractionState& interaction, const std::optional<InteractionEvent>&) override {
    if (!interaction.enabled) {
      hovered_ = false;
      CancelPress();
    }
    InvalidatePaint();
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && can_step_ && node.Bounds().Contains(position);
  }

  void OnHover(ViewNode& node, const HoverEvent& event) override {
    const bool next_hovered = node.IsEnabled() && can_step_ && event.type != HoverEventType::Leave;
    if (hovered_ != next_hovered) {
      hovered_ = next_hovered;
      InvalidatePaint();
    }
  }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    if (!node.IsEnabled() || !session_) {
      CancelPress();
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      if (event.changed_button != PointerButton::Primary || pointer_id_.has_value() || !can_step_) {
        return PointerResult::Ignored;
      }
      pointer_id_ = event.pointer_id;
      pressed_ = true;
      repeat_anchor_pending_ = true;
      last_proposed_ = session_->StepBy(direction_ > 0 ? session_->config.step : -session_->config.step, false);
      InvalidatePaint();
      return PointerResult::Capture;
    }
    if (!pointer_id_.has_value() || *pointer_id_ != event.pointer_id) {
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Move) {
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Up) {
      const double final_proposal = last_proposed_;
      pointer_id_.reset();
      pressed_ = false;
      repeat_anchor_pending_ = false;
      InvalidatePaint();
      session_->events.Emit<SpinBoxEvents::Committed>(final_proposal);
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Cancel) {
      CancelPress();
      return PointerResult::Handled;
    }
    return PointerResult::Ignored;
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    if (!pressed_ || !session_) {
      return {};
    }
    if (!node.IsEnabled() || !CanStepDirection(session_->controlled_value, direction_, session_->config)) {
      return {};
    }
    if (repeat_anchor_pending_) {
      // PointerEvent does not carry the frame clock timestamp, so anchor hold-to-repeat on the first frame after Down.
      next_repeat_time_ = frame.timestamp + style_.repeat_delay;
      repeat_anchor_pending_ = false;
      return {.wake_after = style_.repeat_delay};
    }
    if (frame.timestamp + 1e-9 >= next_repeat_time_) {
      last_proposed_ = session_->StepBy(direction_ > 0 ? session_->config.step : -session_->config.step, false);
      next_repeat_time_ = frame.timestamp + style_.repeat_interval;
      if (!CanStepDirection(last_proposed_, direction_, session_->config)) {
        return {};
      }
      return {.wake_after = style_.repeat_interval};
    }
    return {.wake_after = std::max(0.0, next_repeat_time_ - frame.timestamp)};
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    Semantics semantics;
    semantics.role = SemanticRole::Button;
    semantics.label = semantic_label_;
    builder.SetOwner(std::move(semantics));
    if (can_step_) {
      builder.AddAction(0, SemanticActionKind::Activate);
    }
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    if (local_id != 0 || action.kind != SemanticActionKind::Activate || !session_ || !session_->enabled || !can_step_) {
      return false;
    }
    session_->StepBy(direction_ > 0 ? session_->config.step : -session_->config.step, true);
    return true;
  }

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
    const Rect bounds = node.Bounds();
    if (bounds.width <= 0.0F || bounds.height <= 0.0F) {
      return;
    }
    const bool active = node.IsEnabled() && can_step_;
    if (active && pressed_ && style_.button_press_background.alpha > 0.0F) {
      context.DrawRect(bounds, style_.button_press_background);
    } else if (active && hovered_ && style_.button_hover_background.alpha > 0.0F) {
      context.DrawRect(bounds, style_.button_hover_background);
    }

    Color icon_color = style_.button_foreground;
    if (!active) {
      icon_color = style_.disabled_button_foreground;
    } else if (pressed_) {
      icon_color = style_.pressed_button_foreground;
    } else if (hovered_) {
      icon_color = style_.hovered_button_foreground;
    }
    if (icon_color.alpha <= 0.0F) {
      return;
    }

    const float cx = bounds.width * 0.5F;
    const float cy = bounds.height * 0.5F;
    const float max_extent = std::min(bounds.width, bounds.height) * 0.6F;
    const float extent = std::min(style_.icon_size, max_extent);
    const float half = extent * 0.5F;
    const StrokeStyle stroke{
        .width = 1.5F,
        .cap = StrokeCap::Round,
        .join = StrokeJoin::Round,
    };

    if (placement_ == SpinBoxButtonPlacement::Compact) {
      const float chevron_h = half * 0.55F;
      const float chevron_w = half * 0.85F;
      Path path;
      if (direction_ > 0) {
        path.MoveTo({cx - chevron_w, cy + chevron_h * 0.6F})
            .LineTo({cx, cy - chevron_h * 0.6F})
            .LineTo({cx + chevron_w, cy + chevron_h * 0.6F});
      } else {
        path.MoveTo({cx - chevron_w, cy - chevron_h * 0.6F})
            .LineTo({cx, cy + chevron_h * 0.6F})
            .LineTo({cx + chevron_w, cy - chevron_h * 0.6F});
      }
      context.StrokePath(std::move(path), icon_color, stroke);
    } else {
      const float arm = half * 0.85F;
      context.DrawLine({cx - arm, cy}, {cx + arm, cy}, icon_color, stroke);
      if (direction_ > 0) {
        context.DrawLine({cx, cy - arm}, {cx, cy + arm}, icon_color, stroke);
      }
    }
  }

private:
  void CancelPress() {
    if (!pressed_ && !pointer_id_.has_value()) {
      return;
    }
    pointer_id_.reset();
    pressed_ = false;
    repeat_anchor_pending_ = false;
    InvalidatePaint();
  }

  std::shared_ptr<SpinBoxSession> session_;
  SpinBoxStyle style_;
  SpinBoxButtonPlacement placement_ = SpinBoxButtonPlacement::Compact;
  int direction_ = 1;
  bool can_step_ = true;
  StringVariant semantic_label_;
  bool hovered_ = false;
  bool pressed_ = false;
  std::optional<std::int64_t> pointer_id_;
  bool repeat_anchor_pending_ = false;
  double next_repeat_time_ = 0.0;
  double last_proposed_ = 0.0;
};

const detail::ModifierDescriptor& SpinBoxStepButtonModifier::Descriptor() {
  return detail::ModifierDescriptorFor<SpinBoxStepButtonModifier, SpinBoxStepButtonExtension>();
}

bool HandleSpinBoxKey(const std::shared_ptr<SpinBoxSession>& session, const KeyEvent& event) {
  if (!session || !session->enabled || event.type != KeyEventType::Down) {
    return false;
  }
  const double page_step = session->config.page_step.value_or(session->config.step * 10.0);
  switch (event.key) {
  case Key::ArrowUp:
    session->StepBy(session->config.step, true);
    return true;
  case Key::ArrowDown:
    session->StepBy(-session->config.step, true);
    return true;
  case Key::PageUp:
    session->StepBy(page_step, true);
    return true;
  case Key::PageDown:
    session->StepBy(-page_step, true);
    return true;
  case Key::Escape:
    if (session->draft.has_value()) {
      session->RevertDraft();
      return true;
    }
    return false;
  default:
    return false;
  }
}

bool HandleSpinBoxScroll(const std::shared_ptr<SpinBoxSession>& session, const ScrollInputEvent& event) {
  if (!session || !session->enabled || !session->config.wheel_step || !session->focused) {
    if (session) {
      session->touchpad_scroll_accumulator = 0.0F;
    }
    return false;
  }
  if (event.phase == ScrollInputPhase::Momentum) {
    return false;
  }
  if (event.kind == ScrollInputKind::Touchpad) {
    if (event.phase == ScrollInputPhase::Begin || event.phase == ScrollInputPhase::End ||
        event.phase == ScrollInputPhase::Cancel) {
      session->touchpad_scroll_accumulator = 0.0F;
      return false;
    }
    if (event.delta_y == 0.0F) {
      return false;
    }
    constexpr float touchpad_step_dips = 40.0F;
    session->touchpad_scroll_accumulator += event.delta_y;
    while (std::abs(session->touchpad_scroll_accumulator) >= touchpad_step_dips) {
      const bool increment = session->touchpad_scroll_accumulator < 0.0F;
      session->touchpad_scroll_accumulator += increment ? touchpad_step_dips : -touchpad_step_dips;
      session->StepBy(increment ? session->config.step : -session->config.step, true);
    }
    return true;
  }
  session->touchpad_scroll_accumulator = 0.0F;
  if (event.delta_y == 0.0F) {
    return false;
  }
  // Negative delta_y scrolls upward, matching standard desktop wheel-up = increment semantics.
  const double delta = event.delta_y < 0.0F ? session->config.step : -session->config.step;
  session->StepBy(delta, true);
  return true;
}

bool HasStringContent(const StringVariant& value) {
  return value != StringVariant{};
}

class CompactStepColumnLayout final : public Layout<CompactStepColumnLayout> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const float width = constraints.ConstrainWidth(constraints.min_width);
    // Keep zero intrinsic height on loose passes so CrossAlign::Stretch matches the editor row instead of expanding
    // to a bounded parent viewport height; split the stretched height equally once the parent fixes min_height.
    const float height = constraints.ConstrainHeight(constraints.min_height);
    LayoutResult result;
    const std::size_t count = node.ChildCount();
    const float top_height = count >= 2 ? height * 0.5F : height;
    std::size_t index = 0;
    for (ViewNode& child : node.Children()) {
      const float child_y = index == 0 ? 0.0F : top_height;
      const float child_height = index == 0 ? top_height : std::max(0.0F, height - top_height);
      context.Measure(child, Constraints{width, width, child_height, child_height});
      result.Place(child, {0.0F, child_y});
      ++index;
    }
    result.SetSize({width, height});
    return result;
  }
};

View BuildStepButton(
    const std::shared_ptr<SpinBoxSession>& session,
    const SpinBoxStyle& style,
    SpinBoxButtonPlacement placement,
    int direction,
    bool can_step,
    StringVariant label,
    float width
) {
  // Use Stack{} instead of Spacer(): Spacer defaults to Grow(1.0F), which steals horizontal space from the editor
  // row in Split placement.
  return Stack {}.With(
      Frame{.width = width},
      PointerCursor(can_step ? PointerCursorKind::Hand : PointerCursorKind::Default),
      SpinBoxStepButtonModifier{
          .session = session,
          .style = style,
          .placement = placement,
          .direction = direction,
          .can_step = can_step,
          .semantic_label = std::move(label),
      }
  );
}

std::function<View()> MakeSpinBoxScopeFactory(SpinBoxConfiguration configuration) {
  return [configuration = std::move(configuration)]() -> View {
    const std::shared_ptr<const Environment> environment = detail::CurrentEnvironment();
    const TextFieldStyle field_style = ResolveTextFieldStyle(environment);
    const SpinBoxStyle spin_style = ResolveSpinBoxStyle(environment);
    ValidateSpinBoxStyle(spin_style);

    const EventEmitter events = UseEvents();
    auto session_state = UseState(std::make_shared<SpinBoxSession>());
    auto revision_state = UseState<std::uint64_t>(0);
    const std::uint64_t current_revision = revision_state;
    (void)current_revision;

    const std::shared_ptr<SpinBoxSession> session = session_state.Get();
    const double clamped_value = NormalizeCommittedValue(configuration.value, configuration);
    if (session->has_baseline && session->last_controlled_prop != clamped_value) {
      // External controlled updates supersede any uncommitted draft so the owner stays authoritative.
      session->draft.reset();
    }
    session->config = configuration;
    session->style = spin_style;
    session->events = events;
    session->controlled_value = clamped_value;
    session->last_controlled_prop = clamped_value;
    session->pending_value.reset();
    session->has_baseline = true;
    session->revision = revision_state;

    const TextFieldVariant variant = configuration.variant.value_or(spin_style.variant);
    const TextFieldVariantStyle& variant_style = detail::ResolveTextFieldVariantStyle(field_style, variant);
    const SpinBoxButtonPlacement placement = configuration.button_placement.value_or(spin_style.button_placement);
    const bool is_invalid = configuration.validation.status == ValidationStatus::Invalid;
    const bool has_label = HasStringContent(configuration.label);
    const bool has_prefix = HasStringContent(configuration.prefix);
    const bool has_suffix = HasStringContent(configuration.suffix);
    const bool has_validation_message = is_invalid && HasStringContent(configuration.validation.message);

    const TextEditingValue editing_value =
        session->draft.has_value()
            ? *session->draft
            : TextEditingValue::FromText(FormatSpinBoxValue(clamped_value, configuration));

    const bool expects_decimal =
        (configuration.decimals.has_value() && *configuration.decimals > 0U) || InferStepDecimals(configuration.step) > 0U;
    TextInputConfiguration input_config;
    input_config.type = expects_decimal ? TextInputType::Decimal : TextInputType::Number;
    input_config.action = TextInputAction::Done;
    input_config.autocorrect = false;

    TextField inner_field(editing_value);
    inner_field = std::move(inner_field)
                      .Label(configuration.label)
                      .Placeholder(configuration.placeholder)
                      .Align(configuration.text_align)
                      .VerticalAlign(TextVerticalAlign::Center)
                      .InputConfiguration(input_config)
                      .On<TextFieldEvents::Changed>([session](const TextEditingValue& next) {
                        session->draft = next;
                        session->BumpRevision();
                      })
                      .On<TextFieldEvents::Submitted>([session] { session->CommitDraft(); })
                      .On<ViewEvents::FocusChanged>([session](bool focused) {
                        session->focused = focused;
                        if (!focused) {
                          session->touchpad_scroll_accumulator = 0.0F;
                        }
                        session->NotifyVisualChanged();
                        session->BumpRevision();
                        if (!focused && session->draft.has_value()) {
                          session->CommitDraft();
                        }
                      })
                      .On<ViewEvents::KeyIntercept>(
                          [session](const KeyEvent& event) { return HandleSpinBoxKey(session, event); }
                      );

    ThemeDefinition inner_theme;
    inner_theme.Set(MakeEmbeddedTextFieldStyle(field_style));

    const double step_base = session->EffectiveBaseValue();
    const bool can_increment = CanStepDirection(step_base, 1, configuration);
    const bool can_decrement = CanStepDirection(step_base, -1, configuration);

    const Color affix_color = session->enabled ? spin_style.affix_foreground : spin_style.disabled_affix_foreground;
    std::vector<View> content_children;
    if (has_prefix) {
      content_children.push_back(
          Text(configuration.prefix)
              .Style(TextStyle{field_style.text_style.font, affix_color})
              .With(Semantics{.hidden = true})
      );
    }
    content_children.push_back(std::move(inner_field).With(Grow(1.0F)));
    if (has_suffix) {
      content_children.push_back(
          Text(configuration.suffix)
              .Style(TextStyle{field_style.text_style.font, affix_color})
              .With(Semantics{.hidden = true})
      );
    }

    View editor_row = Row(std::move(content_children))
                          .With(
                              Padding(spin_style.padding),
                              Spacing(spin_style.affix_spacing),
                              CrossAlign(CrossAxisAlignment::Center),
                              Grow(1.0F)
                          );

    std::vector<View> box_children;
    if (placement == SpinBoxButtonPlacement::Split) {
      box_children.push_back(BuildStepButton(session, spin_style, placement, -1, can_decrement,
                                             strings::spin_box_decrement, spin_style.split_button_width));
      box_children.push_back(std::move(editor_row));
      box_children.push_back(BuildStepButton(session, spin_style, placement, 1, can_increment,
                                             strings::spin_box_increment, spin_style.split_button_width));
    } else if (placement == SpinBoxButtonPlacement::Compact) {
      box_children.push_back(std::move(editor_row));
      box_children.push_back(
          CompactStepColumnLayout {
            BuildStepButton(session, spin_style, placement, 1, can_increment, strings::spin_box_increment,
                            spin_style.button_width),
            BuildStepButton(session, spin_style, placement, -1, can_decrement, strings::spin_box_decrement,
                            spin_style.button_width),
          }.With(Frame{.width = spin_style.button_width})
      );
    } else {
      box_children.push_back(std::move(editor_row));
    }

    View field_box = Row(std::move(box_children))
                         .On<ViewEvents::ScrollInput>(
                             [session](const ScrollInputEvent& event) { return HandleSpinBoxScroll(session, event); }
                         )
                         .With(
                             Frame{.min_height = std::max(0.0F, spin_style.minimum_height)},
                             CornerRadius(variant_style.corner_radii),
                             ClipChildren(),
                             CrossAlign(CrossAxisAlignment::Stretch),
                             SpinBoxSurfaceModifier{
                                 .session = session,
                                 .field_style = field_style,
                                 .variant = variant,
                                 .spin_style = spin_style,
                                 .placement = placement,
                                 .invalid = is_invalid,
                                 .has_label = has_label,
                                 .has_affix = has_prefix || has_suffix,
                                 .label = configuration.label,
                                 .current_value = clamped_value,
                                 .minimum = configuration.minimum,
                                 .maximum = configuration.maximum,
                                 .step = configuration.step,
                             }
                         );

    // Wrap the scope root in Theme rather than the embedded TextField directly: Environment nodes cannot carry layout
    // modifiers such as Grow, and inner_theme overrides only TextFieldStyle for the embedded editor.
    if ((!has_label || !field_style.show_label) && !has_validation_message) {
      return Theme(inner_theme, std::move(field_box));
    }

    std::vector<View> root_children;
    if (has_label && field_style.show_label) {
      TextStyle label_style = field_style.floating_label_style;
      if (!session->enabled) {
        label_style.foreground = field_style.disabled_label;
      } else if (is_invalid) {
        label_style.foreground = field_style.error_label;
      } else if (session->focused) {
        label_style.foreground = field_style.focused_label;
      }
      root_children.push_back(
          Text(configuration.label)
              .Style(label_style)
              .With(Padding(EdgeInsets{.bottom = field_style.label_spacing}), Semantics{.hidden = true})
      );
    }
    root_children.push_back(std::move(field_box));
    if (has_validation_message) {
      root_children.push_back(
          Text(configuration.validation.message)
              .Style(field_style.validation_text_style)
              .With(Padding(EdgeInsets{.top = field_style.validation_spacing}))
      );
    }
    return Theme(inner_theme, Column(std::move(root_children)).With(CrossAlign(CrossAxisAlignment::Stretch)));
  };
}

const detail::ModifierDescriptor& SpinBoxConfiguration::Descriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec, detail::ModifierSpec& modifier, const std::shared_ptr<const Environment>&,
         detail::AppResources&) {
        const auto& configuration = *static_cast<const SpinBoxConfiguration*>(modifier.value.get());
        spec.scope_factory = MakeSpinBoxScopeFactory(configuration);
      },
      nullptr,
      nullptr,
      false,
      nullptr,
      nullptr,
  };
  return descriptor;
}

} // namespace

SpinBox::SpinBox(double value)
    : detail::TypedView<SpinBox>(std::make_shared<detail::ViewSpec>(detail::NodeKind::Scope)), value_(value) {
  if (!std::isfinite(value)) {
    throw std::invalid_argument("HuxerUI SpinBox value must be finite");
  }
  UpdateModifier();
}

SpinBox SpinBox::Label(StringVariant value) && {
  label_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Placeholder(StringVariant value) && {
  placeholder_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Range(double minimum, double maximum) && {
  if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum > maximum) {
    throw std::invalid_argument("HuxerUI SpinBox range must be finite and non-decreasing");
  }
  minimum_ = minimum;
  maximum_ = maximum;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Minimum(double minimum) && {
  if (!std::isfinite(minimum)) {
    throw std::invalid_argument("HuxerUI SpinBox minimum must be finite");
  }
  if (maximum_.has_value() && minimum > *maximum_) {
    throw std::invalid_argument("HuxerUI SpinBox minimum must not exceed maximum");
  }
  minimum_ = minimum;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Maximum(double maximum) && {
  if (!std::isfinite(maximum)) {
    throw std::invalid_argument("HuxerUI SpinBox maximum must be finite");
  }
  if (minimum_.has_value() && maximum < *minimum_) {
    throw std::invalid_argument("HuxerUI SpinBox maximum must not be less than minimum");
  }
  maximum_ = maximum;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Step(double step) && {
  if (!std::isfinite(step) || step <= 0.0) {
    throw std::invalid_argument("HuxerUI SpinBox step must be positive and finite");
  }
  step_ = step;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::PageStep(double step) && {
  if (!std::isfinite(step) || step <= 0.0) {
    throw std::invalid_argument("HuxerUI SpinBox page step must be positive and finite");
  }
  page_step_ = step;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Decimals(unsigned int digits) && {
  if (digits > max_spin_box_decimals) {
    throw std::invalid_argument("HuxerUI SpinBox decimals must not exceed 15");
  }
  decimals_ = digits;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Prefix(StringVariant value) && {
  prefix_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Suffix(StringVariant value) && {
  suffix_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Variant(TextFieldVariant value) && {
  variant_ = value;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Align(TextAlign value) && {
  text_align_ = value;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::ButtonPlacement(SpinBoxButtonPlacement placement) && {
  button_placement_ = placement;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Wrap(bool wrap) && {
  wrap_ = wrap;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::WheelStep(bool enabled) && {
  wheel_step_ = enabled;
  UpdateModifier();
  return std::move(*this);
}

SpinBox SpinBox::Validation(ValidationResult value) && {
  validation_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

void SpinBox::UpdateModifier() {
  SetModifier(detail::MakeModifierSpec(SpinBoxConfiguration{
      .value = value_,
      .minimum = minimum_,
      .maximum = maximum_,
      .step = step_,
      .page_step = page_step_,
      .decimals = decimals_,
      .label = label_,
      .placeholder = placeholder_,
      .prefix = prefix_,
      .suffix = suffix_,
      .variant = variant_,
      .text_align = text_align_,
      .button_placement = button_placement_,
      .wrap = wrap_,
      .wheel_step = wheel_step_,
      .validation = validation_,
  }));
}

} // namespace huxerui
