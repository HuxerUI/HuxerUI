function(huxerui_configure_platform_app target_name install_component)
    if (NOT TARGET ${target_name})
        message(FATAL_ERROR "huxerui_configure_platform_app() target does not exist: ${target_name}")
    endif ()

    set(HUXERUI_MACOS_INFO_PLIST "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Info.plist.in")
    set(HUXERUI_MACOS_APP_ICON "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/AppIcon.icns")
    set_target_properties(${target_name} PROPERTIES
            MACOSX_BUNDLE_INFO_PLIST "${HUXERUI_MACOS_INFO_PLIST}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    )
    target_sources(${target_name} PRIVATE "${HUXERUI_MACOS_APP_ICON}")
    set_source_files_properties("${HUXERUI_MACOS_APP_ICON}" PROPERTIES
            MACOSX_PACKAGE_LOCATION Resources
    )
    if (HUXERUI_PACKAGE)
        install(TARGETS ${target_name}
                BUNDLE DESTINATION .
                COMPONENT "${install_component}"
        )
        _huxerui_install_runtime_dependencies(${target_name} "${install_component}"
                "$<TARGET_FILE_NAME:${target_name}>.app/Contents" "MacOS/$<TARGET_FILE_NAME:${target_name}>"
        )
    endif ()
endfunction()
