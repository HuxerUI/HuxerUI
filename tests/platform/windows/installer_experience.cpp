#include <catch2/catch_amalgamated.hpp>

#include "windows_installer_experience.h"

using namespace huxerui::windows;
using huxerui::detail::InstallerCanLaunch;

TEST_CASE("Only successful interactive installs can launch an application without elevation") {
  InstallerStatus status;
  status.phase = InstallerPhase::Completed;
  status.action = InstallerAction::Install;
  REQUIRE(InstallerCanLaunch(status, true, false));
  REQUIRE_FALSE(InstallerCanLaunch(status, false, false));
  REQUIRE_FALSE(InstallerCanLaunch(status, true, true));
  for (auto action : {InstallerAction::Repair, InstallerAction::Uninstall}) {
    status.action = action;
    REQUIRE_FALSE(InstallerCanLaunch(status, true, false));
  }
  status.action = InstallerAction::Install;
  status.restart = InstallerRestart::Required;
  REQUIRE_FALSE(InstallerCanLaunch(status, true, false));
  status.restart = InstallerRestart::None;
  for (auto phase : {InstallerPhase::Applying, InstallerPhase::Canceled, InstallerPhase::Failed}) {
    status.phase = phase;
    REQUIRE_FALSE(InstallerCanLaunch(status, true, false));
  }
}
