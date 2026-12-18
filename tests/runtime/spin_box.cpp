#include "runtime_test_support.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace huxerui::test {

namespace {

State<double> spin_box_value;
State<bool> spin_box_enabled;
State<bool> spin_box_visible;
std::vector<double> spin_box_changes;
std::vector<double> spin_box_commits;
SpinBoxButtonPlacement test_button_placement = SpinBoxButtonPlacement::Compact;
bool test_wrap = false;
bool test_wheel_step = false;
double test_initial_value = 10.0;
std::optional<double> test_min = 0.0;
std::optional<double> test_max = 100.0;
double test_step = 1.0;
std::optional<double> test_page_step;
std::optional<unsigned int> test_decimals;
std::string test_suffix;
int invalid_spin_box_style_case = 0;

void ResetSpinBoxFixture() {
  spin_box_changes.clear();
  spin_box_commits.clear();
  test_button_placement = SpinBoxButtonPlacement::Compact;
  test_wrap = false;
  test_wheel_step = false;
  test_initial_value = 10.0;
  test_min = 0.0;
  test_max = 100.0;
  test_step = 1.0;
  test_page_step.reset();
  test_decimals.reset();
  test_suffix.clear();
}

View SpinBoxApp() {
  spin_box_value = UseState(test_initial_value);
  spin_box_enabled = UseState(true);
  SpinBox box(spin_box_value);
  box = std::move(box)
            .Label("Quantity")
            .Step(test_step)
            .ButtonPlacement(test_button_placement)
            .Wrap(test_wrap)
            .WheelStep(test_wheel_step)
            .OnChanged([](double next) {
              spin_box_changes.push_back(next);
              spin_box_value = next;
            })
            .OnCommitted([](double committed) { spin_box_commits.push_back(committed); });
  if (test_min.has_value() && test_max.has_value()) {
    box = std::move(box).Range(*test_min, *test_max);
  } else if (test_min.has_value()) {
    box = std::move(box).Minimum(*test_min);
  } else if (test_max.has_value()) {
    box = std::move(box).Maximum(*test_max);
  }
  if (test_page_step.has_value()) {
    box = std::move(box).PageStep(*test_page_step);
  }
  if (test_decimals.has_value()) {
    box = std::move(box).Decimals(*test_decimals);
  }
  if (!test_suffix.empty()) {
    box = std::move(box).Suffix(test_suffix);
  }
  return Column {
    std::move(box).With(Frame{.width = 220.0F}, Enabled{spin_box_enabled.Get()}),
    Button("Outside"),
  }.With(Frame{.width = 320.0F, .height = 120.0F}, Spacing(8.0F));
}

View ConditionalSpinBoxApp() {
  spin_box_visible = UseState(true);
  spin_box_value = UseState(5.0);
  if (!spin_box_visible.Get()) {
    return Text("Replacement");
  }
  return SpinBox(spin_box_value)
      .Label("Quantity")
      .Range(0.0, 20.0)
      .Step(1.0)
      .OnChanged([](double next) {
        spin_box_changes.push_back(next);
        spin_box_value = next;
      })
      .OnCommitted([](double committed) { spin_box_commits.push_back(committed); })
      .With(Frame{.width = 220.0F});
}

View InvalidSpinBoxStyleApp() {
  SpinBoxStyle style = SpinBoxStyle::Default();
  if (invalid_spin_box_style_case == 0) {
    style.minimum_height = -1.0F;
  } else if (invalid_spin_box_style_case == 1) {
    style.padding.left = -1.0F;
  } else if (invalid_spin_box_style_case == 2) {
    style.button_width = 0.0F;
  } else if (invalid_spin_box_style_case == 3) {
    style.split_button_width = -2.0F;
  } else if (invalid_spin_box_style_case == 4) {
    style.icon_size = 0.0F;
  } else if (invalid_spin_box_style_case == 5) {
    style.affix_spacing = -1.0F;
  } else if (invalid_spin_box_style_case == 6) {
    style.repeat_delay = 0.0;
  } else {
    style.repeat_interval = -0.1;
  }
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    SpinBox(10.0),
  };
}

bool geometry_use_material = false;

