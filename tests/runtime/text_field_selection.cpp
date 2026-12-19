#include "text_field_test_support.h"
#include "internal_access.h"
#include "macros_internal.h"

namespace huxerui::test {
namespace {

ScrollController text_field_scroll;

View TextSelectionOverlayApp() {
  TextFieldStyle style = TextFieldStyle::Default();
  style.caret = Color::Rgb(214, 55, 48);
  ThemeDefinition definition = HuxerThemeDefinition();
  definition.Set(style);
  return Theme {
    std::move(definition),
    ProvideEnvironment(
        TextSelectionMenuLabels{
            .cut = "剪切",
            .copy = "复制",
            .paste = "粘贴",
            .select_all = "全选",
        },
        TextField(TextEditingValue::FromText("alpha beta")).With(huxerui::Frame{180.0F, 40.0F})
    ),
  };
}

View MaterialTextSelectionOverlayApp() {
  return MaterialTheme {
    TextField(TextEditingValue::FromText("alpha beta")).With(huxerui::Frame{180.0F, 40.0F}),
  };
}

View ScrollableTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText("abcdef"));
  auto scroll = UseScrollController();
  TextFieldShared().value = value;
  text_field_scroll = scroll;
  return ScrollView{
      Column{
          TextField(value).OnChanged(
                              [value](const TextEditingValue& changed) mutable { value = changed; }
          ).With(huxerui::Frame{160.0F, 40.0F}),
          Text("Tail").With(huxerui::Frame{160.0F, 200.0F}),
      },
  }
      .Controller(scroll);
}

View OccludedTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText("visible"));
  auto scroll = UseScrollController();
  TextFieldShared().value = value;
  text_field_scroll = scroll;
  return ScrollView{
      Column{
          Spacer{}.With(huxerui::Frame{160.0F, 140.0F}),
          TextField(value).OnChanged(
                              [value](const TextEditingValue& changed) mutable { value = changed; }
          ).With(huxerui::Frame{160.0F, 40.0F}),
          Spacer{}.With(huxerui::Frame{160.0F, 140.0F}),
      },
  }
      .Controller(scroll);
}

const RenderNode* FindRenderNodeById(const RenderNode& node, std::uint64_t id) {
  if (node.id == id) {
    return &node;
  }
  for (const RenderNode* child : node.children) {
    if (child != nullptr) {
      if (const RenderNode* found = FindRenderNodeById(*child, id)) {
        return found;
      }
    }
  }
  return nullptr;
}

void ResetTextFieldState() {
  TextFieldShared().Reset();
  text_field_scroll = ScrollController{};
}

} // namespace

TEST_CASE("TestTextFieldClipboardShortcutsUseEditingActions") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 55.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::A,
      {},
      {.control = true},
  });
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{0, 4});
  REQUIRE(runtime.CanPerformTextEditingAction(TextEditingAction::Copy));

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::X,
      {},
      {.control = true},
  });
  REQUIRE(
      clipboard.text == "a\xF0\x9F\x98\x80"
                        "b"
  );
  REQUIRE(TextFieldShared().value.Get().text.empty());

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::V,
      {},
      {.control = true},
  });
  REQUIRE(TextFieldShared().value.Get().text == *clipboard.text);
}

TEST_CASE("TestTextFieldDragSelectionAndGeometry") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);
  TextFieldPointer(runtime, PointerEventType::Move, 55.0F);
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{1, 4});

  const FlattenedScene& scene = runtime.BuildFrame();
  const auto padding = TextFieldStyle::Default().padding;
  const DrawRectCommand* selection = FindRect(scene, {padding.left + 10.0F, padding.top, 30.0F, 20.0F});
  REQUIRE(selection != nullptr);
  REQUIRE(SolidBrushColor(selection->brush) != nullptr);
  REQUIRE(SolidBrushColor(selection->brush)->alpha == TextFieldStyle::Default().selection.alpha);

  const TextInputGeometry geometry = runtime.QueryTextInputGeometry(1, {1, 4});
  REQUIRE(geometry.result_code == TextInputResultCode::Ok);
  REQUIRE(geometry.caret.x == padding.left + 40.0F);
  REQUIRE(geometry.range_rects.size() == 1);
  REQUIRE(geometry.range_rects.front().x == padding.left + 10.0F);
  REQUIRE(geometry.range_rects.front().y == padding.top);
  REQUIRE(geometry.range_rects.front().width == 30.0F);
  REQUIRE(geometry.range_rects.front().height == 20.0F);

  const TextInputPositionResult position = runtime.QueryTextInputPosition(1, {padding.left + 35.0F, 20.0F});
  REQUIRE(position.result_code == TextInputResultCode::Ok);
  REQUIRE(position.position.offset == 4);
}

