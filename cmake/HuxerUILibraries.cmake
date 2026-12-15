include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HuxerUIResources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HuxerUIOptimization.cmake")

function(_huxerui_configure_library_graph_framework)
    if (TARGET huxerui_library_graph_framework)
        return()
    endif ()
    add_library(huxerui_library_graph_framework INTERFACE)
    add_library(HuxerUI::huxerui ALIAS huxerui_library_graph_framework)
    add_library(HuxerUI::huxerui_static ALIAS huxerui_library_graph_framework)
endfunction()

function(_huxerui_select_framework_target output_variable)
    if (TARGET HuxerUI::huxerui_static)
        set(HUXERUI_FRAMEWORK_TARGET HuxerUI::huxerui_static)
    elseif (ANDROID)
        message(FATAL_ERROR "HuxerUI Android integration requires the static component")
    elseif (TARGET HuxerUI::huxerui)
        set(HUXERUI_FRAMEWORK_TARGET HuxerUI::huxerui)
    else ()
        message(FATAL_ERROR "HuxerUI framework target is unavailable")
    endif ()
    set(${output_variable} "${HUXERUI_FRAMEWORK_TARGET}" PARENT_SCOPE)
endfunction()

function(_huxerui_resolve_library_target requested_target output_variable)
    if (NOT TARGET ${requested_target})
        message(FATAL_ERROR
                "HuxerUI library target does not exist: ${requested_target}"
        )
    endif ()

    get_target_property(HUXERUI_LIBRARY_ALIASED_TARGET
            ${requested_target}
            ALIASED_TARGET
    )
    if (HUXERUI_LIBRARY_ALIASED_TARGET)
        set(HUXERUI_LIBRARY_TARGET "${HUXERUI_LIBRARY_ALIASED_TARGET}")
    else ()
        set(HUXERUI_LIBRARY_TARGET "${requested_target}")
    endif ()
    set(${output_variable} "${HUXERUI_LIBRARY_TARGET}" PARENT_SCOPE)
endfunction()

function(_huxerui_json_escape input output)
    string(REPLACE "\\" "\\\\" value "${input}")
    string(REPLACE "\"" "\\\"" value "${value}")
    string(REPLACE "\n" "\\n" value "${value}")
    string(REPLACE "\r" "\\r" value "${value}")
    string(REPLACE "\t" "\\t" value "${value}")
    set(${output} "${value}" PARENT_SCOPE)
endfunction()

