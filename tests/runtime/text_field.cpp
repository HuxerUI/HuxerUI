#include "text_field_test_support.h"
#include "internal_access.h"
#include "image_test_support.h"
#include "graphics/path_internal.h"
#include "macros_internal.h"

namespace huxerui::test {
namespace {

int text_field_trailing_icon_clicks = 0;
State<bool> password_visible;
State<TextEditingValue> secure_text_field_value;
State<bool> text_field_offset;
State<bool> text_field_dark_theme;
State<bool> text_field_shaping_locale;
TextInputAction submission_action = TextInputAction::Default;
int first_action_submissions = 0;
int second_action_submissions = 0;

class RecordingTextLayoutPlatform final : public TestPlatform {
public:
  std::unique_ptr<detail::TextLayoutBackend> CreatePlatformTextLayout(
      const huxerui::AttributedText& text, const TextStyle& style,
      float max_width, const TextLayoutOptions& options) override {
    if (text.PlainText() == "Centered value that overflows the editor" && options.align == TextAlign::Center) {
      centered_layout_width = max_width;
    }
    return TestPlatform::CreatePlatformTextLayout(text, style, max_width, options);
  }

  float centered_layout_width = std::numeric_limits<float>::infinity();
};

class ShapingTextLayoutPlatform final : public TestPlatform {
public:
  struct LayoutRequest {
    std::string text;
    TextLayoutOptions options;
  };

  std::unique_ptr<detail::TextLayoutBackend> CreatePlatformTextLayout(
      const huxerui::AttributedText& text, const TextStyle& style,
      float max_width, const TextLayoutOptions& options) override {
    requests.push_back({text.PlainText(), options});
    return TestPlatform::CreatePlatformTextLayout(text, style, max_width, options);
  }

  std::vector<LayoutRequest> requests;
};

View TextFieldShapingApp() {
  auto alternate_locale = UseState(false);
  text_field_shaping_locale = alternate_locale;
  const Locale inherited_locale = Locale::FromLanguageTag(alternate_locale.Get() ? "de-DE" : "zh-Hant-TW");
  return Column {
    ProvideEnvironment(
        inherited_locale,
        Column {
          TextField(TextEditingValue::FromText("inherited value"))
              .Label("inherited label")
              .Placeholder("inherited placeholder")
              .Validation(ValidationResult::Invalid("inherited validation"))
              .With(huxerui::Frame{260.0F, 96.0F}),
          TextField(TextEditingValue::FromText(""))
              .Placeholder("inherited painted placeholder")
              .With(huxerui::Frame{260.0F, 72.0F}),
        }
    ),
    ProvideEnvironment(
        Locale::FromLanguageTag("ar-EG"),
        TextField(TextEditingValue::FromText(""))
            .Placeholder("explicit placeholder")
            .Validation(ValidationResult::Invalid("explicit validation"))
            .Shaping({.direction = TextDirection::RightToLeft, .locale = "fa-IR"})
            .With(huxerui::Frame{260.0F, 96.0F})
    ),
  };
}

View IndependentPlaceholderFontApp() {
  TextFieldStyle style = TextFieldStyle::Default();
  style.text_style.font = Font::System(18.0F);
  style.placeholder_style.font = Font::Monospace(11.0F).WithWeight(FontWeight::Bold);
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    TextField(TextEditingValue::FromText("")).Placeholder("Independent").With(huxerui::Frame{160.0F, 40.0F}),
  };
}

View DefaultVariantTextFieldStyleApp() {
  TextFieldStyle style = TextFieldStyle::Default();
  style.variant = TextFieldVariant::Filled;
  style.filled.background = Color::Rgb(38, 50, 56);
  style.filled.minimum_height = 52.0F;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    Column {
      TextField(TextEditingValue::FromText("Value")).With(huxerui::Frame{.width = 160.0F}),
    },
  };
}

View OffsetTextFieldApp() {
  auto offset = UseState(false);
  text_field_offset = offset;
  return Stack{
      TextField(TextEditingValue::FromText("moving"))
          .With(huxerui::Frame{160.0F, 40.0F}, Offset{Point{offset.Get() ? 40.0F : 0.0F, 0.0F}}),
  };
}

View InvalidTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText(""));
  TextFieldShared().value = value;
  return Stack {
      TextField(value)
          .Placeholder("Email")
          .Validation(Validate(value.Get().text, Required("Email is required")))
          .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
          .With(huxerui::Frame{.width = 160.0F}),
  };
}

View MaterialSecureInvalidTextFieldApp() {
  return MaterialTheme {
    Column {
      TextField(TextEditingValue::FromText(""))
          .Secure()
          .Placeholder("Password")
          .Validation(ValidationResult::Invalid("Password is required"))
          .With(huxerui::Frame{.width = 160.0F}),
    },
  };
}

View MaterialEmptyTextFieldApp() {
  return MaterialTheme {
    TextField(TextEditingValue::FromText(""))
        .Placeholder("Material placeholder")
        .With(huxerui::Frame{.width = 160.0F}),
  };
}

View MaterialLabeledTextFieldApp() {
  return MaterialTheme {
    Column {
      TextField(TextEditingValue::FromText(""))
          .Label("Email")
          .Placeholder("name@example.com")
          .With(huxerui::Frame{.width = 160.0F}),
    },
  };
}

View MaterialOutlinedLabeledTextFieldApp() {
  return MaterialTheme {
    Column {
      TextField(TextEditingValue::FromText("Value"))
          .Label("Email")
          .Variant(TextFieldVariant::Outlined)
          .With(huxerui::Frame{.width = 160.0F}),
    },
  };
}

View MaterialStandardLabeledTextFieldApp() {
  return MaterialTheme {
    Column {
      TextField(TextEditingValue::FromText("Value"))
          .Label("Email")
          .Variant(TextFieldVariant::Standard)
          .With(huxerui::Frame{.width = 160.0F}),
    },
  };
}

ImageAsset TextFieldRasterIcon() {
  static const ImageAsset icon = ImageAsset::FromEncoded(MakeTestPng(20, 10));
  return icon;
}

VectorAsset TextFieldVectorIcon() {
  static const VectorAsset icon = VectorAsset::Create({10.0F, 10.0F}, [](VectorBuilder& builder) {
    Path path;
    path.MoveTo({1.0F, 1.0F}).LineTo({9.0F, 5.0F}).LineTo({1.0F, 9.0F}).Close();
    builder.FillPath(std::move(path), Color::Black());
  });
  return icon;
}

View FlatLabeledIconTextFieldApp() {
  return Column {
    TextField(TextEditingValue::FromText("Value"))
        .Label("Account")
        .Placeholder("Placeholder")
        .LeadingIcon(TextFieldRasterIcon())
        .TrailingIcon(TextFieldVectorIcon())
        .With(huxerui::Frame{.width = 180.0F}),
  };
}

View InteractiveTrailingIconTextFieldApp() {
  auto visible = UseState(false);
  password_visible = visible;
  return TextField(TextEditingValue::FromText("secret"))
      .Label("Password")
      .TrailingIcon(TextFieldVectorIcon(), visible.Get() ? "Hide password" : "Show password")
      .Secure(!visible.Get())
      .OnTrailingIconClick([visible]() mutable {
        ++text_field_trailing_icon_clicks;
        visible = !visible.Get();
      })
      .With(huxerui::Frame{180.0F, 40.0F});
}

View DisabledTrailingIconTextFieldApp() {
  return TextField(TextEditingValue::FromText("secret"))
      .Label("Password")
      .TrailingIcon(TextFieldVectorIcon(), "Show password")
      .Secure()
      .OnTrailingIconClick([] { ++text_field_trailing_icon_clicks; })
      .With(huxerui::Frame{180.0F, 40.0F}, Enabled(false));
}

