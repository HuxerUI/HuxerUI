if (TARGET HuxerUI::huxerui_static)
    set(HUXERUI_TEST_LIBRARY HuxerUI::huxerui_static)
else ()
    set(HUXERUI_TEST_LIBRARY HuxerUI::huxerui)
endif ()

include("${HUXERUI_PROJECT_DIR}/3dparty/catch2/huxerui_3p.cmake")
if (EMSCRIPTEN)
    target_compile_options(huxerui_3p_catch2 PRIVATE -fexceptions)
endif ()

file(TO_CMAKE_PATH "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}" HUXERUI_TEST_BUILTIN_RESOURCE_PACKAGE)
set(HUXERUI_TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

add_library(huxerui_runtime_test_support OBJECT "${HUXERUI_TEST_DIR}/support/runtime_test_support.cpp")
target_compile_features(huxerui_runtime_test_support PRIVATE cxx_std_20)
target_compile_options(huxerui_runtime_test_support PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive-;/utf-8>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>"
)
target_include_directories(huxerui_runtime_test_support PRIVATE
        "${HUXERUI_PROJECT_DIR}/src"
        "${HUXERUI_TEST_DIR}/support"
)
target_link_libraries(huxerui_runtime_test_support PRIVATE HuxerUI3p::Catch2 ${HUXERUI_TEST_LIBRARY})
if (EMSCRIPTEN)
    target_compile_options(huxerui_runtime_test_support PRIVATE -fexceptions)
endif ()

function(huxerui_add_test_suite target_name test_name)
    cmake_parse_arguments(TEST "" "MAIN;CATCH2_TARGET" "SOURCES;LIBRARIES;LABELS" ${ARGN})
    if (NOT TEST_MAIN)
        set(TEST_MAIN "${HUXERUI_TEST_DIR}/tests_main.cpp")
    endif ()
    if (NOT TEST_CATCH2_TARGET)
        set(TEST_CATCH2_TARGET HuxerUI3p::Catch2)
    endif ()
    set(test_support_objects)
    if ("${HUXERUI_TEST_LIBRARY}" IN_LIST TEST_LIBRARIES)
        list(APPEND test_support_objects $<TARGET_OBJECTS:huxerui_runtime_test_support>)
    endif ()
    add_executable(${target_name} "${TEST_MAIN}" ${TEST_SOURCES} ${test_support_objects})
    target_compile_features(${target_name} PRIVATE cxx_std_20)
    target_compile_options(${target_name} PRIVATE
            "$<$<CXX_COMPILER_ID:MSVC>:/W4;/permissive-;/utf-8>"
            "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>"
    )
    target_include_directories(${target_name} PRIVATE
            "${HUXERUI_PROJECT_DIR}/src"
            "${HUXERUI_TEST_DIR}/support"
    )
    target_link_libraries(${target_name} PRIVATE ${TEST_CATCH2_TARGET} ${TEST_LIBRARIES})
    if (EMSCRIPTEN)
        set_target_properties(${target_name} PROPERTIES _HUXERUI_WEB_TEST TRUE SUFFIX ".cjs")
        # Deep scene tests exceed Node's default V8 call stack with Asyncify-instrumented Wasm.
        # This host stack limit is separate from Asyncify's saved stack below.
        set_property(TARGET ${target_name} APPEND PROPERTY CROSSCOMPILING_EMULATOR --stack-size=4096)
        target_compile_options(${target_name} PRIVATE -fexceptions)
        target_link_options(${target_name} PRIVATE
                -fexceptions
                "-sMODULARIZE=0"
                "-sEXPORT_ES6=0"
                "-sENVIRONMENT=node"
                "-sNO_EXIT_RUNTIME=0"
                "-sNODERAWFS=1"
                "-sASYNCIFY=1"
                "-sASYNCIFY_STACK_SIZE=65536"
        )
    endif ()
    add_test(NAME ${test_name} COMMAND ${target_name})
    set_tests_properties(${test_name} PROPERTIES LABELS "${TEST_LABELS}")
endfunction()

add_subdirectory(unit)
add_subdirectory(runtime)
add_subdirectory(platform)
add_subdirectory(codegen)
add_subdirectory(resource_compiler)
add_subdirectory(cli)
add_subdirectory(cmake)
add_subdirectory(scripts)
include(support/header_checks.cmake)
