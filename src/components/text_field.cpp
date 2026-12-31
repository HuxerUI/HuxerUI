#include "runtime/mounted_node_internal.h"
#include "runtime/gesture_internal.h"
#if defined(__EMSCRIPTEN__) || (defined(__linux__) && !defined(__ANDROID__))
#include "internal_access.h"
#endif
#include "graphics/geometry_internal.h"
#include "graphics/paint_internal.h"
#include "resources/resource_internal.h"
#include "text_field_internal.h"
#include "text/text_input_internal.h"
#include "text/text_internal.h"
#include "macros_internal.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace huxerui {
namespace {

bool IsSingleUtf8CodePoint(std::string_view text) noexcept {
  if (text.empty()) {
    return false;
  }
  const std::uint8_t first = static_cast<std::uint8_t>(text.front());
  std::size_t length = 1;
  if ((first & 0xE0U) == 0xC0U) {
    length = 2;
  } else if ((first & 0xF0U) == 0xE0U) {
    length = 3;
  } else if ((first & 0xF8U) == 0xF0U) {
    length = 4;
  }
  return text.size() == length;
}

class SecureTextLayout final : public detail::TextLayoutBackend {
public:
  SecureTextLayout(std::unique_ptr<detail::TextLayoutBackend> visual_layout, std::vector<TextOffset> boundaries)
      : visual_layout_(std::move(visual_layout)), boundaries_(std::move(boundaries)) {}

  Size Measure() const override {
    return visual_layout_->Measure();
  }

  TextPosition HitTest(Point point) const override {
    const TextPosition visual = visual_layout_->HitTest(point);
    const auto index = static_cast<std::size_t>(
        std::clamp<TextOffset>(visual.offset, 0, static_cast<TextOffset>(boundaries_.size() - 1))
    );
    return {
        boundaries_[index],
        visual.affinity,
    };
  }

  Rect CaretRect(TextOffset offset, TextAffinity affinity) const override {
    return visual_layout_->CaretRect(VisualOffset(offset, affinity == TextAffinity::Downstream), affinity);
  }

  std::vector<Rect> RangeRects(TextRange range) const override {
    if (range.IsCollapsed()) {
      return {};
    }
    return visual_layout_->RangeRects({
        VisualOffset(range.start, false),
        VisualOffset(range.end, true),
    });
  }

  TextOffset PreviousCaretOffset(TextOffset offset) const override {
    const auto found = std::lower_bound(boundaries_.begin(), boundaries_.end(), offset);
    return found == boundaries_.begin() ? boundaries_.front() : *std::prev(found);
  }

  TextOffset NextCaretOffset(TextOffset offset) const override {
    const auto found = std::upper_bound(boundaries_.begin(), boundaries_.end(), offset);
    return found == boundaries_.end() ? boundaries_.back() : *found;
  }

private:
  TextOffset VisualOffset(TextOffset offset, bool round_up) const {
    const auto found = std::lower_bound(boundaries_.begin(), boundaries_.end(), offset);
    if (found == boundaries_.end()) {
      return static_cast<TextOffset>(boundaries_.size() - 1);
    }
    const TextOffset index = static_cast<TextOffset>(std::distance(boundaries_.begin(), found));
    if (*found == offset || round_up || found == boundaries_.begin()) {
      return index;
    }
    return index - 1;
  }

  std::unique_ptr<detail::TextLayoutBackend> visual_layout_;
  std::vector<TextOffset> boundaries_;
};

struct PreparedTextLayout {
  std::unique_ptr<detail::TextLayoutBackend> text_layout;
  std::string display_text;
};

bool ParagraphLayoutOptionsEqual(const TextLayoutOptions& left, const TextLayoutOptions& right) noexcept {
  return left.shaping == right.shaping && left.align == right.align && left.wrap == right.wrap;
}

std::vector<TextOffset> CollectGraphemeBoundaries(detail::TextLayoutBackend& layout, std::string_view text) {
  const TextOffset length = detail::Utf16Length(text).value_or(0);
  std::vector<TextOffset> boundaries{0};
  while (boundaries.back() < length) {
    const TextOffset next = layout.NextCaretOffset(boundaries.back());
    if (next <= boundaries.back() || next > length) {
      throw std::logic_error("HuxerUI platform returned an invalid text boundary");
    }
    boundaries.push_back(next);
  }
  return boundaries;
}

PreparedTextLayout PrepareTextFieldLayout(
    UiWindow& ui_window,
    std::string_view text,
    const TextStyle& style,
    float max_width,
    bool secure,
    const TextLayoutOptions& options
) {
  if (!secure) {
    return {
        ui_window.CreatePlatformTextLayout(text, style, max_width, options),
        std::string(text),
    };
  }

  auto source = ui_window.CreatePlatformTextLayout(text, style, max_width, options);
  if (!source) {
    return {};
  }
  std::vector<TextOffset> boundaries = CollectGraphemeBoundaries(*source, text);

  std::string display_text;
  constexpr std::string_view bullet = "\xE2\x80\xA2";
  display_text.reserve((boundaries.size() - 1) * bullet.size());
  for (std::size_t index = 1; index < boundaries.size(); ++index) {
    display_text.append(bullet);
  }
  auto visual = ui_window.CreatePlatformTextLayout(display_text, style, max_width, options);
  if (!visual) {
    return {};
  }
  return {
      std::make_unique<SecureTextLayout>(std::move(visual), std::move(boundaries)),
      std::move(display_text),
  };
}

void ValidateConfiguration(const TextInputConfiguration& configuration) {
  if (configuration.secure && configuration.multiline) {
    throw std::invalid_argument("HuxerUI TextField cannot be both secure and multiline");
  }
  if (!configuration.multiline && configuration.action == TextInputAction::Newline) {
    throw std::invalid_argument("HuxerUI TextField newline action requires multiline input");
  }
}

void ValidateLimits(
    const TextInputConfiguration& configuration, std::size_t min_lines, const std::optional<std::size_t>& max_lines
) {
  if (min_lines == 0 || (max_lines.has_value() && *max_lines == 0)) {
    throw std::invalid_argument("HuxerUI TextField line limits must be greater than zero");
  }
  if (max_lines.has_value() && min_lines > *max_lines) {
    throw std::invalid_argument("HuxerUI TextField minimum lines cannot exceed maximum lines");
  }
  if (!configuration.multiline && (min_lines != 1 || (max_lines.has_value() && *max_lines != 1))) {
    throw std::invalid_argument("HuxerUI TextField line limits greater than one require multiline input");
  }
}

Rect ContainedIconBounds(Size intrinsic, Rect bounds) {
  if (intrinsic.width <= 0.0F || intrinsic.height <= 0.0F || bounds.IsEmpty()) {
    return {};
  }
  const float scale = std::min(bounds.width / intrinsic.width, bounds.height / intrinsic.height);
  const Size size{
      intrinsic.width * scale,
      intrinsic.height * scale,
  };
  return {
      bounds.x + (bounds.width - size.width) * 0.5F,
      bounds.y + (bounds.height - size.height) * 0.5F,
      size.width,
      size.height,
  };
}

void PaintTextFieldIcon(PaintContext& context, const detail::ResolvedImageAsset& icon, Rect bounds, Color tint) {
  std::visit(
      [&](const auto& asset) {
        const Size intrinsic = asset.IntrinsicSize();
        const Rect destination = ContainedIconBounds(intrinsic, bounds);
        if (destination.IsEmpty()) {
          return;
        }
        const Rect source{0.0F, 0.0F, intrinsic.width, intrinsic.height};
        using Asset = std::decay_t<decltype(asset)>;
        if constexpr (!std::is_same_v<Asset, VectorAsset>) {
          context.DrawImageRect(asset, source, destination, ImageSampling::Linear);
        } else {
          context.DrawImageRect(asset, source, destination, tint);
        }
      },
      icon
  );
}

Path OutlinedBorderPath(Rect frame, float width, CornerRadii corner_radii, float gap_start, float gap_end) {
  const float inset = width * 0.5F;
  const Rect centerline{
      frame.x + inset,
      frame.y + inset,
      std::max(0.0F, frame.width - width),
      std::max(0.0F, frame.height - width),
  };
  corner_radii = {
      std::max(0.0F, corner_radii.top_left - inset),
      std::max(0.0F, corner_radii.top_right - inset),
      std::max(0.0F, corner_radii.bottom_right - inset),
      std::max(0.0F, corner_radii.bottom_left - inset),
  };
  corner_radii = detail::NormalizeCornerRadii(centerline, corner_radii);
  const float right = centerline.x + centerline.width;
  const float bottom = centerline.y + centerline.height;
  const float minimum_gap = centerline.x + corner_radii.top_left;
  const float maximum_gap = right - corner_radii.top_right;
  if (maximum_gap <= minimum_gap) {
    return Path::RoundedRect(centerline, corner_radii);
  }
  const float start = std::clamp(gap_start, minimum_gap, maximum_gap);
  const float end = std::clamp(gap_end, start, maximum_gap);
  if (end <= start) {
    return Path::RoundedRect(centerline, corner_radii);
  }

  constexpr float cubic_circle = 0.5522847498F;
  Path path;
  path.MoveTo({end, centerline.y})
      .LineTo({right - corner_radii.top_right, centerline.y})
      .CubicTo(
          {right - corner_radii.top_right * (1.0F - cubic_circle), centerline.y},
          {right, centerline.y + corner_radii.top_right * (1.0F - cubic_circle)},
          {right, centerline.y + corner_radii.top_right}
      )
      .LineTo({right, bottom - corner_radii.bottom_right})
      .CubicTo(
          {right, bottom - corner_radii.bottom_right * (1.0F - cubic_circle)},
          {right - corner_radii.bottom_right * (1.0F - cubic_circle), bottom},
          {right - corner_radii.bottom_right, bottom}
      )
      .LineTo({centerline.x + corner_radii.bottom_left, bottom})
      .CubicTo(
          {centerline.x + corner_radii.bottom_left * (1.0F - cubic_circle), bottom},
          {centerline.x, bottom - corner_radii.bottom_left * (1.0F - cubic_circle)},
          {centerline.x, bottom - corner_radii.bottom_left}
      )
      .LineTo({centerline.x, centerline.y + corner_radii.top_left})
      .CubicTo(
          {centerline.x, centerline.y + corner_radii.top_left * (1.0F - cubic_circle)},
          {centerline.x + corner_radii.top_left * (1.0F - cubic_circle), centerline.y},
          {centerline.x + corner_radii.top_left, centerline.y}
      )
      .LineTo({start, centerline.y});
  return path;
}

bool HasTextFieldIndicator(TextFieldVariant variant) {
  return variant == TextFieldVariant::Standard || variant == TextFieldVariant::Filled;
}

struct TextFieldVariantVisual {
  TextFieldVariant variant;

  static const detail::ModifierDescriptor& Descriptor() {
    static const detail::ModifierDescriptor descriptor{
        [](detail::ViewSpec& spec, detail::ModifierSpec& modifier, const std::shared_ptr<const Environment>&,
           detail::AppResources&) {
          const auto& style = std::any_cast<const TextFieldStyle&>(
              spec.layout_values.at(typeid(detail::TextFieldStyleBinding)).value
          );
          const auto* visual = static_cast<const TextFieldVariantVisual*>(modifier.value.get());
          const auto& surface = detail::ResolveTextFieldVariantStyle(style, visual->variant);
          spec.properties.frame.min_height = std::max(0.0F, surface.minimum_height);
          spec.properties.corner_radii = surface.corner_radii;
        },
        nullptr,
        nullptr,
        false,
        nullptr,
        nullptr,
    };
    return descriptor;
  }
};

class TextFieldClient final : public TextInputClient, public TextSelectionClient {
public:
  void Attach(detail::MountedNode& node) noexcept {
    node_ = &node;
  }

  void Detach() noexcept {
    node_ = nullptr;
  }

  void BuildSemantics(SemanticBuilder& builder) const {
    Semantics semantics;
    semantics.role = SemanticRole::TextField;
    semantics.label = label_;
    if (!configuration_.secure) {
      semantics.value = editing_.value.text;
    }
    semantics.placeholder = placeholder_;
    semantics.read_only = configuration_.read_only;
    semantics.invalid = validation_.IsInvalid();
    if (!validation_.message.empty()) {
      semantics.error = validation_.message;
    }
    builder.SetOwner(std::move(semantics));
    if (!configuration_.read_only) {
      builder.AddAction(0, SemanticActionKind::SetText);
    }
    if (!configuration_.secure) {
      builder.AddAction(0, SemanticActionKind::SetSelection);
    }
    if (node_ && HasTrailingIconAction()) {
      Semantics action_semantics{.role = SemanticRole::Button, .label = *trailing_icon_semantic_label_};
      builder.AddChild(1, TrailingIconActionBounds(*node_), std::move(action_semantics), true);
      builder.AddAction(1, SemanticActionKind::Activate);
    }
  }

  bool HasTrailingIconAction() const noexcept {
    return trailing_icon_.has_value() && trailing_icon_semantic_label_.has_value() &&
           detail::HasEventBinding<TextFieldEvents::TrailingIconClick>(event_bindings_);
  }

  Rect TrailingIconActionBounds(const detail::MountedNode& node) const {
    const Rect frame = EditorFrame(node);
    const Rect icon = IconBounds(node, false);
    const float minimum_size = std::max(0.0F, trailing_icon_action_style_.minimum_interactive_size);
    const float desired_size = std::max(IconSize(false), minimum_size);
    const float width = std::min(desired_size, frame.width);
    const float height = std::min(desired_size, frame.height);
    return {
        std::clamp(icon.x + icon.width * 0.5F - width * 0.5F, frame.x, frame.x + frame.width - width),
        std::clamp(icon.y + icon.height * 0.5F - height * 0.5F, frame.y, frame.y + frame.height - height),
        width,
        height,
    };
  }