function(_huxerui_configure_common_target target_name framework_target)
    target_compile_features(${target_name} PRIVATE cxx_std_20)
    set_target_properties(${target_name} PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(${target_name} PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
    if (WIN32 AND MSVC AND HUXERUI_SDK_STATIC_CRT AND NOT CMAKE_MSVC_RUNTIME_LIBRARY)
        # Match the Win7 SDK's static CRT unless the caller explicitly configures CMAKE_MSVC_RUNTIME_LIBRARY or the target.
        get_target_property(_huxerui_target_runtime ${target_name} MSVC_RUNTIME_LIBRARY)
        if (NOT _huxerui_target_runtime OR _huxerui_target_runtime MATCHES "-NOTFOUND$")
            set_target_properties(${target_name} PROPERTIES
                    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
            )
        endif ()
    endif ()
    _huxerui_configure_optimization(${target_name})
    target_link_libraries(${target_name} PRIVATE ${framework_target})
    huxerui_enable_codegen(${target_name})
endfunction()

function(_huxerui_collect_direct_link_targets target_name resolved_variable requested_variable)
    get_property(explicit_libraries TARGET ${target_name} PROPERTY HUXERUI_LIBRARIES)
    get_property(explicit_requested TARGET ${target_name} PROPERTY HUXERUI_REQUESTED_LIBRARY_TARGETS)
    list(LENGTH explicit_libraries explicit_count)
    list(LENGTH explicit_requested requested_count)
    if (NOT explicit_count EQUAL requested_count)
        message(FATAL_ERROR
                "HuxerUI library graph target identity is inconsistent for ${target_name}"
        )
    endif ()

    set(resolved_edges ${explicit_libraries})
    set(requested_edges ${explicit_requested})

    get_target_property(target_type ${target_name} TYPE)
    set(native_links)
    if (NOT target_type STREQUAL "INTERFACE_LIBRARY")
        get_property(link_libs TARGET ${target_name} PROPERTY LINK_LIBRARIES)
        if (link_libs)
            list(APPEND native_links ${link_libs})
        endif ()
    endif ()
    get_property(interface_link_libs TARGET ${target_name} PROPERTY INTERFACE_LINK_LIBRARIES)
    if (interface_link_libs)
        list(APPEND native_links ${interface_link_libs})
    endif ()

    foreach (raw_entry IN LISTS native_links)
        set(entry "${raw_entry}")
        if (entry MATCHES "^\\$<LINK_ONLY:([^<>]+)>$")
            set(entry "${CMAKE_MATCH_1}")
        endif ()
        if (NOT entry OR entry MATCHES "^\\$<" OR entry MATCHES "^::@"
                OR entry STREQUAL "debug" OR entry STREQUAL "optimized" OR entry STREQUAL "general")
            continue()
        endif ()
        if (NOT TARGET "${entry}")
            continue()
        endif ()
        _huxerui_resolve_library_target("${entry}" resolved_entry)
        if (resolved_entry STREQUAL target_name OR resolved_entry IN_LIST resolved_edges)
            continue()
        endif ()
        list(APPEND resolved_edges "${resolved_entry}")
        list(APPEND requested_edges "${entry}")
    endforeach ()

    set(${resolved_variable} "${resolved_edges}" PARENT_SCOPE)
    set(${requested_variable} "${requested_edges}" PARENT_SCOPE)
endfunction()

function(_huxerui_collect_library_dependencies target_name dependency_path libraries_variable requested_targets_variable)
    set(traversal_order "PRE_ORDER")
    if (ARGC GREATER 4 AND "${ARGV4}" STREQUAL "POST_ORDER")
        set(traversal_order "POST_ORDER")
    endif ()

    _huxerui_collect_direct_link_targets("${target_name}" libraries requested_targets)

    list(APPEND dependency_path "${target_name}")
    foreach (library requested_target IN ZIP_LISTS libraries requested_targets)
        get_property(is_huxerui_library TARGET ${library} PROPERTY HUXERUI_LIBRARY)
        get_property(is_imported TARGET ${library} PROPERTY IMPORTED)
        if (is_imported AND NOT is_huxerui_library)
            continue()
        endif ()
        if (library IN_LIST dependency_path)
            if (is_huxerui_library)
                list(JOIN dependency_path " -> " cycle)
                message(FATAL_ERROR "HuxerUI library dependency cycle: ${cycle} -> ${library}")
            endif ()
            continue()
        endif ()
        if (library IN_LIST ${libraries_variable})
            continue()
        endif ()
        if (is_huxerui_library AND traversal_order STREQUAL "PRE_ORDER")
            list(APPEND ${libraries_variable} "${library}")
            list(APPEND ${requested_targets_variable} "${requested_target}")
        endif ()
        _huxerui_collect_library_dependencies("${library}" "${dependency_path}"
                "${libraries_variable}" "${requested_targets_variable}"
                "${traversal_order}"
        )
        if (is_huxerui_library AND traversal_order STREQUAL "POST_ORDER")
            if (NOT library IN_LIST ${libraries_variable})
                list(APPEND ${libraries_variable} "${library}")
                list(APPEND ${requested_targets_variable} "${requested_target}")
            endif ()
        endif ()
    endforeach ()
    set(${libraries_variable} "${${libraries_variable}}" PARENT_SCOPE)
    set(${requested_targets_variable} "${${requested_targets_variable}}" PARENT_SCOPE)
endfunction()

function(_huxerui_write_library_graph target_name)
    get_property(output_file TARGET ${target_name} PROPERTY HUXERUI_LIBRARY_GRAPH_OUTPUT)
    set(HUXERUI_GRAPH_LIBRARIES "")
    set(HUXERUI_GRAPH_REQUESTED_TARGETS "")
    _huxerui_collect_library_dependencies("${target_name}" ""
            HUXERUI_GRAPH_LIBRARIES HUXERUI_GRAPH_REQUESTED_TARGETS
    )
    set(HUXERUI_GRAPH_ENTRIES)
    foreach (HUXERUI_GRAPH_LIBRARY HUXERUI_GRAPH_REQUESTED_TARGET
            IN ZIP_LISTS HUXERUI_GRAPH_LIBRARIES HUXERUI_GRAPH_REQUESTED_TARGETS)
        get_property(HUXERUI_GRAPH_SOURCE_ROOT_SET
                TARGET ${HUXERUI_GRAPH_LIBRARY}
                PROPERTY HUXERUI_LIBRARY_SOURCE_ROOT
                SET
        )
        if (NOT HUXERUI_GRAPH_SOURCE_ROOT_SET)
            continue()
        endif ()
        get_property(HUXERUI_GRAPH_SOURCE_ROOT
                TARGET ${HUXERUI_GRAPH_LIBRARY}
                PROPERTY HUXERUI_LIBRARY_SOURCE_ROOT
        )
        _huxerui_json_escape(
                "${HUXERUI_GRAPH_REQUESTED_TARGET}"
                HUXERUI_GRAPH_JSON_TARGET
        )
        _huxerui_json_escape(
                "${HUXERUI_GRAPH_SOURCE_ROOT}"
                HUXERUI_GRAPH_JSON_SOURCE_ROOT
        )
        if (HUXERUI_GRAPH_ENTRIES)
            string(APPEND HUXERUI_GRAPH_ENTRIES ",\n")
        endif ()
        string(APPEND HUXERUI_GRAPH_ENTRIES
                "    {\"target\": \"${HUXERUI_GRAPH_JSON_TARGET}\", \"sourceRoot\": \"${HUXERUI_GRAPH_JSON_SOURCE_ROOT}\"}"
        )
    endforeach ()

    get_filename_component(HUXERUI_GRAPH_DIRECTORY
            "${output_file}"
            DIRECTORY
    )
    file(MAKE_DIRECTORY "${HUXERUI_GRAPH_DIRECTORY}")
    set(HUXERUI_GRAPH_CONTENT "{\n  \"schema\": 1,\n  \"libraries\": [\n${HUXERUI_GRAPH_ENTRIES}\n  ]\n}\n")
    file(CONFIGURE OUTPUT "${output_file}"
            CONTENT "@HUXERUI_GRAPH_CONTENT@"
            @ONLY
    )
endfunction()

function(huxerui_configure_library target_name)
    if (NOT TARGET ${target_name})
        message(FATAL_ERROR
                "huxerui_configure_library() target does not exist: ${target_name}"
        )
    endif ()
    if (ARGC GREATER 1)
        message(FATAL_ERROR
                "huxerui_configure_library() received unknown arguments: ${ARGN}"
        )
    endif ()

    get_target_property(HUXERUI_LIBRARY_TARGET_TYPE ${target_name} TYPE)
    if (NOT HUXERUI_LIBRARY_GRAPH_ONLY
            AND (HUXERUI_LIBRARY_TARGET_TYPE STREQUAL "EXECUTABLE"
            OR HUXERUI_LIBRARY_TARGET_TYPE STREQUAL "UTILITY"
            OR HUXERUI_LIBRARY_TARGET_TYPE STREQUAL "INTERFACE_LIBRARY"))
        message(FATAL_ERROR
                "huxerui_configure_library() requires a compiled library target: ${target_name}"
        )
    endif ()

    get_target_property(HUXERUI_LIBRARY_TARGET_SOURCE_DIR ${target_name} SOURCE_DIR)
    file(REAL_PATH
            "${HUXERUI_LIBRARY_TARGET_SOURCE_DIR}"
            HUXERUI_LIBRARY_SOURCE_ROOT
    )
    set_property(TARGET ${target_name} PROPERTY HUXERUI_LIBRARY TRUE)
    set_property(TARGET ${target_name} PROPERTY
            HUXERUI_LIBRARY_SOURCE_ROOT
            "${HUXERUI_LIBRARY_SOURCE_ROOT}"
    )
    set_property(TARGET ${target_name} APPEND PROPERTY EXPORT_PROPERTIES
            HUXERUI_LIBRARY
    )
    if (HUXERUI_LIBRARY_GRAPH_ONLY)
        set_property(TARGET ${target_name} PROPERTY HUXERUI_LIBRARY_GRAPH_ONLY TRUE)
        return()
    endif ()

    set_target_properties(${target_name} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    _huxerui_select_framework_target(HUXERUI_LIBRARY_FRAMEWORK_TARGET)
    _huxerui_configure_common_target(${target_name} ${HUXERUI_LIBRARY_FRAMEWORK_TARGET})
endfunction()

function(huxerui_add_library target_name)
    cmake_parse_arguments(HUXERUI_LIBRARY
            ""
            "RESOURCE_NAMESPACE"
            "SOURCES;PUBLIC_INCLUDES;RESOURCES"
            ${ARGN}
    )
    if (HUXERUI_LIBRARY_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
                "huxerui_add_library() received unknown arguments: ${HUXERUI_LIBRARY_UNPARSED_ARGUMENTS}"
        )
    endif ()
    if (TARGET ${target_name})
        message(FATAL_ERROR
                "huxerui_add_library() target already exists: ${target_name}"
        )
    endif ()
    if (NOT HUXERUI_LIBRARY_SOURCES)
        message(FATAL_ERROR
                "huxerui_add_library() requires at least one source"
        )
    endif ()
    if (HUXERUI_LIBRARY_GRAPH_ONLY)
        add_library(${target_name} INTERFACE)
    else ()
        add_library(${target_name} STATIC ${HUXERUI_LIBRARY_SOURCES})
    endif ()
    huxerui_configure_library(${target_name})
    if (HUXERUI_LIBRARY_PUBLIC_INCLUDES)
        if (HUXERUI_LIBRARY_GRAPH_ONLY)
            target_include_directories(${target_name} INTERFACE ${HUXERUI_LIBRARY_PUBLIC_INCLUDES})
        else ()
            target_include_directories(${target_name} PUBLIC ${HUXERUI_LIBRARY_PUBLIC_INCLUDES})
        endif ()
    endif ()
    _huxerui_register_deprecated_inline_resources(
            "huxerui_add_library"
            ${target_name}
            "${HUXERUI_LIBRARY_RESOURCES}"
            "${HUXERUI_LIBRARY_RESOURCE_NAMESPACE}"
    )
endfunction()

function(huxerui_use_library target_name)
    if (NOT TARGET ${target_name})
        message(FATAL_ERROR
                "huxerui_use_library() consumer target does not exist: ${target_name}"
        )
    endif ()
    cmake_parse_arguments(HUXERUI_USE_LIBRARY
            "PUBLIC"
            "TARGET;PATH;URL;COMMIT;TAG"
            ""
            ${ARGN}
    )
    if (HUXERUI_USE_LIBRARY_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
                "huxerui_use_library() received unknown arguments: ${HUXERUI_USE_LIBRARY_UNPARSED_ARGUMENTS}"
        )
    endif ()
    if (NOT HUXERUI_USE_LIBRARY_TARGET)
        message(FATAL_ERROR "huxerui_use_library() requires TARGET")
    endif ()
    if (HUXERUI_USE_LIBRARY_PATH AND HUXERUI_USE_LIBRARY_URL)
        message(FATAL_ERROR
                "huxerui_use_library() PATH and URL are mutually exclusive"
        )
    endif ()
    if (DEFINED HUXERUI_USE_LIBRARY_COMMIT AND DEFINED HUXERUI_USE_LIBRARY_TAG)
        message(FATAL_ERROR
                "huxerui_use_library() COMMIT and TAG are mutually exclusive"
        )
    endif ()
    if (DEFINED HUXERUI_USE_LIBRARY_COMMIT AND NOT HUXERUI_USE_LIBRARY_URL)
        message(FATAL_ERROR
                "huxerui_use_library() COMMIT requires URL"
        )
    endif ()
    if (DEFINED HUXERUI_USE_LIBRARY_TAG AND NOT HUXERUI_USE_LIBRARY_URL)
        message(FATAL_ERROR
                "huxerui_use_library() TAG requires URL"
        )
    endif ()

    set(HUXERUI_LIBRARY_TARGET_PREEXISTED FALSE)
    if (TARGET ${HUXERUI_USE_LIBRARY_TARGET})
        set(HUXERUI_LIBRARY_TARGET_PREEXISTED TRUE)
    endif ()
    set(HUXERUI_LIBRARY_ORIGIN)
    if (HUXERUI_USE_LIBRARY_PATH)
        file(REAL_PATH
                "${HUXERUI_USE_LIBRARY_PATH}"
                HUXERUI_LIBRARY_SOURCE_PATH
                BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        )
        if (NOT EXISTS "${HUXERUI_LIBRARY_SOURCE_PATH}/CMakeLists.txt")
            message(FATAL_ERROR
                    "huxerui_use_library() PATH does not contain CMakeLists.txt: ${HUXERUI_LIBRARY_SOURCE_PATH}"
            )
        endif ()
        set(HUXERUI_LIBRARY_ORIGIN "PATH:${HUXERUI_LIBRARY_SOURCE_PATH}")
        if (NOT TARGET ${HUXERUI_USE_LIBRARY_TARGET})
            string(SHA256 HUXERUI_LIBRARY_SOURCE_HASH
                    "${HUXERUI_LIBRARY_SOURCE_PATH}"
            )
            string(SUBSTRING "${HUXERUI_LIBRARY_SOURCE_HASH}" 0 16
                    HUXERUI_LIBRARY_SOURCE_HASH
            )
            add_subdirectory(
                    "${HUXERUI_LIBRARY_SOURCE_PATH}"
                    "${CMAKE_BINARY_DIR}/huxerui-libs/${HUXERUI_LIBRARY_SOURCE_HASH}"
            )
        endif ()
    elseif (HUXERUI_USE_LIBRARY_URL)
        if (NOT HUXERUI_USE_LIBRARY_URL MATCHES "^https://")
            message(FATAL_ERROR
                    "huxerui_use_library() URL must use HTTPS"
            )
        endif ()
        if (HUXERUI_USE_LIBRARY_URL MATCHES "^https://[^/]*@")
            message(FATAL_ERROR
                    "huxerui_use_library() URL must not contain credentials"
            )
        endif ()
        if (NOT DEFINED HUXERUI_USE_LIBRARY_COMMIT
                AND NOT DEFINED HUXERUI_USE_LIBRARY_TAG)
            message(FATAL_ERROR
                    "huxerui_use_library() URL requires COMMIT or TAG"
            )
        endif ()
        if (DEFINED HUXERUI_USE_LIBRARY_COMMIT)
            string(LENGTH "${HUXERUI_USE_LIBRARY_COMMIT}"
                    HUXERUI_LIBRARY_COMMIT_LENGTH
            )
            if (NOT HUXERUI_LIBRARY_COMMIT_LENGTH EQUAL 40
                    OR NOT HUXERUI_USE_LIBRARY_COMMIT MATCHES "^[0-9A-Fa-f]+$")
                message(FATAL_ERROR
                        "huxerui_use_library() COMMIT must be a full commit SHA"
                )
            endif ()
            set(HUXERUI_LIBRARY_CHECKOUT "${HUXERUI_USE_LIBRARY_COMMIT}")
            set(HUXERUI_LIBRARY_ORIGIN
                    "URL:${HUXERUI_USE_LIBRARY_URL}@COMMIT:${HUXERUI_USE_LIBRARY_COMMIT}"
            )
        else ()
            if (HUXERUI_USE_LIBRARY_TAG MATCHES "^refs/tags/")
                message(FATAL_ERROR
                        "huxerui_use_library() TAG must not include the refs/tags/ prefix"
                )
            endif ()
            set(HUXERUI_LIBRARY_CHECKOUT "refs/tags/${HUXERUI_USE_LIBRARY_TAG}")
            set(HUXERUI_LIBRARY_ORIGIN
                    "URL:${HUXERUI_USE_LIBRARY_URL}@TAG:${HUXERUI_USE_LIBRARY_TAG}"
            )
        endif ()
        if (NOT TARGET ${HUXERUI_USE_LIBRARY_TARGET})
            include(FetchContent)
            string(SHA256 HUXERUI_LIBRARY_SOURCE_HASH
                    "${HUXERUI_LIBRARY_ORIGIN}"
            )
            string(SUBSTRING "${HUXERUI_LIBRARY_SOURCE_HASH}" 0 16
                    HUXERUI_LIBRARY_SOURCE_HASH
            )
            set(HUXERUI_LIBRARY_FETCH_NAME
                    "huxerui_library_${HUXERUI_LIBRARY_SOURCE_HASH}"
            )
            FetchContent_Declare(${HUXERUI_LIBRARY_FETCH_NAME}
                    GIT_REPOSITORY "${HUXERUI_USE_LIBRARY_URL}"
                    GIT_TAG "${HUXERUI_LIBRARY_CHECKOUT}"
                    GIT_SHALLOW FALSE
            )
            FetchContent_MakeAvailable(${HUXERUI_LIBRARY_FETCH_NAME})
        endif ()
    endif ()

    if (NOT TARGET ${HUXERUI_USE_LIBRARY_TARGET})
        message(FATAL_ERROR
                "huxerui_use_library() acquisition did not create target: ${HUXERUI_USE_LIBRARY_TARGET}"
        )
    endif ()
    _huxerui_resolve_library_target(
            ${HUXERUI_USE_LIBRARY_TARGET}
            HUXERUI_RESOLVED_LIBRARY_TARGET
    )
    get_property(HUXERUI_TARGET_IS_LIBRARY
            TARGET ${HUXERUI_RESOLVED_LIBRARY_TARGET}
            PROPERTY HUXERUI_LIBRARY
    )
    if (NOT HUXERUI_TARGET_IS_LIBRARY)
        message(FATAL_ERROR
                "huxerui_use_library() TARGET is not a HuxerUI library: ${HUXERUI_USE_LIBRARY_TARGET}"
        )
    endif ()

    get_property(HUXERUI_EXISTING_LIBRARIES
            TARGET ${target_name}
            PROPERTY HUXERUI_LIBRARIES
    )
    if (HUXERUI_RESOLVED_LIBRARY_TARGET IN_LIST HUXERUI_EXISTING_LIBRARIES)
        message(FATAL_ERROR
                "huxerui_use_library() library is already used by ${target_name}: ${HUXERUI_USE_LIBRARY_TARGET}"
        )
    endif ()
    get_property(HUXERUI_EXISTING_LIBRARY_ORIGIN_SET
            TARGET ${HUXERUI_RESOLVED_LIBRARY_TARGET}
            PROPERTY HUXERUI_LIBRARY_ORIGIN
            SET
    )
    if (HUXERUI_LIBRARY_ORIGIN AND HUXERUI_EXISTING_LIBRARY_ORIGIN_SET)
        get_property(HUXERUI_EXISTING_LIBRARY_ORIGIN
                TARGET ${HUXERUI_RESOLVED_LIBRARY_TARGET}
                PROPERTY HUXERUI_LIBRARY_ORIGIN
        )
        if (NOT "${HUXERUI_EXISTING_LIBRARY_ORIGIN}" STREQUAL "${HUXERUI_LIBRARY_ORIGIN}")
            message(FATAL_ERROR
                    "huxerui_use_library() target was acquired from a different source: ${HUXERUI_USE_LIBRARY_TARGET}"
            )
        endif ()
    elseif (HUXERUI_LIBRARY_ORIGIN AND HUXERUI_LIBRARY_TARGET_PREEXISTED)
        message(FATAL_ERROR
                "huxerui_use_library() TARGET already exists without a matching acquisition origin; omit PATH and URL: ${HUXERUI_USE_LIBRARY_TARGET}"
        )
    elseif (HUXERUI_LIBRARY_ORIGIN)
        set_property(TARGET ${HUXERUI_RESOLVED_LIBRARY_TARGET} PROPERTY
                HUXERUI_LIBRARY_ORIGIN
                "${HUXERUI_LIBRARY_ORIGIN}"
        )
    endif ()

    get_property(HUXERUI_LIBRARY_GRAPH_ONLY
            TARGET ${target_name}
            PROPERTY HUXERUI_LIBRARY_GRAPH_ONLY
    )
    set_property(TARGET ${target_name} APPEND PROPERTY
            HUXERUI_LIBRARIES
            "${HUXERUI_RESOLVED_LIBRARY_TARGET}"
    )
    set_property(TARGET ${target_name} APPEND PROPERTY
            HUXERUI_REQUESTED_LIBRARY_TARGETS
            "${HUXERUI_USE_LIBRARY_TARGET}"
    )
    if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
        if (HUXERUI_USE_LIBRARY_PUBLIC)
            set(link_scope PUBLIC)
        else ()
            set(link_scope PRIVATE)
        endif ()
        target_link_libraries(${target_name} ${link_scope} ${HUXERUI_USE_LIBRARY_TARGET})
        get_property(consumer_is_library TARGET ${target_name} PROPERTY HUXERUI_LIBRARY)
        if (NOT consumer_is_library)
            _huxerui_schedule_resources(${target_name})
        endif ()
    endif ()
endfunction()
