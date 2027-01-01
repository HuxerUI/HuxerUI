# Consumer and internal HuxerUI library management (huxerui_add_library, huxerui_configure_library, huxerui_use_library).
# Resolves framework targets, acquires local PATH or remote FetchContent URL libraries with origin checking, walks
# transitive HUXERUI_LIBRARY edges for graph discovery and POST_ORDER resource merging, and exports per-configuration
# huxerui-integration/<target>/<config>/library.txt metadata for closed-source library packaging.
# Architecture overview: docs/design/cmake-architecture.md

include_guard(GLOBAL)

include("${CMAKE_CURRENT_LIST_DIR}/HuxerUIResources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HuxerUIOptimization.cmake")

function(_huxerui_ohos_link_libraries output_variable)
    set(${output_variable}
            ace_napi.z ace_ndk.z hilog_ndk.z icu image_packer image_source native_buffer native_drawing native_image
            native_window ohfileuri ohhidebug pasteboard pixelmap rawfile.z udmf EGL GLESv3
            PARENT_SCOPE
    )
endfunction()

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

function(_huxerui_unwrap_link_entry raw_entry out_entry out_link_only)
    set(entry "${raw_entry}")
    set(is_link_only FALSE)
    set(changed TRUE)
    while (changed)
        set(changed FALSE)
        if (entry MATCHES "^\\$<LINK_ONLY:(.+)>$")
            set(entry "${CMAKE_MATCH_1}")
            set(is_link_only TRUE)
            set(changed TRUE)
        elseif (entry MATCHES "^\\$<BUILD_INTERFACE:(.+)>$")
            set(entry "${CMAKE_MATCH_1}")
            set(changed TRUE)
        endif ()
    endwhile ()
    set(${out_entry} "${entry}" PARENT_SCOPE)
    set(${out_link_only} "${is_link_only}" PARENT_SCOPE)
endfunction()

# CMake splits Apple framework flags into adjacent "-framework" and "<Name>" list items; coalesce them before
# deduplicating link lists so a second "-framework" token is never dropped as a duplicate.
function(_huxerui_coalesce_link_tokens raw_list out_list)
    set(coalesced)
    set(pending_flag "")
    foreach (raw_token IN LISTS raw_list)
        _huxerui_unwrap_link_entry("${raw_token}" unwrapped unwrapped_link_only)
        if (pending_flag)
            if (pending_link_only OR unwrapped_link_only)
                list(APPEND coalesced "$<LINK_ONLY:${pending_flag} ${unwrapped}>")
            else ()
                list(APPEND coalesced "${pending_flag} ${unwrapped}")
            endif ()
            set(pending_flag "")
            set(pending_link_only FALSE)
        elseif (unwrapped STREQUAL "-framework" OR unwrapped STREQUAL "-weak_framework")
            set(pending_flag "${unwrapped}")
            set(pending_link_only ${unwrapped_link_only})
        else ()
            list(APPEND coalesced "${raw_token}")
        endif ()
    endforeach ()
    if (pending_flag)
        list(APPEND coalesced "${pending_flag}")
    endif ()
    set(${out_list} "${coalesced}" PARENT_SCOPE)
endfunction()

function(_huxerui_is_ignored_link_token token out_ignored)
    if (NOT token OR token MATCHES "\\$<" OR token MATCHES "^::@"
            OR token STREQUAL "debug" OR token STREQUAL "optimized" OR token STREQUAL "general")
        set(${out_ignored} TRUE PARENT_SCOPE)
    else ()
        set(${out_ignored} FALSE PARENT_SCOPE)
    endif ()
endfunction()

function(_huxerui_is_framework_target name out_is_framework)
    if (name MATCHES "^(HuxerUI::|huxerui$|huxerui_static$|huxerui_testing$)")
        set(${out_is_framework} TRUE PARENT_SCOPE)
    else ()
        set(${out_is_framework} FALSE PARENT_SCOPE)
    endif ()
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
        _huxerui_unwrap_link_entry("${raw_entry}" entry entry_link_only)
        _huxerui_is_ignored_link_token("${entry}" ignored_token)
        if (ignored_token OR NOT TARGET "${entry}")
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

