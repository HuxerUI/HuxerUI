include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HuxerUILibraries.cmake")

set(HUXERUI_BUILD_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

function(huxerui_configure_compile_target target_name)
    target_compile_features(${target_name} PRIVATE cxx_std_20)
    target_include_directories(${target_name} PRIVATE
            "${HUXERUI_PUBLIC_INCLUDE_DIR}"
            "${HUXERUI_PROJECT_DIR}/src"
            ${HUXERUI_PLATFORM_INCLUDE_DIRECTORIES}
    )
    target_compile_options(${target_name} PRIVATE
            "$<$<CXX_COMPILER_ID:MSVC>:/W4>"
            "$<$<CXX_COMPILER_ID:MSVC>:/permissive->"
            "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>"
            "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall>"
            "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wextra>"
            "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wpedantic>"
            ${HUXERUI_PLATFORM_COMPILE_OPTIONS}
    )
    target_compile_definitions(${target_name} PRIVATE
            ${HUXERUI_PLATFORM_COMPILE_DEFINITIONS}
    )
    if (HUXERUI_ENABLE_PROFILING)
        target_compile_definitions(${target_name} PRIVATE HUXERUI_ENABLE_PROFILING=1)
    endif ()
    _huxerui_configure_optimization(${target_name})
endfunction()

function(huxerui_configure_public_target target_name resource_package)
    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_RESOURCE_PACKAGE "${resource_package}"
    )
    target_include_directories(${target_name}
            PUBLIC
            $<BUILD_INTERFACE:${HUXERUI_PUBLIC_INCLUDE_DIR}>
            $<INSTALL_INTERFACE:include>
    )
    target_compile_options(${target_name} INTERFACE ${HUXERUI_PLATFORM_INTERFACE_COMPILE_OPTIONS})
    if (HUXERUI_ENABLE_PROFILING)
        set_property(TARGET ${target_name} PROPERTY HUXERUI_SOURCE_PROFILING ON)
        target_compile_definitions(${target_name} INTERFACE $<BUILD_INTERFACE:HUXERUI_ENABLE_PROFILING=1>)
    endif ()
    target_link_libraries(${target_name} PRIVATE ${HUXERUI_PLATFORM_LINK_LIBRARIES})
    target_link_options(${target_name} INTERFACE ${HUXERUI_PLATFORM_LINK_OPTIONS})
    get_target_property(HUXERUI_TARGET_TYPE ${target_name} TYPE)
    if (ANDROID AND HUXERUI_TARGET_TYPE STREQUAL "STATIC_LIBRARY")
        _huxerui_configure_android_static_target(${target_name})
    endif ()
    if (EMSCRIPTEN)
        set_property(TARGET ${target_name} APPEND PROPERTY
                INTERFACE_LINK_DEPENDS
                "$<BUILD_INTERFACE:${HUXERUI_PROJECT_DIR}/platform/web/web_platform_registry.js>"
                "$<BUILD_INTERFACE:${HUXERUI_PROJECT_DIR}/platform/web/web_file.js>"
        )
    endif ()

    if (WIN32)
        get_target_property(HUXERUI_TARGET_TYPE ${target_name} TYPE)
        if (HUXERUI_TARGET_TYPE STREQUAL "SHARED_LIBRARY")
            set_target_properties(${target_name} PROPERTIES
                    WINDOWS_EXPORT_ALL_SYMBOLS ON
            )
        endif ()
    endif ()
endfunction()

