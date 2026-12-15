if (HUXERUI_PROJECT_PLAN_OUTPUT)
    get_filename_component(HUXERUI_PROJECT_PLAN_DIRECTORY
            "${HUXERUI_PROJECT_PLAN_OUTPUT}"
            DIRECTORY
    )
    file(MAKE_DIRECTORY "${HUXERUI_PROJECT_PLAN_DIRECTORY}")
    file(WRITE "${HUXERUI_PROJECT_PLAN_OUTPUT}" [=[
{
  "schema": 1,
  "kind": "app",
  "name": "CTS App Minimal",
  "id": "org.huxerui.cts.appminimal",
  "target": "cts_app_minimal"
}
]=])
endif ()

if (HUXERUI_PROJECT_PLAN_ONLY)
    return()
endif ()

if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    enable_language(CXX)
    if (WIN32)
        enable_language(RC)
    endif ()
endif ()

if (NOT TARGET HuxerUI::huxerui AND NOT TARGET HuxerUI::huxerui_static)
    set(HUXERUI_HOME "$ENV{HUXERUI_HOME}" CACHE PATH "HuxerUI framework directory")
    if (HUXERUI_HOME AND EXISTS "${HUXERUI_HOME}/CMakeLists.txt"
            AND EXISTS "${HUXERUI_HOME}/include/huxerui/huxerui.h")
        set(HUXERUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(HUXERUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(HUXERUI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
        set(HUXERUI_BUILD_STATIC ON CACHE BOOL "" FORCE)
        add_subdirectory("${HUXERUI_HOME}" "${CMAKE_BINARY_DIR}/huxerui-sdk" EXCLUDE_FROM_ALL)
    elseif (HUXERUI_HOME)
        find_package(HuxerUI CONFIG REQUIRED
                PATHS "${HUXERUI_HOME}"
                NO_DEFAULT_PATH
                NO_CMAKE_FIND_ROOT_PATH
        )
    else ()
        find_package(HuxerUI CONFIG REQUIRED)
    endif ()
endif ()

if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    if (WIN32)
        include("${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/huxerui.cmake" OPTIONAL)
    elseif (APPLE AND NOT IOS)
        include("${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/huxerui.cmake" OPTIONAL)
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        include("${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/huxerui.cmake" OPTIONAL)
    elseif (EMSCRIPTEN)
        include("${CMAKE_CURRENT_SOURCE_DIR}/platform/web/huxerui.cmake" OPTIONAL)
    endif ()
endif ()

function(huxerui_configure_project_app target_name)
    if (NOT TARGET ${target_name})
        message(FATAL_ERROR "huxerui_configure_project_app() target does not exist: ${target_name}")
    endif ()
    if (HUXERUI_LIBRARY_GRAPH_ONLY)
        return()
    endif ()

    get_target_property(HUXERUI_PROJECT_APP_INSTALL_COMPONENT
            ${target_name}
            HUXERUI_APPLICATION_INSTALL_COMPONENT
    )
    if (NOT HUXERUI_PROJECT_APP_INSTALL_COMPONENT
            OR HUXERUI_PROJECT_APP_INSTALL_COMPONENT MATCHES "-NOTFOUND$")
        message(FATAL_ERROR "HuxerUI application target is missing its install component: ${target_name}")
    endif ()

    if (COMMAND huxerui_configure_platform_app)
        huxerui_configure_platform_app(
                ${target_name}
                "${HUXERUI_PROJECT_APP_INSTALL_COMPONENT}"
        )
    endif ()
endfunction()
