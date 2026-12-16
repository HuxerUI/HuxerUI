foreach (required_variable IN ITEMS CLI_EXECUTABLE SOURCE_DIRECTORY WORK_DIRECTORY HOST_GENERATOR PLATFORM_ID)
    if (NOT DEFINED ${required_variable})
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

file(TO_CMAKE_PATH "${WORK_DIRECTORY}" WORK_DIRECTORY)
string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef TEST_NONCE)
set(TEST_ROOT "${WORK_DIRECTORY}/huxerui-generated-library-${TEST_NONCE}")
set(LIBRARY_SOURCE "${TEST_ROOT}/CameraKit")
set(PREVIEW_SOURCE "${LIBRARY_SOURCE}/examples/preview")
set(PREVIEW_BUILD "${TEST_ROOT}/build")
file(MAKE_DIRECTORY "${TEST_ROOT}")

execute_process(
        COMMAND "${CLI_EXECUTABLE}" create library CameraKit
                --namespace huxerui::camera
                --target HuxerUI::Camera
                --platform "${PLATFORM_ID}"
                --agent none
        WORKING_DIRECTORY "${TEST_ROOT}"
        RESULT_VARIABLE CREATE_RESULT
        OUTPUT_VARIABLE CREATE_OUTPUT
        ERROR_VARIABLE CREATE_ERROR
)
if (NOT CREATE_RESULT EQUAL 0)
    message(FATAL_ERROR "Generated library creation failed:\n${CREATE_OUTPUT}${CREATE_ERROR}")
endif ()

# Library discovery resolves aliases such as Windows short paths before exporting sourceRoot.
file(REAL_PATH "${LIBRARY_SOURCE}" EXPECTED_LIBRARY_SOURCE)

set(LIBRARY_GRAPH "${PREVIEW_SOURCE}/.huxerui/generated/libraries.json")
set(GRAPH_SDK "${TEST_ROOT}/graph-sdk")
file(MAKE_DIRECTORY "${GRAPH_SDK}/lib/cmake/HuxerUI")
file(COPY "${SOURCE_DIRECTORY}/cmake/" DESTINATION "${GRAPH_SDK}/lib/cmake/HuxerUI"
        FILES_MATCHING PATTERN "*.cmake"
)
include(CMakePackageConfigHelpers)
set(CMAKE_INSTALL_DATADIR share)
set(CMAKE_INSTALL_INCLUDEDIR include)
configure_package_config_file("${SOURCE_DIRECTORY}/cmake/HuxerUIConfig.cmake.in"
        "${GRAPH_SDK}/lib/cmake/HuxerUI/HuxerUIConfig.cmake"
        INSTALL_DESTINATION lib/cmake/HuxerUI
)

