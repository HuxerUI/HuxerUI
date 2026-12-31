#include "runtime_test_support.h"

#include <limits>

#include "components/indication_internal.h"

namespace huxerui::test {
namespace {

State<bool> checkbox_checked;
State<bool> radio_selected;
State<bool> switch_checked;
State<bool> labeled_checkbox_checked;
State<bool> labeled_radio_selected;
State<bool> labeled_switch_checked;
State<bool> chip_selected;
State<std::size_t> segmented_button_selection;
State<std::size_t> tabs_selection;
int checkbox_changes = 0;
int radio_changes = 0;
int switch_changes = 0;
int labeled_checkbox_changes = 0;
int labeled_radio_changes = 0;
int labeled_switch_changes = 0;
int action_chip_clicks = 0;
int icon_button_clicks = 0;
int selectable_chip_changes = 0;
int disabled_chip_changes = 0;
int segmented_button_changes = 0;
int disabled_segmented_button_changes = 0;
int rejected_segmented_button_changes = 0;
int tabs_changes = 0;

const Indication* MountedIndication(const detail::MountedNode& node) {
  for (const detail::NodeExtensionEntry& entry : node.extensions) {
    if (detail::IsExplicitIndicationDescriptor(entry.descriptor)) {
      return static_cast<const Indication*>(entry.value.get());
    }
    if (detail::IsDefaultIndicationDescriptor(entry.descriptor)) {
      const auto* value = static_cast<const detail::DefaultIndication*>(entry.value.get());
      return value != nullptr && value->value.has_value() ? &*value->value : nullptr;
    }
  }
  return nullptr;
}


VectorAsset ControlIcon() {
  static const VectorAsset icon = VectorAsset::Create({12.0F, 12.0F}, [](VectorBuilder& builder) {
    builder.FillPath(
        Path{}.MoveTo({1.0F, 1.0F}).LineTo({11.0F, 6.0F}).LineTo({1.0F, 11.0F}).Close(),
        Color::Black()
    );
  });
  return icon;
}

View MaterialLabeledToggleApp() {
  auto checkbox = UseState(false);
  auto radio = UseState(false);
  auto switch_value = UseState(false);
  labeled_checkbox_checked = checkbox;
  labeled_radio_selected = radio;
  labeled_switch_checked = switch_value;
  return huxerui::MaterialTheme {
    Row {
      Checkbox("Checkbox label", checkbox).OnChanged([checkbox](bool checked) {
        ++labeled_checkbox_changes;
        checkbox = checked;
      }),
      RadioButton("Radio label", radio).OnChanged([radio](bool selected) {
        ++labeled_radio_changes;
        radio = selected;
      }),
      Switch("Switch label", switch_value).OnChanged([switch_value](bool checked) {
        ++labeled_switch_changes;
        switch_value = checked;
      }),
    }.With(Spacing(16.0F)),
  };
}

View MaterialPaddedLabeledToggleApp() {
  return huxerui::MaterialTheme {
    Checkbox("Padded label", false).With(Padding({.top = 3.0F, .right = 11.0F, .bottom = 5.0F, .left = 7.0F})),
  };
}

View MaterialChipApp() {
  return huxerui::MaterialTheme {
    Row {
      Chip("Action").OnClick([] {}),
      Chip("Selected", true).OnChanged([](bool) {}),
    }.With(Spacing(8.0F)),
  };
}

View MaterialSegmentedButtonApp() {
  return huxerui::MaterialTheme {
    Row {
      SegmentedButton({"Day", "Week", "Month"}, 1).OnChanged([](std::size_t) {}),
    },
  };
}

View MaterialSelectableChipApp() {
  auto selected = UseState(false);
  chip_selected = selected;
  return huxerui::MaterialTheme {
    Chip("Selectable", selected).OnChanged([selected](bool value) { selected = value; }),
  };
}

View AsymmetricSegmentedButtonApp() {
  SegmentedButtonStyle style{};
  style.corner_radii = {16.0F, 4.0F, 12.0F, 8.0F};
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), SegmentedButton({"Day", "Week", "Month"}, 1)};
}

View MaterialTabsApp() {
  return huxerui::MaterialTheme {
    Tabs(
        std::vector<TabItem>{
            TabItem(ControlIcon(), "Overview"),
            TabItem::IconOnly(ControlIcon(), "Activity"),
            TabItem("Settings"),
        },
        1
    )
        .OnChanged([](std::size_t) {}),
  };
}

View MaterialIconControlsApp() {
  return huxerui::MaterialTheme {
    Row {
      Chip(ControlIcon(), "With icon", false).OnChanged([](bool) {}),
      SegmentedButton(
          std::vector<SegmentedButtonItem>{
              SegmentedButtonItem(ControlIcon(), "Mixed"),
              SegmentedButtonItem::IconOnly(ControlIcon(), "Icon only"),
          },
          1
      ).OnChanged([](std::size_t) {}).With(Frame{.width = 240.0F}),
    }.With(Spacing(12.0F)),
  };
}

View MaterialIconButtonApp() {
  return huxerui::MaterialTheme {
    Row {
      IconButton(ControlIcon(), "Play").OnClick([] { ++icon_button_clicks; }),
      IconButton(ControlIcon(), "Disabled play")
          .OnClick([] { ++icon_button_clicks; })
          .With(Enabled{false}),
    }.With(Spacing(8.0F)),
  };
}

View HuxerIconButtonApp() {
  return Row {
    IconButton(ControlIcon(), "Huxer play").OnClick([] {}),
  };
}

View MaterialControlledSwitchApp() {
  auto value = UseState(false);
  switch_checked = value;
  return huxerui::MaterialTheme {
    Switch(value).OnChanged([value](bool checked) { value = checked; }),
  };
}

View ToggleApp() {
  auto checkbox = UseState(false);
  auto radio = UseState(false);
  auto switch_value = UseState(false);
  checkbox_checked = checkbox;
  radio_selected = radio;
  switch_checked = switch_value;
  return Row {
    Checkbox(checkbox).OnChanged([checkbox](bool checked) {
      ++checkbox_changes;
      checkbox = checked;
    }),
    Switch(switch_value).On<ToggleEvents::Changed>([switch_value](bool checked) {
      ++switch_changes;
      switch_value = checked;
    }),
    RadioButton(radio).OnChanged([radio](bool selected) {
      ++radio_changes;
      radio = selected;
    }),
  }.With(huxerui::Spacing{8.0F});
}

View ChipApp() {
  auto selected = UseState(false);
  chip_selected = selected;
  return Row {
    Chip("Action").OnClick([] { ++action_chip_clicks; }),
    Chip("Selectable", selected).OnChanged([selected](bool value) {
      ++selectable_chip_changes;
      selected = value;
    }),
    Chip("Disabled", false)
        .OnChanged([](bool) { ++disabled_chip_changes; })
        .With(Enabled(false)),
  }.With(Spacing(8.0F));
}

View DividerApp() {
  return Column {
    Divider().With(Padding(EdgeInsets::Symmetric(8.0F, 0.0F))),
    Divider(Axis::Vertical).With(Frame{.height = 24.0F}),
  }.With(Frame{.width = 120.0F}, Spacing(4.0F));
}

View SegmentedButtonApp() {
  auto selected = UseState<std::size_t>(0);
  segmented_button_selection = selected;
  return Column {
    SegmentedButton({"Day", "Week", "Month"}, selected).OnChanged([selected](std::size_t index) {
      ++segmented_button_changes;
      selected = index;
    }),
    SegmentedButton({"One", "Two"}, 0)
        .On<SegmentedButtonEvents::Changed>([](std::size_t) { ++disabled_segmented_button_changes; })
        .With(Enabled(false)),
    SegmentedButton({"Keep", "Reject"}, 0).OnChanged([](std::size_t) { ++rejected_segmented_button_changes; }),
    SegmentedButton({"A", "B", "C"}, 0).OnChanged([](std::size_t) {}).With(Frame{.width = 0.5F}),
  }.With(Spacing(8.0F));
}

View TabsApp() {
  auto selected = UseState<std::size_t>(0);
  tabs_selection = selected;
  return Column{
      Tabs(
          std::vector<TabItem>{
              TabItem("Overview"),
              std::move(TabItem("Disabled")).Enabled(false),
              TabItem("Activity"),
              TabItem("Settings"),
          },
          selected
      )
          .OnChanged([selected](std::size_t index) {
            ++tabs_changes;
            selected = index;
          })
          .With(Frame{.width = 260.0F}),
  };
}

