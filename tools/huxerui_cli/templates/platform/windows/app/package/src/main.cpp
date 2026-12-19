#include <windows.h>

#ifdef HUXERUI_INSTALLER_MODULE
import std;
import huxerui.windows.installer;
#else
#include <huxerui/windows/installer.h>
#endif

int WINAPI wWinMain(HINSTANCE, HINSTANCE, wchar_t*, int) {
  return huxerui::windows::RunInstallerApplication();
}
