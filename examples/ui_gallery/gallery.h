#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <huxerui/huxerui.h>
#include <ui_gallery_resources.h>

namespace gallery {

namespace images = ui_gallery::images;
using Views = std::vector<huxerui::View>;
inline constexpr huxerui::Align centered{huxerui::HorizontalAlignment::Center, huxerui::VerticalAlignment::Center};
inline constexpr huxerui::Align stretch{huxerui::HorizontalAlignment::Stretch, huxerui::VerticalAlignment::Stretch};
inline constexpr auto middle = huxerui::CrossAxisAlignment::Center;
inline constexpr auto fill = huxerui::CrossAxisAlignment::Stretch;

#if defined(_WIN32) || (defined(__APPLE__) && TARGET_OS_OSX) || \
    (defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__))
inline constexpr bool desktop = true;
#else
inline constexpr bool desktop = false;
#endif
inline constexpr float title_bar_height = 54.0F;
inline constexpr float stacked_tabs_height = 42.0F;

enum Page : std::size_t { Explore, Planner, Library, Posters, Motion };
enum class Sample {
  Reserve, Guests, Departure, Discover, Chips, Filters, Budget, Sort, Refresh, Glass,
  Dialog, Date, Time, Stops, Reorder, Map, Packing, Progress, Menu,
  Tree, Split, Path, Grid, List, Jump, Drop, Select, Preview, Zoom, Name,
  Size, Border, Align, Drag, Picker, Effect, Duration, Play, Scrub,
};

struct Place {
  const char* name;
  const char* area;
  const char* elevation;
  const char* activity;
  const char* detail;
  int price;
  huxerui::ImageResource icon;
  std::array<int, 3> times;
  std::array<huxerui::ImageResource, 3> scenes;
};

inline const std::array places{
    Place{"Seceda", "Val Gardena", "2,519 m", "Cable car", "Ortisei to Seceda", 32, images::cable,
          {510, 730, 980}, {images::seceda, images::midday, images::last_ride}},
    Place{"Braies", "Val Pusteria", "1,496 m", "Rowboat hire", "One hour on the lake", 16, images::boat,
          {480, 690, 930}, {images::first_light, images::braies, images::sunset}},
    Place{"Lagazuoi", "Passo Falzarego", "2,752 m", "Alpine supper", "Rifugio Lagazuoi", 46, images::house,
          {1110, 1170, 1230}, {images::alpine_glow, images::twilight, images::lagazuoi}},
};

struct Stop {
  int id;
  std::size_t day;
  std::size_t place;
  int minute;
  std::string name;
  int guests = 0;
};

struct Trip {
  std::chrono::sys_days start{std::chrono::year{2026}/9/18};
  std::array<bool, 4> packed{true, false, true, false};
  std::size_t day = 0;
  int active = 1;
  int next_id = 7;
  std::vector<Stop> stops{
      {1, 0, 0, 430, "Meet in Ortisei"}, {2, 0, 0, 645, "Ridgeline photo walk"}, {3, 0, 0, 780, "Lunch on the terrace"},
      {4, 1, 1, 420, "Sunrise at the lake"}, {5, 1, 1, 840, "Forest trail"}, {6, 2, 2, 930, "Lagazuoi viewpoint"},
  };
};

struct Visit {
  std::size_t place = 0;
  std::size_t day = 0;
  std::size_t time = 0;
  int guests = 2;
};

struct Photo {
  huxerui::ImageResource image;
  const char* name;
  std::size_t place;
  const char* time;
};

inline const std::array photos{
    Photo{images::seceda, "The ascent", 0, "09:30"}, Photo{images::braies, "Lago di Braies", 1, "12:00"},
    Photo{images::lagazuoi, "Alpine nights", 2, "20:42"}, Photo{images::first_light, "First light", 1, "07:12"},
    Photo{images::last_ride, "Last ride", 0, "17:54"}, Photo{images::snow_line, "Snow line", 2, "13:00"},
    Photo{images::blue_hour, "Blue hour", 0, "20:42"}, Photo{images::alpine_glow, "Dolomite glow", 2, "18:06"},
    Photo{images::still_water, "Still water", 1, "10:30"},
};

inline constexpr std::array inks{
    huxerui::Color::Rgb(255, 253, 244), huxerui::Color::Rgb(25, 43, 68), huxerui::Color::Rgb(255, 230, 148),
    huxerui::Color::Rgb(255, 201, 170), huxerui::Color::Rgb(191, 244, 235),
};

struct Poster {
  std::size_t photo = 0;
  huxerui::ImageAsset imported;
  huxerui::TextEditingValue title;
  huxerui::TextEditingValue kicker;
  float size = 82.0F;
  huxerui::Point position{0.5F, 0.16F};
  std::size_t typeface = 0;
  std::size_t ink = 0;
  std::size_t alignment = 1;
  bool border = true;
  bool stamp = true;

  huxerui::ImageVariant Image() const {
    if (imported.HasValue()) return imported;
    return photos[photo].image;
  }

  bool operator==(const Poster&) const = default;
};

struct AlbumPhoto {
  huxerui::TextEditingValue name;
  std::size_t folder;
  bool favorite = false;
  bool removed = false;
  huxerui::ImageAsset imported;
  std::optional<Poster> draft;
};

