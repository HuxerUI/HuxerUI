#include "text_field_test_support.h"
#include "macros_internal.h"

namespace huxerui::test {
namespace {

State<TextEditingValue> multiline_text_field_value;
State<TextEditingValue> nested_multiline_text_field_value;
State<TextEditingValue> keyboard_text_field_value;
State<TextEditingValue> undo_text_field_value;
State<TextEditingValue> limited_text_field_value;
State<TextEditingValue> single_line_scroll_value;
State<int> text_field_recompose_trigger;

View ScrollableSingleLineTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText("012345678901234567890123456789"));
  single_line_scroll_value = value;
  return TextField(value)
      .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
      .With(huxerui::Frame{100.0F, 40.0F});
}

View StableTextFieldApp() {
  auto trigger = UseState(0);
  text_field_recompose_trigger = trigger;
  HUXERUI_DISCARD(trigger.Get());
  return TextField(TextEditingValue::FromText("stable")).With(huxerui::Frame{160.0F, 40.0F});
}

View KeyboardTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText("alpha beta gamma"));
  keyboard_text_field_value = value;
  return Stack{
      TextField(value)
          .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
          .With(huxerui::Frame{240.0F, 40.0F}),
  };
}

View UndoTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText(""));
  undo_text_field_value = value;
  return Stack{
      TextField(value)
          .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
          .With(huxerui::Frame{240.0F, 40.0F}),
  };
}

View UndoDeletionTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText("abcd"));
  undo_text_field_value = value;
  return Stack{
      TextField(value)
          .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
          .With(huxerui::Frame{240.0F, 40.0F}),
  };
}

View MultilineTextFieldApp() {
  auto value = UseState(TextEditingValue{
      "ab\ncd\nef",
      {0, 0},
  });
  multiline_text_field_value = value;
  return Stack {
      TextField(value)
          .LineLimits(TextFieldLineLimits::MultiLine())
          .Placeholder("Message")
          .OnChanged([value](const TextEditingValue& changed) mutable {
            TextFieldShared().changes.push_back(changed);
            value = changed;
          })
          .OnSubmitted([] { ++TextFieldShared().submissions; })
          .With(huxerui::Frame{80.0F, 40.0F + TextFieldStyle::Default().padding.Vertical()}),
  };
}

View GrowingMultilineTextFieldApp() {
  TextEditingValue value{
      "abcdefgh",
      {0, 0},
  };
  return Stack {
      TextField(std::move(value))
          .LineLimits(TextFieldLineLimits::MultiLine())
          .With(huxerui::Frame{.width = 80.0F}),
  };
}

View MinimumLinesTextFieldApp() {
  return Stack {
      TextField(TextEditingValue::FromText(""))
          .LineLimits(TextFieldLineLimits::MultiLine(3))
          .With(huxerui::Frame{.width = 80.0F}),
  };
}

View MaximumLinesTextFieldApp() {
  return Stack {
      TextField(TextEditingValue::FromText("a\nb\nc\nd\ne"))
          .LineLimits(TextFieldLineLimits::MultiLine(2, 3))
          .InputConfiguration({
              .action = TextInputAction::Done,
              .multiline = true,
          })
          .With(huxerui::Frame{.width = 80.0F}),
  };
}

View FixedHeightLinesTextFieldApp() {
  return Stack {
      TextField(TextEditingValue::FromText(""))
          .LineLimits(TextFieldLineLimits::MultiLine(3, 5))
          .With(huxerui::Frame{.width = 80.0F, .height = 48.0F}),
  };
}

View LimitedTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText(""));
  limited_text_field_value = value;
  return TextField(value)
      .MaxLength(3)
      .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
      .With(huxerui::Frame{160.0F, 40.0F});
}

View OverLimitTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText("abcd"));
  limited_text_field_value = value;
  return TextField(value)
      .MaxLength(3)
      .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
      .With(huxerui::Frame{160.0F, 40.0F});
}

View NestedMultilineTextFieldApp() {
  auto value = UseState(TextEditingValue{
      "aa\nbb\ncc\ndd\nee\nff",
      {0, 0},
  });
  nested_multiline_text_field_value = value;
  return ScrollView {
      Column {
          TextField(value)
              .LineLimits(TextFieldLineLimits::MultiLine())
              .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
              .With(huxerui::Frame{80.0F, 40.0F + TextFieldStyle::Default().padding.Vertical()}),
          Spacer{}.With(huxerui::Frame{80.0F, 160.0F}),
      },
  };
}