View SpinBoxGeometryApp() {
  View content = Column {
    SpinBox(16.0)
        .Label("Font size")
        .Range(8.0, 72.0)
        .Decimals(0)
        .Suffix("px")
        .With(Frame{.width = 160.0F}),
    SpinBox(100.0)
        .Label("Zoom")
        .Range(25.0, 400.0)
        .Decimals(0)
        .Suffix("%")
        .ButtonPlacement(SpinBoxButtonPlacement::Split)
        .With(Frame{.width = 180.0F}),
  }.With(Spacing(12.0F));
  if (geometry_use_material) {
    return MaterialTheme(std::move(content));
  }
  return FlatTheme(std::move(content));
}

Point CenterOf(Rect bounds) {
  return {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F};
}

const SemanticNode& RequireTextField(const SemanticFrame& frame) {
  const SemanticNode* node = FindSemanticNode(frame, SemanticRole::TextField);
  REQUIRE(node != nullptr);
  return *node;
}

const SemanticNode& RequireStepButton(const SemanticFrame& frame, std::string_view label) {
  const SemanticNode* node = FindSemanticNode(frame, SemanticRole::Button, label);
  REQUIRE(node != nullptr);
  return *node;
}

const SemanticNode& RequireSpinBoxContainer(const SemanticFrame& frame, std::string_view label) {
  const auto found = std::ranges::find_if(frame.nodes, [label](const SemanticNode& node) {
    return node.label == label && (node.actions & SemanticActionMask(SemanticActionKind::Increment)) != 0;
  });
  REQUIRE(found != frame.nodes.end());
  return *found;
}

void FocusSpinBoxField(UiWindow& runtime) {
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  ClickAt(runtime, CenterOf(RequireTextField(*frame).bounds));
  runtime.BuildCommit();
}

void ReplaceEditorText(UiWindow& runtime, std::string text, TextInputSessionId session_id = 1) {
  const std::shared_ptr<const SemanticFrame> frame = runtime.LastCommit().semantic_frame;
  const std::size_t current_len = RequireTextField(*frame).value.size();
  TextInputCommand select_all;
  select_all.kind = TextInputCommandKind::SetSelection;
  select_all.selection_after = TextSelection{0, static_cast<TextOffset>(current_len), TextAffinity::Downstream};
  TextInputCommand commit;
  commit.kind = TextInputCommandKind::CommitText;
  commit.text = std::move(text);
  REQUIRE(runtime.HandleTextInputCommands({session_id, {select_all, commit}}).result_code == TextInputResultCode::Ok);
  runtime.BuildCommit();
}

} // namespace

