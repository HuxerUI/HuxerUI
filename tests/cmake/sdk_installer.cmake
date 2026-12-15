foreach (required_variable IN ITEMS
        BUILD_DIRECTORY BUILD_CONFIG WORK_DIRECTORY CPACK_COMMAND PACKAGE_FILE_NAME PACKAGE_GENERATOR
        PACKAGE_EXTENSION INSTALLER_PATH HOST_PLATFORM HOST_ARCHITECTURE
)
    if (NOT DEFINED ${required_variable})
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef TEST_NONCE)
set(TEST_ROOT "${WORK_DIRECTORY}/hux-installer-${TEST_NONCE}")
file(MAKE_DIRECTORY "${TEST_ROOT}")
file(REAL_PATH "${TEST_ROOT}" TEST_ROOT)
set(INSTALL_PREFIX "${TEST_ROOT}/HuxerUI SDK/it's custom")
set(INVALID_PREFIX "${TEST_ROOT}/existing directory")
set(PROFILE_PATH "${TEST_ROOT}/profile")
file(WRITE "${PROFILE_PATH}" "export HUXERUI_TEST_VALUE=preserved\n")

if (DEFINED ARCHIVE_DIRECTORY AND NOT ARCHIVE_DIRECTORY STREQUAL "")
    set(PACKAGE_DIRECTORY "${ARCHIVE_DIRECTORY}")