# These files deliberately fail if graph discovery enters a host platform or enables a compiler.
set(GRAPH_GUARD "${TEST_ROOT}/graph-guard.cmake")
file(WRITE "${GRAPH_GUARD}" [=[
if (HUXERUI_LIBRARY_GRAPH_ONLY)
    get_property(enabled_languages GLOBAL PROPERTY ENABLED_LANGUAGES)
    if (NOT enabled_languages STREQUAL "NONE")
        message(FATAL_ERROR "Graph discovery enabled a build language")
    endif ()
endif ()
]=])
file(APPEND "${PREVIEW_SOURCE}/CMakeLists.txt" "\ninclude(\"${GRAPH_GUARD}\")\n")
file(READ "${PREVIEW_SOURCE}/platform/${PLATFORM_ID}/huxerui.cmake" PLATFORM_CMAKE)
file(WRITE "${PREVIEW_SOURCE}/platform/${PLATFORM_ID}/huxerui.cmake"
        "if(HUXERUI_LIBRARY_GRAPH_ONLY)\nmessage(FATAL_ERROR \"Graph discovery configured the host platform\")\nendif()\n"
        "${PLATFORM_CMAKE}"
)
foreach (GRAPH_HOME IN ITEMS "${SOURCE_DIRECTORY}" "${GRAPH_SDK}")
    string(SHA256 GRAPH_HOME_HASH "${GRAPH_HOME}")
    set(GRAPH_CONFIGURE_COMMAND
            "${CMAKE_COMMAND}" -S "${PREVIEW_SOURCE}" -B "${TEST_ROOT}/graph-${GRAPH_HOME_HASH}"
            -G "${HOST_GENERATOR}"
            -DHUXERUI_LIBRARY_GRAPH_ONLY=ON
            "-DHUXERUI_LIBRARY_GRAPH_OUTPUT=${LIBRARY_GRAPH}"
            "-DHUXERUI_HOME=${GRAPH_HOME}"
            "-DCMAKE_CXX_COMPILER=${TEST_ROOT}/unavailable-compiler"
    )
    foreach (GRAPH_PASS RANGE 1 2)
        execute_process(COMMAND ${GRAPH_CONFIGURE_COMMAND}
                RESULT_VARIABLE GRAPH_RESULT OUTPUT_VARIABLE GRAPH_OUTPUT ERROR_VARIABLE GRAPH_ERROR
        )
        if (NOT GRAPH_RESULT EQUAL 0)
            message(FATAL_ERROR "Generated library graph failed for ${GRAPH_HOME}:\n${GRAPH_OUTPUT}${GRAPH_ERROR}")
        endif ()
        file(READ "${LIBRARY_GRAPH}" GRAPH_CONTENT)
        string(JSON GRAPH_TARGET GET "${GRAPH_CONTENT}" libraries 0 target)
        string(JSON GRAPH_SOURCE GET "${GRAPH_CONTENT}" libraries 0 sourceRoot)
        if (NOT GRAPH_TARGET STREQUAL "HuxerUI::Camera" OR NOT GRAPH_SOURCE STREQUAL "${EXPECTED_LIBRARY_SOURCE}")
            message(FATAL_ERROR
                    "Generated library graph did not preserve the public target and source root:\n"
                    "Expected HuxerUI::Camera at ${EXPECTED_LIBRARY_SOURCE}\n"
                    "Received ${GRAPH_TARGET} at ${GRAPH_SOURCE}")
        endif ()
        file(TIMESTAMP "${LIBRARY_GRAPH}" GRAPH_TIMESTAMP "%s.%f")
        if (GRAPH_PASS EQUAL 1)
            set(GRAPH_FIRST_TIMESTAMP "${GRAPH_TIMESTAMP}")
            execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1)
        elseif (NOT GRAPH_TIMESTAMP STREQUAL GRAPH_FIRST_TIMESTAMP)
            message(FATAL_ERROR "Unchanged graph discovery rewrote its output")
        endif ()
    endforeach ()
endforeach ()
file(TIMESTAMP "${LIBRARY_GRAPH}" GRAPH_TIMESTAMP_BEFORE_BUILD "%s.%f")

if (PLATFORM_ID STREQUAL "macos")
    file(APPEND "${PREVIEW_SOURCE}/CMakeLists.txt"
            "\nset_target_properties(example_camera_kit PROPERTIES OUTPUT_NAME renamed_preview)\n")
endif ()

set(PREVIEW_HUXERUI_HOME "${SOURCE_DIRECTORY}")
if (DEFINED BUILD_DIRECTORY AND NOT BUILD_DIRECTORY STREQUAL "")
    set(INSTALLED_SDK "${TEST_ROOT}/installed-sdk")
    set(INSTALL_COMMAND
            "${CMAKE_COMMAND}" --install "${BUILD_DIRECTORY}"
            --prefix "${INSTALLED_SDK}"
    )
    if (BUILD_CONFIG)
        list(APPEND INSTALL_COMMAND --config "${BUILD_CONFIG}")
    endif ()
    execute_process(
            COMMAND ${INSTALL_COMMAND}
            RESULT_VARIABLE INSTALL_RESULT
            OUTPUT_VARIABLE INSTALL_OUTPUT
            ERROR_VARIABLE INSTALL_ERROR
    )
    if (NOT INSTALL_RESULT EQUAL 0)
        message(FATAL_ERROR "SDK installation for generated library preview failed:\n${INSTALL_OUTPUT}${INSTALL_ERROR}")
    endif ()
    set(PREVIEW_HUXERUI_HOME "${INSTALLED_SDK}")
endif ()

set(CONFIGURE_COMMAND
        "${CMAKE_COMMAND}" -S "${PREVIEW_SOURCE}" -B "${PREVIEW_BUILD}"
        -G "${HOST_GENERATOR}"
        "-DHUXERUI_HOME=${PREVIEW_HUXERUI_HOME}"
)
if (HOST_CXX_COMPILER AND NOT HOST_GENERATOR MATCHES "^(Visual Studio|Xcode)")
    list(APPEND CONFIGURE_COMMAND "-DCMAKE_CXX_COMPILER=${HOST_CXX_COMPILER}")
