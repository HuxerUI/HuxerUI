# Resource registration and deferred compilation/merging (huxerui_add_resources).
# Records source ROOT+NAMESPACE pairs and precompiled PACKAGE directories on targets, then at directory end compiles
# library packages or invokes HuxerUIResourceBuild.cmake (hrc merge) in POST_ORDER for applications, staging desktop
# .resources directories, macOS bundle resources, or Emscripten --preload-file flags.
# Architecture overview: docs/design/cmake-architecture.md

include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HuxerUICodegen.cmake")

function(_huxerui_get_resource_output target_name output_variable)
    get_property(HUXERUI_RESOURCE_OUTPUT_DIRECTORY_SET
            TARGET ${target_name}
            PROPERTY HUXERUI_RESOURCE_OUTPUT_DIRECTORY
            SET
    )
    if (HUXERUI_RESOURCE_OUTPUT_DIRECTORY_SET)
        get_property(HUXERUI_RESOURCE_OUTPUT_DIRECTORY
                TARGET ${target_name}
                PROPERTY HUXERUI_RESOURCE_OUTPUT_DIRECTORY
        )
    else ()
        get_target_property(HUXERUI_RESOURCE_TARGET_BINARY_DIR
                ${target_name}
                BINARY_DIR
        )
        set(HUXERUI_RESOURCE_OUTPUT_DIRECTORY
                "${HUXERUI_RESOURCE_TARGET_BINARY_DIR}/huxerui-resources/${target_name}"
        )
    endif ()
    set(${output_variable} "${HUXERUI_RESOURCE_OUTPUT_DIRECTORY}" PARENT_SCOPE)
endfunction()

function(_huxerui_compile_builtin_resources target_name output_variable)
    set(HUXERUI_BUILTIN_RESOURCE_OUTPUT
            "${PROJECT_BINARY_DIR}/huxerui-builtin-resources"
    )
    set(HUXERUI_BUILTIN_RESOURCE_PACKAGE
            "${HUXERUI_BUILTIN_RESOURCE_OUTPUT}/package"
    )
    set(HUXERUI_BUILTIN_RESOURCE_HEADER
            "${HUXERUI_BUILTIN_RESOURCE_OUTPUT}/include/huxerui_builtin_resources.h"
    )
    set(HUXERUI_BUILTIN_RESOURCE_INDEX
            "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}/huxerui/resources.bin"
    )
    file(GLOB_RECURSE HUXERUI_BUILTIN_RESOURCE_INPUTS
            CONFIGURE_DEPENDS
            LIST_DIRECTORIES FALSE
            "${HUXERUI_PROJECT_DIR}/resources/*"
    )
    set(HUXERUI_BUILTIN_RESOURCE_PLAN
            "${HUXERUI_BUILTIN_RESOURCE_OUTPUT}/resource-plan-$<CONFIG>.txt"
    )
    file(GENERATE
            OUTPUT "${HUXERUI_BUILTIN_RESOURCE_PLAN}"
            CONTENT "inputs=${HUXERUI_BUILTIN_RESOURCE_INPUTS}\n"
    )
    huxerui_resolve_host_tool("hrc" HUXERUI_BUILTIN_RESOURCE_COMPILER_COMMAND)
    add_custom_command(
            OUTPUT
                    "${HUXERUI_BUILTIN_RESOURCE_HEADER}"
                    "${HUXERUI_BUILTIN_RESOURCE_INDEX}"
            COMMAND "${HUXERUI_BUILTIN_RESOURCE_COMPILER_COMMAND}"
                    --root "${HUXERUI_PROJECT_DIR}/resources"
                    --output "${HUXERUI_BUILTIN_RESOURCE_OUTPUT}"
                    --namespace huxerui
                    --header-name huxerui_builtin_resources.h
            DEPENDS
                    ${HUXERUI_BUILTIN_RESOURCE_INPUTS}
                    "${HUXERUI_BUILTIN_RESOURCE_PLAN}"
                    "${HUXERUI_BUILTIN_RESOURCE_COMPILER_COMMAND}"
            COMMENT "Generating HuxerUI built-in resources"
            VERBATIM
    )
    set_source_files_properties(
            "${HUXERUI_BUILTIN_RESOURCE_HEADER}"
            PROPERTIES
                    GENERATED TRUE
                    HEADER_FILE_ONLY TRUE
    )
    target_sources(${target_name} PRIVATE
            "${HUXERUI_BUILTIN_RESOURCE_HEADER}"
    )
    target_include_directories(${target_name} PRIVATE
            "${HUXERUI_BUILTIN_RESOURCE_OUTPUT}/include"
    )
    if (NOT TARGET huxerui_builtin_resources)
        add_custom_target(huxerui_builtin_resources
                DEPENDS
                        "${HUXERUI_BUILTIN_RESOURCE_HEADER}"
                        "${HUXERUI_BUILTIN_RESOURCE_INDEX}"
        )
    endif ()
    add_dependencies(${target_name} huxerui_builtin_resources)
    set(${output_variable} "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}" PARENT_SCOPE)
