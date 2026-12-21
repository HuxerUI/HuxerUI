#include "gallery.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace gallery {

using namespace huxerui;

namespace {

constexpr float clip_length = 3.0F;
constexpr float total = clip_length * 3;
constexpr std::array names{"Orbit", "Echo", "Fold"};
constexpr std::array tones{
    Color::Rgb(25, 69, 250), Color::Rgb(255, 77, 28), Color::Rgb(151, 193, 41),
    Color::Rgb(147, 49, 250), Color::Rgb(68, 69, 82),
};

std::size_t Index(float time) {
  return std::min<std::size_t>(2, static_cast<std::size_t>(time / clip_length));
}

std::string Seconds(float time) {
  const int tenths = static_cast<int>(time * 10 + 0.001F);
  return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
}

float PanelWidth(float width) {
  return std::clamp(width * 0.24F, 236.0F, 277.0F);
}

float PreviewWidth(Gallery gallery) {
  if (gallery.Compact()) {
    const float available = std::clamp(gallery.height - 360.0F, 96.0F, 304.0F);
    return std::clamp(gallery.width - 28, 120.0F, available * 16 / 9);
  }
  return std::min(gallery.width - PanelWidth(gallery.width) - 32, std::max(360.0F, gallery.height - 340) * 16 / 9);
}

struct Change {
  std::size_t index;
  Clip clip;

  bool operator==(const Change&) const = default;
};

enum class Playback { Paused, Entrance, Sequence };

struct Player {
  State<Film> film;
  std::shared_ptr<FormCache> forms;
  float width;
  State<float> clock;
  State<std::size_t> selected;
  State<Playback> playback;
  State<int> cue;
  State<std::vector<Change>> undo;
  State<std::vector<Change>> redo;

  // A palette change replaces both the lighting and the thumbnail for this scene.
  const FormArt& Art(std::size_t index) const {
    auto& art = (*forms)[index];
    const auto palette = film->clips[index].palette;
    if (!art || art->palette != palette) art = MakeFormArt(index, palette);
    return *art;
  }

  bool Playing() const {
    const Playback mode = playback;
    return mode != Playback::Paused;
  }

  void Seek(float time) const {
    clock = time;
    selected = Index(time);
    playback = Playback::Paused;
    film.Update([time](Film& value) { value.time = time; });
    cue += 1;
  }

  void Replay(std::size_t index) const {
    selected = index;
    clock = index * clip_length;
    playback = Playback::Entrance;
    cue += 1;
  }

  void Edit(Clip clip, bool record = true) const {
    const std::size_t index = selected;
    if (record) {
      undo.Update([&](auto& history) {
        if (history.size() == 40) history.erase(history.begin());
        history.push_back({index, film->clips[index]});
      });
      redo = std::vector<Change>{};
    }
    if (Playing()) Seek(clock);
    film.Update([&](Film& value) { value.clips[index] = std::move(clip); });
  }

  void Restore(bool forward) const {
    const auto source = forward ? redo : undo;
    const auto target = forward ? undo : redo;
    if (source->empty()) return;
    const auto change = source->back();
    source.Update([](auto& history) { history.pop_back(); });
    target.Update([&](auto& history) { history.push_back({change.index, film->clips[change.index]}); });
    Seek(change.index * clip_length + change.clip.duration);
    Edit(change.clip, false);
  }
};

struct PlaybackClock {
  class Extension;
  Player player;
};

class PlaybackClock::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const PlaybackClock& clock) : player_(clock.player) {}

  void Update(ViewNode&, const PlaybackClock& clock) {
    player_ = clock.player;
  }

  FrameResult OnFrame(ViewNode&, const FrameInfo& frame) override {
    const Playback mode = player_.playback;
    if (mode == Playback::Paused) return {};
    // Re-anchor on seek or replay, keeping the same time base across scene changes and dropped frames.
    if (cue_ != player_.cue) {
      cue_ = player_.cue;
      origin_ = frame.timestamp - player_.clock;
      return {.needs_frame = true};
    }
    const std::size_t index = player_.selected;
    const float end = mode == Playback::Entrance ? index * clip_length + player_.film->clips[index].duration : total;
    const double elapsed = frame.timestamp - origin_;
    if (elapsed >= end && (mode == Playback::Entrance || !player_.film->loop)) {
      player_.Seek(end);
      return {};
    }
    const float next = static_cast<float>(std::fmod(elapsed, total));
    player_.clock = next;
    if (Index(next) != index) player_.selected = Index(next);
    return {.needs_frame = true};
  }

