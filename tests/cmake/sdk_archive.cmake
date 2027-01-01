foreach (required_variable IN ITEMS
        BUILD_DIRECTORY BUILD_CONFIG WORK_DIRECTORY CPACK_COMMAND PACKAGE_FILE_NAME PACKAGE_GENERATOR
        PACKAGE_EXTENSION INSTALL_BINDIR INSTALL_LIBDIR CLI_SUFFIX HOST_PLATFORM HOST_ARCHITECTURE
        WEB_EMSCRIPTEN_VERSION
)
    if (NOT DEFINED ${required_variable})
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef TEST_NONCE)
set(TEST_ROOT "${WORK_DIRECTORY}/hux-sdk-${TEST_NONCE}")
set(EXTRACT_DIRECTORY "${TEST_ROOT}/extract")
file(MAKE_DIRECTORY "${EXTRACT_DIRECTORY}")

if (DEFINED ARCHIVE_DIRECTORY AND NOT ARCHIVE_DIRECTORY STREQUAL "")
    set(PACKAGE_DIRECTORY "${ARCHIVE_DIRECTORY}")
else ()
    set(PACKAGE_DIRECTORY "${TEST_ROOT}/packages")
    file(MAKE_DIRECTORY "${PACKAGE_DIRECTORY}")
    set(PACKAGE_COMMAND
            "${CPACK_COMMAND}"
            --config "${BUILD_DIRECTORY}/CPackConfig.cmake"
            -G "${PACKAGE_GENERATOR}"
            -B "${PACKAGE_DIRECTORY}"
    )
    if (BUILD_CONFIG)
        list(APPEND PACKAGE_COMMAND -C "${BUILD_CONFIG}")
    endif ()
    execute_process(
            COMMAND ${PACKAGE_COMMAND}
            RESULT_VARIABLE PACKAGE_RESULT
            OUTPUT_VARIABLE PACKAGE_OUTPUT
            ERROR_VARIABLE PACKAGE_ERROR
    )
    if (NOT PACKAGE_RESULT EQUAL 0)
        message(FATAL_ERROR "SDK archive generation failed:\n${PACKAGE_OUTPUT}${PACKAGE_ERROR}")
    endif ()
endif ()

set(ARCHIVE_NAME "${PACKAGE_FILE_NAME}.${PACKAGE_EXTENSION}")
set(ARCHIVE_PATH "${PACKAGE_DIRECTORY}/${ARCHIVE_NAME}")
set(CHECKSUM_PATH "${ARCHIVE_PATH}.sha256")
if (NOT EXISTS "${ARCHIVE_PATH}")
    message(FATAL_ERROR "SDK archive is missing: ${ARCHIVE_PATH}")
endif ()
if (NOT EXISTS "${CHECKSUM_PATH}")
    message(FATAL_ERROR "SDK archive checksum is missing: ${CHECKSUM_PATH}")
endif ()

file(SHA256 "${ARCHIVE_PATH}" ARCHIVE_CHECKSUM)
file(READ "${CHECKSUM_PATH}" CHECKSUM_CONTENT)
string(FIND "${CHECKSUM_CONTENT}" "${ARCHIVE_CHECKSUM}" CHECKSUM_POSITION)
string(FIND "${CHECKSUM_CONTENT}" "${ARCHIVE_NAME}" CHECKSUM_NAME_POSITION)
if (CHECKSUM_POSITION LESS 0 OR CHECKSUM_NAME_POSITION LESS 0)
    message(FATAL_ERROR "SDK archive checksum does not match ${ARCHIVE_NAME}")
endif ()

file(ARCHIVE_EXTRACT INPUT "${ARCHIVE_PATH}" DESTINATION "${EXTRACT_DIRECTORY}")
set(SDK_ROOT "${EXTRACT_DIRECTORY}/${PACKAGE_FILE_NAME}")
file(REAL_PATH "${SDK_ROOT}" SDK_ROOT)
file(TO_NATIVE_PATH "${SDK_ROOT}" SDK_ROOT_NATIVE)
if (HOST_PLATFORM STREQUAL "windows")
    set(INSTALLER_REQUIRED_PATHS "install.ps1" "install.cmd")