  bool PerformSemanticAction(const SemanticAction& action) {
    if (action.kind == SemanticActionKind::SetSelection) {
      if (configuration_.secure) {
        return false;
      }
      const auto* range = std::get_if<TextRange>(&action.value);
      if (range == nullptr) {
        return false;
      }
      TextInputCommand command;
      command.kind = TextInputCommandKind::SetSelection;
      command.selection_after = TextSelection{range->start, range->end, TextAffinity::Downstream};
      return ApplyCommands({command}).result_code == TextInputResultCode::Ok;
    }
    if (action.kind != SemanticActionKind::SetText || configuration_.read_only) {
      return false;
    }
    const auto* text = std::get_if<std::string>(&action.value);
    if (text == nullptr) {
      return false;
    }
    const std::optional<TextOffset> inserted_length = detail::Utf16Length(*text);
    if (!inserted_length.has_value()) {
      return false;
    }

    std::vector<TextInputCommand> commands;
    detail::TextFieldEditingState replacement_state = editing_;
    if (editing_.value.composition.has_value()) {
      TextInputCommand cancel;
      cancel.kind = TextInputCommandKind::CancelComposition;
      commands.push_back(cancel);
      const detail::TextInputReductionResult cancelled = detail::ReduceTextInputCommands(editing_, commands);
      if (cancelled.status != detail::TextInputReductionStatus::Accepted) {
        return false;
      }
      replacement_state = cancelled.state;
    }
    const std::optional<TextOffset> replaced_length = detail::Utf16Length(replacement_state.value.text);
    if (!replaced_length.has_value()) {
      return false;
    }

    TextInputCommand commit;
    commit.kind = TextInputCommandKind::CommitText;
    commit.coordinate_space = TextInputCoordinateSpace::Text;
    commit.target = TextRange{0, *replaced_length};
    commit.text = *text;
    commit.selection_after = TextSelection{*inserted_length, *inserted_length, TextAffinity::Downstream};
    commands.push_back(std::move(commit));
    return ApplyCommands(commands).result_code == TextInputResultCode::Ok;
  }

  void Update(detail::MountedNode& node, const detail::TextFieldModifier& modifier) {
    const std::string& label = detail::StringLiteral(modifier.label);
    const std::string& placeholder = detail::StringLiteral(modifier.placeholder);
    std::optional<std::string> trailing_icon_semantic_label;
    if (modifier.trailing_icon_semantic_label.has_value()) {
      if (detail::IsBlankStringVariantLiteral(*modifier.trailing_icon_semantic_label)) {
        throw std::invalid_argument("HuxerUI TextField trailing icon semantic label must not be empty");
      }
      trailing_icon_semantic_label = detail::StringLiteral(*modifier.trailing_icon_semantic_label);
    }
    const detail::ResolvedValidationResult validation{
        modifier.validation.status,
        detail::StringLiteral(modifier.validation.message),
    };
    const auto resolved_icon = [](const std::optional<ImageVariant>& icon) {
      if (!icon.has_value()) {
        return std::optional<detail::ResolvedImageAsset>{};
      }
      return std::visit(
          [](const auto& image) -> std::optional<detail::ResolvedImageAsset> {
            using Image = std::decay_t<decltype(image)>;
            if constexpr (std::same_as<Image, ImageResource>) {
              throw std::logic_error("HuxerUI unresolved TextField icon reached mounted state");
            } else {
              return detail::ResolvedImageAsset{image};
            }
          },
          *icon
      );
    };
    const std::optional<detail::ResolvedImageAsset> leading_icon = resolved_icon(modifier.leading_icon);
    const std::optional<detail::ResolvedImageAsset> trailing_icon = resolved_icon(modifier.trailing_icon);

    ValidateConfiguration(modifier.configuration);
    ValidateLimits(modifier.configuration, modifier.min_lines, modifier.max_lines);
    if (!detail::IsValidTextEditingValue(modifier.value)) {
      throw std::invalid_argument("HuxerUI TextField value is invalid");
    }
    if (!detail::Utf16Length(label).has_value()) {
      throw std::invalid_argument("HuxerUI TextField label must contain valid UTF-8");
    }
    if (!detail::Utf16Length(placeholder).has_value()) {
      throw std::invalid_argument("HuxerUI TextField placeholder must contain valid UTF-8");
    }
    if (trailing_icon_semantic_label.has_value() && !detail::Utf16Length(*trailing_icon_semantic_label).has_value()) {
      throw std::invalid_argument("HuxerUI TextField trailing icon semantic label must contain valid UTF-8");
    }
    if (!detail::Utf16Length(validation.message).has_value()) {
      throw std::invalid_argument("HuxerUI TextField validation message must contain valid UTF-8");
    }
    if (!initialized_ && modifier.value.composition.has_value()) {
      throw std::invalid_argument("HuxerUI TextField initial value must not contain a composition");
    }

    Attach(node);
    event_bindings_ = node.event_bindings;
    const bool text_layout_mode_changed =
        initialized_ && (configuration_.multiline != modifier.configuration.multiline ||
                         configuration_.secure != modifier.configuration.secure);
    const bool text_layout_options_changed = initialized_ && text_layout_options_ != modifier.text_layout_options;
    const bool text_shaping_changed =
        initialized_ && text_layout_options_.shaping != modifier.text_layout_options.shaping;
    const bool paragraph_layout_options_changed =
        initialized_ && !ParagraphLayoutOptionsEqual(text_layout_options_, modifier.text_layout_options);
    const bool authoritative_value_changed = initialized_ && modifier.value != authoritative_value_;
    const bool length_limit_changed = initialized_ && max_length_ != modifier.max_length;
    const bool validation_changed = validation_ != validation;
    const bool label_changed = label_ != label;
    configuration_ = modifier.configuration;
    text_layout_options_ = modifier.text_layout_options;
    min_lines_ = modifier.min_lines;
    max_lines_ = modifier.max_lines;
    max_length_ = modifier.max_length;
    authoritative_value_ = modifier.value;
    validation_ = validation;
    if (length_limit_changed) {
      ClearHistory();
    }
    ConfigureScrollNode(node);
    label_ = label;
    placeholder_ = placeholder;
    leading_icon_ = leading_icon;
    trailing_icon_ = trailing_icon;
    trailing_icon_semantic_label_ = std::move(trailing_icon_semantic_label);

    TextFieldStyle next_style = node.LayoutValueOr<detail::TextFieldStyleBinding>(TextFieldStyle::Default());
    trailing_icon_action_style_ =
        node.LayoutValueOr<detail::TextFieldTrailingIconActionStyleBinding>(IconButtonStyle::Default());
    const TextFieldVariant next_variant = modifier.variant.value_or(next_style.variant);
    const TextFieldVariantStyle next_variant_style = detail::ResolveTextFieldVariantStyle(next_style, next_variant);
    next_style.text_style = node.properties.text_style;
    corner_radii_ = node.properties.corner_radii;
    const bool placement_changed = next_style.label_placement != style_.label_placement;
    if (placement_changed) {
      label_progress_initialized_ = false;
    }
    if (!initialized_ || text_layout_mode_changed || text_shaping_changed || placement_changed ||
        next_style.text_style.font != style_.text_style.font ||
        next_style.label_style.font != style_.label_style.font ||
        next_style.floating_label_style.font != style_.floating_label_style.font ||
        next_style.placeholder_style.font != style_.placeholder_style.font ||
        next_style.validation_text_style.font != style_.validation_text_style.font || label_changed ||
        placeholder_ != laid_out_placeholder_ || validation_changed) {
      text_layout_.reset();
      label_layout_.reset();
      floating_label_layout_.reset();
      placeholder_layout_.reset();
      validation_layout_.reset();
    } else if (paragraph_layout_options_changed) {
      if (configuration_.multiline) {
        text_layout_.reset();
      }
      placeholder_layout_.reset();
    }
    if (text_layout_options_changed) {
      RequestCaretReveal();
    }
    if (text_layout_mode_changed) {
      if (node.scroll_state) {
        node.scroll_state->offset_x = 0.0F;
        node.scroll_state->offset_y = 0.0F;
      }
      preferred_caret_x_.reset();
      RequestCaretReveal();
    }
    style_ = next_style;
    variant_style_ = next_variant_style;
    variant_ = next_variant;

    if (!initialized_) {
      editing_.value = modifier.value;
      initialized_ = true;
      UpdateLabelTarget(node.interaction.focused);
      return;
    }

    // Environment and style changes may update this retained extension without changing the controlled value.
    // Preserve transient selection and composition until the owner supplies a distinct authoritative value.
    if (!authoritative_value_changed) {
      UpdateLabelTarget(node.interaction.focused);
      return;
    }

    const bool acknowledged = last_emitted_.has_value() && modifier.value == *last_emitted_;
    if (acknowledged) {
      last_emitted_.reset();
      UpdateLabelTarget(node.interaction.focused);
      return;
    }
    if (modifier.value == editing_.value) {
      UpdateLabelTarget(node.interaction.focused);
      return;
    }
    if (modifier.value.composition.has_value()) {
      throw std::invalid_argument("HuxerUI TextField authoritative value must not introduce a composition");
    }

    const bool text_changed = modifier.value.text != editing_.value.text;
    if (text_changed) {
      ClearHistory();
    } else {
      BreakHistoryMerge();
    }
    composition_history_start_.reset();
    editing_ = {
        modifier.value,
        std::nullopt,
    };
    last_emitted_.reset();
    ++revision_;
    if (text_changed) {
      ++content_revision_;
      text_layout_.reset();
    }
    preferred_caret_x_.reset();
    RequestCaretReveal();
    ResetCaretBlink();
    UpdateLabelTarget(node.interaction.focused);
  }

  Size Measure(detail::MountedNode& node, UiWindow& ui_window, Constraints constraints) {
    Attach(node);
    ui_window_ = &ui_window;
    const float next_layout_width = ResolveLayoutWidth(ui_window, constraints);
    if (next_layout_width != text_layout_width_) {
      text_layout_width_ = next_layout_width;
      if (configuration_.multiline) {
        text_layout_.reset();
      }
      label_layout_.reset();
      floating_label_layout_.reset();
      placeholder_layout_.reset();
      RequestCaretReveal();
    }
    const float next_supporting_width =
        constraints.HasBoundedWidth() ? std::max(1.0F, constraints.max_width) : std::numeric_limits<float>::infinity();
    if (next_supporting_width != supporting_layout_width_) {
      supporting_layout_width_ = next_supporting_width;
      if (style_.label_placement == TextFieldLabelPlacement::Above) {
        label_layout_.reset();
      }
      validation_layout_.reset();
    }
    EnsureLayouts(ui_window);
    const Size text_size = text_layout_->Measure();
    const Size label_size = label_layout_ ? label_layout_->Measure() : Size{};
    const Size floating_label_size = floating_label_layout_ ? floating_label_layout_->Measure() : Size{};
    const Size placeholder_size = placeholder_layout_ ? placeholder_layout_->Measure() : Size{};
    const Size validation_size = validation_layout_ ? validation_layout_->Measure() : Size{};
    const bool above = style_.label_placement == TextFieldLabelPlacement::Above;
    const Size inline_label = above ? Size{} : label_size;
    const float editor_content_width =
        std::max({text_size.width, inline_label.width, floating_label_size.width, placeholder_size.width}) +
        IconContentWidth();
    const float content_width = std::max({editor_content_width, label_size.width, validation_size.width});
    const float input_height = std::max(text_size.height, placeholder_size.height);
    const float full_editor_height = std::max(input_height, inline_label.height);
    if (node.scroll_state) {
      node.scroll_state->content_width = configuration_.multiline ? text_size.width : SingleLineContentWidth();
      node.scroll_state->content_height = full_editor_height + ValidationAreaHeight();
    }
    float editor_height = full_editor_height;
    if (configuration_.multiline) {
      const float line_height = text_layout_->CaretRect(0, TextAffinity::Downstream).height;
      editor_height = std::max(editor_height, line_height * static_cast<float>(min_lines_));
      if (max_lines_.has_value()) {
        editor_height = std::min(editor_height, line_height * static_cast<float>(*max_lines_));
      }
    }
    // Reserve the floated position even while the label is resting, so focus never resizes the field.
    const float label_inset = FloatingLabelTopInset();
    if (HasTextFieldIndicator(variant_) && floating_label_layout_) {
      const float gap = std::max(0.0F, style_.label_spacing);
      if (configuration_.multiline) {
        editor_height += floating_label_size.height + gap;
      } else {
        const float stack_height = floating_label_size.height + gap + input_height;
        editor_height = std::max(editor_height, stack_height + 2.0F * gap - node.resolved_padding.Vertical());
      }
    } else if (label_inset > 0.0F) {
      editor_height += label_inset + OutlineLabelClearance(node.resolved_padding.top, label_inset);
    }
    if (variant_ == TextFieldVariant::Plain) {
      if (leading_icon_) {
        editor_height = std::max(editor_height, IconSize(true));
      }
      if (trailing_icon_) {
        editor_height = std::max(editor_height, IconSize(false));
        if (trailing_icon_semantic_label_) {
          editor_height = std::max(editor_height, trailing_icon_action_style_.minimum_interactive_size);
        }
      }
    }
    const float minimum_height = variant_style_.minimum_height + label_inset - node.resolved_padding.Vertical();
    editor_height = std::max(editor_height, minimum_height);
    if (above) {
      editor_height += AboveLabelHeight();
    }
    return constraints.Constrain({
        content_width,
        editor_height + ValidationAreaHeight(),
    });
  }

  bool UpdateEditorScrollOffset(detail::MountedNode& node) {
    const float previous_horizontal_offset = node.scroll_state ? node.scroll_state->offset_x : 0.0F;
    const float previous_vertical_offset = node.scroll_state ? node.scroll_state->offset_y : 0.0F;
    const Rect content = EditorContentRect(node);
    if (node.scroll_state) {
      node.scroll_state->viewport_override = content;
      if (!configuration_.multiline && text_layout_) {
        node.scroll_state->content_width = SingleLineContentWidth();
      }
    }
    UpdateScrollOffset(node, content);
    const bool changed = node.scroll_state && (node.scroll_state->offset_x != previous_horizontal_offset ||
                                               node.scroll_state->offset_y != previous_vertical_offset);
    if (changed) {
      ++revision_;
    }
    return changed;
  }

