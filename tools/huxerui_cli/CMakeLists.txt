cmake_minimum_required(VERSION 3.20)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(huxerui_cli VERSION 0.9.7 LANGUAGES CXX)
    if (APPLE AND NOT IOS)
        enable_language(OBJCXX)
    endif ()
endif ()

include("${CMAKE_CURRENT_LIST_DIR}/../../3dparty/cmrc/CMakeRC.cmake")

file(GLOB_RECURSE HUXERUI_CLI_TEMPLATE_FILES CONFIGURE_DEPENDS
        LIST_DIRECTORIES FALSE
        "${CMAKE_CURRENT_SOURCE_DIR}/templates/*"
)
cmrc_add_resource_library(huxerui_cli_template_resources
        NAMESPACE huxerui_cli_templates
        WHENCE "${CMAKE_CURRENT_SOURCE_DIR}/templates"
        ${HUXERUI_CLI_TEMPLATE_FILES}
)

# The mcpp package templates are embedded from the repository root rather than
# copied here. `mcpp new --template` reads that same tree once HuxerUI is
# published, so the CLI and mcpp instantiate the same files; only the renderer
# differs. A second copy under this directory would be the drift this project
# spends its parity check preventing.
file(GLOB_RECURSE HUXERUI_CLI_PACKAGE_TEMPLATE_FILES CONFIGURE_DEPENDS
        LIST_DIRECTORIES FALSE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../templates/*"
)
cmrc_add_resources(huxerui_cli_template_resources
        WHENCE "${CMAKE_CURRENT_SOURCE_DIR}/../.."
        ${HUXERUI_CLI_PACKAGE_TEMPLATE_FILES}
)
cmrc_add_resource_library(huxerui_cli_installer_resources
        NAMESPACE huxerui_cli_installers
        WHENCE "${CMAKE_CURRENT_SOURCE_DIR}/../.."
        "${CMAKE_CURRENT_SOURCE_DIR}/../../install.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../install.ps1"
)

add_library(huxerui_cli_core STATIC
        cli.cpp
        ios_signing.cpp
        library_package.cpp
        platform.cpp
        platform/android.cpp
        platform/ios.cpp
        platform/linux.cpp
        platform/macos.cpp
        platform/ohos.cpp
        $<$<AND:$<BOOL:${APPLE}>,$<NOT:$<BOOL:${IOS}>>>:platform/macos_dmg.mm>
        platform/web.cpp
        platform/windows.cpp
        mcpp/mcpp.cpp
        process_runner.cpp
        project.cpp
        prompt.cpp
        prompt_terminal.cpp
        sdk.cpp
        toolchain.cpp
        template.cpp
        watch.cpp
)
target_compile_features(huxerui_cli_core PUBLIC cxx_std_20)
if (WIN32)
    include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/HuxerUIRuntimeDependencies.cmake")
    _huxerui_windows_system_libraries(windows_libraries)
    string(JOIN ".dll," windows_libraries ${windows_libraries})
    set_property(SOURCE platform/windows.cpp APPEND PROPERTY COMPILE_DEFINITIONS
            "HUXERUI_WINDOWS_SYSTEM_LIBRARIES=\",${windows_libraries}.dll,\"")
endif ()
target_compile_definitions(huxerui_cli_core PRIVATE
        HUXERUI_CLI_VERSION="${PROJECT_VERSION}"
)
target_include_directories(huxerui_cli_core PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(huxerui_cli_core PRIVATE huxerui_cli_template_resources huxerui_cli_installer_resources)
if (APPLE AND NOT IOS)
    target_compile_options(huxerui_cli_core PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_link_libraries(huxerui_cli_core PUBLIC
            "-framework AppKit"
            "-framework CoreGraphics"
            "-framework CoreText"
            "-framework Foundation"
            "-framework ImageIO"
    )
endif ()
target_compile_options(huxerui_cli_core PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/W4>"
        "$<$<CXX_COMPILER_ID:MSVC>:/permissive->"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wextra>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wpedantic>"
)
set_target_properties(huxerui_cli_core PROPERTIES CXX_EXTENSIONS OFF)

add_executable(huxerui_cli main.cpp)
target_link_libraries(huxerui_cli PRIVATE huxerui_cli_core)
target_compile_options(huxerui_cli PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/W4>"
        "$<$<CXX_COMPILER_ID:MSVC>:/permissive->"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wextra>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wpedantic>"
)
option(HUXERUI_CLI_STATIC_RUNTIME
        "Link the HuxerUI CLI against static C++ runtime libraries on Windows (MSVC) and Linux"
        ON
)

if (HUXERUI_CLI_STATIC_RUNTIME)
    if (MSVC AND NOT CMAKE_MSVC_RUNTIME_LIBRARY)
        set_target_properties(
                huxerui_cli
                huxerui_cli_core
                huxerui_cli_template_resources
                huxerui_cli_installer_resources
                PROPERTIES
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(huxerui_cli PRIVATE -static-libstdc++ -static-libgcc)
    endif ()
endif ()

set_target_properties(huxerui_cli PROPERTIES
        CXX_EXTENSIONS OFF
        OUTPUT_NAME "huxerui"
)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(GNUInstallDirs)
    install(TARGETS huxerui_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif ()