View DisabledRadioButtonApp() {
  return RadioButton(false).OnChanged([](bool) { ++radio_changes; }).With(Enabled(false));
}


} // namespace

TEST_CASE("TestMaterialSwitchStateLayerFollowsTheAnimatedThumb") {
  TestPlatform platform;
  UiWindow runtime{MaterialControlledSwitchApp, platform};
  runtime.SetWindowMetrics({.viewport = {80.0F, 64.0F}});
  runtime.BuildFrame();

  const auto* switch_node = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Switch);
  REQUIRE(switch_node != nullptr);
  REQUIRE(switch_node->indication_bounds_override.has_value());
  const float initial_center =
      switch_node->indication_bounds_override->x + switch_node->indication_bounds_override->width * 0.5F;

  const Rect bounds = switch_node->PresentationBounds();
  ClickAt(runtime, {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F}, 120);
  runtime.BuildFrame();
  platform.AdvanceTime(MaterialLightThemeSpec().motion.normal * 0.5);
  runtime.BuildFrame();

  switch_node = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Switch);
  REQUIRE(switch_node != nullptr);
  REQUIRE(switch_node->indication_bounds_override.has_value());
  const float animated_center =
      switch_node->indication_bounds_override->x + switch_node->indication_bounds_override->width * 0.5F;
  REQUIRE(animated_center > initial_center);
  REQUIRE(animated_center < initial_center + 20.0F);
}

TEST_CASE("Switch thumb stays inside a track narrower than its height") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Switch(true).OnChanged([](bool) {});
  }, platform};
  const auto style = SwitchStyle::Default();
  for (float width : {20.0F, 3.0F}) {
    runtime.SetWindowMetrics({.viewport = {width, style.height}});
    const auto& scene = runtime.BuildFrame();
    const auto* thumb = FindRectWithColor(scene, style.checked_thumb);
    REQUIRE(thumb != nullptr);
    CHECK(thumb->rect.width > 0.0F);
    CHECK(thumb->rect.x >= 0.0F);
    CHECK(thumb->rect.x + thumb->rect.width <= width);
    CHECK(thumb->rect.x + thumb->rect.width * 0.5F == width * 0.5F);
  }
}

TEST_CASE("TestLabeledTogglesUseVisualSpacingAndOneActivationTarget") {
  labeled_checkbox_changes = 0;
  labeled_radio_changes = 0;
  labeled_switch_changes = 0;

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{MaterialLabeledToggleApp, platform};
  runtime.SetWindowMetrics({.viewport = {560.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const auto* checkbox = FindMountedKind(*root, detail::NodeKind::Checkbox);
  const auto* radio = FindMountedKind(*root, detail::NodeKind::RadioButton);
  const auto* switch_node = FindMountedKind(*root, detail::NodeKind::Switch);
  REQUIRE(checkbox != nullptr);
  REQUIRE(radio != nullptr);
  REQUIRE(switch_node != nullptr);
  REQUIRE(checkbox->measured_size.width > 48.0F);
  REQUIRE(checkbox->measured_size.height == 48.0F);
  REQUIRE(radio->measured_size.width > 48.0F);
  REQUIRE(radio->measured_size.height == 48.0F);
  REQUIRE(switch_node->measured_size.width > 52.0F);
  REQUIRE(switch_node->measured_size.height == 48.0F);

  const auto checkbox_label = FindPresentedTextRect(scene, "Checkbox label");
  const auto radio_label = FindPresentedTextRect(scene, "Radio label");
  const auto switch_label = FindPresentedTextRect(scene, "Switch label");
  REQUIRE(checkbox_label.has_value());
  REQUIRE(radio_label.has_value());
  REQUIRE(switch_label.has_value());
  const ThemeSpec material = MaterialLightThemeSpec();
  const CheckboxStyle checkbox_style = ThemeDefinitionValue<CheckboxStyle>(MaterialThemeDefinition());
  const RadioButtonStyle radio_style = ThemeDefinitionValue<RadioButtonStyle>(MaterialThemeDefinition());
  const SwitchStyle switch_style = ThemeDefinitionValue<SwitchStyle>(MaterialThemeDefinition());
  const float checkbox_label_x = checkbox_style.size + material.spacing.small;
  const float radio_label_x = radio_style.size + material.spacing.small;
  const float checkbox_control_center_x = checkbox_style.size * 0.5F;
  REQUIRE(std::abs(checkbox_label->x - checkbox->PresentationBounds().x - checkbox_label_x) < 0.01F);
  REQUIRE(std::abs(radio_label->x - radio->PresentationBounds().x - radio_label_x) < 0.01F);
  REQUIRE(
      std::abs(
          switch_label->x - switch_node->PresentationBounds().x - switch_style.width - material.spacing.small
      ) < 0.01F
  );
  REQUIRE(checkbox->indication_bounds_override.has_value());
  REQUIRE(
      std::abs(
          checkbox->indication_bounds_override->x + checkbox->indication_bounds_override->width * 0.5F -
          checkbox_control_center_x
      ) < 0.01F
  );

  const Point checkbox_label_point{checkbox_label->x + checkbox_label->width * 0.5F, checkbox_label->y + 1.0F};
  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 123, checkbox_label_point});
  runtime.BuildFrame();
  platform.AdvanceTime(material.motion.slow * 0.5);
  const FlattenedScene& pressed = runtime.BuildFrame();
  const bool indication_centered_on_checkbox = std::ranges::any_of(
      pressed.Commands(),
      [checkbox_control_center_x](const PaintCommand& command) {
        const auto* circle = std::get_if<DrawCircleCommand>(&command);
        return circle != nullptr && circle->radius > 0.0F &&
               std::abs(circle->center.x - checkbox_control_center_x) < 0.01F &&
               std::abs(circle->center.y - 24.0F) < 0.01F;
      }
  );
  REQUIRE(indication_centered_on_checkbox);
  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Up, 123, checkbox_label_point});
  ClickAt(runtime, {radio_label->x + radio_label->width * 0.5F, radio_label->y + 1.0F}, 124);
  ClickAt(runtime, {switch_label->x + switch_label->width * 0.5F, switch_label->y + 1.0F}, 125);
  REQUIRE(labeled_checkbox_changes == 1);
  REQUIRE(labeled_radio_changes == 1);
  REQUIRE(labeled_switch_changes == 1);
  REQUIRE(labeled_checkbox_checked.Get());
  REQUIRE(labeled_radio_selected.Get());
  REQUIRE(labeled_switch_checked.Get());
}