endif ()
if (HOST_GENERATOR_PLATFORM)
    list(APPEND CONFIGURE_COMMAND -A "${HOST_GENERATOR_PLATFORM}")
endif ()
if (HOST_GENERATOR_TOOLSET)
    list(APPEND CONFIGURE_COMMAND -T "${HOST_GENERATOR_TOOLSET}")
endif ()
if (BUILD_CONFIG AND NOT HOST_GENERATOR MATCHES "^(Visual Studio|Xcode|Ninja Multi-Config)")
    list(APPEND CONFIGURE_COMMAND "-DCMAKE_BUILD_TYPE=${BUILD_CONFIG}")
endif ()

if (PLATFORM_ID STREQUAL "macos")
    list(PREPEND CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E env --unset=MACOSX_DEPLOYMENT_TARGET)
endif ()

execute_process(
        COMMAND ${CONFIGURE_COMMAND}
        RESULT_VARIABLE CONFIGURE_RESULT
        OUTPUT_VARIABLE CONFIGURE_OUTPUT
        ERROR_VARIABLE CONFIGURE_ERROR
)
if (NOT CONFIGURE_RESULT EQUAL 0)
    message(FATAL_ERROR "Generated library configuration failed:\n${CONFIGURE_OUTPUT}${CONFIGURE_ERROR}")
endif ()

file(TIMESTAMP "${LIBRARY_GRAPH}" GRAPH_TIMESTAMP_AFTER_CONFIGURE "%s.%f")
if (NOT GRAPH_TIMESTAMP_AFTER_CONFIGURE STREQUAL GRAPH_TIMESTAMP_BEFORE_BUILD)
    message(FATAL_ERROR "Native configuration overwrote the platform library graph")
endif ()

set(BUILD_COMMAND "${CMAKE_COMMAND}" --build "${PREVIEW_BUILD}" --target example_camera_kit --parallel 4)
if (BUILD_CONFIG)
    list(APPEND BUILD_COMMAND --config "${BUILD_CONFIG}")
endif ()
execute_process(
        COMMAND ${BUILD_COMMAND}
        RESULT_VARIABLE BUILD_RESULT
        OUTPUT_VARIABLE BUILD_OUTPUT
        ERROR_VARIABLE BUILD_ERROR
)
if (NOT BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR "Generated library build failed:\n${BUILD_OUTPUT}${BUILD_ERROR}")
endif ()
file(TIMESTAMP "${LIBRARY_GRAPH}" GRAPH_TIMESTAMP_AFTER_BUILD "%s.%f")
if (NOT GRAPH_TIMESTAMP_AFTER_BUILD STREQUAL GRAPH_TIMESTAMP_BEFORE_BUILD)
    message(FATAL_ERROR "Native build overwrote the platform library graph")
endif ()