void ResetTextFieldState() {
  TextFieldShared().Reset();
  multiline_text_field_value = {};
  nested_multiline_text_field_value = {};
  keyboard_text_field_value = {};
  undo_text_field_value = {};
  limited_text_field_value = {};
  single_line_scroll_value = {};
  text_field_recompose_trigger = State<int>{};
}

} // namespace

TEST_CASE("TestTextFieldHardwareEditingUsesTextClusters") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 34.0F);
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
  });
  REQUIRE(TextFieldShared().value.Get().text == "ab");
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{1, 1});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "!",
  });
  REQUIRE(TextFieldShared().value.Get().text == "a!b");
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{2, 2});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Enter,
  });
  REQUIRE(TextFieldShared().submissions == 1);
}

TEST_CASE("TestTextFieldUsesPlatformWordNavigationAndDeletion") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{KeyboardTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 230.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowLeft,
      {},
      {.control = true},
  });
  REQUIRE(keyboard_text_field_value.Get().selection == TextSelection{11, 11});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowLeft,
      {},
      {.alt = true},
  });
  REQUIRE(keyboard_text_field_value.Get().selection == TextSelection{6, 6});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowRight,
      {},
      {
          .shift = true,
          .alt = true,
      },
  });
  REQUIRE(keyboard_text_field_value.Get().selection == TextSelection{6, 10});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowRight,
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowRight,
      {},
      {.control = true},
  });
  REQUIRE(keyboard_text_field_value.Get().selection == TextSelection{11, 11});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
      {},
      {.control = true},
  });
  REQUIRE(keyboard_text_field_value.Get().text == "alpha gamma");
  REQUIRE(keyboard_text_field_value.Get().selection == TextSelection{6, 6});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Delete,
      {},
      {.alt = true},
  });
  REQUIRE(keyboard_text_field_value.Get().text == "alpha ");
  REQUIRE(keyboard_text_field_value.Get().selection == TextSelection{6, 6});
}

TEST_CASE("TestTextFieldUndoRedoMergesContinuousTyping") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  for (const char* text : {"a", "b", "c"}) {
    runtime.HandleKeyEvent({
        KeyEventType::Down,
        Key::Unknown,
        text,
    });
    platform.AdvanceTime(0.1);
  }
  runtime.BuildFrame();
  REQUIRE(undo_text_field_value.Get().text == "abc");

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText(""));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {
          .shift = true,
          .meta = true,
      },
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("abc"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.meta = true},
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Y,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("abc"));
}

TEST_CASE("TestTextFieldUndoSeparatesTimedAndRepositionedEdits") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "a",
  });
  platform.AdvanceTime(2.0);
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "b",
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("a"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowLeft,
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "x",
  });
  REQUIRE(undo_text_field_value.Get().text == "xa");

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(
      undo_text_field_value.Get() ==
      TextEditingValue{
          "a",
          {0, 0},
      }
  );

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText(""));
}

TEST_CASE("TestTextFieldUndoRedoMergesAdjacentDeletion") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{UndoDeletionTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 230.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("ab"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.meta = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("abcd"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Y,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("ab"));
}

TEST_CASE("TestTextFieldUndoTreatsCompositionAsOneEdit") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  TextInputCommand first;
  first.kind = TextInputCommandKind::UpdateComposition;
  first.text = "n";
  runtime.HandleTextInputCommands({1, {first}});

  TextInputCommand second;
  second.kind = TextInputCommandKind::UpdateComposition;
  second.text = "ni";
  runtime.HandleTextInputCommands({1, {second}});

  TextInputCommand commit;
  commit.kind = TextInputCommandKind::CommitText;
  commit.text = "你";
  runtime.HandleTextInputCommands({1, {commit}});
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("你"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText(""));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Y,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("你"));
}

TEST_CASE("TestTextFieldUndoCancelsActiveCompositionFirst") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  TextInputCommand update;
  update.kind = TextInputCommandKind::UpdateComposition;
  update.text = "ni";
  runtime.HandleTextInputCommands({1, {update}});
  REQUIRE(undo_text_field_value.Get().composition == TextRange{0, 2});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText(""));
}

TEST_CASE("TestTextFieldExternalTextReplacementClearsUndoHistory") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "a",
  });
  runtime.BuildFrame();
  undo_text_field_value = TextEditingValue::FromText("server");
  runtime.BuildFrame();

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("server"));
}

