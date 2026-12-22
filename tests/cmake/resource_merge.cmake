foreach (required_variable IN ITEMS SOURCE_DIRECTORY WORK_DIRECTORY HOST_GENERATOR)
    if (NOT DEFINED ${required_variable})
        message(FATAL_ERROR "${required_variable} is required")
    endif ()
endforeach ()

string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef TEST_NONCE)
set(TEST_ROOT "${WORK_DIRECTORY}/huxerui-resource-merge-${TEST_NONCE}")
set(PROJECT_ROOT "${TEST_ROOT}/source")
set(BUILD_ROOT "${TEST_ROOT}/build")
file(MAKE_DIRECTORY
        "${PROJECT_ROOT}/base/raw"
        "${PROJECT_ROOT}/base/strings"
        "${PROJECT_ROOT}/translations/strings-fr/nested"
        "${PROJECT_ROOT}/translations/raw-fr"
        "${PROJECT_ROOT}/framework-override/raw"
        "${PROJECT_ROOT}/leaf/include"
        "${PROJECT_ROOT}/leaf/resources/raw"
        "${PROJECT_ROOT}/plain_lib/resources/raw"
        "${PROJECT_ROOT}/legacy_lib/resources/raw"
        "${PROJECT_ROOT}/library/resources/raw"
        "${PROJECT_ROOT}/override/raw"
        "${PROJECT_ROOT}/resources/raw"
        "${PROJECT_ROOT}/transitive-override/raw"
)
file(WRITE "${PROJECT_ROOT}/main.cpp" "int main() { return 0; }\n")
file(WRITE "${PROJECT_ROOT}/resource_app.cpp" "#include <leaf.h>\nint wrapped();\nint main() { return wrapped() - leaf(); }\n")
file(WRITE "${PROJECT_ROOT}/wrapper.cpp" "#include <leaf.h>\nint wrapped() { return leaf(); }\n")
file(WRITE "${PROJECT_ROOT}/leaf/include/leaf.h" "#pragma once\nint leaf();\n")
file(WRITE "${PROJECT_ROOT}/leaf/leaf.cpp" "#include <leaf.h>\nint leaf() { return 42; }\n")
file(WRITE "${PROJECT_ROOT}/leaf/resources/raw/transitive.txt" "leaf")
file(WRITE "${PROJECT_ROOT}/leaf/resources/raw/override.txt" "library")
file(WRITE "${PROJECT_ROOT}/plain_lib/plain.cpp" "int plain_lib_value() { return 7; }\n")
file(WRITE "${PROJECT_ROOT}/plain_lib/resources/raw/native_link.txt" "via_target_link_libraries")
file(WRITE "${PROJECT_ROOT}/legacy_lib/legacy.cpp" "int legacy_lib_value() { return 3; }\n")
file(WRITE "${PROJECT_ROOT}/legacy_lib/resources/raw/legacy.txt" "via_deprecated_inline_resources")
file(WRITE "${PROJECT_ROOT}/transitive-override/raw/override.txt" "application")
file(WRITE "${PROJECT_ROOT}/base/raw/config.txt" "base")
file(WRITE "${PROJECT_ROOT}/base/strings/common.properties" "title = Hello\n")
file(WRITE "${PROJECT_ROOT}/translations/strings-fr/nested/menu.properties" "title = Bonjour\n")
file(WRITE "${PROJECT_ROOT}/translations/raw-fr/config.txt" "translated")
file(WRITE "${PROJECT_ROOT}/base/raw/kept.txt" "kept")
file(WRITE "${PROJECT_ROOT}/library/resources/raw/tool.txt" "library")
file(WRITE "${PROJECT_ROOT}/override/raw/config.txt" "override")
file(WRITE "${PROJECT_ROOT}/resources/raw/framework.txt" "framework")
file(WRITE "${PROJECT_ROOT}/resources/raw/framework-kept.txt" "framework-kept")
file(WRITE "${PROJECT_ROOT}/framework-override/raw/framework.txt" "application")
file(WRITE "${PROJECT_ROOT}/library/CMakeLists.txt"
        "huxerui_add_resources(resource_app\n"
        "        ROOT \"${PROJECT_ROOT}/library/resources\"\n"
        "        NAMESPACE editor\n"
        ")\n"
)
file(WRITE "${PROJECT_ROOT}/leaf/CMakeLists.txt"
        "huxerui_add_library(resource_leaf SOURCES leaf.cpp PUBLIC_INCLUDES \"${PROJECT_ROOT}/leaf/include\")\n"
        "huxerui_add_resources(resource_leaf ROOT resources NAMESPACE leaf)\n"
)
file(WRITE "${PROJECT_ROOT}/plain_lib/CMakeLists.txt"
        "add_library(plain_huxerui_lib STATIC plain.cpp)\n"
        "huxerui_configure_library(plain_huxerui_lib)\n"
        "huxerui_add_resources(plain_huxerui_lib ROOT resources NAMESPACE plain)\n"
)
file(WRITE "${PROJECT_ROOT}/legacy_lib/CMakeLists.txt"
        "huxerui_add_library(legacy_huxerui_lib SOURCES legacy.cpp RESOURCES resources RESOURCE_NAMESPACE legacy)\n"
)
file(WRITE "${PROJECT_ROOT}/CMakeLists.txt"
        "cmake_minimum_required(VERSION 3.20)\n"
        "project(huxerui_resource_merge LANGUAGES CXX)\n"
        "set(HUXERUI_HOST_TOOL_ROOT \"${SOURCE_DIRECTORY}/tools/prebuilt\")\n"
        "set(HUXERUI_PROJECT_DIR \"${PROJECT_ROOT}\")\n"
        "include(\"${SOURCE_DIRECTORY}/cmake/HuxerUIBuild.cmake\")\n"
        "add_library(framework INTERFACE)\n"
        "add_library(HuxerUI::huxerui_static ALIAS framework)\n"
        "add_executable(no_resource_app main.cpp)\n"
        "_huxerui_schedule_resources(no_resource_app)\n"
        "add_executable(resource_app MACOSX_BUNDLE resource_app.cpp)\n"
        "_huxerui_compile_builtin_resources(resource_app HUXERUI_BUILTIN_RESOURCE_PACKAGE)\n"
        "_huxerui_append_resource_package_input(resource_app \"\${HUXERUI_BUILTIN_RESOURCE_PACKAGE}\")\n"
        "add_subdirectory(plain_lib)\n"
        "target_link_libraries(resource_app PRIVATE plain_huxerui_lib)\n"
        "add_subdirectory(legacy_lib)\n"
        "target_link_libraries(resource_app PRIVATE legacy_huxerui_lib)\n"
        "huxerui_add_library(resource_wrapper SOURCES wrapper.cpp)\n"
        "huxerui_use_library(resource_app TARGET resource_wrapper)\n"
        "huxerui_use_library(resource_wrapper PUBLIC TARGET resource_leaf PATH leaf)\n"
        "add_subdirectory(library)\n"
        "huxerui_add_resources(resource_app ROOT base NAMESPACE app)\n"
        "huxerui_add_resources(resource_app ROOT override NAMESPACE app)\n"
        "huxerui_add_resources(resource_app ROOT translations NAMESPACE app)\n"
        "huxerui_add_resources(resource_app ROOT framework-override NAMESPACE huxerui)\n"
        "huxerui_add_resources(resource_app ROOT transitive-override NAMESPACE leaf)\n"
)