else ()
    set(PACKAGE_DIRECTORY "${TEST_ROOT}/packages")
    file(MAKE_DIRECTORY "${PACKAGE_DIRECTORY}")
    set(PACKAGE_COMMAND
            "${CPACK_COMMAND}"
            --config "${BUILD_DIRECTORY}/CPackConfig.cmake"
            -G "${PACKAGE_GENERATOR}"
            -B "${PACKAGE_DIRECTORY}"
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
endif ()

set(ARCHIVE_PATH "${PACKAGE_DIRECTORY}/${PACKAGE_FILE_NAME}.${PACKAGE_EXTENSION}")
if (NOT EXISTS "${ARCHIVE_PATH}" OR NOT EXISTS "${ARCHIVE_PATH}.sha256")
    message(FATAL_ERROR "SDK installer test archive or checksum is missing")
endif ()

execute_process(
        COMMAND "${INSTALLER_PATH}"
                --archive "${ARCHIVE_PATH}"
                --prefix "${INSTALL_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE INSTALL_RESULT
        OUTPUT_VARIABLE INSTALL_OUTPUT
        ERROR_VARIABLE INSTALL_ERROR
)
if (NOT INSTALL_RESULT EQUAL 0)
    message(FATAL_ERROR "SDK installation failed:\n${INSTALL_OUTPUT}${INSTALL_ERROR}")
endif ()
if (NOT EXISTS "${INSTALL_PREFIX}/bin/huxerui")
    message(FATAL_ERROR "SDK installer did not publish the CLI")
endif ()

file(READ "${PROFILE_PATH}" PROFILE_CONTENT)
if (NOT PROFILE_CONTENT MATCHES "export HUXERUI_TEST_VALUE=preserved")
    message(FATAL_ERROR "SDK installer replaced unrelated profile content")
endif ()
string(REGEX MATCHALL "# huxerui-sdk environment begin" PROFILE_MARKERS "${PROFILE_CONTENT}")
list(LENGTH PROFILE_MARKERS PROFILE_MARKER_COUNT)
if (NOT PROFILE_MARKER_COUNT EQUAL 1)
    message(FATAL_ERROR "SDK installer wrote an unexpected number of profile blocks")
endif ()

set(VERIFY_SCRIPT "${TEST_ROOT}/verify.sh")
file(WRITE "${VERIFY_SCRIPT}" [=[#!/bin/sh
set -eu
. "$1"
test "$HUXERUI_HOME" = "$2"
test "$HUXERUI_TEST_VALUE" = preserved
huxerui --version
]=])
execute_process(
        COMMAND /bin/sh "${VERIFY_SCRIPT}" "${PROFILE_PATH}" "${INSTALL_PREFIX}"
        RESULT_VARIABLE VERIFY_RESULT
        OUTPUT_VARIABLE VERIFY_OUTPUT
        ERROR_VARIABLE VERIFY_ERROR
)
if (NOT VERIFY_RESULT EQUAL 0 OR NOT VERIFY_OUTPUT MATCHES "huxerui [0-9]+\\.[0-9]+\\.[0-9]+")
    message(FATAL_ERROR "Installed SDK environment is invalid:\n${VERIFY_OUTPUT}${VERIFY_ERROR}")
endif ()

execute_process(
        COMMAND "${INSTALLER_PATH}"
                --archive "${ARCHIVE_PATH}"
                --prefix "${INSTALL_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE REINSTALL_RESULT
        OUTPUT_VARIABLE REINSTALL_OUTPUT
        ERROR_VARIABLE REINSTALL_ERROR
)
if (NOT REINSTALL_RESULT EQUAL 0)
    message(FATAL_ERROR "SDK repeat installation failed:\n${REINSTALL_OUTPUT}${REINSTALL_ERROR}")
endif ()
file(READ "${PROFILE_PATH}" PROFILE_CONTENT)
string(REGEX MATCHALL "# huxerui-sdk environment begin" PROFILE_MARKERS "${PROFILE_CONTENT}")
list(LENGTH PROFILE_MARKERS PROFILE_MARKER_COUNT)
if (NOT PROFILE_MARKER_COUNT EQUAL 1)
    message(FATAL_ERROR "SDK repeat installation duplicated its profile block")
endif ()

file(WRITE "${INSTALL_PREFIX}/upgrade-marker.txt" "preserved\n")
set(VALID_PROFILE_CONTENT "${PROFILE_CONTENT}")
file(WRITE "${PROFILE_PATH}"
        "export HUXERUI_TEST_VALUE=preserved\n# huxerui-sdk environment begin\n"
)
execute_process(
        COMMAND "${INSTALLER_PATH}"
                --archive "${ARCHIVE_PATH}"
                --prefix "${INSTALL_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE ROLLBACK_RESULT
        OUTPUT_VARIABLE ROLLBACK_OUTPUT
        ERROR_VARIABLE ROLLBACK_ERROR
)
if (ROLLBACK_RESULT EQUAL 0
        OR NOT ROLLBACK_ERROR MATCHES "profile contains an incomplete HuxerUI environment block")
    message(FATAL_ERROR "SDK installer did not reject an invalid profile:\n${ROLLBACK_OUTPUT}${ROLLBACK_ERROR}")
endif ()
if (NOT EXISTS "${INSTALL_PREFIX}/upgrade-marker.txt")
    message(FATAL_ERROR "SDK installer did not restore the previous SDK after an upgrade failure")
endif ()
file(WRITE "${PROFILE_PATH}" "${VALID_PROFILE_CONTENT}")

set(BAD_ARCHIVE_DIRECTORY "${TEST_ROOT}/bad-packages")
file(MAKE_DIRECTORY "${BAD_ARCHIVE_DIRECTORY}")
set(BAD_ARCHIVE_NAME "huxerui-sdk-invalid-${HOST_PLATFORM}-${HOST_ARCHITECTURE}.${PACKAGE_EXTENSION}")
set(BAD_ARCHIVE "${BAD_ARCHIVE_DIRECTORY}/${BAD_ARCHIVE_NAME}")
set(BAD_CHECKSUM_PARENT "${TEST_ROOT}/checksum failure parent")
configure_file("${ARCHIVE_PATH}" "${BAD_ARCHIVE}" COPYONLY)
file(WRITE "${BAD_ARCHIVE}.sha256"
        "0000000000000000000000000000000000000000000000000000000000000000  ${BAD_ARCHIVE_NAME}\n"
)
execute_process(
        COMMAND "${INSTALLER_PATH}"
                --archive "${BAD_ARCHIVE}"
                --prefix "${BAD_CHECKSUM_PARENT}/HuxerUI"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE BAD_CHECKSUM_RESULT
        OUTPUT_VARIABLE BAD_CHECKSUM_OUTPUT
        ERROR_VARIABLE BAD_CHECKSUM_ERROR
)
if (BAD_CHECKSUM_RESULT EQUAL 0
        OR NOT BAD_CHECKSUM_ERROR MATCHES "archive checksum does not match")
    message(FATAL_ERROR
            "SDK installer accepted an invalid checksum:\n${BAD_CHECKSUM_OUTPUT}${BAD_CHECKSUM_ERROR}"
    )
endif ()
if (EXISTS "${BAD_CHECKSUM_PARENT}")
    message(FATAL_ERROR "SDK installer created an installation directory for an invalid checksum")
endif ()

file(MAKE_DIRECTORY "${INVALID_PREFIX}")
file(WRITE "${INVALID_PREFIX}/keep.txt" "keep\n")
execute_process(
        COMMAND "${INSTALLER_PATH}"
                --archive "${ARCHIVE_PATH}"
                --prefix "${INVALID_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE INVALID_PREFIX_RESULT
        OUTPUT_VARIABLE INVALID_PREFIX_OUTPUT
        ERROR_VARIABLE INVALID_PREFIX_ERROR
)
if (INVALID_PREFIX_RESULT EQUAL 0
        OR NOT INVALID_PREFIX_ERROR MATCHES "installation prefix exists but is not a HuxerUI SDK")
    message(FATAL_ERROR
            "SDK installer accepted an unrelated directory:\n${INVALID_PREFIX_OUTPUT}${INVALID_PREFIX_ERROR}"
    )
endif ()
if (NOT EXISTS "${INVALID_PREFIX}/keep.txt")
    message(FATAL_ERROR "SDK installer modified an unrelated directory")
endif ()

execute_process(
        COMMAND "${INSTALLER_PATH}"
                --uninstall
                --prefix "${INSTALL_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE UNINSTALL_RESULT
        OUTPUT_VARIABLE UNINSTALL_OUTPUT
        ERROR_VARIABLE UNINSTALL_ERROR
)
if (NOT UNINSTALL_RESULT EQUAL 0)
    message(FATAL_ERROR "SDK uninstall failed:\n${UNINSTALL_OUTPUT}${UNINSTALL_ERROR}")
endif ()
if (EXISTS "${INSTALL_PREFIX}")
    message(FATAL_ERROR "SDK uninstall left the installation prefix behind")
endif ()
file(READ "${PROFILE_PATH}" PROFILE_CONTENT)
if (NOT PROFILE_CONTENT STREQUAL "export HUXERUI_TEST_VALUE=preserved\n")
    message(FATAL_ERROR "SDK uninstall did not restore unrelated profile content")
endif ()

# Verify running the bundled installer directly from an extracted release archive without --archive or .sha256.
set(EXTRACTED_ROOT "${TEST_ROOT}/extracted")
file(MAKE_DIRECTORY "${EXTRACTED_ROOT}")
file(ARCHIVE_EXTRACT INPUT "${ARCHIVE_PATH}" DESTINATION "${EXTRACTED_ROOT}")
set(BUNDLED_SDK "${EXTRACTED_ROOT}/${PACKAGE_FILE_NAME}")
set(BUNDLED_INSTALLER "${BUNDLED_SDK}/install.sh")
if (NOT EXISTS "${BUNDLED_INSTALLER}")
    message(FATAL_ERROR "Extracted SDK archive is missing bundled install.sh")
endif ()

set(BUNDLED_PREFIX "${TEST_ROOT}/Bundled Install/custom sdk")
execute_process(
        COMMAND "${BUNDLED_INSTALLER}"
                "${BUNDLED_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        WORKING_DIRECTORY "${BUNDLED_SDK}"
        RESULT_VARIABLE BUNDLED_RESULT
        OUTPUT_VARIABLE BUNDLED_OUTPUT
        ERROR_VARIABLE BUNDLED_ERROR
)
if (NOT BUNDLED_RESULT EQUAL 0)
    message(FATAL_ERROR "Bundled SDK installation failed:\n${BUNDLED_OUTPUT}${BUNDLED_ERROR}")
endif ()
if (NOT EXISTS "${BUNDLED_PREFIX}/bin/huxerui")
    message(FATAL_ERROR "Bundled SDK installer did not copy the CLI to the target prefix")
endif ()
if (NOT EXISTS "${BUNDLED_SDK}/bin/huxerui")
    message(FATAL_ERROR "Bundled SDK installer removed files from the extracted source directory")
endif ()
execute_process(
        COMMAND /bin/sh "${VERIFY_SCRIPT}" "${PROFILE_PATH}" "${BUNDLED_PREFIX}"
        RESULT_VARIABLE BUNDLED_VERIFY_RESULT
        OUTPUT_VARIABLE BUNDLED_VERIFY_OUTPUT
        ERROR_VARIABLE BUNDLED_VERIFY_ERROR
)
if (NOT BUNDLED_VERIFY_RESULT EQUAL 0 OR NOT BUNDLED_VERIFY_OUTPUT MATCHES "huxerui [0-9]+\\.[0-9]+\\.[0-9]+")
    message(FATAL_ERROR "Bundled SDK installed environment is invalid:\n${BUNDLED_VERIFY_OUTPUT}${BUNDLED_VERIFY_ERROR}")
endif ()

# Verify zero-argument default installation into HOME when invoked from inside the extracted SDK.
set(FAKE_HOME "${TEST_ROOT}/fake-home")
file(MAKE_DIRECTORY "${FAKE_HOME}")
if (HOST_PLATFORM STREQUAL "macos")
    set(DEFAULT_HOME_PREFIX "${FAKE_HOME}/Library/Developer/HuxerUI")
else ()
    set(DEFAULT_HOME_PREFIX "${FAKE_HOME}/.local/share/HuxerUI")
endif ()
execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env "HOME=${FAKE_HOME}" "SHELL=/bin/sh"
                "${BUNDLED_INSTALLER}" --yes
        WORKING_DIRECTORY "${BUNDLED_SDK}"
        RESULT_VARIABLE DEFAULT_BUNDLED_RESULT
        OUTPUT_VARIABLE DEFAULT_BUNDLED_OUTPUT
        ERROR_VARIABLE DEFAULT_BUNDLED_ERROR
)
if (NOT DEFAULT_BUNDLED_RESULT EQUAL 0)
    message(FATAL_ERROR "Default bundled SDK installation failed:\n${DEFAULT_BUNDLED_OUTPUT}${DEFAULT_BUNDLED_ERROR}")