View FlatLabeledTextFieldApp() {
  return Column {
    TextField(TextEditingValue::FromText("Value"))
        .Label("Account")
        .With(huxerui::Frame{.width = 180.0F}),
  };
}

View FlatFilledTextFieldApp() {
  return Column {
    TextField(TextEditingValue::FromText("Value"))
        .Label("Account")
        .Variant(TextFieldVariant::Filled)
        .With(huxerui::Frame{.width = 180.0F}),
  };
}

View FlatHiddenVisualLabelTextFieldApp() {
  TextFieldStyle style = TextFieldStyle::Default();
  style.variant = TextFieldVariant::Outlined;
  style.show_label = false;
  style.outlined.background = Color::Rgb(248, 249, 250);
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    TextField(TextEditingValue::FromText(""))
        .Label("Search mail")
        .Placeholder("Sender or subject")
        .LeadingIcon(TextFieldVectorIcon())
        .With(huxerui::Frame{.width = 180.0F}),
  };
}

View MaterialInvalidIconTextFieldApp() {
  return MaterialTheme {
    TextField(TextEditingValue::FromText("Value"))
        .Label("Account")
        .LeadingIcon(TextFieldVectorIcon())
        .TrailingIcon(TextFieldVectorIcon())
        .Validation(ValidationResult::Invalid("Invalid account"))
        .With(huxerui::Frame{.width = 180.0F}),
  };
}

View ReducedMotionMaterialLabeledTextFieldApp() {
  ThemeSpec theme = MaterialLightThemeSpec();
  theme.motion.reduced_motion = true;
  return MaterialTheme {
    std::move(theme),
    TextField(TextEditingValue::FromText(""))
        .Label("Email")
        .Placeholder("name@example.com")
        .With(huxerui::Frame{.width = 160.0F}),
  };
}

View MaterialDisabledTextFieldApp() {
  return MaterialTheme {
    TextField(TextEditingValue::FromText(""))
        .Placeholder("Disabled placeholder")
        .Validation(ValidationResult::Pending("Disabled supporting"))
        .With(huxerui::Frame{.width = 160.0F}, Enabled{false}),
  };
}

View ValidTextFieldApp() {
  return Stack {
    TextField(TextEditingValue::FromText(""))
          .Placeholder("Email")
          .Validation(ValidationResult::Valid())
          .With(huxerui::Frame{.width = 160.0F}),
  };
}

View PendingTextFieldApp() {
  return Stack {
      TextField(TextEditingValue::FromText(""))
          .Placeholder("Email")
          .Validation(ValidationResult::Pending("Checking"))
          .With(huxerui::Frame{.width = 160.0F}),
  };
}

View SecureTextFieldApp() {
  auto value = UseState(
      TextEditingValue::FromText(
          "a\xF0\x9F\x98\x80"
          "e\xCC\x81"
      )
  );
  secure_text_field_value = value;
  return Stack{
      TextField(value)
          .Secure()
          .Placeholder("Password")
          .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
          .With(huxerui::Frame{240.0F, 40.0F}),
  };
}

View SubmissionTextFieldApp() {
  auto value = UseState(TextEditingValue::FromText(""));
  return TextField(value)
      .InputConfiguration({.action = submission_action})
      .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
      .OnSubmitted([] { ++first_action_submissions; })
      .With(huxerui::Frame{240.0F, 40.0F});
}

View NextTextFieldApp() {
  auto first = UseState(TextEditingValue::FromText(""));
  auto second = UseState(TextEditingValue::FromText(""));
  return Column {
    TextField(first)
        .InputConfiguration({.action = TextInputAction::Next})
        .OnChanged([first](const TextEditingValue& changed) mutable { first = changed; })
        .OnSubmitted([] { ++first_action_submissions; })
        .With(huxerui::Frame{240.0F, 40.0F}),
    TextField(second)
        .InputConfiguration({.action = TextInputAction::Next})
        .OnChanged([second](const TextEditingValue& changed) mutable { second = changed; })
        .OnSubmitted([] { ++second_action_submissions; })
        .With(huxerui::Frame{240.0F, 40.0F}),
  };
}

View MaterialDisabledSelectedTextFieldApp() {
  TextEditingValue value = TextEditingValue::FromText("Selected text");
  value.selection = {0, 8};
  return MaterialTheme {TextField(std::move(value)).With(huxerui::Frame{.width = 160.0F}, Enabled{false})};
}

View ThemeSwitchTextFieldApp() {
  auto dark = UseState(false);
  auto value = UseState(TextEditingValue::FromText("theme"));
  text_field_dark_theme = dark;
  TextFieldShared().value = value;
  View field = TextField(value)
                   .OnChanged([value](const TextEditingValue& changed) mutable { value = changed; })
                   .With(huxerui::Frame{.width = 160.0F});
  if (dark.Get()) {
    return MaterialDarkTheme {std::move(field)};
  }
  return MaterialTheme {std::move(field)};
}

const DrawRectCommand* FindTextFieldCaret(const FlattenedScene& scene, Color color, float width) {
  for (const PaintCommand& command : scene.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && BrushIsColor(rect->brush, color) && rect->rect.width == width && rect->rect.height > width) {
      return rect;
    }
  }
  return nullptr;
}

const StrokePathCommand* FindTextFieldOutline(const FlattenedScene& scene, Color color, float width) {
  for (const PaintCommand& command : scene.Commands()) {
    const auto* path = std::get_if<StrokePathCommand>(&command);
    if (path && BrushIsColor(path->brush, color) && path->style.width == width) {
      return path;
    }
  }
  return nullptr;
}

template <TextVerticalAlign vertical_align>
View AlignedPlaceholderApp() {
  return TextField(TextEditingValue::FromText(""))
      .Placeholder("Aligned placeholder")
      .Align(TextAlign::Trailing)
      .VerticalAlign(vertical_align)
      .With(huxerui::Frame{160.0F, 80.0F});
}

View DefaultAlignedTextFieldsApp() {
  return Column {
    TextField(TextEditingValue::FromText("")).Placeholder("Single line"),
    TextField(TextEditingValue::FromText(""))
        .Placeholder("Multiple lines")
        .LineLimits(TextFieldLineLimits::MultiLine(2)),
  };
}

View CenterAlignedTextFieldApp() {
  return TextField(TextEditingValue::FromText("Centered value that overflows the editor"))
      .Align(TextAlign::Center)
      .With(huxerui::Frame{160.0F, 56.0F});
}

void ResetTextFieldState() {
  TextFieldShared().Reset();
  secure_text_field_value = {};
  text_field_offset = State<bool>{};
  text_field_dark_theme = State<bool>{};
  text_field_shaping_locale = State<bool>{};
  password_visible = State<bool>{};
  submission_action = TextInputAction::Default;
  first_action_submissions = 0;
  second_action_submissions = 0;
  text_field_trailing_icon_clicks = 0;
}

} // namespace