else ()
    set(INSTALLER_REQUIRED_PATHS "install.sh")
endif ()
if (NOT DEFINED SHARED_INCLUDED)
    set(SHARED_INCLUDED ON)
endif ()
set(OPTIONAL_TARGET_PATHS)
if (SHARED_INCLUDED)
    list(APPEND OPTIONAL_TARGET_PATHS "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUISharedTargets.cmake")
endif ()
if (WINDOWS_7_COMPAT)
    list(APPEND OPTIONAL_TARGET_PATHS "share/huxerui/sdk-variant.txt")
    if (WIN7_THUNKS_INCLUDED)
        list(APPEND OPTIONAL_TARGET_PATHS "share/huxerui/platform/windows-win7/YY_Thunks_for_Win7.obj")
    endif ()
endif ()
foreach (required_path IN ITEMS
        "LICENSE"
        ${INSTALLER_REQUIRED_PATHS}
        "${INSTALL_BINDIR}/huxerui${CLI_SUFFIX}"
        "include/huxerui/data.h"
        "include/huxerui/huxerui.h"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIConfig.cmake"
        ${OPTIONAL_TARGET_PATHS}
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIStaticTargets.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIApp.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUICodegen.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUILibraries.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIOptimization.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIAndroid.exports"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIResourceBuild.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIResources.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIWebFileSystem.js"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIWebPlatformRegistry.js"
        "share/huxerui/resources/huxerui/resources.bin"
        "share/huxerui/skills/huxerui-app-development/SKILL.md"
        "share/huxerui/skills/huxerui-app-development/references/project-workflow.md"
        "share/huxerui/skills/huxerui-app-development/references/resources-files-network.md"
        "share/huxerui/skills/huxerui-rewrite/SKILL.md"
        "share/huxerui/skills/huxerui-rewrite/references/design-and-visual-parity.md"
        "share/huxerui/tools/${HOST_PLATFORM}/${HOST_ARCHITECTURE}/hcg${CLI_SUFFIX}"
        "share/huxerui/tools/${HOST_PLATFORM}/${HOST_ARCHITECTURE}/hrc${CLI_SUFFIX}"
)
    if (NOT EXISTS "${SDK_ROOT}/${required_path}")
        message(FATAL_ERROR "SDK archive is missing ${required_path}")
    endif ()
endforeach ()

if (EXISTS "${SDK_ROOT}/${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUITestingTargets.cmake")
    set(TESTING_REQUIRED_PATHS "include/huxerui/testing/ui_test.h")
    if (HOST_PLATFORM STREQUAL "windows" AND WINDOWS_DEBUG_INCLUDED)
        list(APPEND TESTING_REQUIRED_PATHS
                "${INSTALL_LIBDIR}/huxerui_testing.lib"
                "${INSTALL_LIBDIR}/huxerui_testing_debug.lib")
    endif ()
    if (PLATFORM_ARTIFACTS_INCLUDED)
        list(APPEND TESTING_REQUIRED_PATHS
                "share/huxerui/platform/android/arm64-v8a/libhuxerui_testing.a"
                "share/huxerui/platform/android/x86_64/libhuxerui_testing.a"
                "share/huxerui/platform/web/emscripten-${WEB_EMSCRIPTEN_VERSION}/libhuxerui_testing.a")
        if (HOST_PLATFORM STREQUAL "macos")
            list(APPEND TESTING_REQUIRED_PATHS
                    "share/huxerui/platform/ios/HuxerUITesting.xcframework/ios-arm64/libhuxerui_testing.a"
                    "share/huxerui/platform/ios/HuxerUITesting.xcframework/ios-arm64_x86_64-simulator/libhuxerui_testing.a")
        endif ()
    endif ()
    foreach (required_path IN LISTS TESTING_REQUIRED_PATHS)
        if (NOT EXISTS "${SDK_ROOT}/${required_path}")
            message(FATAL_ERROR "SDK testing archive is missing ${required_path}")
        endif ()
    endforeach ()