endif ()
if (NOT EXISTS "${DEFAULT_HOME_PREFIX}/bin/huxerui")
    message(FATAL_ERROR "Default bundled SDK installer did not publish to ${DEFAULT_HOME_PREFIX}")
endif ()
if (NOT EXISTS "${FAKE_HOME}/.profile")
    message(FATAL_ERROR "Default bundled SDK installer did not create ${FAKE_HOME}/.profile")
endif ()

# Verify in-place registration from inside the extracted SDK directory using ".".
execute_process(
        COMMAND "${BUNDLED_INSTALLER}"
                "."
                --profile "${PROFILE_PATH}"
                --yes
        WORKING_DIRECTORY "${BUNDLED_SDK}"
        RESULT_VARIABLE IN_PLACE_RESULT
        OUTPUT_VARIABLE IN_PLACE_OUTPUT
        ERROR_VARIABLE IN_PLACE_ERROR
)
if (NOT IN_PLACE_RESULT EQUAL 0)
    message(FATAL_ERROR "In-place SDK registration failed:\n${IN_PLACE_OUTPUT}${IN_PLACE_ERROR}")
endif ()
execute_process(
        COMMAND /bin/sh "${VERIFY_SCRIPT}" "${PROFILE_PATH}" "${BUNDLED_SDK}"
        RESULT_VARIABLE IN_PLACE_VERIFY_RESULT
        OUTPUT_VARIABLE IN_PLACE_VERIFY_OUTPUT
        ERROR_VARIABLE IN_PLACE_VERIFY_ERROR
)
if (NOT IN_PLACE_VERIFY_RESULT EQUAL 0 OR NOT IN_PLACE_VERIFY_OUTPUT MATCHES "huxerui [0-9]+\\.[0-9]+\\.[0-9]+")
    message(FATAL_ERROR "In-place SDK registration environment is invalid:\n${IN_PLACE_VERIFY_OUTPUT}${IN_PLACE_VERIFY_ERROR}")
