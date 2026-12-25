#include <catch2/catch_amalgamated.hpp>
#include "font_test_support.h"
#include "web_text_internal.h"

using namespace huxerui;

TEST_CASE("WebTextFormatsCssFontStacksAndEscapesNamedFamilies") {
  REQUIRE(detail::FormatWebCssFont(Font::System(14.0F)) == "400 14px system-ui, sans-serif");
  REQUIRE(detail::FormatWebCssFont(Font::System(13.5F).WithWeight(FontWeight::SemiBold).WithSlant(FontSlant::Italic)) ==
          "italic 600 13.5px system-ui, sans-serif");

  const std::string monospace = detail::FormatWebCssFont(Font::Monospace(13.0F));
  REQUIRE(monospace ==
          "400 13px ui-monospace, \"SFMono-Regular\", Menlo, \"Cascadia Mono\", Consolas, \"Liberation Mono\", "
          "monospace");
  // Apple monospace families precede Windows families so Office-installed Consolas does not override Menlo on macOS,
  // and Western monospace families precede generic `monospace` to avoid NSimSun on Chinese Windows browsers.
  REQUIRE(monospace.find("Menlo") < monospace.find("Consolas"));
  REQUIRE(monospace.find("\"Cascadia Mono\"") < monospace.find(", monospace"));

  REQUIRE(detail::FormatWebCssFont(Font::Named("JetBrains \"Mono\" \\ Dev", 12.0F).WithWeight(FontWeight::Bold)) ==
          "700 12px \"JetBrains \\\"Mono\\\" \\\\ Dev\"");

  const Font custom = Font::FromBytes(test::TestFontBytes(FontWeight::Bold, FontSlant::Italic), 20.0F)
                          .WithWeight(FontWeight::Bold)
                          .WithSlant(FontSlant::Italic);
  REQUIRE(detail::FormatWebCssFont(custom) == "italic 700 20px system-ui, sans-serif");
  REQUIRE(detail::FormatWebCssFont(custom, "huxerui_font_42") == "normal 400 20px \"huxerui_font_42\"");
}

TEST_CASE("WebTextRecognizesHardBreakClustersWithoutChangingOffsets") {
  REQUIRE(detail::IsWebHardLineBreak("\n"));
  REQUIRE(detail::IsWebHardLineBreak("\r"));
  REQUIRE(detail::IsWebHardLineBreak("\r\n"));
  REQUIRE_FALSE(detail::IsWebHardLineBreak(""));
  REQUIRE_FALSE(detail::IsWebHardLineBreak(" "));
  REQUIRE_FALSE(detail::IsWebHardLineBreak("\n\n"));
}

TEST_CASE("WebTextDirectionUsesTheFirstStrongCharacter") {
  REQUIRE(detail::ResolveWebTextDirection("Hello", TextDirection::Auto) == TextDirection::LeftToRight);
  REQUIRE(detail::ResolveWebTextDirection("中文", TextDirection::Auto) == TextDirection::LeftToRight);
  REQUIRE(detail::ResolveWebTextDirection("עברית", TextDirection::Auto) == TextDirection::RightToLeft);
  REQUIRE(detail::ResolveWebTextDirection("العربية", TextDirection::Auto) == TextDirection::RightToLeft);
  REQUIRE(detail::ResolveWebTextDirection("🙂 العربية", TextDirection::Auto) == TextDirection::RightToLeft);
  REQUIRE(detail::ResolveWebTextDirection("123 English العربية", TextDirection::Auto) == TextDirection::LeftToRight);
}

TEST_CASE("WebTextDirectionHonorsAnExplicitDirection") {
  REQUIRE(detail::ResolveWebTextDirection("English", TextDirection::RightToLeft) == TextDirection::RightToLeft);
  REQUIRE(detail::ResolveWebTextDirection("العربية", TextDirection::LeftToRight) == TextDirection::LeftToRight);
}
