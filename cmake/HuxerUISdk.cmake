# SDK installation layout and CPack archive configuration (included from HuxerUIBuild.cmake for root source builds).
# Installs headers, CMake modules, host tools, built-in resources, skills, and prebuilt Android/iOS/Web platform
# artifacts, generates HuxerUIConfig.cmake, and configures ZIP/TGZ release archives.

include_guard(GLOBAL)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(HUXERUI_WEB_MINIMUM_EMSCRIPTEN_VERSION "4.0.19")
set(HUXERUI_WEB_EMSCRIPTEN_VERSION "6.0.13" CACHE STRING "Emscripten version of packaged Web artifacts")

if (ANDROID)
    if (NOT ANDROID_ABI STREQUAL "arm64-v8a")
        message(FATAL_ERROR "HuxerUI Android host SDK supports arm64-v8a only")
    endif ()
    set(HUXERUI_SDK_HOST_PLATFORM "android")
    set(HUXERUI_SDK_HOST_ARCHITECTURE "${ANDROID_ABI}")
else ()
    _huxerui_resolve_host(HUXERUI_SDK_HOST_PLATFORM HUXERUI_SDK_HOST_ARCHITECTURE)
endif ()

if (PROJECT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR
        AND HUXERUI_BUILD_CLI
        AND (WIN32 OR (APPLE AND NOT IOS) OR (UNIX AND NOT APPLE AND NOT EMSCRIPTEN)))
    if (WIN32 AND HUXERUI_WINDOWS_7_COMPAT)
        set(HUXERUI_SDK_PACKAGE_PLATFORM "windows-win7")
    else ()
        set(HUXERUI_SDK_PACKAGE_PLATFORM "${HUXERUI_SDK_HOST_PLATFORM}")
    endif ()
    set(HUXERUI_SDK_PACKAGE_FILE_NAME
            "huxerui-sdk-${PROJECT_VERSION}-${HUXERUI_SDK_PACKAGE_PLATFORM}-${HUXERUI_SDK_HOST_ARCHITECTURE}"
    )
    if (WIN32)
        set(HUXERUI_SDK_PACKAGE_GENERATOR "ZIP")
        set(HUXERUI_SDK_PACKAGE_EXTENSION "zip")
    else ()
        set(HUXERUI_SDK_PACKAGE_GENERATOR "TGZ")
        set(HUXERUI_SDK_PACKAGE_EXTENSION "tar.gz")
    endif ()
endif ()

set(HUXERUI_SDK_WINDOWS_7_COMPAT OFF)
set(HUXERUI_SDK_STATIC_CRT OFF)
set(HUXERUI_SDK_WIN7_THUNKS_INSTALLED OFF)
if (WIN32 AND MSVC AND CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "^MultiThreaded(Debug)?(\\$<.*)?$")
    set(HUXERUI_SDK_STATIC_CRT ON)
endif ()
if (WIN32 AND HUXERUI_WINDOWS_7_COMPAT)
    set(HUXERUI_SDK_WINDOWS_7_COMPAT ON)
    # Variant marker lets install.ps1 and `huxerui doctor` distinguish windows-win7 from the default Windows 10+ SDK.
    set(HUXERUI_SDK_VARIANT_FILE "${CMAKE_CURRENT_BINARY_DIR}/sdk-variant.txt")
    file(WRITE "${HUXERUI_SDK_VARIANT_FILE}" "windows-win7-${HUXERUI_SDK_HOST_ARCHITECTURE}\n")
    install(FILES "${HUXERUI_SDK_VARIANT_FILE}"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui"
    )
    if (HUXERUI_WINDOWS_7_THUNKS_OBJECT)
        # Bundle YY-Thunks so apps built with MSVC 14.40+ static CRT resolve Win8+ STL/CRT imports on Windows 7.
        file(TO_CMAKE_PATH "${HUXERUI_WINDOWS_7_THUNKS_OBJECT}" _HUXERUI_WIN7_THUNKS_OBJECT)
        if (NOT EXISTS "${_HUXERUI_WIN7_THUNKS_OBJECT}")
            message(FATAL_ERROR
                    "HuxerUI Windows 7 thunks object does not exist: ${_HUXERUI_WIN7_THUNKS_OBJECT}"
            )
        endif ()
        set(HUXERUI_SDK_WIN7_THUNKS_INSTALLED ON)
        install(FILES "${_HUXERUI_WIN7_THUNKS_OBJECT}"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/platform/windows-win7"
                RENAME "YY_Thunks_for_Win7.obj"
        )
        if (HUXERUI_WINDOWS_7_THUNKS_LICENSE)
            file(TO_CMAKE_PATH "${HUXERUI_WINDOWS_7_THUNKS_LICENSE}" _HUXERUI_WIN7_THUNKS_LICENSE)
            if (NOT EXISTS "${_HUXERUI_WIN7_THUNKS_LICENSE}")
                message(FATAL_ERROR
                        "HuxerUI Windows 7 thunks license does not exist: ${_HUXERUI_WIN7_THUNKS_LICENSE}"
                )
            endif ()
            install(FILES "${_HUXERUI_WIN7_THUNKS_LICENSE}"
                    DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/platform/windows-win7"
                    RENAME "YY-Thunks-LICENSE"
            )
        endif ()
    endif ()
