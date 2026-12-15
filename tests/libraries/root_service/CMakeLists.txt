huxerui_add_library(huxerui_test_library
        SOURCES
            src/library.cpp
        PUBLIC_INCLUDES
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
huxerui_add_resources(huxerui_test_library
        ROOT resources
        NAMESPACE huxerui_test_library
)

add_library(HuxerUI::test_library ALIAS huxerui_test_library)