TEST_CASE("TestTextFieldExternalSelectionPreservesHistoryAndNewEditsClearRedo") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "a",
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "b",
  });
  runtime.BuildFrame();

  undo_text_field_value = TextEditingValue{
      "ab",
      {0, 0},
  };
  runtime.BuildFrame();
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText(""));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "x",
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Y,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("x"));
}

TEST_CASE("TestTextFieldUndoKeepsPasteSeparateFromTyping") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  clipboard.text = "p";
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  UiWindow runtime{UndoTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  REQUIRE(runtime.PerformTextEditingAction(TextEditingAction::Paste));
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "x",
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("px"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText("p"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(undo_text_field_value.Get() == TextEditingValue::FromText(""));
}

TEST_CASE("TestTextFieldMaxLengthCountsGraphemeClusters") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{LimitedTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "a\xF0\x9F\x98\x80"
      "e\xCC\x81"
      "b",
  });
  REQUIRE(
      limited_text_field_value.Get() ==
      TextEditingValue::FromText(
          "a\xF0\x9F\x98\x80"
          "e\xCC\x81"
      )
  );
}

TEST_CASE("TestTextFieldMaxLengthTruncatesReplacementAndPreservesUndo") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{LimitedTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "abc",
  });
  TextInputCommand replace;
  replace.kind = TextInputCommandKind::CommitText;
  replace.target = TextRange{1, 2};
  replace.text = "xy";
  const TextInputApplyResult result = runtime.HandleTextInputCommands({1, {replace}});
  REQUIRE(result.result_code == TextInputResultCode::Ok);
  REQUIRE(
      limited_text_field_value.Get() ==
      TextEditingValue{
          "axc",
          {2, 2},
      }
  );

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(limited_text_field_value.Get() == TextEditingValue::FromText("abc"));
}

TEST_CASE("TestTextFieldMaxLengthPreservesExternalOverLimitValuesAndAllowsDeletion") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{OverLimitTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 150.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "x",
  });
  REQUIRE(limited_text_field_value.Get() == TextEditingValue::FromText("abcd"));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
  });
  REQUIRE(limited_text_field_value.Get() == TextEditingValue::FromText("abc"));
}

TEST_CASE("TestTextFieldMaxLengthAllowsCompositionOverflowUntilFinish") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{LimitedTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  TextInputCommand update;
  update.kind = TextInputCommandKind::UpdateComposition;
  update.text = "abcd";
  REQUIRE(runtime.HandleTextInputCommands({1, {update}}).result_code == TextInputResultCode::Ok);
  REQUIRE(limited_text_field_value.Get().text == "abcd");
  REQUIRE(limited_text_field_value.Get().composition == TextRange{0, 4});

  TextInputCommand finish;
  finish.kind = TextInputCommandKind::FinishComposition;
  REQUIRE(runtime.HandleTextInputCommands({1, {finish}}).result_code == TextInputResultCode::Ok);
  REQUIRE(limited_text_field_value.Get() == TextEditingValue::FromText("abc"));
}

TEST_CASE("TestMultilineTextFieldWrapsAndGrowsWithoutAHeight") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{GrowingMultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const DrawTextCommand* text = FindText(scene, "abcdefgh");
  REQUIRE(text != nullptr);
  const TextFieldStyle style = TextFieldStyle::Default();
  REQUIRE(text->rect.width == 80.0F - style.padding.Horizontal());
  REQUIRE(text->rect.height == 40.0F);
  REQUIRE(FindBorderWithColor(scene, style.outlined.border) != nullptr);
}

TEST_CASE("TestMultilineTextFieldEditingInvalidatesLayout") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{GrowingMultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const auto* field = runtime.RootNode()->children.front().get();
  const float initial_height = field->bounds.height;
  const std::uint64_t initial_measure_revision = field->measure_revision;
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);

  TextInputCommand insert;
  insert.kind = TextInputCommandKind::CommitText;
  insert.text = "\nabcdefgh";
  REQUIRE(runtime.HandleTextInputCommands({1, {insert}}).result_code == TextInputResultCode::Ok);
  runtime.BuildFrame();

  field = runtime.RootNode()->children.front().get();
  REQUIRE(field->measure_revision > initial_measure_revision);
  REQUIRE(field->bounds.height > initial_height);
}

