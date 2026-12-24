#include <ctskit/core.h>

#include <huxerui/huxerui.h>

#include <cts_core_resources.h>

namespace ctskit {

std::string UseCoreName() {
  return huxerui::UseString(cts_core::strings::name);
}

} // namespace ctskit
