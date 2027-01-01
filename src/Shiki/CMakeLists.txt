add_executable(Shiki
    Shiki.cpp
)

target_link_libraries(Shiki
    PRIVATE
        Arcueid
        tsukihime_compiler_options
)

add_custom_command(TARGET Shiki POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/src/Arcueid/shaders"
        "$<TARGET_FILE_DIR:Shiki>/shaders"
)

add_custom_command(TARGET Shiki POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${PROJECT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:Shiki>/assets"
)

tsukihime_copy_runtime_dlls(Shiki)