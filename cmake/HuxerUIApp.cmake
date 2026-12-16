include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HuxerUILibraries.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HuxerUIRuntimeDependencies.cmake")

function(_huxerui_configure_ios_app_core target_name)
    get_property(HUXERUI_IOS_APP_FRAMEWORK_TARGET
            TARGET ${target_name}
            PROPERTY HUXERUI_APP_FRAMEWORK_TARGET
    )
    set(HUXERUI_IOS_LIBRARY_TARGETS "")
    set(HUXERUI_IOS_REQUESTED_LIBRARY_TARGETS "")
    _huxerui_collect_library_dependencies("${target_name}" ""
            HUXERUI_IOS_LIBRARY_TARGETS HUXERUI_IOS_REQUESTED_LIBRARY_TARGETS
    )
    find_program(HUXERUI_IOS_LIBTOOL libtool REQUIRED)
    set(HUXERUI_IOS_CORE_DIRECTORY
            "${CMAKE_BINARY_DIR}/huxerui-ios/${target_name}"
    )
    set(HUXERUI_IOS_CORE_ARCHIVE
            "${HUXERUI_IOS_CORE_DIRECTORY}/lib${target_name}_huxerui.a"
    )
    set(HUXERUI_IOS_LINK_OPTIONS_FILE
            "${HUXERUI_IOS_CORE_DIRECTORY}/link.rsp"
    )
    get_target_property(HUXERUI_IOS_LINK_LIBRARIES
            ${HUXERUI_IOS_APP_FRAMEWORK_TARGET}
            INTERFACE_LINK_LIBRARIES
    )
    get_target_property(HUXERUI_IOS_LINK_OPTIONS
            ${HUXERUI_IOS_APP_FRAMEWORK_TARGET}
            INTERFACE_LINK_OPTIONS
    )
    if (NOT HUXERUI_IOS_LINK_LIBRARIES
            OR HUXERUI_IOS_LINK_LIBRARIES MATCHES "-NOTFOUND$")
        message(FATAL_ERROR
                "huxerui_add_app() requires iOS platform link arguments"
        )
    endif ()
    if (HUXERUI_IOS_LINK_OPTIONS MATCHES "-NOTFOUND$")
        set(HUXERUI_IOS_LINK_OPTIONS)
    endif ()
    set(HUXERUI_IOS_LINK_OPTIONS_CONTENT
            "-force_load\n\"${HUXERUI_IOS_CORE_ARCHIVE}\"\n"
    )
    foreach (HUXERUI_IOS_LINK_ARGUMENT IN LISTS
            HUXERUI_IOS_LINK_LIBRARIES
            HUXERUI_IOS_LINK_OPTIONS
    )
        string(APPEND HUXERUI_IOS_LINK_OPTIONS_CONTENT
                "${HUXERUI_IOS_LINK_ARGUMENT}\n"
        )
    endforeach ()
    file(MAKE_DIRECTORY "${HUXERUI_IOS_CORE_DIRECTORY}")
    file(WRITE "${HUXERUI_IOS_LINK_OPTIONS_FILE}"
            "${HUXERUI_IOS_LINK_OPTIONS_CONTENT}"
    )

    set(HUXERUI_IOS_CORE_INPUTS
            "$<TARGET_FILE:${target_name}>"
            "$<TARGET_FILE:${HUXERUI_IOS_APP_FRAMEWORK_TARGET}>"
    )
    set(HUXERUI_IOS_CORE_DEPENDENCIES
            ${target_name}
            ${HUXERUI_IOS_APP_FRAMEWORK_TARGET}
    )
    foreach (HUXERUI_IOS_LIBRARY_TARGET IN LISTS HUXERUI_IOS_LIBRARY_TARGETS)
        list(APPEND HUXERUI_IOS_CORE_INPUTS
                "$<TARGET_FILE:${HUXERUI_IOS_LIBRARY_TARGET}>"
        )
        get_target_property(HUXERUI_IOS_LIBRARY_IMPORTED
                ${HUXERUI_IOS_LIBRARY_TARGET}
                IMPORTED
        )
        if (HUXERUI_IOS_LIBRARY_IMPORTED)
            list(APPEND HUXERUI_IOS_CORE_DEPENDENCIES
                    "$<TARGET_FILE:${HUXERUI_IOS_LIBRARY_TARGET}>"
            )
        else ()
            list(APPEND HUXERUI_IOS_CORE_DEPENDENCIES
                    ${HUXERUI_IOS_LIBRARY_TARGET}
            )
        endif ()
    endforeach ()

    add_custom_command(
            OUTPUT "${HUXERUI_IOS_CORE_ARCHIVE}"
            COMMAND ${CMAKE_COMMAND} -E make_directory
                    "${HUXERUI_IOS_CORE_DIRECTORY}"
            COMMAND "${HUXERUI_IOS_LIBTOOL}" -static
                    -o "${HUXERUI_IOS_CORE_ARCHIVE}"
                    ${HUXERUI_IOS_CORE_INPUTS}
            DEPENDS ${HUXERUI_IOS_CORE_DEPENDENCIES}
            COMMENT "Linking HuxerUI iOS application core ${target_name}"
            VERBATIM
    )
    add_custom_target(${target_name}_huxerui_ios_core
            DEPENDS "${HUXERUI_IOS_CORE_ARCHIVE}"
    )
