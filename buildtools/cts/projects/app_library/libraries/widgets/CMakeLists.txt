huxerui_add_library(ctskit_widgets
        SOURCES
            src/widgets.cpp
        PUBLIC_INCLUDES
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

add_library(CtsKit::Widgets ALIAS ctskit_widgets)

huxerui_add_resources(ctskit_widgets
        ROOT resources
        NAMESPACE ctskit_widgets
)

huxerui_use_library(ctskit_widgets
        TARGET CtsKit::Core
        PATH "${CMAKE_CURRENT_SOURCE_DIR}/../core"
)