endif ()

if (TARGET huxerui_testing AND NOT ANDROID)
    install(EXPORT HuxerUITestingTargets FILE HuxerUITestingTargets.cmake
            NAMESPACE HuxerUI:: DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/HuxerUI"
            COMPONENT HuxerUILibraries)
endif ()

install(DIRECTORY "${HUXERUI_PUBLIC_HEADER_DIR}"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp"
)
if (APPLE AND NOT IOS)
    install(FILES "${HUXERUI_PROJECT_DIR}/platform/macos/HuxerUIPlatform.modulemap"
            DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
            RENAME module.modulemap
    )
endif ()
install(DIRECTORY "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/resources"
)
install(DIRECTORY
        "${HUXERUI_PROJECT_DIR}/skills/huxerui-app-development"
        "${HUXERUI_PROJECT_DIR}/skills/huxerui-rewrite"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/skills"
)
install(FILES "${HUXERUI_PROJECT_DIR}/LICENSE" DESTINATION ".")

set(HUXERUI_INSTALL_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/HuxerUI")
configure_package_config_file(
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/HuxerUIConfig.cmake"
        INSTALL_DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
)
if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET ${HUXERUI_STATIC_LIB_NAME})
    configure_file(
            "${HUXERUI_PROJECT_DIR}/cmake/HuxerUILinuxStaticDependencies.cmake.in"
            "${CMAKE_CURRENT_BINARY_DIR}/HuxerUILinuxStaticDependencies.cmake"
            @ONLY
    )
endif ()
write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/HuxerUIConfigVersion.cmake"
        VERSION "${PROJECT_VERSION}"
        COMPATIBILITY SameMajorVersion
        ARCH_INDEPENDENT
)

if (TARGET ${HUXERUI_SHARED_LIB_NAME}
        AND NOT HUXERUI_SDK_HOST_PLATFORM STREQUAL "android")
    install(EXPORT HuxerUISharedTargets
            FILE HuxerUISharedTargets.cmake
            NAMESPACE HuxerUI::
            DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
            COMPONENT HuxerUILibraries
    )
endif ()
if (TARGET ${HUXERUI_STATIC_LIB_NAME}
        AND NOT HUXERUI_SDK_HOST_PLATFORM STREQUAL "android")
    install(EXPORT HuxerUIStaticTargets
            FILE HuxerUIStaticTargets.cmake
            NAMESPACE HuxerUI::
            DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
            COMPONENT HuxerUILibraries
    )
    if (WIN32 AND HUXERUI_INTERNAL_WINDOWS_MT_LIBRARY)
        get_filename_component(mt_library "${HUXERUI_INTERNAL_WINDOWS_MT_LIBRARY}" ABSOLUTE)
        install(FILES "${mt_library}"
                DESTINATION "${CMAKE_INSTALL_LIBDIR}/mt"
                CONFIGURATIONS Release COMPONENT HuxerUILibraries)
    endif ()
endif ()
install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/HuxerUIConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/HuxerUIConfigVersion.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIApp.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUICodegen.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUILibraries.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIOptimization.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIAndroid.exports"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIResourceBuild.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIResources.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIRuntimeDependencies.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIGenerateWixPayloads.cmake"
        "${HUXERUI_PROJECT_DIR}/cmake/HuxerUIWindowsInstaller.cmake"
        DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
)
if (WIN32)
    install(FILES
            "${HUXERUI_PROJECT_DIR}/platform/windows/win32_application_runner.h"
            "${HUXERUI_PROJECT_DIR}/platform/windows/windows_installer.cpp"
            DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
    )
endif ()
if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND TARGET ${HUXERUI_STATIC_LIB_NAME})
    install(FILES
            "${CMAKE_CURRENT_BINARY_DIR}/HuxerUILinuxStaticDependencies.cmake"
            DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
    )
