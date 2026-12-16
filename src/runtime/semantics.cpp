#include <huxerui/semantics.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <stdexcept>
#include <unordered_set>
#include <variant>

#include "ui_window_internal.h"
#include "internal_access.h"
#include "resources/resource_internal.h"
#include "runtime_text_internal.h"
#include "application/window_internal.h"
#include "macros_internal.h"

namespace huxerui::detail {

namespace {

template <class Value> void ApplyOptional(std::optional<Value>& target, const std::optional<Value>& source) {
  if (source.has_value()) {
    target = source;
  }
}

std::string ResolveSemanticString(
    const StringVariant& value,
    const std::shared_ptr<const Environment>& environment,
    AppResources& resources,
    std::optional<Locale>& locale
) {
  if (!NeedsResourceResolution(value)) {
    return StringLiteral(value);
  }
  if (!locale.has_value()) {
    locale = ResolveResourceLocale(environment, resources);
  }
  return ResolveString(value, resources, *locale);
}

std::optional<std::string> ResolveOptionalString(
    const std::optional<StringVariant>& value,
    const std::shared_ptr<const Environment>& environment,
    AppResources& resources,
    std::optional<Locale>& locale
) {
  if (!value.has_value()) {
    return std::nullopt;
  }
  return ResolveSemanticString(*value, environment, resources, locale);
}

void ValidateRange(const SemanticRange& range) {
  if (!std::isfinite(range.minimum) || !std::isfinite(range.maximum) || !std::isfinite(range.current) ||
      range.minimum > range.maximum || range.current < range.minimum || range.current > range.maximum ||
      (range.step.has_value() && (!std::isfinite(*range.step) || *range.step <= 0.0))) {
    throw std::invalid_argument("HuxerUI semantic range must be finite, ordered, and contain its current value");
  }
}

void ValidateCollectionItem(const SemanticCollectionItem& item) {
  if (item.row_span == 0 || item.column_span == 0) {
    throw std::invalid_argument("HuxerUI semantic collection item spans must be greater than zero");
  }
}

void ValidateScrollMetrics(const ScrollMetrics& metrics) {
  if (!std::isfinite(metrics.offset) || !std::isfinite(metrics.maximum_offset) ||
      !std::isfinite(metrics.viewport_extent) || !std::isfinite(metrics.content_extent) || metrics.offset < 0.0F ||
      metrics.maximum_offset < 0.0F || metrics.offset > metrics.maximum_offset || metrics.viewport_extent < 0.0F ||
      metrics.content_extent < 0.0F) {
    throw std::invalid_argument("HuxerUI semantic scroll metrics must be finite, nonnegative, and contain the offset");
  }
}

SemanticBuilderItem& RequireItem(SemanticBuilderState& state, std::uint64_t local_id) {
  const auto found = state.item_indices.find(local_id);
  if (found == state.item_indices.end()) {
    throw std::logic_error("HuxerUI semantic action requires an existing owner or virtual child");
  }
  return state.items[found->second];
}

bool ActiveChildIsAvailable(const SemanticBuilderState& state) {
  std::uint64_t local_id = state.active_child;
  while (local_id != 0) {
    const auto found = state.item_indices.find(local_id);
    if (found == state.item_indices.end()) {
      return false;
    }
    const SemanticBuilderItem& item = state.items[found->second];
    if (!item.enabled || item.semantics.hidden.value_or(false)) {
      return false;
    }
    local_id = item.parent_local_id;
  }
  return state.active_child != 0;
}

AppResources& RequireResources(SemanticBuilderState& state) {
  if (state.resources == nullptr) {
    throw std::logic_error("HuxerUI semantic builder resource service is not available");
  }
  return *state.resources;
}

} // namespace

SemanticPatch ResolveSemantics(
    const Semantics& semantics, std::shared_ptr<const Environment> environment, AppResources& resources
) {
  if (semantics.heading_level.has_value() && (*semantics.heading_level == 0 || *semantics.heading_level > 6)) {
    throw std::invalid_argument("HuxerUI semantic heading level must be between one and six");
  }
  if (semantics.range.has_value()) {
    ValidateRange(*semantics.range);
  }
  if (semantics.text_selection.has_value() && !semantics.text_selection->IsValid()) {
    throw std::invalid_argument("HuxerUI semantic text selection must be a normalized nonnegative range");
  }
  if (semantics.scroll.has_value()) {
    ValidateScrollMetrics(*semantics.scroll);
  }
  if (semantics.collection_item.has_value()) {
    ValidateCollectionItem(*semantics.collection_item);
  }

  SemanticPatch resolved{
      .role = semantics.role,
      .label = std::nullopt,
      .value = std::nullopt,
      .placeholder = std::nullopt,
      .hint = std::nullopt,
      .state_description = std::nullopt,
      .error = std::nullopt,
      .identifier = semantics.identifier,
      .checked = semantics.checked,
      .selected = semantics.selected,
      .expanded = semantics.expanded,
      .busy = semantics.busy,
      .read_only = semantics.read_only,
      .required = semantics.required,
      .invalid = semantics.invalid,
      .heading_level = semantics.heading_level,
      .range = semantics.range,
      .text_selection = semantics.text_selection,
      .scroll = semantics.scroll,
      .collection = semantics.collection,
      .collection_item = semantics.collection_item,
      .live_region = semantics.live_region,
      .descendants = semantics.descendants,
      .hidden = semantics.hidden,
  };
  std::optional<Locale> locale;
  resolved.label = ResolveOptionalString(semantics.label, environment, resources, locale);
  resolved.value = ResolveOptionalString(semantics.value, environment, resources, locale);
  resolved.placeholder = ResolveOptionalString(semantics.placeholder, environment, resources, locale);
  resolved.hint = ResolveOptionalString(semantics.hint, environment, resources, locale);
  resolved.state_description = ResolveOptionalString(semantics.state_description, environment, resources, locale);
  resolved.error = ResolveOptionalString(semantics.error, environment, resources, locale);
  return resolved;
}

void ApplySemantics(SemanticPatch& target, const SemanticPatch& source) {
  ApplyOptional(target.role, source.role);
  ApplyOptional(target.label, source.label);
  ApplyOptional(target.value, source.value);
  ApplyOptional(target.placeholder, source.placeholder);
  ApplyOptional(target.hint, source.hint);
  ApplyOptional(target.state_description, source.state_description);
  ApplyOptional(target.error, source.error);
  ApplyOptional(target.identifier, source.identifier);
  ApplyOptional(target.checked, source.checked);
  ApplyOptional(target.selected, source.selected);
  ApplyOptional(target.expanded, source.expanded);
  ApplyOptional(target.busy, source.busy);
  ApplyOptional(target.read_only, source.read_only);
  ApplyOptional(target.required, source.required);
  ApplyOptional(target.invalid, source.invalid);
  ApplyOptional(target.heading_level, source.heading_level);
  ApplyOptional(target.range, source.range);
  ApplyOptional(target.text_selection, source.text_selection);
  ApplyOptional(target.scroll, source.scroll);
  ApplyOptional(target.collection, source.collection);
  ApplyOptional(target.collection_item, source.collection_item);
  ApplyOptional(target.live_region, source.live_region);
  ApplyOptional(target.descendants, source.descendants);
  ApplyOptional(target.hidden, source.hidden);
}

const ModifierDescriptor& BuiltInSemantics::Descriptor() {
  static const ModifierDescriptor descriptor{
      [](ViewSpec& spec,
         ModifierSpec& modifier,
         const std::shared_ptr<const Environment>& environment,
         AppResources& resources) {
        const auto& semantics = static_cast<const BuiltInSemantics*>(modifier.value.get())->value;
        ApplySemantics(spec.component_semantics, ResolveSemantics(semantics, environment, resources));
      },
      nullptr,
      nullptr,
      false,
      ErasedEqualsFor<BuiltInSemantics>(),
      nullptr,
  };
  return descriptor;
}

} // namespace huxerui::detail

