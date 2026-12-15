#include <huxerui/view.h>

#include <algorithm>
#include <any>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

#include <huxerui/environment.h>
#include <huxerui/presentation.h>
#include <huxerui/semantics.h>
#include <huxerui/state.h>
#include <huxerui/theme.h>
#include <huxerui/vector.h>

#include "huxerui_builtin_resources.h"
#include "resources/resource_internal.h"
#include "runtime/mounted_node_internal.h"

namespace huxerui {

namespace {

struct BreadcrumbItemData {
  std::optional<ImageVariant> icon;
  StringVariant label;
  bool show_label = true;
  bool enabled = true;
};

struct BreadcrumbConfiguration {
  static const detail::ModifierDescriptor& Descriptor();

  std::vector<BreadcrumbItemData> items;
  std::optional<std::size_t> max_visible_items;
  std::optional<StringVariant> separator_text;
  std::optional<ImageVariant> separator_icon;
  std::optional<StringVariant> label;
};

struct BreadcrumbSession {
  EventEmitter events;
  std::optional<MenuHandle> menu;
  std::optional<ViewHandle> overflow_handle;
  std::optional<State<std::optional<std::size_t>>> hovered_target;
  std::vector<BreadcrumbItemData> items;
  // Updated synchronously by BreadcrumbLayout::Measure so the overflow button always opens the exact hidden slice.
  std::vector<std::size_t> collapsed_indices;
  bool enabled = true;

  void SetHovered(std::size_t target_id, bool hovered, bool updates_foreground) const {
    if (!updates_foreground || !hovered_target.has_value()) {
      return;
    }
    const std::optional<std::size_t> current = hovered_target->Get();
    if (hovered) {
      if (current != target_id) {
        *hovered_target = target_id;
      }
    } else if (current == target_id) {
      *hovered_target = std::nullopt;
    }
  }

  void ClearHovered() const {
    if (hovered_target.has_value() && hovered_target->Get().has_value()) {
      *hovered_target = std::nullopt;
    }
  }

  void ActivateItem(std::size_t index) const {
    if (!enabled || index >= items.size()) {
      return;
    }
    ClearHovered();
    events.Emit<BreadcrumbEvents::Selected>(index);
  }

  void OpenOverflowMenu() const {
    if (!enabled || !menu.has_value() || !overflow_handle.has_value() || collapsed_indices.empty()) {
      return;
    }
    ClearHovered();
    std::vector<MenuEntry> entries;
    entries.reserve(collapsed_indices.size());
    for (const std::size_t index : collapsed_indices) {
      if (index >= items.size()) {
        continue;
      }
      const BreadcrumbItemData& item = items[index];
      auto callback = [events = events, index] {
        events.Emit<BreadcrumbEvents::Selected>(index);
      };
      MenuItem menu_item = item.icon.has_value() ? MenuItem(*item.icon, item.label, std::move(callback))
                                                 : MenuItem(item.label, std::move(callback));
      if (!item.enabled) {
        menu_item = std::move(menu_item).Enabled(false);
      }
      entries.push_back(std::move(menu_item));
    }
    if (!entries.empty()) {
      menu->Show(*overflow_handle, std::move(entries));
    }
  }
};

struct BreadcrumbLayoutData {
  std::shared_ptr<BreadcrumbSession> session;
  BreadcrumbStyle style;
  std::size_t item_count = 0;
  std::optional<std::size_t> max_visible_items;