TEST_CASE("SpinBoxValidatesConfigurationAndStyleContracts") {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();

  REQUIRE_THROWS_AS(SpinBox(nan), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(inf), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Range(10.0, 5.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Range(nan, 5.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Minimum(inf), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Maximum(nan), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Maximum(5.0).Minimum(6.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Minimum(6.0).Maximum(5.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Step(0.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Step(-1.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Step(inf), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).PageStep(0.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).PageStep(-5.0), std::invalid_argument);
  REQUIRE_THROWS_AS(SpinBox(0.0).Decimals(16U), std::invalid_argument);

  for (invalid_spin_box_style_case = 0; invalid_spin_box_style_case < 8; ++invalid_spin_box_style_case) {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{InvalidSpinBoxStyleApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
  }
}

TEST_CASE("SpinBoxCompactHeightAndSplitEditorWidthStayWellProportioned") {
  for (const bool material : {false, true}) {
    geometry_use_material = material;
    const SpinBoxStyle expected_style =
        material ? ThemeDefinitionValue<SpinBoxStyle>(MaterialThemeDefinition()) : SpinBoxStyle::Default();

    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{SpinBoxGeometryApp, platform};
    runtime.SetWindowMetrics({.viewport = {420.0F, 240.0F}});
    const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;

    const SemanticNode& compact = RequireSpinBoxContainer(*frame, "Font size");
    const SemanticNode& split = RequireSpinBoxContainer(*frame, "Zoom");
    REQUIRE(compact.bounds.height == Catch::Approx(expected_style.minimum_height));
    REQUIRE(split.bounds.height == Catch::Approx(expected_style.minimum_height));

    const auto zoom_field = std::ranges::find_if(frame->nodes, [](const SemanticNode& node) {
      return node.role == SemanticRole::TextField && node.label == "Zoom";
    });
    REQUIRE(zoom_field != frame->nodes.end());
    // Split buttons take only split_button_width each, leaving generous editor width for the value and suffix.
    REQUIRE(zoom_field->bounds.width >= 50.0F);
  }
}

TEST_CASE("SpinBoxProvidesFlatAndMaterialDefaultStyles") {
  const ThemeSpec flat_light_spec = FlatLightThemeSpec();
  const ThemeSpec flat_dark_spec = FlatDarkThemeSpec();
  const SpinBoxStyle flat_light = detail::DefaultSpinBoxStyle(flat_light_spec);
  const SpinBoxStyle flat_dark = detail::DefaultSpinBoxStyle(flat_dark_spec);
  const SpinBoxStyle material_light = ThemeDefinitionValue<SpinBoxStyle>(MaterialThemeDefinition());
  const SpinBoxStyle material_dark = ThemeDefinitionValue<SpinBoxStyle>(MaterialDarkThemeDefinition());

  REQUIRE(flat_light.variant == TextFieldVariant::Outlined);
  REQUIRE(flat_dark.variant == TextFieldVariant::Outlined);
  REQUIRE(flat_light.button_placement == SpinBoxButtonPlacement::Compact);
  REQUIRE(flat_dark.button_width > 0.0F);
  REQUIRE(flat_light.repeat_delay > 0.0);
  REQUIRE(flat_light.repeat_interval > 0.0);
  REQUIRE(material_light.variant == TextFieldVariant::Filled);
  REQUIRE(material_dark.variant == TextFieldVariant::Filled);
  REQUIRE(material_light.button_placement == SpinBoxButtonPlacement::Compact);
  REQUIRE(material_dark.split_button_width > 0.0F);
}

TEST_CASE("SpinBoxClampsOutOfRangeInitialValueAndFormatsPrecisionCleanly") {
  ResetSpinBoxFixture();
  test_initial_value = 250.0;
  test_min = 0.0;
  test_max = 100.0;
  test_decimals = 2U;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{SpinBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});

  const std::shared_ptr<const SemanticFrame> clamped = runtime.BuildCommit().semantic_frame;
  REQUIRE(RequireTextField(*clamped).value == "100.00");

  spin_box_value = -0.0;
  const std::shared_ptr<const SemanticFrame> zeroed = runtime.BuildCommit().semantic_frame;
  REQUIRE(RequireTextField(*zeroed).value == "0.00");

  ResetSpinBoxFixture();
  test_initial_value = 0.1;
  test_min = 0.0;
  test_max = 1.0;
  test_step = 0.2;

  TestPlatform decimal_platform{BuiltinTestResources()};
  UiWindow decimal_runtime{SpinBoxApp, decimal_platform};
  decimal_runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> initial = decimal_runtime.BuildCommit().semantic_frame;
  REQUIRE(RequireTextField(*initial).value == "0.1");

  ClickAt(decimal_runtime, CenterOf(RequireStepButton(*initial, "Increment").bounds));
  const std::shared_ptr<const SemanticFrame> stepped = decimal_runtime.BuildCommit().semantic_frame;
  REQUIRE(spin_box_value.Get() == Catch::Approx(0.3));
  REQUIRE(RequireTextField(*stepped).value == "0.3");
}

TEST_CASE("SpinBoxButtonsStepClampWrapAndHonorDisabledAndCancel") {
  ResetSpinBoxFixture();
  test_initial_value = 9.0;
  test_min = 0.0;
  test_max = 10.0;
  test_step = 1.0;
  test_suffix = "px";

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{SpinBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});

  const SpinBoxStyle style = SpinBoxStyle::Default();
  const FlattenedScene& enabled_scene = runtime.BuildFrame();
  const DrawTextCommand* enabled_suffix = FindText(enabled_scene, "px");
  REQUIRE(enabled_suffix != nullptr);
  REQUIRE(enabled_suffix->style.foreground == style.affix_foreground);
  const std::shared_ptr<const SemanticFrame> initial = runtime.LastCommit().semantic_frame;
  const Rect inc_bounds = RequireStepButton(*initial, "Increment").bounds;
  const Rect dec_bounds = RequireStepButton(*initial, "Decrement").bounds;
  REQUIRE(inc_bounds.y < dec_bounds.y);

  ClickAt(runtime, CenterOf(inc_bounds));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);
  REQUIRE(spin_box_changes == std::vector<double>{10.0});
  REQUIRE(spin_box_commits == std::vector<double>{10.0});

  // At maximum without Wrap, clicking Increase is a no-op.
  ClickAt(runtime, CenterOf(inc_bounds));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);
  REQUIRE(spin_box_changes.size() == 1);
  REQUIRE(spin_box_commits.size() == 1);

  // Pointer Cancel suppresses Committed after an initial step on Down.
  runtime.HandlePointerEvent({PointerEventType::Down, 41, CenterOf(dec_bounds)});
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 9.0);
  REQUIRE(spin_box_changes == std::vector<double>{10.0, 9.0});
  REQUIRE(spin_box_commits == std::vector<double>{10.0});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 41, CenterOf(dec_bounds)});
  runtime.BuildCommit();
  REQUIRE(spin_box_commits == std::vector<double>{10.0});

  // Disabled SpinBox switches affix foreground and ignores pointer stepping.
  spin_box_enabled = false;
  runtime.BuildFrame();
  const FlattenedScene& disabled_scene = runtime.BuildFrame();
  const DrawTextCommand* disabled_suffix = FindText(disabled_scene, "px");
  REQUIRE(disabled_suffix != nullptr);
  REQUIRE(disabled_suffix->style.foreground == style.disabled_affix_foreground);
  ClickAt(runtime, CenterOf(dec_bounds));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 9.0);

  // Split placement places Decrease on the left and Increase on the right, and Wrap cycles across bounds.
  ResetSpinBoxFixture();
  test_button_placement = SpinBoxButtonPlacement::Split;
  test_wrap = true;
  test_initial_value = 10.0;
  test_min = 0.0;
  test_max = 10.0;

  TestPlatform split_platform{BuiltinTestResources()};
  UiWindow split_runtime{SpinBoxApp, split_platform};
  split_runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> split_frame = split_runtime.BuildCommit().semantic_frame;
  const Rect split_dec = RequireStepButton(*split_frame, "Decrement").bounds;
  const Rect split_inc = RequireStepButton(*split_frame, "Increment").bounds;
  REQUIRE(split_dec.x < split_inc.x);

  ClickAt(split_runtime, CenterOf(split_inc));
  split_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 0.0);
  ClickAt(split_runtime, CenterOf(split_dec));
  split_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  // Hidden placement exposes no step buttons.
  ResetSpinBoxFixture();
  test_button_placement = SpinBoxButtonPlacement::Hidden;
  TestPlatform hidden_platform{BuiltinTestResources()};
  UiWindow hidden_runtime{SpinBoxApp, hidden_platform};
  hidden_runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> hidden_frame = hidden_runtime.BuildCommit().semantic_frame;
  REQUIRE(FindSemanticNode(*hidden_frame, SemanticRole::Button, "Increment") == nullptr);
  REQUIRE(FindSemanticNode(*hidden_frame, SemanticRole::Button, "Decrement") == nullptr);
}