private:
  Player player_;
  int cue_ = -1;
  double origin_ = 0;
};

[[huxerui::composable]]
View Artwork(Player player, std::size_t index) {
  const auto& clip = player.film->clips[index];
  const float fraction = std::clamp(player.clock / clip_length - static_cast<float>(index), 0.0F, 1.0F);
  auto artwork = player.forms ? Form(player.Art(index), clip.poster.title.text, fraction) :
      Print(clip.poster, 1 + fraction * 0.072F);
  return std::move(artwork).With(Frame{player.width, player.width * 0.5625F});
}

// The stack is local to the preview, so the transition never captures the editor or the timeline.
void Enter(NavigationController navigation, Player player, std::size_t index) {
  const auto& clip = player.film->clips[index];
  const auto spec = MakeTransition(clip.effect, clip.duration);
  navigation.Replace([=] { return Artwork(player, index).With(PageTransition{.replace = spec}); });
}

[[huxerui::composable]]
View Opening(Player player, std::size_t index) {
  // Decide once per keyed scene. Resuming halfway through a clip must keep its current artwork.
  const bool animate = UseState(player.Playing() && !UseTheme().motion.reduced_motion);
  const auto nav = UseNavigation();
  Lifecycle([=] {
    if (animate) Enter(nav, player, index);
  });
  return Artwork(player, animate ? (index + 2) % 3 : index);
}

[[huxerui::composable]]
View Stage(Player player) {
  const std::size_t index = player.selected;
  return Stack {
    NavigationStack(Opening, player, index)
        .With(Frame{player.width, player.width * 0.5625F})
        .Key(player.cue * 3 + static_cast<int>(index)),
  }.With(centered, Padding(14.0F), Background(UseTheme().colors.surface_container_high));
}

[[huxerui::composable]]
View Editor(Gallery gallery, Player player) {
  const auto dialog = UseDialog();
  const std::size_t index = player.selected;
  const auto clip = player.film->clips[index];
  const auto previous = (index + 2) % 3;
  const auto scene = UseSceneTransition();
  const bool dark = UseTheme().brightness == ThemeBrightness::Dark;
  std::vector<std::string> effects{
      "Prism sweep", "Split gate", "Cascade mosaic", "Circular reveal", "Circular close",
      "Diagonal sweep", "Venetian blinds", "Orbit & settle", "Curtain lift", "Crimson rift",
  };
  const auto rename = [=](const TextEditingValue& value) {
    auto next = clip;
    next.poster.title = value;
    player.Edit(next, clip.poster.title.text != value.text);
  };
  const auto change = [=](std::size_t i) {
    auto next = clip;
    next.effect = static_cast<Effect>(i);
    player.Edit(next);
    player.Replay(index);
  };
  const auto replace = [=] {
    player.Seek(player.clock);
    dialog.Show(PhotoPicker, gallery, [=](std::size_t i) {
      auto next = clip;
      next.poster = PhotoPoster(gallery.album, i);
      next.poster.title = TextEditingValue::FromText(gallery.album->Name(i));
      next.poster.position.y = 0.67F;
      next.poster.border = next.poster.stamp = false;
      player.Edit(next);
      player.Replay(index);
    });
  };
  Views swatches;
  for (std::size_t i = 0; i < tones.size(); ++i) {
    swatches.push_back(Stack {
      clip.palette == i ? Symbol(images::check, Color::White()) : View{},
    }.With(Frame{29.0F, 29.0F}, CornerRadius(15), centered, Background(tones[i])).OnClick([=] {
      auto next = clip;
      next.palette = i;
      player.Edit(next);
    }));
  }
  return Column {
    Row {
      Text("Scene 0" + std::to_string(index + 1), TextRole::Title).With(FontSize(15), Grow()),
      Caption("3.0 s"),
    }.With(CrossAlign(middle)),
    Field("Title", TextField(clip.poster.title).MaxLength(32).OnChanged(rename).Key(index)),
    player.forms ? Field("Palette", Row(std::move(swatches)).With(Spacing(10.0F))) :
        Action("Replace from library", images::grid, replace),
    Divider(),
    Row {
      Text("Entrance", TextRole::Title).With(FontSize(15)),
      Spacer().With(Grow()),
      Text("From " + player.film->clips[previous].poster.title.text)
          .LineLimit(1).Overflow(TextOverflow::Ellipsis).With(FontSize(12), Frame{.max_width = 110.0F}),
    }.With(CrossAlign(middle)),
    Inspectable(gallery, Sample::Effect, Picker(std::move(effects), static_cast<std::size_t>(clip.effect), change)),
    Field("Duration    " + Seconds(clip.duration) + " s", Inspectable(gallery, Sample::Duration,
        Slider(clip.duration).Range(0.2F, 1.8F).Step(0.1F).OnChanged([=](float value) {
          auto next = clip;
          next.duration = value;
          player.Edit(next);
        }))),
    Row {
      Button("Replay entrance").OnClick([=] { player.Replay(index); }).With(Grow()),
      IconButton(images::palette, "Switch theme with this effect")
          .OnClick([=] {
            scene.RunFromCurrentInteraction(MakeTransition(clip.effect, clip.duration), [=] {
              gallery.appearance = dark ? 1 : 2;
            });
          }).With(Tooltip("Switch theme with this effect")),
    }.With(Spacing(6.0F), CrossAlign(middle)),
  }.With(Padding(16.0F), Spacing(14.0F), CrossAlign(fill));
}

