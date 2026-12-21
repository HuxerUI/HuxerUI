#include "runtime_test_support.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace huxerui::test {

namespace {

struct Suggestion {
  std::string text;
  bool enabled = true;

  bool operator==(const Suggestion&) const = default;
};

State<TextEditingValue> combo_box_value;
State<std::vector<Suggestion>> combo_box_suggestions;
State<bool> combo_box_visible;
State<TextEditingValue> observable_combo_box_value;
State<bool> observable_combo_box_enabled;
State<bool> observable_combo_box_visible;
std::vector<TextEditingValue> combo_box_changes;
std::vector<std::pair<std::size_t, TextEditingValue>> combo_box_selections;
std::vector<bool> combo_box_expansion_changes;
std::vector<std::string> combo_box_event_order;
int combo_box_submissions = 0;
int invalid_combo_box_style_case = 0;

View ComboBoxApp() {
  combo_box_value = UseState(TextEditingValue::FromText(""));
  combo_box_suggestions = UseState(std::vector<Suggestion>{{"Alpha"}, {"Beta", false}, {"Gamma"}});
  return Stack {
    ComboBox(
        combo_box_value, combo_box_suggestions.Get(), [](const Suggestion& suggestion) { return suggestion.text; },
        [](const Suggestion& suggestion) {
          return Text(suggestion.text).Key(suggestion.text).With(Enabled{suggestion.enabled});
        }
    )
        .Label("Language")
        .Placeholder("Search")
        .OnChanged([](const TextEditingValue& value) {
          combo_box_changes.push_back(value);
          combo_box_value = value;
        })
        .OnSelected([](std::size_t index, const TextEditingValue& value) {
          combo_box_selections.emplace_back(index, value);
          combo_box_value = value;
        })
        .OnSubmitted([] { ++combo_box_submissions; })
        .With(Frame{.width = 220.0F}),
  };
}

View EmptyComboBoxApp() {
  return ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{})
      .Label("Language")
      .EmptyContent([] { return Text("No suggestions").With(Padding{8.0F}); })
      .With(Frame{.width = 220.0F});
}

View EmptyComboBoxWithoutContentApp() {
  return ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{})
      .Label("Language")
      .With(Frame{.width = 220.0F});
}

View ConditionalComboBoxApp() {
  combo_box_visible = UseState(true);
  if (!combo_box_visible.Get()) {
    return Text("Replacement");
  }
  return ComboBox(TextEditingValue::FromText(""), {"Alpha", "Beta"}).Label("Language");
}

VectorAsset ComboBoxTrailingIcon() {
  static const VectorAsset icon = VectorAsset::Create({12.0F, 8.0F}, [](VectorBuilder& builder) {
    Path path;
    path.MoveTo({1.0F, 1.0F}).LineTo({11.0F, 1.0F}).LineTo({6.0F, 7.0F}).Close();
    builder.FillPath(std::move(path), Color::Black());
  });
  return icon;
}

View DefaultComboBoxIconApp() {
  return ComboBox(TextEditingValue::FromText(""), {"Alpha"}).With(Frame{.width = 220.0F});
}

View CustomComboBoxIconApp() {
  return ComboBox(TextEditingValue::FromText(""), {"Alpha"})
      .TrailingIcon(ComboBoxTrailingIcon())
      .With(Frame{.width = 220.0F});
}

View ObservableComboBoxApp() {
  observable_combo_box_value = UseState(TextEditingValue::FromText(""));
  observable_combo_box_enabled = UseState(true);
  return ComboBox(observable_combo_box_value, {"Alpha", "Beta"})
      .OnChanged([](const TextEditingValue& value) { observable_combo_box_value = value; })
      .OnSelected([](std::size_t, const TextEditingValue& value) {
        combo_box_event_order.push_back("selected");
        observable_combo_box_value = value;
      })
      .OnSubmitted([] { combo_box_event_order.push_back("submitted"); })
      .OnExpandedChanged([](bool expanded) {
        combo_box_expansion_changes.push_back(expanded);
        combo_box_event_order.push_back(expanded ? "expanded" : "collapsed");
      })
      .With(Frame{.width = 220.0F}, Enabled{observable_combo_box_enabled.Get()});
}

View ObservableConditionalComboBoxApp() {
  observable_combo_box_visible = UseState(true);
  if (!observable_combo_box_visible.Get()) {
    return Text("Replacement");
  }
  return ComboBox(TextEditingValue::FromText(""), {"Alpha"})
      .OnExpandedChanged([](bool expanded) { combo_box_expansion_changes.push_back(expanded); })
      .With(Frame{.width = 220.0F});
}