TEST_CASE("TestLabeledToggleGeometryUsesContentBounds") {
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{MaterialPaddedLabeledToggleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const auto* checkbox = FindMountedKind(*root, detail::NodeKind::Checkbox);
  REQUIRE(checkbox != nullptr);
  REQUIRE(checkbox->ContentBounds().x == 7.0F);
  REQUIRE(checkbox->ContentBounds().y == 3.0F);
  REQUIRE(checkbox->indication_bounds_override.has_value());

  const ThemeSpec material = MaterialLightThemeSpec();
  const CheckboxStyle style = ThemeDefinitionValue<CheckboxStyle>(MaterialThemeDefinition());
  const float expected_control_center = checkbox->ContentBounds().x + style.size * 0.5F;
  REQUIRE(
      std::abs(
          checkbox->indication_bounds_override->x + checkbox->indication_bounds_override->width * 0.5F -
          expected_control_center
      ) < 0.01F
  );

  const auto label = FindPresentedTextRect(scene, "Padded label");
  REQUIRE(label.has_value());
  const float expected_label_x =
      checkbox->PresentationBounds().x + checkbox->ContentBounds().x + style.size + material.spacing.small;
  REQUIRE(std::abs(label->x - expected_label_x) < 0.01F);
  REQUIRE(
      label->x + label->width <=
      checkbox->PresentationBounds().x + checkbox->ContentBounds().x + checkbox->ContentBounds().width + 0.01F
  );
}

TEST_CASE("Checkbox indeterminate presentation preserves controlled activation") {
  static State<bool> checked;
  static State<bool> mixed;
  static State<bool> enabled;
  static std::vector<bool> proposals;
  proposals.clear();
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{[]() -> View {
    checked = UseState(false);
    mixed = UseState(true);
    enabled = UseState(true);
    return Checkbox("Select all", checked)
        .Indeterminate(mixed)
        .With(Enabled(enabled))
        .OnChanged([](bool value) { proposals.push_back(value); });
  }, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 48.0F}});
  const CheckboxStyle style = CheckboxStyle::Default();
  const auto& initial = runtime.BuildFrame();
  const auto dash = FindPresentedRectWithColor(initial, style.checkmark);
  REQUIRE(dash);
  REQUIRE(dash->width > dash->height);
  REQUIRE_FALSE(FindPresentedStrokePathRect(initial, style.checkmark));
  const auto frame = runtime.BuildCommit().semantic_frame;
  const auto* box = FindSemanticNode(*frame, SemanticRole::Checkbox, "Select all");
  REQUIRE(box != nullptr);
  REQUIRE(box->checked == SemanticCheckedState::Mixed);
  ClickAt(runtime, {dash->x, dash->y});
  REQUIRE(proposals == std::vector<bool>{true});
  REQUIRE_FALSE(checked.Get());

  mixed = false;
  REQUIRE_FALSE(FindPresentedRectWithColor(runtime.BuildFrame(), style.checkmark));
  const auto unchecked_frame = runtime.BuildCommit().semantic_frame;
  const auto* unchecked = FindSemanticNode(*unchecked_frame, SemanticRole::Checkbox);
  REQUIRE(unchecked != nullptr);
  REQUIRE(unchecked->checked == SemanticCheckedState::Unchecked);
  checked = true;
  REQUIRE(FindPresentedStrokePathRect(runtime.BuildFrame(), style.checkmark));
  mixed = true;
  REQUIRE(FindPresentedRectWithColor(runtime.BuildFrame(), style.checkmark) == dash);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(box->id, {SemanticActionKind::Focus, {}}));
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Space});
  runtime.HandleKeyEvent({KeyEventType::Up, Key::Space});
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(box->id, {SemanticActionKind::Activate, {}}));
  REQUIRE(proposals == std::vector<bool>{true, false, false});
  REQUIRE(checked.Get());

  enabled = false;
  REQUIRE(FindPresentedRectWithColor(runtime.BuildFrame(), style.disabled_checkmark) == dash);
  ClickAt(runtime, {dash->x, dash->y});
  REQUIRE_FALSE(runtime.CoreRuntime().PerformSemanticAction(box->id, {SemanticActionKind::Activate, {}}));
  REQUIRE(proposals.size() == 3);
}

TEST_CASE("TestControlledTogglesAndAnimation") {
  checkbox_changes = 0;
  radio_changes = 0;
  switch_changes = 0;

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{ToggleApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 64.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 3);
  const auto* checkbox = root->children[0].get();
  const auto* switch_node = root->children[1].get();
  const auto* radio = root->children[2].get();
  REQUIRE(checkbox->kind == huxerui::detail::NodeKind::Checkbox);
  REQUIRE(switch_node->kind == huxerui::detail::NodeKind::Switch);
  REQUIRE(radio->kind == huxerui::detail::NodeKind::RadioButton);
  REQUIRE(checkbox->IsFocusable());
  REQUIRE(switch_node->IsFocusable());
  REQUIRE(radio->IsFocusable());
  REQUIRE(checkbox->measured_size.width == 36.0F);
  REQUIRE(switch_node->measured_size.width == 44.0F);
  REQUIRE(radio->measured_size.width == 36.0F);

  const auto thumb_center = [](const FlattenedScene& scene) {
    const auto* thumb = FindRectWithColor(scene, SwitchStyle::Default().unchecked_thumb);
    REQUIRE(thumb != nullptr);
    return thumb->rect.x + thumb->rect.width * 0.5F;
  };
  const float initial_thumb_x = thumb_center(initial);

  const std::uint64_t checkbox_identity = checkbox->identity;
  const Rect checkbox_bounds = checkbox->PresentationBounds();
  ClickAt(
      runtime,
      {
          checkbox_bounds.x + checkbox_bounds.width * 0.5F,
          checkbox_bounds.y + checkbox_bounds.height * 0.5F,
      }
  );
  const FlattenedScene& checked_display = runtime.BuildFrame();
  REQUIRE(checkbox_changes == 1);
  REQUIRE(checkbox_checked.Get());
  REQUIRE(FindText(checked_display, "✓") == nullptr);
  REQUIRE(FindPresentedStrokePathRect(checked_display, CheckboxStyle::Default().checkmark).has_value());
  REQUIRE(runtime.RootNode()->children[0]->identity == checkbox_identity);

  switch_node = runtime.RootNode()->children[1].get();
  const Rect switch_bounds = switch_node->PresentationBounds();
  ClickAt(
      runtime,
      {
          switch_bounds.x + switch_bounds.width * 0.5F,
          switch_bounds.y + switch_bounds.height * 0.5F,
      }
  );
  const FlattenedScene& switch_start = runtime.BuildFrame();
  REQUIRE(switch_changes == 1);
  REQUIRE(switch_checked.Get());

  REQUIRE(std::abs(thumb_center(switch_start) - initial_thumb_x) < 0.001F);

  platform.AdvanceTime(0.1);
  const float middle_thumb_x = thumb_center(runtime.BuildFrame());
  REQUIRE(middle_thumb_x > initial_thumb_x);

  platform.AdvanceTime(0.2);
  const FlattenedScene& switch_end = runtime.BuildFrame();
  REQUIRE(thumb_center(switch_end) > middle_thumb_x);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
      .modifiers = {
          .shift = true,
      },
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Space,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Up,
      .key = Key::Space,
  });
  REQUIRE(checkbox_changes == 2);
  REQUIRE(!checkbox_checked.Get());

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(switch_changes == 2);
  REQUIRE(!switch_checked.Get());

  runtime.BuildFrame();
  radio = runtime.RootNode()->children[2].get();
  const std::uint64_t radio_identity = radio->identity;
  const Rect radio_bounds = radio->PresentationBounds();
  const Point radio_center{
      radio_bounds.x + radio_bounds.width * 0.5F,
      radio_bounds.y + radio_bounds.height * 0.5F,
  };
  ClickAt(runtime, radio_center);
  runtime.BuildFrame();
  REQUIRE(radio_changes == 1);
  REQUIRE(radio_selected.Get());
  REQUIRE(runtime.RootNode()->children[2]->identity == radio_identity);

  platform.AdvanceTime(RadioButtonStyle::Default().animation_duration);
  const FlattenedScene& selected_radio = runtime.BuildFrame();
  const bool paints_dot = std::ranges::any_of(
      selected_radio.Commands(),
      [&selected_radio](const PaintCommand& command) {
        const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
        if (circle == nullptr || std::abs(circle->radius - RadioButtonStyle::Default().dot_radius) >= 0.001F) {
          return false;
        }
        return std::ranges::any_of(selected_radio.Commands(), [circle](const PaintCommand& candidate) {
          const auto* arc = std::get_if<huxerui::DrawArcCommand>(&candidate);
          return arc != nullptr && arc->center == circle->center;
        });
      }
  );
  REQUIRE(paints_dot);

  ClickAt(runtime, radio_center);
  runtime.BuildFrame();
  REQUIRE(radio_changes == 1);
  REQUIRE(radio_selected.Get());
}

