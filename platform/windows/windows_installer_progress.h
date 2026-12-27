#pragma once

#include <algorithm>
#include <string_view>

#include <huxerui/windows/installer.h>

namespace huxerui::detail {

inline windows::InstallerStep MsiActionStep(std::wstring_view action, bool upgrading) {
  using Step = windows::InstallerStep;
  if (action == L"InstallValidate") {
    return Step::Validating;
  }
  if (action == L"RemoveExistingProducts" && upgrading) {
    return Step::RemovingPreviousVersion;
  }
  if (action == L"InstallInitialize") {
    return Step::Preparing;
  }
  if (action == L"InstallFiles") {
    return Step::InstallingFiles;
  }
  if (action == L"RemoveFiles") {
    return Step::RemovingFiles;
  }
  if (action == L"CreateShortcuts" || action == L"RemoveShortcuts") {
    return Step::UpdatingShortcuts;
  }
  if (action == L"WriteRegistryValues" || action == L"RemoveRegistryValues") {
    return Step::UpdatingRegistry;
  }
  if (action == L"InstallFinalize") {
    return Step::Finalizing;
  }
  return Step::Executing;
}

// Burn can cache one package while executing another. The two percentages have separate denominators.
class InstallerProgress {
  using Step = windows::InstallerStep;

public:
  explicit InstallerProgress(unsigned phases = 0) : split_(phases > 1) {}

  void Cache(Step step, unsigned percent) {
    cache_ = std::min(percent, 100U);
    if (!executing_) {
      step_ = step;
    }
    Combine();
  }

  void Package(bool forward) {
    executing_ = true;
    step_ = forward ? Step::Executing : Step::RollingBack;
  }

  void Action(Step step) {
    if (step_ != Step::RollingBack) {
      step_ = step;
    }
  }

  void Execute(unsigned percent) {
    if (step_ == Step::Retrying) {
      step_ = Step::Executing;
    }
    execute_ = std::min(percent, 100U);
    Combine();
  }

  void Overall(unsigned percent) {
    if (!detailed_) {
      progress_ = std::max(progress_, std::min(percent, 100U) / 100.0F);
    }
  }

  bool Publish(windows::InstallerStatus& status) const {
    if (status.phase != windows::InstallerPhase::Applying) {
      return false;
    }
    const bool rollback = step_ == Step::RollingBack;
    const Step step = !rollback && progress_ >= 1.0F ? Step::WaitingForResult : step_;
    const bool known = progress_ > 0.0F && !rollback && step != Step::Retrying && step != Step::WaitingForResult;
    if (status.progress == progress_ && status.step == step && status.progress_known == known) {
      return false;
    }
    status.progress = progress_;
    status.step = step;
    status.progress_known = known;
    return true;
  }

private:
  void Combine() {
    detailed_ = true;
    // Match WixStdBA's cache weight. A retry may start a phase over without undoing prior work.
    const unsigned points = split_ ? 30 * cache_ + 70 * execute_ : 100 * std::max(cache_, execute_);
    if (step_ != Step::RollingBack) {
      progress_ = std::max(progress_, points / 10000.0F);
    }
  }

  bool split_;
  bool detailed_ = false;
  bool executing_ = false;
  unsigned cache_ = 0;
  unsigned execute_ = 0;
  float progress_ = 0.0F;
  Step step_ = Step::Preparing;
};

} // namespace huxerui::detail