  bool operator==(const BreadcrumbLayoutData& other) const {
    return session == other.session && style == other.style && item_count == other.item_count &&
           max_visible_items == other.max_visible_items;
  }
};

struct BreadcrumbLayoutBinding {
  using Value = BreadcrumbLayoutData;
};

void ValidateBreadcrumbStyle(const BreadcrumbStyle& style) {
  if (!std::isfinite(style.minimum_item_height) || style.minimum_item_height < 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle minimum_item_height must be non-negative and finite");
  }
  if (!std::isfinite(style.item_padding.left) || !std::isfinite(style.item_padding.top) ||
      !std::isfinite(style.item_padding.right) || !std::isfinite(style.item_padding.bottom) ||
      style.item_padding.left < 0.0F || style.item_padding.top < 0.0F || style.item_padding.right < 0.0F ||
      style.item_padding.bottom < 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle item_padding must be non-negative and finite");
  }
  if (!std::isfinite(style.icon_spacing) || style.icon_spacing < 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle icon_spacing must be non-negative and finite");
  }
  if (!std::isfinite(style.icon_size) || style.icon_size <= 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle icon_size must be positive and finite");
  }
  if (!std::isfinite(style.separator_size) || style.separator_size <= 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle separator_size must be positive and finite");
  }
  if (!std::isfinite(style.item_spacing) || style.item_spacing < 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle item_spacing must be non-negative and finite");
  }
  if (!std::isfinite(style.maximum_item_width) || style.maximum_item_width < 0.0F) {
    throw std::invalid_argument("HuxerUI BreadcrumbStyle maximum_item_width must be non-negative and finite");
  }
}

BreadcrumbStyle ResolveBreadcrumbStyle(const std::shared_ptr<const Environment>& environment) {
  if (const std::any* value = detail::FindThemeStyleValue(environment, typeid(BreadcrumbStyle))) {
    if (const auto* style = std::any_cast<BreadcrumbStyle>(value)) {
      return *style;
    }
    throw std::logic_error("HuxerUI Breadcrumb style environment value has an invalid type");
  }
  return detail::DefaultBreadcrumbStyle(detail::ResolveThemeSpec(environment));
}

class BreadcrumbLayout final : public Layout<BreadcrumbLayout> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const BreadcrumbLayoutData data = node.LayoutValueOr<BreadcrumbLayoutBinding>({});
    const std::size_t n = data.item_count;
    if (n == 0 || node.ChildCount() < n + 1) {
      if (data.session) {
        data.session->collapsed_indices.clear();
      }
      LayoutResult empty;
      empty.SetSize(constraints.Constrain({}));
      return empty;
    }

    const float item_max_w = data.style.maximum_item_width > 0.0F
                                 ? std::min(data.style.maximum_item_width, constraints.max_width)
                                 : constraints.max_width;
    const Constraints item_constraints{0.0F, item_max_w, 0.0F, constraints.max_height};
    const Constraints loose{0.0F, constraints.max_width, 0.0F, constraints.max_height};

    std::vector<Size> item_sizes;
    item_sizes.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
      item_sizes.push_back(context.Measure(node.ChildAt(i), item_constraints));
    }

    ViewNode& overflow_node = node.ChildAt(n);
    const Size overflow_size = context.Measure(overflow_node, loose);

    Size sep_size{};
    if (n > 1 && node.ChildCount() > n + 1) {
      sep_size = context.Measure(node.ChildAt(n + 1), loose);
    }

    const float gap = std::max(0.0F, data.style.item_spacing);
    const float sep_slot = sep_size.width + gap * 2.0F;

    auto required_width = [&](std::size_t tail_start) -> float {
      if (tail_start <= 1 || n <= 2) {
        float total = 0.0F;
        for (const Size& size : item_sizes) {
          total += size.width;
        }
        return total + static_cast<float>(n > 1 ? n - 1 : 0) * sep_slot;
      }
      float total = item_sizes[0].width + overflow_size.width;
      for (std::size_t i = tail_start; i < n; ++i) {
        total += item_sizes[i].width;
      }
      const std::size_t visible_slots = 2 + (n - tail_start);
      return total + static_cast<float>(visible_slots - 1) * sep_slot;
    };

    std::size_t tail_start = 1;
    if (n > 2) {
      if (data.max_visible_items.has_value() && n > *data.max_visible_items) {
        const std::size_t tail_count = *data.max_visible_items - 1;
        tail_start = std::clamp(n - tail_count, std::size_t{2}, n - 1);
      }
      if (constraints.HasBoundedWidth()) {
        while (tail_start < n - 1 && required_width(tail_start) > constraints.max_width) {
          ++tail_start;
        }
      }
    }

