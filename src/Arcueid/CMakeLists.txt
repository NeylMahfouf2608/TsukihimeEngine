add_library(Arcueid STATIC
    Arcueid.cpp
    pch.h
    framework.h
    RootAllocator.h
    LinearAllocator.h
    Platforms/Window.h
    Platforms/Window.cpp
    RHI/DX12Device.h
    RHI/DX12Device.cpp
    RHI/DX12CommandQueue.h
    RHI/DX12CommandQueue.cpp
    RHI/DX12CommandContext.h
    RHI/DX12CommandContext.cpp
    RHI/DX12DescriptorManager.h
    RHI/DX12DescriptorManager.cpp
    RHI/DX12SwapChain.h
    RHI/DX12SwapChain.cpp
 "RHI/DX12ShaderCompiler.h" "RHI/DX12ShaderCompiler.cpp" "RHI/DX12RootSignature.h" "RHI/DX12RootSignature.cpp" "RHI/DX12Buffer.h" "RHI/DX12Buffer.cpp" "RHI/DX12PipelineState.h" "RHI/DX12PipelineState.cpp" "RHI/DX12Texture.h" "RHI/DX12Texture.cpp" "Scene/Camera.h" "Scene/Camera.cpp" "Scene/CameraController.h" "Scene/CameraController.cpp" "Scene/Mesh.h" "Scene/Mesh.cpp" "Scene/Model.h" "Scene/Model.cpp" "Scene/stb_imageImpl.cpp" "RHI/DX12MipGenerator.h" "RHI/DX12MipGenerator.cpp")
target_include_directories(Arcueid
    PUBLIC
        ${CMAKE_SOURCE_DIR}/src
)
target_include_directories(Arcueid PUBLIC ${stb_SOURCE_DIR})
target_link_libraries(Arcueid
    PUBLIC
        Microsoft::DirectX-Headers
        Microsoft::DirectX-Guids
        Slang::Slang
        glfw
        d3d12
        dxgi
        dxguid
        dxcompiler
        meshoptimizer
        fastgltf::fastgltf

    PRIVATE
        tsukihime_compiler_options
)

target_precompile_headers(Arcueid
    PRIVATE
        pch.h
)