namespace huxerui {

namespace {

std::string SemanticString(const std::optional<std::string>& value) {
  if (!value.has_value()) {
    return {};
  }
  const bool only_whitespace =
      std::ranges::all_of(*value, [](unsigned char character) { return std::isspace(character) != 0; });
  return only_whitespace ? std::string{} : *value;
}

bool HasMeaning(
    const detail::SemanticPatch& semantics, std::uint64_t actions, bool has_virtual_children, bool explicitly_declared
) {
  return explicitly_declared || semantics.role.has_value() || !SemanticString(semantics.label).empty() ||
         !SemanticString(semantics.value).empty() || !SemanticString(semantics.placeholder).empty() ||
         !SemanticString(semantics.hint).empty() || !SemanticString(semantics.state_description).empty() ||
         !SemanticString(semantics.error).empty() || !semantics.identifier.value_or(std::string{}).empty() ||
         semantics.checked.has_value() || semantics.selected.has_value() || semantics.expanded.has_value() ||
         semantics.busy.has_value() || semantics.read_only.has_value() || semantics.required.has_value() ||
         semantics.invalid.has_value() || semantics.heading_level.has_value() || semantics.range.has_value() ||
         semantics.text_selection.has_value() || semantics.scroll.has_value() || semantics.collection.has_value() ||
         semantics.collection_item.has_value() ||
         semantics.live_region.value_or(SemanticLiveRegion::None) != SemanticLiveRegion::None || actions != 0 ||
         has_virtual_children;
}

bool SupportsSemanticScroll(SemanticRole role) noexcept {
  return role == SemanticRole::ScrollView || role == SemanticRole::List || role == SemanticRole::Grid ||
         role == SemanticRole::Tree;
}

Rect DescendantSemanticClip(const detail::MountedNode& node, Rect inherited) {
  for (const ClipShape& shape : node.presentation.children_clips) {
    inherited = inherited.Intersection(node.LocalToWindowBounds(detail::InternalAccess::ClipBounds(shape)));
  }
  if (node.properties.clip_children) {
    inherited = inherited.Intersection(node.PresentationBounds());
  }
  if (node.scroll_state) {
    inherited = inherited.Intersection(
        node.LocalToWindowBounds(detail::ScrollViewport(node))
    );
  }
  return inherited;
}

SemanticNode MakeSemanticNode(
    SemanticNodeId id,
    std::optional<SemanticNodeId> parent,
    const detail::SemanticPatch& semantics,
    bool enabled,
    bool focused,
    Rect bounds,
    bool offscreen
) {
  return {
      .id = id,
      .parent = parent,
      .role = semantics.role.value_or(SemanticRole::Generic),
      .label = SemanticString(semantics.label),
      .value = SemanticString(semantics.value),
      .placeholder = SemanticString(semantics.placeholder),
      .hint = SemanticString(semantics.hint),
      .state_description = SemanticString(semantics.state_description),
      .error = SemanticString(semantics.error),
      .identifier = semantics.identifier.value_or(std::string{}),
      .checked = semantics.checked,
      .selected = semantics.selected,
      .expanded = semantics.expanded,
      .busy = semantics.busy,
      .read_only = semantics.read_only,
      .required = semantics.required,
      .invalid = semantics.invalid,
      .heading_level = semantics.heading_level,
      .range = semantics.range,
      .text_selection = semantics.text_selection,
      .scroll = semantics.scroll,
      .collection = semantics.collection,
      .collection_item = semantics.collection_item,
      .live_region = semantics.live_region.value_or(SemanticLiveRegion::None),
      .enabled = enabled,
      .focused = focused,
      .offscreen = offscreen,
      .bounds = bounds,
  };
}

bool IsParameterlessAction(SemanticActionKind kind) noexcept {
  return kind == SemanticActionKind::Activate || kind == SemanticActionKind::Focus ||
         kind == SemanticActionKind::Increment || kind == SemanticActionKind::Decrement ||
         kind == SemanticActionKind::ShowOnScreen || kind == SemanticActionKind::Expand ||
         kind == SemanticActionKind::Collapse || kind == SemanticActionKind::Dismiss;
}

bool HasValidPayload(const SemanticAction& action) noexcept {
  if (action.kind == SemanticActionKind::SetSelected) {
    return std::holds_alternative<bool>(action.value);
  }
  if (IsParameterlessAction(action.kind)) {
    return std::holds_alternative<std::monostate>(action.value);
  }
  if (action.kind == SemanticActionKind::SetText) {
    return std::holds_alternative<std::string>(action.value);
  }
  if (action.kind == SemanticActionKind::SetSelection) {
    const auto* range = std::get_if<TextRange>(&action.value);
    return range != nullptr && range->IsValid();
  }
  if (action.kind == SemanticActionKind::SetValue) {
    const auto* value = std::get_if<double>(&action.value);
    return value != nullptr && std::isfinite(*value);
  }
  if (action.kind == SemanticActionKind::Scroll) {
    const auto* offset = std::get_if<Point>(&action.value);
    return offset != nullptr && std::isfinite(offset->x) && std::isfinite(offset->y);
  }
  if (action.kind == SemanticActionKind::Custom) {
    return std::holds_alternative<std::uint64_t>(action.value);
  }
  return false;
}

void BindExtensionActions(
    detail::SemanticActionRoute& target, std::uint64_t actions, const detail::SemanticExtensionRoute& source
) {
  for (std::size_t index = 0; index < detail::semantic_standard_action_count; ++index) {
    const auto kind = static_cast<SemanticActionKind>(index);
    if ((actions & SemanticActionMask(kind)) == 0) {
      continue;
    }
    if (target.extension_actions[index].has_value()) {
      throw std::logic_error("HuxerUI semantic action has more than one extension route");
    }
    target.extension_actions[index] = source;
  }
}

} // namespace

const detail::ModifierDescriptor& Semantics::Descriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec,
         detail::ModifierSpec& modifier,
         const std::shared_ptr<const Environment>& environment,
         detail::AppResources& resources) {
        const auto& semantics = *static_cast<const Semantics*>(modifier.value.get());
        if (!spec.author_semantics.has_value()) {
          spec.author_semantics.emplace();
        }
        detail::ApplySemantics(*spec.author_semantics, detail::ResolveSemantics(semantics, environment, resources));
      },
      nullptr,
      nullptr,
      false,
      nullptr,
      nullptr,
  };
  return descriptor;
}