endfunction()

function(_huxerui_configure_resources target_name)
    get_property(HUXERUI_RESOURCE_GRAPH_ONLY
            TARGET ${target_name}
            PROPERTY HUXERUI_LIBRARY_GRAPH_ONLY
    )
    if (HUXERUI_RESOURCE_GRAPH_ONLY)
        return()
    endif ()

    get_property(HUXERUI_RESOURCE_PACKAGE_INPUTS
            TARGET ${target_name}
            PROPERTY HUXERUI_RESOURCE_PACKAGE_INPUTS
    )
    get_property(HUXERUI_RESOURCE_ROOTS
            TARGET ${target_name}
            PROPERTY HUXERUI_RESOURCE_ROOTS
    )
    get_property(HUXERUI_RESOURCE_NAMESPACES
            TARGET ${target_name}
            PROPERTY HUXERUI_RESOURCE_NAMESPACES
    )
    get_property(HUXERUI_RESOURCE_IS_LIBRARY
            TARGET ${target_name}
            PROPERTY HUXERUI_LIBRARY
    )

    set(HUXERUI_RESOURCE_LIBRARY_TARGETS)
    # Makefile generators resolve add_custom_command OUTPUT dependencies only within the defining directory, while
    # _huxerui_append_resource_package_input records a path rather than a target. Attach the in-tree built-in resource
    # target explicitly so parallel cross-directory builds generate it before consumer resource merging runs.
    if (NOT HUXERUI_RESOURCE_IS_LIBRARY AND TARGET huxerui_builtin_resources)
        list(APPEND HUXERUI_RESOURCE_LIBRARY_TARGETS huxerui_builtin_resources)
    endif ()
    if (NOT HUXERUI_RESOURCE_IS_LIBRARY AND COMMAND _huxerui_collect_library_dependencies)
        set(HUXERUI_TRANSITIVE_LIBRARIES "")
        set(HUXERUI_TRANSITIVE_REQUESTED "")
        _huxerui_collect_library_dependencies("${target_name}" ""
                HUXERUI_TRANSITIVE_LIBRARIES HUXERUI_TRANSITIVE_REQUESTED
                POST_ORDER
        )
        foreach (library IN LISTS HUXERUI_TRANSITIVE_LIBRARIES)
            get_property(package TARGET ${library} PROPERTY HUXERUI_RESOURCE_PACKAGE)
            if (package)
                list(APPEND HUXERUI_RESOURCE_PACKAGE_INPUTS "${package}")
                get_property(library_resource_target TARGET ${library} PROPERTY HUXERUI_RESOURCE_TARGET)
                if (library_resource_target AND TARGET ${library_resource_target})
                    list(APPEND HUXERUI_RESOURCE_LIBRARY_TARGETS "${library_resource_target}")
                endif ()
            endif ()
        endforeach ()
    endif ()

    if (NOT HUXERUI_RESOURCE_PACKAGE_INPUTS AND NOT HUXERUI_RESOURCE_ROOTS)
        return()
    endif ()

    # A prebuilt IMPORTED library with a single precompiled PACKAGE needs no intermediate hrc target; consumers merge
    # its huxerui/resources.bin directly in their flat resource pass.
    get_target_property(HUXERUI_RESOURCE_TARGET_IS_IMPORTED ${target_name} IMPORTED)
    list(LENGTH HUXERUI_RESOURCE_PACKAGE_INPUTS HUXERUI_RESOURCE_PACKAGE_INPUT_COUNT)
    if (HUXERUI_RESOURCE_IS_LIBRARY
            AND HUXERUI_RESOURCE_TARGET_IS_IMPORTED
            AND NOT HUXERUI_RESOURCE_ROOTS
            AND HUXERUI_RESOURCE_PACKAGE_INPUT_COUNT EQUAL 1)
        list(GET HUXERUI_RESOURCE_PACKAGE_INPUTS 0 HUXERUI_SINGLE_RESOURCE_PACKAGE)
        set_property(TARGET ${target_name} PROPERTY
                HUXERUI_RESOURCE_PACKAGE "${HUXERUI_SINGLE_RESOURCE_PACKAGE}"
        )
        return()
    endif ()

    set(HUXERUI_RESOURCE_PACKAGE_INDEXES)
    foreach (HUXERUI_RESOURCE_PACKAGE IN LISTS HUXERUI_RESOURCE_PACKAGE_INPUTS)
        list(APPEND HUXERUI_RESOURCE_PACKAGE_INDEXES
                "${HUXERUI_RESOURCE_PACKAGE}/huxerui/resources.bin"
        )
    endforeach ()

    set(HUXERUI_RESOURCE_INPUTS)
    foreach (HUXERUI_RESOURCE_ROOT IN LISTS HUXERUI_RESOURCE_ROOTS)
        file(GLOB_RECURSE HUXERUI_RESOURCE_ROOT_INPUTS
                CONFIGURE_DEPENDS
                LIST_DIRECTORIES FALSE
                "${HUXERUI_RESOURCE_ROOT}/*"
        )
        list(APPEND HUXERUI_RESOURCE_INPUTS ${HUXERUI_RESOURCE_ROOT_INPUTS})
    endforeach ()
    list(SORT HUXERUI_RESOURCE_INPUTS)

    _huxerui_get_resource_output(${target_name} HUXERUI_RESOURCE_OUTPUT)
    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_RESOURCE_PACKAGE "${HUXERUI_RESOURCE_OUTPUT}/package"
    )
    set(HUXERUI_RESOURCE_INDEX
            "${HUXERUI_RESOURCE_OUTPUT}/package/huxerui/resources.bin"
    )
    set(HUXERUI_RESOURCE_PLAN
            "${HUXERUI_RESOURCE_OUTPUT}/resource-plan-$<CONFIG>.txt"
    )
    set(HUXERUI_RESOURCE_DRIVER
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HuxerUIResourceBuild.cmake"
    )
    string(CONCAT HUXERUI_RESOURCE_PLAN_CONTENT
            "package_inputs=${HUXERUI_RESOURCE_PACKAGE_INPUTS}\n"
            "roots=${HUXERUI_RESOURCE_ROOTS}\n"
            "namespaces=${HUXERUI_RESOURCE_NAMESPACES}\n"
            "inputs=${HUXERUI_RESOURCE_INPUTS}\n"
    )
    file(GENERATE
            OUTPUT "${HUXERUI_RESOURCE_PLAN}"
            CONTENT "${HUXERUI_RESOURCE_PLAN_CONTENT}"
    )
    huxerui_resolve_host_tool("hrc" HUXERUI_RESOURCE_COMPILER_COMMAND)
    add_custom_command(
            OUTPUT "${HUXERUI_RESOURCE_INDEX}"
            COMMAND ${CMAKE_COMMAND}
                    "-DHUXERUI_HRC=${HUXERUI_RESOURCE_COMPILER_COMMAND}"
                    "-DHUXERUI_RESOURCE_PACKAGE_INPUTS=${HUXERUI_RESOURCE_PACKAGE_INPUTS}"
                    "-DHUXERUI_RESOURCE_ROOTS=${HUXERUI_RESOURCE_ROOTS}"
                    "-DHUXERUI_RESOURCE_NAMESPACES=${HUXERUI_RESOURCE_NAMESPACES}"
                    "-DHUXERUI_RESOURCE_OUTPUT=${HUXERUI_RESOURCE_OUTPUT}"
                    -P "${HUXERUI_RESOURCE_DRIVER}"
            DEPENDS
                    ${HUXERUI_RESOURCE_PACKAGE_INDEXES}
                    ${HUXERUI_RESOURCE_LIBRARY_TARGETS}
                    ${HUXERUI_RESOURCE_INPUTS}
                    "${HUXERUI_RESOURCE_PLAN}"
                    "${HUXERUI_RESOURCE_COMPILER_COMMAND}"
                    "${HUXERUI_RESOURCE_DRIVER}"
            COMMENT "Generating HuxerUI resources for ${target_name}"
            VERBATIM
    )
    set(HUXERUI_RESOURCE_BUILD_TARGET "${target_name}_huxerui_resources")
    add_custom_target(${HUXERUI_RESOURCE_BUILD_TARGET}
            DEPENDS "${HUXERUI_RESOURCE_INDEX}"
    )
    if (HUXERUI_RESOURCE_LIBRARY_TARGETS)
        add_dependencies(${HUXERUI_RESOURCE_BUILD_TARGET}
                ${HUXERUI_RESOURCE_LIBRARY_TARGETS}
        )
    endif ()
    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_RESOURCE_TARGET
            "${HUXERUI_RESOURCE_BUILD_TARGET}"
    )
    # IMPORTED targets cannot receive PRIVATE include directories or generated source attachments.
    if (HUXERUI_RESOURCE_TARGET_IS_IMPORTED)
        return()
    endif ()
    target_include_directories(${target_name} PRIVATE
            "${HUXERUI_RESOURCE_OUTPUT}/include"
    )

    set(HUXERUI_RESOURCE_TARGET_OUTPUT "${HUXERUI_RESOURCE_INDEX}")
    set(HUXERUI_RESOURCE_STAGE_DIRECTORY)
    get_target_property(HUXERUI_RESOURCE_TARGET_TYPE ${target_name} TYPE)
    # Only executable/bundle consumers stage desktop .resources or preload Web assets; libraries export packages only.
    if (NOT HUXERUI_RESOURCE_IS_LIBRARY)
        if (EMSCRIPTEN)
            target_link_options(${target_name} PRIVATE
                    "$<$<NOT:$<BOOL:$<TARGET_PROPERTY:_HUXERUI_WEB_TEST>>>:SHELL:--preload-file \"${HUXERUI_RESOURCE_OUTPUT}/package@/\">"
            )
            set_property(TARGET ${target_name} APPEND PROPERTY LINK_DEPENDS
                    "${HUXERUI_RESOURCE_INDEX}"
            )
        elseif (APPLE AND NOT IOS)
            get_target_property(HUXERUI_RESOURCE_TARGET_IS_BUNDLE
                    ${target_name}
                    MACOSX_BUNDLE
            )
            if (HUXERUI_RESOURCE_TARGET_IS_BUNDLE)
                set(HUXERUI_RESOURCE_STAGE_DIRECTORY
                        "$<TARGET_BUNDLE_DIR:${target_name}>/Contents/Resources/HuxerUI"
                )
            endif ()
        elseif ((WIN32 OR (UNIX AND NOT APPLE)) AND HUXERUI_RESOURCE_TARGET_TYPE STREQUAL "EXECUTABLE")
            set(HUXERUI_RESOURCE_STAGE_DIRECTORY
                    "$<TARGET_FILE_DIR:${target_name}>/$<TARGET_FILE_BASE_NAME:${target_name}>.resources"
            )
        endif ()
    endif ()

    if (HUXERUI_RESOURCE_STAGE_DIRECTORY)
        set(HUXERUI_RESOURCE_STAGE_STAMP
                "${HUXERUI_RESOURCE_OUTPUT}/stage-$<CONFIG>.stamp"
        )
        add_custom_command(
                OUTPUT "${HUXERUI_RESOURCE_STAGE_STAMP}"
                COMMAND ${CMAKE_COMMAND} -E rm -f
                        "${HUXERUI_RESOURCE_STAGE_STAMP}"
                COMMAND ${CMAKE_COMMAND} -E remove_directory
                        "${HUXERUI_RESOURCE_STAGE_DIRECTORY}"
                COMMAND ${CMAKE_COMMAND} -E make_directory
                        "${HUXERUI_RESOURCE_STAGE_DIRECTORY}"
                COMMAND ${CMAKE_COMMAND} -E copy_directory
                        "${HUXERUI_RESOURCE_OUTPUT}/package"
                        "${HUXERUI_RESOURCE_STAGE_DIRECTORY}"
                COMMAND ${CMAKE_COMMAND} -E touch
                        "${HUXERUI_RESOURCE_STAGE_STAMP}"
                DEPENDS "${HUXERUI_RESOURCE_INDEX}"
                COMMENT "Staging HuxerUI resources for ${target_name}"
                VERBATIM
        )
        set(HUXERUI_RESOURCE_TARGET_OUTPUT
                "${HUXERUI_RESOURCE_STAGE_STAMP}"
        )
    endif ()

    set_source_files_properties(
            "${HUXERUI_RESOURCE_TARGET_OUTPUT}"
            PROPERTIES
                    GENERATED TRUE
                    HEADER_FILE_ONLY TRUE
    )
    target_sources(${target_name} PRIVATE
            "${HUXERUI_RESOURCE_TARGET_OUTPUT}"
    )
    add_dependencies(${target_name} ${HUXERUI_RESOURCE_BUILD_TARGET})
