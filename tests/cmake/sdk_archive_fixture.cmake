foreach (required_variable IN ITEMS ACTION ARCHIVE_DIRECTORY)
    if (NOT DEFINED ${required_variable})
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

if (ACTION STREQUAL "cleanup")
    file(REMOVE_RECURSE "${ARCHIVE_DIRECTORY}")
    return()
endif ()

if (NOT ACTION STREQUAL "setup")
    message(FATAL_ERROR "Unsupported SDK archive fixture action: ${ACTION}")
endif ()

foreach (required_variable IN ITEMS
        BUILD_DIRECTORY BUILD_CONFIG CPACK_COMMAND PACKAGE_FILE_NAME PACKAGE_GENERATOR PACKAGE_EXTENSION
)
    if (NOT DEFINED ${required_variable})
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

file(REMOVE_RECURSE "${ARCHIVE_DIRECTORY}")
file(MAKE_DIRECTORY "${ARCHIVE_DIRECTORY}")

set(PACKAGE_COMMAND
        "${CPACK_COMMAND}"
        --config "${BUILD_DIRECTORY}/CPackConfig.cmake"
        -G "${PACKAGE_GENERATOR}"
        -B "${ARCHIVE_DIRECTORY}"
)
if (BUILD_CONFIG)
    list(APPEND PACKAGE_COMMAND -C "${BUILD_CONFIG}")
endif ()
execute_process(
        COMMAND ${PACKAGE_COMMAND}
        RESULT_VARIABLE PACKAGE_RESULT
        OUTPUT_VARIABLE PACKAGE_OUTPUT
        ERROR_VARIABLE PACKAGE_ERROR
)
if (NOT PACKAGE_RESULT EQUAL 0)
    message(FATAL_ERROR "SDK archive generation failed:\n${PACKAGE_OUTPUT}${PACKAGE_ERROR}")
endif ()

set(ARCHIVE_PATH "${ARCHIVE_DIRECTORY}/${PACKAGE_FILE_NAME}.${PACKAGE_EXTENSION}")
if (NOT EXISTS "${ARCHIVE_PATH}" OR NOT EXISTS "${ARCHIVE_PATH}.sha256")
    message(FATAL_ERROR "SDK archive fixture output is incomplete: ${ARCHIVE_PATH}")
endif ()
