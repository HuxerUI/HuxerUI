export module ctskit.core;

import std;
import huxerui;
import cts_core.resources;

export namespace ctskit {

/// Resolves the core library's own string resource in the caller's composition scope.
std::string UseCoreName() {
  return huxerui::UseString(cts_core::strings::name);
}

} // namespace ctskit