View EmptySuggestionViewApp() {
  return ComboBox(
      TextEditingValue::FromText(""), std::vector<std::string>{"Alpha"}, [](const std::string& value) { return value; },
      [](const std::string&) { return View{}; }
  );
}

View InteractiveSuggestionViewApp() {
  return ComboBox(
      TextEditingValue::FromText(""), std::vector<std::string>{"Alpha"}, [](const std::string& value) { return value; },
      [](const std::string& value) { return Button(value); }
  );
}

View InteractiveEmptyContentApp() {
  return ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{})
      .EmptyContent([] { return Button("Retry"); });
}

View InvalidComboBoxStyleApp() {
  ComboBoxStyle style = ComboBoxStyle::Default();
  if (invalid_combo_box_style_case == 0) {
    style.item_padding.left = -1.0F;
  } else if (invalid_combo_box_style_case == 1) {
    style.maximum_popup_height = 0.0F;
  } else if (invalid_combo_box_style_case == 2) {
    style.popup_surface.shadow->blur_radius = -1.0F;
  } else {
    style.item_corner_radii.bottom_right = -1.0F;
  }
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    ComboBox(TextEditingValue::FromText(""), {"Alpha"}),
  };
}

const SemanticNode& FindRole(const SemanticFrame& frame, SemanticRole role) {
  const auto found = std::ranges::find(frame.nodes, role, &SemanticNode::role);
  REQUIRE(found != frame.nodes.end());
  return *found;
}

const SemanticNode& FindNode(const SemanticFrame& frame, SemanticNodeId id) {
  const auto found = std::ranges::find(frame.nodes, id, &SemanticNode::id);
  REQUIRE(found != frame.nodes.end());
  return *found;
}

const SemanticNode& ListItemAt(const SemanticFrame& frame, const SemanticNode& list, std::size_t index) {
  REQUIRE(index < list.children.size());
  const SemanticNode& item = FindNode(frame, list.children[index]);
  REQUIRE(item.role == SemanticRole::ListItem);
  return item;
}

void FocusComboBox(UiWindow& runtime) {
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  const Rect bounds = FindRole(*frame, SemanticRole::ComboBox).bounds;
  ClickAt(runtime, {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F});
  runtime.BuildCommit();
  runtime.BuildCommit();
}

} // namespace

TEST_CASE("ComboBoxValidatesItsEditingAndFactoryContracts") {
  TextEditingValue invalid = TextEditingValue::FromText("value");
  invalid.selection.active = 99;
  REQUIRE_THROWS_AS(ComboBox(invalid, std::vector<std::string>{"value"}), std::invalid_argument);

  TextInputConfiguration configuration;
  configuration.multiline = true;
  REQUIRE_THROWS_AS(
      std::move(ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{"value"}))
          .InputConfiguration(configuration),
      std::invalid_argument
  );
  configuration.multiline = false;
  configuration.read_only = true;
  REQUIRE_THROWS_AS(
      std::move(ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{"value"}))
          .InputConfiguration(configuration),
      std::invalid_argument
  );
  configuration.read_only = false;
  configuration.secure = true;
  REQUIRE_THROWS_AS(
      std::move(ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{"value"}))
          .InputConfiguration(configuration),
      std::invalid_argument
  );
  configuration.secure = false;
  configuration.action = TextInputAction::Newline;
  REQUIRE_THROWS_AS(
      std::move(ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{"value"}))
          .InputConfiguration(configuration),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      std::move(ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{"value"}))
          .EmptyContent(std::function<View()>{}),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      std::move(ComboBox(TextEditingValue::FromText(""), std::vector<std::string>{"value"}))
          .TrailingIcon(VectorAsset{}),
      std::invalid_argument
  );
}

