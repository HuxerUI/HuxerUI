#pragma once

#include <huxerui/paint.h>
#include <huxerui/text.h>

struct OH_Drawing_Canvas;

namespace huxerui::detail {

class TextLayoutBackend;

void PaintOhosText(OH_Drawing_Canvas* canvas, const DrawTextCommand& command, const TextLayoutBackend* prepared);
void PaintOhosTextRuns(OH_Drawing_Canvas* canvas, const DrawTextRunsCommand& command);

} // namespace huxerui::detail