execute_process(
        COMMAND "${CMAKE_COMMAND}"
                -S "${PROJECT_ROOT}"
                -B "${BUILD_ROOT}"
                -G "${HOST_GENERATOR}"
                -DCMAKE_BUILD_TYPE=Debug
        RESULT_VARIABLE CONFIGURE_RESULT
        OUTPUT_VARIABLE CONFIGURE_OUTPUT
        ERROR_VARIABLE CONFIGURE_ERROR
)
if (NOT CONFIGURE_RESULT EQUAL 0)
    message(FATAL_ERROR
            "Resource merge configure failed:\n${CONFIGURE_OUTPUT}${CONFIGURE_ERROR}"
    )
endif ()
if (NOT "${CONFIGURE_OUTPUT}${CONFIGURE_ERROR}" MATCHES "huxerui_add_library\\(\\) RESOURCES and RESOURCE_NAMESPACE are deprecated")
    message(FATAL_ERROR
            "Deprecated inline RESOURCES did not emit a deprecation warning:\n${CONFIGURE_OUTPUT}${CONFIGURE_ERROR}"
    )
endif ()

execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${BUILD_ROOT}"
                --config Debug
                --target no_resource_app resource_app
        RESULT_VARIABLE BUILD_RESULT
        OUTPUT_VARIABLE BUILD_OUTPUT
        ERROR_VARIABLE BUILD_ERROR
)
if (NOT BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR
            "Resource merge build failed:\n${BUILD_OUTPUT}${BUILD_ERROR}"
    )
