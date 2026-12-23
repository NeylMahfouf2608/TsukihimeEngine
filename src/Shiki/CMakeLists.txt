add_executable(Shiki
    Shiki.cpp
)
target_compile_definitions(Shiki PRIVATE
    ARCUEID_SHADER_DIR="${CMAKE_SOURCE_DIR}/src/arcueid/shaders"
)
target_link_libraries(Shiki
    PRIVATE
        Arcueid
        tsukihime_compiler_options
)

tsukihime_copy_runtime_dlls(Shiki)