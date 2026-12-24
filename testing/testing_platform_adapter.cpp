#include "testing_internal.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <utility>

#include "text/text_internal.h"
#include "text/text_input_internal.h"

namespace huxerui::detail {
namespace {

// Scalar cells deliberately do not emulate native shaping, bidi, ligatures, or grapheme navigation.
class ReferenceTextLayout final : public TextLayoutBackend {
public:
  ReferenceTextLayout(std::string_view text, float size, float width, const TextLayoutOptions& options,
      std::span<const TextInlineObject> objects = {})
      : maximum_width_(width) {
    if (std::isnan(width) || width < 0) throw std::invalid_argument("HuxerUI testing text width is invalid");
    const auto append_line = [&](TextOffset offset) {
      const float top = lines_.empty() ? 0.0F : lines_.back().top + lines_.back().Height();
      lines_.push_back({{{offset, 0.0F}}, false, top, size, size * 1.25F - size});
    };
    append_line(0);
    offsets_.push_back(0);
    TextOffset offset = 0;
    auto object = objects.begin();
    for (std::size_t index = 0; index < text.size();) {
      Utf8CodePoint scalar;
      if (!DecodeCodePoint(text, index, scalar)) throw std::invalid_argument("HuxerUI testing text is invalid UTF-8");
      index += scalar.byte_length;
      if (IsMandatoryLineBreak(scalar.value)) {
        lines_.back().hard_break = true;
        ++offset;
        if (scalar.value == '\r' && index < text.size() && text[index] == '\n') {
          ++index;
          ++offset;
        }
        offsets_.push_back(offset);
        append_line(offset);
        continue;
      }
      const bool is_object = object != objects.end() && object->offset == offset;
      const float advance = is_object ? object->width : size * 0.6F;
      if (options.wrap != TextWrap::NoWrap && lines_.back().points.back().x > 0 &&
          lines_.back().points.back().x + advance > width) {
        append_line(offset);
      }
      auto& line = lines_.back();
      if (is_object) {
        line.ascent = std::max(line.ascent, object->ascent);
        line.descent = std::max(line.descent, object->descent);
        ++object;
      }
      offset += scalar.value > 0xFFFF ? 2 : 1;
      offsets_.push_back(offset);
      line.points.push_back({offset, line.points.back().x + advance});
    }
  }

  Size Measure() const override {
    float width = 0;
    for (const auto& line : lines_) width = std::max(width, line.points.back().x);
    return {std::min(width, maximum_width_), lines_.back().top + lines_.back().Height()};
  }

  TextLayoutMetrics Metrics() const {
    return {Measure(), lines_.front().ascent, lines_.back().top + lines_.back().ascent, lines_.size()};
  }

  std::vector<TextLineMetrics> LineMetrics() const override {
    std::vector<TextLineMetrics> result;
    result.reserve(lines_.size());
    for (const auto& line : lines_) {
      result.push_back({{line.points.front().offset, line.points.back().offset + (line.hard_break ? 1 : 0)},
                        {0, line.top, line.points.back().x, line.Height()}, line.top + line.ascent});
    }
    return result;
  }

  TextPosition HitTest(Point point) const override {
    std::size_t index = 0;
    while (index + 1 < lines_.size() && point.y >= lines_[index + 1].top) {
      ++index;
    }
    const auto& line = lines_[index];
    for (std::size_t i = 1; i < line.points.size(); ++i) {
      if (point.x < (line.points[i - 1].x + line.points[i].x) * 0.5F)
        return {line.points[i - 1].offset, TextAffinity::Downstream};
    }
    return {line.points.back().offset, index + 1 < lines_.size() && !line.hard_break
                                          ? TextAffinity::Upstream : TextAffinity::Downstream};
  }

  Rect CaretRect(TextOffset offset, TextAffinity affinity) const override {
    std::size_t line = 0;
    for (; line + 1 < lines_.size(); ++line) {
      const auto end = lines_[line].points.back().offset;
      if (offset < end || (offset == end && (affinity == TextAffinity::Upstream || lines_[line].hard_break))) break;
    }
    return {Position(lines_[line], offset), lines_[line].top, 1.0F, lines_[line].Height()};
  }

  std::vector<Rect> RangeRects(TextRange range) const override {
    std::vector<Rect> result;
    for (const auto& line : lines_) {
      const auto start = std::max(range.start, line.points.front().offset);
      const auto end = std::min(range.end, line.points.back().offset);
      if (start < end) result.push_back({Position(line, start), line.top,
                                        Position(line, end) - Position(line, start), line.Height()});
    }
    return result;
  }

  TextOffset PreviousCaretOffset(TextOffset offset) const override {
    const auto found = std::lower_bound(offsets_.begin(), offsets_.end(), offset);
    return found == offsets_.begin() ? 0 : *std::prev(found);
  }