TEST_CASE("TestTextFieldRendersPlaceholderAndThemeStyle") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{EmptyTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const DrawTextCommand* placeholder = FindText(scene, "Name");
  REQUIRE(placeholder != nullptr);
  REQUIRE(placeholder->style.font == TextFieldStyle::Default().placeholder_style.font);
  REQUIRE(
      placeholder->style.foreground.alpha == TextFieldStyle::Default().placeholder_style.foreground.alpha
  );

  const TextFieldStyle flat_style = TextFieldStyle::Default();
  REQUIRE(flat_style.variant == TextFieldVariant::Standard);
  REQUIRE(flat_style.caret_width == 2.0F);
  REQUIRE(FindTextFieldIndicator(scene, flat_style.standard.border, 160.0F, flat_style.border_width) != nullptr);

  const ThemeDefinition material = huxerui::MaterialThemeDefinition();
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(material);
  const ThemeSpec material_theme = huxerui::MaterialLightThemeSpec();
  REQUIRE(style.variant == TextFieldVariant::Filled);
  REQUIRE(style.standard.minimum_height == 56.0F);
  REQUIRE(style.filled.minimum_height == 56.0F);
  REQUIRE(style.outlined.minimum_height == 56.0F);
  REQUIRE(style.filled.border == material_theme.colors.on_surface_variant);
  REQUIRE(style.outlined.border == material_theme.colors.outline);
  REQUIRE(style.padding == EdgeInsets::All(16.0F));
  REQUIRE(style.selection.alpha == 0.4F);
  REQUIRE(style.caret_width == 2.0F);
  REQUIRE(style.leading_icon_size == 24.0F);
  REQUIRE(style.trailing_icon_size == 24.0F);
  REQUIRE(style.filled.disabled_background.has_value());
  Color disabled_background = material_theme.colors.on_surface;
  disabled_background.alpha *= 0.04F;
  REQUIRE(*style.filled.disabled_background == disabled_background);
  REQUIRE(style.error_leading_icon == material_theme.colors.on_surface_variant);
  REQUIRE(style.error_trailing_icon == material_theme.colors.error);
  REQUIRE(style.border_width == 1.0F);
  REQUIRE(style.validation_border_width == 1.0F);
  REQUIRE(style.focused_validation_border_width == 2.0F);
  REQUIRE(style.filled.focused_border == material_theme.colors.primary);
}