  void Paint(const detail::MountedNode& node, PaintContext& context, bool hovered, bool trailing_icon_hovered,
             bool trailing_icon_pressed) const {
    if (!text_layout_) {
      return;
    }

    const bool enabled = node.IsEnabled();
    const bool disabled_appearance = node.applies_disabled_appearance;
    const bool invalid = validation_.IsInvalid();
    const float label_progress = std::clamp(label_progress_.Value(), 0.0F, 1.0F);
    TextStyle text_style = style_.text_style;
    TextStyle label_style = style_.label_style;
    TextStyle floating_label_style = style_.floating_label_style;
    TextStyle placeholder_style = style_.placeholder_style;
    if (disabled_appearance) {
      text_style.foreground = style_.disabled_text;
      placeholder_style.foreground = style_.disabled_placeholder;
    }
    const Rect editor_frame = EditorFrame(node);
    const Rect content = EditorContentRect(node);
    const Point origin = TextOrigin(node);
    if (variant_ != TextFieldVariant::Plain) {
      const VisualFill& background = disabled_appearance && variant_style_.disabled_background.has_value()
                                         ? *variant_style_.disabled_background
                                         : variant_style_.background;
      if (enabled && node.interaction.focused && !invalid && variant_style_.focused_shadow) {
        const auto& shadow = *variant_style_.focused_shadow;
        context.DrawShadow(editor_frame, shadow.color, shadow.offset, shadow.blur_radius, shadow.spread, corner_radii_);
      }
      detail::PaintVisualFill(context, editor_frame, background, corner_radii_);
    }
    context.PushClip(editor_frame, corner_radii_);
    context.PushClip(content);

    if (enabled && !editing_.value.selection.IsCollapsed()) {
      for (const Rect& rect : text_layout_->RangeRects(editing_.value.selection.Range())) {
        context.DrawRect(OffsetRect(rect, origin), style_.selection);
      }
    }

    const float placeholder_opacity = floating_label_layout_ ? label_progress : 1.0F;
    if (editing_.value.text.empty() && !placeholder_.empty() && placeholder_layout_ && placeholder_opacity > 0.0F) {
      const Size size = placeholder_layout_->Measure();
      const float placeholder_y = TextVerticalOrigin(node, size);
      placeholder_style.foreground.alpha *= placeholder_opacity;
      context.DrawText(
          {
              content.x,
              placeholder_y,
              content.width,
              size.height,
          },
          placeholder_,
          std::move(placeholder_style),
          text_layout_options_
      );
    } else if (!editing_.value.text.empty()) {
      const Size size = text_layout_->Measure();
      const TextLayoutOptions draw_options =
          configuration_.multiline ? text_layout_options_ : SingleLineTextLayoutOptions();
      const float draw_width = configuration_.multiline
                                   ? content.width
                                   : (content.width > 0.0F ? std::max(content.width, size.width) : 0.0F);
      context.DrawText(
          {
              content.x,
              origin.y,
              draw_width,
              size.height,
          },
          laid_out_text_,
          std::move(text_style),
          draw_options,
          {origin.x - content.x, 0.0F}
      );
    }

    if (enabled && editing_.value.composition.has_value()) {
      for (const Rect& rect : text_layout_->RangeRects(*editing_.value.composition)) {
        const Rect translated = OffsetRect(rect, origin);
        context.DrawRect(
            {
                translated.x,
                translated.y + std::max(0.0F, translated.height - 1.0F),
                translated.width,
                1.0F,
            },
            style_.composition
        );
      }
    }

    if (node.interaction.focused && editing_.value.selection.IsCollapsed() && caret_visible_ && content.width > 0.0F) {
      Rect caret = OffsetRect(
          text_layout_->CaretRect(editing_.value.selection.active, editing_.value.selection.affinity),
          origin
      );
      caret.width = std::max({1.0F, style_.caret_width, caret.width});
      const float right = content.x + content.width;
      if (caret.x >= content.x && caret.x <= right) {
        // The insertion point can be on the clip edge, for example with trailing alignment.
        caret.width = std::min(caret.width, content.width);
        caret.x = std::max(content.x, std::min(caret.x, right - caret.width));
      }
      context.DrawRect(caret, invalid ? style_.error_caret : style_.caret);
    }
    context.PopClip();
    context.PopClip();

    if (leading_icon_.has_value()) {
      PaintTextFieldIcon(context, *leading_icon_, IconBounds(node, true), ResolveIconColor(node, invalid, true));
    }
    if (trailing_icon_.has_value()) {
      const Color icon_color = ResolveIconColor(node, invalid, false);
      if (enabled && HasTrailingIconAction() && (trailing_icon_hovered || trailing_icon_pressed)) {
        const Rect action_bounds = TrailingIconActionBounds(node);
        const float available_size = std::min(action_bounds.width, action_bounds.height);
        const float state_layer_size =
            std::min(std::max(0.0F, trailing_icon_action_style_.state_layer_size), available_size);
        if (state_layer_size > 0.0F) {
          const Rect icon_bounds = IconBounds(node, false);
          const float candidate_x = icon_bounds.x + (icon_bounds.width - state_layer_size) * 0.5F;
          const float candidate_y = icon_bounds.y + (icon_bounds.height - state_layer_size) * 0.5F;
          const float maximum_x = action_bounds.x + action_bounds.width - state_layer_size;
          const float maximum_y = action_bounds.y + action_bounds.height - state_layer_size;
          const float state_layer_x = std::clamp(candidate_x, action_bounds.x, maximum_x);
          const float state_layer_y = std::clamp(candidate_y, action_bounds.y, maximum_y);
          const Rect state_layer{state_layer_x, state_layer_y, state_layer_size, state_layer_size};
          Color state_color = icon_color;
          state_color.alpha *= trailing_icon_pressed ? 0.12F : 0.08F;
          const auto& radii = trailing_icon_action_style_.normal.corner_radii;
          context.DrawRect(state_layer, state_color, radii.value_or(CornerRadii{}));
        }
      }
      PaintTextFieldIcon(context, *trailing_icon_, IconBounds(node, false), icon_color);
    }

    if (validation_layout_) {
      const Rect node_content = node.ContentBounds();
      const Size size = validation_layout_->Measure();
      TextStyle validation_style = style_.validation_text_style;
      if (disabled_appearance) {
        validation_style.foreground = style_.disabled_supporting_text;
      } else if (!invalid) {
        validation_style.foreground = style_.placeholder_style.foreground;
      }
      context.PushClip(node.bounds);
      context.DrawText(
          {
              node_content.x,
              editor_frame.y + editor_frame.height + std::max(0.0F, style_.validation_spacing),
              node_content.width,
              size.height,
          },
          validation_.message,
          std::move(validation_style),
          TextLayoutOptions{.shaping = text_layout_options_.shaping, .wrap = TextWrap::Word}
      );
      context.PopClip();
    }

    float border_width = std::max(0.0F, style_.border_width);
    Color border = variant_style_.border;
    if (disabled_appearance) {
      border = variant_style_.disabled_border;
    } else if (invalid) {
      border_width =
          std::max(
              0.0F,
              node.interaction.focused ? style_.focused_validation_border_width : style_.validation_border_width
          );
      border = style_.validation_error;
    } else if (node.interaction.focused) {
      border_width = std::max(0.0F, style_.focused_border_width);
      border = variant_style_.focused_border;
    } else if (hovered) {
      border = variant_style_.hovered_border;
    }
    if (variant_ != TextFieldVariant::Plain && border_width > 0.0F && border.alpha > 0.0F) {
      if (HasTextFieldIndicator(variant_)) {
        const float indicator_height = std::min(editor_frame.height, border_width);
        context.DrawRect(
            {
                editor_frame.x,
                editor_frame.y + editor_frame.height - indicator_height,
                editor_frame.width,
                indicator_height,
            },
            border
        );
      } else if (floating_label_layout_ && label_progress > 0.0F) {
        const Rect label_bounds = FloatingLabelBounds(node);
        const float gap_half_width =
            (label_bounds.width + std::max(0.0F, style_.label_cutout_padding) * 2.0F) * label_progress * 0.5F;
        const float gap_center = label_bounds.x + label_bounds.width * 0.5F;
        context.StrokePath(
            OutlinedBorderPath(
                editor_frame,
                border_width,
                corner_radii_,
                gap_center - gap_half_width,
                gap_center + gap_half_width
            ),
            border,
            StrokeStyle{.width = border_width, .join = StrokeJoin::Round}
        );
      } else {
        context.DrawBorder(editor_frame, border, StrokeStyle{.width = border_width}, corner_radii_);
      }
    }

    if (label_layout_ && style_.label_placement == TextFieldLabelPlacement::Above) {
      const float height = label_layout_->Measure().height;
      if (editor_frame.y - node.bounds.y >= height) {
        label_style.foreground = ResolveLabelColor(node, invalid, false);
        context.DrawText(
            {node.bounds.x, node.bounds.y, node.bounds.width, height},
            label_,
            std::move(label_style),
            TextLayoutOptions{.shaping = text_layout_options_.shaping, .wrap = TextWrap::NoWrap}
        );
      }
    } else if (label_layout_ && floating_label_layout_) {
      TextStyle animated_label_style = label_progress < 0.5F ? std::move(label_style) : std::move(floating_label_style);
      animated_label_style.font = animated_label_style.font.WithSize(
          style_.label_style.font.Size() +
          (style_.floating_label_style.font.Size() - style_.label_style.font.Size()) * label_progress
      );
      animated_label_style.foreground = detail::InterpolateColor(
          ResolveLabelColor(node, invalid, false),
          ResolveLabelColor(node, invalid, true),
          label_progress
      );
      context.DrawText(
          AnimatedLabelBounds(node, label_progress),
          label_,
          std::move(animated_label_style),
          TextLayoutOptions{.shaping = text_layout_options_.shaping, .wrap = TextWrap::NoWrap}
      );
    }
  }

  NodeExtension::FrameResult
  AdvanceCaret(const detail::MountedNode& node, const FrameInfo& frame, bool& paint_changed) {
    const bool previous_caret_visible = caret_visible_;
    const auto finish = [&](NodeExtension::FrameResult result) {
      paint_changed = caret_visible_ != previous_caret_visible;
      return result;
    };
    if (!node.interaction.focused || !editing_.value.selection.IsCollapsed()) {
      caret_epoch_.reset();
      caret_visible_ = false;
      return finish({});
    }
    const double interval = style_.caret_blink_interval;
    if (frame.reduced_motion || !std::isfinite(interval) || interval <= 0.0) {
      caret_epoch_.reset();
      caret_visible_ = true;
      return finish({});
    }
    if (!caret_epoch_.has_value() || caret_reset_pending_) {
      caret_epoch_ = frame.timestamp;
      caret_reset_pending_ = false;
    }
    const double elapsed = std::max(0.0, frame.timestamp - *caret_epoch_);
    const double phase = std::fmod(elapsed, interval);
    caret_visible_ = static_cast<std::uint64_t>(elapsed / interval) % 2 == 0;
    return finish({
        .wake_after = std::max(0.001, interval - phase),
    });
  }

  bool AdvanceLabel(const FrameInfo& frame, bool& paint_changed) {
    const float previous = label_progress_.Value();
    const bool running = label_progress_.Advance(frame).needs_frame;
    paint_changed = label_progress_.Value() != previous;
    return running;
  }

  void FocusChanged(bool focused) {
    BreakHistoryMerge();
    UpdateLabelTarget(focused);
    if (focused) {
      RequestCaretReveal();
      ResetCaretBlink();
    } else {
      caret_epoch_.reset();
      caret_visible_ = false;
    }
  }

  NodeExtension::PointerResult Pointer(const PointerEvent& event) {
    if (!node_ || !text_layout_) {
      return NodeExtension::PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Cancel) {
      pointer_anchor_.reset();
      pending_touch_selection_.reset();
      pending_touch_origin_.reset();
      return NodeExtension::PointerResult::Handled;
    }
    if (event.type == PointerEventType::Up) {
      pointer_anchor_.reset();
      pending_touch_origin_.reset();
      if (event.device_kind == PointerDeviceKind::Touch && pending_touch_selection_.has_value()) {
        const TextPosition position = *pending_touch_selection_;
        pending_touch_selection_.reset();
        SetSelection({position.offset, position.offset, position.affinity});
      }
      return NodeExtension::PointerResult::Handled;
    }

    if (event.device_kind == PointerDeviceKind::Touch) {
      if (event.type == PointerEventType::Down) {
        pending_touch_selection_ = PositionAt(event.position);
        if (!pending_touch_selection_.has_value()) {
          pending_touch_origin_.reset();
          return NodeExtension::PointerResult::Ignored;
        }
        pending_touch_origin_ = event.position;
        return NodeExtension::PointerResult::Observe;
      }
      if (event.type == PointerEventType::Move && pending_touch_origin_.has_value()) {
        const float distance =
            std::hypot(event.position.x - pending_touch_origin_->x, event.position.y - pending_touch_origin_->y);
        if (distance >= detail::touch_gesture_slop) {
          pending_touch_selection_.reset();
          pending_touch_origin_.reset();
        }
      }
      return pending_touch_selection_.has_value() ? NodeExtension::PointerResult::Observe
                                                  : NodeExtension::PointerResult::Ignored;
    }

    if (event.type == PointerEventType::Move && pointer_anchor_.has_value()) {
      ScrollSelectionAtEdge(event.position);
    }
    const std::optional<TextPosition> position = PositionAt(event.position);
    if (!position.has_value()) {
      return NodeExtension::PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      pointer_anchor_ = position->offset;
      SetSelection({position->offset, position->offset, position->affinity});
      return NodeExtension::PointerResult::Observe;
    }
    if (event.type == PointerEventType::Move && pointer_anchor_.has_value()) {
      SetSelection({*pointer_anchor_, position->offset, position->affinity});
      return NodeExtension::PointerResult::Observe;
    }
    return NodeExtension::PointerResult::Ignored;
  }

  TextInputConfiguration Configuration() const override {
    return configuration_;
  }