    const bool collapsed = n > 2 && tail_start > 1;
    if (data.session) {
      data.session->collapsed_indices.clear();
      if (collapsed) {
        data.session->collapsed_indices.reserve(tail_start - 1);
        for (std::size_t i = 1; i < tail_start; ++i) {
          data.session->collapsed_indices.push_back(i);
        }
      }
    }

    struct VisibleSlot {
      ViewNode* node = nullptr;
      Size size{};
      bool shrinkable = false;
    };
    std::vector<VisibleSlot> slots;
    slots.reserve(n + 1);
    slots.push_back({&node.ChildAt(0), item_sizes[0], true});
    if (collapsed) {
      slots.push_back({&overflow_node, overflow_size, false});
    }
    for (std::size_t i = tail_start; i < n; ++i) {
      slots.push_back({&node.ChildAt(i), item_sizes[i], true});
    }

    // If even the minimal visible slots exceed a tight width budget, shrink the current item first, then earlier
    // items, so labels elide cleanly instead of overflowing.
    if (constraints.HasBoundedWidth()) {
      const float sep_total = static_cast<float>(slots.size() > 1 ? slots.size() - 1 : 0) * sep_slot;
      float items_total = 0.0F;
      for (const VisibleSlot& slot : slots) {
        items_total += slot.size.width;
      }
      float excess = items_total + sep_total - constraints.max_width;
      if (excess > 0.0F) {
        for (std::size_t idx = slots.size(); idx > 0 && excess > 0.0F; --idx) {
          VisibleSlot& slot = slots[idx - 1];
          if (!slot.shrinkable) {
            continue;
          }
          const float target_w = std::max(0.0F, slot.size.width - excess);
          const float reduction = slot.size.width - target_w;
          if (reduction > 0.0F) {
            slot.size = context.Measure(*slot.node, Constraints{0.0F, target_w, 0.0F, constraints.max_height});
            excess -= reduction;
          }
        }
      }
    }

    float max_height = std::max(0.0F, data.style.minimum_item_height);
    for (const VisibleSlot& slot : slots) {
      max_height = std::max(max_height, slot.size.height);
    }
    if (slots.size() > 1) {
      max_height = std::max(max_height, sep_size.height);
    }
    const float height = constraints.ConstrainHeight(max_height);

    LayoutResult result;
    float x = 0.0F;
    std::size_t sep_index = 0;
    for (std::size_t i = 0; i < slots.size(); ++i) {
      if (i > 0 && n + 1 + sep_index < node.ChildCount()) {
        ViewNode& sep_node = node.ChildAt(n + 1 + sep_index);
        const Size measured_sep = context.Measure(sep_node, loose);
        x += gap;
        result.Place(sep_node, {x, (height - measured_sep.height) * 0.5F});
        x += measured_sep.width + gap;
        ++sep_index;
      }
      VisibleSlot& slot = slots[i];
      result.Place(*slot.node, {x, (height - slot.size.height) * 0.5F});
      x += slot.size.width;
    }
    result.SetSize({constraints.ConstrainWidth(x), height});
    return result;
  }
};

struct BreadcrumbRootModifier {
  static const detail::ModifierDescriptor& Descriptor();

  std::shared_ptr<BreadcrumbSession> session;
  StringVariant semantic_label;

  bool operator==(const BreadcrumbRootModifier& other) const {
    return session == other.session && semantic_label == other.semantic_label;
  }
};

class BreadcrumbRootExtension final : public NodeExtension {
public:
  BreadcrumbRootExtension(ViewNode& node, const BreadcrumbRootModifier& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode& node, const BreadcrumbRootModifier& modifier) {
    const bool label_changed = semantic_label_ != modifier.semantic_label;
    session_ = modifier.session;
    semantic_label_ = modifier.semantic_label;
    if (session_) {
      session_->enabled = node.IsEnabled();
    }
    if (label_changed) {
      InvalidateSemantics();
    }
  }

  void OnInteraction(ViewNode&, const InteractionState& interaction, const std::optional<InteractionEvent>&) override {
    if (session_) {
      session_->enabled = interaction.enabled;
    }
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    builder.SetOwner(Semantics{
        .role = SemanticRole::Navigation,
        .label = semantic_label_,
    });
  }

private:
  std::shared_ptr<BreadcrumbSession> session_;
  StringVariant semantic_label_;
};