function(_huxerui_write_library_integration_plan target_name)
    get_target_property(target_type ${target_name} TYPE)
    if (NOT target_type MATCHES "^(STATIC|SHARED|MODULE)_LIBRARY$")
        return()
    endif ()

    get_property(resource_package TARGET ${target_name} PROPERTY HUXERUI_RESOURCE_PACKAGE)
    get_property(link_libs TARGET ${target_name} PROPERTY LINK_LIBRARIES)
    get_property(interface_link_libs TARGET ${target_name} PROPERTY INTERFACE_LINK_LIBRARIES)
    get_property(interface_definitions TARGET ${target_name} PROPERTY INTERFACE_COMPILE_DEFINITIONS)
    get_property(interface_link_options TARGET ${target_name} PROPERTY INTERFACE_LINK_OPTIONS)

    set(public_interface_targets)
    foreach (raw_iface IN LISTS interface_link_libs)
        _huxerui_unwrap_link_entry("${raw_iface}" iface_entry iface_link_only)
        if (iface_link_only OR NOT iface_entry OR iface_entry MATCHES "\\$<")
            continue()
        endif ()
        if (TARGET "${iface_entry}")
            _huxerui_resolve_library_target("${iface_entry}" resolved_iface)
            list(APPEND public_interface_targets "${iface_entry}" "${resolved_iface}")
        endif ()
    endforeach ()

    set(huxerui_library_lines "")
    _huxerui_collect_direct_link_targets("${target_name}" direct_targets direct_requested)
    foreach (direct_target direct_req IN ZIP_LISTS direct_targets direct_requested)
        get_property(direct_is_huxerui_lib TARGET ${direct_target} PROPERTY HUXERUI_LIBRARY)
        if (NOT direct_is_huxerui_lib)
            continue()
        endif ()
        set(dep_scope "PRIVATE")
        if (direct_req IN_LIST public_interface_targets OR direct_target IN_LIST public_interface_targets)
            set(dep_scope "PUBLIC")
        endif ()
        get_property(dep_origin TARGET ${direct_target} PROPERTY HUXERUI_LIBRARY_ORIGIN)
        string(APPEND huxerui_library_lines "huxerui_library=${dep_scope}|${direct_req}|${dep_origin}\n")
    endforeach ()

    set(exported_definitions)
    foreach (definition IN LISTS interface_definitions)
        if (definition AND NOT definition MATCHES "\\$<" AND NOT definition IN_LIST exported_definitions)
            list(APPEND exported_definitions "${definition}")
        endif ()
    endforeach ()

    set(exported_link_options)
    foreach (option IN LISTS interface_link_options)
        if (option AND NOT option MATCHES "\\$<" AND NOT option IN_LIST exported_link_options)
            list(APPEND exported_link_options "${option}")
        endif ()
    endforeach ()

    # Resolve link dependencies during DEFER rather than via $<TARGET_PROPERTY:...,INTERFACE_LINK_LIBRARIES> inside
    # file(GENERATE): CMake wraps PRIVATE dependencies of static libraries in $<LINK_ONLY:...>, which fails generator-
    # expression evaluation outside a link context.
    #
    # Static and interface dependencies traverse in FULL mode because static archives remain unresolved until the final
    # application link. Crossing into a SHARED_LIBRARY's private links downgrades to SHARED_ONLY: its private static
    # archives and system libraries are already linked into that shared binary, whereas its transitive SHARED_LIBRARY
    # dependencies must still be bundled for runtime loading.
    set(exported_links)
    set(bundled_target_lines "")
    set(emitted_bundled_targets)
    set(visited_full "${target_name}")
    set(visited_shared "${target_name}")
    set(queue_entries)
    set(queue_modes)
    _huxerui_coalesce_link_tokens("${link_libs}" coalesced_links)
    _huxerui_coalesce_link_tokens("${interface_link_libs}" coalesced_iface_links)
    foreach (seed_entry IN LISTS coalesced_links coalesced_iface_links)
        list(APPEND queue_entries "${seed_entry}")
        list(APPEND queue_modes "FULL")
    endforeach ()

    while (queue_entries)
        list(POP_FRONT queue_entries raw_entry)
        list(POP_FRONT queue_modes mode)
        _huxerui_unwrap_link_entry("${raw_entry}" entry entry_link_only)
        _huxerui_is_ignored_link_token("${entry}" ignored_token)
        _huxerui_is_framework_target("${entry}" entry_is_framework)
        if (ignored_token OR entry_is_framework)
            continue()
        endif ()

        if (NOT TARGET "${entry}")
            if (mode STREQUAL "FULL" AND NOT entry IN_LIST exported_links)
                list(APPEND exported_links "${entry}")
            endif ()
            continue()
        endif ()

        _huxerui_resolve_library_target("${entry}" resolved_entry)
        _huxerui_is_framework_target("${resolved_entry}" resolved_is_framework)
        get_property(entry_is_huxerui_lib TARGET ${resolved_entry} PROPERTY HUXERUI_LIBRARY)
        if (resolved_is_framework OR entry_is_huxerui_lib)
            continue()
        endif ()

        if (mode STREQUAL "FULL")
            if (resolved_entry IN_LIST visited_full)
                continue()
            endif ()
            list(APPEND visited_full "${resolved_entry}")
            list(APPEND visited_shared "${resolved_entry}")
        else ()
            if (resolved_entry IN_LIST visited_shared)
                continue()
            endif ()
            list(APPEND visited_shared "${resolved_entry}")
        endif ()

        get_target_property(dep_type ${resolved_entry} TYPE)
        get_target_property(dep_imported ${resolved_entry} IMPORTED)
        set(dep_imported_flag 0)
        if (dep_imported)
            set(dep_imported_flag 1)
        endif ()

        if (dep_type STREQUAL "INTERFACE_LIBRARY")
            if (mode STREQUAL "FULL")
                get_property(dep_link_opts TARGET ${resolved_entry} PROPERTY INTERFACE_LINK_OPTIONS)
                foreach (opt IN LISTS dep_link_opts)
                    if (opt AND NOT opt MATCHES "\\$<" AND NOT opt IN_LIST exported_link_options)
                        list(APPEND exported_link_options "${opt}")
                    endif ()
                endforeach ()
            endif ()
            get_property(dep_iface_links TARGET ${resolved_entry} PROPERTY INTERFACE_LINK_LIBRARIES)
            _huxerui_coalesce_link_tokens("${dep_iface_links}" dep_iface_links)
            foreach (child IN LISTS dep_iface_links)
                list(APPEND queue_entries "${child}")
                list(APPEND queue_modes "${mode}")
            endforeach ()
        elseif (dep_type STREQUAL "STATIC_LIBRARY")
            if (mode STREQUAL "FULL" AND NOT resolved_entry IN_LIST emitted_bundled_targets)
                list(APPEND emitted_bundled_targets "${resolved_entry}")
                string(APPEND bundled_target_lines
                        "bundled_target=STATIC\t${resolved_entry}\t${dep_imported_flag}\t$<TARGET_FILE:${resolved_entry}>\t\t$<TARGET_LINKER_FILE:${resolved_entry}>\n"
                )
            endif ()
            get_property(dep_links TARGET ${resolved_entry} PROPERTY LINK_LIBRARIES)
            get_property(dep_iface_links TARGET ${resolved_entry} PROPERTY INTERFACE_LINK_LIBRARIES)
            _huxerui_coalesce_link_tokens("${dep_links}" dep_links)
            _huxerui_coalesce_link_tokens("${dep_iface_links}" dep_iface_links)
            foreach (child IN LISTS dep_links dep_iface_links)
                list(APPEND queue_entries "${child}")
                list(APPEND queue_modes "${mode}")
            endforeach ()
        elseif (dep_type STREQUAL "SHARED_LIBRARY")
            if (NOT resolved_entry IN_LIST emitted_bundled_targets)
                list(APPEND emitted_bundled_targets "${resolved_entry}")
                set(soname_field "")
                if (NOT WIN32)
                    # CMake 3.20 rejects $<TARGET_SONAME_FILE_NAME:...> on STATIC targets and Windows PE DLLs.
                    set(soname_field "$<TARGET_SONAME_FILE_NAME:${resolved_entry}>")
                endif ()
                string(APPEND bundled_target_lines
                        "bundled_target=SHARED\t${resolved_entry}\t${dep_imported_flag}\t$<TARGET_FILE:${resolved_entry}>\t${soname_field}\t$<TARGET_LINKER_FILE:${resolved_entry}>\n"
                )
            endif ()
            get_property(dep_iface_links TARGET ${resolved_entry} PROPERTY INTERFACE_LINK_LIBRARIES)
            _huxerui_coalesce_link_tokens("${dep_iface_links}" dep_iface_links)
            foreach (child IN LISTS dep_iface_links)
                _huxerui_unwrap_link_entry("${child}" unwrapped_child child_link_only)
                set(child_mode "SHARED_ONLY")
                if (mode STREQUAL "FULL" AND NOT child_link_only)
                    set(child_mode "FULL")
                endif ()
                list(APPEND queue_entries "${child}")
                list(APPEND queue_modes "${child_mode}")
            endforeach ()
            get_property(dep_links TARGET ${resolved_entry} PROPERTY LINK_LIBRARIES)
            _huxerui_coalesce_link_tokens("${dep_links}" dep_links)
            foreach (child IN LISTS dep_links)
                list(APPEND queue_entries "${child}")
                list(APPEND queue_modes "SHARED_ONLY")
            endforeach ()
        elseif (dep_type STREQUAL "UNKNOWN_LIBRARY" AND mode STREQUAL "FULL")
            if (NOT resolved_entry IN_LIST emitted_bundled_targets)
                list(APPEND emitted_bundled_targets "${resolved_entry}")
                string(APPEND bundled_target_lines
                        "bundled_target=UNKNOWN\t${resolved_entry}\t${dep_imported_flag}\t$<TARGET_FILE:${resolved_entry}>\t\t$<TARGET_LINKER_FILE:${resolved_entry}>\n"
                )
            endif ()
        endif ()
    endwhile ()

    get_target_property(target_binary_dir ${target_name} BINARY_DIR)
    set(integration_dir "${target_binary_dir}/huxerui-integration/${target_name}")
    set(integration_plan "${integration_dir}/$<CONFIG>/library.txt")
    file(MAKE_DIRECTORY "${integration_dir}")
    file(GENERATE
            OUTPUT "${integration_plan}"
            CONTENT "schema=1\ntarget=${target_name}\nartifact=$<TARGET_FILE:${target_name}>\nresource_package=${resource_package}\nlink_libraries=${exported_links}\ncompile_definitions=${exported_definitions}\nlink_options=${exported_link_options}\n${huxerui_library_lines}${bundled_target_lines}"
    )