[[huxerui::composable]]
View Counter(Player player, bool compact) {
  return Text("00:0" + Seconds(player.clock) + (compact ? "" : "  /  00:09.0"))
      .Style({Font::Monospace(12), UseTheme().colors.on_surface});
}

[[huxerui::composable]]
View Scrubber(Gallery gallery, Player player) {
  auto style = UseEnvironment<SliderStyle>();
  style.track_height = 2;
  style.thumb_width = style.hovered_thumb_width = style.pressed_thumb_width = 8;
  style.thumb_height = style.hovered_thumb_height = style.pressed_thumb_height = 15;
  style.height = 24;
  style.thumb = UseTheme().colors.primary;
  return ProvideEnvironment(style, Inspectable(gallery, Sample::Scrub,
      Slider(player.clock).Range(0, total).OnChanged([=](float time) { player.Seek(time); })));
}

[[huxerui::composable]]
View Playhead(Player player) {
  const float fraction = player.clock / total;
  return Canvas([fraction, color = UseTheme().colors.primary](PaintContext& paint, Size size) {
    const float x = 4 + fraction * (size.width - 8);
    paint.DrawLine({x, 0}, {x, size.height}, Color::White(), StrokeStyle{.width = 3});
    paint.DrawLine({x, 0}, {x, size.height}, color, StrokeStyle{.width = 1.8F});
  });
}

[[huxerui::composable]]
View Timeline(Gallery gallery, Player player) {
  const bool compact = gallery.Compact();
  const auto& c = UseTheme().colors;
  const std::size_t index = player.selected;
  const bool playing = player.Playing();
  const auto toggle = [=] {
    if (playing) {
      player.Seek(player.clock);
    } else {
      if (player.clock >= total) player.Seek(0);
      player.playback = Playback::Sequence;
    }
  };
  auto play = UseEnvironment<IconButtonStyle>();
  play.normal.foreground = c.on_primary;
  play.normal.background = c.primary;
  play.normal.corner_radii = CornerRadii{22.0F};
  play.minimum_interactive_size = compact ? 44.0F : 38.0F;
  constexpr std::array paper{Color::Rgb(225, 235, 255), Color::Rgb(255, 228, 205), Color::Rgb(23, 46, 40)};
  Views clips;
  for (std::size_t i = 0; i < 3; ++i) {
    const auto& clip = player.film->clips[i];
    const Color ink = i == 2 ? Color::Rgb(223, 255, 219) : Color::Rgb(23, 38, 63);
    auto clear = paper[i];
    clear.alpha = 0;
    clips.push_back(Stack {
      player.forms ? FormThumbnail(player.Art(i)) : View(Image(clip.poster.Image()).Fit(ImageFit::Cover)),
      Column {
        Spacer().With(Grow()),
        Text("0" + std::to_string(i + 1)).With(FontSize(11), Foreground(ink)),
        Text(clip.poster.title.text, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis)
            .With(FontSize(compact ? 12.0F : 13.0F), Foreground(ink)),
        Spacer().With(Grow()),
      }.With(
          Spacing(2.0F), Padding(EdgeInsets::Symmetric(compact ? 6.0F : 13.0F, 0)),
          Background(LinearGradient{.start = {}, .end = {1, 0},
              .stops = {{0, paper[i]}, {compact ? 0.42F : 0.31F, paper[i]}, {compact ? 0.92F : 0.59F, clear}}}),
          CornerRadius(8), Border{i == index ? c.primary : Color::Transparent(), 2.5F}
      ),
    }.With(
        stretch, Grow(), CornerRadius(8), ClipChildren(), UseTheme().interactions.indication,
        Semantics{.role = SemanticRole::Button, .label = clip.poster.title.text}
    ).OnClick([=] { player.Replay(i); }));
  }
  Views ticks;
  for (int i = 0; i <= 9; ++i) {
    if (i > 0) ticks.push_back(Spacer().With(Grow()));
    ticks.push_back(Caption(std::to_string(i) + "s"));
  }
  return Column {
    Row {
      Counter(player, compact).With(Grow()),
      IconButton(images::left, "Previous").OnClick([=] { player.Replay((index + 2) % 3); }),
      ProvideEnvironment(play, Inspectable(gallery, Sample::Play,
          IconButton(playing ? images::pause : images::play, playing ? "Pause" : "Play").OnClick(toggle))),
      IconButton(images::right, "Next").OnClick([=] { player.Replay((index + 1) % 3); }),
      Stack {
        IconButton(images::reset, "Loop").OnClick([=] {
          player.film.Update([](Film& film) { film.loop = !film.loop; });
        }).With(Background(player.film->loop ? c.primary_container : Color::Transparent()), CornerRadius(10)),
      }.With(Grow(), Align(HorizontalAlignment::End, VerticalAlignment::Center)),
    }.With(CrossAlign(middle)),
    Row(std::move(ticks)),
    Scrubber(gallery, player),
    Stack {
      Row(std::move(clips)).With(Spacing(5.0F), CrossAlign(fill)),
      Playhead(player),
    }.With(stretch, Frame{.height = 58.0F}),
  }.With(CrossAlign(fill), Padding(compact ? 11.0F : 14.0F), Spacing(3.0F));
}