TEST_CASE("TextFieldUsesOneInheritedOrExplicitShapingContractForEveryTextPath") {
  ResetTextFieldState();
  ShapingTextLayoutPlatform platform;
  UiWindow runtime{TextFieldShapingApp, platform};
  runtime.SetWindowMetrics({.viewport = {300.0F, 340.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto last_request = [&platform](std::string_view text) {
    const auto found = std::find_if(
        platform.requests.rbegin(),
        platform.requests.rend(),
        [text](const ShapingTextLayoutPlatform::LayoutRequest& request) {
          return request.text == text;
        }
    );
    return found == platform.requests.rend() ? nullptr : &*found;
  };
  const auto require_request = [&last_request](std::string_view text, const TextShapingOptions& shaping) {
    const ShapingTextLayoutPlatform::LayoutRequest* request = last_request(text);
    REQUIRE(request != nullptr);
    REQUIRE(request->options.shaping == shaping);
  };

  const TextShapingOptions inherited{.locale = "zh-Hant-TW"};
  const TextShapingOptions explicit_shaping{
      .direction = TextDirection::RightToLeft,
      .locale = "fa-IR",
  };
  require_request("inherited value", inherited);
  require_request("inherited label", inherited);
  require_request("inherited placeholder", inherited);
  require_request("inherited validation", inherited);
  require_request("inherited painted placeholder", inherited);
  require_request("explicit placeholder", explicit_shaping);
  require_request("explicit validation", explicit_shaping);

  const auto require_paint = [](const FlattenedScene& frame, std::string_view text, const TextShapingOptions& shaping) {
    const DrawTextCommand* command = FindText(frame, text);
    REQUIRE(command != nullptr);
    REQUIRE(command->options.shaping == shaping);
  };
  require_paint(scene, "inherited value", inherited);
  require_paint(scene, "inherited label", inherited);
  require_paint(scene, "inherited validation", inherited);
  require_paint(scene, "inherited painted placeholder", inherited);
  require_paint(scene, "explicit placeholder", explicit_shaping);
  require_paint(scene, "explicit validation", explicit_shaping);

  platform.requests.clear();
  text_field_shaping_locale = true;
  const FlattenedScene& updated_scene = runtime.BuildFrame();
  const TextShapingOptions updated_inherited{.locale = "de-DE"};
  require_request("inherited value", updated_inherited);
  require_request("inherited label", updated_inherited);
  require_request("inherited placeholder", updated_inherited);
  require_request("inherited validation", updated_inherited);
  require_request("inherited painted placeholder", updated_inherited);
  require_paint(updated_scene, "inherited value", updated_inherited);
  require_paint(updated_scene, "inherited label", updated_inherited);
  require_paint(updated_scene, "inherited validation", updated_inherited);
  require_paint(updated_scene, "inherited painted placeholder", updated_inherited);
  require_paint(updated_scene, "explicit placeholder", explicit_shaping);
  require_paint(updated_scene, "explicit validation", explicit_shaping);
}

TEST_CASE("TextFieldAlignmentUsesOneLayoutContractForPlaceholderGeometry") {
  const auto render = [](RootFactory factory) {
    TestPlatform platform;
    UiWindow runtime{factory, platform};
    runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
    const DrawTextCommand* placeholder = FindText(runtime.BuildFrame(), "Aligned placeholder");
    REQUIRE(placeholder != nullptr);
    return *placeholder;
  };

  const DrawTextCommand top = render(AlignedPlaceholderApp<TextVerticalAlign::Top>);
  const DrawTextCommand center = render(AlignedPlaceholderApp<TextVerticalAlign::Center>);
  const DrawTextCommand bottom = render(AlignedPlaceholderApp<TextVerticalAlign::Bottom>);
  REQUIRE(top.options.align == TextAlign::Trailing);
  REQUIRE(top.options.vertical_align == TextVerticalAlign::Top);
  REQUIRE(center.options.vertical_align == TextVerticalAlign::Center);
  REQUIRE(bottom.options.vertical_align == TextVerticalAlign::Bottom);
  REQUIRE(top.rect.y < center.rect.y);
  REQUIRE(center.rect.y < bottom.rect.y);
}

TEST_CASE("TextFieldDefaultsSingleLineToCenterAndMultilineToTop") {
  TestPlatform platform;
  UiWindow runtime{DefaultAlignedTextFieldsApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 200.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const DrawTextCommand* single_line = FindText(scene, "Single line");
  const DrawTextCommand* multiline = FindText(scene, "Multiple lines");
  REQUIRE(single_line != nullptr);
  REQUIRE(multiline != nullptr);
  REQUIRE(single_line->options.vertical_align == TextVerticalAlign::Center);
  REQUIRE(single_line->options.wrap == TextWrap::NoWrap);
  REQUIRE(multiline->options.vertical_align == TextVerticalAlign::Top);
  REQUIRE(multiline->options.wrap == TextWrap::Word);
}

TEST_CASE("TextFieldUsesTheBoundedEditorWidthForAlignedSingleLineGeometry") {
  RecordingTextLayoutPlatform platform;
  UiWindow runtime{CenterAlignedTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const DrawTextCommand* text = FindText(scene, "Centered value that overflows the editor");

  REQUIRE(std::isfinite(platform.centered_layout_width));
  REQUIRE(platform.centered_layout_width > 0.0F);
  REQUIRE(platform.centered_layout_width < 200.0F);
  REQUIRE(text != nullptr);
  REQUIRE(text->rect.width == Catch::Approx(platform.centered_layout_width));
  REQUIRE(text->paragraph_offset.x < 0.0F);
}

TEST_CASE("TestTextFieldUsesThemeCaretWidth") {
  TestPlatform flat_platform;
  UiWindow flat{EmptyTextFieldApp, flat_platform};
  flat.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  flat.BuildFrame();
  TextFieldPointer(flat, PointerEventType::Down, 20.0F);
  const TextFieldStyle flat_style = TextFieldStyle::Default();
  REQUIRE(FindTextFieldCaret(flat.BuildFrame(), flat_style.caret, flat_style.caret_width) != nullptr);

  TestPlatform material_platform;
  UiWindow material{MaterialLabeledTextFieldApp, material_platform};
  material.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  material.BuildFrame();
  TextFieldPointer(material, PointerEventType::Down, 40.0F);
  const TextFieldStyle material_style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());
  REQUIRE(FindTextFieldCaret(material.BuildFrame(), material_style.caret, material_style.caret_width) != nullptr);
}

TEST_CASE("TestTextFieldPaintsTheTrailingCaretInsideTheEditorClip") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto style = TextFieldStyle::Default();
    style.padding = {};
    ThemeDefinition theme;
    theme.Set(style);
    return Theme(
        std::move(theme),
        TextField(TextEditingValue::FromText("right aligned"))
            .LineLimits(TextFieldLineLimits::MultiLine(1))
            .Align(TextAlign::Trailing)
    );
  }, platform};
  // The test layout uses ten units per character. Fill the clip exactly.
  runtime.SetWindowMetrics({.viewport = {130.0F, 48.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 40.0F, 20.0F);
  runtime.HandleKeyEvent({KeyEventType::Down, Key::End});

  const auto style = TextFieldStyle::Default();
  const auto& frame = runtime.BuildFrame();
  const auto* text = FindText(frame, "right aligned");
  const auto* caret = FindTextFieldCaret(frame, style.caret, style.caret_width);
  REQUIRE(text != nullptr);
  REQUIRE(text->options.align == TextAlign::Trailing);
  REQUIRE(caret != nullptr);
  const float right = text->rect.x + text->rect.width;
  const auto end = runtime.QueryTextInputGeometry(1, {13, 13});
  REQUIRE(end.result_code == TextInputResultCode::Ok);
  REQUIRE(end.caret.x == Catch::Approx(right));
  REQUIRE(caret->rect.x + caret->rect.width == Catch::Approx(right));

  runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowLeft});
  const auto* inner_caret = FindTextFieldCaret(runtime.BuildFrame(), style.caret, style.caret_width);
  REQUIRE(inner_caret != nullptr);
  REQUIRE(inner_caret->rect.x == Catch::Approx(runtime.QueryTextInputGeometry(1, {12, 12}).caret.x));
}

TEST_CASE("TestTextFieldPreservesIndependentPlaceholderFont") {
  TestPlatform platform;
  UiWindow runtime{IndependentPlaceholderFontApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const DrawTextCommand* placeholder = FindText(scene, "Independent");
  REQUIRE(placeholder != nullptr);
  REQUIRE(placeholder->style.font.FamilyKind() == FontFamilyKind::Monospace);
  REQUIRE(placeholder->style.font.Size() == 11.0F);
  REQUIRE(placeholder->style.font.Weight() == FontWeight::Bold);
}

TEST_CASE("TestTextFieldResolvesThemeDefaultVariantStyle") {
  TestPlatform platform;
  UiWindow runtime{DefaultVariantTextFieldStyleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->bounds.height == 52.0F);
  REQUIRE(field->properties.corner_radii == TextFieldStyle::Default().filled.corner_radii);
  REQUIRE(FindPresentedRectWithColor(scene, Color::Rgb(38, 50, 56), Size{160.0F, 52.0F}).has_value());
}

TEST_CASE("TestMaterialTextFieldFloatsLabelAndRevealsPlaceholderOnFocus") {
  TestPlatform platform;
  UiWindow runtime{MaterialLabeledTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());

  const FlattenedScene& resting = runtime.BuildFrame();
  const DrawTextCommand* expanded_label = FindText(resting, "Email");
  REQUIRE(expanded_label != nullptr);
  REQUIRE(expanded_label->style.font == style.label_style.font);
  REQUIRE(FindText(resting, "name@example.com") == nullptr);
  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->bounds.height == style.filled.minimum_height);
  REQUIRE(field->properties.corner_radii == style.filled.corner_radii);
  REQUIRE(FindPresentedRectWithColor(resting, style.filled.background, Size{160.0F, 56.0F}).has_value());
  REQUIRE(FindTextFieldIndicator(resting, style.filled.border, 160.0F, style.border_width) != nullptr);
  REQUIRE(FindBorderWithColor(resting, style.filled.border) == nullptr);
  const float expanded_label_y = expanded_label->rect.y;

  TextFieldPointer(runtime, PointerEventType::Down, 40.0F);
  runtime.BuildFrame();
  platform.AdvanceTime(style.label_animation_duration * 0.5);
  const DrawTextCommand* moving_label = FindText(runtime.BuildFrame(), "Email");
  REQUIRE(moving_label != nullptr);
  REQUIRE(moving_label->rect.y < expanded_label_y);
  REQUIRE(moving_label->style.font.Size() < style.label_style.font.Size());
  REQUIRE(moving_label->style.font.Size() > style.floating_label_style.font.Size());

  platform.AdvanceTime(style.label_animation_duration * 0.5);
  const FlattenedScene& focused = runtime.BuildFrame();
  const DrawTextCommand* floating_label = FindText(focused, "Email");
  const DrawTextCommand* placeholder = FindText(focused, "name@example.com");
  REQUIRE(floating_label != nullptr);
  REQUIRE(placeholder != nullptr);
  REQUIRE(floating_label->style.font == style.floating_label_style.font);
  REQUIRE(floating_label->style.foreground == style.focused_label);
  REQUIRE(placeholder->style.font == style.placeholder_style.font);
  REQUIRE(FindTextFieldIndicator(focused, style.filled.focused_border, 160.0F, style.focused_border_width) != nullptr);
  REQUIRE(FindBorderWithColor(focused, style.filled.focused_border) == nullptr);
}

TEST_CASE("TestReducedMotionTextFieldFloatsLabelWithoutTransition") {
  TestPlatform platform;
  UiWindow runtime{ReducedMotionMaterialLabeledTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  ThemeSpec theme = MaterialLightThemeSpec();
  theme.motion.reduced_motion = true;
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition(theme));

  const DrawTextCommand* resting_label = FindText(runtime.BuildFrame(), "Email");
  REQUIRE(resting_label != nullptr);
  REQUIRE(resting_label->style.font == style.label_style.font);

  TextFieldPointer(runtime, PointerEventType::Down, 40.0F);
  const FlattenedScene& focused = runtime.BuildFrame();
  const DrawTextCommand* floating_label = FindText(focused, "Email");
  REQUIRE(floating_label != nullptr);
  REQUIRE(floating_label->style.font == style.floating_label_style.font);
  REQUIRE(FindText(focused, "name@example.com") != nullptr);
}

TEST_CASE("TestMaterialTextFieldSupportsOutlinedVariant") {
  TestPlatform platform;
  UiWindow runtime{MaterialOutlinedLabeledTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());

  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->properties.corner_radii == style.outlined.corner_radii);
  REQUIRE(FindRectWithColor(scene, style.filled.background) == nullptr);
  const DrawTextCommand* label = FindText(scene, "Email");
  const DrawTextCommand* text = FindText(scene, "Value");
  const StrokePathCommand* outline = FindTextFieldOutline(scene, style.outlined.border, style.border_width);
  REQUIRE(label != nullptr);
  REQUIRE(text != nullptr);
  REQUIRE(outline != nullptr);
  REQUIRE(field->bounds.height == style.outlined.minimum_height + label->rect.height * 0.5F);
  REQUIRE(outline->path.Bounds().height + style.border_width == style.outlined.minimum_height);
  const Rect outline_bounds = outline->path.Bounds();
  REQUIRE(text->rect.y + text->rect.height * 0.5F == Catch::Approx(outline_bounds.y + outline_bounds.height * 0.5F));
  const auto elements = detail::InternalAccess::Elements(outline->path);
  REQUIRE(elements.size() >= 2);
  REQUIRE(elements.front().verb == detail::PathVerb::MoveTo);
  REQUIRE(elements.back().verb == detail::PathVerb::LineTo);
  REQUIRE(elements.front().points[0].x > label->rect.x + label->rect.width);
  REQUIRE(elements.back().points[0].x < label->rect.x);

  TextFieldPointer(runtime, PointerEventType::Down, 40.0F, 32.0F);
  const FlattenedScene& focused = runtime.BuildFrame();
  const DrawRectCommand* caret = FindTextFieldCaret(focused, style.caret, style.caret_width);
  const StrokePathCommand* focused_outline =
      FindTextFieldOutline(focused, style.outlined.focused_border, style.focused_border_width);
  REQUIRE(caret != nullptr);
  REQUIRE(focused_outline != nullptr);
  const Rect focused_outline_bounds = focused_outline->path.Bounds();
  REQUIRE(caret->rect.y + caret->rect.height * 0.5F ==
          Catch::Approx(focused_outline_bounds.y + focused_outline_bounds.height * 0.5F));
}