struct Album {
  Album() {
    for (std::size_t i = 0; i < photos.size(); ++i) {
      items.push_back({huxerui::TextEditingValue::FromText(photos[i].name), photos[i].place, i < 5 && i % 2 == 0});
    }
  }

  huxerui::ImageVariant Image(std::size_t i) const {
    if (i < photos.size()) return photos[i].image;
    return items[i].imported;
  }

  std::string Name(std::size_t i) const {
    if (!items[i].name.text.empty()) return items[i].name.text;
    return i < photos.size() ? photos[i].name : "Untitled";
  }

  // Photo indices stay stable across folder moves, trash and published film scenes.
  std::vector<AlbumPhoto> items;
  std::size_t selected = 0;
  std::size_t filter = 0;
  std::size_t poster = 0;
};

enum class Effect {
  Prism,
  SplitGate,
  Mosaic,
  Iris,
  IrisClose,
  Diagonal,
  Shutters,
  Orbit,
  Curtain,
  Tear,
};

struct Clip {
  Poster poster;
  Effect effect;
  float duration;
  std::size_t palette;

  bool operator==(const Clip&) const = default;
};

struct Film {
  std::array<Clip, 3> clips;
  float time = 1.1F;
  bool loop = true;
};

struct FormArt {
  struct Thumbnail {
    huxerui::Size size{};
    huxerui::Bitmap image;
  };

  std::size_t index;
  std::size_t palette;
  huxerui::Bitmap lighting;
  std::shared_ptr<Thumbnail> thumbnail = std::make_shared<Thumbnail>();
};

using FormCache = std::array<std::optional<FormArt>, 3>;

// Keep durable edits above the page switch. Gestures, dialogs and playback belong to the visible page.
struct Gallery {
  huxerui::State<std::size_t> page;
  huxerui::State<std::optional<Sample>> inspect;
  huxerui::State<std::optional<Sample>> reveal;
  huxerui::State<std::size_t> appearance;
  huxerui::State<std::size_t> accent;
  huxerui::State<bool> glass;
  huxerui::State<Visit> visit;
  huxerui::State<Trip> trip;
  huxerui::State<Album> album;
  huxerui::State<std::size_t> project;
  std::array<huxerui::State<Film>, 2> films;
  std::shared_ptr<FormCache> forms;
  float width;
  float height;

  bool Compact() const { return width < 700.0F; }

  bool StackedTabs() const { return desktop ? width < 860.0F : Compact(); }

  float BarHeight() const { return desktop ? title_bar_height : Compact() ? 50.0F : 58.0F; }

  float HeaderHeight() const { return BarHeight() + (StackedTabs() ? stacked_tabs_height : 0.0F) + 1.0F; }

  bool Inspecting(Sample sample) const { return inspect->has_value() && inspect->value() == sample; }

  bool PinPreview() const {
    // A keyboard resize must not move the focused field into a different scroll view.
    return Compact() && !inspect->has_value() && (page == Posters || page == Motion);
  }
};

#if defined(__ANDROID__) || defined(__linux__)
inline constexpr auto serif = "serif";
#else
inline constexpr auto serif = "Georgia";
#endif

inline huxerui::Background PhotoFill(huxerui::ImageVariant image) {
  return {huxerui::ImageFill{.source = image, .fit = huxerui::ImageFit::Cover}};
}

huxerui::View Symbol(huxerui::ImageResource image, huxerui::Color tint, float size = 17.0F);
huxerui::View Caption(std::string text);
huxerui::View Field(std::string label, huxerui::View control);
huxerui::View Action(std::string label, huxerui::ImageResource icon, std::function<void()> click);
huxerui::View Toolbar(std::string title, std::string detail, huxerui::View action, bool compact);
huxerui::View Picker(std::vector<std::string> items, std::size_t selected, std::function<void(std::size_t)> change);
huxerui::View Inspectable(Gallery gallery, Sample sample, huxerui::View control);
huxerui::SurfaceStyle UseGlass(bool enabled);
huxerui::View Modal(Views children);
huxerui::View CompactEditor(Gallery gallery, huxerui::View preview, huxerui::View controls);

bool Matches(const std::string& text, const std::string& query);
void UseReveal(Gallery gallery, Sample sample, std::function<void()> show);
huxerui::View Magnify(huxerui::View content, huxerui::State<float> zoom, float width, float height);
huxerui::View ExplorePage(Gallery gallery);
huxerui::View PlannerPage(Gallery gallery);
huxerui::View LibraryPage(Gallery gallery);
huxerui::View PostersPage(Gallery gallery);
huxerui::View MotionPage(Gallery gallery);

Poster NewPoster(std::size_t index);
Poster PhotoPoster(const Album& album, std::size_t index);
huxerui::View AddScene(huxerui::DialogContext dialog, Gallery gallery, Poster poster);
huxerui::Transition MakeTransition(Effect effect, double duration);
Film NewFilm(bool abstract);
huxerui::View Print(const Poster& poster, float zoom = 1.0F);
FormArt MakeFormArt(std::size_t index, std::size_t palette);
huxerui::View Form(const FormArt& art, const std::string& title, float progress);
huxerui::View FormThumbnail(const FormArt& art);
huxerui::View PhotoPicker(huxerui::DialogContext dialog, Gallery gallery, std::function<void(std::size_t)> pick);

} // namespace gallery