void SemanticBuilder::SetOwner(Semantics semantics) {
  const auto [found, inserted] = state_->item_indices.emplace(0, state_->items.size());
  if (inserted) {
    state_->items.push_back({.local_id = 0});
  }
  detail::AppResources& resources = detail::RequireResources(*state_);
  detail::ApplySemantics(state_->items[found->second].semantics,
                         detail::ResolveSemantics(semantics, state_->environment, resources));
}

void SemanticBuilder::AddChild(std::uint64_t local_id, Rect local_bounds, Semantics semantics, bool enabled,
                               std::uint64_t parent_local_id) {
  if (local_id == 0) {
    throw std::invalid_argument("HuxerUI virtual semantic child local id must be nonzero");
  }
  if (!std::isfinite(local_bounds.x) || !std::isfinite(local_bounds.y) || !std::isfinite(local_bounds.width) ||
      !std::isfinite(local_bounds.height) || local_bounds.width < 0.0F || local_bounds.height < 0.0F) {
    throw std::invalid_argument("HuxerUI virtual semantic child bounds must be finite and nonnegative");
  }
  if (parent_local_id != 0) {
    HUXERUI_DISCARD(detail::RequireItem(*state_, parent_local_id));
  }
  if (state_->item_indices.contains(local_id)) {
    throw std::logic_error("HuxerUI virtual semantic child local ids must be unique within an extension");
  }
  state_->items.push_back({
      .local_id = local_id,
      .parent_local_id = parent_local_id,
      .local_bounds = local_bounds,
      .semantics = detail::ResolveSemantics(
          semantics, state_->environment, detail::RequireResources(*state_)
      ),
      .enabled = enabled,
  });
  state_->item_indices.emplace(local_id, state_->items.size() - 1);
}

