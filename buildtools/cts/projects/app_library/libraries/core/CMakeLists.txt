huxerui_add_library(ctskit_core
        SOURCES
            src/core.cpp
        PUBLIC_INCLUDES
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

add_library(CtsKit::Core ALIAS ctskit_core)

huxerui_add_resources(ctskit_core
        ROOT resources
        NAMESPACE ctskit_core
)