TEST_CASE("SpinBoxHoldToRepeatUsesDeterministicFrameTimeAndCommitsOnceOnRelease") {
  ResetSpinBoxFixture();
  test_initial_value = 0.0;
  test_min = 0.0;
  test_max = 20.0;
  test_step = 1.0;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{SpinBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});

  const SpinBoxStyle defaults = SpinBoxStyle::Default();
  const std::shared_ptr<const SemanticFrame> initial = runtime.BuildCommit().semantic_frame;
  const Point inc_center = CenterOf(RequireStepButton(*initial, "Increment").bounds);

  runtime.HandlePointerEvent({PointerEventType::Down, 7, inc_center});
  runtime.BuildFrame();
  REQUIRE(spin_box_value.Get() == 1.0);
  REQUIRE(spin_box_commits.empty());

  // Before repeat_delay elapses, no repeat step occurs.
  platform.AdvanceTime(defaults.repeat_delay * 0.5);
  runtime.BuildFrame();
  REQUIRE(spin_box_value.Get() == 1.0);

  // Once repeat_delay elapses, the first repeat fires.
  platform.AdvanceTime(defaults.repeat_delay * 0.5 + 0.001);
  runtime.BuildFrame();
  REQUIRE(spin_box_value.Get() == 2.0);
  REQUIRE(spin_box_commits.empty());

  // Next repeat fires after repeat_interval.
  platform.AdvanceTime(defaults.repeat_interval + 0.001);
  runtime.BuildFrame();
  REQUIRE(spin_box_value.Get() == 3.0);
  REQUIRE(spin_box_commits.empty());

  runtime.HandlePointerEvent({PointerEventType::Up, 7, inc_center});
  runtime.BuildFrame();
  REQUIRE(spin_box_commits == std::vector<double>{3.0});
}