TEST_CASE("TestTextFieldSelectionOverlayUsesThemeAndLocalizedLabels") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{TextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      701,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  platform.AdvanceTime(0.5);
  const FlattenedScene& overlay = runtime.BuildFrame();
  const DrawTextCommand* copy = FindText(overlay, "复制");
  REQUIRE(copy != nullptr);
  const MenuStyle menu_style = ThemeDefinitionValue<MenuStyle>(HuxerThemeDefinition());
  REQUIRE(std::ranges::any_of(overlay.Commands(), [&menu_style](const PaintCommand& command) {
    const auto* shadow = std::get_if<DrawShadowCommand>(&command);
    return shadow != nullptr && shadow->color == menu_style.surface.shadow->color &&
           shadow->blur_radius == menu_style.surface.shadow->blur_radius &&
           shadow->corner_radius == menu_style.surface.corner_radii->top_left;
  }));
  const std::size_t themed_handles = std::ranges::count_if(overlay.Commands(), [](const PaintCommand& command) {
    const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
    return circle != nullptr && circle->color.red == Color::Rgb(214, 55, 48).red &&
           circle->color.green == Color::Rgb(214, 55, 48).green;
  });
  REQUIRE(themed_handles == 2);

  const RenderFrame& first_render_frame = runtime.LastCommit().render_frame;
  REQUIRE(first_render_frame.scene.root != nullptr);
  const RenderNode* selection_overlay = FindRenderNodeById(*first_render_frame.scene.root, 0);
  REQUIRE(selection_overlay != nullptr);
  const std::uint64_t overlay_revision = selection_overlay->revision;
  const RenderFrame& stable_frame = runtime.BuildRenderFrame();
  selection_overlay = FindRenderNodeById(*stable_frame.scene.root, 0);
  REQUIRE(selection_overlay != nullptr);
  REQUIRE(selection_overlay->revision == overlay_revision);

  const Point copy_center{
      copy->rect.x + copy->rect.width * 0.5F,
      copy->rect.y + copy->rect.height * 0.5F,
  };
  runtime.HandlePointerEvent({
      PointerEventType::Down,
      702,
      copy_center,
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      702,
      copy_center,
      PointerDeviceKind::Touch,
  });
  REQUIRE(clipboard.text == "alpha");

  const FlattenedScene& feedback = runtime.BuildFrame();
  REQUIRE(FindText(feedback, "复制") != nullptr);
  REQUIRE(menu_style.item_indication.press.has_value());
  REQUIRE(menu_style.item_indication.press->fill.has_value());
  const Brush* pressed_brush = std::get_if<Brush>(&menu_style.item_indication.press->fill->Get());
  REQUIRE(pressed_brush != nullptr);
  const Color* pressed = std::get_if<Color>(&pressed_brush->Get());
  REQUIRE(pressed != nullptr);
  REQUIRE(FindRectWithColor(feedback, *pressed) != nullptr);

  platform.AdvanceTime(0.3);
  const FlattenedScene& dismissed = runtime.BuildFrame();
  REQUIRE(FindText(dismissed, "复制") == nullptr);
  REQUIRE(std::ranges::none_of(dismissed.Commands(), [](const PaintCommand& command) {
    const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
    return circle != nullptr && circle->color.red == Color::Rgb(214, 55, 48).red &&
           circle->color.green == Color::Rgb(214, 55, 48).green;
  }));
}

TEST_CASE("TestTextSelectionOverlayKeepsSelectionActionsAfterSelectAll") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  UiWindow runtime{TextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      703,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  platform.AdvanceTime(0.5);
  const DrawTextCommand* select_all = FindText(runtime.BuildFrame(), "全选");
  REQUIRE(select_all != nullptr);
  const Point select_all_center{
      select_all->rect.x + select_all->rect.width * 0.5F,
      select_all->rect.y + select_all->rect.height * 0.5F,
  };

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      704,
      select_all_center,
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      704,
      select_all_center,
      PointerDeviceKind::Touch,
  });
  REQUIRE(runtime.QueryTextInputContext(1, 0, 10).selection == TextSelection{0, 10});

  const FlattenedScene& updated = runtime.BuildFrame();
  REQUIRE(FindText(updated, "全选") == nullptr);
  REQUIRE(FindText(updated, "复制") != nullptr);
  const std::size_t selection_handles =
      std::ranges::count_if(updated.Commands(), [](const PaintCommand& command) {
        const auto* circle = std::get_if<DrawCircleCommand>(&command);
        return circle != nullptr && circle->radius == 6.0F;
      });
  REQUIRE(selection_handles == 2);
}