endif ()

# Reject nested and conflicting prefix arguments.
execute_process(
        COMMAND "${BUNDLED_INSTALLER}"
                "${BUNDLED_SDK}/nested"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE NESTED_RESULT
        OUTPUT_VARIABLE NESTED_OUTPUT
        ERROR_VARIABLE NESTED_ERROR
)
if (NESTED_RESULT EQUAL 0 OR NOT NESTED_ERROR MATCHES "cannot be inside the source SDK directory")
    message(FATAL_ERROR "Bundled SDK installer allowed a nested prefix:\n${NESTED_OUTPUT}${NESTED_ERROR}")
endif ()

execute_process(
        COMMAND "${BUNDLED_INSTALLER}"
                "${BUNDLED_PREFIX}"
                --prefix "${BUNDLED_PREFIX}"
                --profile "${PROFILE_PATH}"
                --yes
        RESULT_VARIABLE CONFLICT_RESULT
        OUTPUT_VARIABLE CONFLICT_OUTPUT
        ERROR_VARIABLE CONFLICT_ERROR
)
if (CONFLICT_RESULT EQUAL 0 OR NOT CONFLICT_ERROR MATCHES "cannot be combined with a positional installation path")
    message(FATAL_ERROR "Installer accepted both positional prefix and --prefix:\n${CONFLICT_OUTPUT}${CONFLICT_ERROR}")
endif ()

file(REMOVE_RECURSE "${TEST_ROOT}")