TEST_CASE("SpinBoxKeyboardSteppingDraftEditingCommitRevertAndExternalSupersede") {
  ResetSpinBoxFixture();
  test_initial_value = 10.0;
  test_min = -50.0;
  test_max = 50.0;
  test_step = 1.0;
  test_page_step = 5.0;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{SpinBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  FocusSpinBoxField(runtime);

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowUp}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 11.0);
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::PageUp}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 16.0);
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::PageDown}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 11.0);
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  spin_box_changes.clear();
  spin_box_commits.clear();

  // Intermediate draft text does not emit Changed prematurely, and Escape reverts it.
  ReplaceEditorText(runtime, "-");
  REQUIRE(spin_box_changes.empty());
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "-");
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape}));
  runtime.BuildCommit();
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "10");
  REQUIRE(spin_box_changes.empty());
  REQUIRE(spin_box_commits.empty());

  // Out-of-range valid numeric draft clamps on Enter and emits Changed + Committed.
  ReplaceEditorText(runtime, "999");
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 50.0);
  REQUIRE(spin_box_changes == std::vector<double>{50.0});
  REQUIRE(spin_box_commits == std::vector<double>{50.0});
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "50");

  // Unparseable draft reverts to last controlled value on Enter.
  spin_box_changes.clear();
  spin_box_commits.clear();
  ReplaceEditorText(runtime, "abc");
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Enter}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 50.0);
  REQUIRE(spin_box_changes.empty());
  REQUIRE(spin_box_commits == std::vector<double>{50.0});
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "50");

  // Blur commits a valid draft.
  spin_box_changes.clear();
  spin_box_commits.clear();
  ReplaceEditorText(runtime, "-12.5", 1);
  const SemanticNode* outside_button = FindSemanticNode(*runtime.LastCommit().semantic_frame, SemanticRole::Button, "Outside");
  REQUIRE(outside_button != nullptr);
  ClickAt(runtime, CenterOf(outside_button->bounds));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == -12.5);
  REQUIRE(spin_box_changes == std::vector<double>{-12.5});
  REQUIRE(spin_box_commits == std::vector<double>{-12.5});
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "-12.5");

  // Typing a draft and clicking Increment immediately steps from the drafted value.
  FocusSpinBoxField(runtime);
  ReplaceEditorText(runtime, "20", 2);
  const Point inc_button = CenterOf(RequireStepButton(*runtime.LastCommit().semantic_frame, "Increment").bounds);
  ClickAt(runtime, inc_button);
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 21.0);
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "21");

  // External controlled value update supersedes an uncommitted draft.
  FocusSpinBoxField(runtime);
  ReplaceEditorText(runtime, "33", 3);
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "33");
  spin_box_value = 7.0;
  runtime.BuildCommit();
  REQUIRE(RequireTextField(*runtime.LastCommit().semantic_frame).value == "7");
}

