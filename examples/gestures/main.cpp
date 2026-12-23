#include <huxerui/huxerui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>

using namespace huxerui;

namespace {

struct Poster {
  int id;
  std::string title;
  Color ink;
  bool ready;
};

[[huxerui::composable]]
View PosterPreview(Poster poster) {
  const auto scale = UseState(1.0F);
  const auto angle = UseState(0.0F);
  const auto fingers = UseState<std::uint32_t>(0);
  const auto reset = [=] {
    scale = 1.0F;
    angle = 0.0F;
  };
  const auto& colors = UseTheme().colors;
  return Column {
    Stack {
      Column {
        Text("STUDIO   /   0" + std::to_string(poster.id), TextRole::Label).With(Foreground(Color::White())),
        Spacer().With(Grow()),
        Text(poster.title, TextRole::Title).With(Foreground(Color::White())),
        Text(poster.ready ? "Ready to publish" : "Draft").With(Foreground(Color::White())),
      }.With(
          Frame{174.0F, 196.0F}, Padding(14), CornerRadius(12),
          Background(poster.ink), Scale(scale), Rotation(angle)
      ),
    }.With(
        Frame{.height = 260.0F}, Background(colors.surface_container_low), CornerRadius(16), ClipChildren(),
        Align(HorizontalAlignment::Center, VerticalAlignment::Center), TransformGesture{}
    ).On<TransformEvents::Started>([=](const TransformEvent& event) { fingers = event.pointer_count; })
        .On<TransformEvents::Changed>([=](const TransformEvent& event) {
          scale = std::clamp(scale * event.scale, 0.35F, 3.0F);
          angle += event.rotation * 180.0F / std::numbers::pi_v<float>;
          fingers = event.pointer_count;
        })
        .On<TransformEvents::Ended>([=](const TransformEvent&) { fingers = 0; })
        .On<TransformEvents::Canceled>([=](const TransformEvent&) { fingers = 0; }),
    Flow {
      Text::Format("{}%  /  {}°  /  {} touches", std::lround(scale * 100), std::lround(float(angle)), fingers),
      Button("Rotate").OnClick([angle] { angle += 15.0F; }),
      Button("Reset").OnClick(reset),
    }.With(Spacing(10), CrossAlign(CrossAxisAlignment::Center)),
  }.With(Spacing(10), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View PosterDesk() {
  static const std::array<Poster, 3> posters{{
      {1, "Daybreak", Color::Rgb(171, 64, 42), true},
      {2, "Tidelines", Color::Rgb(17, 104, 112), true},
      {3, "After hours", Color::Rgb(76, 57, 154), false},
  }};
  const auto selected = UseState<std::size_t>(0);
  const auto queue = UseStateList<Poster>();
  const auto hovering = UseState(false);
  const auto status = UseState(std::string{"Drag a poster here to print, or into another app to copy its title."});
  const auto& colors = UseTheme().colors;
  const auto can_print = [queue](const Poster& poster) {
    if (!poster.ready) return false;
    for (std::size_t i = 0; i < queue.Size(); ++i) {
      if (queue[i].id == poster.id) return false;
    }
    return true;
  };
  Views choices;
  for (std::size_t i = 0; i < posters.size(); ++i) {
    const Poster poster = posters[i];
    auto preview = [poster] {
      return Text(poster.title).With(Padding(14), Background(poster.ink), Foreground(Color::White()), CornerRadius(12));
    };
    choices.Add(Column {
      Text(poster.title, TextRole::Label).With(Foreground(Color::White())),
      Text(poster.ready ? "Ready" : "Draft").With(FontSize(12), Foreground(Color::White())),
    }.With(
        Padding(12), Spacing(4), CornerRadius(12), Background(poster.ink),
        Border{selected == i ? colors.primary : Color::Transparent(), 3},
        DragSource(poster, preview, DragGesture{.minimum_press_duration = std::chrono::duration<double>{0.18}})
            .OfferContent({.text = poster.title})
    ).OnClick([=] { selected = i; })
        .On<DragSourceEvents::Started>([=](const DragEvent&) {
          status = can_print(poster) ? "Drop to queue this poster." : "Only new, finished posters can be queued.";
        })
        .On<DragSourceEvents::Ended>([=](const DragDropResult& result) {
          if (result.dropped_externally) status = "Title shared.";
          else if (!result.dropped && can_print(poster)) status = "Poster returned to the desk.";
        })
        .On<DragSourceEvents::Canceled>([=](const DragEvent&) { status = "Drag canceled."; })
        .Key(poster.id));
  }

  return ScrollView {
    Column {
      Text("Print studio", TextRole::Title),
      Text("Select a poster. Pinch and rotate the preview with two fingers."),
      PosterPreview(posters[selected]).Key(posters[selected].id),
      Flow {std::move(choices)}.With(Spacing(8)),
      Text("Drop a title to select a poster, or a link to show its address.")
          .With(Padding(12), Background(colors.surface_container_low), CornerRadius(12),
                ContentDropTarget::Accepts({.formats = {.text = true, .uri = true}, .allows_multiple = false}))
          .On<ContentDropEvents::Dropped>([=](const auto& items, const ExternalDropEvent&) {
            const auto& item = items.front();
            for (std::size_t i = 0; i < posters.size(); ++i) {
              if (item.text == posters[i].title) {
                selected = i;
                status = posters[i].title + " selected.";
                return;
              }
            }
            status = item.uri ? "Reference: " + item.uri->ToString() : "No poster matches that title.";
          })
          .On<ContentDropEvents::Failed>([=](const IoError&, const ExternalDropEvent&) {
            status = "Drop a single title or reference link.";
          }),
      Column {
        Text(hovering ? "Release to print" : "Print queue", TextRole::Title),
        Text(status),
        ForEach(queue, [](const Poster& item) { return Text(item.title).Key(item.id); }),
      }.With(
          Frame{.min_height = 116.0F}, Padding(16), Spacing(6), CornerRadius(16),
          Background(hovering ? colors.primary_container : colors.surface_container_low),
          Border{hovering ? colors.primary : colors.outline, 1}, DropTarget::Accepts<Poster>(can_print)
      ).On<DropEvents<Poster>::Entered>([=](const Poster&, const DropEvent&) { hovering = true; })
          .On<DropEvents<Poster>::Exited>([=](const Poster&, const DropEvent&) { hovering = false; })
          .On<DropEvents<Poster>::Dropped>([=](const Poster& poster, const DropEvent&) {
            hovering = false;
            queue.PushBack(poster);
            status = poster.title + " queued.";
          }),
      Button("Clear queue").OnClick([=] {
        queue.Clear();
        status = "Drag another poster to print.";
      }).With(Enabled(!queue.Empty())),
    }.With(Padding(18), Spacing(12), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(ScrollBar(), Background(colors.background));
}

} // namespace

View App() { return PosterDesk(); }

const Application application{App, {.window = {.title = "Print Studio", .initial_size = {620.0F, 760.0F}}}};