endif ()

if (HOST_PLATFORM STREQUAL "windows" AND WINDOWS_DEBUG_INCLUDED)
    set(WINDOWS_DEBUG_REQUIRED_PATHS
            "${INSTALL_LIBDIR}/huxerui_static.lib"
            "${INSTALL_LIBDIR}/huxerui_static_debug.lib"
            "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIStaticTargets-release.cmake"
            "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIStaticTargets-debug.cmake"
    )
    if (SHARED_INCLUDED)
        list(APPEND WINDOWS_DEBUG_REQUIRED_PATHS
                "bin/huxerui.dll"
                "bin/huxerui_debug.dll"
                "${INSTALL_LIBDIR}/huxerui.lib"
                "${INSTALL_LIBDIR}/huxerui_debug.lib"
                "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUISharedTargets-release.cmake"
                "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUISharedTargets-debug.cmake"
        )
    elseif (EXISTS "${SDK_ROOT}/bin/huxerui.dll")
        message(FATAL_ERROR "Static-only Windows SDK archive unexpectedly contains bin/huxerui.dll")
    endif ()
    foreach (required_path IN LISTS WINDOWS_DEBUG_REQUIRED_PATHS)
        if (NOT EXISTS "${SDK_ROOT}/${required_path}")
            message(FATAL_ERROR "Windows SDK archive is missing ${required_path}")
        endif ()
    endforeach ()
endif ()

foreach (build_only_path IN ITEMS
        "${INSTALL_LIBDIR}/cmake/HuxerUI/HuxerUIBuild.cmake"
        "${INSTALL_LIBDIR}/cmake/HuxerUI/platform"
)
    if (EXISTS "${SDK_ROOT}/${build_only_path}")
        message(FATAL_ERROR "SDK archive contains source-build CMake logic: ${build_only_path}")
    endif ()
endforeach ()