TEST_CASE("TestMaterialTextFieldSupportsStandardVariant") {
  TestPlatform platform;
  UiWindow runtime{MaterialStandardLabeledTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());

  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->bounds.height == style.standard.minimum_height);
  REQUIRE(field->properties.corner_radii == CornerRadii{});
  REQUIRE_FALSE(FindPresentedRectWithColor(scene, style.filled.background).has_value());
  REQUIRE(FindTextFieldIndicator(scene, style.standard.border, 160.0F, style.border_width) != nullptr);
  REQUIRE(FindBorderWithColor(scene, style.standard.border) == nullptr);
}

TEST_CASE("TestFlatTextFieldLaysOutAndTintsDecorativeIcons") {
  TestPlatform platform;
  UiWindow runtime{FlatLabeledIconTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {220.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const TextFieldStyle style = TextFieldStyle::Default();

  const DrawTextCommand* label = FindText(scene, "Account");
  const DrawTextCommand* text = FindText(scene, "Value");
  REQUIRE(label != nullptr);
  REQUIRE(text != nullptr);
  REQUIRE(label->style.font == style.floating_label_style.font);
  REQUIRE(label->rect.y + label->rect.height <= text->rect.y);
  REQUIRE(FindText(scene, "Placeholder") == nullptr);
  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->bounds.height == style.standard.minimum_height);
  REQUIRE(field->properties.corner_radii == CornerRadii{});

  const auto raster = std::ranges::find_if(scene.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<DrawImageCommand>(command);
  });
  REQUIRE(raster != scene.Commands().end());
  const DrawImageCommand& raster_command = std::get<DrawImageCommand>(*raster);
  REQUIRE(raster_command.destination.width == style.leading_icon_size);
  REQUIRE(raster_command.destination.height == style.leading_icon_size * 0.5F);
  REQUIRE(text->rect.x >= raster_command.destination.x + raster_command.destination.width + style.icon_spacing);
  REQUIRE(std::ranges::any_of(scene.Commands(), [&style](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path && BrushIsColor(path->brush, style.trailing_icon);
  }));
  REQUIRE(FindTextFieldIndicator(scene, style.standard.border, 180.0F, style.border_width) != nullptr);
  REQUIRE(FindBorderWithColor(scene, style.standard.border) == nullptr);
}