const detail::ModifierDescriptor& BreadcrumbRootModifier::Descriptor() {
  return detail::ModifierDescriptorFor<BreadcrumbRootModifier, BreadcrumbRootExtension>();
}

struct BreadcrumbButtonModifier {
  static const detail::ModifierDescriptor& Descriptor();

  std::shared_ptr<BreadcrumbSession> session;
  BreadcrumbStyle style;
  std::optional<std::size_t> item_index;
  std::size_t target_id = 0;
  StringVariant semantic_label;

  bool operator==(const BreadcrumbButtonModifier& other) const {
    return session == other.session && style == other.style && item_index == other.item_index &&
           target_id == other.target_id && semantic_label == other.semantic_label;
  }
};

class BreadcrumbButtonExtension final : public NodeExtension {
public:
  BreadcrumbButtonExtension(ViewNode& node, const BreadcrumbButtonModifier& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode& node, const BreadcrumbButtonModifier& modifier) {
    const bool semantics_changed = item_index_ != modifier.item_index || semantic_label_ != modifier.semantic_label;
    session_ = modifier.session;
    style_ = modifier.style;
    item_index_ = modifier.item_index;
    target_id_ = modifier.target_id;
    semantic_label_ = modifier.semantic_label;
    if (!node.IsEnabled()) {
      hovered_ = false;
      pressed_ = false;
      pointer_id_.reset();
    }
    InvalidatePaint(PaintInvalidation::Content);
    if (semantics_changed) {
      InvalidateSemantics();
    }
  }

  void OnInteraction(ViewNode&, const InteractionState& interaction, const std::optional<InteractionEvent>&) override {
    if (!interaction.enabled) {
      const bool was_hovered = hovered_;
      hovered_ = false;
      pressed_ = false;
      pointer_id_.reset();
      if (was_hovered && session_) {
        session_->SetHovered(target_id_, false, style_.hovered_foreground != style_.item_text_style.foreground);
      }
      InvalidatePaint(PaintInvalidation::Content);
    }
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return HitTest(node, position);
  }

  void OnHover(ViewNode& node, const HoverEvent& event) override {
    const bool next = node.IsEnabled() && event.type != HoverEventType::Leave;
    if (hovered_ != next) {
      hovered_ = next;
      if (session_) {
        session_->SetHovered(target_id_, hovered_, style_.hovered_foreground != style_.item_text_style.foreground);
      }
      InvalidatePaint(PaintInvalidation::Content);
    }
  }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    if (!node.IsEnabled() || !session_) {
      pressed_ = false;
      pointer_id_.reset();
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      if (event.changed_button != PointerButton::Primary || pointer_id_.has_value()) {
        return PointerResult::Ignored;
      }
      pointer_id_ = event.pointer_id;
      pressed_ = true;
      InvalidatePaint(PaintInvalidation::Content);
      return PointerResult::Capture;
    }
    if (!pointer_id_.has_value() || *pointer_id_ != event.pointer_id) {
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Move) {
      const bool inside = node.Bounds().Contains(event.position);
      if (pressed_ != inside) {
        pressed_ = inside;
        InvalidatePaint(PaintInvalidation::Content);
      }
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Up) {
      const bool inside = node.Bounds().Contains(event.position);
      pointer_id_.reset();
      pressed_ = false;
      InvalidatePaint(PaintInvalidation::Content);
      if (inside) {
        Activate();
      }
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Cancel) {
      pointer_id_.reset();
      pressed_ = false;
      InvalidatePaint(PaintInvalidation::Content);
      return PointerResult::Handled;
    }
    return PointerResult::Ignored;
  }

  bool OnKey(ViewNode& node, const KeyEvent& event) override {
    if (!node.IsEnabled() || !session_ || event.type != KeyEventType::Down || event.repeat) {
      return false;
    }
    if (event.modifiers.alt || event.modifiers.control || event.modifiers.meta || event.modifiers.shift) {
      return false;
    }
    if (event.key == Key::Enter || event.key == Key::Space) {
      Activate();
      return true;
    }
    return false;
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    Semantics semantics;
    semantics.role = item_index_.has_value() ? SemanticRole::Link : SemanticRole::Button;
    semantics.label = semantic_label_;
    builder.SetOwner(std::move(semantics));
    builder.AddAction(0, SemanticActionKind::Activate);
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    if (local_id != 0 || action.kind != SemanticActionKind::Activate || !session_ || !session_->enabled) {
      return false;
    }
    Activate();
    return true;
  }

  void PaintBehindContent(const ViewNode& node, PaintContext& context) const override {
    if (!node.IsEnabled() || style_.indication.has_value()) {
      return;
    }
    Color fill = Color::Transparent();
    if (pressed_) {
      fill = style_.press_background;
    } else if (hovered_) {
      fill = style_.hover_background;
    }
    if (fill.alpha <= 0.0F) {
      return;
    }
    context.DrawRect(node.Bounds(), fill, style_.item_corner_radii);
  }

