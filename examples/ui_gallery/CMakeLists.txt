huxerui_add_example(
        example_ui_gallery
        "HuxerUI Gallery"
        "com.huxerui.ui-gallery"
)

target_sources(example_ui_gallery PRIVATE artwork.cpp trip.cpp library.cpp photos.cpp motion.cpp ../transition/effects.cpp)

huxerui_add_resources(example_ui_gallery
        ROOT "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        NAMESPACE "ui_gallery"
)