TEST_CASE("TestIdenticalTextFieldRecompositionKeepsLayoutCache") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{StableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  const std::uint64_t initial_measure_revision = runtime.RootNode()->measure_revision;
  text_field_recompose_trigger = 1;
  runtime.BuildFrame();

  REQUIRE(runtime.RootNode()->measure_revision == initial_measure_revision);
}

TEST_CASE("TestTextFieldSelectionChangeKeepsLayoutCache") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{KeyboardTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 100.0F);
  runtime.BuildFrame();

  const auto* field = runtime.RootNode()->children.front().get();
  const std::uint64_t measure_revision = field->measure_revision;
  const TextSelection selection = keyboard_text_field_value.Get().selection;
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowLeft,
  });
  runtime.BuildFrame();

  field = runtime.RootNode()->children.front().get();
  REQUIRE(keyboard_text_field_value.Get().selection != selection);
  REQUIRE(field->measure_revision == measure_revision);
}

TEST_CASE("TestMultilineTextFieldAppliesIntrinsicLineLimits") {
  ResetTextFieldState();
  TestPlatform platform;

  UiWindow minimum{MinimumLinesTextFieldApp, platform};
  minimum.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  minimum.BuildFrame();
  REQUIRE(minimum.RootNode()->children.front()->bounds.height == 60.0F + TextFieldStyle::Default().padding.Vertical());

  TestPlatform maximum_platform;
  UiWindow maximum{MaximumLinesTextFieldApp, maximum_platform};
  maximum.SetWindowMetrics({.viewport = {200.0F, 140.0F}});
  maximum.BuildFrame();
  const auto* field = maximum.RootNode()->children.front().get();
  REQUIRE(field->bounds.height == 60.0F + TextFieldStyle::Default().padding.Vertical());
  REQUIRE(field->scroll_state != nullptr);
  REQUIRE(field->scroll_state->content_height == 100.0F);
}

TEST_CASE("TestTextFieldParentHeightOverridesIntrinsicLineLimits") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{FixedHeightLinesTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.RootNode()->children.front()->bounds.height == 48.0F);
}

TEST_CASE("TestTextFieldRejectsInvalidLineLimits") {
  REQUIRE_THROWS_AS(TextFieldLineLimits::MultiLine(0), std::invalid_argument);
  REQUIRE_THROWS_AS(TextFieldLineLimits::MultiLine(1, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(TextFieldLineLimits::MultiLine(3, 2), std::invalid_argument);
}

TEST_CASE("TestMultilineTextFieldNavigatesLinesAndKeepsCaretVisible") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);
  REQUIRE(text_input.started_configurations.size() == 1);
  REQUIRE(text_input.started_configurations.front().multiline);
  REQUIRE(text_input.started_configurations.front().action == huxerui::TextInputAction::Newline);
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{1, 1});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowDown,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{4, 4});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowDown,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{7, 7});

  runtime.BuildFrame();
  const TextInputGeometry geometry = runtime.QueryTextInputGeometry(1, {7, 7});
  REQUIRE(geometry.result_code == TextInputResultCode::Ok);
  REQUIRE(geometry.caret.y >= TextFieldStyle::Default().padding.top);
  REQUIRE(geometry.caret.y + geometry.caret.height <= TextFieldStyle::Default().padding.top + 40.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowUp,
      {},
      {.shift = true},
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{7, 4});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowDown,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{7, 7});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Home,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{6, 6});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::End,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{8, 8});
}

TEST_CASE("TestTextFieldPaintDoesNotMutateScrollState") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowDown,
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowDown,
  });

  const auto& text_field = *runtime.RootNode()->children.front();
  REQUIRE(text_field.scroll_state);
  REQUIRE(text_field.scroll_state->offset_y == 0.0F);

  Drawing drawing;
  PaintContext context{drawing, text_field.bounds};
  for (const detail::NodeExtensionEntry& entry : text_field.extensions) {
    if (entry.extension) {
      entry.extension->PaintBehindContent(text_field, context);
      entry.extension->PaintAboveContent(text_field, context);
    }
  }
  context.Finish();

  REQUIRE(text_field.scroll_state->offset_y == 0.0F);
}

TEST_CASE("TestMultilineTextFieldNavigatesLinePageAndDocumentBoundaries") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 38.0F);
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{4, 4});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowLeft,
      {},
      {.meta = true},
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{3, 3});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowRight,
      {},
      {.meta = true},
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{5, 5});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Home,
      {},
      {.control = true},
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{0, 0});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::PageDown,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{6, 6});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::PageUp,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{0, 0});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::End,
      {},
      {.control = true},
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{8, 8});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Home,
      {},
      {.control = true},
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowDown,
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::ArrowRight,
  });
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{4, 4});

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
      {},
      {.meta = true},
  });
  REQUIRE(multiline_text_field_value.Get().text == "ab\nd\nef");
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{3, 3});
}

