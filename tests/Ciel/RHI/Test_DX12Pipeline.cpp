#include <catch2/catch_all.hpp>
#include "Arcueid/RHI/DX12Device.h"
#include "Arcueid/RHI/DX12ShaderCompiler.h"
#include "Arcueid/RHI/DX12RootSignature.h"
#include "Arcueid/RHI/DX12PipelineState.h"

using namespace Arcueid::RHI::DX12;

TEST_CASE("DX12ShaderCompiler, RootSignature, and Mesh PSO compile and validate", "[RHI][DX12]") {
    DX12Device device;
    REQUIRE_NOTHROW(device.Initialize());

    DX12ShaderCompiler compiler;
    REQUIRE_NOTHROW(compiler.Initialize());
    compiler.AddSearchPath(ARCUEID_SHADER_DIR);

    SECTION("Invalid shader module or entry point throws std::runtime_error") {
        REQUIRE_THROWS_AS(compiler.CompileFromFile("NonExistentShader", "main"), std::runtime_error);
        REQUIRE_THROWS_AS(compiler.CompileFromFile("GenerateMips", "invalidEntryPoint", "cs_6_6"), std::runtime_error);
    }

    SECTION("Project shaders compile to valid DXIL and build bindless Mesh PSO") {
        const ShaderBytecode cs = compiler.CompileFromFile("GenerateMips", "csMain", "cs_6_6");
        const ShaderBytecode as = compiler.CompileFromFile("MeshletPBR", "asMain", "sm_6_6");
        const ShaderBytecode ms = compiler.CompileFromFile("MeshletPBR", "msMain", "sm_6_6");
        const ShaderBytecode ps = compiler.CompileFromFile("MeshletPBR", "psMain", "sm_6_6");

        REQUIRE(cs.IsValid());
        REQUIRE(as.IsValid());
        REQUIRE(ms.IsValid());
        REQUIRE(ps.IsValid());

        DX12RootSignature rootSig;
        REQUIRE_NOTHROW(rootSig.InitializeBindless(device.GetD3D12Device()));
        REQUIRE(rootSig.GetD3D12RootSignature() != nullptr);

        // Full AS + MS + PS pipeline
        DX12PipelineState psoWithAS;
        MeshPipelineDesc desc{};
        desc.rootSignature = rootSig.GetD3D12RootSignature();
        desc.amplificationShader = &as;
        desc.meshShader = &ms;
        desc.pixelShader = &ps;
        desc.rtvFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.dsvFormat = DXGI_FORMAT_D32_FLOAT;
        desc.depthEnable = true;

        REQUIRE_NOTHROW(psoWithAS.InitializeMesh(device.GetD3D12Device(), desc));
        REQUIRE(psoWithAS.GetD3D12PipelineState() != nullptr);

        // MS + PS only (no AS)
        DX12PipelineState psoNoAS;
        desc.amplificationShader = nullptr;
        REQUIRE_NOTHROW(psoNoAS.InitializeMesh(device.GetD3D12Device(), desc));
        REQUIRE(psoNoAS.GetD3D12PipelineState() != nullptr);

        psoNoAS.Shutdown();
        psoWithAS.Shutdown();
        rootSig.Shutdown();
    }

    compiler.Shutdown();
    device.Shutdown();
}