endif ()
if (EXISTS "${BUILD_ROOT}/huxerui-resources/no_resource_app")
    message(FATAL_ERROR "Resource scheduling created output for a target without resources")
endif ()
if (EXISTS "${BUILD_ROOT}/huxerui-resources/resource_wrapper")
    message(FATAL_ERROR "Forwarding library without own resources should not generate an intermediate resource package")
endif ()
file(GLOB_RECURSE STAGED_LIBRARY_RESOURCES LIST_DIRECTORIES true "${BUILD_ROOT}/*")
list(FILTER STAGED_LIBRARY_RESOURCES INCLUDE REGEX "(plain_huxerui_lib|resource_leaf)[^/]*\\.resources$")
if (STAGED_LIBRARY_RESOURCES)
    message(FATAL_ERROR "Static libraries must not stage desktop .resources directories: ${STAGED_LIBRARY_RESOURCES}")
endif ()

set(RESOURCE_OUTPUT "${BUILD_ROOT}/huxerui-resources/resource_app")
set(BUILTIN_RESOURCE_OUTPUT "${BUILD_ROOT}/huxerui-builtin-resources")
file(READ "${RESOURCE_OUTPUT}/package/huxerui/app/raw/config.txt" CONFIG_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/app/raw-fr/config.txt" TRANSLATED_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/app/raw/kept.txt" KEPT_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/editor/raw/tool.txt" LIBRARY_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/huxerui/raw/framework.txt" FRAMEWORK_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/huxerui/raw/framework-kept.txt" FRAMEWORK_KEPT_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/leaf/raw/transitive.txt" TRANSITIVE_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/leaf/raw/override.txt" TRANSITIVE_OVERRIDE_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/plain/raw/native_link.txt" NATIVE_LINK_VALUE)
file(READ "${RESOURCE_OUTPUT}/package/huxerui/legacy/raw/legacy.txt" LEGACY_LINK_VALUE)
file(READ "${RESOURCE_OUTPUT}/include/app_resources.h" APP_HEADER)
file(READ "${RESOURCE_OUTPUT}/include/editor_resources.h" LIBRARY_HEADER)
file(READ "${RESOURCE_OUTPUT}/include/huxerui_resources.h" FRAMEWORK_HEADER)
file(READ "${BUILTIN_RESOURCE_OUTPUT}/include/huxerui_builtin_resources.h" BUILTIN_HEADER)
if (NOT CONFIG_VALUE STREQUAL "override"
        OR NOT KEPT_VALUE STREQUAL "kept"
        OR NOT TRANSLATED_VALUE STREQUAL "translated"
        OR NOT LIBRARY_VALUE STREQUAL "library"
        OR NOT FRAMEWORK_VALUE STREQUAL "application"
        OR NOT FRAMEWORK_KEPT_VALUE STREQUAL "framework-kept"
        OR NOT TRANSITIVE_VALUE STREQUAL "leaf"
        OR NOT TRANSITIVE_OVERRIDE_VALUE STREQUAL "application"
        OR NOT NATIVE_LINK_VALUE STREQUAL "via_target_link_libraries"
        OR NOT LEGACY_LINK_VALUE STREQUAL "via_deprecated_inline_resources")
    message(FATAL_ERROR "Ordered resource merge produced unexpected payloads")