TEST_CASE("TestSingleLineTextFieldUsesTouchDragForHorizontalScroll") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{ScrollableSingleLineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  const auto* field = runtime.RootNode();
  REQUIRE(field->scroll_state != nullptr);
  REQUIRE(field->scroll_state->axis == Axis::Horizontal);
  const float initial_offset = field->scroll_state->offset_x;
  REQUIRE(initial_offset > 0.0F);

  runtime.HandlePointerEvent({PointerEventType::Down, 705, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 705, {80.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 705, {80.0F, 20.0F}, PointerDeviceKind::Touch});
  REQUIRE(field->scroll_state->offset_x < initial_offset);
  REQUIRE(single_line_scroll_value.Get().selection == TextSelection{30, 30});
}

TEST_CASE("TestSingleLineTextFieldKeepsMouseDragSelectionSemantics") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{ScrollableSingleLineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  const auto* field = runtime.RootNode();
  const float initial_offset = field->scroll_state->offset_x;
  runtime.HandlePointerEvent({PointerEventType::Down, 706, {80.0F, 20.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 706, {40.0F, 20.0F}, PointerDeviceKind::Mouse});

  REQUIRE(!single_line_scroll_value.Get().selection.IsCollapsed());
  REQUIRE(field->scroll_state->offset_x == initial_offset);
}

TEST_CASE("TestSingleLineTextFieldScrollUpdatesImeGeometryAndEditingRevealsCaret") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{ScrollableSingleLineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 707, {80.0F, 20.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 707, {80.0F, 20.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});

  const auto* field = runtime.RootNode();
  const float initial_offset = field->scroll_state->offset_x;
  const TextInputGeometry initial_geometry =
      runtime.QueryTextInputGeometry(1, single_line_scroll_value.Get().selection.Range());
  text_input.updated_geometry.clear();

  runtime.HandlePointerEvent({PointerEventType::Down, 708, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 708, {80.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 708, {80.0F, 20.0F}, PointerDeviceKind::Touch});
  const float manual_offset = field->scroll_state->offset_x;
  REQUIRE(manual_offset < initial_offset);
  runtime.BuildFrame();

  REQUIRE(!text_input.updated_geometry.empty());
  const TextInputGeometry manual_geometry =
      runtime.QueryTextInputGeometry(1, single_line_scroll_value.Get().selection.Range());
  REQUIRE(manual_geometry.caret.x > initial_geometry.caret.x);

  TextInputCommand insert;
  insert.kind = TextInputCommandKind::CommitText;
  insert.text = "x";
  REQUIRE(runtime.HandleTextInputCommands({1, {insert}}).result_code == TextInputResultCode::Ok);
  runtime.BuildFrame();

  REQUIRE(field->scroll_state->offset_x > manual_offset);
  const TextInputGeometry revealed =
      runtime.QueryTextInputGeometry(1, single_line_scroll_value.Get().selection.Range());
  const Rect viewport = detail::ScrollViewport(*field);
  REQUIRE(revealed.caret.x >= viewport.x);
  REQUIRE(revealed.caret.x + revealed.caret.width <= viewport.x + viewport.width);
}

TEST_CASE("TestMultilineTextFieldEnterInsertsNewlineInsteadOfSubmitting") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Enter,
  });

  REQUIRE(multiline_text_field_value.Get().text == "a\nb\ncd\nef");
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{2, 2});
  REQUIRE(TextFieldShared().submissions == 0);
}

TEST_CASE("TestMultilineTextFieldWheelScrollDoesNotRevealCaretUntilEditingResumes") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);

  runtime.HandleScrollInput({
      {20.0F, 20.0F},
      0.0F,
      20.0F,
  });
  runtime.BuildFrame();

  const auto* field = runtime.RootNode()->children.front().get();
  REQUIRE(field->scroll_state != nullptr);
  REQUIRE(field->scroll_state->offset_y == 20.0F);
  REQUIRE(runtime.QueryTextInputGeometry(1, {1, 1}).caret.y < 8.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Home,
  });
  runtime.BuildFrame();
  REQUIRE(field->scroll_state->offset_y == 0.0F);
}