function(huxerui_configure_targets)
    if (HUXERUI_LIBRARY_GRAPH_ONLY)
        _huxerui_configure_library_graph_framework()
        return()
    endif ()
    if (NOT HUXERUI_BUILD_SHARED AND NOT HUXERUI_BUILD_STATIC)
        message(FATAL_ERROR "At least one HuxerUI library target must be enabled")
    endif ()
    if ((EMSCRIPTEN OR IOS) AND HUXERUI_BUILD_SHARED)
        message(FATAL_ERROR "HuxerUI Web and iOS support the static library target only")
    endif ()

    set(HUXERUI_PLATFORM_SOURCE_FILES)
    set(HUXERUI_PLATFORM_COMPILE_OPTIONS)
    set(HUXERUI_PLATFORM_INTERFACE_COMPILE_OPTIONS)
    set(HUXERUI_PLATFORM_COMPILE_DEFINITIONS)
    set(HUXERUI_PLATFORM_LINK_LIBRARIES)
    set(HUXERUI_PLATFORM_INCLUDE_DIRECTORIES)
    set(HUXERUI_PLATFORM_LINK_OPTIONS)

    if (EMSCRIPTEN)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/Web.cmake")
    elseif (ANDROID)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/Android.cmake")
    elseif (IOS)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/IOS.cmake")
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/MacOS.cmake")
    elseif (WIN32)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/Windows.cmake")
    elseif (UNIX AND NOT APPLE)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/Linux.cmake")
    else ()
        message(FATAL_ERROR "HuxerUI currently supports Android, iOS, macOS, Windows, Linux, and Web only")
    endif ()

    file(GLOB HUXERUI_CORE_SOURCE_FILES CONFIGURE_DEPENDS
            "${HUXERUI_PROJECT_DIR}/src/*/*.cpp"
    )
    if (NOT HUXERUI_ENABLE_PROFILING)
        list(REMOVE_ITEM HUXERUI_CORE_SOURCE_FILES "${HUXERUI_PROJECT_DIR}/src/runtime/profiling.cpp")
    endif ()

    if (IOS)
        set(HUXERUI_LIBRARY_SOURCE_FILES
                ${HUXERUI_CORE_SOURCE_FILES}
                ${HUXERUI_PLATFORM_SOURCE_FILES}
        )
    else ()
        add_library(huxerui_core_objects OBJECT
                ${HUXERUI_CORE_SOURCE_FILES}
                ${HUXERUI_PLATFORM_SOURCE_FILES}
        )
        set_target_properties(huxerui_core_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)
        huxerui_configure_compile_target(huxerui_core_objects)
        _huxerui_compile_builtin_resources(
                huxerui_core_objects
                HUXERUI_BUILTIN_RESOURCE_PACKAGE
        )
        set(HUXERUI_LIBRARY_SOURCE_FILES $<TARGET_OBJECTS:huxerui_core_objects>)
    endif ()

    if (HUXERUI_BUILD_SHARED)
        add_library(${HUXERUI_SHARED_LIB_NAME} SHARED
                ${HUXERUI_LIBRARY_SOURCE_FILES}
        )
        if (WIN32)
            set_target_properties(${HUXERUI_SHARED_LIB_NAME} PROPERTIES DEBUG_POSTFIX "_debug")
        endif ()
        huxerui_configure_public_target(
                ${HUXERUI_SHARED_LIB_NAME}
                "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}"
        )
        _huxerui_configure_optimization(${HUXERUI_SHARED_LIB_NAME})
        add_library(HuxerUI::huxerui ALIAS ${HUXERUI_SHARED_LIB_NAME})
    endif ()

    if (HUXERUI_BUILD_STATIC)
        add_library(${HUXERUI_STATIC_LIB_NAME} STATIC
                ${HUXERUI_LIBRARY_SOURCE_FILES}
        )
        if (IOS)
            set_target_properties(${HUXERUI_STATIC_LIB_NAME} PROPERTIES POSITION_INDEPENDENT_CODE ON)
            huxerui_configure_compile_target(${HUXERUI_STATIC_LIB_NAME})
            _huxerui_compile_builtin_resources(
                    ${HUXERUI_STATIC_LIB_NAME}
                    HUXERUI_BUILTIN_RESOURCE_PACKAGE
            )
        endif ()
        if (WIN32)
            set_target_properties(${HUXERUI_STATIC_LIB_NAME} PROPERTIES DEBUG_POSTFIX "_debug")
        endif ()
        huxerui_configure_public_target(
                ${HUXERUI_STATIC_LIB_NAME}
                "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}"
        )
        if (NOT IOS)
            _huxerui_configure_optimization(${HUXERUI_STATIC_LIB_NAME})
        endif ()
        add_library(HuxerUI::huxerui_static ALIAS ${HUXERUI_STATIC_LIB_NAME})
        if (NOT TARGET HuxerUI::huxerui)
            add_library(HuxerUI::huxerui ALIAS ${HUXERUI_STATIC_LIB_NAME})
        endif ()
        if (WIN32 AND HUXERUI_PACKAGE)
            add_library(huxerui_windows_installer_objects OBJECT
                    ${HUXERUI_CORE_SOURCE_FILES}
                    ${HUXERUI_PLATFORM_SOURCE_FILES}
            )
            set_target_properties(huxerui_windows_installer_objects PROPERTIES
                    POSITION_INDEPENDENT_CODE ON
                    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
            )
            huxerui_configure_compile_target(huxerui_windows_installer_objects)
            target_sources(huxerui_windows_installer_objects PRIVATE
                    "${PROJECT_BINARY_DIR}/huxerui-builtin-resources/include/huxerui_builtin_resources.h"
            )
            target_include_directories(huxerui_windows_installer_objects PRIVATE
                    "${PROJECT_BINARY_DIR}/huxerui-builtin-resources/include"
            )
            _huxerui_configure_windows_installer_optimization(huxerui_windows_installer_objects)

            add_library(huxerui_windows_installer_static STATIC
                    $<TARGET_OBJECTS:huxerui_windows_installer_objects>
            )
            set_target_properties(huxerui_windows_installer_static PROPERTIES
                    DEBUG_POSTFIX "_debug"
                    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
            )
            huxerui_configure_public_target(
                    huxerui_windows_installer_static
                    "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}"
            )
            _huxerui_configure_windows_installer_optimization(huxerui_windows_installer_static)
        endif ()
    endif ()

    set(HUXERUI_BUILTIN_RESOURCE_PACKAGE "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}" PARENT_SCOPE)
endfunction()

function(huxerui_install_libraries)
    include(GNUInstallDirs)
    if (HUXERUI_ENABLE_PROFILING)
        install(CODE
                "message(FATAL_ERROR \"HuxerUI SDK installation requires HUXERUI_ENABLE_PROFILING=OFF\")"
                COMPONENT HuxerUILibraries)
    endif ()

    # The Termux host SDK consumes the separately assembled Android target libraries.
    if (ANDROID AND HUXERUI_BUILD_CLI)
        return()
    endif ()

    if (TARGET ${HUXERUI_SHARED_LIB_NAME})
        install(TARGETS ${HUXERUI_SHARED_LIB_NAME} EXPORT HuxerUISharedTargets
                RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT HuxerUILibraries
                LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT HuxerUILibraries
                ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT HuxerUILibraries)
    endif ()
    if (TARGET ${HUXERUI_STATIC_LIB_NAME})
        install(TARGETS ${HUXERUI_STATIC_LIB_NAME} EXPORT HuxerUIStaticTargets
                RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT HuxerUILibraries
                LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT HuxerUILibraries
                ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT HuxerUILibraries)
    endif ()
    if (TARGET huxerui_testing)
        install(TARGETS huxerui_testing EXPORT HuxerUITestingTargets
                RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT HuxerUILibraries
                LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT HuxerUILibraries
                ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR} COMPONENT HuxerUILibraries)
    endif ()
endfunction()
