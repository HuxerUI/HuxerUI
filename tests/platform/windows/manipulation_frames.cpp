#if !defined(HUXERUI_WINDOWS_7_COMPAT)
#include <catch2/catch_amalgamated.hpp>

#include "win32_manipulation_frames.h"

namespace huxerui::test {

TEST_CASE("Win32ManipulationFramesBoundContactWaitAndStopOnReadyOrCancellation") {
  detail::Win32ManipulationFrames frames;
  REQUIRE_FALSE(frames.NeedsFrame(1.0));
  frames.Contact(1.0);
  frames.StatusChanged(DIRECTMANIPULATION_READY);
  REQUIRE(frames.NeedsFrame(1.24));
  REQUIRE_FALSE(frames.NeedsFrame(1.25));
  frames.Contact(2.0);
  frames.StatusChanged(DIRECTMANIPULATION_RUNNING);
  REQUIRE(frames.NeedsFrame(3.0));
  frames.StatusChanged(DIRECTMANIPULATION_INERTIA);
  REQUIRE(frames.NeedsFrame(4.0));
  frames.StatusChanged(DIRECTMANIPULATION_READY);
  REQUIRE_FALSE(frames.NeedsFrame(4.01));
  frames.Contact(5.0);
  frames.Cancel();
  REQUIRE_FALSE(frames.NeedsFrame(5.01));
  frames.Contact(6.0);
  frames.StatusChanged(DIRECTMANIPULATION_RUNNING);
  frames.StatusChanged(DIRECTMANIPULATION_DISABLED);
  REQUIRE_FALSE(frames.NeedsFrame(6.01));
}

TEST_CASE("Win32ManipulationFramesSuppressOnlyDuplicateTouchpadWheelMessages") {
  detail::Win32ManipulationFrames frames;
  REQUIRE_FALSE(frames.SuppressWheel(0.0, IMDT_TOUCHPAD, false));
  frames.Contact(1.0);
  REQUIRE(frames.SuppressWheel(1.01, IMDT_TOUCHPAD, false));
  REQUIRE_FALSE(frames.SuppressWheel(1.3, IMDT_TOUCHPAD, false));
  frames.Contact(2.0);
  frames.StatusChanged(DIRECTMANIPULATION_RUNNING);
  REQUIRE(frames.SuppressWheel(3.0, IMDT_TOUCHPAD, false));
  REQUIRE_FALSE(frames.SuppressWheel(3.0, IMDT_MOUSE, false));
  REQUIRE_FALSE(frames.SuppressWheel(3.0, IMDT_UNAVAILABLE, false));
  REQUIRE_FALSE(frames.SuppressWheel(3.0, IMDT_TOUCHPAD, true));
  frames.StatusChanged(DIRECTMANIPULATION_INERTIA);
  REQUIRE(frames.SuppressWheel(4.0, IMDT_TOUCHPAD, false));
  frames.Cancel();
  REQUIRE_FALSE(frames.SuppressWheel(4.01, IMDT_TOUCHPAD, false));
}

} // namespace huxerui::test
#endif