[[huxerui::composable]]
View Studio(Gallery gallery, State<Film> film, bool forms) {
  const std::size_t selected = Index(film->time);
  const bool replay = film->time == selected * clip_length;
  const Player player{
      film, forms ? gallery.forms : nullptr, PreviewWidth(gallery), UseState(film->time), UseState(selected),
      UseState(replay ? Playback::Entrance : Playback::Paused), UseState(0),
      UseState(std::vector<Change>{}), UseState(std::vector<Change>{}),
  };
  const bool compact = gallery.Compact();
  const float panel = PanelWidth(gallery.width);
  auto stage = Stage(player);
  auto editor = Editor(gallery, player);
  auto timeline = Timeline(gallery, player);
  return Column {
    Row {
      gallery.width < 500 ? View{} : Text("Motion studio", TextRole::Title).With(Padding(EdgeInsets{.right = 10})),
      Picker({"Dolomites", "Form studies"}, gallery.project, [=](std::size_t next) {
        player.Seek(player.clock);
        gallery.project = next;
      }).With(Frame{.width = 150.0F}),
      Spacer().With(Grow()),
      IconButton(images::left, "Undo").OnClick([=] { player.Restore(false); })
          .With(Enabled(!player.undo->empty()), Tooltip("Undo")),
      IconButton(images::right, "Redo").OnClick([=] { player.Restore(true); })
          .With(Enabled(!player.redo->empty()), Tooltip("Redo")),
    }.With(Spacing(5.0F), Padding(EdgeInsets::Symmetric(14, 9)), CrossAlign(middle)),
    Divider(),
    compact ? CompactEditor(gallery, std::move(stage), Column {
      std::move(timeline),
      Divider(),
      std::move(editor),
    }.With(CrossAlign(fill))) : View(Column {
      Row {
        std::move(stage).With(Grow()),
        std::move(editor).With(Frame{.width = panel}),
      }.With(CrossAlign(fill)),
      Divider(),
      std::move(timeline),
    }.With(CrossAlign(fill))),
  }.With(CrossAlign(fill), PlaybackClock{player});
}

} // namespace

Film NewFilm(bool abstract) {
  constexpr std::array effects{Effect::Iris, Effect::Diagonal, Effect::Mosaic};
  constexpr std::array durations{0.8F, 1.0F, 0.9F};
  Film film;
  for (std::size_t i = 0; i < 3; ++i) {
    auto poster = NewPoster(i);
    if (abstract) poster.title = TextEditingValue::FromText(names[i]);
    poster.position.y = 0.67F;
    poster.stamp = poster.border = false;
    film.clips[i] = Clip{std::move(poster), effects[i], durations[i], i};
  }
  return film;
}

[[huxerui::composable]]
View MotionPage(Gallery gallery) {
  return Studio(gallery, gallery.films[gallery.project], gallery.project != 0).Key(gallery.project == 0 ? 0 : 1);
}

} // namespace gallery