if (PLATFORM_ARTIFACTS_INCLUDED)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar tf
            "${SDK_ROOT}/share/huxerui/platform/android/HuxerUI.aar"
            RESULT_VARIABLE AAR_LIST_RESULT OUTPUT_VARIABLE AAR_ENTRIES ERROR_VARIABLE AAR_LIST_ERROR)
    if (NOT AAR_LIST_RESULT EQUAL 0)
        message(FATAL_ERROR "Cannot inspect SDK Android AAR: ${AAR_LIST_ERROR}")
    endif ()
    if (AAR_ENTRIES MATCHES "(^|\n)(jni|prefab)/")
        message(FATAL_ERROR "SDK Android AAR must be Java-only; CMake owns native dependencies")
    endif ()
    file(GLOB_RECURSE ANDROID_SMOKE_LIBRARIES "${SDK_ROOT}/share/huxerui/platform/android/*smoke*.so")
    if (ANDROID_SMOKE_LIBRARIES)
        message(FATAL_ERROR "SDK Android artifacts must not contain smoke libraries")
    endif ()
    foreach (required_path IN ITEMS
            "share/huxerui/platform/android/HuxerUI.aar"
            "share/huxerui/platform/android/arm64-v8a/libhuxerui_static.a"
            "share/huxerui/platform/android/x86_64/libhuxerui_static.a"
            "share/huxerui/platform/web/emscripten-${WEB_EMSCRIPTEN_VERSION}/libhuxerui.a"
    )
        if (NOT EXISTS "${SDK_ROOT}/${required_path}")
            message(FATAL_ERROR "SDK archive is missing ${required_path}")
        endif ()
    endforeach ()

    foreach (unexpected_path IN ITEMS
            "share/huxerui/platform/android/arm64-v8a/libhuxerui.so"
            "share/huxerui/platform/android/x86_64/libhuxerui.so"
    )
        if (EXISTS "${SDK_ROOT}/${unexpected_path}")
            message(FATAL_ERROR "SDK archive contains an unexpected Android shared framework: ${unexpected_path}")
        endif ()
    endforeach ()

    set(TARGET_PLATFORM_CONSUMERS android web)
    if (NOT HOST_PLATFORM STREQUAL "android")
        set(OHOS_DIRECTORY "${SDK_ROOT}/share/huxerui/platform/ohos")
        if (NOT EXISTS "${OHOS_DIRECTORY}/huxerui.har")
            message(FATAL_ERROR "SDK archive is missing the HarmonyOS HAR")
        endif ()
        list(APPEND TARGET_PLATFORM_CONSUMERS ohos-arm64-v8a ohos-x86_64)
    endif ()
    if (HOST_PLATFORM STREQUAL "macos")
        foreach (required_path IN ITEMS
                "share/huxerui/platform/ios/HuxerUI.xcframework/Info.plist"
                "share/huxerui/platform/ios/HuxerUI.xcframework/ios-arm64/Headers/huxerui/data.h"
                "share/huxerui/platform/ios/HuxerUI.xcframework/ios-arm64/Headers/huxerui/huxerui.h"
                "share/huxerui/platform/ios/HuxerUI.xcframework/ios-arm64/libhuxerui_static.a"
                "share/huxerui/platform/ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/huxerui/data.h"
                "share/huxerui/platform/ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/huxerui/huxerui.h"
                "share/huxerui/platform/ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/libhuxerui_static.a"
        )
            if (NOT EXISTS "${SDK_ROOT}/${required_path}")
                message(FATAL_ERROR "macOS SDK archive is missing ${required_path}")
            endif ()
        endforeach ()
        list(APPEND TARGET_PLATFORM_CONSUMERS ios-device ios-simulator)
    elseif (EXISTS "${SDK_ROOT}/share/huxerui/platform/ios")
        message(FATAL_ERROR "Non-macOS SDK archive contains iOS artifacts")
    endif ()

    foreach (platform IN LISTS TARGET_PLATFORM_CONSUMERS)
        set(CONSUMER_SOURCE "${TEST_ROOT}/${platform}-consumer")
        set(CONSUMER_BUILD "${TEST_ROOT}/${platform}-consumer-build")
        file(MAKE_DIRECTORY "${CONSUMER_SOURCE}")
        if (platform STREQUAL "android")
            set(PLATFORM_CONFIGURATION "set(ANDROID TRUE)\nset(ANDROID_ABI arm64-v8a)")
            set(PLATFORM_ASSERTION
                    "if (NOT TARGET HuxerUI::huxerui_static)\n  message(FATAL_ERROR \"Android SDK is missing HuxerUI::huxerui_static\")\nendif ()"
            )
            set(EXPECTED_LIBRARY
                    "${SDK_ROOT}/share/huxerui/platform/android/arm64-v8a/libhuxerui_static.a"
            )
        elseif (platform MATCHES "^ohos-(.+)$")
            set(PLATFORM_CONFIGURATION "set(CMAKE_SYSTEM_NAME OHOS)\nset(OHOS_ARCH ${CMAKE_MATCH_1})")
            set(PLATFORM_ASSERTION "find_package(HuxerUI CONFIG REQUIRED COMPONENTS static testing)")
            set(EXPECTED_LIBRARY "${OHOS_DIRECTORY}/${CMAKE_MATCH_1}/libhuxerui_static.a")
        elseif (platform STREQUAL "web")
            set(PLATFORM_CONFIGURATION "set(EMSCRIPTEN TRUE)\nset(CMAKE_SIZEOF_VOID_P 4)")
            set(PLATFORM_ASSERTION)
            set(EXPECTED_LIBRARY
                    "${SDK_ROOT}/share/huxerui/platform/web/emscripten-${WEB_EMSCRIPTEN_VERSION}/libhuxerui.a"
            )
        else ()
            if (platform STREQUAL "ios-simulator")
                set(IOS_SYSROOT iphonesimulator)
                set(IOS_SLICE ios-arm64_x86_64-simulator)
            else ()
                set(IOS_SYSROOT iphoneos)
                set(IOS_SLICE ios-arm64)
            endif ()
            set(PLATFORM_CONFIGURATION
                    "set(IOS TRUE)\nset(CMAKE_OSX_SYSROOT ${IOS_SYSROOT})"
            )
            set(PLATFORM_ASSERTION
                    "if (NOT TARGET HuxerUI::huxerui_static)\n  message(FATAL_ERROR \"iOS SDK does not expose HuxerUI::huxerui_static\")\nendif ()"
            )
            set(EXPECTED_LIBRARY
                    "${SDK_ROOT}/share/huxerui/platform/ios/HuxerUI.xcframework/${IOS_SLICE}/libhuxerui_static.a"
            )
        endif ()
        file(WRITE "${CONSUMER_SOURCE}/CMakeLists.txt"
                "cmake_minimum_required(VERSION 3.20)\n"
                "project(HuxerUITargetSdkConsumer LANGUAGES NONE)\n"
                "${PLATFORM_CONFIGURATION}\n"
                "find_package(HuxerUI CONFIG REQUIRED PATHS \"${SDK_ROOT}\" NO_DEFAULT_PATH)\n"
                "${PLATFORM_ASSERTION}\n"
                "get_target_property(location HuxerUI::huxerui IMPORTED_LOCATION)\n"
                "if (NOT location STREQUAL \"${EXPECTED_LIBRARY}\")\n"
                "  message(FATAL_ERROR \"Unexpected imported library: \${location}\")\n"
                "endif ()\n"
        )
        execute_process(
                COMMAND "${CMAKE_COMMAND}" -S "${CONSUMER_SOURCE}" -B "${CONSUMER_BUILD}"
                RESULT_VARIABLE CONSUMER_RESULT
                OUTPUT_VARIABLE CONSUMER_OUTPUT
                ERROR_VARIABLE CONSUMER_ERROR
        )
        if (NOT CONSUMER_RESULT EQUAL 0)
            message(FATAL_ERROR
                    "Installed ${platform} SDK import failed:\n${CONSUMER_OUTPUT}${CONSUMER_ERROR}"
            )
        endif ()
    endforeach ()
    unset(TARGET_PLATFORM_CONSUMERS)