TEST_CASE("SpinBoxWheelStepIsOptInAndRequiresFocus") {
  ResetSpinBoxFixture();
  test_initial_value = 10.0;
  test_wheel_step = false;

  TestPlatform default_platform{BuiltinTestResources()};
  UiWindow default_runtime{SpinBoxApp, default_platform};
  default_runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  FocusSpinBoxField(default_runtime);
  const Point field_center = CenterOf(RequireTextField(*default_runtime.LastCommit().semantic_frame).bounds);
  default_runtime.HandleScrollInput({field_center, 0.0F, -24.0F});
  default_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  ResetSpinBoxFixture();
  test_initial_value = 10.0;
  test_wheel_step = true;

  TestPlatform wheel_platform{BuiltinTestResources()};
  UiWindow wheel_runtime{SpinBoxApp, wheel_platform};
  wheel_runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const Point unfocused_center = CenterOf(RequireTextField(*wheel_runtime.BuildCommit().semantic_frame).bounds);

  // Unfocused SpinBox does not steal scroll events.
  wheel_runtime.HandleScrollInput({unfocused_center, 0.0F, -24.0F});
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  // Focused SpinBox steps up on negative delta_y and down on positive delta_y.
  FocusSpinBoxField(wheel_runtime);
  wheel_runtime.HandleScrollInput({unfocused_center, 0.0F, -24.0F});
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 11.0);
  wheel_runtime.HandleScrollInput({unfocused_center, 0.0F, 24.0F});
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  // Touchpad Begin/End/Cancel and Momentum frames never step SpinBox; Update accumulates against 40 DIPs.
  REQUIRE(wheel_runtime.HandleScrollInput({
              .position = unfocused_center,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Begin,
          }) == Point{0.0F, 0.0F});
  REQUIRE(wheel_runtime.HandleScrollInput({
              .position = unfocused_center,
              .delta_y = -15.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Update,
          }) == Point{0.0F, -15.0F});
  REQUIRE(wheel_runtime.HandleScrollInput({
              .position = unfocused_center,
              .delta_y = -15.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Update,
          }) == Point{0.0F, -15.0F});
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  REQUIRE(wheel_runtime.HandleScrollInput({
              .position = unfocused_center,
              .delta_y = -15.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Update,
          }) == Point{0.0F, -15.0F});
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 11.0);

  // End resets the remaining -5 DIP accumulator and Momentum is ignored.
  REQUIRE(wheel_runtime.HandleScrollInput({
              .position = unfocused_center,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::End,
              .platform_momentum = true,
          }) == Point{0.0F, 0.0F});
  REQUIRE(wheel_runtime.HandleScrollInput({
              .position = unfocused_center,
              .delta_y = -120.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Momentum,
          }) == Point{0.0F, 0.0F});
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 11.0);

  // Because End reset the remainder, -36 DIPs (< 40 DIPs) in a new gesture does not step yet, and Cancel clears it.
  wheel_runtime.HandleScrollInput({
      .position = unfocused_center,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Begin,
  });
  wheel_runtime.HandleScrollInput({
      .position = unfocused_center,
      .delta_y = -36.0F,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Update,
  });
  wheel_runtime.HandleScrollInput({
      .position = unfocused_center,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Cancel,
  });
  wheel_runtime.HandleScrollInput({
      .position = unfocused_center,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Begin,
  });
  wheel_runtime.HandleScrollInput({
      .position = unfocused_center,
      .delta_y = -20.0F,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Update,
  });
  wheel_runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 11.0);
}

TEST_CASE("SpinBoxPublishesRangeSemanticsAndRoutesSemanticActions") {
  ResetSpinBoxFixture();
  test_initial_value = 10.0;
  test_min = 0.0;
  test_max = 20.0;
  test_step = 2.0;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{SpinBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});

  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  const SemanticNode& container = RequireSpinBoxContainer(*frame, "Quantity");
  REQUIRE(container.range == SemanticRange{0.0, 20.0, 10.0, 2.0});
  REQUIRE((container.actions & SemanticActionMask(SemanticActionKind::Increment)) != 0);
  REQUIRE((container.actions & SemanticActionMask(SemanticActionKind::Decrement)) != 0);
  REQUIRE((container.actions & SemanticActionMask(SemanticActionKind::SetValue)) != 0);

  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      container.id,
      {SemanticActionKind::Increment, std::monostate{}}
  ));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 12.0);

  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      container.id,
      {SemanticActionKind::Decrement, std::monostate{}}
  ));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 10.0);

  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(container.id, {SemanticActionKind::SetValue, 18.0}));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 18.0);

  const SemanticNode& inc_button = RequireStepButton(*runtime.LastCommit().semantic_frame, "Increment");
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      inc_button.id,
      {SemanticActionKind::Activate, std::monostate{}}
  ));
  runtime.BuildCommit();
  REQUIRE(spin_box_value.Get() == 20.0);
}

TEST_CASE("SpinBoxUnmountWhileHoldingStepButtonStopsCleanly") {
  ResetSpinBoxFixture();
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{ConditionalSpinBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});

  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  const Point inc_center = CenterOf(RequireStepButton(*frame, "Increment").bounds);

  runtime.HandlePointerEvent({PointerEventType::Down, 12, inc_center});
  runtime.BuildFrame();
  REQUIRE(spin_box_value.Get() == 6.0);
  REQUIRE(spin_box_commits.empty());

  spin_box_visible = false;
  runtime.BuildFrame();
  platform.AdvanceTime(1.0);
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Up, 12, inc_center});
  runtime.BuildFrame();

  REQUIRE(spin_box_changes == std::vector<double>{6.0});
  REQUIRE(spin_box_commits.empty());
}

} // namespace huxerui::test