endfunction()

function(_huxerui_configure_scheduled_ios_app_cores)
    get_property(HUXERUI_IOS_APP_TARGETS
            DIRECTORY
            PROPERTY HUXERUI_IOS_APP_TARGETS
    )
    foreach (HUXERUI_IOS_APP_TARGET IN LISTS HUXERUI_IOS_APP_TARGETS)
        _huxerui_configure_ios_app_core(${HUXERUI_IOS_APP_TARGET})
    endforeach ()
endfunction()

function(_huxerui_schedule_ios_app_core target_name)
    get_target_property(HUXERUI_IOS_APP_SOURCE_DIRECTORY
            ${target_name}
            SOURCE_DIR
    )
    set_property(DIRECTORY "${HUXERUI_IOS_APP_SOURCE_DIRECTORY}" APPEND PROPERTY
            HUXERUI_IOS_APP_TARGETS
            "${target_name}"
    )
    get_property(HUXERUI_IOS_APP_CALLBACK_SCHEDULED
            DIRECTORY "${HUXERUI_IOS_APP_SOURCE_DIRECTORY}"
            PROPERTY HUXERUI_IOS_APP_CALLBACK_SCHEDULED
    )
    if (NOT HUXERUI_IOS_APP_CALLBACK_SCHEDULED)
        set_property(DIRECTORY "${HUXERUI_IOS_APP_SOURCE_DIRECTORY}" PROPERTY
                HUXERUI_IOS_APP_CALLBACK_SCHEDULED TRUE
        )
        cmake_language(DEFER
                DIRECTORY "${HUXERUI_IOS_APP_SOURCE_DIRECTORY}"
                CALL _huxerui_configure_scheduled_ios_app_cores
        )
    endif ()
endfunction()

function(_huxerui_write_scheduled_library_graphs)
    get_property(HUXERUI_LIBRARY_GRAPH_TARGETS
            DIRECTORY
            PROPERTY HUXERUI_LIBRARY_GRAPH_TARGETS
    )
    foreach (HUXERUI_LIBRARY_GRAPH_TARGET IN LISTS HUXERUI_LIBRARY_GRAPH_TARGETS)
        _huxerui_write_library_graph(${HUXERUI_LIBRARY_GRAPH_TARGET})
    endforeach ()
endfunction()

