#pragma once

#include "runtime_test_support.h"

#include <functional>
#include <vector>

namespace huxerui::test {

class TextFieldPlatformInput final : public PlatformTextInput {
public:
  void Start(
      TextInputSessionId session_id,
      const TextInputConfiguration& configuration,
      const TextInputState& state,
      const TextInputGeometry& geometry
  ) override {
    started_sessions.push_back(session_id);
    started_configurations.push_back(configuration);
    started_states.push_back(state);
    started_geometry.push_back(geometry);
    if (on_start) {
      on_start();
    }
  }

  void Update(TextInputSessionId session_id, const TextInputState& state, const TextInputGeometry& geometry) override {
    updated_sessions.push_back(session_id);
    updated_states.push_back(state);
    updated_geometry.push_back(geometry);
  }

  void Restart(
      TextInputSessionId session_id,
      const TextInputConfiguration& configuration,
      const TextInputState& state,
      const TextInputGeometry& geometry
  ) override {
    restarted_sessions.push_back(session_id);
    restarted_configurations.push_back(configuration);
    restarted_states.push_back(state);
    restarted_geometry.push_back(geometry);
  }

  void Stop(TextInputSessionId session_id) override {
    stopped_sessions.push_back(session_id);
  }

  void RequestShowKeyboard(TextInputSessionId session_id) override {
    show_requests.push_back(session_id);
  }

  std::vector<TextInputSessionId> started_sessions;
  std::vector<TextInputConfiguration> started_configurations;
  std::vector<TextInputState> started_states;
  std::vector<TextInputGeometry> started_geometry;
  std::vector<TextInputSessionId> updated_sessions;
  std::vector<TextInputState> updated_states;
  std::vector<TextInputGeometry> updated_geometry;
  std::vector<TextInputSessionId> restarted_sessions;
  std::vector<TextInputConfiguration> restarted_configurations;
  std::vector<TextInputState> restarted_states;
  std::vector<TextInputGeometry> restarted_geometry;
  std::vector<TextInputSessionId> stopped_sessions;
  std::vector<TextInputSessionId> show_requests;
  std::function<void()> on_start;
};

struct SharedTextFieldState {
  State<TextEditingValue> value;
  std::vector<TextEditingValue> changes;
  int submissions = 0;

  void Reset() {
    value = {};
    changes.clear();
    submissions = 0;
  }
};

inline SharedTextFieldState& TextFieldShared() {
  static SharedTextFieldState state;
  return state;
}

inline View TextFieldApp() {
  auto value = UseState(
      TextEditingValue::FromText(
          "a\xF0\x9F\x98\x80"
          "b"
      )
  );
  TextFieldShared().value = value;
  return Stack{
      TextField(value)
          .Placeholder("Name")
          .OnChanged([value](const TextEditingValue& changed) mutable {
            TextFieldShared().changes.push_back(changed);
            value = changed;
          })
          .OnSubmitted([] { ++TextFieldShared().submissions; })
          .With(huxerui::Frame{160.0F, 40.0F}),
  };
}

inline View EmptyTextFieldApp() {
  return Stack{
      TextField(TextEditingValue::FromText("")).Placeholder("Name").With(huxerui::Frame{160.0F, 40.0F}),
  };
}

inline void TextFieldPointer(UiWindow& runtime, PointerEventType type, float x, float y = 20.0F) {
  runtime.HandlePointerEvent({
      type,
      700,
      {x, y},
  });
}

inline const DrawRectCommand* FindTextFieldIndicator(
    const FlattenedScene& scene,
    Color color,
    float width,
    float height
) {
  for (const PaintCommand& command : scene.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && BrushIsColor(rect->brush, color) && rect->rect.width == width && rect->rect.height == height) {
      return rect;
    }
  }
  return nullptr;
}

} // namespace huxerui::test