  TextInputState State() const override {
    return {
        session_id_,
        revision_,
        content_revision_,
        editing_.value.selection,
        editing_.value.composition,
    };
  }

  TextInputState BeginTextInput(TextInputSessionId session_id) override {
    session_id_ = session_id;
    return State();
  }

  TextInputApplyResult ApplyTextInput(const TextInputCommandBatch& batch) override {
    if (batch.session_id != session_id_) {
      return {
          TextInputResultCode::SessionMismatch,
          TextInputSyncAction::None,
      };
    }
    if (configuration_.read_only) {
      return {
          TextInputResultCode::ReadOnly,
          TextInputSyncAction::None,
      };
    }
    return ApplyCommands(batch.commands);
  }

  TextInputContext
  QueryTextInputContext(TextInputSessionId session_id, TextOffset start, TextOffset length) const override {
    if (session_id != session_id_) {
      TextInputContext result;
      result.result_code = TextInputResultCode::SessionMismatch;
      result.session_id = session_id;
      return result;
    }
    if (start < 0 || length < 0) {
      TextInputContext result;
      result.result_code = TextInputResultCode::Rejected;
      result.session_id = session_id;
      return result;
    }
    return {
        TextInputResultCode::Ok,
        session_id,
        0,
        detail::Utf16Length(editing_.value.text).value_or(0),
        editing_.value.text,
        editing_.value.selection,
        editing_.value.composition,
    };
  }

  TextInputGeometry QueryTextInputGeometry(TextInputSessionId session_id, TextRange range) const override {
    TextInputGeometry result;
    result.session_id = session_id;
    if (session_id != session_id_) {
      result.result_code = TextInputResultCode::SessionMismatch;
      return result;
    }
    if (!node_ || !text_layout_ || !IsValidRange(range)) {
      result.result_code = TextInputResultCode::Rejected;
      return result;
    }

    const Point origin = TextOrigin(*node_);
    result.result_code = TextInputResultCode::Ok;
    result.caret = OffsetRect(
        text_layout_->CaretRect(
            range.end,
            range.end == editing_.value.selection.active ? editing_.value.selection.affinity : TextAffinity::Downstream
        ),
        origin
    );
    for (const Rect& rect : text_layout_->RangeRects(range)) {
      result.range_rects.push_back(OffsetRect(rect, origin));
    }
    return result;
  }

  TextInputPositionResult QueryTextInputPosition(TextInputSessionId session_id, Point point) const override {
    TextInputPositionResult result;
    result.session_id = session_id;
    if (session_id != session_id_) {
      result.result_code = TextInputResultCode::SessionMismatch;
      return result;
    }
    if (!node_ || !text_layout_) {
      result.result_code = TextInputResultCode::Rejected;
      return result;
    }

    const std::optional<TextPosition> position = PositionAt(point);
    if (!position.has_value()) {
      result.result_code = TextInputResultCode::Rejected;
      return result;
    }
    result.result_code = TextInputResultCode::Ok;
    result.position = *position;
    return result;
  }

  TextEditingActionStatus GetTextEditingActionStatus(TextEditingAction action, const Clipboard& clipboard) const override {
    if (!configuration_.read_only) {
      return TextEditingActionStatus::UseDefault;
    }
    const TextRange selection = editing_.value.selection.Range();
    if (action == TextEditingAction::Copy && !selection.IsCollapsed() && clipboard.SupportsSynchronousText()) {
      return TextEditingActionStatus::Handle;
    }
    if (action == TextEditingAction::SelectAll) {
      const TextOffset length = detail::Utf16Length(editing_.value.text).value_or(0);
      if (length > 0 && selection != TextRange{0, length}) {
        return TextEditingActionStatus::Handle;
      }
    }
    return TextEditingActionStatus::UseDefault;
  }

  void PerformTextEditingAction(TextEditingAction action, const Clipboard& clipboard) override {
    if (action == TextEditingAction::SelectAll) {
      const TextOffset length = detail::Utf16Length(editing_.value.text).value_or(0);
      SetSelection({0, length});
      return;
    }
    const std::optional<std::string> selected =
        detail::Utf8TextInRange(editing_.value.text, editing_.value.selection.Range());
    if (selected) {
      clipboard.WriteText(*selected);
    }
  }

  bool ClearSelection() override {
    if (!node_ || !node_->interaction.enabled || editing_.value.selection.IsCollapsed()) {
      return false;
    }
    const auto selection = editing_.value.selection;
    SetSelection({selection.active, selection.active, selection.affinity});
    return true;
  }

  bool SelectWord(Point position) override {
    if (!node_ || !text_layout_) {
      return false;
    }
    const std::optional<TextPosition> text_position = PositionAt(position);
    if (!text_position.has_value()) {
      return false;
    }
    const std::optional<TextRange> range = detail::WordRangeAt(editing_.value.text, text_position->offset);
    if (!range.has_value()) {
      return false;
    }
    SetSelection({range->start, range->end, text_position->affinity});
    return true;
  }

  bool ExtendSelection(Point position, bool start_handle) override {
    if (!node_ || !text_layout_) {
      return false;
    }
    const TextRange range = editing_.value.selection.Range();
    if (range.IsCollapsed()) {
      return false;
    }
    ScrollSelectionAtEdge(position);
    const std::optional<TextPosition> text_position = PositionAt(position);
    if (!text_position.has_value()) {
      return false;
    }
    SetSelection(
        start_handle ? TextSelection{range.end, std::min(text_position->offset, range.end), text_position->affinity}
                     : TextSelection{range.start, std::max(text_position->offset, range.start), text_position->affinity}
    );
    return true;
  }

  std::optional<TextSelectionGeometry> QuerySelectionGeometry() const override {
    if (!node_) {
      return std::nullopt;
    }
    if (!text_layout_) {
      return TextSelectionGeometry{};
    }
    const TextRange range = editing_.value.selection.Range();
    const Point origin = TextOrigin(*node_);
    const Rect start = OffsetRect(text_layout_->CaretRect(range.start, TextAffinity::Downstream), origin);
    const Rect end = OffsetRect(text_layout_->CaretRect(range.end, TextAffinity::Downstream), origin);
    return TextSelectionGeometry{start, end, start};
  }

  Color SelectionHandleColor() const noexcept override {
    return style_.caret;
  }

  void ViewportScrolled() noexcept override {
    caret_reveal_pending_ = false;
    if (node_ && node_->scroll_state) {
      node_->scroll_state->allows_automatic_reveal = false;
      ++revision_;
    }
  }

  TextInputKeyResult HandleTextKey(const KeyEvent& event) override {
    if (event.type != KeyEventType::Down) {
      return TextInputKeyResult::Unhandled;
    }
    if (configuration_.read_only) {
      return TextInputKeyResult::Unhandled;
    }
    const bool history_shortcut = (event.modifiers.control || event.modifiers.meta) && !event.modifiers.alt;
    if (history_shortcut && event.key == Key::Z) {
      if (event.modifiers.shift) {
        Redo();
      } else {
        Undo();
      }
      return TextInputKeyResult::Handled;
    }
    if (history_shortcut && event.key == Key::Y && !event.modifiers.shift) {
      Redo();
      return TextInputKeyResult::Handled;
    }

    switch (event.key) {
    case Key::ArrowLeft:
      if (event.modifiers.meta) {
        MoveCaretToLineBoundary(false, event.modifiers.shift);
      } else if (event.modifiers.alt || event.modifiers.control) {
        MoveCaretByWord(false, event.modifiers.shift, event.modifiers.control && !event.modifiers.alt);
      } else {
        MoveCaret(false, event.modifiers.shift);
      }
      return TextInputKeyResult::Handled;
    case Key::ArrowRight:
      if (event.modifiers.meta) {
        MoveCaretToLineBoundary(true, event.modifiers.shift);
      } else if (event.modifiers.alt || event.modifiers.control) {
        MoveCaretByWord(true, event.modifiers.shift, event.modifiers.control && !event.modifiers.alt);
      } else {
        MoveCaret(true, event.modifiers.shift);
      }
      return TextInputKeyResult::Handled;
    case Key::ArrowUp:
      if (event.modifiers.meta) {
        MoveCaretToDocumentBoundary(false, event.modifiers.shift);
        return TextInputKeyResult::Handled;
      }
      if (event.modifiers.control || event.modifiers.alt) {
        return TextInputKeyResult::Unhandled;
      }
      if (!configuration_.multiline) {
        return TextInputKeyResult::Unhandled;
      }
      MoveCaretVertically(false, event.modifiers.shift);
      return TextInputKeyResult::Handled;
    case Key::ArrowDown:
      if (event.modifiers.meta) {
        MoveCaretToDocumentBoundary(true, event.modifiers.shift);
        return TextInputKeyResult::Handled;
      }
      if (event.modifiers.control || event.modifiers.alt) {
        return TextInputKeyResult::Unhandled;
      }
      if (!configuration_.multiline) {
        return TextInputKeyResult::Unhandled;
      }
      MoveCaretVertically(true, event.modifiers.shift);
      return TextInputKeyResult::Handled;
    case Key::Home:
      if (event.modifiers.alt) {
        return TextInputKeyResult::Unhandled;
      }
      if (event.modifiers.control || event.modifiers.meta || !configuration_.multiline) {
        MoveCaretToDocumentBoundary(false, event.modifiers.shift);
      } else {
        MoveCaretToLineBoundary(false, event.modifiers.shift);
      }
      return TextInputKeyResult::Handled;
    case Key::End:
      if (event.modifiers.alt) {
        return TextInputKeyResult::Unhandled;
      }
      if (event.modifiers.control || event.modifiers.meta || !configuration_.multiline) {
        MoveCaretToDocumentBoundary(true, event.modifiers.shift);
      } else {
        MoveCaretToLineBoundary(true, event.modifiers.shift);
      }
      return TextInputKeyResult::Handled;
    case Key::PageUp:
    case Key::PageDown:
      if (!configuration_.multiline || event.modifiers.control || event.modifiers.alt || event.modifiers.meta) {
        return TextInputKeyResult::Unhandled;
      }
      MoveCaretByPage(event.key == Key::PageDown, event.modifiers.shift);
      return TextInputKeyResult::Handled;
    case Key::Backspace:
      if (event.modifiers.meta) {
        DeleteToLineBoundary(false);
      } else if (event.modifiers.alt || event.modifiers.control) {
        DeleteByWord(false, event.modifiers.control && !event.modifiers.alt);
      } else {
        DeleteAdjacent(false);
      }
      return TextInputKeyResult::Handled;
    case Key::Delete:
      if (event.modifiers.meta) {
        DeleteToLineBoundary(true);
      } else if (event.modifiers.alt || event.modifiers.control) {
        DeleteByWord(true, event.modifiers.control && !event.modifiers.alt);
      } else {
        DeleteAdjacent(true);
      }
      return TextInputKeyResult::Handled;
    case Key::Enter:
      if (event.modifiers.control || event.modifiers.alt || event.modifiers.meta) {
        return TextInputKeyResult::Unhandled;
      }
      if (configuration_.multiline &&
          (configuration_.action == TextInputAction::Default || configuration_.action == TextInputAction::Newline)) {
        TextInputCommand command;
        command.kind = TextInputCommandKind::CommitText;
        command.text = "\n";
        ApplyCommands({command});
      } else {
        BreakHistoryMerge();
        detail::EmitEvent<TextFieldEvents::Submitted>(event_bindings_);
        ResetCaretBlink();
      }
      return TextInputKeyResult::Handled;
    case Key::Escape:
      if (event.modifiers.control || event.modifiers.alt || event.modifiers.meta) {
        return TextInputKeyResult::Unhandled;
      }
      if (editing_.value.composition.has_value()) {
        TextInputCommand command;
        command.kind = TextInputCommandKind::CancelComposition;
        ApplyCommands({command});
        return TextInputKeyResult::Handled;
      }
      return TextInputKeyResult::Unhandled;
    default:
      break;
    }

    if (event.modifiers.control || event.modifiers.alt || event.modifiers.meta) {
      return TextInputKeyResult::Unhandled;
    }
    if (!event.text.empty()) {
      TextInputCommand command;
      command.kind = TextInputCommandKind::CommitText;
      command.text = event.text;
      ApplyCommands({command});
      return TextInputKeyResult::Handled;
    }
    return TextInputKeyResult::Unhandled;
  }

  void EndTextInput(TextInputSessionId session_id, TextInputEndReason) override {
    if (session_id != session_id_) {
      return;
    }
    if (editing_.value.composition.has_value()) {
      TextInputCommand command;
      command.kind = TextInputCommandKind::FinishComposition;
      ApplyCommands({command});
    }
    session_id_ = 0;
  }

private:
  enum class HistoryMergeKind {
    None,
    Typing,
    BackwardDeletion,
    ForwardDeletion,
  };

  struct HistoryEntry {
    TextEditingValue before;
    TextEditingValue after;
    HistoryMergeKind merge_kind = HistoryMergeKind::None;
    double timestamp = 0.0;
  };

  static constexpr std::size_t kHistoryLimit = 100;
  static constexpr double kHistoryMergeInterval = 1.0;

  std::optional<TextPosition> PositionAt(Point point) const {
    if (!node_ || !text_layout_) {
      return std::nullopt;
    }
    const Point origin = TextOrigin(*node_);
    return text_layout_->HitTest({
        point.x - origin.x,
        point.y - origin.y,
    });
  }