if (PLATFORM_ID STREQUAL "macos")
    file(GLOB_RECURSE bundle_plists "${PREVIEW_BUILD}/renamed_preview.app/Contents/Info.plist"
            "${PREVIEW_BUILD}/*/renamed_preview.app/Contents/Info.plist")
    list(LENGTH bundle_plists bundle_count)
    if (NOT bundle_count EQUAL 1)
        message(FATAL_ERROR "Expected one generated macOS application bundle, found ${bundle_count}")
    endif ()
    list(GET bundle_plists 0 bundle_plist)
    foreach (key IN ITEMS CFBundleExecutable CFBundleShortVersionString CFBundleVersion)
        if (key STREQUAL "CFBundleExecutable")
            set(expected renamed_preview)
        else ()
            set(expected 0.1.0)
        endif ()
        execute_process(COMMAND /usr/libexec/PlistBuddy -c "Print :${key}" "${bundle_plist}"
                RESULT_VARIABLE result OUTPUT_VARIABLE value ERROR_VARIABLE error OUTPUT_STRIP_TRAILING_WHITESPACE)
        if (NOT result EQUAL 0 OR NOT value STREQUAL expected)
            message(FATAL_ERROR "Generated bundle ${key}: ${value}; expected ${expected}\n${error}")
        endif ()
    endforeach ()
    get_filename_component(bundle_contents "${bundle_plist}" DIRECTORY)
    execute_process(COMMAND sh "${SOURCE_DIRECTORY}/.github/workflows/scripts/check_apple_deployment_target.sh"
                    12.0 "${bundle_contents}/MacOS/renamed_preview"
            RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if (NOT result EQUAL 0)
        message(FATAL_ERROR "Generated bundle deployment target is incorrect:\n${output}${error}")
    endif ()
endif ()

# Verify closed-source prebuilt library packaging and huxerui_use_library consumption without source files.
file(MAKE_DIRECTORY "${LIBRARY_SOURCE}/resources/raw")
file(WRITE "${LIBRARY_SOURCE}/resources/raw/camera_payload.txt" "closed-source-camera")
file(APPEND "${LIBRARY_SOURCE}/CMakeLists.txt"
        "\ntarget_compile_definitions(huxerui_camera PUBLIC HUXERUI_CAMERA_CLOSED_SOURCE=1)\n"
)
set(PACKAGE_LIBRARY_COMMAND
        "${CLI_EXECUTABLE}" package "${PLATFORM_ID}"
        --sdk "${PREVIEW_HUXERUI_HOME}"
)
if (BUILD_CONFIG)
    string(TOLOWER "${BUILD_CONFIG}" PACKAGE_PROFILE)
    if (PACKAGE_PROFILE STREQUAL "debug" OR PACKAGE_PROFILE STREQUAL "release")
        list(APPEND PACKAGE_LIBRARY_COMMAND --config "${PACKAGE_PROFILE}")
    endif ()
endif ()
if (NOT HOST_GENERATOR MATCHES "^(Visual Studio|Xcode|Ninja Multi-Config)$" AND NOT PLATFORM_ID STREQUAL "windows")
    list(APPEND PACKAGE_LIBRARY_COMMAND --generator "${HOST_GENERATOR}")
endif ()
execute_process(
        COMMAND ${PACKAGE_LIBRARY_COMMAND}
        WORKING_DIRECTORY "${LIBRARY_SOURCE}"
        RESULT_VARIABLE PACKAGE_LIB_RESULT
        OUTPUT_VARIABLE PACKAGE_LIB_OUTPUT
        ERROR_VARIABLE PACKAGE_LIB_ERROR
)
if (NOT PACKAGE_LIB_RESULT EQUAL 0)
    message(FATAL_ERROR "Generated library packaging failed:\n${PACKAGE_LIB_OUTPUT}${PACKAGE_LIB_ERROR}")
endif ()
if (NOT EXISTS "${LIBRARY_SOURCE}/dist/CameraKit/CMakeLists.txt"
        OR NOT EXISTS "${LIBRARY_SOURCE}/dist/CameraKit.zip"
        OR EXISTS "${LIBRARY_SOURCE}/dist/CameraKit/src")
    message(FATAL_ERROR "Packaged closed-source library layout is invalid under ${LIBRARY_SOURCE}/dist")
endif ()

set(VENDOR_ROOT "${TEST_ROOT}/vendor")
file(MAKE_DIRECTORY "${VENDOR_ROOT}")
execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar xf "${LIBRARY_SOURCE}/dist/CameraKit.zip"
        WORKING_DIRECTORY "${VENDOR_ROOT}"
        RESULT_VARIABLE UNZIP_RESULT
        OUTPUT_VARIABLE UNZIP_OUTPUT
        ERROR_VARIABLE UNZIP_ERROR
)
if (NOT UNZIP_RESULT EQUAL 0 OR NOT EXISTS "${VENDOR_ROOT}/CameraKit/CMakeLists.txt")
    message(FATAL_ERROR "Cannot extract packaged closed-source library zip:\n${UNZIP_OUTPUT}${UNZIP_ERROR}")
endif ()
file(REMOVE_RECURSE "${LIBRARY_SOURCE}")

execute_process(
        COMMAND "${CLI_EXECUTABLE}" create app ClosedConsumer
                --platform "${PLATFORM_ID}"
                --agent none
        WORKING_DIRECTORY "${TEST_ROOT}"
        RESULT_VARIABLE CREATE_CONSUMER_RESULT
        OUTPUT_VARIABLE CREATE_CONSUMER_OUTPUT
        ERROR_VARIABLE CREATE_CONSUMER_ERROR
)
if (NOT CREATE_CONSUMER_RESULT EQUAL 0)
    message(FATAL_ERROR "Closed-source consumer app creation failed:\n${CREATE_CONSUMER_OUTPUT}${CREATE_CONSUMER_ERROR}")