void SemanticBuilder::SetActiveChild(std::uint64_t local_id) {
  if (local_id != 0) {
    HUXERUI_DISCARD(detail::RequireItem(*state_, local_id));
  }
  state_->active_child = local_id;
}

void SemanticBuilder::AdoptChild(std::uint64_t local_id, std::size_t child_index) {
  if (local_id == 0) {
    throw std::invalid_argument("HuxerUI semantic adoption requires a virtual child");
  }
  HUXERUI_DISCARD(detail::RequireItem(*state_, local_id));
  if (!state_->adopted_children.emplace(child_index, local_id).second) {
    throw std::logic_error("HuxerUI mounted semantic child may only be adopted once");
  }
}

void SemanticBuilder::AddAction(std::uint64_t local_id, SemanticActionKind action) {
  if (action == SemanticActionKind::Custom) {
    throw std::invalid_argument("HuxerUI custom semantic actions must use AddCustomAction");
  }
  if (static_cast<std::uint8_t>(action) >= static_cast<std::uint8_t>(SemanticActionKind::Custom)) {
    throw std::invalid_argument("HuxerUI semantic action kind is invalid");
  }
  detail::SemanticBuilderItem& item = detail::RequireItem(*state_, local_id);
  item.actions |= SemanticActionMask(action);
}

void SemanticBuilder::AddCustomAction(std::uint64_t local_id, std::uint64_t action_id, StringVariant label) {
  detail::SemanticBuilderItem& item = detail::RequireItem(*state_, local_id);
  if (action_id == 0 ||
      std::ranges::any_of(item.custom_actions, [action_id](const auto& action) { return action.first == action_id; })) {
    throw std::logic_error("HuxerUI custom semantic action ids must be nonzero and unique within a semantic node");
  }
  std::optional<Locale> locale;
  std::string resolved = detail::ResolveSemanticString(
      label, state_->environment, detail::RequireResources(*state_), locale
  );
  if (resolved.empty() ||
      std::ranges::all_of(resolved, [](unsigned char character) { return std::isspace(character) != 0; })) {
    throw std::invalid_argument("HuxerUI custom semantic action label must not be empty");
  }
  item.actions |= SemanticActionMask(SemanticActionKind::Custom);
  item.custom_actions.emplace_back(action_id, std::move(resolved));
}