  void EnsureLayouts(UiWindow& ui_window) {
#if defined(__EMSCRIPTEN__) || (defined(__linux__) && !defined(__ANDROID__))
    const auto revision = detail::InternalAccess::TextMetricsRevision(ui_window);
    if (text_metrics_revision_ != revision) {
      text_metrics_revision_ = revision;
      text_layout_.reset();
      label_layout_.reset();
      floating_label_layout_.reset();
      placeholder_layout_.reset();
      validation_layout_.reset();
      preferred_caret_x_.reset();
      RequestCaretReveal();
    }
#endif
    if (!text_layout_) {
      // Single-line text lays out unbounded from physical x = 0 so alignment never introduces negative coordinates
      // that conflict with horizontal scrolling; TextOrigin applies non-overflow alignment and scroll offsets.
      const float layout_width =
          configuration_.multiline ? text_layout_width_ : std::numeric_limits<float>::infinity();
      const TextLayoutOptions layout_options =
          configuration_.multiline ? text_layout_options_ : SingleLineTextLayoutOptions();
      PreparedTextLayout prepared = PrepareTextFieldLayout(
          ui_window,
          editing_.value.text,
          style_.text_style,
          layout_width,
          configuration_.secure,
          layout_options
      );
      text_layout_ = std::move(prepared.text_layout);
      laid_out_text_ = std::move(prepared.display_text);
    }
    if (!text_layout_) {
      throw std::logic_error("HuxerUI platform does not provide editable text layout");
    }
    if (!configuration_.multiline && node_ && node_->scroll_state) {
      node_->scroll_state->content_width = SingleLineContentWidth();
    }
    if (!HasVisualLabel()) {
      label_layout_.reset();
      floating_label_layout_.reset();
      laid_out_label_.clear();
    } else if (!label_layout_ || laid_out_label_ != label_) {
      const TextLayoutOptions label_options{
          .shaping = text_layout_options_.shaping,
          .wrap = TextWrap::NoWrap,
      };
      const bool floating = style_.label_placement == TextFieldLabelPlacement::Floating;
      const float width = floating ? text_layout_width_ : supporting_layout_width_;
      label_layout_ = ui_window.CreatePlatformTextLayout(label_, style_.label_style, width, label_options);
      if (floating) {
        floating_label_layout_ =
            ui_window.CreatePlatformTextLayout(label_, style_.floating_label_style, width, label_options);
      }
      laid_out_label_ = label_;
      if (!label_layout_ || (floating && !floating_label_layout_)) {
        throw std::logic_error("HuxerUI platform does not provide TextField label layout");
      }
    }
    if (placeholder_.empty()) {
      placeholder_layout_.reset();
      laid_out_placeholder_.clear();
    } else if (!placeholder_layout_ || laid_out_placeholder_ != placeholder_) {
      placeholder_layout_ =
          ui_window.CreatePlatformTextLayout(
              placeholder_, style_.placeholder_style, text_layout_width_, text_layout_options_);
      laid_out_placeholder_ = placeholder_;
      if (!placeholder_layout_) {
        throw std::logic_error("HuxerUI platform does not provide editable text layout");
      }
    }
    if (!ShowsSupportingMessage()) {
      validation_layout_.reset();
      laid_out_validation_message_.clear();
    } else if (!validation_layout_ || laid_out_validation_message_ != validation_.message) {
      validation_layout_ = ui_window.CreatePlatformTextLayout(
          validation_.message,
          style_.validation_text_style,
          supporting_layout_width_,
          TextLayoutOptions{.shaping = text_layout_options_.shaping, .wrap = TextWrap::Word}
      );
      laid_out_validation_message_ = validation_.message;
      if (!validation_layout_) {
        throw std::logic_error("HuxerUI platform does not provide validation message layout");
      }
    }
  }

  float ValidationAreaHeight() const {
    if (!validation_layout_) {
      return 0.0F;
    }
    return std::max(0.0F, style_.validation_spacing) + validation_layout_->Measure().height;
  }

  bool ShowsSupportingMessage() const {
    return !validation_.message.empty() &&
           (validation_.status == ValidationStatus::Invalid || validation_.status == ValidationStatus::Pending);
  }

  bool HasVisualLabel() const {
    return style_.label_placement != TextFieldLabelPlacement::Hidden && !label_.empty();
  }

  float AboveLabelHeight() const {
    return label_layout_ ? label_layout_->Measure().height + std::max(0.0F, style_.label_spacing) : 0.0F;
  }

  Rect EditorFrame(const detail::MountedNode& node) const {
    Rect frame = node.bounds;
    // A constrained field gives the editor priority over the external label.
    const float available = std::max(0.0F, frame.height - variant_style_.minimum_height);
    const float label_inset = style_.label_placement == TextFieldLabelPlacement::Above
                                  ? std::min(AboveLabelHeight(), available)
                                  : std::min(frame.height, FloatingLabelTopInset());
    frame.y += label_inset;
    frame.height = std::max(0.0F, frame.height - label_inset);
    const float minimum_height = std::min(frame.height, std::max(0.0F, variant_style_.minimum_height));
    frame.height = std::clamp(frame.height - ValidationAreaHeight(), minimum_height, frame.height);
    return frame;
  }

  Rect EditorInnerRect(const detail::MountedNode& node) const {
    const Rect frame = EditorFrame(node);
    const EdgeInsets padding = node.resolved_padding;
    const float top_padding = std::max(0.0F, padding.top) + OutlineLabelClearance(padding.top, FloatingLabelTopInset());
    const float bottom_padding = HasTextFieldIndicator(variant_) && floating_label_layout_
                                     ? std::max(0.0F, padding.bottom * 0.5F)
                                     : padding.bottom;
    return {
        frame.x + padding.left,
        frame.y + top_padding,
        std::max(0.0F, frame.width - padding.Horizontal()),
        std::max(0.0F, frame.height - top_padding - bottom_padding),
    };
  }

  Rect EditorContentRect(const detail::MountedNode& node) const {
    Rect content = EditorInnerRect(node);
    const float leading_width = leading_icon_.has_value() ? IconSlotWidth(true) : 0.0F;
    const float trailing_width = trailing_icon_.has_value() ? IconSlotWidth(false) : 0.0F;
    content.x += std::min(content.width, leading_width);
    content.width = std::max(0.0F, content.width - leading_width - trailing_width);
    return content;
  }

  float FloatingLabelTopInset() const {
    return variant_ == TextFieldVariant::Outlined && floating_label_layout_
               ? floating_label_layout_->Measure().height * 0.5F
               : 0.0F;
  }

  float OutlineLabelClearance(float top_padding, float inset) const {
    // The lower half of the cutout label can extend beyond the editor's top padding.
    return inset > 0.0F ? std::max(0.0F, inset + style_.label_spacing - top_padding) : 0.0F;
  }

  float IconSize(bool leading) const {
    return std::max(0.0F, leading ? style_.leading_icon_size : style_.trailing_icon_size);
  }

  float IconSlotWidth(bool leading) const {
    const float icon_size = IconSize(leading);
    const float decorative_width = icon_size + std::max(0.0F, style_.icon_spacing);
    if (leading || !trailing_icon_semantic_label_.has_value()) {
      return decorative_width;
    }
    const float minimum_size = std::max(0.0F, trailing_icon_action_style_.minimum_interactive_size);
    const float interactive_size = std::max(icon_size, minimum_size);
    return std::max(decorative_width, (icon_size + interactive_size) * 0.5F);
  }

  float IconContentWidth() const {
    return (leading_icon_.has_value() ? IconSlotWidth(true) : 0.0F) +
           (trailing_icon_.has_value() ? IconSlotWidth(false) : 0.0F);
  }

  Rect IconBounds(const detail::MountedNode& node, bool leading) const {
    const Rect inner = EditorInnerRect(node);
    const Rect frame = EditorFrame(node);
    const float size = std::min({IconSize(leading), inner.width, frame.height});
    return {
        leading ? inner.x : inner.x + std::max(0.0F, inner.width - size),
        frame.y + (frame.height - size) * 0.5F,
        size,
        size,
    };
  }

  Rect FloatingLabelBounds(const detail::MountedNode& node) const {
    if (!floating_label_layout_) {
      return {};
    }
    const Rect content = EditorContentRect(node);
    const Rect frame = EditorFrame(node);
    const Size size = floating_label_layout_->Measure();
    float y = frame.y - size.height * 0.5F;
    if (HasTextFieldIndicator(variant_)) {
      if (configuration_.multiline) {
        y = frame.y + std::max(0.0F, node.resolved_padding.top * 0.5F);
      } else {
        const float input_height = std::max(
            text_layout_ ? text_layout_->Measure().height : 0.0F,
            placeholder_layout_ ? placeholder_layout_->Measure().height : 0.0F
        );
        const float stack_height = size.height + std::max(0.0F, style_.label_spacing) + input_height;
        y = frame.y + std::max(0.0F, (frame.height - stack_height) * 0.5F);
      }
    }
    return {
        content.x,
        y,
        std::min(content.width, size.width),
        size.height,
    };
  }

  Rect AnimatedLabelBounds(const detail::MountedNode& node, float progress) const {
    if (!label_layout_ || !floating_label_layout_) {
      return {};
    }
    const Rect content = EditorContentRect(node);
    const Rect frame = EditorFrame(node);
    const Size expanded_size = label_layout_->Measure();
    const float expanded_y =
        configuration_.multiline ? content.y : frame.y + std::max(0.0F, (frame.height - expanded_size.height) * 0.5F);
    const Rect expanded{
        content.x,
        expanded_y,
        expanded_size.width,
        expanded_size.height,
    };
    const Rect floating = FloatingLabelBounds(node);
    progress = std::clamp(progress, 0.0F, 1.0F);
    return {
        expanded.x + (floating.x - expanded.x) * progress,
        expanded.y + (floating.y - expanded.y) * progress,
        expanded.width + (floating.width - expanded.width) * progress,
        expanded.height + (floating.height - expanded.height) * progress,
    };
  }

  Color ResolveLabelColor(const detail::MountedNode& node, bool invalid, bool floating) const {
    if (node.applies_disabled_appearance) {
      return style_.disabled_label;
    }
    if (invalid) {
      return style_.error_label;
    }
    if (node.interaction.focused) {
      return style_.focused_label;
    }
    return floating ? style_.floating_label_style.foreground : style_.label_style.foreground;
  }

  Color ResolveIconColor(const detail::MountedNode& node, bool invalid, bool leading) const {
    if (node.applies_disabled_appearance) {
      return leading ? style_.disabled_leading_icon : style_.disabled_trailing_icon;
    }
    if (invalid) {
      return leading ? style_.error_leading_icon : style_.error_trailing_icon;
    }
    if (node.interaction.focused) {
      return leading ? style_.focused_leading_icon : style_.focused_trailing_icon;
    }
    return leading ? style_.leading_icon : style_.trailing_icon;
  }

  HistoryMergeKind ResolveHistoryMergeKind(
      const std::vector<TextInputCommand>& commands, const TextEditingValue& before, const TextEditingValue& after
  ) const {
    if (commands.size() != 1 || before.composition.has_value() || after.composition.has_value()) {
      return HistoryMergeKind::None;
    }
    const TextInputCommand& command = commands.front();
    if (command.kind != TextInputCommandKind::CommitText || !before.selection.IsCollapsed()) {
      return HistoryMergeKind::None;
    }
    if (!command.target.has_value()) {
      return command.text.find('\n') == std::string::npos && IsSingleUtf8CodePoint(command.text)
                 ? HistoryMergeKind::Typing
                 : HistoryMergeKind::None;
    }
    if (!command.text.empty() || !text_layout_) {
      return HistoryMergeKind::None;
    }

    const TextOffset active = before.selection.active;
    if (*command.target == TextRange{text_layout_->PreviousCaretOffset(active), active}) {
      return HistoryMergeKind::BackwardDeletion;
    }
    if (*command.target == TextRange{active, text_layout_->NextCaretOffset(active)}) {
      return HistoryMergeKind::ForwardDeletion;
    }
    return HistoryMergeKind::None;
  }

  static void PushHistory(std::vector<HistoryEntry>& history, HistoryEntry entry) {
    if (history.size() == kHistoryLimit) {
      history.erase(history.begin());
    }
    history.push_back(std::move(entry));
  }

  void RecordHistory(TextEditingValue before, TextEditingValue after, HistoryMergeKind merge_kind) {
    redo_history_.clear();
    const double timestamp = ui_window_ ? ui_window_->Now() : 0.0;
    if (history_merge_allowed_ && merge_kind != HistoryMergeKind::None && !undo_history_.empty()) {
      HistoryEntry& previous = undo_history_.back();
      const double elapsed = timestamp - previous.timestamp;
      if (previous.merge_kind == merge_kind && previous.after == before && elapsed >= 0.0 &&
          elapsed <= kHistoryMergeInterval) {
        previous.after = std::move(after);
        previous.timestamp = timestamp;
        return;
      }
    }

    PushHistory(
        undo_history_,
        {
            std::move(before),
            std::move(after),
            merge_kind,
            timestamp,
        }
    );
    history_merge_allowed_ = merge_kind != HistoryMergeKind::None;
  }

  void BreakHistoryMerge() noexcept {
    history_merge_allowed_ = false;
  }

  void ClearHistory() {
    undo_history_.clear();
    redo_history_.clear();
    composition_history_start_.reset();
    BreakHistoryMerge();
  }

  bool RestoreHistoryValue(TextEditingValue value) {
    value.composition.reset();
    if (value == editing_.value) {
      return false;
    }

    const bool text_changed = value.text != editing_.value.text;
    editing_ = {
        std::move(value),
        std::nullopt,
    };
    composition_history_start_.reset();
    preferred_caret_x_.reset();
    RequestCaretReveal();
    ++revision_;
    if (text_changed) {
      ++content_revision_;
    }
    last_emitted_ = editing_.value;
    if (text_changed) {
      text_layout_.reset();
      if (ui_window_) {
        EnsureLayouts(*ui_window_);
      }
    }
    UpdateLabelTarget(node_ && node_->interaction.focused);
    ResetCaretBlink();
    detail::EmitEvent<TextFieldEvents::Changed>(event_bindings_, editing_.value);
    return true;
  }

  bool Undo() {
    BreakHistoryMerge();
    if (editing_.value.composition.has_value()) {
      TextInputCommand command;
      command.kind = TextInputCommandKind::CancelComposition;
      const std::uint64_t previous_revision = revision_;
      HUXERUI_DISCARD(ApplyCommands({command}));
      return revision_ != previous_revision;
    }
    if (undo_history_.empty()) {
      return false;
    }

    HistoryEntry entry = std::move(undo_history_.back());
    undo_history_.pop_back();
    TextEditingValue target = entry.before;
    PushHistory(redo_history_, std::move(entry));
    return RestoreHistoryValue(std::move(target));
  }

