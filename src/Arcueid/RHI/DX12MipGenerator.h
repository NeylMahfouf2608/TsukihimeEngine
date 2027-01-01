#pragma once

#include <directx/d3d12.h>
#include <wrl/client.h>
#include <cstdint>
#include <vector>   

namespace Arcueid::RHI::DX12 {
    class DX12CommandQueue;
    class DX12DescriptorManager;
    class DX12ShaderCompiler;
    class DX12Texture;

    class DX12MipmapGenerator {
    public:
        DX12MipmapGenerator() = default;
        ~DX12MipmapGenerator();
        DX12MipmapGenerator(const DX12MipmapGenerator&) = delete;
        DX12MipmapGenerator& operator=(const DX12MipmapGenerator&) = delete;

        void Initialize(ID3D12Device10* device, DX12DescriptorManager* descriptorManager,
                        const DX12ShaderCompiler& shaderCompiler);

        void Shutdown() noexcept;

        void RecordGenerate(ID3D12Device10* device, ID3D12GraphicsCommandList7* cmd,
                            DX12DescriptorManager* descriptorManager, DX12Texture& texture,
                            std::vector<uint32_t>& outTempUAVs) const;

        void Generate(ID3D12Device10* device, DX12CommandQueue* queue, DX12DescriptorManager* descriptorManager,
                      DX12Texture& texture) const;

    private:
        DX12DescriptorManager* m_descManager{nullptr};
        Microsoft::WRL::ComPtr<ID3D12RootSignature> m_rootSignature;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> m_pso;
        uint32_t m_linearClampSampler{0xFFFFFFFFu};
    };
} // namespace Arcueid::RHI::DX12