endif ()
set(CONSUMER_SOURCE "${TEST_ROOT}/ClosedConsumer")
set(CONSUMER_BUILD "${TEST_ROOT}/consumer-build")
file(TO_CMAKE_PATH "${VENDOR_ROOT}/CameraKit" VENDOR_CAMERA_PATH)
file(APPEND "${CONSUMER_SOURCE}/CMakeLists.txt"
        "\nhuxerui_use_library(closedconsumer TARGET HuxerUI::Camera PATH \"${VENDOR_CAMERA_PATH}\")\n"
)
file(WRITE "${CONSUMER_SOURCE}/src/app.cpp" [=[
#include <huxerui/huxerui.h>
#include <huxerui/camera.h>
#if !defined(HUXERUI_CAMERA_CLOSED_SOURCE)
#error "Missing exported compile definition from closed-source prebuilt library"
#endif

using namespace huxerui;

View App() {
  return Text("Closed-source consumer");
}

const Application application{
    App,
    {.application_hooks = {huxerui::camera::Install}},
};
]=])

set(CONSUMER_CONFIGURE_COMMAND
        "${CMAKE_COMMAND}" -S "${CONSUMER_SOURCE}" -B "${CONSUMER_BUILD}"
        -G "${HOST_GENERATOR}"
        "-DHUXERUI_HOME=${PREVIEW_HUXERUI_HOME}"
)
if (HOST_CXX_COMPILER AND NOT HOST_GENERATOR MATCHES "^(Visual Studio|Xcode)")
    list(APPEND CONSUMER_CONFIGURE_COMMAND "-DCMAKE_CXX_COMPILER=${HOST_CXX_COMPILER}")
endif ()
if (HOST_GENERATOR_PLATFORM)
    list(APPEND CONSUMER_CONFIGURE_COMMAND -A "${HOST_GENERATOR_PLATFORM}")
endif ()
if (HOST_GENERATOR_TOOLSET)
    list(APPEND CONSUMER_CONFIGURE_COMMAND -T "${HOST_GENERATOR_TOOLSET}")
endif ()
if (BUILD_CONFIG AND NOT HOST_GENERATOR MATCHES "^(Visual Studio|Xcode|Ninja Multi-Config)")
    list(APPEND CONSUMER_CONFIGURE_COMMAND "-DCMAKE_BUILD_TYPE=${BUILD_CONFIG}")
endif ()
if (PLATFORM_ID STREQUAL "macos")
    list(PREPEND CONSUMER_CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E env --unset=MACOSX_DEPLOYMENT_TARGET)
endif ()
execute_process(
        COMMAND ${CONSUMER_CONFIGURE_COMMAND}
        RESULT_VARIABLE CONSUMER_CONF_RESULT
        OUTPUT_VARIABLE CONSUMER_CONF_OUTPUT
        ERROR_VARIABLE CONSUMER_CONF_ERROR
)
if (NOT CONSUMER_CONF_RESULT EQUAL 0)
    message(FATAL_ERROR "Closed-source consumer configuration failed:\n${CONSUMER_CONF_OUTPUT}${CONSUMER_CONF_ERROR}")
endif ()
set(CONSUMER_BUILD_COMMAND "${CMAKE_COMMAND}" --build "${CONSUMER_BUILD}" --target closedconsumer --parallel 4)
if (BUILD_CONFIG)
    list(APPEND CONSUMER_BUILD_COMMAND --config "${BUILD_CONFIG}")
endif ()
execute_process(
        COMMAND ${CONSUMER_BUILD_COMMAND}
        RESULT_VARIABLE CONSUMER_BUILD_RESULT
        OUTPUT_VARIABLE CONSUMER_BUILD_OUTPUT
        ERROR_VARIABLE CONSUMER_BUILD_ERROR
)
if (NOT CONSUMER_BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR "Closed-source consumer build failed:\n${CONSUMER_BUILD_OUTPUT}${CONSUMER_BUILD_ERROR}")
endif ()
file(READ "${CONSUMER_BUILD}/huxerui-resources/closedconsumer/package/huxerui/huxerui_camera/raw/camera_payload.txt"
        MERGED_CLOSED_PAYLOAD
)
if (NOT MERGED_CLOSED_PAYLOAD STREQUAL "closed-source-camera")
    message(FATAL_ERROR "Closed-source library resource payload was not merged: ${MERGED_CLOSED_PAYLOAD}")
endif ()

file(REMOVE_RECURSE "${TEST_ROOT}")