TEST_CASE("TestActionSelectableAndDisabledChips") {
  action_chip_clicks = 0;
  selectable_chip_changes = 0;
  disabled_chip_changes = 0;

  TestPlatform platform;
  UiWindow runtime{ChipApp, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 64.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 3);
  const auto* action = root->children[0].get();
  const auto* selectable = root->children[1].get();
  const auto* disabled = root->children[2].get();
  REQUIRE(action->kind == detail::NodeKind::Chip);
  REQUIRE(selectable->kind == detail::NodeKind::Chip);
  REQUIRE(disabled->kind == detail::NodeKind::Chip);
  REQUIRE(action->IsFocusable());
  REQUIRE(selectable->IsFocusable());
  REQUIRE(disabled->IsFocusable());
  REQUIRE(action->measured_size.height == ChipStyle::Default().minimum_height);

  const DrawTextCommand* initial_selectable = FindText(initial, "Selectable");
  REQUIRE(initial_selectable != nullptr);
  REQUIRE(initial_selectable->style.foreground == ChipStyle::Default().label_style.foreground);
  const DrawTextCommand* initial_disabled = FindText(initial, "Disabled");
  REQUIRE(initial_disabled != nullptr);
  REQUIRE(initial_disabled->style.foreground == ChipStyle::Default().disabled.foreground);

  const Rect action_bounds = action->PresentationBounds();
  ClickAt(runtime, {action_bounds.x + action_bounds.width * 0.5F, action_bounds.y + action_bounds.height * 0.5F});
  REQUIRE(action_chip_clicks == 1);

  const std::uint64_t selectable_identity = selectable->identity;
  const Rect selectable_bounds = selectable->PresentationBounds();
  ClickAt(
      runtime,
      {
          selectable_bounds.x + selectable_bounds.width * 0.5F,
          selectable_bounds.y + selectable_bounds.height * 0.5F,
      }
  );
  const FlattenedScene& selected = runtime.BuildFrame();
  REQUIRE(selectable_chip_changes == 1);
  REQUIRE(chip_selected.Get());
  REQUIRE(runtime.RootNode()->children[1]->identity == selectable_identity);
  REQUIRE(FindRectWithColor(selected, *ChipStyle::Default().selected.background) != nullptr);
  const DrawTextCommand* selected_label = FindText(selected, "Selectable");
  REQUIRE(selected_label != nullptr);
  REQUIRE(selected_label->style.foreground == ChipStyle::Default().selected.foreground);

  disabled = runtime.RootNode()->children[2].get();
  const Rect disabled_bounds = disabled->PresentationBounds();
  ClickAt(
      runtime,
      {
          disabled_bounds.x + disabled_bounds.width * 0.5F,
          disabled_bounds.y + disabled_bounds.height * 0.5F,
      }
  );
  REQUIRE(disabled_chip_changes == 0);

  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab});
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Enter});
  REQUIRE(action_chip_clicks == 2);
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab});
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Space});
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Up, .key = Key::Space});
  REQUIRE(selectable_chip_changes == 2);
  REQUIRE(!chip_selected.Get());
}

TEST_CASE("TestMaterialChipGeometryAndColors") {
  TestPlatform platform;
  UiWindow runtime{MaterialChipApp, platform};
  runtime.SetWindowMetrics({.viewport = {260.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const ChipStyle style = ThemeDefinitionValue<ChipStyle>(MaterialThemeDefinition());
  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* row = root->children[0].get();
  REQUIRE(row->children.size() == 2);
  REQUIRE(row->children[0]->measured_size.height == style.minimum_height);
  REQUIRE(row->children[1]->measured_size.height == style.minimum_height);
  REQUIRE(MountedIndication(*row->children[1]) != nullptr);
  REQUIRE(*MountedIndication(*row->children[1]) == *style.selected_indication);
  REQUIRE(FindRectWithColor(scene, *style.selected.background) != nullptr);
  const DrawTextCommand* action = FindText(scene, "Action");
  const DrawTextCommand* selected = FindText(scene, "Selected");
  REQUIRE(action != nullptr);
  REQUIRE(selected != nullptr);
  REQUIRE(action->style.foreground == style.label_style.foreground);
  REQUIRE(selected->style.foreground == style.selected.foreground);
  const bool paints_outline = std::ranges::any_of(scene.Commands(), [&style](const PaintCommand& command) {
    const auto* border = std::get_if<DrawBorderCommand>(&command);
    return border != nullptr && border->color == style.normal.border->color &&
           style.normal.border->IsUniform() && border->style.width == style.normal.border->widths.top;
  });
  REQUIRE(paints_outline);
}

TEST_CASE("TestMaterialSelectableChipTransitionsBetweenPresentAndAbsentBorders") {
  TestPlatform platform;
  UiWindow runtime{MaterialSelectableChipApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 64.0F}});
  runtime.BuildFrame();

  const ChipStyle style = ThemeDefinitionValue<ChipStyle>(MaterialThemeDefinition());
  const auto* chip = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Chip);
  REQUIRE(chip != nullptr);
  REQUIRE(chip->resolved_surface.border == style.normal.border);

  const Rect bounds = chip->PresentationBounds();
  const Point pointer{bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F};
  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Move, 97, pointer});
  runtime.BuildFrame();
  ClickAt(runtime, pointer, 97);
  runtime.BuildFrame();
  REQUIRE(chip_selected.Get());
  platform.AdvanceTime(MaterialLightThemeSpec().motion.fast * 0.5);
  runtime.BuildFrame();
  chip = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Chip);
  REQUIRE(chip != nullptr);
  REQUIRE(chip->resolved_surface.border.has_value());
  REQUIRE(chip->resolved_surface.border->MaxWidth() < style.normal.border->MaxWidth());
  platform.AdvanceTime(MaterialLightThemeSpec().motion.fast);
  runtime.BuildFrame();
  chip = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Chip);
  REQUIRE(chip != nullptr);
  REQUIRE(chip->resolved_surface.border == style.selected.border);

  ClickAt(runtime, pointer, 97);
  runtime.BuildFrame();
  REQUIRE_FALSE(chip_selected.Get());
  platform.AdvanceTime(MaterialLightThemeSpec().motion.fast * 0.5);
  runtime.BuildFrame();
  chip = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Chip);
  REQUIRE(chip != nullptr);
  REQUIRE(chip->resolved_surface.border.has_value());
  REQUIRE(chip->resolved_surface.border->MaxWidth() < style.normal.border->MaxWidth());
  platform.AdvanceTime(MaterialLightThemeSpec().motion.fast);
  runtime.BuildFrame();
  chip = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Chip);
  REQUIRE(chip != nullptr);
  REQUIRE(chip->resolved_surface.border == style.normal.border);
}

TEST_CASE("TestHorizontalAndVerticalDividerGeometry") {
  TestPlatform platform;
  UiWindow runtime{DividerApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 40.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 2);
  const auto* horizontal = root->children[0].get();
  const auto* vertical = root->children[1].get();
  REQUIRE(horizontal->kind == detail::NodeKind::Divider);
  REQUIRE(vertical->kind == detail::NodeKind::Divider);
  REQUIRE(horizontal->measured_size == Size{120.0F, DividerStyle::Default().thickness});
  REQUIRE(horizontal->ContentBounds() == Rect{8.0F, 0.0F, 104.0F, DividerStyle::Default().thickness});
  REQUIRE(vertical->measured_size == Size{DividerStyle::Default().thickness, 24.0F});
  REQUIRE(vertical->layout_offset == Point{0.0F, 5.0F});

  const std::vector<DrawRectCommand> rectangles = DrawRectangles(scene);
  REQUIRE(rectangles.size() == 2);
  REQUIRE(rectangles[0].rect == Rect{8.0F, 0.0F, 104.0F, DividerStyle::Default().thickness});
  REQUIRE(BrushIsColor(rectangles[0].brush, DividerStyle::Default().color));
  REQUIRE(rectangles[1].rect == Rect{0.0F, 0.0F, DividerStyle::Default().thickness, 24.0F});
  REQUIRE(BrushIsColor(rectangles[1].brush, DividerStyle::Default().color));
}