TEST_CASE("TestTextFieldCanHideItsVisualLabelWithoutDroppingSemantics") {
  TestPlatform platform;
  UiWindow runtime{FlatHiddenVisualLabelTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {220.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const TextFieldStyle style = TextFieldStyle::Default();

  REQUIRE(FindText(scene, "Search mail") == nullptr);
  REQUIRE(FindText(scene, "Sender or subject") != nullptr);
  REQUIRE(FindBorderWithColor(scene, style.outlined.border) != nullptr);
  REQUIRE(FindTextFieldOutline(scene, style.outlined.border, style.border_width) == nullptr);

  const detail::MountedNode* mounted = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(mounted != nullptr);
  Rect content = mounted->ContentBounds();
  const float leading_slot = style.leading_icon_size + style.icon_spacing;
  content.x += leading_slot;
  content.width -= leading_slot;
  REQUIRE(std::ranges::any_of(scene.Commands(), [mounted, &style](const PaintCommand& command) {
    const auto* clip = std::get_if<PushClipCommand>(&command);
    return clip && clip->rect == mounted->bounds && clip->corner_radius == style.outlined.corner_radii.top_left;
  }));
  REQUIRE(std::ranges::any_of(scene.Commands(), [content](const PaintCommand& command) {
    const auto* clip = std::get_if<PushClipCommand>(&command);
    return clip && clip->rect == content && clip->corner_radius == 0.0F;
  }));

  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  const auto field = std::ranges::find(frame->nodes, SemanticRole::TextField, &SemanticNode::role);
  REQUIRE(field != frame->nodes.end());
  REQUIRE(field->label == "Search mail");
}

TEST_CASE("TestTextFieldIconsOffsetSharedInputGeometry") {
  TextFieldPlatformInput plain_text_input;
  TestPlatform plain_platform;
  plain_platform.platform_text_input = &plain_text_input;
  UiWindow plain{FlatLabeledTextFieldApp, plain_platform};
  plain.SetWindowMetrics({.viewport = {220.0F, 100.0F}});
  plain.BuildFrame();
  TextFieldPointer(plain, PointerEventType::Down, 50.0F);
  const TextInputGeometry plain_geometry = plain.QueryTextInputGeometry(1, {0, 1});

  TextFieldPlatformInput icon_text_input;
  TestPlatform icon_platform;
  icon_platform.platform_text_input = &icon_text_input;
  UiWindow icons{FlatLabeledIconTextFieldApp, icon_platform};
  icons.SetWindowMetrics({.viewport = {220.0F, 100.0F}});
  icons.BuildFrame();
  TextFieldPointer(icons, PointerEventType::Down, 50.0F);
  const TextInputGeometry icon_geometry = icons.QueryTextInputGeometry(1, {0, 1});

  REQUIRE(plain_geometry.result_code == TextInputResultCode::Ok);
  REQUIRE(icon_geometry.result_code == TextInputResultCode::Ok);
  REQUIRE(plain_geometry.range_rects.size() == 1);
  REQUIRE(icon_geometry.range_rects.size() == 1);
  const TextFieldStyle style = TextFieldStyle::Default();
  const float leading_slot = style.leading_icon_size + style.icon_spacing;
  REQUIRE(icon_geometry.caret.x - plain_geometry.caret.x == leading_slot);
  REQUIRE(icon_geometry.range_rects.front().x - plain_geometry.range_rects.front().x == leading_slot);
}

TEST_CASE("TestMaterialTextFieldUsesIndependentIconStateColors") {
  TestPlatform platform;
  UiWindow runtime{MaterialInvalidIconTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {220.0F, 120.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());

  REQUIRE(std::ranges::any_of(scene.Commands(), [&style](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path && BrushIsColor(path->brush, style.error_leading_icon);
  }));
  REQUIRE(std::ranges::any_of(scene.Commands(), [&style](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path && BrushIsColor(path->brush, style.error_trailing_icon);
  }));
  REQUIRE(style.error_leading_icon != style.error_trailing_icon);
}

TEST_CASE("TestFlatTextFieldSupportsFilledVariant") {
  TestPlatform platform;
  UiWindow runtime{FlatFilledTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {220.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const TextFieldStyle style = TextFieldStyle::Default();

  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->bounds.height == style.filled.minimum_height);
  REQUIRE(field->properties.corner_radii == style.filled.corner_radii);
  REQUIRE(FindPresentedRectWithColor(scene, style.filled.background, Size{180.0F, 44.0F}).has_value());
  REQUIRE(FindTextFieldIndicator(scene, style.filled.border, 180.0F, style.border_width) != nullptr);
  REQUIRE(FindBorderWithColor(scene, style.filled.border) == nullptr);
}

TEST_CASE("TestTextFieldRejectsEmptyIconAssets") {
  REQUIRE_THROWS_AS(TextField(TextEditingValue::FromText("")).LeadingIcon(ImageAsset{}), std::invalid_argument);
  REQUIRE_THROWS_AS(TextField(TextEditingValue::FromText("")).TrailingIcon(VectorAsset{}), std::invalid_argument);
  REQUIRE_THROWS_AS(TextField(TextEditingValue::FromText("")).TrailingIcon(VectorAsset{}, "Show password"),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(TextField(TextEditingValue::FromText("")).TrailingIcon(TextFieldVectorIcon(), "  "),
                    std::invalid_argument);
}

TEST_CASE("TestTextFieldTrailingIconUsesTypedPointerAndSemanticActivation") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{InteractiveTrailingIconTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {220.0F, 100.0F}});

  const std::shared_ptr<const SemanticFrame> initial = runtime.BuildCommit().semantic_frame;
  const auto field = std::ranges::find(initial->nodes, SemanticRole::TextField, &SemanticNode::role);
  const auto show = std::ranges::find_if(initial->nodes, [](const SemanticNode& node) {
    return node.role == SemanticRole::Button && node.label == "Show password";
  });
  REQUIRE(field != initial->nodes.end());
  REQUIRE(show != initial->nodes.end());
  REQUIRE(show->parent == field->id);
  REQUIRE(show->bounds.width == IconButtonStyle::Default().minimum_interactive_size);
  REQUIRE(show->bounds.height == IconButtonStyle::Default().minimum_interactive_size);
  REQUIRE((show->actions & SemanticActionMask(SemanticActionKind::Activate)) != 0);
  REQUIRE(field->value.empty());

  const Point action_center{
      show->bounds.x + show->bounds.width * 0.5F,
      show->bounds.y + show->bounds.height * 0.5F,
  };
  runtime.HandlePointerEvent({PointerEventType::Down, 901, action_center});
  runtime.HandlePointerEvent({PointerEventType::Up, 901, action_center});
  REQUIRE(text_field_trailing_icon_clicks == 1);
  REQUIRE(password_visible.Get());
  REQUIRE(runtime.QueryTextInputContext(1, 0, 6).selection == TextSelection{6, 6});

  const std::shared_ptr<const SemanticFrame> revealed = runtime.BuildCommit().semantic_frame;
  const auto revealed_field = std::ranges::find(revealed->nodes, SemanticRole::TextField, &SemanticNode::role);
  const auto hide = std::ranges::find_if(revealed->nodes, [](const SemanticNode& node) {
    return node.role == SemanticRole::Button && node.label == "Hide password";
  });
  REQUIRE(revealed_field != revealed->nodes.end());
  REQUIRE(hide != revealed->nodes.end());
  REQUIRE(revealed_field->value == "secret");
  const SemanticAction activate{SemanticActionKind::Activate, std::monostate{}};
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(hide->id, activate));
  REQUIRE(text_field_trailing_icon_clicks == 2);
  REQUIRE_FALSE(password_visible.Get());

  TestPlatform disabled_platform;
  UiWindow disabled{DisabledTrailingIconTextFieldApp, disabled_platform};
  disabled.SetWindowMetrics({.viewport = {220.0F, 100.0F}});
  const std::shared_ptr<const SemanticFrame> disabled_frame = disabled.BuildCommit().semantic_frame;
  const auto disabled_action = std::ranges::find_if(disabled_frame->nodes, [](const SemanticNode& node) {
    return node.role == SemanticRole::Button && node.label == "Show password";
  });
  REQUIRE(disabled_action != disabled_frame->nodes.end());
  REQUIRE_FALSE(disabled_action->enabled);
  REQUIRE(disabled_action->actions == 0);
  REQUIRE_FALSE(disabled.CoreRuntime().PerformSemanticAction(disabled_action->id, activate));
  const Point disabled_center{
      disabled_action->bounds.x + disabled_action->bounds.width * 0.5F,
      disabled_action->bounds.y + disabled_action->bounds.height * 0.5F,
  };
  disabled.HandlePointerEvent({PointerEventType::Down, 902, disabled_center});
  disabled.HandlePointerEvent({PointerEventType::Up, 902, disabled_center});
  REQUIRE(text_field_trailing_icon_clicks == 2);
}

TEST_CASE("TestTextFieldValidationRendersSupportingMessageAndErrorBorder") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{InvalidTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const TextFieldStyle style = TextFieldStyle::Default();
  const DrawTextCommand* message = FindText(scene, "Email is required");
  REQUIRE(message != nullptr);
  REQUIRE(message->style.foreground.red == style.validation_text_style.foreground.red);
  REQUIRE(message->style.foreground.green == style.validation_text_style.foreground.green);
  REQUIRE(message->style.foreground.blue == style.validation_text_style.foreground.blue);
  REQUIRE(message->style.font == style.validation_text_style.font);
  REQUIRE(runtime.RootNode()->children.front()->bounds.height == style.standard.minimum_height + 44.0F);

  REQUIRE(FindTextFieldIndicator(scene, style.validation_error, 160.0F, style.validation_border_width) != nullptr);

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "x",
  });
  const FlattenedScene& valid_scene = runtime.BuildFrame();
  REQUIRE(TextFieldShared().value.Get() == TextEditingValue::FromText("x"));
  REQUIRE(FindText(valid_scene, "Email is required") == nullptr);
  REQUIRE(runtime.RootNode()->children.front()->bounds.height == style.standard.minimum_height);
}

TEST_CASE("TestMaterialSecureTextFieldReservesValidationHeight") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{MaterialSecureInvalidTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());
  const DrawTextCommand* message = FindText(scene, "Password is required");
  REQUIRE(message != nullptr);

  const detail::MountedNode* field = runtime.RootNode()->children.front()->children.front().get();
  const float validation_height = style.validation_spacing + message->rect.height;
  REQUIRE(field->bounds.height == style.filled.minimum_height + validation_height);
  REQUIRE(message->rect.y + message->rect.height == field->bounds.y + field->bounds.height);

  REQUIRE(FindPresentedRectWithColor(scene, style.filled.background, Size{160.0F, 56.0F}).has_value());
  REQUIRE_FALSE(
      FindPresentedRectWithColor(scene, style.filled.background, Size{160.0F, field->bounds.height}).has_value()
  );
  REQUIRE(FindTextFieldIndicator(scene, style.validation_error, 160.0F, style.validation_border_width) != nullptr);
}

TEST_CASE("TestInvalidTextFieldDoesNotDrawASecondFocusRingAroundSupportingMessage") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{InvalidTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Unknown,
      "x",
  });
  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
  });
  const FlattenedScene& scene = runtime.BuildFrame();

  const TextFieldStyle style = TextFieldStyle::Default();
  REQUIRE(
      FindTextFieldIndicator(scene, style.validation_error, 160.0F, style.focused_validation_border_width) != nullptr
  );
  REQUIRE(FindBorderWithColor(scene, style.standard.focused_border) == nullptr);
}