TEST_CASE("TestMultilineTextFieldScrollUpdatesImeGeometry") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);
  runtime.BuildFrame();

  const TextInputGeometry initial = runtime.QueryTextInputGeometry(1, {1, 1});
  const TextSelection selection = runtime.QueryTextInputContext(1, 0, 8).selection;
  text_input.updated_states.clear();
  text_input.updated_geometry.clear();

  runtime.HandleScrollInput({
      {20.0F, 20.0F},
      0.0F,
      20.0F,
  });
  runtime.BuildFrame();

  REQUIRE(text_input.updated_states.size() == 1);
  REQUIRE(text_input.updated_states.back().selection == selection);
  REQUIRE(text_input.updated_geometry.back().caret.y == initial.caret.y - 20.0F);
}

TEST_CASE("TestMultilineTextFieldScrollDuringCompositionDoesNotRestartInput") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);

  TextInputCommand begin;
  begin.kind = TextInputCommandKind::BeginComposition;
  begin.target = TextRange{1, 1};
  REQUIRE(runtime.HandleTextInputCommands({1, {begin}}).result_code == TextInputResultCode::Ok);
  text_input.updated_states.clear();
  text_input.updated_geometry.clear();
  text_input.restarted_sessions.clear();

  runtime.HandleScrollInput({
      {20.0F, 20.0F},
      0.0F,
      20.0F,
  });
  runtime.BuildFrame();

  REQUIRE(text_input.restarted_sessions.empty());
  REQUIRE(text_input.updated_states.size() == 1);
  REQUIRE(text_input.updated_states.back().composition == TextRange{1, 1});
}

TEST_CASE("TestMultilineTextFieldPassesRemainingWheelDeltaToParent") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{NestedMultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {80.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 18.0F);
  TextFieldPointer(runtime, PointerEventType::Up, 20.0F, 18.0F);

  runtime.HandleScrollInput({
      {40.0F, 20.0F},
      0.0F,
      100.0F,
  });

  const auto* root = runtime.RootNode();
  const auto* field = root->children.front()->children.front().get();
  REQUIRE(field->scroll_state != nullptr);
  REQUIRE(field->scroll_state->offset_y == 80.0F);
  REQUIRE(root->scroll_state->offset_y == 20.0F);

  runtime.BuildFrame();
  REQUIRE(field->scroll_state->offset_y == 80.0F);
  REQUIRE(root->scroll_state->offset_y == 20.0F);
}

TEST_CASE("TestMultilineTextFieldUsesTouchDragForScrollAndMouseDragForSelection") {
  ResetTextFieldState();
  TestPlatform touch_platform;
  UiWindow touch{MultilineTextFieldApp, touch_platform};
  touch.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  touch.BuildFrame();
  touch.HandlePointerEvent({
      PointerEventType::Down,
      710,
      {20.0F, 38.0F},
      PointerDeviceKind::Touch,
  });
  touch.HandlePointerEvent({
      PointerEventType::Move,
      710,
      {20.0F, 8.0F},
      PointerDeviceKind::Touch,
  });
  REQUIRE(touch.RootNode()->children.front()->scroll_state->offset_y == 20.0F);

  ResetTextFieldState();
  TestPlatform mouse_platform;
  UiWindow mouse{MultilineTextFieldApp, mouse_platform};
  mouse.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  mouse.BuildFrame();
  mouse.HandlePointerEvent({
      PointerEventType::Down,
      711,
      {20.0F, 18.0F},
      PointerDeviceKind::Mouse,
  });
  mouse.HandlePointerEvent({
      PointerEventType::Move,
      711,
      {20.0F, 38.0F},
      PointerDeviceKind::Mouse,
  });
  REQUIRE(mouse.RootNode()->children.front()->scroll_state->offset_y == 0.0F);
  REQUIRE(multiline_text_field_value.Get().selection == TextSelection{1, 4});
}

TEST_CASE("TestMultilineTextFieldSelectionDragScrollsAtViewportEdge") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{MultilineTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();
  runtime.HandlePointerEvent({
      PointerEventType::Down,
      712,
      {20.0F, 18.0F},
      PointerDeviceKind::Mouse,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Move,
      712,
      {20.0F, 72.0F},
      PointerDeviceKind::Mouse,
  });

  REQUIRE(runtime.RootNode()->children.front()->scroll_state->offset_y == 20.0F);
  REQUIRE(multiline_text_field_value.Get().selection.active > 1);
}

} // namespace huxerui::test
