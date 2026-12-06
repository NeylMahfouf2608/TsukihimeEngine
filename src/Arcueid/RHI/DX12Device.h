#pragma once

#include <directx/d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <string>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    struct DeviceDesc {
#ifdef _DEBUG
        bool enableDebugLayer = true;
        bool enableGpuValidation = false;
#else
        bool enableDebugLayer = false;
        bool enableGpuValidation = false;
#endif
    };

    class DX12Device {
    public:
        DX12Device() = default;
        ~DX12Device();

        DX12Device(const DX12Device&) = delete;
        DX12Device& operator=(const DX12Device&) = delete;

        void Initialize(const DeviceDesc& desc = {});
        void Shutdown() noexcept;

        [[nodiscard]] ID3D12Device10* GetD3D12Device() const noexcept { return m_device.Get(); }
        [[nodiscard]] IDXGIFactory7* GetFactory() const noexcept { return m_factory.Get(); }
        [[nodiscard]] IDXGIAdapter4* GetAdapter() const noexcept { return m_adapter.Get(); }
        [[nodiscard]] const std::wstring& GetAdapterName() const noexcept { return m_adapterName; }

    private:
        void EnableDebugLayer(bool enableGpuValidation);
        void SelectAdapter();
        void VerifyFeatures() const;
        void ConfigureInfoQueue() const;

        ComPtr<IDXGIFactory7> m_factory;
        ComPtr<IDXGIAdapter4> m_adapter;
        ComPtr<ID3D12Device10> m_device;
        std::wstring m_adapterName;
    };

} // namespace Arcueid::RHI::DX12