TEST_CASE("TestMaterialTextFieldUsesHoverErrorAndDisabledStateColors") {
  TestPlatform hover_platform;
  UiWindow hovered{MaterialEmptyTextFieldApp, hover_platform};
  hovered.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  hovered.BuildFrame();
  hovered.HandlePointerEvent({
      PointerEventType::Move,
      702,
      {20.0F, 20.0F},
      PointerDeviceKind::Mouse,
  });
  const TextFieldStyle style = ThemeDefinitionValue<TextFieldStyle>(MaterialThemeDefinition());
  const FlattenedScene& hovered_scene = hovered.BuildFrame();
  const detail::MountedNode* hovered_field =
      FindMountedKind(*hovered.RootNode(), detail::NodeKind::TextField);
  REQUIRE(hovered_field != nullptr);
  REQUIRE(
      FindTextFieldIndicator(
          hovered_scene,
          style.filled.hovered_border,
          hovered_field->bounds.width,
          style.border_width
      ) != nullptr
  );

  TestPlatform invalid_platform;
  UiWindow invalid{MaterialSecureInvalidTextFieldApp, invalid_platform};
  invalid.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  invalid.BuildFrame();
  TextFieldPointer(invalid, PointerEventType::Down, 20.0F);
  const FlattenedScene& focused_invalid = invalid.BuildFrame();
  REQUIRE(
      FindTextFieldIndicator(
          focused_invalid,
          style.validation_error,
          160.0F,
          style.focused_validation_border_width
      ) != nullptr
  );
  const DrawRectCommand* error_caret = FindTextFieldCaret(focused_invalid, style.error_caret, style.caret_width);
  REQUIRE(error_caret != nullptr);

  TestPlatform disabled_platform;
  UiWindow disabled{MaterialDisabledTextFieldApp, disabled_platform};
  disabled.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const FlattenedScene& disabled_scene = disabled.BuildFrame();
  const DrawTextCommand* placeholder = FindText(disabled_scene, "Disabled placeholder");
  const DrawTextCommand* supporting = FindText(disabled_scene, "Disabled supporting");
  REQUIRE(placeholder != nullptr);
  REQUIRE(supporting != nullptr);
  REQUIRE(placeholder->style.foreground == style.disabled_placeholder);
  REQUIRE(supporting->style.foreground == style.disabled_supporting_text);
  const detail::MountedNode* field = FindMountedKind(*disabled.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(style.filled.disabled_background.has_value());
  const auto disabled_background_rect = FindPresentedRectWithColor(disabled_scene, *style.filled.disabled_background);
  REQUIRE(disabled_background_rect.has_value());
  REQUIRE(
      FindTextFieldIndicator(
          disabled_scene,
          style.filled.disabled_border,
          field->bounds.width,
          style.border_width
      ) != nullptr
  );
  REQUIRE(field->render_node.opacity == 1.0F);

  TestPlatform selected_platform;
  UiWindow selected{MaterialDisabledSelectedTextFieldApp, selected_platform};
  selected.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  REQUIRE(FindRectWithColor(selected.BuildFrame(), style.selection) == nullptr);
}

TEST_CASE("TestTextFieldDoesNotApplyGenericHoverIndication") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{InvalidTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({
      PointerEventType::Move,
      701,
      {20.0F, 20.0F},
      PointerDeviceKind::Mouse,
  });
  platform.AdvanceTime(FlatLightThemeSpec().motion.fast);
  const FlattenedScene& scene = runtime.BuildFrame();

  REQUIRE(FindText(scene, "Email is required") != nullptr);
  const auto& hover = FlatLightThemeSpec().interactions.indication.hover;
  REQUIRE(hover.has_value());
  REQUIRE(hover->fill.has_value());
  const Brush* hover_brush = std::get_if<Brush>(&hover->fill->Get());
  REQUIRE(hover_brush != nullptr);
  const Color* hover_color = std::get_if<Color>(&hover_brush->Get());
  REQUIRE(hover_color != nullptr);
  REQUIRE(FindRectWithColor(scene, *hover_color) == nullptr);
}

TEST_CASE("TestTextFieldValidResultDoesNotReserveSupportingSpace") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{ValidTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  REQUIRE(FindText(scene, "Email is required") == nullptr);
  REQUIRE(runtime.RootNode()->children.front()->bounds.height == TextFieldStyle::Default().standard.minimum_height);
  REQUIRE(FindBorderWithColor(scene, TextFieldStyle::Default().validation_error) == nullptr);
}

TEST_CASE("TestTextFieldPendingResultRendersNeutralSupportingMessage") {
  ResetTextFieldState();
  TestPlatform platform;
  UiWindow runtime{PendingTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const TextFieldStyle style = TextFieldStyle::Default();
  const DrawTextCommand* message = FindText(scene, "Checking");
  REQUIRE(message != nullptr);
  REQUIRE(message->style.foreground.red == style.placeholder_style.foreground.red);
  REQUIRE(message->style.foreground.green == style.placeholder_style.foreground.green);
  REQUIRE(message->style.foreground.blue == style.placeholder_style.foreground.blue);
  REQUIRE(FindBorderWithColor(scene, style.validation_error) == nullptr);
  REQUIRE(runtime.RootNode()->children.front()->bounds.height == style.standard.minimum_height + 24.0F);
}

TEST_CASE("TestSecureTextFieldMasksGraphemesAndPreservesEditingOffsets") {
  ResetTextFieldState();
  MemoryClipboard clipboard;
  clipboard.text = "paste";
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_clipboard = &clipboard;
  platform.platform_text_input = &text_input;
  UiWindow runtime{SecureTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  REQUIRE(FindText(scene, "a\xF0\x9F\x98\x80"
                          "e\xCC\x81") == nullptr);
  REQUIRE(FindText(scene, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2") != nullptr);

  TextFieldPointer(runtime, PointerEventType::Down, 230.0F);
  REQUIRE(text_input.started_configurations.back().secure);
  REQUIRE(secure_text_field_value.Get().selection == TextSelection{5, 5});
  REQUIRE(runtime.QueryTextInputGeometry(1, {5, 5}).caret.x == 40.0F);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Backspace,
  });
  REQUIRE(
      secure_text_field_value.Get() ==
      TextEditingValue::FromText(
          "a\xF0\x9F\x98\x80"
      )
  );

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Z,
      {},
      {.control = true},
  });
  REQUIRE(
      secure_text_field_value.Get() ==
      TextEditingValue::FromText(
          "a\xF0\x9F\x98\x80"
          "e\xCC\x81"
      )
  );

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::A,
      {},
      {.control = true},
  });
  REQUIRE_FALSE(runtime.CanPerformTextEditingAction(TextEditingAction::Copy));
  REQUIRE_FALSE(runtime.CanPerformTextEditingAction(TextEditingAction::Cut));
  REQUIRE(runtime.CanPerformTextEditingAction(TextEditingAction::Paste));
  REQUIRE_FALSE(runtime.PerformTextEditingAction(TextEditingAction::Copy));
  REQUIRE(clipboard.text == "paste");
}

TEST_CASE("TestSecureTextFieldRejectsMultilineConfiguration") {
  REQUIRE_THROWS_AS(
      TextField(TextEditingValue::FromText(""))
          .Secure()
          .LineLimits(TextFieldLineLimits::MultiLine()),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      TextField(TextEditingValue::FromText(""))
          .LineLimits(TextFieldLineLimits::MultiLine())
          .Secure(),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      TextField(TextEditingValue::FromText(""))
          .InputConfiguration({
              .multiline = true,
              .secure = true,
          }),
      std::invalid_argument
  );
}

TEST_CASE("TestTextFieldSubmissionActionsUseOneRuntimePath") {
  for (const TextInputAction action : {
           TextInputAction::Default,
           TextInputAction::Done,
           TextInputAction::Go,
           TextInputAction::Search,
           TextInputAction::Send,
       }) {
    ResetTextFieldState();
    submission_action = action;
    TextFieldPlatformInput text_input;
    TestPlatform platform;
    platform.platform_text_input = &text_input;
    UiWindow runtime{SubmissionTextFieldApp, platform};
    runtime.SetWindowMetrics({.viewport = {280.0F, 80.0F}});
    runtime.BuildFrame();
    TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

    const TextInputAction requested = action == TextInputAction::Default ? TextInputAction::Done : action;
    REQUIRE(runtime.PerformTextInputAction(1, requested));
    REQUIRE(first_action_submissions == 1);
    REQUIRE(runtime.QueryTextInputContext(1, 0, 0).result_code == TextInputResultCode::Ok);
  }
}