TEST_CASE("ComboBoxRejectsEmptyOrIndependentlyInteractivePopupContent") {
  for (const auto app : {EmptySuggestionViewApp, InteractiveSuggestionViewApp, InteractiveEmptyContentApp}) {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{app, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
    const Rect field = FindRole(*frame, SemanticRole::ComboBox).bounds;
    ClickAt(runtime, {field.x + field.width * 0.5F, field.y + field.height * 0.5F});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
  }
}

TEST_CASE("ComboBoxProvidesHuxerAndMaterialPopupStyles") {
  const ThemeSpec huxer_light_spec = HuxerLightThemeSpec();
  const ThemeSpec huxer_dark_spec = HuxerDarkThemeSpec();
  const ComboBoxStyle huxer_light = detail::DefaultComboBoxStyle(huxer_light_spec);
  const ComboBoxStyle huxer_dark = detail::DefaultComboBoxStyle(huxer_dark_spec);
  const ThemeSpec material_light_spec = MaterialLightThemeSpec();
  const ThemeSpec material_dark_spec = MaterialDarkThemeSpec();
  const ComboBoxStyle material_light = ThemeDefinitionValue<ComboBoxStyle>(MaterialThemeDefinition());
  const ComboBoxStyle material_dark = ThemeDefinitionValue<ComboBoxStyle>(MaterialDarkThemeDefinition());

  REQUIRE(huxer_light.popup_surface.backdrop.has_value());
  REQUIRE(huxer_light.foreground == huxer_light_spec.colors.on_surface);
  REQUIRE(huxer_dark.foreground == huxer_dark_spec.colors.on_surface);
  REQUIRE(huxer_light.item_indication.has_value());
  REQUIRE(material_light.popup_surface.background == material_light_spec.colors.surface_container);
  REQUIRE(material_dark.foreground == material_dark_spec.colors.on_surface);
  REQUIRE(material_light.item_indication.has_value());
}

TEST_CASE("ComboBoxUsesItsDefaultOrDeclaredTrailingIcon") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow default_icon{DefaultComboBoxIconApp, platform};
  default_icon.SetWindowMetrics({.viewport = {260.0F, 100.0F}});
  const FlattenedScene& default_scene = default_icon.BuildFrame();

  TestPlatform custom_icon_platform{platform.platform_resources};
  UiWindow custom_icon{CustomComboBoxIconApp, custom_icon_platform};
  custom_icon.SetWindowMetrics({.viewport = {260.0F, 100.0F}});
  const FlattenedScene& custom_scene = custom_icon.BuildFrame();
  const Color tint = TextFieldStyle::Default().trailing_icon;

  REQUIRE(std::ranges::any_of(default_scene.Commands(), [tint](const PaintCommand& command) {
    const auto* path = std::get_if<StrokePathCommand>(&command);
    return path && BrushIsColor(path->brush, tint);
  }));
  REQUIRE(std::ranges::any_of(custom_scene.Commands(), [tint](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path && BrushIsColor(path->brush, tint);
  }));
}

TEST_CASE("ComboBoxRejectsInvalidThemeGeometry") {
  for (invalid_combo_box_style_case = 0; invalid_combo_box_style_case < 4; ++invalid_combo_box_style_case) {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{InvalidComboBoxStyleApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
  }
}

TEST_CASE("ComboBoxReusesControlledTextEditingAndPublishesEditableSemantics") {
  combo_box_changes.clear();
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});

  FocusComboBox(runtime);
  const std::shared_ptr<const SemanticFrame> expanded = runtime.LastCommit().semantic_frame;
  const SemanticNode& field = FindRole(*expanded, SemanticRole::ComboBox);
  REQUIRE(field.label == "Language");
  REQUIRE(field.placeholder == "Search");
  REQUIRE(field.read_only == false);
  REQUIRE(field.expanded == true);
  REQUIRE((field.actions & SemanticActionMask(SemanticActionKind::SetText)) != 0);
  REQUIRE((field.actions & SemanticActionMask(SemanticActionKind::SetSelection)) != 0);
  REQUIRE((field.actions & SemanticActionMask(SemanticActionKind::Collapse)) != 0);

  TextInputCommand insert;
  insert.kind = TextInputCommandKind::CommitText;
  insert.text = "a";
  REQUIRE(runtime.HandleTextInputCommands({1, {insert}}).result_code == TextInputResultCode::Ok);
  REQUIRE(combo_box_changes.size() == 1);
  REQUIRE(combo_box_changes.back().text == "a");

  const SemanticNode& updated = FindRole(*runtime.BuildCommit().semantic_frame, SemanticRole::ComboBox);
  REQUIRE(updated.value == "a");
  REQUIRE(updated.expanded == true);
}

