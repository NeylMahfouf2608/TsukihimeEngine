add_executable(Ciel
    Ciel.cpp
    Test_memory.cpp
    test_sanity.cpp
    RHI/Test_DX12Device.cpp
    RHI/Test_DX12CommandQueue.cpp
 "RHI/Test_DX12DescriptorManager.cpp")

target_link_libraries(Ciel
    PRIVATE
        Arcueid
        Catch2::Catch2
        tsukihime_compiler_options
)

include(Catch)
catch_discover_tests(Ciel)
tsukihime_copy_runtime_dlls(Ciel)