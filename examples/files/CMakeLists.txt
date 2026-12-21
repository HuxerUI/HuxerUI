huxerui_add_example(
        example_files
        "HuxerUI Files"
        "com.huxerui.files"
)

huxerui_add_resources(example_files
        ROOT "${CMAKE_CURRENT_SOURCE_DIR}/resources"
        NAMESPACE "files_example"
)
