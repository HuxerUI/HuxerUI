if (NOT TARGET huxerui_cli_core)
    return()
endif ()
file(TO_CMAKE_PATH "${HUXERUI_PROJECT_DIR}" HUXERUI_TEST_SOURCE_DIRECTORY)
set(HUXERUI_CLI_TEST_CATCH2_TARGET HuxerUI3p::Catch2)
set(HUXERUI_CLI_TEST_MSVC_RUNTIME "")
if (MSVC)
    get_target_property(_huxerui_cli_runtime huxerui_cli_core MSVC_RUNTIME_LIBRARY)
    get_target_property(_huxerui_catch2_runtime huxerui_3p_catch2 MSVC_RUNTIME_LIBRARY)
    if (_huxerui_cli_runtime AND NOT "${_huxerui_cli_runtime}" STREQUAL "${_huxerui_catch2_runtime}")
        # Match huxerui_cli_core's static CRT without switching the shared Catch2 library used by /MD test suites.
        add_library(huxerui_3p_catch2_cli STATIC
                "${HUXERUI_PROJECT_DIR}/3dparty/catch2/src/catch_amalgamated.cpp"
        )
        target_compile_features(huxerui_3p_catch2_cli PUBLIC cxx_std_14)
        target_compile_definitions(huxerui_3p_catch2_cli PUBLIC CATCH_AMALGAMATED_CUSTOM_MAIN=ON)
        target_include_directories(huxerui_3p_catch2_cli
                PUBLIC
                "${HUXERUI_PROJECT_DIR}/3dparty/catch2/include"
                PRIVATE
                "${HUXERUI_PROJECT_DIR}/3dparty/catch2/include/catch2"
        )
        set_target_properties(huxerui_3p_catch2_cli PROPERTIES
                MSVC_RUNTIME_LIBRARY "${_huxerui_cli_runtime}"
        )
        set(HUXERUI_CLI_TEST_CATCH2_TARGET huxerui_3p_catch2_cli)
        set(HUXERUI_CLI_TEST_MSVC_RUNTIME "${_huxerui_cli_runtime}")
    endif ()
endif ()

function(huxerui_add_cli_test_suite target_name test_name)
    huxerui_add_test_suite(${target_name} ${test_name}
            CATCH2_TARGET ${HUXERUI_CLI_TEST_CATCH2_TARGET}
            LIBRARIES huxerui_cli_core
            ${ARGN}
    )
    if (HUXERUI_CLI_TEST_MSVC_RUNTIME)
        set_target_properties(${target_name} PROPERTIES
                MSVC_RUNTIME_LIBRARY "${HUXERUI_CLI_TEST_MSVC_RUNTIME}"
        )
    endif ()
    target_include_directories(${target_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(${target_name} PRIVATE
            HUXERUI_TEST_SOURCE_DIRECTORY="${HUXERUI_TEST_SOURCE_DIRECTORY}"
    )
endfunction()
huxerui_add_cli_test_suite(huxerui_cli_tests HuxerUICliTests
        LABELS tools cli
        SOURCES commands.cpp project.cpp prompt.cpp sdk.cpp process.cpp
)
if (WIN32 AND TARGET huxerui_cli)
    add_dependencies(huxerui_cli_tests huxerui_cli)
    target_compile_definitions(huxerui_cli_tests PRIVATE
            HUXERUI_TEST_CLI_EXECUTABLE="$<TARGET_FILE:huxerui_cli>"
    )
endif ()
huxerui_add_cli_test_suite(huxerui_cli_windows_tests HuxerUICliWindowsTests
        LABELS tools cli platform windows portable
        SOURCES platform/windows.cpp
)
huxerui_add_cli_test_suite(huxerui_cli_linux_tests HuxerUICliLinuxTests
        LABELS tools cli platform linux portable
        SOURCES platform/linux.cpp
)
huxerui_add_cli_test_suite(huxerui_cli_macos_tests HuxerUICliMacOSTests
        LABELS tools cli platform macos portable
        SOURCES platform/macos.cpp
)
huxerui_add_cli_test_suite(huxerui_cli_android_tests HuxerUICliAndroidTests
        LABELS tools cli platform android portable
        SOURCES platform/android.cpp
)
huxerui_add_cli_test_suite(huxerui_cli_ios_tests HuxerUICliIosTests
        LABELS tools cli platform ios portable
        SOURCES platform/ios.cpp
)
huxerui_add_cli_test_suite(huxerui_cli_web_tests HuxerUICliWebTests
        LABELS tools cli platform web portable
        SOURCES platform/web.cpp
)