TEST_CASE("TestTextSelectionOverlayHandlesBackBeforePlatformFallback") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  UiWindow runtime{TextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      709,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  platform.AdvanceTime(0.5);
  const FlattenedScene& shown = runtime.BuildFrame();
  REQUIRE(FindText(shown, "复制") != nullptr);

  REQUIRE(runtime.HandleBack());
  const FlattenedScene& dismissed = runtime.BuildFrame();
  REQUIRE(FindText(dismissed, "复制") == nullptr);
}

TEST_CASE("TestTextFieldSelectionHandleDragExtendsSelection") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  UiWindow runtime{TextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      710,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  platform.AdvanceTime(0.5);
  const FlattenedScene& overlay = runtime.BuildFrame();
  std::vector<Point> handles;
  for (const PaintCommand& command : overlay.Commands()) {
    const auto* circle = std::get_if<DrawCircleCommand>(&command);
    if (circle != nullptr && circle->radius == 6.0F) {
      handles.push_back(circle->center);
    }
  }
  REQUIRE(handles.size() == 2);
  const Point end_handle = *std::ranges::max_element(handles, {}, &Point::x);

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      711,
      end_handle,
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Move,
      711,
      {end_handle.x + 40.0F, end_handle.y},
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      711,
      {end_handle.x + 40.0F, end_handle.y},
      PointerDeviceKind::Touch,
  });

  const TextSelection selection = runtime.QueryTextInputContext(1, 0, 10).selection;
  REQUIRE(selection.Range().start == 0);
  REQUIRE(selection.Range().end > 5);
}

TEST_CASE("TestEmptyTextFieldLongPressShowsPasteAtCaret") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  clipboard.text = "pasted";
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{EmptyTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      703,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  platform.AdvanceTime(0.5);
  const FlattenedScene& overlay = runtime.BuildFrame();
  const DrawTextCommand* paste = FindText(overlay, "Paste");
  REQUIRE(paste != nullptr);
  REQUIRE(std::ranges::none_of(overlay.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<huxerui::DrawCircleCommand>(command);
  }));

  const Point paste_center{
      paste->rect.x + paste->rect.width * 0.5F,
      paste->rect.y + paste->rect.height * 0.5F,
  };
  runtime.HandlePointerEvent({
      PointerEventType::Down,
      704,
      paste_center,
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      704,
      paste_center,
      PointerDeviceKind::Touch,
  });
  REQUIRE(runtime.QueryTextInputContext(1, 0, 6).text == "pasted");
}