TEST_CASE("ComboBoxKeyboardNavigationSkipsDisabledSuggestionsAndProposesSelection") {
  combo_box_changes.clear();
  combo_box_selections.clear();
  combo_box_submissions = 0;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown, .modifiers = {.shift = true}});
  const std::shared_ptr<const SemanticFrame> unchanged = runtime.BuildCommit().semantic_frame;
  const SemanticNode& unchanged_list = FindRole(*unchanged, SemanticRole::List);
  REQUIRE(std::ranges::none_of(unchanged_list.children, [&unchanged](SemanticNodeId id) {
    return FindNode(*unchanged, id).selected.value_or(false);
  }));

  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown});
  runtime.BuildCommit();
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown});
  const std::shared_ptr<const SemanticFrame> moved = runtime.BuildCommit().semantic_frame;
  const SemanticNode& list = FindRole(*moved, SemanticRole::List);
  REQUIRE(ListItemAt(*moved, list, 0).selected == false);
  REQUIRE_FALSE(ListItemAt(*moved, list, 1).enabled);
  REQUIRE(ListItemAt(*moved, list, 2).selected == true);
  SettlePresentation(platform, runtime);
  const auto style = ComboBoxStyle::Default();
  const auto* highlight = FindRectWithColor(runtime.BuildFrame(), style.active_item_background);
  REQUIRE(highlight != nullptr);
  REQUIRE(highlight->corner_radii == style.item_corner_radii);

  REQUIRE_FALSE(runtime.HandleKeyEvent({
      .type = KeyEventType::Down,
      .key = Key::Enter,
      .modifiers = {.alt = true},
  }));
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter, .repeat = true}));
  REQUIRE(combo_box_selections.empty());
  REQUIRE(combo_box_submissions == 0);

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter}));
  REQUIRE(combo_box_selections.size() == 1);
  REQUIRE(combo_box_selections.back().first == 2);
  REQUIRE(combo_box_selections.back().second == TextEditingValue::FromText("Gamma"));
  REQUIRE(combo_box_changes.empty());

  const SemanticNode& collapsed = FindRole(*runtime.BuildCommit().semantic_frame, SemanticRole::ComboBox);
  REQUIRE(collapsed.value == "Gamma");
  REQUIRE(collapsed.expanded == false);
  REQUIRE(collapsed.focused);
}

TEST_CASE("ComboBoxPreservesSuggestionKeysAcrossReordering") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  const std::shared_ptr<const SemanticFrame> initial = runtime.LastCommit().semantic_frame;
  const SemanticNode& initial_list = FindRole(*initial, SemanticRole::List);
  const SemanticNodeId alpha_id = ListItemAt(*initial, initial_list, 0).id;

  combo_box_suggestions = std::vector<Suggestion>{{"Gamma"}, {"Alpha"}, {"Beta", false}};
  runtime.BuildCommit();
  const std::shared_ptr<const SemanticFrame> reordered = runtime.BuildCommit().semantic_frame;
  const SemanticNode& reordered_list = FindRole(*reordered, SemanticRole::List);
  const SemanticNode& alpha = ListItemAt(*reordered, reordered_list, 1);
  REQUIRE(alpha.label == "Alpha");
  REQUIRE(alpha.id == alpha_id);
}

TEST_CASE("ComboBoxPointerSelectionUsesTheSameControlledProposal") {
  combo_box_changes.clear();
  combo_box_selections.clear();
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  const std::shared_ptr<const SemanticFrame> expanded = runtime.LastCommit().semantic_frame;
  const SemanticNode& list = FindRole(*expanded, SemanticRole::List);
  const Rect item = ListItemAt(*expanded, list, 2).bounds;
  const Point position{item.x + item.width * 0.5F, item.y + item.height * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 913, position});
  REQUIRE(FindRole(*runtime.BuildCommit().semantic_frame, SemanticRole::ComboBox).focused);
  runtime.HandlePointerEvent({PointerEventType::Up, 913, position});

  REQUIRE(combo_box_selections.size() == 1);
  REQUIRE(combo_box_selections.back().first == 2);
  REQUIRE(combo_box_selections.back().second == TextEditingValue::FromText("Gamma"));
  REQUIRE(combo_box_changes.empty());
  REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
}

TEST_CASE("ComboBoxOutsidePressDismissesAndReleasesFieldFocus") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  ClickAt(runtime, {319.0F, 1.0F});
  const std::shared_ptr<const SemanticFrame> dismissed = runtime.BuildCommit().semantic_frame;
  REQUIRE_FALSE(FindRole(*dismissed, SemanticRole::ComboBox).focused);
  REQUIRE_FALSE(HasSemanticRole(*dismissed, SemanticRole::List));
}

