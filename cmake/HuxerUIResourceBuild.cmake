# Build-time cmake -P worker script invoked by HuxerUIResources.cmake custom commands.
# Merge packages and source roots together so a root may supply only translations.

foreach (required_variable IN ITEMS
        HUXERUI_HRC HUXERUI_RESOURCE_OUTPUT
)
    if (NOT DEFINED ${required_variable} OR "${${required_variable}}" STREQUAL "")
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

foreach (optional_variable IN ITEMS
        HUXERUI_RESOURCE_PACKAGE_INPUTS HUXERUI_RESOURCE_ROOTS HUXERUI_RESOURCE_NAMESPACES
)
    if (NOT DEFINED ${optional_variable})
        set(${optional_variable})
    endif ()
endforeach ()

list(LENGTH HUXERUI_RESOURCE_ROOTS HUXERUI_RESOURCE_ROOT_COUNT)
list(LENGTH HUXERUI_RESOURCE_NAMESPACES HUXERUI_RESOURCE_NAMESPACE_COUNT)
if (NOT HUXERUI_RESOURCE_ROOT_COUNT EQUAL HUXERUI_RESOURCE_NAMESPACE_COUNT)
    message(FATAL_ERROR "HuxerUI resource roots and namespaces must have matching counts")
endif ()
if (NOT HUXERUI_RESOURCE_PACKAGE_INPUTS AND NOT HUXERUI_RESOURCE_ROOTS)
    message(FATAL_ERROR "HuxerUI resource merge requires at least one package or root")
endif ()

set(HUXERUI_RESOURCE_MERGE_COMMAND "${HUXERUI_HRC}" merge)
foreach (HUXERUI_RESOURCE_PACKAGE IN LISTS HUXERUI_RESOURCE_PACKAGE_INPUTS)
    list(APPEND HUXERUI_RESOURCE_MERGE_COMMAND
            --input "${HUXERUI_RESOURCE_PACKAGE}"
    )
endforeach ()

foreach (root namespace IN ZIP_LISTS HUXERUI_RESOURCE_ROOTS HUXERUI_RESOURCE_NAMESPACES)
    list(APPEND HUXERUI_RESOURCE_MERGE_COMMAND --root "${root}" --namespace "${namespace}")
endforeach ()

list(APPEND HUXERUI_RESOURCE_MERGE_COMMAND
        --output "${HUXERUI_RESOURCE_OUTPUT}"
)
execute_process(
        COMMAND ${HUXERUI_RESOURCE_MERGE_COMMAND}
        COMMAND_ERROR_IS_FATAL ANY
)