endif ()
if (NOT APP_HEADER MATCHES "namespace app \\{"
        OR APP_HEADER MATCHES "namespace app_resources"
        OR NOT LIBRARY_HEADER MATCHES "namespace editor \\{"
        OR NOT FRAMEWORK_HEADER MATCHES "framework_txt"
        OR NOT FRAMEWORK_HEADER MATCHES "framework_kept_txt")
    message(FATAL_ERROR "Ordered resource merge produced unexpected headers")
endif ()
if (NOT EXISTS "${BUILTIN_RESOURCE_OUTPUT}/package/huxerui/huxerui/raw/framework.txt"
        OR NOT BUILTIN_HEADER MATCHES "framework_txt")
    message(FATAL_ERROR "Built-in resource generation produced unexpected output")
endif ()
if (EXISTS "${RESOURCE_OUTPUT}/resources.stamp"
        OR EXISTS "${RESOURCE_OUTPUT}/fragments"
        OR EXISTS "${RESOURCE_OUTPUT}/roots")
    message(FATAL_ERROR "Resource merge retained intermediate output")
endif ()

# Keep the changed resource plan newer than generated outputs on build tools with one-second timestamp precision.
execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 1)
file(REMOVE "${PROJECT_ROOT}/base/raw/kept.txt")
file(REMOVE "${PROJECT_ROOT}/translations/raw-fr/config.txt")
file(REMOVE "${PROJECT_ROOT}/resources/raw/framework-kept.txt")
execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${BUILD_ROOT}"
                --config Debug
                --target resource_app
        RESULT_VARIABLE REBUILD_RESULT
        OUTPUT_VARIABLE REBUILD_OUTPUT
        ERROR_VARIABLE REBUILD_ERROR
)
if (NOT REBUILD_RESULT EQUAL 0)
    message(FATAL_ERROR
            "Resource merge rebuild failed:\n${REBUILD_OUTPUT}${REBUILD_ERROR}"
    )
endif ()
file(READ "${RESOURCE_OUTPUT}/include/app_resources.h" UPDATED_APP_HEADER)
file(READ "${RESOURCE_OUTPUT}/include/huxerui_resources.h" UPDATED_FRAMEWORK_HEADER)
file(READ "${BUILTIN_RESOURCE_OUTPUT}/include/huxerui_builtin_resources.h" UPDATED_BUILTIN_HEADER)
if (EXISTS "${RESOURCE_OUTPUT}/package/huxerui/app/raw/kept.txt"
        OR EXISTS "${RESOURCE_OUTPUT}/package/huxerui/app/raw-fr/config.txt"
        OR NOT EXISTS "${RESOURCE_OUTPUT}/package/huxerui/app/raw/config.txt"
        OR UPDATED_APP_HEADER MATCHES "kept_txt")
    message(FATAL_ERROR "Resource merge retained a deleted resource")
endif ()
if (EXISTS "${RESOURCE_OUTPUT}/package/huxerui/huxerui/raw/framework-kept.txt"
        OR UPDATED_FRAMEWORK_HEADER MATCHES "framework_kept_txt"
        OR EXISTS "${BUILTIN_RESOURCE_OUTPUT}/package/huxerui/huxerui/raw/framework-kept.txt"
        OR UPDATED_BUILTIN_HEADER MATCHES "framework_kept_txt")
    message(FATAL_ERROR "Built-in resource generation retained a deleted resource")