TEST_CASE("ComboBoxPreservesImeCompositionBeforeSuggestionNavigation") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  TextInputCommand begin;
  begin.kind = TextInputCommandKind::BeginComposition;
  begin.target = TextRange{0, 0};
  TextInputCommand update;
  update.kind = TextInputCommandKind::UpdateComposition;
  update.text = "a";
  update.selection_after = TextSelection{1, 1};
  REQUIRE(runtime.HandleTextInputCommands({1, {begin, update}}).result_code == TextInputResultCode::Ok);
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown});

  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  const SemanticNode& list = FindRole(*frame, SemanticRole::List);
  REQUIRE(std::ranges::none_of(list.children, [&frame](SemanticNodeId id) {
    return FindNode(*frame, id).selected.value_or(false);
  }));
}

TEST_CASE("ComboBoxSubmitsWithoutAnActiveSuggestionAndDismissesExplicitly") {
  combo_box_submissions = 0;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter}));
  REQUIRE(combo_box_submissions == 1);
  REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown}));
  runtime.BuildCommit();
  REQUIRE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
  REQUIRE_FALSE(runtime.HandleKeyEvent({
      .type = KeyEventType::Down,
      .key = Key::Escape,
      .modifiers = {.alt = true},
  }));
  REQUIRE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape}));
  REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
}

TEST_CASE("ComboBoxExpansionEventsFollowKeyboardSelectionAndSubmission") {
  combo_box_expansion_changes.clear();
  combo_box_event_order.clear();
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ObservableComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});

  FocusComboBox(runtime);
  runtime.BuildCommit();
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true});

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape}));
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false});

  TextInputCommand edit;
  edit.kind = TextInputCommandKind::CommitText;
  edit.text = "a";
  REQUIRE(runtime.HandleTextInputCommands({1, {edit}}).result_code == TextInputResultCode::Ok);
  runtime.BuildCommit();
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown}));
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter}));
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false, true, false});
  REQUIRE(combo_box_event_order ==
          std::vector<std::string>{"expanded", "collapsed", "expanded", "collapsed", "selected"});

  const SemanticNodeId field = FindRole(*runtime.BuildCommit().semantic_frame, SemanticRole::ComboBox).id;
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      field, {SemanticActionKind::Expand, std::monostate{}}
  ));
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter}));
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false, true, false, true, false});
  REQUIRE(combo_box_event_order.back() == "submitted");
  REQUIRE(combo_box_event_order[combo_box_event_order.size() - 2] == "collapsed");
}

TEST_CASE("ComboBoxReopensOnClickAfterEscapeWithoutLosingFocus") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape}));
  combo_box_suggestions = std::vector<Suggestion>{{"Updated"}};
  const auto collapsed = runtime.BuildCommit().semantic_frame;
  const auto& field = FindRole(*collapsed, SemanticRole::ComboBox);
  REQUIRE(field.focused);
  REQUIRE(field.expanded == false);
  REQUIRE_FALSE(HasSemanticRole(*collapsed, SemanticRole::List));
  SettlePresentation(platform, runtime);

  const Point position{field.bounds.x + field.bounds.width * 0.5F, field.bounds.y + field.bounds.height * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 37, position});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 37, position});
  REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));

  ClickAt(runtime, position, 38);
  const auto reopened = runtime.BuildCommit().semantic_frame;
  REQUIRE(FindRole(*reopened, SemanticRole::ComboBox).focused);
  REQUIRE(FindRole(*reopened, SemanticRole::ComboBox).expanded == true);
  REQUIRE(ListItemAt(*reopened, FindRole(*reopened, SemanticRole::List), 0).label == "Updated");
}

