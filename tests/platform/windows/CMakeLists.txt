huxerui_add_test_suite(huxerui_windows_tests HuxerUIWindowsTests
        LABELS platform windows native
        LIBRARIES ${HUXERUI_TEST_LIBRARY}
        SOURCES "${HUXERUI_TEST_DIR}/support/builtin_resources.cpp"
)
target_sources(huxerui_windows_tests PRIVATE
        "${HUXERUI_PROJECT_DIR}/examples/platform_module/color_stream.cpp"
        "${HUXERUI_PROJECT_DIR}/examples/platform_module/timer.cpp"
        "${HUXERUI_PROJECT_DIR}/examples/platform_module/windows_color_stream.cpp"
        "${HUXERUI_PROJECT_DIR}/examples/platform_module/windows_timer.cpp"
        accessibility.cpp
        application.cpp
        damage.cpp
        external_texture.cpp
        file.cpp
        global_shortcut.cpp
        http.cpp
        installer_process.cpp
        platform_module.cpp
        platform_view.cpp
        renderer.cpp
        vsync_pacer.cpp
        window_chrome.cpp
)
target_include_directories(huxerui_windows_tests PRIVATE
        "${HUXERUI_PROJECT_DIR}/examples/platform_module"
)
target_link_libraries(huxerui_windows_tests PRIVATE msi ws2_32)
target_compile_definitions(huxerui_windows_tests PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)
target_include_directories(huxerui_windows_tests PRIVATE "${HUXERUI_PROJECT_DIR}/platform/windows")
target_compile_definitions(huxerui_windows_tests PRIVATE
        HUXERUI_TEST_BUILTIN_RESOURCE_PACKAGE="${HUXERUI_TEST_BUILTIN_RESOURCE_PACKAGE}"
)
if (HUXERUI_WINDOWS_7_COMPAT)
    target_compile_definitions(huxerui_windows_tests PRIVATE HUXERUI_WINDOWS_7_COMPAT=1)
endif ()

# Compile the shipped Windows installer UI template through hrc and hcg so public API regressions fail the test build.
add_library(huxerui_windows_installer_template_check OBJECT
        "${HUXERUI_PROJECT_DIR}/tools/huxerui_cli/templates/platform/windows/app/package/src/app.cpp"
        "${HUXERUI_PROJECT_DIR}/tools/huxerui_cli/templates/platform/windows/app/package/src/main.cpp"
)
target_compile_features(huxerui_windows_installer_template_check PRIVATE cxx_std_20)
target_compile_options(huxerui_windows_installer_template_check PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive-;/utf-8>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>"
)
target_compile_definitions(huxerui_windows_installer_template_check PRIVATE
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)
target_link_libraries(huxerui_windows_installer_template_check PRIVATE ${HUXERUI_TEST_LIBRARY})
huxerui_add_resources(huxerui_windows_installer_template_check
        ROOT "${HUXERUI_PROJECT_DIR}/tools/huxerui_cli/templates/platform/windows/app/package/resources"
        NAMESPACE "installer"
)
huxerui_enable_codegen(huxerui_windows_installer_template_check)
add_dependencies(huxerui_windows_tests huxerui_windows_installer_template_check)
