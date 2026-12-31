#include "DX12Device.h"
#include <stdexcept>
#include <cassert>

namespace Arcueid::RHI::DX12 {

    DX12Device::~DX12Device() {
        Shutdown();
    }

    void DX12Device::Initialize(const DeviceDesc& desc) {
        if (desc.enableDebugLayer) {
            EnableDebugLayer(desc.enableGpuValidation);
        }

        UINT factoryFlags = desc.enableDebugLayer ? DXGI_CREATE_FACTORY_DEBUG : 0;
        if (FAILED(CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_factory)))) {
            throw std::runtime_error("Failed to create DXGI factory.");
        }

        SelectAdapter();

        if (FAILED(D3D12CreateDevice(m_adapter.Get(), D3D_FEATURE_LEVEL_12_1, IID_PPV_ARGS(&m_device)))) {
            throw std::runtime_error("Failed to create ID3D12Device10.");
        }

        if (desc.enableDebugLayer) {
            ConfigureInfoQueue();
        }

        VerifyFeatures();
    }

    void DX12Device::Shutdown() noexcept {
        m_device.Reset();
        m_adapter.Reset();
        m_factory.Reset();
        m_adapterName.clear();
    }

    void DX12Device::EnableDebugLayer(bool enableGpuValidation) {
        ComPtr<ID3D12Debug> debugController;
        if (FAILED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController)))) {
            return;
        }

        debugController->EnableDebugLayer();

        if (enableGpuValidation) {
            ComPtr<ID3D12Debug1> debugController1;
            if (SUCCEEDED(debugController.As(&debugController1))) {
                debugController1->SetEnableGPUBasedValidation(TRUE);
            }
        }
    }

    void DX12Device::SelectAdapter() {
        ComPtr<IDXGIAdapter4> candidate;
        for (UINT i = 0; m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                               IID_PPV_ARGS(&candidate)) != DXGI_ERROR_NOT_FOUND;
             ++i) {
            DXGI_ADAPTER_DESC3 desc{};
            candidate->GetDesc3(&desc);

            // Skip software adapters
            if (desc.Flags & DXGI_ADAPTER_FLAG3_SOFTWARE) {
                continue;
            }

            if (SUCCEEDED(
                    D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_12_1, __uuidof(ID3D12Device10), nullptr))) {
                m_adapter = candidate;
                m_adapterName = desc.Description;
                return;
            }
        }

        throw std::runtime_error("No compatible DirectX 12 Ultimate GPU found.");
    }

    void DX12Device::ConfigureInfoQueue() const {
        ComPtr<ID3D12InfoQueue> infoQueue;
        if (FAILED(m_device.As(&infoQueue))) {
            return;
        }

        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_CORRUPTION, TRUE);
        infoQueue->SetBreakOnSeverity(D3D12_MESSAGE_SEVERITY_ERROR, TRUE);
    }

    void DX12Device::VerifyFeatures() const {
        D3D12_FEATURE_DATA_SHADER_MODEL shaderModel{D3D_SHADER_MODEL_6_6};
        if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &shaderModel, sizeof(shaderModel))) ||
            shaderModel.HighestShaderModel < D3D_SHADER_MODEL_6_6) {
            throw std::runtime_error("GPU does not support Shader Model 6.6 (required for bindless).");
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
        if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options))) ||
            options.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3) {
            throw std::runtime_error("GPU does not support Resource Binding Tier 3.");
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7{};
        if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &options7, sizeof(options7))) ||
            options7.MeshShaderTier < D3D12_MESH_SHADER_TIER_1) {
            throw std::runtime_error("GPU does not support Mesh Shaders.");
        }

        D3D12_FEATURE_DATA_D3D12_OPTIONS12 options12{};
        if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &options12, sizeof(options12))) ||
            !options12.EnhancedBarriersSupported) {
            throw std::runtime_error("GPU does not support Enhanced Barriers.");
        }
    }

} // namespace Arcueid::RHI::DX12