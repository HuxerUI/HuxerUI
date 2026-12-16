if (HUXERUI_WINDOWS_7_COMPAT)
    set(HUXERUI_WINDOWS_VERSION_DEFINITIONS
            HUXERUI_WINDOWS_7_COMPAT=1
            WINVER=0x0601
            _WIN32_WINNT=0x0601
    )
    if (MSVC AND MSVC_VERSION GREATER_EQUAL 1940 AND NOT HUXERUI_WINDOWS_7_THUNKS_OBJECT)
        message(WARNING
                "HUXERUI_WINDOWS_7_COMPAT=ON with MSVC ${MSVC_VERSION} (v14.40+): "
                "MSVC v14.40+ CRT/STL statically imports Windows 8+ APIs (CreateFile2, WaitOnAddress, "
                "WakeByAddressAll, and in msvcp140.dll also CopyFile2 and GetSystemTimePreciseAsFileTime), "
                "and MSVC 14.40+ std::mutex is incompatible with older msvcp140.dll (< 14.40). "
                "HuxerUI avoids Windows 8+ APIs internally, but Windows 7 deployment requires either "
                "MSVC v14.38 (VS 2022 17.8) or earlier, or static CRT (/MT) with YY-Thunks."
        )
    endif ()
else ()
    set(HUXERUI_WINDOWS_VERSION_DEFINITIONS
            WINVER=0x0A00
            _WIN32_WINNT=0x0A00
    )
endif ()

set(HUXERUI_PLATFORM_SOURCE_FILES
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_adapter.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_accessibility.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_application.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_external_texture.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_file.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_file_drop.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_file_picker.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_global_shortcut.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_http.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_platform_view.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_renderer.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_system_tray.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_text_input.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_ui_dispatcher.cpp"
        "${HUXERUI_PROJECT_DIR}/platform/windows/win32_vsync_pacer.cpp"
)
set(HUXERUI_PLATFORM_COMPILE_DEFINITIONS
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        ${HUXERUI_WINDOWS_VERSION_DEFINITIONS}
)
set(HUXERUI_PLATFORM_LINK_LIBRARIES
        advapi32
        d2d1
        d3d11
        dwrite
        dwmapi
        dxguid
        dxgi
        imm32
        ole32
        oleaut32
        psapi
        shell32
        uiautomationcore
        user32
        winhttp
        windowscodecs
)
if (NOT HUXERUI_WINDOWS_7_COMPAT)
    list(APPEND HUXERUI_PLATFORM_LINK_LIBRARIES dcomp)
    list(APPEND HUXERUI_PLATFORM_LINK_LIBRARIES windowsapp)
    list(APPEND HUXERUI_PLATFORM_LINK_LIBRARIES crypt32 propsys)
endif ()
