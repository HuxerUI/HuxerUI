# Framework source-build target assembly (huxerui_configure_targets, huxerui_install_libraries).
# Used only by root CMakeLists.txt to select cmake/platform/<OS>.cmake sources, compile built-in resources, create
# HuxerUI::huxerui and HuxerUI::huxerui_static, and delegate SDK installation to HuxerUISdk.cmake.
# Architecture overview: docs/design/cmake-architecture.md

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
endfunction()

function(_huxerui_configure_windows_shared_exports target_name objects_target)
    if (NOT WIN32)
        return()
    endif ()
    if (NOT MSVC)
        set_target_properties(${target_name} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
        return()
    endif ()

    find_program(HUXERUI_POWERSHELL_EXECUTABLE
            NAMES powershell.exe powershell pwsh
            REQUIRED
    )
    set(exports_dir "${CMAKE_CURRENT_BINARY_DIR}/windows_exports")
    set(exports_objs "${exports_dir}/${target_name}_$<CONFIG>.objs")
    set(exports_raw_def "${exports_dir}/${target_name}_$<CONFIG>.raw.def")
    set(exports_def "${exports_dir}/${target_name}_$<CONFIG>.def")
    set(filter_script "${HUXERUI_BUILD_CMAKE_DIR}/FilterWindowsExports.ps1")

    file(GENERATE
            OUTPUT "${exports_objs}"
            CONTENT "$<JOIN:$<TARGET_OBJECTS:${objects_target}>,\n>\n"
    )
    add_custom_command(TARGET ${target_name} PRE_LINK
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${exports_dir}"
            COMMAND "${CMAKE_COMMAND}" -E __create_def "${exports_raw_def}" "${exports_objs}"
            COMMAND "${HUXERUI_POWERSHELL_EXECUTABLE}"
                    -NoProfile -ExecutionPolicy Bypass
                    -File "${filter_script}"
                    -InputDef "${exports_raw_def}"
                    -OutputDef "${exports_def}"
            COMMENT "Generating filtered Windows exports for ${target_name}"
            VERBATIM
    )
    target_link_options(${target_name} PRIVATE "/DEF:${exports_def}")
    set_property(TARGET ${target_name} APPEND PROPERTY LINK_DEPENDS "${filter_script}")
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
    elseif (CMAKE_SYSTEM_NAME STREQUAL "OHOS")
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/OHOS.cmake")
    elseif (IOS)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/IOS.cmake")
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/MacOS.cmake")
    elseif (WIN32)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/Windows.cmake")
    elseif (UNIX AND NOT APPLE)
        include("${HUXERUI_BUILD_CMAKE_DIR}/platform/Linux.cmake")
    else ()
        message(FATAL_ERROR "HuxerUI has no backend for ${CMAKE_SYSTEM_NAME}")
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
        _huxerui_configure_windows_shared_exports(${HUXERUI_SHARED_LIB_NAME} huxerui_core_objects)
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