endfunction()

function(_huxerui_configure_scheduled_resources)
    get_property(HUXERUI_RESOURCE_TARGETS
            DIRECTORY
            PROPERTY HUXERUI_RESOURCE_TARGETS
    )
    # Configure libraries before consumers in the same directory so library resource packages and targets exist first.
    foreach (HUXERUI_RESOURCE_TARGET IN LISTS HUXERUI_RESOURCE_TARGETS)
        get_property(is_library TARGET ${HUXERUI_RESOURCE_TARGET} PROPERTY HUXERUI_LIBRARY)
        if (is_library)
            _huxerui_configure_resources(${HUXERUI_RESOURCE_TARGET})
        endif ()
    endforeach ()
    foreach (HUXERUI_RESOURCE_TARGET IN LISTS HUXERUI_RESOURCE_TARGETS)
        get_property(is_library TARGET ${HUXERUI_RESOURCE_TARGET} PROPERTY HUXERUI_LIBRARY)
        if (NOT is_library)
            _huxerui_configure_resources(${HUXERUI_RESOURCE_TARGET})
        endif ()
    endforeach ()
endfunction()

function(_huxerui_schedule_resources target_name)
    get_property(HUXERUI_RESOURCES_ALREADY_SCHEDULED
            TARGET ${target_name}
            PROPERTY HUXERUI_RESOURCES_SCHEDULED
    )
    if (HUXERUI_RESOURCES_ALREADY_SCHEDULED)
        return()
    endif ()

    get_target_property(HUXERUI_RESOURCE_TARGET_SOURCE_DIR ${target_name} SOURCE_DIR)
    get_target_property(HUXERUI_RESOURCE_TARGET_BINARY_DIR ${target_name} BINARY_DIR)
    set(HUXERUI_RESOURCE_SCHEDULE_DIR "${HUXERUI_RESOURCE_TARGET_SOURCE_DIR}")
    if (NOT HUXERUI_RESOURCE_TARGET_BINARY_DIR STREQUAL CMAKE_CURRENT_BINARY_DIR)
        set(HUXERUI_CURRENT_BIN_PATH "${CMAKE_CURRENT_BINARY_DIR}")
        cmake_path(IS_PREFIX HUXERUI_CURRENT_BIN_PATH
                "${HUXERUI_RESOURCE_TARGET_BINARY_DIR}"
                NORMALIZE
                HUXERUI_TARGET_IN_CHILD_DIRECTORY
        )
        if (HUXERUI_TARGET_IN_CHILD_DIRECTORY)
            # A finished child subdirectory cannot accept new DEFER calls; schedule on the active parent directory.
            set(HUXERUI_RESOURCE_SCHEDULE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        endif ()
    endif ()
    set_property(TARGET ${target_name} PROPERTY HUXERUI_RESOURCES_SCHEDULED TRUE)
    set_property(DIRECTORY "${HUXERUI_RESOURCE_SCHEDULE_DIR}" APPEND PROPERTY
            HUXERUI_RESOURCE_TARGETS
            "${target_name}"
    )

    get_property(HUXERUI_RESOURCE_CALLBACK_SCHEDULED
            DIRECTORY "${HUXERUI_RESOURCE_SCHEDULE_DIR}"
            PROPERTY HUXERUI_RESOURCE_CALLBACK_SCHEDULED
    )
    if (NOT HUXERUI_RESOURCE_CALLBACK_SCHEDULED)
        set_property(DIRECTORY "${HUXERUI_RESOURCE_SCHEDULE_DIR}" PROPERTY
                HUXERUI_RESOURCE_CALLBACK_SCHEDULED TRUE
        )
        cmake_language(DEFER
                DIRECTORY "${HUXERUI_RESOURCE_SCHEDULE_DIR}"
                CALL _huxerui_configure_scheduled_resources
        )
    endif ()
endfunction()

function(_huxerui_append_resource_package_input target_name resource_package)
    if (NOT TARGET ${target_name})
        message(FATAL_ERROR "HuxerUI resource package target does not exist: ${target_name}")
    endif ()
    if (NOT resource_package)
        message(FATAL_ERROR "HuxerUI resource package input must not be empty")
    endif ()
    set_property(TARGET ${target_name} APPEND PROPERTY
            HUXERUI_RESOURCE_PACKAGE_INPUTS
            "${resource_package}"
    )
    _huxerui_get_resource_output(${target_name} HUXERUI_RESOURCE_OUTPUT)
    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_RESOURCE_PACKAGE
            "${HUXERUI_RESOURCE_OUTPUT}/package"
    )
    _huxerui_schedule_resources(${target_name})