private:
  void Activate() const {
    if (!session_) {
      return;
    }
    if (item_index_.has_value()) {
      session_->ActivateItem(*item_index_);
    } else {
      session_->OpenOverflowMenu();
    }
  }

  std::shared_ptr<BreadcrumbSession> session_;
  BreadcrumbStyle style_;
  std::optional<std::size_t> item_index_;
  std::size_t target_id_ = 0;
  StringVariant semantic_label_;
  bool hovered_ = false;
  bool pressed_ = false;
  std::optional<std::int64_t> pointer_id_;
};

const detail::ModifierDescriptor& BreadcrumbButtonModifier::Descriptor() {
  return detail::ModifierDescriptorFor<BreadcrumbButtonModifier, BreadcrumbButtonExtension>();
}

View BuildSeparatorView(const BreadcrumbConfiguration& configuration, const BreadcrumbStyle& style) {
  if (configuration.separator_text.has_value()) {
    return Text(*configuration.separator_text)
        .Style(TextStyle{style.item_text_style.font, style.separator_color})
        .LineLimit(1)
        .With(Semantics{.hidden = true});
  }
  if (configuration.separator_icon.has_value()) {
    return Image(*configuration.separator_icon)
        .Fit(ImageFit::Contain)
        .Tint(style.separator_color)
        .With(Frame{style.separator_size, style.separator_size}, Semantics{.hidden = true});
  }
  const Color color = style.separator_color;
  return Canvas([color](PaintContext& context, Size size) {
    if (color.alpha <= 0.0F || size.width <= 0.0F || size.height <= 0.0F) {
      return;
    }
    const float cx = size.width * 0.5F;
    const float cy = size.height * 0.5F;
    const float dx = size.width * 0.18F;
    const float dy = size.height * 0.28F;
    Path chevron;
    chevron.MoveTo({cx - dx, cy - dy}).LineTo({cx + dx, cy}).LineTo({cx - dx, cy + dy});
    context.StrokePath(
        std::move(chevron), color,
        StrokeStyle{.width = 1.4F, .cap = StrokeCap::Round, .join = StrokeJoin::Round}
    );
  }).With(Frame{style.separator_size, style.separator_size}, Semantics{.hidden = true});
}

View BuildItemContent(
    const BreadcrumbItemData& item,
    const TextStyle& text_style,
    const BreadcrumbStyle& style
) {
  std::vector<View> parts;
  if (item.icon.has_value()) {
    parts.push_back(
        Image(*item.icon)
            .Fit(ImageFit::Contain)
            .Tint(text_style.foreground)
            .LayoutValue<LayoutPriority>(1.0F)
            .With(Frame{style.icon_size, style.icon_size}, Semantics{.hidden = true})
    );
  }
  if (item.show_label) {
    parts.push_back(
        Text(item.label)
            .Style(text_style)
            .LineLimit(1)
            .Overflow(TextOverflow::Ellipsis)
            .With(Semantics{.hidden = true})
    );
  }
  return Row(std::move(parts))
      .With(
          Padding(style.item_padding),
          Spacing(style.icon_spacing),
          CrossAlign(CrossAxisAlignment::Center),
          Frame{.min_height = style.minimum_item_height}
      );
}

