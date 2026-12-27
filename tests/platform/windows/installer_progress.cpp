#include <catch2/catch_amalgamated.hpp>

#include "windows_installer_progress.h"

namespace {

using huxerui::detail::InstallerProgress;
using huxerui::detail::MsiActionStep;
using huxerui::windows::InstallerPhase;
using huxerui::windows::InstallerStatus;
using Step = huxerui::windows::InstallerStep;

TEST_CASE("Installer combines concurrent cache and execution reports without obscuring MSI work") {
  InstallerStatus status;
  status.phase = InstallerPhase::Applying;
  InstallerProgress progress(2);
  REQUIRE(progress.Publish(status));
  CHECK_FALSE(status.progress_known);
  progress.Cache(Step::Extracting, 50);
  REQUIRE(progress.Publish(status));
  CHECK(status.step == Step::Extracting);
  CHECK(status.progress == 0.15F);
  progress.Overall(100);
  CHECK_FALSE(progress.Publish(status));

  progress.Package(true);
  progress.Action(Step::InstallingFiles);
  progress.Execute(50);
  progress.Cache(Step::Verifying, 100);
  REQUIRE(progress.Publish(status));
  CHECK(status.progress_known);
  CHECK(status.progress == 0.65F);
  CHECK(status.step == Step::InstallingFiles);

  progress.Action(Step::Retrying);
  REQUIRE(progress.Publish(status));
  CHECK_FALSE(status.progress_known);
  progress.Execute(10);
  REQUIRE(progress.Publish(status));
  CHECK(status.step == Step::Executing);
  CHECK(status.progress == 0.65F);
  progress.Execute(200);
  REQUIRE(progress.Publish(status));
  CHECK(status.progress == 1.0F);
  CHECK(status.step == Step::WaitingForResult);
  CHECK_FALSE(status.progress_known);
  CHECK(status.phase == InstallerPhase::Applying);

  progress.Package(false);
  progress.Action(Step::RemovingFiles);
  progress.Execute(0);
  REQUIRE(progress.Publish(status));
  CHECK(status.step == Step::RollingBack);
  CHECK_FALSE(status.progress_known);
}

TEST_CASE("Installer uses the full range for a single phase and ignores late callbacks") {
  InstallerStatus status;
  status.phase = InstallerPhase::Applying;
  InstallerProgress progress(1);
  progress.Overall(12);
  REQUIRE(progress.Publish(status));
  CHECK(status.progress == 0.12F);
  progress.Overall(2);
  CHECK_FALSE(progress.Publish(status));
  progress.Package(true);
  progress.Execute(85);
  REQUIRE(progress.Publish(status));
  CHECK(status.progress == 0.85F);
  for (const auto phase : {InstallerPhase::Canceling, InstallerPhase::Canceled, InstallerPhase::Failed,
                           InstallerPhase::Completed}) {
    status.phase = phase;
    progress.Execute(100);
    CHECK_FALSE(progress.Publish(status));
    CHECK(status.progress == 0.85F);
  }
  status.phase = InstallerPhase::Applying;
  InstallerProgress cache(1);
  cache.Cache(Step::Acquiring, 75);
  REQUIRE(cache.Publish(status));
  CHECK(status.progress == 0.75F);
}

TEST_CASE("Installer identifies MSI steps by action name and upgrade context") {
  CHECK(MsiActionStep(L"InstallValidate", false) == Step::Validating);
  CHECK(MsiActionStep(L"RemoveExistingProducts", true) == Step::RemovingPreviousVersion);
  CHECK(MsiActionStep(L"RemoveExistingProducts", false) == Step::Executing);
  CHECK(MsiActionStep(L"InstallFiles", false) == Step::InstallingFiles);
  CHECK(MsiActionStep(L"RemoveFiles", false) == Step::RemovingFiles);
  CHECK(MsiActionStep(L"CreateShortcuts", false) == Step::UpdatingShortcuts);
  CHECK(MsiActionStep(L"WriteRegistryValues", false) == Step::UpdatingRegistry);
  CHECK(MsiActionStep(L"InstallFinalize", false) == Step::Finalizing);
  CHECK(MsiActionStep(L"CustomAction", false) == Step::Executing);
  CHECK(MsiActionStep(L"", false) == Step::Executing);
}

} // namespace
