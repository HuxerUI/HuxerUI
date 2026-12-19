# Share the SDK's verified WiX archives with mcpp. dist-wix also loads the stock BA extension.
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_LIST_DIR}/../../../cmake/HuxerUIWindowsInstaller.cmake")
_huxerui_prepare_wix_dependencies()
set(HUXERUI_WIX_VERSION "5.0.2")
_huxerui_restore_wix_package(
        "WixToolset.BootstrapperApplications.wixext"
        "29c693cee4862760281c06858cc14c4aaaf077bd38df13d0652468af4492d644"
        "${HUXERUI_WIX_ROOT}/bal"
        "wixext5/WixToolset.BootstrapperApplications.wixext.dll"
)