  bool Redo() {
    BreakHistoryMerge();
    if (editing_.value.composition.has_value() || redo_history_.empty()) {
      return false;
    }

    HistoryEntry entry = std::move(redo_history_.back());
    redo_history_.pop_back();
    TextEditingValue target = entry.after;
    PushHistory(undo_history_, std::move(entry));
    return RestoreHistoryValue(std::move(target));
  }

  std::vector<TextOffset> GraphemeBoundaries(std::string_view text) const {
    if (!ui_window_) {
      throw std::logic_error("HuxerUI TextField cannot resolve text boundaries before layout");
    }
    std::unique_ptr<detail::TextLayoutBackend> layout = ui_window_->CreatePlatformTextLayout(
        text,
        style_.text_style,
        std::numeric_limits<float>::infinity(),
        TextLayoutOptions{.shaping = text_layout_options_.shaping, .wrap = TextWrap::NoWrap}
    );
    if (!layout) {
      throw std::logic_error("HuxerUI platform does not provide editable text layout");
    }
    return CollectGraphemeBoundaries(*layout, text);
  }

  std::size_t GraphemeCount(std::string_view text) const {
    return GraphemeBoundaries(text).size() - 1;
  }

  std::size_t LengthLimitBaseline(const detail::TextFieldEditingState& state) const {
    if (!state.value.composition.has_value()) {
      return GraphemeCount(state.value.text);
    }
    TextInputCommand cancel;
    cancel.kind = TextInputCommandKind::CancelComposition;
    const detail::TextInputReductionResult cancelled = detail::ReduceTextInputCommands(state, {cancel});
    if (cancelled.status != detail::TextInputReductionStatus::Accepted) {
      throw std::logic_error("HuxerUI TextField has an invalid composition baseline");
    }
    return GraphemeCount(cancelled.state.value.text);
  }

  TextInputCommand LimitCommitText(const detail::TextFieldEditingState& state, const TextInputCommand& command) const {
    if (!max_length_.has_value()) {
      return command;
    }

    const std::size_t allowed = std::max(*max_length_, LengthLimitBaseline(state));
    const auto preview = [&state](const TextInputCommand& candidate) {
      return detail::ReduceTextInputCommands(state, {candidate});
    };
    const detail::TextInputReductionResult full = preview(command);
    if (full.status != detail::TextInputReductionStatus::Accepted || GraphemeCount(full.state.value.text) <= allowed) {
      return command;
    }

    const std::vector<TextOffset> boundaries = GraphemeBoundaries(command.text);
    TextInputCommand limited = command;
    limited.selection_after.reset();
    std::size_t accepted = 0;
    std::size_t rejected = boundaries.size() - 1;
    while (accepted < rejected) {
      const std::size_t index = accepted + (rejected - accepted + 1) / 2;
      limited.text = detail::Utf8TextInRange(command.text, {0, boundaries[index]}).value_or(std::string{});
      const detail::TextInputReductionResult result = preview(limited);
      if (result.status == detail::TextInputReductionStatus::Accepted &&
          GraphemeCount(result.state.value.text) <= allowed) {
        accepted = index;
      } else {
        rejected = index - 1;
      }
    }
    limited.text = detail::Utf8TextInRange(command.text, {0, boundaries[accepted]}).value_or(std::string{});
    return limited;
  }

  TextInputCommand
  PrepareLimitedCommand(const detail::TextFieldEditingState& state, const TextInputCommand& command) const {
    if (!max_length_.has_value()) {
      return command;
    }
    if (command.kind == TextInputCommandKind::CommitText) {
      return LimitCommitText(state, command);
    }
    if (command.kind != TextInputCommandKind::FinishComposition || !state.value.composition.has_value()) {
      return command;
    }

    const std::size_t allowed = std::max(*max_length_, LengthLimitBaseline(state));
    if (GraphemeCount(state.value.text) <= allowed) {
      return command;
    }
    TextInputCommand commit;
    commit.kind = TextInputCommandKind::CommitText;
    commit.text = detail::Utf8TextInRange(state.value.text, *state.value.composition).value_or(std::string{});
    return LimitCommitText(state, commit);
  }

  detail::TextInputReductionResult
  ReduceCommands(const std::vector<TextInputCommand>& commands, std::vector<TextInputCommand>& applied_commands) const {
    if (commands.empty()) {
      return {};
    }
    detail::TextFieldEditingState state = editing_;
    applied_commands.reserve(commands.size());
    for (const TextInputCommand& command : commands) {
      TextInputCommand applied = PrepareLimitedCommand(state, command);
      detail::TextInputReductionResult reduced = detail::ReduceTextInputCommands(state, {applied});
      if (reduced.status != detail::TextInputReductionStatus::Accepted) {
        return reduced;
      }
      state = std::move(reduced.state);
      applied_commands.push_back(std::move(applied));
    }
    const bool changed = state != editing_;
    return {
        detail::TextInputReductionStatus::Accepted,
        std::move(state),
        changed,
    };
  }

  TextInputApplyResult ApplyCommands(const std::vector<TextInputCommand>& commands) {
    const detail::TextFieldEditingState before = editing_;
    std::vector<TextInputCommand> applied_commands;
    const detail::TextInputReductionResult reduced = ReduceCommands(commands, applied_commands);
    if (reduced.status != detail::TextInputReductionStatus::Accepted) {
      return {
          TextInputResultCode::Rejected,
          TextInputSyncAction::None,
      };
    }
    const bool selection_command = std::ranges::any_of(commands, [](const TextInputCommand& command) {
      return command.kind == TextInputCommandKind::SetSelection;
    });
    if (!reduced.changed) {
      if (selection_command) {
        BreakHistoryMerge();
      }
      return {
          TextInputResultCode::Ok,
          TextInputSyncAction::None,
      };
    }

    const bool was_composing = before.value.composition.has_value();
    const bool is_composing = reduced.state.value.composition.has_value();
    const bool text_changed = reduced.state.value.text != before.value.text;
    if (!was_composing && is_composing) {
      composition_history_start_ = before.value;
      BreakHistoryMerge();
    } else if (was_composing && !is_composing) {
      if (composition_history_start_.has_value() && composition_history_start_->text != reduced.state.value.text) {
        RecordHistory(*composition_history_start_, reduced.state.value, HistoryMergeKind::None);
      } else {
        BreakHistoryMerge();
      }
      composition_history_start_.reset();
    } else if (!was_composing && !is_composing && text_changed) {
      RecordHistory(
          before.value,
          reduced.state.value,
          ResolveHistoryMergeKind(applied_commands, before.value, reduced.state.value)
      );
    } else if (!text_changed || selection_command) {
      BreakHistoryMerge();
    }

    editing_ = reduced.state;
    preferred_caret_x_.reset();
    RequestCaretReveal();
    ++revision_;
    if (text_changed) {
      ++content_revision_;
    }
    last_emitted_ = editing_.value;
    if (text_changed) {
      text_layout_.reset();
      if (ui_window_) {
        EnsureLayouts(*ui_window_);
      }
    }
    UpdateLabelTarget(node_ && node_->interaction.focused);
    ResetCaretBlink();
    detail::EmitEvent<TextFieldEvents::Changed>(event_bindings_, editing_.value);
    return {
        TextInputResultCode::Ok,
        TextInputSyncAction::Update,
    };
  }

  void SetSelection(TextSelection selection, bool preserve_preferred_x = false) {
    const std::optional<float> preferred_x = preserve_preferred_x ? preferred_caret_x_ : std::nullopt;
    TextInputCommand command;
    command.kind = TextInputCommandKind::SetSelection;
    command.selection_after = selection;
    ApplyCommands({command});
    if (preserve_preferred_x) {
      preferred_caret_x_ = preferred_x;
    }
  }

  void MoveCaret(bool forward, bool extend) {
    if (!text_layout_) {
      return;
    }
    const TextRange selection = editing_.value.selection.Range();
    TextOffset offset = editing_.value.selection.active;
    if (!extend && !selection.IsCollapsed()) {
      offset = forward ? selection.end : selection.start;
    } else {
      offset = forward ? text_layout_->NextCaretOffset(offset) : text_layout_->PreviousCaretOffset(offset);
    }
    MoveCaretTo(offset, extend);
  }

  void MoveCaretByWord(bool forward, bool extend, bool next_word_start) {
    const TextRange selection = editing_.value.selection.Range();
    TextOffset offset = editing_.value.selection.active;
    if (!extend && !selection.IsCollapsed()) {
      offset = forward ? selection.end : selection.start;
    } else {
      std::optional<TextOffset> boundary;
      if (!forward) {
        boundary = detail::PreviousWordStart(editing_.value.text, offset);
      } else if (next_word_start) {
        boundary = detail::NextWordStart(editing_.value.text, offset);
      } else {
        boundary = detail::NextWordEnd(editing_.value.text, offset);
      }
      if (!boundary.has_value()) {
        return;
      }
      offset = *boundary;
    }
    MoveCaretTo(offset, extend);
  }

  void MoveCaretTo(TextOffset offset, bool extend) {
    const TextOffset anchor = extend ? editing_.value.selection.anchor : offset;
    SetSelection({anchor, offset, TextAffinity::Downstream});
  }

  void MoveCaretTo(TextPosition position, bool extend, bool preserve_preferred_x) {
    const TextOffset anchor = extend ? editing_.value.selection.anchor : position.offset;
    SetSelection({anchor, position.offset, position.affinity}, preserve_preferred_x);
  }

  void MoveCaretVertically(bool forward, bool extend) {
    if (!text_layout_) {
      return;
    }
    const TextSelection selection = editing_.value.selection;
    const Rect caret = text_layout_->CaretRect(selection.active, selection.affinity);
    const float x = preferred_caret_x_.value_or(caret.x);
    preferred_caret_x_ = x;
    const float target_y = forward ? caret.y + caret.height * 1.5F : caret.y - caret.height * 0.5F;
    MoveCaretTo(text_layout_->HitTest({x, target_y}), extend, true);
  }

  void MoveCaretByPage(bool forward, bool extend) {
    if (!text_layout_ || !node_) {
      return;
    }
    const TextSelection selection = editing_.value.selection;
    const Rect caret = text_layout_->CaretRect(selection.active, selection.affinity);
    const float x = preferred_caret_x_.value_or(caret.x);
    preferred_caret_x_ = x;
    const float distance = std::max(caret.height, EditorContentRect(*node_).height);
    const float target_y = caret.y + caret.height * 0.5F + (forward ? distance : -distance);
    MoveCaretTo(text_layout_->HitTest({x, target_y}), extend, true);
  }

  TextPosition LineBoundary(bool end) const {
    const TextSelection selection = editing_.value.selection;
    const Rect caret = text_layout_->CaretRect(selection.active, selection.affinity);
    const float layout_width = configuration_.multiline && std::isfinite(text_layout_width_)
                                   ? text_layout_width_
                                   : text_layout_->Measure().width;
    const float x = end ? layout_width + 1.0F : -1.0F;
    return text_layout_->HitTest({x, caret.y + caret.height * 0.5F});
  }

  void MoveCaretToLineBoundary(bool end, bool extend) {
    if (!text_layout_) {
      return;
    }
    MoveCaretTo(LineBoundary(end), extend, false);
  }

  void MoveCaretToDocumentBoundary(bool end, bool extend) {
    MoveCaretTo(end ? detail::Utf16Length(editing_.value.text).value_or(0) : 0, extend);
  }

  void DeleteAdjacent(bool forward) {
    if (!text_layout_) {
      return;
    }
    TextRange target = editing_.value.selection.Range();
    if (target.IsCollapsed()) {
      const TextOffset active = editing_.value.selection.active;
      target = forward ? TextRange{active, text_layout_->NextCaretOffset(active)}
                       : TextRange{text_layout_->PreviousCaretOffset(active), active};
    }
    DeleteRange(target);
  }

  void DeleteByWord(bool forward, bool next_word_start) {
    TextRange target = editing_.value.selection.Range();
    if (target.IsCollapsed()) {
      const TextOffset active = editing_.value.selection.active;
      std::optional<TextOffset> boundary;
      if (!forward) {
        boundary = detail::PreviousWordStart(editing_.value.text, active);
      } else if (next_word_start) {
        boundary = detail::NextWordStart(editing_.value.text, active);
      } else {
        boundary = detail::NextWordEnd(editing_.value.text, active);
      }
      if (!boundary.has_value()) {
        return;
      }
      target = {
          std::min(active, *boundary),
          std::max(active, *boundary),
      };
    }
    DeleteRange(target);
  }

  void DeleteToLineBoundary(bool end) {
    if (!text_layout_) {
      return;
    }
    TextRange target = editing_.value.selection.Range();
    if (target.IsCollapsed()) {
      const TextOffset active = editing_.value.selection.active;
      const TextOffset boundary = LineBoundary(end).offset;
      target = {
          std::min(active, boundary),
          std::max(active, boundary),
      };
    }
    DeleteRange(target);
  }

  void DeleteRange(TextRange target) {
    if (target.IsCollapsed()) {
      BreakHistoryMerge();
      ResetCaretBlink();
      return;
    }
    TextInputCommand command;
    command.kind = TextInputCommandKind::CommitText;
    command.target = target;
    ApplyCommands({command});
  }

  bool IsValidRange(TextRange range) const {
    if (!range.IsValid()) {
      return false;
    }
    TextEditingValue probe = editing_.value;
    probe.selection = {range.start, range.end};
    probe.composition.reset();
    return detail::IsValidTextEditingValue(probe);
  }

  TextDirection ResolveSingleLineDirection() const {
    return detail::ResolveParagraphDirection(
        configuration_.secure ? std::string_view{} : std::string_view{editing_.value.text},
        text_layout_options_.shaping.direction
    );
  }

  TextLayoutOptions SingleLineTextLayoutOptions() const {
    TextLayoutOptions options = text_layout_options_;
    const TextDirection direction = ResolveSingleLineDirection();
    const bool rtl = direction == TextDirection::RightToLeft;
    options.shaping.direction = direction;
    options.align = rtl ? TextAlign::Trailing : TextAlign::Leading;
    options.wrap = TextWrap::NoWrap;
    return options;
  }

