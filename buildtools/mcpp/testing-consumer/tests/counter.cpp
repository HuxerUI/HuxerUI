import std;
import huxerui;
import huxerui.testing;

using namespace huxerui;
using namespace huxerui::testing;

View Counter() {
  auto count = UseState(0);
  return Column {
    Text(std::to_string(count)).Key("count"),
    Button("Increment").OnClick([count] { ++count; }),
  };
}

int main() {
  Application application(Counter, {.show_debug_overlay = false});
  UiTest ui(application);
  auto label = ui.Find(UiSelector::Key("count"));
  if (label.One().text != "0") return 1;
  ui.Find(UiSelector::Text("Increment")).Tap();
  return label.One().text == "1" ? 0 : 1;
}
