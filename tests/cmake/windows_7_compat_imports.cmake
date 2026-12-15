foreach (required_variable IN ITEMS LIBRARY_FILE COMPILER_PATH)
    if (NOT DEFINED ${required_variable} OR "${${required_variable}}" STREQUAL "")
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

if (NOT EXISTS "${LIBRARY_FILE}")
    message(FATAL_ERROR "HuxerUI Windows 7 compat artifact does not exist: ${LIBRARY_FILE}")
endif ()

get_filename_component(COMPILER_DIRECTORY "${COMPILER_PATH}" DIRECTORY)
find_program(DUMPBIN_EXECUTABLE dumpbin HINTS "${COMPILER_DIRECTORY}")
if (NOT DUMPBIN_EXECUTABLE)
    message(FATAL_ERROR "HuxerUI Windows 7 compat import check requires dumpbin")
endif ()

get_filename_component(LIBRARY_EXTENSION "${LIBRARY_FILE}" LAST_EXT)
string(TOLOWER "${LIBRARY_EXTENSION}" LIBRARY_EXTENSION)

set(FORBIDDEN_WIN8_PLUS_APIS
        SetProcessDpiAwarenessContext
        GetDpiForSystem
        GetDpiForWindow
        AdjustWindowRectExForDpi
        GetSystemMetricsForDpi
        CopyFile2
        GetSystemTimePreciseAsFileTime
        DCompositionCreateDevice
        RoInitialize
        RoActivateInstance
        CreateDXGIFactory2
        WaitOnAddress
        WakeByAddressSingle
        WakeByAddressAll
)

set(FORBIDDEN_STL_WIN8_HELPERS
        __std_fs_copy_file
        _Xtime_get_ticks
)

set(VIOLATIONS)
if (LIBRARY_EXTENSION STREQUAL ".lib")
    execute_process(
            COMMAND "${DUMPBIN_EXECUTABLE}" /symbols "${LIBRARY_FILE}"
            RESULT_VARIABLE DUMPBIN_RESULT
            OUTPUT_VARIABLE DUMPBIN_OUTPUT
            ERROR_VARIABLE DUMPBIN_ERROR
    )
    if (NOT DUMPBIN_RESULT EQUAL 0)
        message(FATAL_ERROR "dumpbin /symbols failed for ${LIBRARY_FILE}:\n${DUMPBIN_OUTPUT}${DUMPBIN_ERROR}")
    endif ()
    foreach (api IN LISTS FORBIDDEN_WIN8_PLUS_APIS)
        if (DUMPBIN_OUTPUT MATCHES "UNDEF[^\n]*\\| *__imp_${api}([^A-Za-z0-9_]|$)")
            list(APPEND VIOLATIONS "__imp_${api}")
        endif ()
    endforeach ()
    foreach (helper IN LISTS FORBIDDEN_STL_WIN8_HELPERS)
        if (DUMPBIN_OUTPUT MATCHES "UNDEF[^\n]*\\| *${helper}([^A-Za-z0-9_]|$)")
            list(APPEND VIOLATIONS "${helper}")
        endif ()
    endforeach ()
else ()
    execute_process(
            COMMAND "${DUMPBIN_EXECUTABLE}" /imports "${LIBRARY_FILE}"
            RESULT_VARIABLE DUMPBIN_RESULT
            OUTPUT_VARIABLE DUMPBIN_OUTPUT
            ERROR_VARIABLE DUMPBIN_ERROR
    )
    if (NOT DUMPBIN_RESULT EQUAL 0)
        message(FATAL_ERROR "dumpbin /imports failed for ${LIBRARY_FILE}:\n${DUMPBIN_OUTPUT}${DUMPBIN_ERROR}")
    endif ()
    foreach (api IN LISTS FORBIDDEN_WIN8_PLUS_APIS)
        if (DUMPBIN_OUTPUT MATCHES "(^|[^A-Za-z0-9_])${api}([^A-Za-z0-9_]|$)")
            list(APPEND VIOLATIONS "${api}")
        endif ()
    endforeach ()
endif ()

if (VIOLATIONS)
    list(REMOVE_DUPLICATES VIOLATIONS)
    string(JOIN ", " VIOLATION_LIST ${VIOLATIONS})
    message(FATAL_ERROR
            "HuxerUI Windows 7 compat build (${LIBRARY_FILE}) references Windows 8+ symbols: ${VIOLATION_LIST}"
    )
endif ()