std::function<View()> MakeBreadcrumbScopeFactory(BreadcrumbConfiguration configuration) {
  return [configuration = std::move(configuration)]() -> View {
    const std::shared_ptr<const Environment> environment = detail::CurrentEnvironment();
    const BreadcrumbStyle style = ResolveBreadcrumbStyle(environment);
    ValidateBreadcrumbStyle(style);

    if (configuration.items.empty()) {
      return Stack {};
    }

    const EventEmitter events = UseEvents();
    const MenuHandle menu = UseMenu();
    const ViewHandle overflow_handle = UseViewHandle();
    auto hovered_target = UseState<std::optional<std::size_t>>(std::nullopt);
    auto session_state = UseState(std::make_shared<BreadcrumbSession>());

    const std::shared_ptr<BreadcrumbSession> session = session_state.Get();
    session->events = events;
    session->menu = menu;
    session->overflow_handle = overflow_handle;
    session->hovered_target = hovered_target;
    session->items = configuration.items;

    const std::optional<std::size_t> current_hover = hovered_target.Get();
    const std::size_t count = configuration.items.size();
    std::vector<View> children;
    children.reserve(count * 2);

    for (std::size_t index = 0; index < count; ++index) {
      const BreadcrumbItemData& item = configuration.items[index];
      const bool is_current = index + 1 == count;
      if (is_current) {
        TextStyle text_style = style.current_text_style;
        if (!item.enabled) {
          text_style.foreground = style.disabled_foreground;
        }
        children.push_back(
            BuildItemContent(item, text_style, style)
                .With(
                    Enabled{item.enabled},
                    Semantics{
                        .role = SemanticRole::Text,
                        .label = item.label,
                        .selected = true,
                    }
                )
        );
        continue;
      }

      if (!item.enabled) {
        TextStyle disabled_style = style.item_text_style;
        disabled_style.foreground = style.disabled_foreground;
        children.push_back(
            BuildItemContent(item, disabled_style, style)
                .With(
                    Enabled{false},
                    Semantics{
                        .role = SemanticRole::Link,
                        .label = item.label,
                    }
                )
        );
        continue;
      }

      TextStyle item_text_style = style.item_text_style;
      if (current_hover == index) {
        item_text_style.foreground = style.hovered_foreground;
      }
      View interactive = BuildItemContent(item, item_text_style, style)
                             .With(
                                 Focusable{},
                                 CornerRadius(style.item_corner_radii),
                                 PointerCursor(PointerCursorKind::Hand),
                                 BreadcrumbButtonModifier{
                                     .session = session,
                                     .style = style,
                                     .item_index = index,
                                     .target_id = index,
                                     .semantic_label = item.label,
                                 }
                             );
      if (style.indication.has_value()) {
        interactive = std::move(interactive).With(*style.indication);
      }
      children.push_back(std::move(interactive));
    }

    TextStyle overflow_text_style = style.item_text_style;
    if (current_hover == count) {
      overflow_text_style.foreground = style.hovered_foreground;
    }
    View overflow_button = Row {
      Text("\xC2\xB7\xC2\xB7\xC2\xB7")
          .Style(overflow_text_style)
          .LineLimit(1)
          .With(Semantics{.hidden = true}),
    }.With(
        Padding(style.item_padding),
        CrossAlign(CrossAxisAlignment::Center),
        Frame{.min_height = style.minimum_item_height},
        Focusable{},
        overflow_handle,
        CornerRadius(style.item_corner_radii),
        PointerCursor(PointerCursorKind::Hand),
        BreadcrumbButtonModifier{
            .session = session,
            .style = style,
            .item_index = std::nullopt,
            .target_id = count,
            .semantic_label = StringVariant{strings::breadcrumb_more},
        }
    );
    if (style.indication.has_value()) {
      overflow_button = std::move(overflow_button).With(*style.indication);
    }
    children.push_back(std::move(overflow_button));

    for (std::size_t sep = 1; sep < count; ++sep) {
      children.push_back(BuildSeparatorView(configuration, style));
    }

    const StringVariant nav_label = configuration.label.value_or(StringVariant{strings::breadcrumb});
    return BreadcrumbLayout(std::move(children))
        .LayoutValue<BreadcrumbLayoutBinding>(BreadcrumbLayoutData{
            .session = session,
            .style = style,
            .item_count = count,
            .max_visible_items = configuration.max_visible_items,
        })
        .With(BreadcrumbRootModifier{
            .session = session,
            .semantic_label = nav_label,
        });
  };
}

