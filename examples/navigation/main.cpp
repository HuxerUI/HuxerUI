#include <huxerui/huxerui.h>

#include <array>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <huxerui/web/navigation.h>
#endif

using namespace huxerui;

namespace {

struct Story {
  const char* key;
  const char* title;
  const char* summary;
  const char* description;
  Color color;
};

const std::array<Story, 2> stories{{
    {"horizons", "Quiet horizons", "A field guide to slowing down.",
     "Follow the coastline, leave the clock behind, and find a little room to breathe.", Color::Rgb(47, 107, 102)},
    {"rain", "After the rain", "Small moments, closer to home.",
     "A walk through familiar streets, soft reflections, and the colors we usually pass by.", Color::Rgb(157, 81, 59)},
}};

ThemeDefinition ReadingTheme() {
  auto theme = HuxerLightThemeSpec();
  theme.colors.primary = Color::Rgb(47, 107, 102);
  theme.colors.background = Color::Rgb(245, 242, 235);
  theme.colors.surface = Color::Rgb(255, 253, 248);
  theme.colors.on_surface = Color::Rgb(37, 47, 45);
  theme.colors.on_surface_variant = Color::Rgb(104, 113, 105);
  return HuxerThemeDefinition(theme);
}

struct ArcBounds {
  float lift = 20.0F;
  Rect Evaluate(Rect from, Rect to, float progress) const {
    return {
        from.x + (to.x - from.x) * progress,
        from.y + (to.y - from.y) * progress - lift * 4.0F * progress * (1.0F - progress),
        from.width + (to.width - from.width) * progress,
        from.height + (to.height - from.height) * progress,
    };
  }

  bool operator==(const ArcBounds&) const = default;
};

View Cover(const Story& story, float width) {
  return Canvas([color = story.color](PaintContext& paint, Size size) {
    paint.DrawRect({0.0F, 0.0F, size.width, size.height}, color, 8.0F);
    paint.PushClip({0.0F, 0.0F, size.width, size.height}, 8.0F);
    paint.DrawCircle({size.width * 0.68F, size.height * 0.3F}, size.width * 0.24F, Color::Rgb(245, 217, 160));
    Path hill;
    hill.MoveTo({0.0F, size.height * 0.6F})
        .CubicTo({size.width * 0.3F, size.height * 0.32F}, {size.width * 0.7F, size.height * 0.9F},
                 {size.width, size.height * 0.53F})
        .LineTo({size.width, size.height})
        .LineTo({0.0F, size.height})
        .Close();
    paint.FillPath(std::move(hill), Color::Rgb(18, 44, 46, 0.65F));
    paint.DrawRect({size.width * 0.15F, size.height * 0.82F, size.width * 0.4F, 2.0F}, Color::White());
    paint.PopClip();
  }).With(Frame{width, width * 1.25F}, Semantics{.label = std::string(story.title)});
}

View StoryTitle(const Story& story, const ThemeSpec& theme) {
  // Both pages use identical text styling; only its location changes.
  return Text(story.title)
      .Style({Font::System(20.0F).WithWeight(FontWeight::Bold), theme.colors.on_surface})
      .With(SharedElement(std::string(story.key) + "/title"));
}

View StoryDescription(const Story& story, bool detailed, const ThemeSpec& theme) {
  return Text(detailed ? story.description : story.summary)
      .Style({Font::System(detailed ? 15.0F : 13.0F), theme.colors.on_surface_variant})
      .With(SharedBounds(std::string(story.key) + "/description"));
}

struct ShelfRoute {
  int shelf = 0;

  bool operator==(const ShelfRoute&) const = default;
};

struct ArticleRoute {
  int article = 0;

