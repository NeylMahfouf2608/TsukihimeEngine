include(FetchContent)

set(DXHEADERS_BUILD_TEST OFF CACHE BOOL "" FORCE)
set(DXHEADERS_BUILD_GOOGLE_TEST OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    DirectX-Headers
    GIT_REPOSITORY https://github.com/microsoft/DirectX-Headers.git
    GIT_TAG        v1.614.1
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(DirectX-Headers)

set(AGILITY_SDK_VERSION "1.614.1")
FetchContent_Declare(
    agility_sdk
    URL "https://www.nuget.org/api/v2/package/Microsoft.Direct3D.D3D12/${AGILITY_SDK_VERSION}"
    DOWNLOAD_NAME "Microsoft.Direct3D.D3D12.${AGILITY_SDK_VERSION}.zip"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(agility_sdk)

FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        21866938dc8288aec83f31bb02e655a0d3847cd7
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(stb)

set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG        3.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(glfw)

FetchContent_Declare(
    fastgltf
    GIT_REPOSITORY https://github.com/spnda/fastgltf.git
    GIT_TAG        v0.8.0
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(fastgltf)

FetchContent_Declare(
    meshoptimizer
    GIT_REPOSITORY https://github.com/zeux/meshoptimizer.git
    GIT_TAG        v0.22
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(meshoptimizer)

set(SLANG_VERSION "2026.23.1")
FetchContent_Declare(
    slang
    URL "https://github.com/shader-slang/slang/releases/download/v${SLANG_VERSION}/slang-${SLANG_VERSION}-windows-x86_64.zip"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(slang)

FetchContent_Declare(
    dxc
    URL "https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/dxc_2025_07_14.zip"
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(dxc)

add_library(Slang::Slang SHARED IMPORTED GLOBAL)
set_target_properties(Slang::Slang PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${slang_SOURCE_DIR}/include"
    IMPORTED_IMPLIB "${slang_SOURCE_DIR}/lib/slang.lib"
    IMPORTED_LOCATION "${slang_SOURCE_DIR}/bin/slang.dll"
)

function(tsukihime_copy_runtime_dlls target_name)
    file(GLOB SLANG_RUNTIME_DLLS "${slang_SOURCE_DIR}/bin/*.dll")
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${SLANG_RUNTIME_DLLS}
            $<TARGET_FILE_DIR:${target_name}>
        COMMENT "Copying Slang runtime DLLs for ${target_name}"
    )

    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${dxc_SOURCE_DIR}/bin/x64/dxcompiler.dll"
            "${dxc_SOURCE_DIR}/bin/x64/dxil.dll"
            $<TARGET_FILE_DIR:${target_name}>
        COMMENT "Copying DXC runtime DLLs for ${target_name}"
    )

    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:${target_name}>/D3D12"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${agility_sdk_SOURCE_DIR}/build/native/bin/x64/D3D12Core.dll"
            "${agility_sdk_SOURCE_DIR}/build/native/bin/x64/d3d12SDKLayers.dll"
            "$<TARGET_FILE_DIR:${target_name}>/D3D12"
        COMMENT "Copying D3D12 Agility SDK DLLs for ${target_name}"
    )
endfunction()

if(TSUKIHIME_BUILD_TESTS)
    find_package(Catch2 3 CONFIG QUIET)
    if(NOT Catch2_FOUND)
        FetchContent_Declare(
            Catch2
            GIT_REPOSITORY https://github.com/catchorg/Catch2.git
            GIT_TAG        v3.7.1
            GIT_SHALLOW    TRUE
        )
        FetchContent_MakeAvailable(Catch2)
    endif()
endif()