TEST_CASE("SegmentedButton preserves layout and controlled interaction contracts") {
  segmented_button_changes = 0;
  disabled_segmented_button_changes = 0;
  rejected_segmented_button_changes = 0;

  TestPlatform platform;
  UiWindow runtime{SegmentedButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 240.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto label_center = [&](std::string_view label) {
    const auto bounds = FindPresentedTextRect(initial, label);
    REQUIRE(bounds.has_value());
    return Point{bounds->x + bounds->width * 0.5F, bounds->y + bounds->height * 0.5F};
  };

  SECTION("Layout and selected styling") {
    const auto* root = runtime.RootNode();
    REQUIRE(root != nullptr);
    REQUIRE(root->children.size() == 4);
    const auto* group_scope = root->children[0].get();
    REQUIRE(group_scope->children.size() == 1);
    const auto* disabled_scope = root->children[1].get();
    REQUIRE(disabled_scope->children.size() == 1);
    const auto* narrow_scope = root->children[3].get();
    REQUIRE(narrow_scope->children.size() == 1);
    const auto* group = group_scope->children[0].get();
    const auto* narrow_group = narrow_scope->children[0].get();
    REQUIRE(group->IsFocusable());
    REQUIRE(group->children.size() == 3);
    REQUIRE(group->children[0]->measured_size == group->children[1]->measured_size);
    REQUIRE(group->children[1]->measured_size == group->children[2]->measured_size);
    REQUIRE(group->children[0]->measured_size.height >= SegmentedButtonStyle::Default().minimum_height);
    const SegmentedButtonStyle style = SegmentedButtonStyle::Default();
    REQUIRE(group->properties.background == *style.track_background);
    REQUIRE(group->children[1]->layout_offset.x == style.track_padding.left + group->children[0]->measured_size.width);
    REQUIRE(FindRectWithColor(initial, style.selected_background) != nullptr);
    REQUIRE(group->children[0]->properties.background == style.background);
    REQUIRE(group->children[1]->properties.background == style.background);
    REQUIRE(disabled_scope->render_node.opacity == ThemeSpec::Default().interactions.disabled_opacity);
    REQUIRE(narrow_group->measured_size.width == 0.5F);
    REQUIRE(narrow_group->children.size() == 3);
    REQUIRE(narrow_group->children[1]->layout_offset.x >= narrow_group->children[0]->layout_offset.x);
    REQUIRE(narrow_group->children[2]->layout_offset.x >= narrow_group->children[1]->layout_offset.x);

    const DrawTextCommand* initial_day = FindText(initial, "Day");
    const DrawTextCommand* initial_week = FindText(initial, "Week");
    REQUIRE(initial_day != nullptr);
    REQUIRE(initial_week != nullptr);
    REQUIRE(initial_day->style.foreground == SegmentedButtonStyle::Default().selected_label);
    REQUIRE(initial_week->style.foreground == SegmentedButtonStyle::Default().label_style.foreground);
    for (const std::string_view label : {"Day", "Week", "Month", "One", "Two"}) {
      const DrawTextCommand* text = FindText(initial, label);
      REQUIRE(text != nullptr);
      REQUIRE(text->options.align == TextAlign::Center);
      REQUIRE(text->options.vertical_align == TextVerticalAlign::Center);
      REQUIRE(text->options.wrap == TextWrap::NoWrap);
    }
  }

  SECTION("Pointer cancellation leaves selection unchanged") {
    const Point pointer = label_center("Month");
    runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 120, pointer});
    runtime.HandlePointerEvent(PointerEvent{PointerEventType::Cancel, 120, pointer});
    REQUIRE(segmented_button_changes == 0);
    REQUIRE(segmented_button_selection.Get() == 0);
  }

  SECTION("Selecting the current item does not emit a change") {
    ClickAt(runtime, label_center("Day"));
    REQUIRE(segmented_button_changes == 0);
    REQUIRE(segmented_button_selection.Get() == 0);
  }

  SECTION("Programmatic selection animates without pointer input") {
    const auto fill = SegmentedButtonStyle::Default().selected_background;
    const auto start = FindPresentedRectWithColor(initial, fill);
    REQUIRE(start.has_value());
    segmented_button_selection = 1;
    REQUIRE(runtime.BuildCommit().next_frame_deadline == platform.current_time);
    platform.AdvanceTime(0.016);
    REQUIRE(runtime.BuildCommit().next_frame_deadline == platform.current_time);
    platform.AdvanceTime(0.080);
    const auto moved = FindPresentedRectWithColor(runtime.BuildFrame(), fill);
    REQUIRE(moved.has_value());
    REQUIRE(moved->x > start->x);
    platform.AdvanceTime(2.0);
    REQUIRE_FALSE(runtime.BuildCommit().next_frame_deadline.has_value());
  }

  SECTION("Accepted selection updates retained content") {
    const auto* week = FindMountedText(*runtime.RootNode(), "Week");
    REQUIRE(week != nullptr);
    const auto identity = week->identity;
    ClickAt(runtime, label_center("Week"));
    REQUIRE(segmented_button_changes == 1);
    REQUIRE(segmented_button_selection.Get() == 1);
    const auto& selected = runtime.BuildFrame();
    week = FindMountedText(*runtime.RootNode(), "Week");
    REQUIRE(week != nullptr);
    REQUIRE(week->identity == identity);
    REQUIRE(FindRectWithColor(selected, SegmentedButtonStyle::Default().selected_background) != nullptr);
    const auto* label = FindText(selected, "Week");
    REQUIRE(label != nullptr);
    REQUIRE(label->style.foreground == SegmentedButtonStyle::Default().selected_label);
    REQUIRE(label->options.align == TextAlign::Center);
  }

  SECTION("Keyboard navigation wraps selection") {
    ClickAt(runtime, label_center("Week"));
    runtime.BuildFrame();
    runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::ArrowRight});
    REQUIRE(segmented_button_changes == 2);
    REQUIRE(segmented_button_selection.Get() == 2);
    runtime.BuildFrame();
    runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::ArrowRight});
    REQUIRE(segmented_button_changes == 3);
    REQUIRE(segmented_button_selection.Get() == 0);
  }

  SECTION("Disabled items ignore pointer input") {
    ClickAt(runtime, label_center("Two"));
    REQUIRE(disabled_segmented_button_changes == 0);
  }

  SECTION("Rejected selection remains a proposal on subsequent clicks") {
    const Point pointer = label_center("Reject");
    ClickAt(runtime, pointer, 126);
    ClickAt(runtime, pointer, 127);
    REQUIRE(rejected_segmented_button_changes == 2);
  }
}

TEST_CASE("Reduced motion moves the segmented button indicator on the selection frame", "[reduced-motion]") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto spec = HuxerLightThemeSpec();
    spec.motion.reduced_motion = true;
    return HuxerTheme {spec, SegmentedButtonApp()};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 240.0F}});
  const auto fill = SegmentedButtonStyle::Default().selected_background;
  const auto start = FindPresentedRectWithColor(runtime.BuildFrame(), fill);
  REQUIRE(start);
  segmented_button_selection = 1;
  const auto selected = FindPresentedRectWithColor(runtime.BuildFrame(), fill);
  REQUIRE(selected);
  CHECK(selected->x == Catch::Approx(start->x + start->width));
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);
}

TEST_CASE("TestSegmentedButtonPreservesOnlyOuterAsymmetricCorners") {
  TestPlatform platform;
  UiWindow runtime{AsymmetricSegmentedButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 64.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* group = root->children[0]->children[0].get();
  REQUIRE(group->children.size() == 3);
  REQUIRE(group->properties.corner_radii == CornerRadii{16.0F, 4.0F, 12.0F, 8.0F});
  REQUIRE(group->children[0]->properties.corner_radii == CornerRadii{16.0F, 0.0F, 0.0F, 8.0F});
  REQUIRE(group->children[1]->properties.corner_radii == CornerRadii{});
  REQUIRE(group->children[2]->properties.corner_radii == CornerRadii{0.0F, 4.0F, 12.0F, 0.0F});
}

TEST_CASE("TestMaterialSegmentedButtonStyleAndValidation") {
  REQUIRE_THROWS_AS(
      SegmentedButton(std::vector<StringVariant>{}, 0),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      SegmentedButton(std::vector<StringVariant>{"One", "Two"}, 2),
      std::invalid_argument
  );

  TestPlatform platform;
  UiWindow runtime{MaterialSegmentedButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const SegmentedButtonStyle style = ThemeDefinitionValue<SegmentedButtonStyle>(MaterialThemeDefinition());
  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* row = root->children[0].get();
  REQUIRE(row->children.size() == 1);
  const auto* group_scope = row->children[0].get();
  REQUIRE(group_scope->children.size() == 1);
  const auto* group = group_scope->children[0].get();
  REQUIRE(group->children.size() == 3);
  REQUIRE(group->children[0]->measured_size.height == style.minimum_height);
  REQUIRE(SolidFillColor(group->children[1]->properties.background) != nullptr);
  REQUIRE(SolidFillColor(style.selected_background) != nullptr);
  REQUIRE(*SolidFillColor(group->children[1]->properties.background) == *SolidFillColor(style.selected_background));
  REQUIRE(MountedIndication(*group->children[1]) != nullptr);
  REQUIRE(*MountedIndication(*group->children[1]) == *style.selected_indication);
  REQUIRE(group->children[0]->properties.border == style.border);
  const DrawTextCommand* selected = FindText(scene, "Week");
  REQUIRE(selected != nullptr);
  REQUIRE(selected->style.foreground == style.selected_label);
  REQUIRE(selected->options.align == TextAlign::Center);
  REQUIRE(selected->options.vertical_align == TextVerticalAlign::Center);

  REQUIRE(style.indication.has_value());
  REQUIRE(style.indication->ripple.has_value());
  const RippleEffect& ripple_style = *style.indication->ripple;
  const Rect first_bounds = group->children[0]->PresentationBounds();
  const Point first_center{
      first_bounds.x + first_bounds.width * 0.5F,
      first_bounds.y + first_bounds.height * 0.5F,
  };
  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      121,
      first_center,
  });
  runtime.BuildFrame();
  REQUIRE(group->children[0]->interaction.pressed);
  REQUIRE_FALSE(group->interaction.pressed);
  platform.AdvanceTime(std::get<TweenSpec>(ripple_style.expansion).duration * 0.5);
  const FlattenedScene& pressed = runtime.BuildFrame();
  const DrawCircleCommand* ripple = nullptr;
  for (const PaintCommand& command : pressed.Commands()) {
    const auto* circle = std::get_if<DrawCircleCommand>(&command);
    if (circle && circle->color.alpha > 0.0F) {
      ripple = circle;
      break;
    }
  }
  REQUIRE(ripple != nullptr);
  REQUIRE(ripple->radius > 0.0F);
  REQUIRE(ripple->color == ripple_style.color);
  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Cancel,
      121,
      first_center,
  });
}