TEST_CASE("ComboBoxDistinguishesTapsFromDragsOnTheFocusedEditor") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(runtime);
  combo_box_value = TextEditingValue::FromText("Jamie");
  runtime.BuildCommit();
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape}));
  const auto collapsed = runtime.BuildCommit().semantic_frame;
  const auto& field = FindRole(*collapsed, SemanticRole::ComboBox);
  REQUIRE(field.focused);
  REQUIRE(field.expanded == false);
  SettlePresentation(platform, runtime);
  const Point arrow{field.bounds.x + field.bounds.width - 18.0F, field.bounds.y + field.bounds.height * 0.5F};
  const Point text{field.bounds.x + 14.0F, arrow.y};

  SECTION("A swipe that returns to the arrow does not reopen the popup") {
    runtime.HandlePointerEvent({PointerEventType::Down, 41, arrow, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Move, 41, text, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 41, arrow, PointerDeviceKind::Touch});
    REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
  }

  SECTION("Dragging the mouse can select text without reopening the popup") {
    runtime.HandlePointerEvent({PointerEventType::Down, 41, text});
    runtime.HandlePointerEvent({PointerEventType::Move, 41, arrow});
    runtime.HandlePointerEvent({PointerEventType::Up, 41, arrow});
    REQUIRE(combo_box_value->selection.anchor != combo_box_value->selection.active);
    REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
  }

  SECTION("One tap on the arrow reopens the popup") {
    runtime.HandlePointerEvent({PointerEventType::Down, 41, arrow, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 41, arrow, PointerDeviceKind::Touch});
    const auto reopened = runtime.BuildCommit().semantic_frame;
    REQUIRE(FindRole(*reopened, SemanticRole::ComboBox).focused);
    REQUIRE(HasSemanticRole(*reopened, SemanticRole::List));
  }

  SECTION("A tap while the results are empty allows the next results to open") {
    combo_box_suggestions = std::vector<Suggestion>{};
    runtime.BuildCommit();
    runtime.HandlePointerEvent({PointerEventType::Down, 41, arrow, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 41, arrow, PointerDeviceKind::Touch});
    REQUIRE_FALSE(HasSemanticRole(*runtime.BuildCommit().semantic_frame, SemanticRole::List));
    combo_box_suggestions = std::vector<Suggestion>{{"New network"}};
    const auto reopened = runtime.BuildCommit().semantic_frame;
    REQUIRE(ListItemAt(*reopened, FindRole(*reopened, SemanticRole::List), 0).label == "New network");
  }
}

TEST_CASE("ComboBoxExpansionEventsFollowSemanticsOutsideDismissalAndDisable") {
  combo_box_expansion_changes.clear();
  combo_box_event_order.clear();
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ObservableComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});

  const SemanticNodeId field = FindRole(*runtime.BuildCommit().semantic_frame, SemanticRole::ComboBox).id;
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      field, {SemanticActionKind::Expand, std::monostate{}}
  ));
  runtime.BuildCommit();
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      field, {SemanticActionKind::Collapse, std::monostate{}}
  ));
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false});
  runtime.BuildCommit();
  SettlePresentation(platform, runtime);

  FocusComboBox(runtime);
  ClickAt(runtime, {319.0F, 1.0F});
  runtime.BuildCommit();
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false, true, false});
  SettlePresentation(platform, runtime);

  FocusComboBox(runtime);
  observable_combo_box_enabled = false;
  runtime.BuildFrame();
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false, true, false, true, false});
}

TEST_CASE("ComboBoxExpansionEventClosesOnUnmount") {
  combo_box_expansion_changes.clear();
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ObservableConditionalComboBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});

  FocusComboBox(runtime);
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true});
  observable_combo_box_visible = false;
  runtime.BuildCommit();
  runtime.BuildCommit();
  REQUIRE(combo_box_expansion_changes == std::vector<bool>{true, false});
}

TEST_CASE("ComboBoxEmptyContentAndUnmountFollowPopupLifetime") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow empty{EmptyComboBoxApp, platform};
  empty.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(empty);
  REQUIRE(HasSemanticRole(*empty.LastCommit().semantic_frame, SemanticRole::List));
  SettlePresentation(platform, empty);
  REQUIRE(FindText(empty.BuildFrame(), "No suggestions") != nullptr);

  TestPlatform absent_platform{platform.platform_resources};
  UiWindow absent{EmptyComboBoxWithoutContentApp, absent_platform};
  absent.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(absent);
  REQUIRE_FALSE(HasSemanticRole(*absent.LastCommit().semantic_frame, SemanticRole::List));
  REQUIRE((FindRole(*absent.LastCommit().semantic_frame, SemanticRole::ComboBox).actions &
           SemanticActionMask(SemanticActionKind::Expand)) == 0);

  TestPlatform conditional_platform{platform.platform_resources};
  UiWindow conditional{ConditionalComboBoxApp, conditional_platform};
  conditional.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  FocusComboBox(conditional);
  REQUIRE(HasSemanticRole(*conditional.LastCommit().semantic_frame, SemanticRole::List));
  combo_box_visible = false;
  conditional.BuildCommit();
  const std::shared_ptr<const SemanticFrame> replaced = conditional.BuildCommit().semantic_frame;
  REQUIRE_FALSE(HasSemanticRole(*replaced, SemanticRole::ComboBox));
  REQUIRE_FALSE(HasSemanticRole(*replaced, SemanticRole::List));
}

} // namespace huxerui::test