endif ()
install(FILES "${HUXERUI_PROJECT_DIR}/platform/web/web_platform_registry.js"
        DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
        RENAME HuxerUIWebPlatformRegistry.js
)
install(FILES "${HUXERUI_PROJECT_DIR}/platform/web/web_file.js"
        DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
        RENAME HuxerUIWebFileSystem.js
)

if (TARGET huxerui_cli)
    install(TARGETS huxerui_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if (WIN32)
        install(FILES
                "${HUXERUI_PROJECT_DIR}/install.ps1"
                "${HUXERUI_PROJECT_DIR}/scripts/install.cmd"
                DESTINATION "."
        )
    elseif ((APPLE AND NOT IOS) OR (UNIX AND NOT APPLE AND NOT EMSCRIPTEN))
        install(PROGRAMS "${HUXERUI_PROJECT_DIR}/install.sh" DESTINATION ".")
    endif ()
endif ()

if (NOT ANDROID)
    install(FILES "${HUXERUI_PROJECT_DIR}/platform/ohos/huxerui/src/main/cpp/ohos_app_module.cpp"
            DESTINATION "${HUXERUI_INSTALL_CMAKE_DIR}"
    )
endif ()

if (HUXERUI_INTERNAL_SDK_ARTIFACT_ROOT)
    file(TO_CMAKE_PATH "${HUXERUI_INTERNAL_SDK_ARTIFACT_ROOT}" HUXERUI_SDK_ARTIFACT_ROOT)
    set(HUXERUI_ANDROID_ARTIFACT_ROOT "${HUXERUI_SDK_ARTIFACT_ROOT}/android")
    set(HUXERUI_WEB_ARTIFACT_ROOT
            "${HUXERUI_SDK_ARTIFACT_ROOT}/web/emscripten-${HUXERUI_WEB_EMSCRIPTEN_VERSION}"
    )
    foreach (HUXERUI_REQUIRED_PLATFORM_ARTIFACT IN ITEMS
            "${HUXERUI_ANDROID_ARTIFACT_ROOT}/HuxerUI.aar"
            "${HUXERUI_ANDROID_ARTIFACT_ROOT}/arm64-v8a/libhuxerui_static.a"
            "${HUXERUI_ANDROID_ARTIFACT_ROOT}/x86_64/libhuxerui_static.a"
            "${HUXERUI_WEB_ARTIFACT_ROOT}/libhuxerui.a"
    )
        if (NOT EXISTS "${HUXERUI_REQUIRED_PLATFORM_ARTIFACT}")
            message(FATAL_ERROR "HuxerUI SDK platform artifact is missing: ${HUXERUI_REQUIRED_PLATFORM_ARTIFACT}")
        endif ()
    endforeach ()
    install(DIRECTORY "${HUXERUI_ANDROID_ARTIFACT_ROOT}/"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/platform/android"
    )
    install(DIRECTORY "${HUXERUI_WEB_ARTIFACT_ROOT}/"
            DESTINATION
            "${CMAKE_INSTALL_DATADIR}/huxerui/platform/web/emscripten-${HUXERUI_WEB_EMSCRIPTEN_VERSION}"
    )
    if (NOT ANDROID)
        set(HUXERUI_OHOS_ARTIFACT_ROOT "${HUXERUI_SDK_ARTIFACT_ROOT}/ohos")
        foreach (HUXERUI_REQUIRED_PLATFORM_ARTIFACT IN ITEMS
                "${HUXERUI_OHOS_ARTIFACT_ROOT}/huxerui.har"
                "${HUXERUI_OHOS_ARTIFACT_ROOT}/arm64-v8a/libhuxerui_static.a"
                "${HUXERUI_OHOS_ARTIFACT_ROOT}/arm64-v8a/libhuxerui_testing.a"
                "${HUXERUI_OHOS_ARTIFACT_ROOT}/x86_64/libhuxerui_static.a"
                "${HUXERUI_OHOS_ARTIFACT_ROOT}/x86_64/libhuxerui_testing.a"
        )
            if (NOT EXISTS "${HUXERUI_REQUIRED_PLATFORM_ARTIFACT}")
                message(FATAL_ERROR "HuxerUI SDK platform artifact is missing: ${HUXERUI_REQUIRED_PLATFORM_ARTIFACT}")
            endif ()
        endforeach ()
        install(DIRECTORY "${HUXERUI_OHOS_ARTIFACT_ROOT}/" DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/platform/ohos")
    endif ()
    if (APPLE AND NOT IOS)
        set(HUXERUI_IOS_XCFRAMEWORK
                "${HUXERUI_SDK_ARTIFACT_ROOT}/ios/HuxerUI.xcframework"
        )
        foreach (HUXERUI_REQUIRED_IOS_ARTIFACT IN ITEMS
                "${HUXERUI_IOS_XCFRAMEWORK}/Info.plist"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64/Headers/module.modulemap"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64/Headers/huxerui/data.h"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64/Headers/huxerui/huxerui.h"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64/libhuxerui_static.a"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64_x86_64-simulator/Headers/huxerui/data.h"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64_x86_64-simulator/Headers/module.modulemap"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64_x86_64-simulator/Headers/huxerui/huxerui.h"
                "${HUXERUI_IOS_XCFRAMEWORK}/ios-arm64_x86_64-simulator/libhuxerui_static.a"
        )
            if (NOT EXISTS "${HUXERUI_REQUIRED_IOS_ARTIFACT}")
                message(FATAL_ERROR
                        "HuxerUI SDK iOS artifact is missing: ${HUXERUI_REQUIRED_IOS_ARTIFACT}"
                )
            endif ()
        endforeach ()
        install(DIRECTORY "${HUXERUI_IOS_XCFRAMEWORK}"
                DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/platform/ios"
        )
        if (EXISTS "${HUXERUI_SDK_ARTIFACT_ROOT}/ios/HuxerUITesting.xcframework")
            install(DIRECTORY "${HUXERUI_SDK_ARTIFACT_ROOT}/ios/HuxerUITesting.xcframework"
                    DESTINATION "${CMAKE_INSTALL_DATADIR}/huxerui/platform/ios"
            )
        endif ()
    endif ()
endif ()

install(DIRECTORY
        "${HUXERUI_PROJECT_DIR}/tools/prebuilt/${HUXERUI_SDK_HOST_PLATFORM}/${HUXERUI_SDK_HOST_ARCHITECTURE}/"
        DESTINATION
        "${CMAKE_INSTALL_DATADIR}/huxerui/tools/${HUXERUI_SDK_HOST_PLATFORM}/${HUXERUI_SDK_HOST_ARCHITECTURE}"
        USE_SOURCE_PERMISSIONS
        PATTERN ".DS_Store" EXCLUDE
)

if (HUXERUI_SDK_PACKAGE_FILE_NAME)
    set(CPACK_PACKAGE_NAME "HuxerUI SDK")
    set(CPACK_PACKAGE_VENDOR "HuxerUI")
    set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/HuxerUI/HuxerUI")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "HuxerUI cross-platform application development SDK")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_FILE_NAME "${HUXERUI_SDK_PACKAGE_FILE_NAME}")
    set(CPACK_PACKAGE_CHECKSUM "SHA256")
    set(CPACK_RESOURCE_FILE_LICENSE "${HUXERUI_PROJECT_DIR}/LICENSE")
    set(CPACK_GENERATOR "${HUXERUI_SDK_PACKAGE_GENERATOR}")
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
    set(CPACK_MONOLITHIC_INSTALL ON)
    if (HUXERUI_SDK_HOST_PLATFORM STREQUAL "android")
        set(CPACK_STRIP_FILES "${CMAKE_INSTALL_BINDIR}/huxerui")
    endif ()
    if (WIN32 AND HUXERUI_INTERNAL_PACKAGE_WINDOWS_DEBUG)
        get_property(HUXERUI_SDK_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
        if (NOT HUXERUI_SDK_MULTI_CONFIG)
            message(FATAL_ERROR
                    "HuxerUI Windows SDK packaging with Debug libraries requires a multi-config generator")
        endif ()
        set(HUXERUI_WINDOWS_DEBUG_INSTALL_SCRIPT
                "${CMAKE_CURRENT_BINARY_DIR}/HuxerUIInstallWindowsDebug.cmake"
        )
        file(WRITE "${HUXERUI_WINDOWS_DEBUG_INSTALL_SCRIPT}"
                "execute_process(\n"
                "  COMMAND \"${CMAKE_COMMAND}\" --install \"${PROJECT_BINARY_DIR}\" --config Debug"
                " --component HuxerUILibraries --prefix \"\${CMAKE_INSTALL_PREFIX}\"\n"
                "  RESULT_VARIABLE install_result\n"
                "  OUTPUT_VARIABLE install_output\n"
                "  ERROR_VARIABLE install_error\n"
                ")\n"
                "if (NOT install_result EQUAL 0)\n"
                "  message(FATAL_ERROR \"HuxerUI Windows Debug SDK installation failed:\\n"
                "\${install_output}\${install_error}\")\n"
                "endif ()\n"
        )
        set(CPACK_INSTALL_SCRIPTS "${HUXERUI_WINDOWS_DEBUG_INSTALL_SCRIPT}")
    endif ()
    include(CPack)
endif ()