TEST_CASE("TestTabsSelectionOverflowAndKeyboard") {
  tabs_changes = 0;

  TestPlatform platform;
  UiWindow runtime{TabsApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->kind == detail::NodeKind::Layout);
  REQUIRE(root->children.size() == 1);
  const auto* tabs_scope = root->children[0].get();
  REQUIRE(tabs_scope->kind == detail::NodeKind::Scope);
  REQUIRE(tabs_scope->children.size() == 1);
  const auto* scroll = tabs_scope->children[0].get();
  REQUIRE(scroll->kind == detail::NodeKind::ScrollView);
  REQUIRE(scroll->measured_size.width == 260.0F);
  REQUIRE(scroll->children.size() == 1);
  const auto* tabs = scroll->children[0].get();
  REQUIRE(tabs->kind == detail::NodeKind::Layout);
  REQUIRE(tabs->IsFocusable());
  REQUIRE(tabs->children.size() == 4);
  REQUIRE(tabs->measured_size.width > scroll->measured_size.width);
  REQUIRE(tabs->children[0]->measured_size.height >= TabsStyle::Default().minimum_height);
  REQUIRE_FALSE(tabs->children[1]->interaction.enabled);

  const detail::MountedNode* selected = FindMountedText(*tabs, "Overview");
  const detail::MountedNode* unselected = FindMountedText(*tabs, "Activity");
  REQUIRE(selected != nullptr);
  REQUIRE(unselected != nullptr);
  REQUIRE(selected->properties.text_style.foreground == TabsStyle::Default().selected_label);
  REQUIRE(unselected->properties.text_style.foreground == TabsStyle::Default().label_style.foreground);

  const Rect disabled_bounds = tabs->children[1]->PresentationBounds();
  ClickAt(
      runtime,
      {
          disabled_bounds.x + disabled_bounds.width * 0.5F,
          disabled_bounds.y + disabled_bounds.height * 0.5F,
      }
  );
  REQUIRE(tabs_changes == 0);
  REQUIRE(tabs_selection.Get() == 0);

  const Rect activity_bounds = tabs->children[2]->PresentationBounds();
  ClickAt(
      runtime,
      {
          activity_bounds.x + 8.0F,
          activity_bounds.y + activity_bounds.height * 0.5F,
      }
  );
  REQUIRE(tabs_changes == 1);
  REQUIRE(tabs_selection.Get() == 2);

  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::ArrowRight});
  REQUIRE(tabs_changes == 2);
  REQUIRE(tabs_selection.Get() == 3);
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::ArrowRight});
  REQUIRE(tabs_changes == 3);
  REQUIRE(tabs_selection.Get() == 0);
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::End});
  REQUIRE(tabs_changes == 4);
  REQUIRE(tabs_selection.Get() == 3);
  runtime.BuildFrame();
  runtime.BuildFrame();

  scroll = runtime.RootNode()->children[0]->children[0].get();
  REQUIRE(scroll->scroll_state->offset_x > 0.0F);
}

TEST_CASE("Reduced motion places the tab indicator immediately and still reveals overflow", "[reduced-motion]") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto spec = MaterialLightThemeSpec();
    spec.motion.reduced_motion = true;
    tabs_selection = UseState<std::size_t>(0);
    return MaterialTheme {
      spec,
      Tabs({"One", "Longer", "Last"}, tabs_selection),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 64.0F}});
  runtime.BuildFrame();
  const auto indicator = ThemeDefinitionValue<TabsStyle>(MaterialThemeDefinition()).indicator;
  tabs_selection = 1;
  const auto selected = FindPresentedRectWithColor(runtime.BuildFrame(), indicator);
  REQUIRE(selected);
  CHECK(selected->width == Catch::Approx(60.0F));
  CHECK(selected->x == Catch::Approx(150.0F));
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);

  runtime.SetWindowMetrics({.viewport = {100.0F, 64.0F}});
  tabs_selection = 2;
  REQUIRE(runtime.BuildCommit().next_frame_deadline == platform.current_time);
  runtime.BuildFrame();
  const auto* scroll = FindMountedKind(*runtime.RootNode(), detail::NodeKind::ScrollView);
  REQUIRE(scroll != nullptr);
  CHECK(scroll->scroll_state->offset_x > 0.0F);
}