void detail::SemanticTree::BuildSemantics() {
  if (semantic_root_identity_ == 0) {
    semantic_root_identity_ = next_semantic_identity_++;
  }

  SemanticFrame next;
  next.root = semantic_root_identity_;
  const Rect viewport{
      0.0F,
      0.0F,
      std::max(0.0F, runtime_state_.window_->metrics.viewport.width),
      std::max(0.0F, runtime_state_.window_->metrics.viewport.height),
  };
  next.nodes.push_back({
      .id = next.root,
      .role = SemanticRole::Generic,
      .bounds = viewport,
  });
  std::unordered_map<SemanticNodeId, detail::SemanticActionRoute> routes;

  const auto layer_snapshot = [](const detail::MountedNode& node) {
    return node.LayoutValue<detail::LayerEntrySnapshotValue>();
  };
  const auto layer_is_exiting = [&layer_snapshot](const detail::MountedNode& node) {
    const detail::LayerEntrySnapshot* snapshot = layer_snapshot(node);
    return snapshot != nullptr && snapshot->exiting;
  };

  struct VirtualItemSemanticContext {
    SemanticRole role = SemanticRole::Generic;
    SemanticCollectionItem collection_item;
  };

  using NodeIds = std::vector<SemanticNodeId>;
  const auto visit = [&](auto&& self,
                         detail::MountedNode& mounted,
                         SemanticNodeId parent,
                         Rect visible_bounds,
                         bool has_scroll_ancestor,
                         const VirtualItemSemanticContext* virtual_item,
                         bool controls_only = false,
                         bool omit_owner = false,
                         bool inherited_enabled = true) -> NodeIds {
    if (!mounted.participates_in_layout || layer_is_exiting(mounted)) {
      return {};
    }
    detail::SemanticPatch resolved = mounted.component_semantics;
    const bool node_enabled = mounted.interaction.enabled && inherited_enabled;
    // Virtual collection facts enrich the real item root; an existing component role remains authoritative.
    if (mounted.virtual_state && mounted.virtual_state->collection_semantics.has_value()) {
      const detail::VirtualCollectionSemantics& collection = *mounted.virtual_state->collection_semantics;
      if (!resolved.role.has_value()) {
        resolved.role = collection.role;
      }
      resolved.collection = collection.collection;
    }
    if (virtual_item != nullptr) {
      if (!resolved.role.has_value()) {
        resolved.role = virtual_item->role;
      }
      resolved.collection_item = virtual_item->collection_item;
    }
    struct ExtensionContribution {
      std::size_t index = 0;
      detail::SemanticBuilderState state;
    };
    std::vector<ExtensionContribution> contributions;
    contributions.reserve(mounted.extensions.size());
    std::optional<TextInputConfiguration> text_input_configuration;
    std::optional<TextInputState> text_input_state;
    bool owner_extension_declared = false;
    bool has_virtual_children = false;
    std::uint64_t owner_extension_actions = 0;
    bool has_active_child_declaration = false;
    bool has_active_child = false;
    std::unordered_map<std::size_t, detail::VirtualSemanticKey> adopted_children;
    for (std::size_t index = 0; index < mounted.extensions.size(); ++index) {
      detail::NodeExtensionEntry& entry = mounted.extensions[index];
      if (!entry.extension) {
        continue;
      }
      ExtensionContribution contribution{
          .index = index,
          .state = {
              .environment = mounted.environment,
              .resources = runtime_state_.app_resources_.get(),
          },
      };
      SemanticBuilder builder(contribution.state);
      entry.extension->BuildSemantics(builder);
      if (contribution.state.active_child != 0) {
        if (has_active_child_declaration) {
          throw std::logic_error("HuxerUI semantic owner may only have one active virtual child");
        }
        has_active_child_declaration = true;
        has_active_child = ActiveChildIsAvailable(contribution.state);
      }
      for (const auto& [child_index, local_id] : contribution.state.adopted_children) {
        if (child_index >= mounted.children.size() ||
            !adopted_children.emplace(child_index, detail::VirtualSemanticKey{index, local_id}).second) {
          throw std::logic_error("HuxerUI semantic adoption requires a unique existing mounted child");
        }
      }
      if (std::shared_ptr<TextInputClient> client = entry.extension->GetTextInputClient()) {
        text_input_configuration = client->Configuration();
        text_input_state = client->State();
      }
      for (const detail::SemanticBuilderItem& item : contribution.state.items) {
        if (item.local_id == 0) {
          owner_extension_declared = true;
          owner_extension_actions |= item.actions;
          detail::ApplySemantics(resolved, item.semantics);
        } else {
          has_virtual_children = true;
        }
      }
      contributions.push_back(std::move(contribution));
    }
    if (mounted.author_semantics.has_value()) {
      detail::ApplySemantics(resolved, *mounted.author_semantics);
    }

    if (resolved.hidden.value_or(false)) {
      return {};
    }

    const auto& scroll = mounted.scroll_state;
    const bool both_axes = scroll && scroll->both_axes;
    const auto actual_scroll = scroll
                                   ? std::optional{detail::ResolveScrollMetrics(
                                         mounted, both_axes ? Axis::Vertical : scroll->axis)}
                                   : std::nullopt;
    const auto horizontal_scroll = both_axes
                                       ? std::optional{detail::ResolveScrollMetrics(mounted, Axis::Horizontal)}
                                       : std::nullopt;
    const bool can_scroll = (actual_scroll && actual_scroll->maximum_offset > 0.0F) ||
                            (horizontal_scroll && horizontal_scroll->maximum_offset > 0.0F);
    const bool publishes_scroll =
        actual_scroll.has_value() && SupportsSemanticScroll(resolved.role.value_or(SemanticRole::Generic));
    if (publishes_scroll) {
      resolved.scroll = actual_scroll;
    }

    std::uint64_t actions = owner_extension_actions;
    if (node_enabled &&
        (mounted.activation || detail::HasEventBinding<ViewEvents::Click>(mounted.event_bindings))) {
      actions |= SemanticActionMask(SemanticActionKind::Activate);
    }
    const bool focusable = mounted.IsFocusable();
    if (node_enabled && focusable) {
      actions |= SemanticActionMask(SemanticActionKind::Focus);
    }
    if (node_enabled && publishes_scroll && can_scroll) {
      actions |= SemanticActionMask(SemanticActionKind::Scroll);
    }
    if (!node_enabled) {
      actions = 0;
    }
    if (text_input_configuration.has_value()) {
      if (text_input_configuration->read_only) {
        actions &= ~SemanticActionMask(SemanticActionKind::SetText);
      }
      if (text_input_configuration->secure) {
        actions &= ~SemanticActionMask(SemanticActionKind::SetSelection);
      }
    }

    const bool is_platform_view = mounted.kind == detail::NodeKind::PlatformView;
    const bool has_control = owner_extension_actions != 0 || focusable || mounted.activation ||
                             detail::HasEventBinding<ViewEvents::Click>(mounted.event_bindings) ||
                             text_input_configuration.has_value() || is_platform_view ||
                             resolved.range.has_value() || has_virtual_children;
    const bool emit_owner = !omit_owner && (!controls_only || has_control) && HasMeaning(
        resolved,
        actions,
        has_virtual_children,
        owner_extension_declared || mounted.author_semantics.has_value() || is_platform_view
    );
    if (node_enabled && has_scroll_ancestor && emit_owner) {
      actions |= SemanticActionMask(SemanticActionKind::ShowOnScreen);
    }
    const SemanticNodeId owner_id = [&] {
      if (!emit_owner) {
        return SemanticNodeId{0};
      }
      if (mounted.semantic_identity == 0) {
        mounted.semantic_identity = next_semantic_identity_++;
      }
      return mounted.semantic_identity;
    }();
    const SemanticNodeId child_parent = emit_owner ? owner_id : parent;
    std::size_t owner_index = 0;
    if (emit_owner) {
      const Rect owner_bounds = mounted.PresentationBounds();
      SemanticNode owner = MakeSemanticNode(
          owner_id,
          parent,
          resolved,
          node_enabled,
          node_enabled && mounted.interaction.focused && !has_active_child,
          owner_bounds,
          !owner_bounds.Intersects(visible_bounds)
      );
      if (publishes_scroll) {
        owner.additional_scroll = horizontal_scroll;
      }
      owner.actions = actions;
      if (is_platform_view) {
        owner.platform_view_identity = mounted.identity;
      }
      if (text_input_configuration.has_value()) {
        owner.multiline = text_input_configuration->multiline;
        owner.secure = text_input_configuration->secure;
        owner.read_only = text_input_configuration->read_only;
        if (text_input_configuration->secure) {
          owner.value.clear();
          owner.text_selection.reset();
        } else if (text_input_state.has_value()) {
          owner.text_selection = text_input_state->selection.Range();
        }
      }
      owner_index = next.nodes.size();
      next.nodes.push_back(std::move(owner));
      routes[owner_id].node_identity = mounted.identity;
    }

    std::vector<SemanticNodeId> children;
    const Rect descendant_visible_bounds = DescendantSemanticClip(mounted, visible_bounds);
    const bool descendants_have_scroll = has_scroll_ancestor || can_scroll;
    if (resolved.descendants.value_or(SemanticDescendantPolicy::Preserve) != SemanticDescendantPolicy::Exclude) {
      if (mounted.virtual_state && mounted.virtual_state->realized_placements.size() != mounted.children.size()) {
        throw std::logic_error("HuxerUI virtual semantic placements must match realized children");
      }
      for (std::size_t index = 0; index < mounted.children.size(); ++index) {
        if (adopted_children.contains(index)) {
          continue;
        }
        const std::unique_ptr<detail::MountedNode>& child = mounted.children[index];
        std::optional<VirtualItemSemanticContext> item_context;
        if (mounted.virtual_state && mounted.virtual_state->collection_semantics.has_value()) {
          const VirtualLayoutResult::Placement& placement = mounted.virtual_state->realized_placements[index];
          if (placement.item != child.get()) {
            throw std::logic_error("HuxerUI virtual semantic placement does not match its realized child");
          }
          if (placement.collection_item.has_value()) {
            item_context = VirtualItemSemanticContext{
                mounted.virtual_state->collection_semantics->item_role,
                *placement.collection_item,
            };
          }
        }
        std::vector<SemanticNodeId> child_ids =
            self(self, *child, child_parent, descendant_visible_bounds, descendants_have_scroll,
                 item_context ? &*item_context : nullptr, controls_only && !emit_owner, false, node_enabled);
        children.insert(children.end(), child_ids.begin(), child_ids.end());
      }
    }

    std::unordered_map<detail::VirtualSemanticKey, std::size_t, detail::VirtualSemanticKeyHash> virtual_indices;
    for (const ExtensionContribution& contribution : contributions) {
      const detail::NodeExtensionEntry& entry = mounted.extensions[contribution.index];
      const detail::NodeExtensionHandle handle{mounted.identity, contribution.index, entry.descriptor};
      for (const detail::SemanticBuilderItem& item : contribution.state.items) {
        if (item.local_id == 0) {
          if (!emit_owner || !node_enabled) {
            continue;
          }
          BindExtensionActions(routes[owner_id], item.actions, {handle, 0});
          for (const auto& custom : item.custom_actions) {
            if (!routes[owner_id]
                     .custom_actions.emplace(custom.first, detail::SemanticExtensionRoute{handle, 0})
                     .second) {
              throw std::logic_error("HuxerUI custom semantic action id must be unique within a semantic node");
            }
            next.nodes[owner_index].custom_actions.push_back(custom);
          }
          continue;
        }

        const detail::VirtualSemanticKey key{contribution.index, item.local_id};
        std::optional<std::size_t> parent_index;
        if (item.parent_local_id != 0) {
          const auto found = virtual_indices.find({contribution.index, item.parent_local_id});
          if (found == virtual_indices.end()) {
            continue;
          }
          parent_index = found->second;
        }
        if (item.semantics.hidden.value_or(false)) {
          continue;
        }
        SemanticNodeId& id = mounted.virtual_semantic_identities[key];
        if (id == 0) {
          id = next_semantic_identity_++;
        }
        const Rect local_bounds = item.local_bounds.value_or(mounted.bounds);
        const Rect child_bounds = mounted.LocalToWindowBounds(local_bounds);
        const bool enabled = node_enabled && item.enabled &&
                             (!parent_index || next.nodes[*parent_index].enabled);
        SemanticNode child = MakeSemanticNode(
            id,
            parent_index ? next.nodes[*parent_index].id : child_parent,
            item.semantics,
            enabled,
            enabled && mounted.interaction.focused && contribution.state.active_child == item.local_id,
            child_bounds,
            !child_bounds.Intersects(descendant_visible_bounds)
        );
        if (enabled) {
          child.actions = item.actions;
          child.custom_actions = item.custom_actions;
          detail::SemanticActionRoute& route = routes[id];
          route.node_identity = mounted.identity;
          BindExtensionActions(route, item.actions, {handle, item.local_id});
          for (const auto& custom : item.custom_actions) {
            route.custom_actions.insert_or_assign(custom.first, detail::SemanticExtensionRoute{handle, item.local_id});
          }
        }
        virtual_indices.emplace(key, next.nodes.size());
        next.nodes.push_back(std::move(child));
        if (parent_index) {
          next.nodes[*parent_index].children.push_back(id);
        } else {
          children.push_back(id);
        }
      }
    }

    for (std::size_t index = 0; index < mounted.children.size(); ++index) {
      if (resolved.descendants == SemanticDescendantPolicy::Exclude) {
        break;
      }
      const auto adopted = adopted_children.find(index);
      if (adopted == adopted_children.end()) {
        continue;
      }
      const auto target = virtual_indices.find(adopted->second);
      if (target == virtual_indices.end()) {
        continue;
      }
      const std::size_t target_index = target->second;
      NodeIds content = self(self, *mounted.children[index], next.nodes[target_index].id, descendant_visible_bounds,
                             descendants_have_scroll, nullptr, true, true, next.nodes[target_index].enabled);
      auto& target_children = next.nodes[target_index].children;
      target_children.insert(target_children.begin(), content.begin(), content.end());
    }
    std::erase_if(mounted.virtual_semantic_identities, [&](const auto& entry) {
      return !virtual_indices.contains(entry.first);
    });

    if (emit_owner) {
      next.nodes[owner_index].children = std::move(children);
      return {owner_id};
    }
    return children;
  };

  if (runtime_state_.mounted_root_ && !viewport.IsEmpty()) {
    // An exiting modal still blocks input until removal, but accessibility advances to the next active focus region.
    const auto semantic_focus_trap = [&](auto&& self, detail::MountedNode& node) -> detail::MountedNode* {
      if (!node.interaction.enabled || layer_is_exiting(node)) {
        return nullptr;
      }
      for (std::size_t index = node.children.size(); index > 0; --index) {
        if (detail::MountedNode* trap = self(self, detail::ChildInPaintOrder(node, index - 1))) {
          return trap;
        }
      }
      return node.trap_focus ? &node : nullptr;
    };
    detail::MountedNode* focus_trap = semantic_focus_trap(semantic_focus_trap, *runtime_state_.mounted_root_);
    if (focus_trap == nullptr) {
      next.nodes.front().children = visit(visit, *runtime_state_.mounted_root_, next.root, viewport, false, nullptr);
    } else {
      const auto contains = [](auto&& self, const detail::MountedNode& root, std::uint64_t identity) -> bool {
        if (root.identity == identity) {
          return true;
        }
        return std::ranges::any_of(root.children, [&](const auto& child) {
          return child && self(self, *child, identity);
        });
      };
      detail::MountedNode* layer_stack = nullptr;
      detail::MountedNode* active_layer = nullptr;
      for (const std::unique_ptr<detail::MountedNode>& root_child : runtime_state_.mounted_root_->children) {
        if (!root_child) {
          continue;
        }
        const auto found = std::ranges::find_if(root_child->children, [&](const auto& candidate) {
          return candidate && candidate->template LayoutValue<detail::LayerEntrySnapshotValue>() != nullptr;
        });
        if (found == root_child->children.end()) {
          continue;
        }
        layer_stack = root_child.get();
        const auto active = std::ranges::find_if(root_child->children, [&](const auto& candidate) {
          return candidate && contains(contains, *candidate, focus_trap->identity);
        });
        if (active != root_child->children.end()) {
          active_layer = active->get();
        }
        break;
      }

      NodeIds children;
      if (active_layer == nullptr) {
        children = visit(visit, *focus_trap, next.root, viewport, false, nullptr);
      }
      if (layer_stack != nullptr) {
        const detail::LayerEntrySnapshot* active_snapshot =
            active_layer == nullptr ? nullptr : layer_snapshot(*active_layer);
        const std::shared_ptr<const detail::SemanticModalGroupToken> active_group =
            active_snapshot == nullptr ? nullptr : active_snapshot->semantic_modal_group;
        bool reached_active = active_layer == nullptr;
        for (const std::unique_ptr<detail::MountedNode>& candidate : layer_stack->children) {
          if (!candidate) {
            continue;
          }
          reached_active = reached_active || candidate.get() == active_layer;
          const detail::LayerEntrySnapshot* candidate_snapshot = layer_snapshot(*candidate);
          // Parent menus precede the active submenu in paint order, so their shared group admits them explicitly.
          const bool shares_group =
              active_group && candidate_snapshot != nullptr && candidate_snapshot->semantic_modal_group == active_group;
          if (!reached_active && !shares_group) {
            continue;
          }
          NodeIds layer_children = visit(visit, *candidate, next.root, viewport, false, nullptr);
          children.insert(children.end(), layer_children.begin(), layer_children.end());
        }
      }
      next.nodes.front().children = std::move(children);
    }
  }

  const bool changed = !frame_ || frame_->root != next.root || frame_->nodes != next.nodes;
  if (changed) {
    next.revision = ++semantic_revision_;
    frame_ = std::make_shared<const SemanticFrame>(std::move(next));
    node_indices_.clear();
    node_indices_.reserve(frame_->nodes.size());
    for (std::size_t index = 0; index < frame_->nodes.size(); ++index) {
      node_indices_.emplace(frame_->nodes[index].id, index);
    }
  }
  semantic_action_routes_ = std::move(routes);
}

