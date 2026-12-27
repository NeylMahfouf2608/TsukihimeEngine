add_executable(Ciel
    Ciel.cpp
    Test_memory.cpp
    RHI/Test_DX12Device.cpp
    RHI/Test_DX12CommandQueue.cpp
    RHI/Test_DX12DescriptorManager.cpp
    RHI/Test_DX12CommandContext.cpp
    RHI/Test_DX12Buffer.cpp
    RHI/Test_DX12Texture.cpp
    RHI/Test_DX12Pipeline.cpp
    Scene/Test_Scene.cpp
    Benchmarks/Bench_Arcueid.cpp
)

target_compile_definitions(Ciel PRIVATE
    ARCUEID_SHADER_DIR="${CMAKE_SOURCE_DIR}/src/Arcueid/shaders"
)

target_link_libraries(Ciel
    PRIVATE
        Arcueid
        Catch2::Catch2
        tsukihime_compiler_options
)

tsukihime_copy_runtime_dlls(Ciel)
include(Catch)
catch_discover_tests(Ciel)