endif ()

set(OVERLAP_PROJECT_ROOT "${TEST_ROOT}/overlap-source")
set(OVERLAP_BUILD_ROOT "${TEST_ROOT}/overlap-build")
file(MAKE_DIRECTORY
        "${OVERLAP_PROJECT_ROOT}/resources/raw"
        "${OVERLAP_PROJECT_ROOT}/resources/nested/raw"
)
file(WRITE "${OVERLAP_PROJECT_ROOT}/main.cpp" "int main() { return 0; }\n")
file(WRITE "${OVERLAP_PROJECT_ROOT}/resources/raw/value.txt" "value")
file(WRITE "${OVERLAP_PROJECT_ROOT}/resources/nested/raw/nested.txt" "nested")
file(WRITE "${OVERLAP_PROJECT_ROOT}/CMakeLists.txt"
        "cmake_minimum_required(VERSION 3.20)\n"
        "project(huxerui_overlapping_resource_roots LANGUAGES CXX)\n"
        "set(HUXERUI_HOST_TOOL_ROOT \"${SOURCE_DIRECTORY}/tools/prebuilt\")\n"
        "include(\"${SOURCE_DIRECTORY}/cmake/HuxerUIResources.cmake\")\n"
        "add_executable(resource_app main.cpp)\n"
        "huxerui_add_resources(resource_app ROOT resources NAMESPACE app)\n"
        "huxerui_add_resources(resource_app ROOT resources/nested NAMESPACE editor)\n"
)
execute_process(
        COMMAND "${CMAKE_COMMAND}"
                -S "${OVERLAP_PROJECT_ROOT}"
                -B "${OVERLAP_BUILD_ROOT}"
                -G "${HOST_GENERATOR}"
                -DCMAKE_BUILD_TYPE=Debug
        RESULT_VARIABLE OVERLAP_CONFIGURE_RESULT
        OUTPUT_VARIABLE OVERLAP_CONFIGURE_OUTPUT
        ERROR_VARIABLE OVERLAP_CONFIGURE_ERROR
)
if (OVERLAP_CONFIGURE_RESULT EQUAL 0)
    message(FATAL_ERROR "Overlapping resource roots configure unexpectedly succeeded")
endif ()
if (NOT "${OVERLAP_CONFIGURE_OUTPUT}${OVERLAP_CONFIGURE_ERROR}"
        MATCHES "ROOT overlaps a root already registered")
    message(FATAL_ERROR
            "Overlapping resource roots configure failed for an unexpected reason:\n"
            "${OVERLAP_CONFIGURE_OUTPUT}${OVERLAP_CONFIGURE_ERROR}"
    )
endif ()