function(huxerui_add_app target_name)
    cmake_parse_arguments(HUXERUI_APP
            ""
            "RESOURCE_NAMESPACE;RESOURCE_OUTPUT_DIRECTORY;BUNDLE_NAME;BUNDLE_IDENTIFIER"
            "SOURCES;RESOURCES"
            ${ARGN}
    )
    if (HUXERUI_APP_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
                "huxerui_add_app() received unknown arguments: ${HUXERUI_APP_UNPARSED_ARGUMENTS}"
        )
    endif ()

    if (TARGET ${target_name})
        message(FATAL_ERROR
                "huxerui_add_app() target already exists: ${target_name}"
        )
    endif ()
    if (NOT HUXERUI_APP_SOURCES)
        message(FATAL_ERROR
                "huxerui_add_app() requires at least one source"
        )
    endif ()
    set(HUXERUI_APP_INSTALL_COMPONENT "HuxerUIApplication")

    if (HUXERUI_LIBRARY_GRAPH_ONLY)
        if (NOT HUXERUI_LIBRARY_GRAPH_OUTPUT)
            message(FATAL_ERROR
                    "HUXERUI_LIBRARY_GRAPH_ONLY requires HUXERUI_LIBRARY_GRAPH_OUTPUT"
            )
        endif ()
        add_library(${target_name} INTERFACE)
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_LIBRARY_GRAPH_ONLY TRUE
        )
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_APPLICATION_INSTALL_COMPONENT
                "${HUXERUI_APP_INSTALL_COMPONENT}"
        )
        get_filename_component(HUXERUI_APP_LIBRARY_GRAPH_OUTPUT
                "${HUXERUI_LIBRARY_GRAPH_OUTPUT}"
                ABSOLUTE
                BASE_DIR "${CMAKE_BINARY_DIR}"
        )
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_LIBRARY_GRAPH_OUTPUT
                "${HUXERUI_APP_LIBRARY_GRAPH_OUTPUT}"
        )
        get_target_property(HUXERUI_GRAPH_TARGET_SOURCE_DIR ${target_name} SOURCE_DIR)
        set_property(DIRECTORY "${HUXERUI_GRAPH_TARGET_SOURCE_DIR}" APPEND PROPERTY
                HUXERUI_LIBRARY_GRAPH_TARGETS
                "${target_name}"
        )
        get_property(HUXERUI_GRAPH_CALLBACK_SCHEDULED
                DIRECTORY "${HUXERUI_GRAPH_TARGET_SOURCE_DIR}"
                PROPERTY HUXERUI_LIBRARY_GRAPH_CALLBACK_SCHEDULED
        )
        if (NOT HUXERUI_GRAPH_CALLBACK_SCHEDULED)
            set_property(DIRECTORY "${HUXERUI_GRAPH_TARGET_SOURCE_DIR}" PROPERTY
                    HUXERUI_LIBRARY_GRAPH_CALLBACK_SCHEDULED TRUE
            )
            cmake_language(DEFER
                    DIRECTORY "${HUXERUI_GRAPH_TARGET_SOURCE_DIR}"
                    CALL _huxerui_write_scheduled_library_graphs
            )
        endif ()
        _huxerui_register_deprecated_inline_resources(
                "huxerui_add_app"
                ${target_name}
                "${HUXERUI_APP_RESOURCES}"
                "${HUXERUI_APP_RESOURCE_NAMESPACE}"
        )
        return()
    endif ()

    _huxerui_select_framework_target(HUXERUI_APP_FRAMEWORK_TARGET)
    get_target_property(HUXERUI_APP_FRAMEWORK_RESOURCE_PACKAGE
            ${HUXERUI_APP_FRAMEWORK_TARGET}
            HUXERUI_RESOURCE_PACKAGE
    )
    if (NOT HUXERUI_APP_FRAMEWORK_RESOURCE_PACKAGE
            OR HUXERUI_APP_FRAMEWORK_RESOURCE_PACKAGE MATCHES "-NOTFOUND$")
        message(FATAL_ERROR "huxerui_add_app() requires the HuxerUI built-in resource package")
    endif ()

    if (IOS)
        add_library(${target_name} STATIC ${HUXERUI_APP_SOURCES})
        set_target_properties(${target_name} PROPERTIES
                ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
        )
    elseif (ANDROID)
        add_library(${target_name} SHARED ${HUXERUI_APP_SOURCES})
    else ()
        add_executable(${target_name} ${HUXERUI_APP_SOURCES})
    endif ()

    if (WIN32)
        set_target_properties(${target_name} PROPERTIES WIN32_EXECUTABLE TRUE)
        if (MSVC)
            # Preserve CRT initialization and the portable main() entry.
            set_property(TARGET ${target_name} PROPERTY HUXERUI_WINDOWS_CRT_ENTRY mainCRTStartup)
            target_link_options(${target_name} PRIVATE
                    "LINKER:/ENTRY:$<TARGET_PROPERTY:${target_name},HUXERUI_WINDOWS_CRT_ENTRY>"
            )
        endif ()
    endif ()

    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_APPLICATION_INSTALL_COMPONENT
            "${HUXERUI_APP_INSTALL_COMPONENT}"
    )

    _huxerui_configure_common_target(${target_name} ${HUXERUI_APP_FRAMEWORK_TARGET})

    if (NOT HUXERUI_APP_RESOURCE_OUTPUT_DIRECTORY AND ANDROID AND HUXERUI_ANDROID_RESOURCE_OUTPUT_ROOT)
        set(HUXERUI_APP_RESOURCE_OUTPUT_DIRECTORY
                "${HUXERUI_ANDROID_RESOURCE_OUTPUT_ROOT}/${ANDROID_ABI}"
        )
    endif ()
    if (HUXERUI_APP_RESOURCE_OUTPUT_DIRECTORY)
        get_filename_component(HUXERUI_APP_RESOURCE_OUTPUT_DIRECTORY
                "${HUXERUI_APP_RESOURCE_OUTPUT_DIRECTORY}"
                ABSOLUTE
                BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}"
        )
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_RESOURCE_OUTPUT_DIRECTORY
                "${HUXERUI_APP_RESOURCE_OUTPUT_DIRECTORY}"
        )
    endif ()

    if (IOS)
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_RESOURCE_OUTPUT_DIRECTORY
                "${CMAKE_BINARY_DIR}/huxerui-ios/${target_name}/resources"
        )
    endif ()

    if (APPLE AND NOT IOS)
        set_target_properties(${target_name} PROPERTIES MACOSX_BUNDLE TRUE)
        if (HUXERUI_APP_BUNDLE_NAME)
            set_target_properties(${target_name} PROPERTIES
                    MACOSX_BUNDLE_BUNDLE_NAME "${HUXERUI_APP_BUNDLE_NAME}"
            )
        endif ()
        if (HUXERUI_APP_BUNDLE_IDENTIFIER)
            set_target_properties(${target_name} PROPERTIES
                    MACOSX_BUNDLE_GUI_IDENTIFIER "${HUXERUI_APP_BUNDLE_IDENTIFIER}"
            )
        endif ()
    endif ()

    _huxerui_append_resource_package_input(
            ${target_name}
            "${HUXERUI_APP_FRAMEWORK_RESOURCE_PACKAGE}"
    )
    _huxerui_register_deprecated_inline_resources(
            "huxerui_add_app"
            ${target_name}
            "${HUXERUI_APP_RESOURCES}"
            "${HUXERUI_APP_RESOURCE_NAMESPACE}"
    )

    if (IOS)
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_APP_FRAMEWORK_TARGET
                "${HUXERUI_APP_FRAMEWORK_TARGET}"
        )
        _huxerui_schedule_ios_app_core(${target_name})
        return()
    endif ()

    _huxerui_json_escape("${target_name}" HUXERUI_APP_JSON_TARGET)
    _huxerui_json_escape("${HUXERUI_APP_BUNDLE_IDENTIFIER}" HUXERUI_APP_JSON_BUNDLE_IDENTIFIER)
    _huxerui_json_escape("${HUXERUI_APP_BUNDLE_NAME}" HUXERUI_APP_JSON_BUNDLE_NAME)

    set(HUXERUI_APP_INTEGRATION_DIRECTORY
            "${CMAKE_CURRENT_BINARY_DIR}/huxerui-integration/${target_name}"
    )
    set(HUXERUI_APP_INTEGRATION_PLAN
            "${HUXERUI_APP_INTEGRATION_DIRECTORY}/$<CONFIG>/app.json"
    )
    if (ANDROID AND HUXERUI_ANDROID_APP_INTEGRATION_ROOT)
        # Gradle supplies a variant-specific root; each NDK configure owns exactly one ABI and configuration.
        set(HUXERUI_APP_INTEGRATION_DIRECTORY "${HUXERUI_ANDROID_APP_INTEGRATION_ROOT}/${ANDROID_ABI}")
        set(HUXERUI_APP_INTEGRATION_PLAN "${HUXERUI_APP_INTEGRATION_DIRECTORY}/app.json")
    endif ()
    set(HUXERUI_APP_BUNDLE_PATH)
    if (APPLE)
        set(HUXERUI_APP_BUNDLE_PATH "$<TARGET_BUNDLE_DIR:${target_name}>")
    endif ()
    file(MAKE_DIRECTORY "${HUXERUI_APP_INTEGRATION_DIRECTORY}")
    file(GENERATE
            OUTPUT "${HUXERUI_APP_INTEGRATION_PLAN}"
            CONTENT "{\n  \"schema\": 1,\n  \"target\": \"${HUXERUI_APP_JSON_TARGET}\",\n  \"name\": \"${HUXERUI_APP_JSON_BUNDLE_NAME}\",\n  \"version\": \"${PROJECT_VERSION}\",\n  \"artifact\": \"$<TARGET_FILE:${target_name}>\",\n  \"bundle\": \"${HUXERUI_APP_BUNDLE_PATH}\",\n  \"bundleIdentifier\": \"${HUXERUI_APP_JSON_BUNDLE_IDENTIFIER}\",\n  \"installComponent\": \"${HUXERUI_APP_INSTALL_COMPONENT}\"\n}\n"
    )
endfunction()
