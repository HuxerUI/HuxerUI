#include <huxerui/huxerui.h>

#include <string>

using namespace huxerui;

[[huxerui::composable]]
View Counter(int step) {
  auto count = UseState(0);
  return Row {
    Text::Format(TextRole::Title, "{}", count),
    Button("+" + std::to_string(step)).OnClick([count, step] { count += step; }),
  }.With(Spacing(16), CrossAlign(CrossAxisAlignment::Center));
}

View App() {
  return Column {
    Counter(1),
    Counter(2),
  }.With(Padding(24), Spacing(12));
}

const Application application{App, {.window = {.title = "Counter", .initial_size = {360.0F, 240.0F}}}};