endif ()

file(GLOB HOST_DIRECTORIES
        LIST_DIRECTORIES TRUE
        RELATIVE "${SDK_ROOT}/share/huxerui/tools"
        "${SDK_ROOT}/share/huxerui/tools/*"
)
if (NOT HOST_DIRECTORIES STREQUAL HOST_PLATFORM)
    message(FATAL_ERROR "SDK archive contains unexpected host tool directories: ${HOST_DIRECTORIES}")
endif ()
file(GLOB HOST_ARCHITECTURE_DIRECTORIES
        LIST_DIRECTORIES TRUE
        RELATIVE "${SDK_ROOT}/share/huxerui/tools/${HOST_PLATFORM}"
        "${SDK_ROOT}/share/huxerui/tools/${HOST_PLATFORM}/*"
)
if (NOT HOST_ARCHITECTURE_DIRECTORIES STREQUAL HOST_ARCHITECTURE)
    message(FATAL_ERROR
            "SDK archive contains unexpected host tool architectures: ${HOST_ARCHITECTURE_DIRECTORIES}"
    )
endif ()

execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env --unset=HUXERUI_HOME
                "${SDK_ROOT}/${INSTALL_BINDIR}/huxerui${CLI_SUFFIX}" doctor
        WORKING_DIRECTORY "${TEST_ROOT}"
        RESULT_VARIABLE DOCTOR_RESULT
        OUTPUT_VARIABLE DOCTOR_OUTPUT
        ERROR_VARIABLE DOCTOR_ERROR
)
string(FIND "${DOCTOR_OUTPUT}" "[ok] HUXERUI_HOME (executable): ${SDK_ROOT_NATIVE}" SDK_OUTPUT_POSITION)
if (NOT DOCTOR_RESULT EQUAL 0 OR SDK_OUTPUT_POSITION LESS 0 OR DOCTOR_ERROR)
    message(FATAL_ERROR "Archived SDK self-discovery failed:\n${DOCTOR_OUTPUT}${DOCTOR_ERROR}")