TEST_CASE("TestMaterialTextSelectionMenuKeepsRippleThroughDismissal") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{MaterialTextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      705,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  platform.AdvanceTime(0.5);
  const DrawTextCommand* copy = FindText(runtime.BuildFrame(), "Copy");
  REQUIRE(copy != nullptr);
  const Point copy_center{
      copy->rect.x + copy->rect.width * 0.5F,
      copy->rect.y + copy->rect.height * 0.5F,
  };
  runtime.HandlePointerEvent({
      PointerEventType::Down,
      706,
      copy_center,
      PointerDeviceKind::Touch,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(0.05);
  const FlattenedScene& pressed = runtime.BuildFrame();
  const MenuStyle material_menu = ThemeDefinitionValue<MenuStyle>(MaterialThemeDefinition());
  REQUIRE(material_menu.item_indication.ripple.has_value());
  const Color expected_ripple = material_menu.item_indication.ripple->color;
  REQUIRE(std::ranges::any_of(pressed.Commands(), [expected_ripple](const PaintCommand& command) {
    const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
    return circle != nullptr && circle->radius > 0.0F && circle->color.red == expected_ripple.red &&
           circle->color.green == expected_ripple.green && circle->color.blue == expected_ripple.blue &&
           circle->color.alpha == expected_ripple.alpha;
  }));

  runtime.HandlePointerEvent({
      PointerEventType::Up,
      706,
      copy_center,
      PointerDeviceKind::Touch,
  });
  REQUIRE(clipboard.text == "alpha");
  runtime.BuildFrame();
  platform.AdvanceTime(0.05);
  const FlattenedScene& released = runtime.BuildFrame();
  REQUIRE(FindText(released, "Copy") != nullptr);
  REQUIRE(std::ranges::any_of(released.Commands(), [expected_ripple](const PaintCommand& command) {
    const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
    return circle != nullptr && circle->color.red == expected_ripple.red &&
           circle->color.green == expected_ripple.green && circle->color.blue == expected_ripple.blue &&
           circle->color.alpha > 0.0F && circle->color.alpha < expected_ripple.alpha;
  }));

  platform.AdvanceTime(0.3);
  REQUIRE(FindText(runtime.BuildFrame(), "Copy") == nullptr);
}

TEST_CASE("TestTextSelectionCanceledLongPressCannotFocusOrPublishAnOverlay") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  platform.platform_clipboard = &clipboard;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{TextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  SECTION("Platform cancellation removes the pending recognizer") {
    runtime.HandlePointerEvent({PointerEventType::Cancel, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  }
  SECTION("Movement beyond slop removes the pending deadline") {
    runtime.HandlePointerEvent({PointerEventType::Move, 707, {60.0F, 20.0F}, PointerDeviceKind::Touch});
  }
  platform.AdvanceTime(0.6);
  REQUIRE(FindText(runtime.BuildFrame(), "复制") == nullptr);
  REQUIRE(text_input.started_sessions.empty());
  runtime.HandlePointerEvent({PointerEventType::Cancel, 707, {60.0F, 20.0F}, PointerDeviceKind::Touch});

  runtime.HandlePointerEvent({PointerEventType::Down, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.6);
  REQUIRE(FindText(runtime.BuildFrame(), "复制") != nullptr);
  REQUIRE(text_input.started_sessions.size() == 1);
  REQUIRE(runtime.QueryTextInputContext(1, 0, 10).selection == TextSelection{0, 5});
}

TEST_CASE("TestTextSelectionLongPressRevalidatesAfterStartingNativeInput") {
  TextFieldPlatformInput text_input;
  MemoryClipboard clipboard;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  platform.platform_clipboard = &clipboard;
  UiWindow runtime{TextSelectionOverlayApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();
  bool reuse_pointer = false;
  SECTION("The native callback cancels the pending sequence") {}
  SECTION("The native callback replaces the sequence with the same pointer id") {
    reuse_pointer = true;
  }
  text_input.on_start = [&] {
    runtime.HandlePointerEvent({PointerEventType::Cancel, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
    if (reuse_pointer) {
      runtime.HandlePointerEvent({PointerEventType::Down, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
    }
  };

  runtime.HandlePointerEvent({PointerEventType::Down, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.6);
  REQUIRE(FindText(runtime.BuildFrame(), "复制") == nullptr);
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(runtime.QueryTextInputContext(1, 0, 10).selection.IsCollapsed());
  if (reuse_pointer) {
    platform.AdvanceTime(0.6);
    REQUIRE(FindText(runtime.BuildFrame(), "复制") != nullptr);
    REQUIRE(runtime.QueryTextInputContext(1, 0, 10).selection == TextSelection{0, 5});
  }
}

TEST_CASE("TestTextSelectionAcceptanceRevalidatesAfterCancelingCompetitors") {
  auto on_cancel = std::make_shared<std::function<void()>>();
  TestPlatform platform;
  MemoryClipboard clipboard;
  platform.platform_clipboard = &clipboard;
  platform.platform_resources = BuiltinTestResources();
  AppOptions options{.show_debug_overlay = false};
  options.window_hooks.push_back([on_cancel](WindowContext& root) { root.Provide(on_cancel); });
  UiWindow runtime{
      []() -> View {
        const auto callback = UseService<std::function<void()>>();
        return Column {
          TextField(TextEditingValue::FromText("alpha beta"))
              .With(huxerui::Frame{180.0F, 40.0F})
              .On<ViewEvents::PointerIntercept>([callback](const PointerEvent& event) {
                if (event.type == PointerEventType::Cancel) {
                  if (auto action = std::exchange(*callback, {})) {
                    action();
                  }
                }
                return false;
              })
              .On<ViewEvents::Pointer>([callback](const PointerEvent& event) {
                if (event.type == PointerEventType::Cancel) {
                  if (auto action = std::exchange(*callback, {})) {
                    action();
                  }
                }
              }),
          TextField(TextEditingValue::FromText("second field")).With(huxerui::Frame{180.0F, 40.0F}),
        };
      },
      platform,
      std::move(options),
  };
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();
  bool canceled = false;
  bool double_tap = false;
  TextInputSessionId expected_session = 1;
  SECTION("A cancellation callback redirects focus") {
    expected_session = 2;
    *on_cancel = [&] {
      canceled = true;
      runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab});
    };
  }
  SECTION("A cancellation callback ends the pointer sequence") {
    SECTION("Long press") {}
    SECTION("Double tap") {
      double_tap = true;
    }
    *on_cancel = [&] {
      canceled = true;
      runtime.HandlePointerEvent({PointerEventType::Cancel, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
    };
  }

  if (double_tap) {
    runtime.HandlePointerEvent({PointerEventType::Down, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
    platform.AdvanceTime(0.2);
  }
  runtime.HandlePointerEvent({PointerEventType::Down, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  if (double_tap) {
    runtime.HandlePointerEvent({PointerEventType::Up, 707, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  } else {
    platform.AdvanceTime(0.6);
  }
  REQUIRE(FindText(runtime.BuildFrame(), "Copy") == nullptr);
  REQUIRE(canceled);
  const TextInputContext context = runtime.QueryTextInputContext(expected_session, 0, 12);
  REQUIRE(context.result_code == TextInputResultCode::Ok);
  REQUIRE(context.selection.IsCollapsed());
}

TEST_CASE("TestTextSelectionCanceledDoubleTapRetiresOnlyReleasedSequences") {
  std::optional<LayerController> layers;
  auto clicks = std::make_shared<int>(0);
  std::function<void()> on_cancel;
  AppOptions options{.show_debug_overlay = false};
  options.window_hooks.push_back([&layers, clicks](WindowContext& root) {
    layers = root.Layers();
    root.Provide(clicks);
  });
  TestPlatform platform;
  UiWindow runtime{
      []() -> View {
        const auto count = UseService<int>();
        return Button("Background").OnClick([count] { ++*count; }).With(huxerui::Frame{180.0F, 40.0F});
      },
      platform,
      std::move(options),
  };
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();
  REQUIRE(layers.has_value());
  const LayerId layer = layers->Attach({}, [&on_cancel] {
    return TextField(TextEditingValue::FromText("alpha beta"))
        .With(huxerui::Frame{180.0F, 40.0F})
        .On<ViewEvents::Pointer>([&on_cancel](const PointerEvent& event) {
          if (event.type == PointerEventType::Cancel) {
            if (auto action = std::exchange(on_cancel, {})) {
              action();
            }
          }
        });
  });
  runtime.BuildFrame();
  constexpr Point position{20.0F, 20.0F};
  runtime.HandlePointerEvent({PointerEventType::Down, 707, position, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 707, position, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.2);

  bool replaced = false;
  SECTION("Layer dismissal retires the released sequence") {}
  SECTION("A replacement Down with the same pointer id stays active") {
    replaced = true;
  }
  bool dismissed = false;
  on_cancel = [&] {
    dismissed = layers->Dismiss(layer);
    if (replaced) {
      runtime.HandlePointerEvent({PointerEventType::Cancel, 707, position, PointerDeviceKind::Touch});
      runtime.BuildFrame();
      runtime.HandlePointerEvent({PointerEventType::Down, 707, position, PointerDeviceKind::Touch});
    }
  };
  runtime.HandlePointerEvent({PointerEventType::Down, 707, position, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 707, position, PointerDeviceKind::Touch});
  REQUIRE(dismissed);
  REQUIRE(*clicks == 0);
  runtime.BuildFrame();
  if (!replaced) {
    runtime.HandlePointerEvent({PointerEventType::Down, 707, position, PointerDeviceKind::Touch});
  }
  runtime.HandlePointerEvent({PointerEventType::Up, 707, position, PointerDeviceKind::Touch});
  REQUIRE(*clicks == 1);
}

TEST_CASE("TestTextFieldDoubleClickAndDoubleTapSelectWords") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow mouse{TextSelectionOverlayApp, platform};
  mouse.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  mouse.BuildFrame();
  ClickAt(mouse, {70.0F, 20.0F}, 707);
  platform.AdvanceTime(0.2);
  mouse.HandlePointerEvent({
      PointerEventType::Down,
      708,
      {70.0F, 20.0F},
      PointerDeviceKind::Mouse,
  });
  REQUIRE(mouse.QueryTextInputContext(1, 0, 10).selection == TextSelection{6, 10});
  REQUIRE(FindText(mouse.BuildFrame(), "复制") == nullptr);

  MemoryClipboard touch_clipboard;
  TestPlatform touch_platform;
  touch_platform.platform_clipboard = &touch_clipboard;
  UiWindow touch{TextSelectionOverlayApp, touch_platform};
  touch.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  touch.BuildFrame();
  touch.HandlePointerEvent({
      PointerEventType::Down,
      708,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  touch.HandlePointerEvent({
      PointerEventType::Up,
      708,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  touch_platform.AdvanceTime(0.2);
  touch.HandlePointerEvent({
      PointerEventType::Down,
      709,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  touch.HandlePointerEvent({
      PointerEventType::Up,
      709,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  const TextSelection double_tap_selection = touch.QueryTextInputContext(1, 0, 10).selection;
  REQUIRE(double_tap_selection == TextSelection{0, 5});
  REQUIRE(FindText(touch.BuildFrame(), "复制") != nullptr);
}

TEST_CASE("TestTextFieldTouchTapCancelsRangeThroughOneControlledUpdate") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();
  TextFieldShared().value = TextEditingValue::FromText("alpha beta");
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Down, 851, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 851, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  REQUIRE(runtime.PerformTextEditingAction(TextEditingAction::SelectAll));
  runtime.BuildFrame();
  TextFieldShared().changes.clear();

  Point target{220.0F, 100.0F};
  bool inside = false;
  SECTION("Outside tap collapses to the active endpoint") {}
  SECTION("Inside tap places the caret without a second update") {
    target = {60.0F, 20.0F};
    inside = true;
  }
  runtime.HandlePointerEvent({PointerEventType::Down, 852, target, PointerDeviceKind::Touch});
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{0, 10});
  REQUIRE(TextFieldShared().changes.empty());
  runtime.HandlePointerEvent({PointerEventType::Up, 852, target, PointerDeviceKind::Touch});
  REQUIRE(TextFieldShared().changes.size() == 1);
  REQUIRE(TextFieldShared().value.Get().text == "alpha beta");
  REQUIRE(TextFieldShared().value.Get().selection.IsCollapsed());
  if (inside) {
    REQUIRE(TextFieldShared().value.Get().selection.active < 10);
  } else {
    REQUIRE(TextFieldShared().value.Get().selection == TextSelection{10, 10});
  }
}

TEST_CASE("TestTextFieldImeCommandsAndAuthoritativeReplacement") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 55.0F);

  TextInputCommand begin;
  begin.kind = TextInputCommandKind::BeginComposition;
  begin.target = TextRange{4, 4};
  TextInputCommand update;
  update.kind = TextInputCommandKind::UpdateComposition;
  update.text = "x";
  update.selection_after = TextSelection{5, 5};
  const TextInputApplyResult applied = runtime.HandleTextInputCommands({
      1,
      {begin, update},
  });
  REQUIRE(applied.result_code == TextInputResultCode::Ok);
  REQUIRE(
      TextFieldShared().value.Get().text == "a\xF0\x9F\x98\x80"
                                     "bx"
  );
  REQUIRE(TextFieldShared().value.Get().composition == TextRange{4, 5});

  runtime.BuildFrame();
  REQUIRE(text_input.restarted_sessions.empty());
  REQUIRE(runtime.QueryTextInputContext(1, 0, 5).composition == TextRange{4, 5});

  TextFieldShared().value = TextEditingValue::FromText("server");
  runtime.BuildFrame();
  REQUIRE(text_input.restarted_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(text_input.restarted_states.back().selection == TextSelection{6, 6});
  REQUIRE(runtime.QueryTextInputContext(1, 0, 6).text == "server");
}

TEST_CASE("TestTextFieldPointerSelectionYieldsToParentScroll") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{ScrollableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);
  TextFieldPointer(runtime, PointerEventType::Move, 20.0F, -20.0F);
  TextFieldPointer(runtime, PointerEventType::Move, 55.0F, -40.0F);
  runtime.BuildFrame();

  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{1, 1});
  REQUIRE(text_field_scroll.Metrics().offset > 0.0F);
}

TEST_CASE("TestFocusedSingleLineTextFieldAllowsAncestorWheelScrollUntilEditingResumes") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{ScrollableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);
  TextFieldPointer(runtime, PointerEventType::Up, 20.0F);
  runtime.BuildFrame();

  runtime.HandleScrollInput({
      {20.0F, 20.0F},
      0.0F,
      60.0F,
  });
  runtime.BuildFrame();
  REQUIRE(text_field_scroll.Metrics().offset == 60.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Home,
  });
  runtime.BuildFrame();
  REQUIRE(text_field_scroll.Metrics().offset < 60.0F);
}

TEST_CASE("TestTouchMovementDoesNotFocusANonScrollableTextField") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 719, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 719, {40.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 719, {20.0F, 20.0F}, PointerDeviceKind::Touch});

  REQUIRE(text_input.started_sessions.empty());
  REQUIRE(text_input.show_requests.empty());
}

TEST_CASE("TestTouchScrollOverTextFieldDoesNotFocusOrStartTextInput") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{ScrollableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      720,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  REQUIRE(text_input.started_sessions.empty());
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{6, 6});

  runtime.HandlePointerEvent({
      PointerEventType::Move,
      720,
      {20.0F, -20.0F},
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      720,
      {20.0F, -20.0F},
      PointerDeviceKind::Touch,
  });

  REQUIRE(text_input.started_sessions.empty());
  REQUIRE(text_input.show_requests.empty());
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{6, 6});
  REQUIRE(text_field_scroll.Metrics().offset > 0.0F);
}

TEST_CASE("A touch that stops momentum preserves text focus, selection and keyboard state") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{ScrollableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200, 80}});
  runtime.BuildFrame();
  const auto tap = [&](Point position) {
    runtime.HandlePointerEvent({PointerEventType::Down, 1, position, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 1, position, PointerDeviceKind::Touch});
  };
  const bool focused = GENERATE(false, true);
  if (focused) {
    tap({50, 20});
    runtime.BuildFrame();
    platform.AdvanceTime(0.5);
    REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  }
  const auto selection = TextFieldShared().value.Get().selection;
  const auto requests = text_input.show_requests.size();
  runtime.HandlePointerEvent({PointerEventType::Down, 2, {20, 70}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent({PointerEventType::Move, 2, {20, 60}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 2, {20, 60}, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();
  REQUIRE(text_field_scroll.Offset() > 10);

  tap({20, 10});
  REQUIRE(text_input.started_sessions.empty() == !focused);
  REQUIRE(text_input.stopped_sessions.empty());
  REQUIRE(text_input.show_requests.size() == requests);
  REQUIRE(TextFieldShared().value.Get().selection == selection);

  tap({20, 10});
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(text_input.show_requests.size() == requests + 1);
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{1, 1});
}

TEST_CASE("TestTouchTapStartsTextInputOnReleaseAndRetapRequestsKeyboard") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{ScrollableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      721,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  REQUIRE(text_input.started_sessions.empty());
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      721,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(text_input.started_states.back().selection == TextSelection{1, 1});
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1});

  platform.AdvanceTime(0.5);
  runtime.HandlePointerEvent({
      PointerEventType::Down,
      722,
      {30.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1});
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      722,
      {30.0F, 20.0F},
      PointerDeviceKind::Touch,
  });

  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1, 1});
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{2, 2});
}

TEST_CASE("PreventFocusChange keeps the editor session and composition across toolbar presses") {
  const auto device = GENERATE(PointerDeviceKind::Touch, PointerDeviceKind::Mouse, PointerDeviceKind::Pen);
  static State<TextEditingValue> editing;
  static std::optional<WindowHandle> window;
  static int clicks;
  clicks = 0;
  TextFieldPlatformInput input;
  TestPlatform platform;
  platform.platform_text_input = &input;
  UiWindow runtime{[]() -> View {
    window = UseWindow();
    editing = UseState(TextEditingValue{});
    return Column {
      TextField(editing)
          .OnChanged([](const TextEditingValue& value) { editing = value; })
          .With(huxerui::Frame{300, 60}),
      Row {
        Button("Undo").OnClick([] { ++clicks; }).With(huxerui::Frame{80, 60}),
        Text("Redo").OnClick([] { ++clicks; }).With(huxerui::Frame{80, 60}, Focusable(false)),
        TextField(TextEditingValue::FromText("Search")).With(huxerui::Frame{140, 60}, PreventFocusChange(false)),
      }.With(PreventFocusChange{}),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {300, 120}});
  runtime.BuildFrame();
  const auto press = [&](Point point, PointerEventType end = PointerEventType::Up) {
    runtime.HandlePointerEvent({PointerEventType::Down, 1, point, device});
    runtime.HandlePointerEvent({end, 1, point, device});
    runtime.BuildFrame();
  };
  press({30, 30});
  REQUIRE(input.started_sessions == std::vector<TextInputSessionId>{1});
  TextInputCommand preedit;
  preedit.kind = TextInputCommandKind::UpdateComposition;
  preedit.text = "nihao";
  preedit.selection_after = TextSelection{4, 1};
  REQUIRE(runtime.HandleTextInputCommands({1, {preedit}}).result_code == TextInputResultCode::Ok);
  runtime.BuildFrame();
  const TextEditingValue before = editing;
  REQUIRE(before.composition.has_value());
  REQUIRE(before.selection == TextSelection{4, 1});

  press({40, 90}, PointerEventType::Cancel);
  REQUIRE(clicks == 0);
  press({40, 90});
  REQUIRE(clicks == 1);
  window->HideKeyboard();
  press({120, 90});
  REQUIRE(clicks == 2);
  REQUIRE(editing.Get() == before);
  REQUIRE(input.stopped_sessions.empty());
  REQUIRE(input.restarted_sessions.empty());
  REQUIRE(input.show_requests == std::vector<TextInputSessionId>{1});

  TextInputCommand commit;
  commit.kind = TextInputCommandKind::CommitText;
  commit.text = "你好";
  REQUIRE(runtime.HandleTextInputCommands({1, {commit}}).result_code == TextInputResultCode::Ok);
  REQUIRE(editing->text == "你好");
  REQUIRE_FALSE(editing->composition.has_value());
  press({210, 90});
  REQUIRE(input.stopped_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(input.started_sessions == std::vector<TextInputSessionId>{1, 2});
}

TEST_CASE("PreventFocusChange blocks deferred long press focus and automatic keyboard requests") {
  static State<bool> prevent;
  static std::optional<ViewHandle> field;
  TextFieldPlatformInput input;
  TestPlatform platform;
  platform.platform_text_input = &input;
  UiWindow runtime{[]() -> View {
    prevent = UseState(false);
    field = UseViewHandle();
    return TextField(TextEditingValue::FromText("alpha beta"))
        .With(huxerui::Frame{180, 40}, *field, PreventFocusChange(prevent));
  }, platform};
  runtime.SetWindowMetrics({.viewport = {180, 40}});
  runtime.BuildFrame();
  const Point point{20, 20};
  runtime.HandlePointerEvent({PointerEventType::Down, 1, point, PointerDeviceKind::Touch});
  prevent = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.6);
  runtime.BuildFrame();
  REQUIRE(input.started_sessions.empty());
  runtime.HandlePointerEvent({PointerEventType::Up, 1, point, PointerDeviceKind::Touch});
  REQUIRE(input.started_sessions.empty());

  REQUIRE(field->RequestFocus());
  REQUIRE(input.show_requests == std::vector<TextInputSessionId>{1});
  ClickAt(runtime, point);
  REQUIRE(input.show_requests == std::vector<TextInputSessionId>{1});
  platform.AdvanceTime(0.5);
  prevent = false;
  runtime.BuildFrame();
  ClickAt(runtime, point);
  REQUIRE(input.show_requests == std::vector<TextInputSessionId>{1, 1});
}

TEST_CASE("TestTouchDragOverFocusedTextFieldDoesNotRequestKeyboard") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{ScrollableTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      723,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      723,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});

  runtime.HandlePointerEvent({
      PointerEventType::Down,
      724,
      {20.0F, 20.0F},
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Move,
      724,
      {20.0F, -20.0F},
      PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      724,
      {20.0F, -20.0F},
      PointerDeviceKind::Touch,
  });
  runtime.BuildFrame();

  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1});
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{1, 1});
  REQUIRE(text_field_scroll.Metrics().offset > 0.0F);
}

TEST_CASE("A click on an already focused TextField requests the keyboard after release") {
  class PointerPlatform final : public TestPlatform {
  public:
    GestureSettings GestureDefaults() const noexcept override {
      return {.pointer_slop = pointer_slop};
    }

    float pointer_slop = 0.0F;
  };

  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  PointerPlatform platform;
  platform.pointer_slop = GENERATE(0.0F, GestureSettings{}.pointer_slop);
  platform.platform_text_input = &text_input;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 1, {20.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {20.0F, 20.0F}});
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1});

  platform.AdvanceTime(0.5);
  runtime.HandlePointerEvent({PointerEventType::Down, 2, {20.0F, 20.0F}});
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1});
  runtime.HandlePointerEvent({PointerEventType::Move, 2, {20.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 2, {20.0F, 20.0F}});
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1, 1});

  platform.AdvanceTime(0.5);
  runtime.HandlePointerEvent({PointerEventType::Down, 3, {20.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Move, 3, {65.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 3, {20.0F, 20.0F}});
  REQUIRE(text_input.show_requests == std::vector<TextInputSessionId>{1, 1});
}

TEST_CASE("TestTextFieldScrollsIntoReducedViewport") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{OccludedTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 160.0F);
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  REQUIRE(text_field_scroll.Metrics().offset > 0.0F);
  const TextInputGeometry geometry = runtime.QueryTextInputGeometry(1, {7, 7});
  REQUIRE(geometry.result_code == TextInputResultCode::Ok);
  REQUIRE(geometry.caret.y + geometry.caret.height <= 72.0F);
}

} // namespace huxerui::test