endfunction()

function(_huxerui_write_scheduled_library_integration_plans)
    get_property(library_targets DIRECTORY PROPERTY HUXERUI_LIBRARY_INTEGRATION_TARGETS)
    foreach (library_target IN LISTS library_targets)
        _huxerui_write_library_integration_plan(${library_target})
    endforeach ()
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
    get_target_property(HUXERUI_LIBRARY_IS_IMPORTED ${target_name} IMPORTED)
    if (NOT HUXERUI_LIBRARY_GRAPH_ONLY
            AND (HUXERUI_LIBRARY_TARGET_TYPE STREQUAL "EXECUTABLE"
            OR HUXERUI_LIBRARY_TARGET_TYPE STREQUAL "UTILITY"
            OR (HUXERUI_LIBRARY_TARGET_TYPE STREQUAL "INTERFACE_LIBRARY"
            AND NOT HUXERUI_LIBRARY_IS_IMPORTED)))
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
    if (NOT HUXERUI_LIBRARY_IS_IMPORTED)
        set_property(TARGET ${target_name} APPEND PROPERTY EXPORT_PROPERTIES
                HUXERUI_LIBRARY
        )
    endif ()
    if (HUXERUI_LIBRARY_GRAPH_ONLY)
        set_property(TARGET ${target_name} PROPERTY HUXERUI_LIBRARY_GRAPH_ONLY TRUE)
        return()
    endif ()

    _huxerui_select_framework_target(HUXERUI_LIBRARY_FRAMEWORK_TARGET)
    if (HUXERUI_LIBRARY_IS_IMPORTED)
        target_compile_features(${target_name} INTERFACE cxx_std_20)
        target_link_libraries(${target_name} INTERFACE ${HUXERUI_LIBRARY_FRAMEWORK_TARGET})
        return()
    endif ()

    set_target_properties(${target_name} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    _huxerui_configure_common_target(${target_name} ${HUXERUI_LIBRARY_FRAMEWORK_TARGET})

    set_property(DIRECTORY "${HUXERUI_LIBRARY_TARGET_SOURCE_DIR}" APPEND PROPERTY
            HUXERUI_LIBRARY_INTEGRATION_TARGETS
            "${target_name}"
    )
    get_property(HUXERUI_LIBRARY_INTEGRATION_SCHEDULED
            DIRECTORY "${HUXERUI_LIBRARY_TARGET_SOURCE_DIR}"
            PROPERTY HUXERUI_LIBRARY_INTEGRATION_SCHEDULED
    )
    if (NOT HUXERUI_LIBRARY_INTEGRATION_SCHEDULED)
        set_property(DIRECTORY "${HUXERUI_LIBRARY_TARGET_SOURCE_DIR}" PROPERTY
                HUXERUI_LIBRARY_INTEGRATION_SCHEDULED TRUE
        )
        cmake_language(DEFER
                DIRECTORY "${HUXERUI_LIBRARY_TARGET_SOURCE_DIR}"
                CALL _huxerui_write_scheduled_library_integration_plans
        )
    endif ()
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
            set(HUXERUI_LIBRARY_BUILD_ROOT "${CMAKE_BINARY_DIR}/huxerui-libs")
            if (CMAKE_HOST_WIN32)
                set(HUXERUI_LIBRARY_BUILD_ROOT "${CMAKE_BINARY_DIR}/libs")
            endif ()
            add_subdirectory(
                    "${HUXERUI_LIBRARY_SOURCE_PATH}"
                    "${HUXERUI_LIBRARY_BUILD_ROOT}/${HUXERUI_LIBRARY_SOURCE_HASH}"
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
            set(HUXERUI_LIBRARY_FETCH_ARGS "")
            if (CMAKE_HOST_WIN32)
                # Shorten object paths without changing FetchContent's source cache or override names.
                set(HUXERUI_LIBRARY_FETCH_ARGS BINARY_DIR "${FETCHCONTENT_BASE_DIR}/h${HUXERUI_LIBRARY_SOURCE_HASH}")
            endif ()
            FetchContent_Declare(${HUXERUI_LIBRARY_FETCH_NAME}
                    ${HUXERUI_LIBRARY_FETCH_ARGS}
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
        get_target_property(consumer_is_imported ${target_name} IMPORTED)
        if (consumer_is_imported)
            # Prebuilt closed-source libraries are STATIC IMPORTED targets, which only accept INTERFACE link properties.
            # Unwrapped INTERFACE preserves PUBLIC header/definition propagation, while $<LINK_ONLY:...> keeps PRIVATE
            # headers/definitions hidden from downstream consumers while propagating symbols and resources.
            if (HUXERUI_USE_LIBRARY_PUBLIC)
                target_link_libraries(${target_name} INTERFACE ${HUXERUI_USE_LIBRARY_TARGET})
            else ()
                target_link_libraries(${target_name} INTERFACE "$<LINK_ONLY:${HUXERUI_USE_LIBRARY_TARGET}>")
            endif ()
        elseif (HUXERUI_USE_LIBRARY_PUBLIC)
            target_link_libraries(${target_name} PUBLIC ${HUXERUI_USE_LIBRARY_TARGET})
        else ()
            target_link_libraries(${target_name} PRIVATE ${HUXERUI_USE_LIBRARY_TARGET})
        endif ()
        get_property(consumer_is_library TARGET ${target_name} PROPERTY HUXERUI_LIBRARY)
        if (NOT consumer_is_library)
            _huxerui_schedule_resources(${target_name})
        endif ()
    endif ()
endfunction()
