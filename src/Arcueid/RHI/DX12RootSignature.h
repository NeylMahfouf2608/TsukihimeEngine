#pragma once

#include <directx/d3d12.h>
#include <wrl/client.h>
#include <cstdint>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    class DX12RootSignature {
    public:
        static constexpr uint32_t ROOT_CONSTANTS_SLOT = 0;
        static constexpr uint32_t FRAME_CBV_SLOT = 1;
        static constexpr uint32_t NUM_ROOT_CONSTANTS = 16;

        DX12RootSignature() = default;
        ~DX12RootSignature();

        DX12RootSignature(const DX12RootSignature&) = delete;
        DX12RootSignature& operator=(const DX12RootSignature&) = delete;

        void InitializeBindless(ID3D12Device* device);
        void Shutdown() noexcept;

        [[nodiscard]] ID3D12RootSignature* GetD3D12RootSignature() const noexcept { return m_rootSignature.Get(); }

    private:
        ComPtr<ID3D12RootSignature> m_rootSignature;
    };

} // namespace Arcueid::RHI::DX12