set(PREBUILT_RESOURCE_ROOT "${TEST_ROOT}/prebuilt-resource-source")
set(PREBUILT_RESOURCE_BUILD "${TEST_ROOT}/prebuilt-resource-build")
file(MAKE_DIRECTORY
        "${PREBUILT_RESOURCE_ROOT}/prebuilt_pkg"
        "${PREBUILT_RESOURCE_ROOT}/imported_raw/resources/raw"
)
file(WRITE "${PREBUILT_RESOURCE_ROOT}/main.cpp" "int main() { return 0; }\n")
file(WRITE "${PREBUILT_RESOURCE_ROOT}/imported_raw/resources/raw/imported_raw.txt" "from_imported_root")
file(WRITE "${PREBUILT_RESOURCE_ROOT}/prebuilt_pkg/CMakeLists.txt"
        "add_library(prebuilt_pkg_lib INTERFACE IMPORTED GLOBAL)\n"
        "add_library(PrebuiltPkg::PrebuiltPkg ALIAS prebuilt_pkg_lib)\n"
        "huxerui_configure_library(prebuilt_pkg_lib)\n"
        "huxerui_add_resources(prebuilt_pkg_lib PACKAGE \"${BUILD_ROOT}/plain_lib/huxerui-resources/plain_huxerui_lib/package\")\n"
)
file(WRITE "${PREBUILT_RESOURCE_ROOT}/imported_raw/CMakeLists.txt"
        "add_library(imported_raw_lib INTERFACE IMPORTED GLOBAL)\n"
        "add_library(ImportedRaw::ImportedRaw ALIAS imported_raw_lib)\n"
        "huxerui_configure_library(imported_raw_lib)\n"
        "huxerui_add_resources(imported_raw_lib ROOT resources NAMESPACE imported_raw)\n"
)
file(WRITE "${PREBUILT_RESOURCE_ROOT}/CMakeLists.txt"
        "cmake_minimum_required(VERSION 3.20)\n"
        "project(huxerui_prebuilt_resources LANGUAGES CXX)\n"
        "set(HUXERUI_HOST_TOOL_ROOT \"${SOURCE_DIRECTORY}/tools/prebuilt\")\n"
        "include(\"${SOURCE_DIRECTORY}/cmake/HuxerUIBuild.cmake\")\n"
        "include(\"${SOURCE_DIRECTORY}/cmake/HuxerUILibraries.cmake\")\n"
        "add_library(framework INTERFACE)\n"
        "add_library(HuxerUI::huxerui_static ALIAS framework)\n"
        "add_executable(prebuilt_consumer main.cpp)\n"
        "huxerui_use_library(prebuilt_consumer TARGET PrebuiltPkg::PrebuiltPkg PATH prebuilt_pkg)\n"
        "huxerui_use_library(prebuilt_consumer TARGET ImportedRaw::ImportedRaw PATH imported_raw)\n"
)
execute_process(
        COMMAND "${CMAKE_COMMAND}"
                -S "${PREBUILT_RESOURCE_ROOT}"
                -B "${PREBUILT_RESOURCE_BUILD}"
                -G "${HOST_GENERATOR}"
                -DCMAKE_BUILD_TYPE=Debug
        RESULT_VARIABLE PREBUILT_RES_CONFIGURE_RESULT
        OUTPUT_VARIABLE PREBUILT_RES_CONFIGURE_OUTPUT
        ERROR_VARIABLE PREBUILT_RES_CONFIGURE_ERROR
)
if (NOT PREBUILT_RES_CONFIGURE_RESULT EQUAL 0)
    message(FATAL_ERROR
            "Prebuilt resource package configure failed:\n${PREBUILT_RES_CONFIGURE_OUTPUT}${PREBUILT_RES_CONFIGURE_ERROR}"
    )
endif ()
execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${PREBUILT_RESOURCE_BUILD}" --config Debug --target prebuilt_consumer
        RESULT_VARIABLE PREBUILT_RES_BUILD_RESULT
        OUTPUT_VARIABLE PREBUILT_RES_BUILD_OUTPUT
        ERROR_VARIABLE PREBUILT_RES_BUILD_ERROR
)
if (NOT PREBUILT_RES_BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR
            "Prebuilt resource package build failed:\n${PREBUILT_RES_BUILD_OUTPUT}${PREBUILT_RES_BUILD_ERROR}"
    )
endif ()
file(READ "${PREBUILT_RESOURCE_BUILD}/huxerui-resources/prebuilt_consumer/package/huxerui/plain/raw/native_link.txt"
        PREBUILT_PKG_PAYLOAD
)
file(READ "${PREBUILT_RESOURCE_BUILD}/huxerui-resources/prebuilt_consumer/package/huxerui/imported_raw/raw/imported_raw.txt"
        IMPORTED_RAW_PAYLOAD
)
if (NOT PREBUILT_PKG_PAYLOAD STREQUAL "via_target_link_libraries"
        OR NOT IMPORTED_RAW_PAYLOAD STREQUAL "from_imported_root")
    message(FATAL_ERROR "Prebuilt library resource packages were not merged into consumer output")
endif ()

file(REMOVE_RECURSE "${TEST_ROOT}")