  float SingleLineContentWidth() const {
    if (!text_layout_) {
      return 0.0F;
    }
    const Rect caret = text_layout_->CaretRect(editing_.value.selection.active, editing_.value.selection.affinity);
    return text_layout_->Measure().width + caret.width;
  }

  float SingleLineAlignmentOffset(Rect content, Size text_size) const {
    if (!text_layout_ || content.width <= 0.0F || SingleLineContentWidth() > content.width) {
      return 0.0F;
    }
    const float remaining = std::max(0.0F, content.width - text_size.width);
    if (text_layout_options_.align == TextAlign::Center) {
      return remaining * 0.5F;
    }
    const bool rtl = ResolveSingleLineDirection() == TextDirection::RightToLeft;
    const bool right_aligned =
        (text_layout_options_.align == TextAlign::Leading && rtl) ||
        (text_layout_options_.align == TextAlign::Trailing && !rtl);
    return right_aligned ? remaining : 0.0F;
  }

  float TextVerticalOrigin(const detail::MountedNode& node, Size size) const {
    const Rect content = EditorContentRect(node);
    const Rect frame = EditorFrame(node);
    const float remaining_height = std::max(0.0F, content.height - size.height);
    float y = content.y;
    if (text_layout_options_.vertical_align == TextVerticalAlign::Center) {
      y += remaining_height * 0.5F;
    } else if (text_layout_options_.vertical_align == TextVerticalAlign::Bottom) {
      y += remaining_height;
    }
    if (HasTextFieldIndicator(variant_) && floating_label_layout_) {
      const Rect floating_label = FloatingLabelBounds(node);
      float floating_y = floating_label.y + floating_label.height + std::max(0.0F, style_.label_spacing);
      if (!configuration_.multiline) {
        const float maximum_y = frame.y + frame.height - size.height;
        floating_y = std::min(floating_y, maximum_y);
      }
      y += (std::max(y, floating_y) - y) * std::clamp(label_progress_.Value(), 0.0F, 1.0F);
    }
    return y;
  }

  Point TextOrigin(const detail::MountedNode& node) const {
    const Rect content = EditorContentRect(node);
    const Size size = text_layout_ ? text_layout_->Measure() : Size{};
    const float y = TextVerticalOrigin(node, size);
    if (configuration_.multiline) {
      return {
          content.x,
          y - ResolveVerticalScrollOffset(node, content),
      };
    }
    return {
        content.x + SingleLineAlignmentOffset(content, size) - ResolveHorizontalScrollOffset(node, content),
        y,
    };
  }

  float ResolveHorizontalScrollOffset(const detail::MountedNode& node, Rect content) const {
    if (!text_layout_ || !node.scroll_state || content.width <= 0.0F) {
      return 0.0F;
    }
    const Rect caret = text_layout_->CaretRect(editing_.value.selection.active, editing_.value.selection.affinity);
    const float maximum = std::max(0.0F, SingleLineContentWidth() - content.width);
    float scroll_offset = std::clamp(node.scroll_state->offset_x, 0.0F, maximum);
    if (caret_reveal_pending_) {
      if (caret.x < scroll_offset) {
        scroll_offset = std::max(0.0F, caret.x);
      } else if (caret.x + caret.width > scroll_offset + content.width) {
        scroll_offset = caret.x + caret.width - content.width;
      }
    }
    return std::clamp(scroll_offset, 0.0F, maximum);
  }

  float ResolveVerticalScrollOffset(const detail::MountedNode& node, Rect content) const {
    if (!text_layout_ || !node.scroll_state || content.height <= 0.0F) {
      return 0.0F;
    }
    const Rect caret = text_layout_->CaretRect(editing_.value.selection.active, editing_.value.selection.affinity);
    const float maximum = std::max(0.0F, text_layout_->Measure().height - content.height);
    float scroll_offset = std::clamp(node.scroll_state->offset_y, 0.0F, maximum);
    if (caret_reveal_pending_) {
      if (caret.y < scroll_offset) {
        scroll_offset = std::max(0.0F, caret.y);
      } else if (caret.y + caret.height > scroll_offset + content.height) {
        scroll_offset = caret.y + caret.height - content.height;
      }
    }
    return std::clamp(scroll_offset, 0.0F, maximum);
  }

  void UpdateScrollOffset(detail::MountedNode& node, Rect content) {
    if (!text_layout_) {
      if (node.scroll_state) {
        node.scroll_state->offset_x = 0.0F;
        node.scroll_state->offset_y = 0.0F;
      }
      return;
    }
    if (configuration_.multiline) {
      if (node.scroll_state) {
        node.scroll_state->offset_x = 0.0F;
      }
      if (!node.scroll_state || content.height <= 0.0F) {
        if (node.scroll_state) {
          node.scroll_state->offset_y = 0.0F;
        }
        return;
      }
      node.scroll_state->offset_y = ResolveVerticalScrollOffset(node, content);
      caret_reveal_pending_ = false;
      return;
    }
    if (node.scroll_state) {
      node.scroll_state->offset_y = 0.0F;
      node.scroll_state->offset_x = ResolveHorizontalScrollOffset(node, content);
    }
    caret_reveal_pending_ = false;
  }

  void ConfigureScrollNode(detail::MountedNode& node) {
    if (!node.scroll_state) {
      node.scroll_state = std::make_unique<detail::ScrollNodeState>();
    }
    node.scroll_state->axis = configuration_.multiline ? Axis::Vertical : Axis::Horizontal;
    node.scroll_state->touch_drag_only = true;
    node.scroll_state->allows_leading_overscroll = false;
    node.scroll_state->allows_trailing_overscroll = false;
  }

  void ScrollSelectionAtEdge(Point position) {
    if (!node_ || !node_->scroll_state) {
      return;
    }
    const Rect content = EditorContentRect(*node_);
    float delta = 0.0F;
    if (configuration_.multiline) {
      if (position.y < content.y) {
        delta = position.y - content.y;
      } else if (position.y > content.y + content.height) {
        delta = position.y - (content.y + content.height);
      }
    } else if (position.x < content.x) {
      delta = position.x - content.x;
    } else if (position.x > content.x + content.width) {
      delta = position.x - (content.x + content.width);
    }
    if (detail::ScrollNodeBy(*node_, node_->scroll_state->axis, delta, ScrollSource::Drag) != 0.0F) {
      caret_reveal_pending_ = false;
    }
  }

  float ResolveLayoutWidth(UiWindow& ui_window, Constraints constraints) const {
    if (constraints.HasBoundedWidth()) {
      return std::max(1.0F, constraints.max_width - IconContentWidth());
    }
    if (!configuration_.multiline) {
      return std::numeric_limits<float>::infinity();
    }

    float width = std::max(1.0F, constraints.min_width - IconContentWidth());
    auto measure_lines = [&](std::string_view text, const TextStyle& style) {
      std::size_t start = 0;
      do {
        const std::size_t end = text.find('\n', start);
        const std::string_view line =
            end == std::string_view::npos ? text.substr(start) : text.substr(start, end - start);
        width = std::max(
            width,
            ui_window
                .MeasureText(
                    line,
                    style,
                    std::numeric_limits<float>::infinity(),
                    TextLayoutOptions{.shaping = text_layout_options_.shaping, .wrap = TextWrap::NoWrap}
                )
                .size.width
        );
        if (end == std::string_view::npos) {
          break;
        }
        start = end + 1;
      } while (start <= text.size());
    };
    measure_lines(editing_.value.text, style_.text_style);
    if (HasVisualLabel() && style_.label_placement == TextFieldLabelPlacement::Floating) {
      measure_lines(label_, style_.label_style);
      measure_lines(label_, style_.floating_label_style);
    }
    measure_lines(placeholder_, style_.placeholder_style);
    return width;
  }

  static Rect OffsetRect(Rect rect, Point offset) {
    rect.x += offset.x;
    rect.y += offset.y;
    return rect;
  }

  void ResetCaretBlink() noexcept {
    caret_reset_pending_ = true;
    caret_visible_ = true;
  }

  void UpdateLabelTarget(bool focused) {
    if (!HasVisualLabel() || style_.label_placement != TextFieldLabelPlacement::Floating) {
      label_progress_.Set(0.0F);
      label_progress_initialized_ = true;
      return;
    }
    const float target = focused || !editing_.value.text.empty() ? 1.0F : 0.0F;
    if (!label_progress_initialized_) {
      label_progress_.Set(target);
      label_progress_initialized_ = true;
    } else {
      label_progress_.AnimateTo(target, TweenSpec{style_.label_animation_duration});
    }
  }

  void RequestCaretReveal() noexcept {
    caret_reveal_pending_ = true;
    if (node_ && node_->scroll_state) {
      node_->scroll_state->allows_automatic_reveal = true;
    }
  }

  detail::MountedNode* node_ = nullptr;
  UiWindow* ui_window_ = nullptr;
  detail::EventBindings event_bindings_;
  TextInputConfiguration configuration_;
  std::size_t min_lines_ = 1;
  std::optional<std::size_t> max_lines_;
  std::optional<std::size_t> max_length_;
  detail::ResolvedValidationResult validation_;
  TextFieldStyle style_;
  TextFieldVariantStyle variant_style_;
  TextFieldVariant variant_ = TextFieldVariant::Standard;
  CornerRadii corner_radii_;
  detail::TextFieldEditingState editing_;
  TextEditingValue authoritative_value_;
  std::optional<TextEditingValue> last_emitted_;
  std::optional<TextEditingValue> composition_history_start_;
  std::vector<HistoryEntry> undo_history_;
  std::vector<HistoryEntry> redo_history_;
  std::string label_;
  std::string placeholder_;
  std::string laid_out_text_;
  std::string laid_out_label_;
  std::string laid_out_placeholder_;
  std::string laid_out_validation_message_;
  std::optional<detail::ResolvedImageAsset> leading_icon_;
  std::optional<detail::ResolvedImageAsset> trailing_icon_;
  std::optional<std::string> trailing_icon_semantic_label_;
  IconButtonStyle trailing_icon_action_style_;
  std::unique_ptr<detail::TextLayoutBackend> text_layout_;
  std::unique_ptr<detail::TextLayoutBackend> label_layout_;
  std::unique_ptr<detail::TextLayoutBackend> floating_label_layout_;
  std::unique_ptr<detail::TextLayoutBackend> placeholder_layout_;
  std::unique_ptr<detail::TextLayoutBackend> validation_layout_;
  std::optional<TextOffset> pointer_anchor_;
  std::optional<TextPosition> pending_touch_selection_;
  std::optional<Point> pending_touch_origin_;
  std::optional<float> preferred_caret_x_;
  std::optional<double> caret_epoch_;
  MotionController label_progress_;
  TextInputSessionId session_id_ = 0;
  std::uint64_t revision_ = 0;
  std::uint64_t content_revision_ = 0;
#if defined(__EMSCRIPTEN__) || (defined(__linux__) && !defined(__ANDROID__))
  std::uint64_t text_metrics_revision_ = 0;
#endif
  TextLayoutOptions text_layout_options_;
  float text_layout_width_ = std::numeric_limits<float>::infinity();
  float supporting_layout_width_ = std::numeric_limits<float>::infinity();
  bool initialized_ = false;
  bool label_progress_initialized_ = false;
  bool caret_reset_pending_ = true;
  bool caret_visible_ = true;
  bool caret_reveal_pending_ = true;
  bool history_merge_allowed_ = false;
};

class TextFieldExtension;

class TextFieldTrailingIconRecognizer final : public detail::GestureRecognizer {
public:
  explicit TextFieldTrailingIconRecognizer(Rect action_bounds) : action_bounds_(action_bounds) {}

  detail::GestureDecision Update(const detail::GestureRecognizerInput& input) override {
    if (input.event.type == PointerEventType::Up) {
      return action_bounds_.Contains(input.event.position) ? detail::GestureDecision::Accept
                                                           : detail::GestureDecision::Reject;
    }
    return input.event.type == PointerEventType::Cancel ? detail::GestureDecision::Reject
                                                        : detail::GestureDecision::Continue;
  }

  void Accepted(detail::MountedNode& node, NodeExtension& extension,
                const detail::GestureRecognizerInput& input) override;

  void Canceled(detail::MountedNode& node, NodeExtension& extension,
                const detail::GestureRecognizerInput& input) override;

private:
  Rect action_bounds_;
};

class TextFieldExtension final : public NodeExtension {
public:
  TextFieldExtension(ViewNode& node, const detail::TextFieldModifier& modifier)
      : client_(std::make_shared<TextFieldClient>()) {
    Update(node, modifier);
  }

  ~TextFieldExtension() override {
    client_->Detach();
  }

  void Update(ViewNode& node, const detail::TextFieldModifier& modifier) {
    auto& mounted = static_cast<detail::MountedNode&>(node);
    if (!node.IsEnabled()) {
      hovered_ = false;
      trailing_icon_hovered_ = false;
      trailing_icon_pressed_ = false;
    }
    client_->Update(mounted, modifier);
    if (!client_->HasTrailingIconAction()) {
      trailing_icon_hovered_ = false;
      trailing_icon_pressed_ = false;
    }
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    auto& mounted = static_cast<detail::MountedNode&>(node);
    const bool geometry_changed = client_->UpdateEditorScrollOffset(mounted);
    bool caret_changed = false;
    FrameResult result = client_->AdvanceCaret(mounted, frame, caret_changed);
    bool label_changed = false;
    result.needs_frame = client_->AdvanceLabel(frame, label_changed) || result.needs_frame;
    if (geometry_changed || caret_changed || label_changed) {
      mounted.foreground_paint_dirty = true;
    }
    return result;
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return HitTest(node, position);
  }

  void OnHover(ViewNode& node, const HoverEvent& event) override {
    const auto& mounted = static_cast<const detail::MountedNode&>(node);
    const bool hovered = event.type != HoverEventType::Leave;
    const bool trailing_icon_hovered = hovered && client_->HasTrailingIconAction() &&
                                       client_->TrailingIconActionBounds(mounted).Contains(event.position);
    if (hovered_ == hovered && trailing_icon_hovered_ == trailing_icon_hovered) {
      return;
    }
    hovered_ = hovered;
    trailing_icon_hovered_ = trailing_icon_hovered;
    InvalidatePaint();
  }