TEST_CASE("TestMaterialTabsStyleAndValidation") {
  REQUIRE_THROWS_AS(Tabs(std::vector<StringVariant>{}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(Tabs(std::vector<StringVariant>{"One", "Two"}, 2), std::invalid_argument);
  REQUIRE_THROWS_AS(Tabs(std::vector<TabItem>{TabItem("")}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(Tabs(std::vector<TabItem>{TabItem::IconOnly(ImageAsset{}, "Invalid")}, 0), std::invalid_argument);

  TestPlatform platform;
  UiWindow runtime{MaterialTabsApp, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const TabsStyle style = ThemeDefinitionValue<TabsStyle>(MaterialThemeDefinition());
  REQUIRE(style.expand_items);
  REQUIRE(style.indication.has_value());
  REQUIRE(style.indicator_sizing == TabIndicatorSizing::Content);
  REQUIRE(style.indicator_min_width == 24.0F);
  REQUIRE(style.divider_height == 1.0F);
  REQUIRE(FindText(scene, "Activity") == nullptr);

  const auto* theme_scope = runtime.RootNode();
  REQUIRE(theme_scope != nullptr);
  REQUIRE(theme_scope->children.size() == 1);
  const auto* tabs_scope = theme_scope->children[0].get();
  REQUIRE(tabs_scope->children.size() == 1);
  const auto* scroll = tabs_scope->children[0].get();
  REQUIRE(scroll->children.size() == 1);
  const auto* tabs = scroll->children[0].get();
  REQUIRE(tabs->children.size() == 3);
  REQUIRE(tabs->children[0]->measured_size.width == tabs->children[1]->measured_size.width);
  REQUIRE(tabs->children[1]->measured_size.width == tabs->children[2]->measured_size.width);
  REQUIRE(tabs->children[0]->measured_size.height >= style.minimum_height);
  REQUIRE(tabs->children[0]->image_properties.HasValue());
  REQUIRE(tabs->children[1]->image_properties.HasValue());
  REQUIRE(tabs->children[1]->properties.text_style.foreground == style.selected_label);
  REQUIRE_FALSE(tabs->children[1]->LayoutValueOr<detail::LabelContentMetrics>({}).show_label);

  const DrawRectCommand* indicator = nullptr;
  const DrawRectCommand* divider = nullptr;
  const std::vector<DrawRectCommand> rectangles = DrawRectangles(scene);
  for (const DrawRectCommand& rectangle : rectangles) {
    if (rectangle.brush == style.indicator && rectangle.rect.height == style.indicator_height) {
      indicator = &rectangle;
    }
    if (BrushIsColor(rectangle.brush, style.divider_color) && rectangle.rect.height == style.divider_height) {
      divider = &rectangle;
    }
  }
  REQUIRE(indicator != nullptr);
  REQUIRE(indicator->rect.width == style.indicator_min_width);
  REQUIRE(divider != nullptr);
  REQUIRE(divider->rect.width == tabs->measured_size.width);

  const TabsStyle huxer_style = TabsStyle::Default();
  REQUIRE(huxer_style.indicator_sizing == TabIndicatorSizing::Content);
  REQUIRE(huxer_style.divider_height == 1.0F);

  TestPlatform overflow_platform;
  UiWindow overflow{MaterialTabsApp, overflow_platform};
  overflow.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  const std::vector<DrawRectCommand> overflow_rectangles = DrawRectangles(overflow.BuildFrame());
  REQUIRE_FALSE(std::ranges::any_of(overflow_rectangles, [&style](const DrawRectCommand& rectangle) {
    return BrushIsColor(rectangle.brush, style.divider_color) && rectangle.rect.height == style.divider_height;
  }));
}

TEST_CASE("Button variants draw themed feedback and clear it when disabled during a press", "[button-variant]") {
  static bool material;
  static ThemeSpec spec;
  static ButtonVariant variant;
  static State<bool> enabled;
  static int clicks;
  material = GENERATE(false, true);
  const bool dark = GENERATE(false, true);
  variant = GENERATE(ButtonVariant::Filled, ButtonVariant::Tonal, ButtonVariant::Outlined, ButtonVariant::Text);
  CAPTURE(material, dark, variant);
  spec = material ? (dark ? MaterialDarkThemeSpec() : MaterialLightThemeSpec())
                  : (dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec());
  clicks = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    enabled = UseState(true);
    return Theme {
      material ? MaterialThemeDefinition(spec) : HuxerThemeDefinition(spec),
      Button("Action").Variant(variant).With(Enabled{enabled}).OnClick([] { ++clicks; }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 64.0F}});

  const bool filled = variant == ButtonVariant::Filled;
  const bool tonal = variant == ButtonVariant::Tonal;
  const bool outlined = variant == ButtonVariant::Outlined;
  const auto& colors = spec.colors;
  const Color material_label = tonal ? colors.on_secondary_container : colors.primary;
  const Color label = filled ? colors.on_primary : (material ? material_label : colors.on_primary_container);
  const auto& initial = runtime.BuildFrame();
  const auto* text = FindText(initial, "Action");
  REQUIRE(text);
  CHECK(text->style.foreground == label);
  CHECK((FindBorderWithColor(initial, colors.outline) != nullptr) == outlined);
  CHECK(DrawRectangles(initial).size() == (filled || tonal ? 1U : 0U));
  if (tonal) {
    CHECK(FindRectWithColor(initial, material ? colors.secondary_container : colors.primary_container));
  }

  const Point center{80.0F, 32.0F};
  runtime.HandlePointerEvent({PointerEventType::Move, 1, center});
  runtime.BuildFrame();
  platform.AdvanceTime(0.2);
  const auto& hovered = runtime.BuildFrame();
  const auto* button = FindMountedText(*runtime.RootNode(), "Action");
  REQUIRE(button);
  CHECK(button->resolved_surface.shadow.has_value() == (!material && filled));
  const auto* indication = MountedIndication(*button);
  REQUIRE(indication);
  REQUIRE(LayerFillColor(indication->hover));
  const Color hover = *LayerFillColor(indication->hover);
  CHECK(FindRectWithColor(hovered, hover));

  runtime.HandlePointerEvent({PointerEventType::Down, 1, center});
  runtime.BuildFrame();
  platform.AdvanceTime(0.1);
  const auto& pressed = runtime.BuildFrame();
  if (material) {
    Color ripple = label;
    ripple.alpha *= 0.12F;
    CHECK(std::ranges::any_of(pressed.Commands(), [&](const auto& command) {
      const auto* circle = std::get_if<DrawCircleCommand>(&command);
      return circle && circle->radius > 0.0F && circle->color == ripple;
    }));
  } else {
    REQUIRE(LayerFillColor(indication->press));
    CHECK(FindRectWithColor(pressed, *LayerFillColor(indication->press)));
  }

  enabled = false;
  const auto& disabled = runtime.BuildFrame();
  const auto* disabled_text = FindText(disabled, "Action");
  REQUIRE(disabled_text);
  Color disabled_label = colors.on_surface;
  disabled_label.alpha *= material ? 0.38F : spec.interactions.disabled_opacity;
  CHECK(disabled_text->style.foreground == disabled_label);
  CHECK_FALSE(FindRectWithColor(disabled, hover));
  CHECK(std::ranges::none_of(disabled.Commands(), [](const auto& command) {
    return std::holds_alternative<DrawCircleCommand>(command) || std::holds_alternative<DrawShadowCommand>(command);
  }));
  Color muted = colors.on_surface;
  muted.alpha *= material ? 0.12F : (dark ? 0.085F : 0.06F);
  CHECK((FindBorderWithColor(disabled, muted) != nullptr) == outlined);
  CHECK(DrawRectangles(disabled).size() == (filled || tonal ? 1U : 0U));
  if (filled || tonal) CHECK(FindRectWithColor(disabled, muted));
  runtime.HandlePointerEvent({PointerEventType::Up, 1, center});
  ClickAt(runtime, center);
  CHECK(clicks == 0);

  enabled = true;
  runtime.BuildFrame();
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab});
  CHECK(FindBorderWithColor(runtime.BuildFrame(), spec.interactions.focus_ring.color));
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Space});
  runtime.HandleKeyEvent({KeyEventType::Up, Key::Space});
  CHECK(clicks == 1);
}

TEST_CASE("Button variant selection precedes local modifiers and preserves copied declarations", "[button-variant]") {
  REQUIRE_THROWS_AS(Button("Invalid").Variant(static_cast<ButtonVariant>(-1)), std::invalid_argument);
  static int clicks;
  clicks = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    const auto base = Button(ControlIcon(), "Copy");
    const auto activate = [] { ++clicks; };
    const auto tint = Foreground(Color::Rgb(15, 125, 100));
    return MaterialTheme {
      Column {
        Button(base)
            .Variant(ButtonVariant::Outlined)
            .With(CornerRadius(5.0F), tint, Indication{})
            .OnClick(activate),
        Button(base)
            .With(CornerRadius(5.0F), tint, Indication{})
            .OnClick(activate)
            .Key("copy")
            .Variant(ButtonVariant::Outlined),
        Button(base).Variant(ButtonVariant::Text).Variant(ButtonVariant::Filled),
        base,
      },
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 240.0F}});
  const auto& scene = runtime.BuildFrame();
  const auto* column = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Layout);
  REQUIRE(column);
  REQUIRE(column->ChildCount() == 4);
  const auto colors = MaterialLightThemeSpec().colors;
  CHECK(column->children[0]->measured_size == column->children[1]->measured_size);
  for (const auto index : {0U, 1U}) {
    const auto& node = *column->children[index];
    CHECK(node.resolved_surface.corner_radii == CornerRadii{5.0F});
    CHECK(node.resolved_surface.border == Border{colors.outline});
    REQUIRE(MountedIndication(node));
    CHECK(*MountedIndication(node) == Indication{});
    InvokeClick(node);
  }
  CHECK(clicks == 2);
  const auto* label = FindText(scene, "Copy");
  REQUIRE(label);
  CHECK(label->style.foreground == Color::Rgb(15, 125, 100));
  CHECK(FindPresentedRectWithColor(scene, label->style.foreground));
  for (const auto index : {2U, 3U}) {
    const auto& node = *column->children[index];
    CHECK_FALSE(node.properties.border);
    CHECK(node.properties.background == VisualFill{colors.primary});
    REQUIRE(MountedIndication(node));
    CHECK(MountedIndication(node)->ripple);
  }
}

TEST_CASE("Button centers its icon and label as one accessible action") {
  REQUIRE_THROWS_AS(Button(ImageAsset{}, "Save"), std::invalid_argument);
  REQUIRE_THROWS_AS(Button(ControlIcon(), " \t"), std::invalid_argument);
  static int clicks;
  clicks = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto style = ButtonStyle::Default();
    style.icon_size = 24.0F;
    style.icon_spacing = 6.0F;
    style.padding = {};
    return Theme {
      ThemeDefinition{}.Set(style),
      Column {
        Button(ControlIcon(), "Save").OnClick([] { ++clicks; }).With(Frame{.width = 140.0F}),
        Button(ControlIcon(), "Close").With(Enabled(false)).OnClick([] { ++clicks; }),
        Button(ControlIcon(), "Narrow").With(Frame{.width = 18.0F}),
      },
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 160.0F}});
  const auto& scene = runtime.BuildFrame();
  const auto* button = FindMountedText(*runtime.RootNode(), "Save");
  REQUIRE(button != nullptr);
  REQUIRE(button->IsFocusable());
  REQUIRE(MountedIndication(*button) != nullptr);
  const auto label = FindPresentedTextRect(scene, "Save");
  const auto* text = FindText(scene, "Save");
  REQUIRE(label);
  REQUIRE(text != nullptr);
  const auto icon = FindPresentedRectWithColor(scene, text->style.foreground);
  REQUIRE(icon);
  // ControlIcon's path is inset by one unit on each side of its 12-unit view box.
  REQUIRE(icon->width == Catch::Approx(20.0F));
  REQUIRE(label->x == Catch::Approx(icon->x + icon->width + 2.0F + 6.0F));
  REQUIRE(icon->x - 2.0F == Catch::Approx(140.0F - label->x - label->width));
  REQUIRE(FindText(scene, "Narrow") == nullptr);
  const auto* disabled = FindText(scene, "Close");
  REQUIRE(disabled != nullptr);
  REQUIRE(disabled->style.foreground == ButtonStyle::Default().disabled.foreground);
  REQUIRE(FindPresentedRectWithColor(scene, disabled->style.foreground));
  const auto frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Button, "Save") != nullptr);
  REQUIRE_FALSE(HasSemanticRole(*frame, SemanticRole::Image));
  ClickAt(runtime, {icon->x, icon->y});
  ClickAt(runtime, {label->x, label->y});
  const auto* close = FindSemanticNode(*frame, SemanticRole::Button, "Close");
  REQUIRE(close != nullptr);
  ClickAt(runtime, {close->bounds.x + 1.0F, close->bounds.y + 1.0F});
  REQUIRE(clicks == 2);
}