endif ()

set(WEB_SDK_LIBRARY "${SDK_ROOT}/share/huxerui/platform/web/emscripten-${WEB_EMSCRIPTEN_VERSION}/libhuxerui.a")
if (NOT PLATFORM_ARTIFACTS_INCLUDED)
    get_filename_component(WEB_SDK_DIRECTORY "${WEB_SDK_LIBRARY}" DIRECTORY)
    file(MAKE_DIRECTORY "${WEB_SDK_DIRECTORY}")
    file(WRITE "${WEB_SDK_LIBRARY}" "fixture")
endif ()
foreach (web_case IN ITEMS "match:${WEB_EMSCRIPTEN_VERSION}" "mismatch:99.0.0")
    string(REPLACE ":" ";" web_case_parts "${web_case}")
    list(GET web_case_parts 0 WEB_CASE_NAME)
    list(GET web_case_parts 1 WEB_CASE_VERSION)
    set(WEB_CONSUMER_SOURCE "${TEST_ROOT}/web-version-${WEB_CASE_NAME}")
    set(WEB_CONSUMER_BUILD "${TEST_ROOT}/web-version-${WEB_CASE_NAME}-build")
    file(MAKE_DIRECTORY "${WEB_CONSUMER_SOURCE}")
    file(WRITE "${WEB_CONSUMER_SOURCE}/CMakeLists.txt"
            "cmake_minimum_required(VERSION 3.20)\n"
            "project(HuxerUIWebVersionConsumer LANGUAGES NONE)\n"
            "set(EMSCRIPTEN TRUE)\n"
            "set(CMAKE_SIZEOF_VOID_P 4)\n"
            "set(EMSCRIPTEN_VERSION \"${WEB_CASE_VERSION}\")\n"
            "find_package(HuxerUI CONFIG REQUIRED PATHS \"${SDK_ROOT}\" NO_DEFAULT_PATH)\n"
            "get_target_property(location HuxerUI::huxerui IMPORTED_LOCATION)\n"
            "if (NOT location STREQUAL \"${WEB_SDK_LIBRARY}\")\n"
            "  message(FATAL_ERROR \"Unexpected Web imported library: \${location}\")\n"
            "endif ()\n"
    )
    execute_process(
            COMMAND "${CMAKE_COMMAND}" -S "${WEB_CONSUMER_SOURCE}" -B "${WEB_CONSUMER_BUILD}"
            RESULT_VARIABLE WEB_CONSUMER_RESULT
            OUTPUT_VARIABLE WEB_CONSUMER_OUTPUT
            ERROR_VARIABLE WEB_CONSUMER_ERROR
    )
    if (NOT WEB_CONSUMER_RESULT EQUAL 0)
        message(FATAL_ERROR
                "Installed Web SDK (${WEB_CASE_NAME}) import failed:\n${WEB_CONSUMER_OUTPUT}${WEB_CONSUMER_ERROR}"
        )
    endif ()
    string(REGEX REPLACE "[ \t\r\n]+" " " WEB_CONSUMER_ERROR_NORMALIZED "${WEB_CONSUMER_ERROR}")
    string(FIND "${WEB_CONSUMER_ERROR_NORMALIZED}"
            "HuxerUI SDK Web libraries were built with Emscripten ${WEB_EMSCRIPTEN_VERSION}, but the active toolchain is ${WEB_CASE_VERSION}"
            WEB_WARNING_POSITION
    )
    if (WEB_CASE_NAME STREQUAL "match" AND NOT WEB_WARNING_POSITION LESS 0)
        message(FATAL_ERROR "Matching Emscripten version emitted an unexpected warning:\n${WEB_CONSUMER_ERROR}")
    endif ()
    if (WEB_CASE_NAME STREQUAL "mismatch" AND WEB_WARNING_POSITION LESS 0)
        message(FATAL_ERROR "Mismatched Emscripten version did not emit a warning:\n${WEB_CONSUMER_ERROR}")
    endif ()
endforeach ()

file(REMOVE_RECURSE "${TEST_ROOT}")