bool detail::SemanticTree::PerformSemanticAction(SemanticNodeId node_id, const SemanticAction& action) {
  if (!HasValidPayload(action) || !frame_) {
    return false;
  }
  const auto found_node = node_indices_.find(node_id);
  if (found_node == node_indices_.end()) {
    return false;
  }
  const SemanticNode* node = &frame_->nodes[found_node->second];
  if (!node->enabled ||
      (node->actions & SemanticActionMask(action.kind)) == 0) {
    return false;
  }
  const auto route = semantic_action_routes_.find(node_id);
  if (route == semantic_action_routes_.end() || !runtime_state_.mounted_root_) {
    return false;
  }
  detail::MountedNode* owner = FindNode(*runtime_state_.mounted_root_, route->second.node_identity);
  if (owner == nullptr || !owner->interaction.enabled) {
    return false;
  }
  const Rect owner_bounds = owner->PresentationBounds();
  const Point owner_origin{
      owner_bounds.x + owner_bounds.width * 0.5F,
      owner_bounds.y + owner_bounds.height * 0.5F,
  };
  auto interaction_origin = InteractionOriginScope(runtime_state_.current_interaction_origin_, owner_origin, false);
  std::optional<detail::SemanticExtensionRoute> extension_route;
  if (action.kind == SemanticActionKind::Custom) {
    const std::uint64_t action_id = std::get<std::uint64_t>(action.value);
    const auto custom = route->second.custom_actions.find(action_id);
    if (custom == route->second.custom_actions.end()) {
      return false;
    }
    extension_route = custom->second;
  } else {
    const std::size_t index = static_cast<std::size_t>(action.kind);
    if (index < route->second.extension_actions.size()) {
      extension_route = route->second.extension_actions[index];
    }
  }
  if (extension_route.has_value()) {
    NodeExtension* extension = FindExtension(*runtime_state_.mounted_root_, extension_route->extension);
    if (extension == nullptr) {
      return false;
    }
    const bool text_action =
        action.kind == SemanticActionKind::SetText || action.kind == SemanticActionKind::SetSelection;
    const bool handled = text_action
                             ? runtime_state_.text_->PerformSemanticTextAction(
                                   owner->identity, *extension, extension_route->local_id, action
                               )
                             : extension->OnSemanticAction(extension_route->local_id, action);
    if (!handled) {
      return false;
    }
    if (action.kind == SemanticActionKind::Focus && owner->IsFocusable()) {
      runtime_state_.owner_.SetFocusedNode(owner->identity, true);
    }
    runtime_state_.owner_.RequestFrame();
    return true;
  }
  if (action.kind == SemanticActionKind::Scroll) {
    if (!owner->scroll_state) {
      return false;
    }
    const Point delta = std::get<Point>(action.value);
    bool moved = false;
    for (Axis axis : owner->scroll_state->Axes()) {
      const float axis_delta = axis == Axis::Vertical ? delta.y : delta.x;
      if (detail::CanScrollNode(*owner, axis, axis_delta)) {
        detail::StopScrollNodeMotion(*owner, axis);
        moved |= detail::ScrollNodeBy(*owner, axis, axis_delta, ScrollSource::Accessibility) != 0.0F;
      }
    }
    return moved;
  }
  if (action.kind == SemanticActionKind::ShowOnScreen) {
    Rect target;
    bool scrolled = false;
    const auto reveal = [&](auto&& self, detail::MountedNode& current) -> bool {
      if (current.identity == owner->identity) {
        target = current.PresentationBounds();
        return true;
      }
      for (const std::unique_ptr<detail::MountedNode>& child : current.children) {
        if (!self(self, *child)) {
          continue;
        }
        const std::optional<float> keyboard_top =
            runtime_state_.window_ ? runtime_state_.window_->OverlayDockedKeyboardTop() : std::nullopt;
        if (current.scroll_state && detail::ScrollNodeRectIntoView(current, target, keyboard_top)) {
          scrolled = true;
        }
        return true;
      }
      return false;
    };
    return reveal(reveal, *runtime_state_.mounted_root_) && (scrolled || !node->offscreen);
  }
  if (action.kind == SemanticActionKind::Activate) {
    ActivateNode(*owner);
    runtime_state_.owner_.RequestFrame();
    return true;
  }
  if (action.kind == SemanticActionKind::Focus) {
    runtime_state_.owner_.SetFocusedNode(owner->identity, true);
    return runtime_state_.focused_node_identity_ == owner->identity;
  }
  return false;
}

} // namespace huxerui
