#pragma once

#include <huxerui/windows/installer.h>

namespace huxerui::detail {

inline bool InstallerCanLaunch(const windows::InstallerStatus& status, bool interactive, bool elevated) {
  return interactive && !elevated && status.phase == windows::InstallerPhase::Completed &&
         status.action == windows::InstallerAction::Install && status.restart == windows::InstallerRestart::None &&
         !status.prompt && !status.failure;
}

} // namespace huxerui::detail
