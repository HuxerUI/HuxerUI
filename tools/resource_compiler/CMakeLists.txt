cmake_minimum_required(VERSION 3.20)
project(huxerui_resource_compiler LANGUAGES CXX)

add_executable(huxerui_resource_compiler
        main.cpp
        compiler.cpp
        svg_compiler.cpp
)

target_compile_features(huxerui_resource_compiler PRIVATE cxx_std_20)
target_include_directories(huxerui_resource_compiler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../src/resources")
target_compile_options(huxerui_resource_compiler PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/W4>"
        "$<$<CXX_COMPILER_ID:MSVC>:/permissive->"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wextra>"
        "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wpedantic>"
)

option(HUXERUI_HOST_TOOLS_STATIC_RUNTIME
        "Link host tools against static C++ runtime libraries on Windows (MSVC) and Linux"
        ON
)

if (HUXERUI_HOST_TOOLS_STATIC_RUNTIME)
    if (MSVC AND NOT CMAKE_MSVC_RUNTIME_LIBRARY)
        set_target_properties(huxerui_resource_compiler PROPERTIES
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        )
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(huxerui_resource_compiler PRIVATE -static-libstdc++ -static-libgcc)
    endif ()
endif ()

set_target_properties(huxerui_resource_compiler PROPERTIES
        CXX_EXTENSIONS OFF
        OUTPUT_NAME "hrc"
)

install(TARGETS huxerui_resource_compiler RUNTIME DESTINATION ".")