  bool operator==(const ArticleRoute&) const = default;
};

using DemoRoute = std::variant<ShelfRoute, ArticleRoute>;

Frame PageFrame() {
  const auto size = UseWindow().ClientSize();
  return {size.width, size.height};
}

[[huxerui::composable]]
View Notes(State<TextEditingValue> draft) {
  const auto notes = UseNavigation();
  const auto library = UseRootNavigation<DemoRoute>();
  return Column {
    TextField(draft).Label("Reading notes").LineLimits(TextFieldLineLimits::MultiLine(2, 4))
        .OnChanged([draft](const TextEditingValue& text) { draft = text; }),
    Flow {
      Button("Done").OnClick([notes] { notes.Pop(); }),
      Button("Library").OnClick([library] { library.SetPath(NavigationPath<DemoRoute>{}); }),
    }.With(Spacing(8.0F)),
  }.With(Spacing(12.0F), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View NotesPreview() {
  const auto notes = UseNavigation();
  const auto draft = UseState(TextEditingValue{});
  return Column {
    Text(draft->text.empty() ? "Keep a thought about this story." : draft->text).LineLimit(3),
    Button("Edit notes").OnClick([=] { notes.Push(Notes, draft); }),
  }.With(Spacing(10.0F));
}

[[huxerui::composable]]
View Article(int index) {
  const auto navigation = UseNavigation<DemoRoute>();
  const auto& theme = UseTheme();
  const Story& story = stories[static_cast<std::size_t>(index)];
  const Transition fade{FadeTransition{}, TweenSpec{0.55, Easing::EaseInOut}};
  // Shared visuals must stay outside the nested navigation stack that owns the notes.
  return ScrollView {
    Column {
      Button("Back to shelf").OnClick([navigation] { navigation.Pop(); }),
      StoryTitle(story, theme),
      Stack {
        Cover(story, 136.0F).With(SharedElement(std::string(story.key) + "/cover").BoundsTransform(ArcBounds{})),
      }.With(Align(HorizontalAlignment::Center, VerticalAlignment::Center)),
      StoryDescription(story, true, theme),
      Divider(),
      NavigationStack(NotesPreview).With(Frame{.height = 224.0F}),
    }.With(Padding(20.0F), Spacing(14.0F), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(
      PageFrame(), ScrollBar(), Background(theme.colors.background),
      PageTransition{.push = fade, .pop = fade.Reversed(), .replace = fade}
  );
}

[[huxerui::composable]]
View Shelf(int shelf) {
  const auto navigation = UseNavigation<DemoRoute>();
  const auto& theme = UseTheme();
  Views cards;
  for (int i = 0; i < static_cast<int>(stories.size()); ++i) {
    const int index = shelf == 0 ? i : static_cast<int>(stories.size()) - 1 - i;
    const auto& story = stories[static_cast<std::size_t>(index)];
    cards.Add(Row {
      Cover(story, 64.0F).With(SharedElement(std::string(story.key) + "/cover")),
      Column {
        StoryTitle(story, theme),
        StoryDescription(story, false, theme),
        Text("Read story").With(Foreground(theme.colors.primary)),
      }.With(Spacing(6.0F), Grow()),
    }.With(
        Padding(16.0F), Spacing(16.0F), CrossAlign(CrossAxisAlignment::Center),
        Background(theme.colors.surface), CornerRadius(16.0F), theme.interactions.indication
    ).OnClick([navigation, index] { navigation.Push(ArticleRoute{index}); }).Key(story.key));
  }
  return ScrollView {
    Column {
      Flow {
        Button("Library").OnClick([navigation] { navigation.Pop(); }),
        Button(shelf == 0 ? "Oldest first" : "Newest first")
            .OnClick([navigation, shelf] { navigation.Replace(ShelfRoute{1 - shelf}); }),
      }.With(Spacing(8.0F)),
      Text("Field notes", TextRole::Title),
      std::move(cards),
    }.With(Padding(20.0F), Spacing(14.0F), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(PageFrame(), ScrollBar(), Background(theme.colors.background));
}

View ResolveDemoRoute(const DemoRoute& route) {
  if (const auto* shelf = std::get_if<ShelfRoute>(&route)) return Shelf(shelf->shelf);
  return Article(std::get<ArticleRoute>(route).article);
}

[[huxerui::composable]]
View Library() {
  const auto navigation = UseNavigation<DemoRoute>();
  const auto transition = UseSharedTransition();
  const auto expanded = UseState(false);
  const auto slow = UseState(false);
  const auto& theme = UseTheme();
  const Story& story = stories.front();
  return ScrollView {
    Column {
      Text("THE READING ROOM", TextRole::Label).With(Foreground(theme.colors.primary)),
      Text("Story of the day", TextRole::Title),
      Column {
        Cover(story, expanded ? 124.0F : 68.0F)
            .With(SharedElement("featured-cover").BoundsTransform(ArcBounds{})),
        Text(story.title, TextRole::Title),
        Text(expanded ? story.description : story.summary).With(SharedBounds("featured-summary")),
      }.With(
          Padding(18.0F), Spacing(10.0F), Background(theme.colors.surface),
          CornerRadius(16.0F), CrossAlign(CrossAxisAlignment::Center), transition.Scope()
      ),
      Flow {
        Button(expanded ? "Collapse" : "Preview").OnClick([=] {
          transition.Run(TweenSpec{slow ? 1.8 : 0.42, Easing::EaseInOut}, [expanded] { expanded = !expanded; });
        }),
        Switch("Slow motion", slow).OnChanged([slow](bool on) { slow = on; }),
      }.With(Spacing(12.0F), CrossAlign(CrossAxisAlignment::Center)),
      Button("Read now").OnClick([navigation] {
        navigation.SetPath(NavigationPath<DemoRoute>{{ShelfRoute{0}, ArticleRoute{0}}});
      }),
      Button("Browse the shelf").OnClick([navigation] { navigation.Push(ShelfRoute{0}); }),
    }.With(Padding(20.0F), Spacing(14.0F), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(PageFrame(), ScrollBar(), Background(theme.colors.background));
}

#ifdef __EMSCRIPTEN__

struct DemoRouteCodec {
  std::optional<NavigationPath<DemoRoute>> Decode(std::string_view location) const {
    const std::size_t fragment = location.find('#');
    if (fragment == std::string_view::npos) {
      return std::nullopt;
    }
    location.remove_prefix(fragment + 1);
    if (!location.starts_with("/navigation")) {
      return std::nullopt;
    }
    location.remove_prefix(std::string_view{"/navigation"}.size());

    std::vector<DemoRoute> routes;
    while (!location.empty()) {
      if (!location.starts_with('/')) {
        return std::nullopt;
      }
      location.remove_prefix(1);
      const std::size_t separator = location.find('/');
      const std::string_view kind = location.substr(0, separator);
      if (separator == std::string_view::npos) {
        return std::nullopt;
      }
      location.remove_prefix(separator + 1);
      const std::size_t value_end = location.find('/');
      const std::string_view value_text = location.substr(0, value_end);
      int value = 0;
      const auto [end, error] = std::from_chars(value_text.data(), value_text.data() + value_text.size(), value);
      if (error != std::errc{} || end != value_text.data() + value_text.size()) {
        return std::nullopt;
      }
      if (kind == "shelf" && routes.empty() && (value == 0 || value == 1)) {
        routes.emplace_back(ShelfRoute{value});
      } else if (kind == "article" && routes.size() == 1 && value >= 0 &&
                 static_cast<std::size_t>(value) < stories.size()) {
        routes.emplace_back(ArticleRoute{value});
      } else {
        return std::nullopt;
      }
      location = value_end == std::string_view::npos ? std::string_view{} : location.substr(value_end);
    }
    return NavigationPath<DemoRoute>(std::move(routes));
  }

  std::string Encode(const NavigationPath<DemoRoute>& path) const {
    std::string location = "#/navigation";
    for (const DemoRoute& route : path.Routes()) {
      std::visit(
          [&location](const auto& value) {
            using Route = std::decay_t<decltype(value)>;
            if constexpr (std::same_as<Route, ShelfRoute>) {
              location += "/shelf/" + std::to_string(value.shelf);
            } else {
              location += "/article/" + std::to_string(value.article);
            }
          },
          route
      );
    }
    return location;
  }
};

#endif

View App() {
  auto path = UseState(NavigationPath<DemoRoute>{});
#ifdef __EMSCRIPTEN__
  auto reader = web::BrowserNavigationStack(Library, path, ResolveDemoRoute, DemoRouteCodec{});
#else
  auto reader = NavigationStack(Library, path, ResolveDemoRoute);
#endif
  return Theme(ReadingTheme(), std::move(reader));
}

} // namespace

const Application application{
    App,
    {.window = {.title = "Reading Room", .initial_size = {540.0F, 680.0F}, .content_mode = WindowContentMode::SafeArea}}
};