const detail::ModifierDescriptor& BreadcrumbConfiguration::Descriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec, detail::ModifierSpec& modifier, const std::shared_ptr<const Environment>&,
         detail::AppResources&) {
        const auto& configuration = *static_cast<const BreadcrumbConfiguration*>(modifier.value.get());
        spec.scope_factory = MakeBreadcrumbScopeFactory(configuration);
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

BreadcrumbItem::BreadcrumbItem(StringVariant label) : label_(std::move(label)) {}

BreadcrumbItem::BreadcrumbItem(ImageVariant icon, StringVariant label)
    : icon_(std::move(icon)), label_(std::move(label)) {
  detail::ValidateImageVariant(*icon_);
}

BreadcrumbItem BreadcrumbItem::IconOnly(ImageVariant icon, StringVariant semantic_label) {
  detail::ValidateImageVariant(icon);
  if (detail::IsBlankStringVariantLiteral(semantic_label)) {
    throw std::invalid_argument("HuxerUI icon-only Breadcrumb item requires a non-empty semantic label");
  }
  BreadcrumbItem item(std::move(icon), std::move(semantic_label));
  item.show_label_ = false;
  return item;
}

BreadcrumbItem BreadcrumbItem::Enabled(bool enabled) && {
  enabled_ = enabled;
  return std::move(*this);
}

Breadcrumb::Breadcrumb(std::vector<StringVariant> labels)
    : detail::TypedView<Breadcrumb>(std::make_shared<detail::ViewSpec>(detail::NodeKind::Scope)) {
  items_.reserve(labels.size());
  for (StringVariant& label : labels) {
    items_.emplace_back(std::move(label));
  }
  UpdateModifier();
}

Breadcrumb::Breadcrumb(std::vector<BreadcrumbItem> items)
    : detail::TypedView<Breadcrumb>(std::make_shared<detail::ViewSpec>(detail::NodeKind::Scope)),
      items_(std::move(items)) {
  UpdateModifier();
}

Breadcrumb Breadcrumb::MaxVisibleItems(std::size_t maximum) && {
  if (maximum < 2) {
    throw std::invalid_argument("HuxerUI Breadcrumb max visible items must be at least 2");
  }
  max_visible_items_ = maximum;
  UpdateModifier();
  return std::move(*this);
}

Breadcrumb Breadcrumb::Separator(StringVariant text) && {
  separator_icon_.reset();
  separator_text_ = std::move(text);
  UpdateModifier();
  return std::move(*this);
}

Breadcrumb Breadcrumb::SeparatorIcon(ImageVariant icon) && {
  detail::ValidateImageVariant(icon);
  separator_text_.reset();
  separator_icon_ = std::move(icon);
  UpdateModifier();
  return std::move(*this);
}

Breadcrumb Breadcrumb::Label(StringVariant label) && {
  label_ = std::move(label);
  UpdateModifier();
  return std::move(*this);
}

void Breadcrumb::UpdateModifier() {
  std::vector<BreadcrumbItemData> item_data;
  item_data.reserve(items_.size());
  for (const BreadcrumbItem& item : items_) {
    item_data.push_back(BreadcrumbItemData{
        .icon = item.icon_,
        .label = item.label_,
        .show_label = item.show_label_,
        .enabled = item.enabled_,
    });
  }
  SetModifier(detail::MakeModifierSpec(BreadcrumbConfiguration{
      .items = std::move(item_data),
      .max_visible_items = max_visible_items_,
      .separator_text = separator_text_,
      .separator_icon = separator_icon_,
      .label = label_,
  }));
}

} // namespace huxerui