  TextOffset NextCaretOffset(TextOffset offset) const override {
    const auto found = std::upper_bound(offsets_.begin(), offsets_.end(), offset);
    return found == offsets_.end() ? offsets_.back() : *found;
  }

private:
  struct Boundary { TextOffset offset; float x; };
  struct Line {
    std::vector<Boundary> points;
    bool hard_break;
    float top;
    float ascent;
    float descent;

    float Height() const { return ascent + descent; }
  };
  static float Position(const Line& line, TextOffset offset) {
    const auto found = std::lower_bound(line.points.begin(), line.points.end(), offset,
        [](const Boundary& point, TextOffset value) { return point.offset < value; });
    return found == line.points.end() ? line.points.back().x : found->x;
  }
  float maximum_width_;
  std::vector<Line> lines_;
  std::vector<TextOffset> offsets_;
};

} // namespace

TestingWindow::TestingWindow(std::shared_ptr<UiTestQueue> queue,
                                               const testing::UiTestOptions& options)
    : Runtime([queue](std::function<void()> callback) {
        std::scoped_lock lock(queue->mutex);
        if (!queue->closed) queue->callbacks.push_back(std::move(callback));
      }), configuration(options.resources), resources_(options.resource_provider) {}

std::chrono::steady_clock::time_point TestingWindow::TimerNow() const noexcept {
  return std::chrono::steady_clock::time_point(
      std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(time)));
}

std::function<void()> TestingWindow::ScheduleTimerAt(
    std::chrono::steady_clock::time_point deadline, std::function<void()> callback) {
  auto entry = std::make_shared<std::function<void()>>(std::move(callback));
  timers_.emplace(std::chrono::duration<double>(deadline.time_since_epoch()).count(), entry);
  return [entry] { *entry = {}; };
}

void TestingWindow::DeliverTimers() {
  std::vector<std::function<void()>> ready;
  while (!timers_.empty() && timers_.begin()->first <= time) {
    ready.push_back(std::move(*timers_.begin()->second));
    timers_.erase(timers_.begin());
  }
  for (auto& callback : ready) if (callback) callback();
}

std::optional<double> TestingWindow::NextTimerDeadline() {
  while (!timers_.empty() && !*timers_.begin()->second) timers_.erase(timers_.begin());
  return timers_.empty() ? std::nullopt : std::optional(timers_.begin()->first);
}

void TestingWindow::RequestFrameAt(double deadline) {
  if (!std::isfinite(deadline)) throw std::invalid_argument("HuxerUI testing frame deadline must be finite");
  if (!frame_deadline || deadline < *frame_deadline) frame_deadline = deadline;
}

FontMetrics TestingWindow::Metrics(const Font& font) {
  const float size = font.Size();
  return {.ascent = size, .descent = size * 0.25F, .underline_position = size * 0.1F,
          .underline_thickness = 1.0F, .strike_through_position = size * 0.4F, .strike_through_thickness = 1.0F};
}

TextRunMetrics TestingWindow::MeasureRun(std::string_view text, const TextStyle& style,
                                                const TextShapingOptions&) {
  ReferenceTextLayout layout(text, style.font.Size(), std::numeric_limits<float>::infinity(), {});
  const auto metrics = Metrics(style.font);
  const float width = layout.Measure().width;
  return {width, {0, -metrics.ascent, width, metrics.LineHeight()}, metrics};
}

TextLayoutMetrics TestingWindow::MeasureText(const AttributedText& text, const TextStyle& style,
                                                    float width, const TextLayoutOptions& options) {
  return ReferenceTextLayout(text.PlainText(), style.font.Size(), width, options, text.InlineObjects()).Metrics();
}

std::unique_ptr<TextLayoutBackend> TestingWindow::CreatePlatformTextLayout(
    const AttributedText& text, const TextStyle& style, float width, const TextLayoutOptions& options) {
  return std::make_unique<ReferenceTextLayout>(
      text.PlainText(), style.font.Size(), width, options, text.InlineObjects());
}

std::optional<InputStream> TestingWindow::OpenRead(std::string_view path) {
  return resources_ ? resources_->OpenRead(path) : std::nullopt;
}

bool TestingWindow::WriteText(std::string_view text) {
  if (!Utf16Length(text)) return false;
  clipboard_text = text;
  return true;
}

void TestingWindow::Start(TextInputSessionId id, const TextInputConfiguration& config,
                                  const TextInputState& state, const TextInputGeometry&) {
  input_state = state;
  input_state->session_id = id;
  input_action = config.action;
}

void TestingWindow::Update(TextInputSessionId id, const TextInputState& state, const TextInputGeometry&) {
  if (input_state && input_state->session_id == id) input_state = state;
}

void TestingWindow::Restart(TextInputSessionId id, const TextInputConfiguration& config,
                                     const TextInputState& state, const TextInputGeometry& geometry) {
  if (input_state && id == input_state->session_id) Start(id, config, state, geometry);
}

void TestingWindow::Stop(TextInputSessionId id) {
  if (input_state && id == input_state->session_id) {
    input_state.reset();
    input_action = TextInputAction::Default;
  }
}

} // namespace huxerui::detail