endfunction()

function(huxerui_add_resources target_name)
    if (NOT TARGET ${target_name})
        message(FATAL_ERROR
                "huxerui_add_resources() target does not exist: ${target_name}"
        )
    endif ()

    cmake_parse_arguments(HUXERUI_RESOURCES
            ""
            "PACKAGE;ROOT;NAMESPACE"
            ""
            ${ARGN}
    )
    if (HUXERUI_RESOURCES_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
                "huxerui_add_resources() received unknown arguments: ${HUXERUI_RESOURCES_UNPARSED_ARGUMENTS}"
        )
    endif ()
    if (DEFINED HUXERUI_RESOURCES_PACKAGE)
        if (DEFINED HUXERUI_RESOURCES_ROOT OR DEFINED HUXERUI_RESOURCES_NAMESPACE)
            message(FATAL_ERROR
                    "huxerui_add_resources() PACKAGE cannot be combined with ROOT or NAMESPACE"
            )
        endif ()
        if (NOT HUXERUI_RESOURCES_PACKAGE)
            message(FATAL_ERROR
                    "huxerui_add_resources() PACKAGE must not be empty"
            )
        endif ()
        get_property(HUXERUI_RESOURCE_GRAPH_ONLY_TARGET
                TARGET ${target_name}
                PROPERTY HUXERUI_LIBRARY_GRAPH_ONLY
        )
        if (HUXERUI_LIBRARY_GRAPH_ONLY OR HUXERUI_RESOURCE_GRAPH_ONLY_TARGET)
            return()
        endif ()
        get_filename_component(
                HUXERUI_RESOURCE_PACKAGE_CANDIDATE
                "${HUXERUI_RESOURCES_PACKAGE}"
                ABSOLUTE
                BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
        )
        if (NOT IS_DIRECTORY "${HUXERUI_RESOURCE_PACKAGE_CANDIDATE}"
                OR NOT EXISTS "${HUXERUI_RESOURCE_PACKAGE_CANDIDATE}/huxerui/resources.bin")
            message(FATAL_ERROR
                    "huxerui_add_resources() PACKAGE does not contain huxerui/resources.bin: ${HUXERUI_RESOURCE_PACKAGE_CANDIDATE}"
            )
        endif ()
        file(REAL_PATH
                "${HUXERUI_RESOURCE_PACKAGE_CANDIDATE}"
                HUXERUI_RESOURCE_PACKAGE_DIR
        )
        _huxerui_append_resource_package_input(${target_name} "${HUXERUI_RESOURCE_PACKAGE_DIR}")
        return()
    endif ()
    if (NOT HUXERUI_RESOURCES_ROOT OR NOT HUXERUI_RESOURCES_NAMESPACE)
        message(FATAL_ERROR
                "huxerui_add_resources() requires ROOT and NAMESPACE, or PACKAGE"
        )
    endif ()
    if (NOT HUXERUI_RESOURCES_NAMESPACE MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
        message(FATAL_ERROR
                "huxerui_add_resources() NAMESPACE must be a C++ identifier"
        )
    endif ()

    get_property(HUXERUI_RESOURCE_GRAPH_ONLY
            TARGET ${target_name}
            PROPERTY HUXERUI_LIBRARY_GRAPH_ONLY
    )
    if (HUXERUI_RESOURCE_GRAPH_ONLY)
        return()
    endif ()

    file(REAL_PATH
            "${HUXERUI_RESOURCES_ROOT}"
            HUXERUI_RESOURCE_ROOT
            BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    if (NOT IS_DIRECTORY "${HUXERUI_RESOURCE_ROOT}")
        message(FATAL_ERROR
                "huxerui_add_resources() ROOT is not a directory: ${HUXERUI_RESOURCE_ROOT}"
        )
    endif ()

    get_property(HUXERUI_RESOURCE_ROOTS
            TARGET ${target_name}
            PROPERTY HUXERUI_RESOURCE_ROOTS
    )
    foreach (HUXERUI_EXISTING_RESOURCE_ROOT IN LISTS HUXERUI_RESOURCE_ROOTS)
        set(HUXERUI_EXISTING_RESOURCE_ROOT_PATH
                "${HUXERUI_EXISTING_RESOURCE_ROOT}"
        )
        cmake_path(IS_PREFIX
                HUXERUI_EXISTING_RESOURCE_ROOT_PATH
                "${HUXERUI_RESOURCE_ROOT}"
                NORMALIZE
                HUXERUI_EXISTING_RESOURCE_ROOT_IS_PREFIX
        )
        set(HUXERUI_RESOURCE_ROOT_PATH "${HUXERUI_RESOURCE_ROOT}")
        cmake_path(IS_PREFIX
                HUXERUI_RESOURCE_ROOT_PATH
                "${HUXERUI_EXISTING_RESOURCE_ROOT}"
                NORMALIZE
                HUXERUI_RESOURCE_ROOT_IS_PREFIX
        )
        if (HUXERUI_EXISTING_RESOURCE_ROOT_IS_PREFIX
                OR HUXERUI_RESOURCE_ROOT_IS_PREFIX)
            message(FATAL_ERROR
                    "huxerui_add_resources() ROOT overlaps a root already registered for ${target_name}: ${HUXERUI_RESOURCE_ROOT}"
            )
        endif ()
    endforeach ()

    set_property(TARGET ${target_name} APPEND PROPERTY
            HUXERUI_RESOURCE_ROOTS
            "${HUXERUI_RESOURCE_ROOT}"
    )
    set_property(TARGET ${target_name} APPEND PROPERTY
            HUXERUI_RESOURCE_NAMESPACES
            "${HUXERUI_RESOURCES_NAMESPACE}"
    )
    _huxerui_get_resource_output(${target_name} HUXERUI_RESOURCE_OUTPUT)
    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_RESOURCE_PACKAGE
            "${HUXERUI_RESOURCE_OUTPUT}/package"
    )
    _huxerui_schedule_resources(${target_name})
endfunction()

function(_huxerui_register_deprecated_inline_resources caller target_name resource_roots resource_namespace)
    if (NOT resource_roots AND NOT resource_namespace)
        return()
    endif ()
    if (resource_roots AND NOT resource_namespace)
        message(FATAL_ERROR
                "${caller}() requires RESOURCE_NAMESPACE when RESOURCES is present"
        )
    endif ()
    if (resource_namespace AND NOT resource_roots)
        message(FATAL_ERROR
                "${caller}() RESOURCE_NAMESPACE requires RESOURCES"
        )
    endif ()
    list(LENGTH resource_roots resource_root_count)
    if (resource_root_count GREATER 1)
        message(FATAL_ERROR
                "${caller}() currently accepts one resource root"
        )
    endif ()
    message(DEPRECATION
            "${caller}() RESOURCES and RESOURCE_NAMESPACE are deprecated; "
            "call huxerui_add_resources(${target_name} ROOT ... NAMESPACE ...) instead"
    )
    list(GET resource_roots 0 resource_root)
    huxerui_add_resources(${target_name}
            ROOT "${resource_root}"
            NAMESPACE "${resource_namespace}"
    )
endfunction()
