add_executable(Shiki
    Shiki.cpp
)

target_link_libraries(Shiki
    PRIVATE
        Arcueid
        tsukihime_compiler_options
)

tsukihime_copy_runtime_dlls(Shiki)