TEST_CASE("TestTextFieldNextSubmitsAndMovesFocusWithoutWrapping") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{NextTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {280.0F, 100.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F, 20.0F);

  REQUIRE(runtime.PerformTextInputAction(1, TextInputAction::Next));
  REQUIRE(first_action_submissions == 1);
  REQUIRE(second_action_submissions == 0);
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1, 2});
  REQUIRE(runtime.QueryTextInputContext(1, 0, 0).result_code == TextInputResultCode::SessionMismatch);
  REQUIRE(runtime.QueryTextInputContext(2, 0, 0).result_code == TextInputResultCode::Ok);

  runtime.HandleKeyEvent({
      KeyEventType::Down,
      Key::Enter,
      {},
      {},
      true,
  });
  REQUIRE(second_action_submissions == 0);

  REQUIRE_FALSE(runtime.PerformTextInputAction(1, TextInputAction::Next));
  REQUIRE_FALSE(runtime.PerformTextInputAction(2, TextInputAction::Done));
  REQUIRE(runtime.PerformTextInputAction(2, TextInputAction::Next));
  REQUIRE(second_action_submissions == 1);
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1, 2});
  REQUIRE(runtime.QueryTextInputContext(2, 0, 0).result_code == TextInputResultCode::Ok);
}

TEST_CASE("TestTextFieldNewlineActionRequiresMultilineInput") {
  REQUIRE_THROWS_AS(
      TextField(TextEditingValue::FromText(""))
          .InputConfiguration({
              .action = TextInputAction::Newline,
          }),
      std::invalid_argument
  );
}

TEST_CASE("TestTextFieldPointerSelectionPrecedesPlatformStart") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  TextFieldPointer(runtime, PointerEventType::Down, 34.0F);

  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE(text_input.started_states.front().selection == TextSelection{3, 3});
  REQUIRE(
      text_input.started_geometry.front() ==
      runtime.QueryTextInputGeometry(1, text_input.started_states.front().selection.Range())
  );
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{3, 3});
}

TEST_CASE("TestAccessibleTextFieldEditingDoesNotRequireFocusOrANativeSession") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const auto frame = runtime.BuildCommit().semantic_frame;
  const auto field = std::ranges::find(frame->nodes, SemanticRole::TextField, &SemanticNode::role);
  REQUIRE(field != frame->nodes.end());

  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(field->id, {SemanticActionKind::SetText, std::string("updated")}));
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(field->id, {SemanticActionKind::SetSelection, TextRange{1, 4}}));
  REQUIRE(TextFieldShared().value.Get().text == "updated");
  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{1, 4});
  REQUIRE(text_input.started_sessions.empty());
  REQUIRE(text_input.updated_sessions.empty());
  REQUIRE(text_input.show_requests.empty());
}

TEST_CASE("TestAccessibleTextFieldEditingSynchronizesAnActivePlatformSession") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{TextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
  const auto field = std::ranges::find(frame->nodes, SemanticRole::TextField, &SemanticNode::role);
  REQUIRE(field != frame->nodes.end());

  TextFieldPointer(runtime, PointerEventType::Down, 34.0F);
  text_input.updated_states.clear();
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      field->id,
      {SemanticActionKind::SetSelection, TextRange{0, 1}}
  ));

  REQUIRE(TextFieldShared().value.Get().selection == TextSelection{0, 1});
  REQUIRE(text_input.updated_states.size() == 1);
  REQUIRE(text_input.updated_states.back().selection == TextSelection{0, 1});

  TextInputCommand composition;
  composition.kind = TextInputCommandKind::BeginComposition;
  composition.target = TextRange{0, 1};
  TextInputCommand update;
  update.kind = TextInputCommandKind::UpdateComposition;
  update.text = "x";
  update.selection_after = TextSelection{1, 1};
  REQUIRE(runtime.HandleTextInputCommands({1, {composition, update}}).result_code == TextInputResultCode::Ok);
  REQUIRE(TextFieldShared().value.Get().composition == TextRange{0, 1});

  text_input.restarted_sessions.clear();
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(field->id, {SemanticActionKind::SetText, std::string("reset")}));
  REQUIRE(TextFieldShared().value.Get() == TextEditingValue::FromText("reset"));
  REQUIRE(text_input.restarted_sessions == std::vector<TextInputSessionId>{1});
  REQUIRE_FALSE(text_input.restarted_states.back().composition.has_value());
}

TEST_CASE("ThemeSwitchPreservesFocusedTextFieldEditingStateAndExtensions") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{ThemeSwitchTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  const detail::MountedNode* field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE_FALSE(field->extensions.empty());
  const std::uint64_t identity = field->identity;
  const NodeExtension* extension = field->extensions.front().extension.get();

  TextFieldPointer(runtime, PointerEventType::Down, 34.0F);
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  TextInputCommand begin;
  begin.kind = TextInputCommandKind::BeginComposition;
  begin.target = TextRange{1, 3};
  TextInputCommand update;
  update.kind = TextInputCommandKind::UpdateComposition;
  update.text = "xy";
  update.selection_after = TextSelection{3, 3};
  REQUIRE(runtime.HandleTextInputCommands({1, {begin, update}}).result_code == TextInputResultCode::Ok);
  const TextEditingValue editing = TextFieldShared().value.Get();
  REQUIRE(editing.composition.has_value());

  text_input.started_sessions.clear();
  text_input.restarted_sessions.clear();
  text_input.stopped_sessions.clear();
  text_field_dark_theme = true;
  runtime.BuildFrame();

  field = FindMountedKind(*runtime.RootNode(), detail::NodeKind::TextField);
  REQUIRE(field != nullptr);
  REQUIRE(field->identity == identity);
  REQUIRE(field->extensions.front().extension.get() == extension);
  REQUIRE(TextFieldShared().value.Get() == editing);
  REQUIRE(runtime.QueryTextInputContext(1, 0, editing.text.size()).selection == editing.selection);
  REQUIRE(runtime.QueryTextInputContext(1, 0, editing.text.size()).composition == editing.composition);
  REQUIRE(text_input.started_sessions.empty());
  REQUIRE(text_input.restarted_sessions.empty());
  REQUIRE(text_input.stopped_sessions.empty());
}

TEST_CASE("TestTextFieldPresentationMovementUpdatesImeGeometryWithoutLayout") {
  ResetTextFieldState();
  TextFieldPlatformInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;
  UiWindow runtime{OffsetTextFieldApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 80.0F}});
  runtime.BuildFrame();
  TextFieldPointer(runtime, PointerEventType::Down, 20.0F);

  const auto* field = runtime.RootNode()->children.front().get();
  const std::uint64_t layout_revision = field->layout_revision;
  const TextInputState initial_state = text_input.started_states.back();
  const TextInputGeometry initial_geometry = text_input.started_geometry.back();
  const TextInputPositionResult initial_position =
      runtime.QueryTextInputPosition(1, {initial_geometry.caret.x, initial_geometry.caret.y});
  text_input.updated_states.clear();
  text_input.updated_geometry.clear();

  text_field_offset = true;
  runtime.BuildFrame();

  field = runtime.RootNode()->children.front().get();
  REQUIRE(field->layout_revision == layout_revision);
  REQUIRE(text_input.updated_states.size() == 1);
  REQUIRE(text_input.updated_states.back() == initial_state);
  REQUIRE(text_input.updated_geometry.back().caret.x == initial_geometry.caret.x + 40.0F);
  REQUIRE(
      runtime.QueryTextInputPosition(
          1,
          {text_input.updated_geometry.back().caret.x, text_input.updated_geometry.back().caret.y}
      ) == initial_position
  );

  runtime.BuildFrame();
  REQUIRE(text_input.updated_states.size() == 1);
}

} // namespace huxerui::test