  void OnFocusChanged(ViewNode&, bool focused, bool) override {
    client_->FocusChanged(focused);
    InvalidatePaint();
  }

  void OnScrollActivity(ViewNode&, const ScrollActivity&) override {
    client_->ViewportScrolled();
    InvalidatePaint();
  }

  std::shared_ptr<TextInputClient> GetTextInputClient() noexcept override {
    return client_;
  }

  TextSelectionClient* GetTextSelectionClient() noexcept override {
    return client_.get();
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    client_->BuildSemantics(builder);
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    if (local_id == 0) {
      return client_->PerformSemanticAction(action);
    }
    if (local_id != 1 || action.kind != SemanticActionKind::Activate || !client_->HasTrailingIconAction()) {
      return false;
    }
    ActivateTrailingIcon();
    return true;
  }

  PointerResult OnPointer(ViewNode&, const PointerEvent& event) override {
    const PointerResult result = client_->Pointer(event);
    if (result != PointerResult::Ignored) {
      InvalidatePaint();
    }
    return result;
  }

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
    const auto& mounted = static_cast<const detail::MountedNode&>(node);
    client_->Paint(mounted, context, hovered_, trailing_icon_hovered_,
                   trailing_icon_pressed_ && mounted.interaction.pressed);
  }

  Size Measure(detail::MountedNode& node, UiWindow& ui_window, Constraints constraints) {
    return client_->Measure(node, ui_window, constraints);
  }

private:
  std::shared_ptr<detail::GestureRecognizer>
  CreateGestureRecognizer(ViewNode& node, const PointerEvent& event, double, const GestureSettings&,
                          Transform2D) override {
    const auto& mounted = static_cast<const detail::MountedNode&>(node);
    trailing_icon_pressed_ =
        client_->HasTrailingIconAction() && client_->TrailingIconActionBounds(mounted).Contains(event.position);
    if (!trailing_icon_pressed_) {
      return {};
    }
    InvalidatePaint();
    return std::make_shared<TextFieldTrailingIconRecognizer>(client_->TrailingIconActionBounds(mounted));
  }

  void ActivateTrailingIcon() {
    if (!client_->HasTrailingIconAction()) {
      CancelTrailingIconPress();
      return;
    }
    trailing_icon_pressed_ = false;
    InvalidatePaint();
    EmitEvent<TextFieldEvents::TrailingIconClick>();
  }

  void CancelTrailingIconPress() {
    if (!trailing_icon_pressed_) {
      return;
    }
    trailing_icon_pressed_ = false;
    InvalidatePaint();
  }

  std::shared_ptr<TextFieldClient> client_;
  bool hovered_ = false;
  bool trailing_icon_hovered_ = false;
  bool trailing_icon_pressed_ = false;

  friend class TextFieldTrailingIconRecognizer;
};

void TextFieldTrailingIconRecognizer::Accepted(detail::MountedNode&, NodeExtension& extension,
                                               const detail::GestureRecognizerInput&) {
  static_cast<TextFieldExtension&>(extension).ActivateTrailingIcon();
}

void TextFieldTrailingIconRecognizer::Canceled(detail::MountedNode&, NodeExtension& extension,
                                               const detail::GestureRecognizerInput&) {
  static_cast<TextFieldExtension&>(extension).CancelTrailingIconPress();
}

TextFieldExtension& FindTextFieldExtension(detail::MountedNode& node) {
  for (detail::NodeExtensionEntry& entry : node.extensions) {
    if (entry.descriptor == &detail::TextFieldModifier::Descriptor() && entry.extension) {
      return static_cast<TextFieldExtension&>(*entry.extension);
    }
  }
  throw std::logic_error("HuxerUI TextField has no retained input extension");
}

void ApplyTextFieldDefaults(detail::ViewSpec& spec, const std::shared_ptr<const Environment>& environment) {
  const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
  const TextFieldStyle style = detail::ResolveStyle(environment, detail::DefaultTextFieldStyle, theme);
  const IconButtonStyle trailing_icon_action_style =
      detail::ResolveStyle(environment, detail::DefaultIconButtonStyle, theme);
  const TextFieldVariantStyle& variant_style = detail::ResolveTextFieldVariantStyle(style, style.variant);
  spec.layout_values.insert_or_assign(typeid(detail::TextFieldStyleBinding), detail::MakeErasedLayoutValue(style));
  spec.layout_values.insert_or_assign(typeid(detail::TextFieldTrailingIconActionStyleBinding),
                                      detail::MakeErasedLayoutValue(trailing_icon_action_style));
  spec.properties.padding = style.padding;
  spec.properties.text_style = style.text_style;
  spec.properties.corner_radii = variant_style.corner_radii;
  spec.properties.focus_ring.width = 0.0F;
  spec.properties.frame.min_height = std::max(0.0F, variant_style.minimum_height);
  spec.properties.disabled_opacity = 1.0F;
}

std::shared_ptr<detail::ViewSpec> MakeTextFieldSpec() {
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::TextField);
  spec->defaults = ApplyTextFieldDefaults;
  spec->focusable = true;
  return spec;
}

} // namespace

namespace detail {

TextFieldModifier CompileTextFieldModifier(
    ViewSpec& spec,
    const TextFieldModifier& declaration,
    const std::shared_ptr<const Environment>& environment,
    AppResources& resources
) {
  std::optional<Locale> locale;
  const auto resource_locale = [&]() -> const Locale& {
    if (!locale.has_value()) {
      locale = ResolveResourceLocale(environment, resources);
    }
    return *locale;
  };
  const auto compile_string = [&resources, &resource_locale](const StringVariant& value) -> StringVariant {
    if (!NeedsResourceResolution(value)) {
      return value;
    }
    return ResolveString(value, resources, resource_locale());
  };
  auto& style = std::any_cast<TextFieldStyle&>(spec.layout_values.at(typeid(TextFieldStyleBinding)).value);
  if (declaration.variant.value_or(style.variant) == TextFieldVariant::Plain) {
    // The editor owns selection and validation, while the enclosing control owns its surface and insets.
    spec.properties.padding = {};
    style.label_placement = TextFieldLabelPlacement::Hidden;
  } else {
    const auto resolve_fill = [&](VisualFill& fill) {
      fill = ResolveVisualFill(fill, resources, NeedsResourceResolution(fill) ? resource_locale() : Locale::Default());
    };
    for (TextFieldVariantStyle* surface : {&style.standard, &style.filled, &style.outlined}) {
      resolve_fill(surface->background);
      if (surface->disabled_background) {
        resolve_fill(*surface->disabled_background);
      }
    }
  }
  TextFieldModifier compiled = declaration;
  compiled.label = compile_string(declaration.label);
  compiled.placeholder = compile_string(declaration.placeholder);
  if (declaration.trailing_icon_semantic_label.has_value()) {
    compiled.trailing_icon_semantic_label = compile_string(*declaration.trailing_icon_semantic_label);
  }
  compiled.validation.message = compile_string(declaration.validation.message);
  const auto compile_icon = [&resources, &resource_locale](const std::optional<ImageVariant>& declaration_icon) {
    if (!declaration_icon.has_value()) {
      return std::optional<ImageVariant>{};
    }
    if (!NeedsResourceResolution(*declaration_icon)) {
      return declaration_icon;
    }
    ResolvedImageAsset resolved = ResolveImage(*declaration_icon, resources, resource_locale());
    return std::visit(
        [](auto&& image) -> std::optional<ImageVariant> {
          return ImageVariant{std::forward<decltype(image)>(image)};
        },
        std::move(resolved)
    );
  };
  compiled.leading_icon = compile_icon(declaration.leading_icon);
  compiled.trailing_icon = compile_icon(declaration.trailing_icon);
  if (compiled.text_layout_options.shaping.locale.empty()) {
    compiled.text_layout_options.shaping.locale = resource_locale().LanguageTag();
  }
  return compiled;
}

bool TextFieldModifier::LayoutEquals(const TextFieldModifier& left, const TextFieldModifier& right) {
  return left.value.text == right.value.text && left.label == right.label && left.placeholder == right.placeholder &&
         left.leading_icon.has_value() == right.leading_icon.has_value() &&
         left.trailing_icon.has_value() == right.trailing_icon.has_value() &&
         left.trailing_icon_semantic_label.has_value() == right.trailing_icon_semantic_label.has_value() &&
         left.variant == right.variant &&
         left.configuration.multiline == right.configuration.multiline &&
         left.configuration.secure == right.configuration.secure &&
         left.text_layout_options == right.text_layout_options && left.min_lines == right.min_lines &&
         left.max_lines == right.max_lines && left.validation == right.validation;
}

const ModifierDescriptor& TextFieldModifier::Descriptor() {
  static const ModifierDescriptor descriptor = [] {
    ModifierDescriptor result =
        ModifierDescriptorFor<TextFieldModifier, TextFieldExtension, true, TextFieldModifier::LayoutEquals>();
    result.compile = [](ViewSpec& spec,
                        ModifierSpec& modifier,
                        const std::shared_ptr<const Environment>& environment,
                        AppResources& resources) {
      const auto& declaration = *static_cast<const TextFieldModifier*>(modifier.value.get());
      modifier.value = std::make_shared<TextFieldModifier>(
          CompileTextFieldModifier(spec, declaration, environment, resources)
      );
    };
    return result;
  }();
  return descriptor;
}

Size MeasureTextField(MountedNode& node, UiWindow& ui_window, Constraints constraints) {
  return FindTextFieldExtension(node).Measure(node, ui_window, constraints);
}

} // namespace detail

TextFieldLineLimits TextFieldLineLimits::SingleLine() noexcept {
  return TextFieldLineLimits(false, 1, std::nullopt);
}

TextFieldLineLimits TextFieldLineLimits::MultiLine(std::size_t minimum) {
  if (minimum == 0) {
    throw std::invalid_argument("HuxerUI TextField minimum lines must be greater than zero");
  }
  return TextFieldLineLimits(true, minimum, std::nullopt);
}

TextFieldLineLimits TextFieldLineLimits::MultiLine(std::size_t minimum, std::size_t maximum) {
  if (minimum == 0 || maximum == 0) {
    throw std::invalid_argument("HuxerUI TextField line limits must be greater than zero");
  }
  if (minimum > maximum) {
    throw std::invalid_argument("HuxerUI TextField minimum lines cannot exceed maximum lines");
  }
  return TextFieldLineLimits(true, minimum, maximum);
}

TextField::TextField(TextEditingValue value)
    : detail::TypedView<TextField>(MakeTextFieldSpec()), value_(std::move(value)) {
  if (!detail::IsValidTextEditingValue(value_)) {
    throw std::invalid_argument("HuxerUI TextField value is invalid");
  }
  UpdateModifier();
}

TextField TextField::Label(StringVariant value) && {
  label_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::Placeholder(StringVariant value) && {
  placeholder_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::LeadingIcon(ImageVariant icon) && {
  detail::ValidateImageVariant(icon);
  leading_icon_ = std::move(icon);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::TrailingIcon(ImageVariant icon) && {
  detail::ValidateImageVariant(icon);
  trailing_icon_ = std::move(icon);
  trailing_icon_semantic_label_.reset();
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::TrailingIcon(ImageVariant icon, StringVariant semantic_label) && {
  detail::ValidateImageVariant(icon);
  if (detail::IsBlankStringVariantLiteral(semantic_label)) {
    throw std::invalid_argument("HuxerUI TextField trailing icon semantic label must not be empty");
  }
  trailing_icon_ = std::move(icon);
  trailing_icon_semantic_label_ = std::move(semantic_label);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::Variant(TextFieldVariant value) && {
  variant_ = value;
  ApplyModifiers(TextFieldVariantVisual{value});
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::LineLimits(TextFieldLineLimits value) && {
  configuration_.multiline = value.IsMultiline();
  if (configuration_.multiline && configuration_.action == TextInputAction::Default) {
    configuration_.action = TextInputAction::Newline;
  } else if (!configuration_.multiline && configuration_.action == TextInputAction::Newline) {
    configuration_.action = TextInputAction::Default;
  }
  ValidateConfiguration(configuration_);
  line_limits_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::Shaping(TextShapingOptions value) && {
  text_shaping_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::Align(TextAlign value) && {
  text_align_ = value;
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::VerticalAlign(TextVerticalAlign value) && {
  text_vertical_align_ = value;
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::MaxLength(std::size_t value) && {
  max_length_ = value;
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::Validation(ValidationResult value) && {
  validation_ = std::move(value);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::Secure(bool secure) && {
  configuration_.secure = secure;
  ValidateConfiguration(configuration_);
  UpdateModifier();
  return std::move(*this);
}

TextField TextField::InputConfiguration(TextInputConfiguration configuration) && {
  ValidateConfiguration(configuration);
  if (configuration.multiline != line_limits_.IsMultiline()) {
    line_limits_ = configuration.multiline ? TextFieldLineLimits::MultiLine() : TextFieldLineLimits::SingleLine();
  }
  configuration_ = configuration;
  UpdateModifier();
  return std::move(*this);
}

void TextField::UpdateModifier() {
  const TextLayoutOptions text_layout_options{
      .shaping = text_shaping_,
      .align = text_align_,
      .vertical_align = text_vertical_align_.value_or(
          line_limits_.IsMultiline() ? TextVerticalAlign::Top : TextVerticalAlign::Center
      ),
      .wrap = line_limits_.IsMultiline() ? TextWrap::Word : TextWrap::NoWrap,
  };
  SetModifier(detail::MakeModifierSpec(detail::TextFieldModifier{
      value_,
      label_,
      placeholder_,
      leading_icon_,
      trailing_icon_,
      trailing_icon_semantic_label_,
      variant_,
      configuration_,
      text_layout_options,
      line_limits_.Minimum(),
      line_limits_.Maximum(),
      max_length_,
      validation_,
  }));
}

} // namespace huxerui