TEST_CASE("TestChipAndSegmentedButtonIconContent") {
  REQUIRE_THROWS_AS(Chip(ImageAsset{}, "Invalid"), std::invalid_argument);
  REQUIRE_THROWS_AS(
      SegmentedButton(
          std::vector<SegmentedButtonItem>{
              SegmentedButtonItem::IconOnly(ControlIcon(), ""),
          },
          0
      ),
      std::invalid_argument
  );

  TestPlatform platform;
  UiWindow runtime{MaterialIconControlsApp, platform};
  runtime.SetWindowMetrics({.viewport = {420.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* row = root->children[0].get();
  REQUIRE(row->children.size() == 2);
  const auto* chip = row->children[0].get();
  const auto* segments_scope = row->children[1].get();
  REQUIRE(segments_scope->children.size() == 1);
  const auto* segments = segments_scope->children[0].get();
  REQUIRE(chip->kind == detail::NodeKind::Chip);
  REQUIRE(chip->image_properties.HasValue());
  REQUIRE(segments->children.size() == 2);
  REQUIRE(segments->children[0]->image_properties.HasValue());
  REQUIRE(segments->children[1]->image_properties.HasValue());

  const ChipStyle chip_style = ThemeDefinitionValue<ChipStyle>(MaterialThemeDefinition());
  const detail::LabelContentMetrics chip_content = chip->LayoutValueOr<detail::LabelContentMetrics>({});
  REQUIRE(chip_content.icon_size == Size{chip_style.icon_size, chip_style.icon_size});
  REQUIRE(chip_content.icon_spacing == chip_style.icon_spacing);
  REQUIRE(chip_content.show_label);

  const SegmentedButtonStyle segmented_style =
      ThemeDefinitionValue<SegmentedButtonStyle>(MaterialThemeDefinition());
  const detail::LabelContentMetrics mixed_content =
      segments->children[0]->LayoutValueOr<detail::LabelContentMetrics>({});
  const detail::LabelContentMetrics icon_only_content =
      segments->children[1]->LayoutValueOr<detail::LabelContentMetrics>({});
  REQUIRE(mixed_content.icon_size == Size{segmented_style.icon_size, segmented_style.icon_size});
  REQUIRE(mixed_content.icon_spacing == segmented_style.icon_spacing);
  REQUIRE(mixed_content.show_label);
  REQUIRE_FALSE(icon_only_content.show_label);
  REQUIRE(FindText(scene, "With icon") != nullptr);
  const DrawTextCommand* mixed = FindText(scene, "Mixed");
  REQUIRE(mixed != nullptr);
  REQUIRE(mixed->options.align == TextAlign::Leading);
  REQUIRE(mixed->options.vertical_align == TextVerticalAlign::Center);
  REQUIRE(mixed->options.wrap == TextWrap::NoWrap);
  const Rect mixed_bounds = segments->children[0]->ContentBounds();
  const float leading_space =
      mixed->rect.x - mixed_content.icon_size.width - mixed_content.icon_spacing - mixed_bounds.x;
  const float trailing_space = mixed_bounds.x + mixed_bounds.width - mixed->rect.x - mixed->rect.width;
  REQUIRE(leading_space > 0.0F);
  REQUIRE(leading_space == Catch::Approx(trailing_space));
  REQUIRE(FindText(scene, "Icon only") == nullptr);
  REQUIRE(FindPresentedRectWithColor(scene, segmented_style.selected_label).has_value());
}

TEST_CASE("TestIconButtonGeometryInteractionAndValidation") {
  REQUIRE_THROWS_AS(IconButton(ImageAsset{}, "Invalid"), std::invalid_argument);
  REQUIRE_THROWS_AS(IconButton(ControlIcon(), " \t"), std::invalid_argument);
  icon_button_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{MaterialIconButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* row = root->children[0].get();
  REQUIRE(row->children.size() == 2);
  const auto* active = row->children[0].get();
  const auto* disabled = row->children[1].get();
  REQUIRE(active->kind == detail::NodeKind::IconButton);
  REQUIRE(disabled->kind == detail::NodeKind::IconButton);
  REQUIRE(active->IsFocusable());
  REQUIRE(active->measured_size == Size{48.0F, 48.0F});
  REQUIRE(disabled->measured_size == Size{48.0F, 48.0F});
  REQUIRE(MountedIndication(*active) != nullptr);
  REQUIRE(MountedIndication(*active)->geometry.layer_size == Size{40.0F, 40.0F});
  REQUIRE(MountedIndication(*active)->geometry.clip_corner_radii == CornerRadii{20.0F});
  const detail::LabelContentMetrics content = active->LayoutValueOr<detail::LabelContentMetrics>({});
  REQUIRE(content.icon_size == Size{24.0F, 24.0F});
  REQUIRE_FALSE(content.show_label);
  REQUIRE(FindText(scene, "Play") == nullptr);
  REQUIRE(FindText(scene, "Disabled play") == nullptr);

  const IconButtonStyle style = ThemeDefinitionValue<IconButtonStyle>(MaterialThemeDefinition());
  REQUIRE(FindPresentedRectWithColor(scene, *style.normal.foreground).has_value());
  REQUIRE(FindPresentedRectWithColor(scene, *style.disabled.foreground).has_value());

  const Rect active_bounds = active->PresentationBounds();
  ClickAt(runtime, {active_bounds.x + active_bounds.width * 0.5F, active_bounds.y + active_bounds.height * 0.5F});
  REQUIRE(icon_button_clicks == 1);
  const Rect disabled_bounds = disabled->PresentationBounds();
  ClickAt(
      runtime,
      {disabled_bounds.x + disabled_bounds.width * 0.5F, disabled_bounds.y + disabled_bounds.height * 0.5F}
  );
  REQUIRE(icon_button_clicks == 1);

  TestPlatform huxer_platform;
  UiWindow huxer_runtime{HuxerIconButtonApp, huxer_platform};
  huxer_runtime.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  huxer_runtime.BuildFrame();
  const auto* huxer_root = huxer_runtime.RootNode();
  REQUIRE(huxer_root != nullptr);
  REQUIRE(huxer_root->children.size() == 1);
  const auto* huxer = huxer_root->children[0].get();
  REQUIRE(huxer->kind == detail::NodeKind::IconButton);
  REQUIRE(huxer->measured_size == Size{38.0F, 38.0F});
  REQUIRE(MountedIndication(*huxer) != nullptr);
  REQUIRE(MountedIndication(*huxer)->geometry.layer_size == Size{36.0F, 36.0F});
  REQUIRE(MountedIndication(*huxer)->geometry.clip_corner_radii == CornerRadii{18.0F});
  REQUIRE(huxer->properties.corner_radii == CornerRadii{19.0F});
  const detail::LabelContentMetrics huxer_content = huxer->LayoutValueOr<detail::LabelContentMetrics>({});
  REQUIRE(huxer_content.icon_size == Size{20.0F, 20.0F});
}

TEST_CASE("TestDisabledRadioButtonDoesNotSelect") {
  radio_changes = 0;
  TestPlatform platform;
  UiWindow runtime{DisabledRadioButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  runtime.BuildFrame();
  const auto* radio = runtime.RootNode();
  REQUIRE(radio != nullptr);
  REQUIRE(radio->kind == huxerui::detail::NodeKind::RadioButton);
  const Rect bounds = radio->PresentationBounds();
  ClickAt(runtime, {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F});
  REQUIRE(radio_changes == 0);
}

} // namespace huxerui::test
