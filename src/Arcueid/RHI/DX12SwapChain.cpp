#include "DX12SwapChain.h"
#include "DX12Device.h"
#include "DX12CommandQueue.h"
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    DX12SwapChain::~DX12SwapChain() {
        Shutdown();
    }

    void DX12SwapChain::Initialize(DX12Device* device, DX12CommandQueue* directQueue,
                                   DX12DescriptorManager* descriptorManager, void* nativeWindowHandle, uint32_t width,
                                   uint32_t height) {
        assert(device && directQueue && descriptorManager && nativeWindowHandle);
        m_device = device;
        m_directQueue = directQueue;
        m_descriptorManager = descriptorManager;
        m_width = width;
        m_height = height;

        BOOL allowTearing = FALSE;
        if (SUCCEEDED(m_device->GetFactory()->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing,
                                                                  sizeof(allowTearing)))) {
            m_tearingSupported = (allowTearing == TRUE);
        }

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = m_width;
        desc.Height = m_height;
        desc.Format = FORMAT;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = BUFFER_COUNT;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.Flags = m_tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;

        HWND hwnd = static_cast<HWND>(nativeWindowHandle);
        ComPtr<IDXGISwapChain1> swapChain1;
        if (FAILED(m_device->GetFactory()->CreateSwapChainForHwnd(m_directQueue->GetD3D12Queue(), hwnd, &desc, nullptr,
                                                                  nullptr, &swapChain1))) {
            throw std::runtime_error("Failed to create DXGI SwapChain.");
        }

        // Disable Alt+Enter fullscreen toggle
        m_device->GetFactory()->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

        if (FAILED(swapChain1.As(&m_swapChain))) {
            throw std::runtime_error("Failed to query IDXGISwapChain4.");
        }

        for (auto& rtv : m_rtvHandles) {
            rtv = m_descriptorManager->Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
            assert(rtv.IsValid());
        }

        CreateRenderTargetViews();
        m_currentBackBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
    }

    void DX12SwapChain::Shutdown() noexcept {
        if (m_directQueue) {
            m_directQueue->Flush();
        }

        ReleaseBackBuffers();

        if (m_descriptorManager) {
            for (auto& rtv : m_rtvHandles) {
                if (rtv.IsValid()) {
                    m_descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, rtv.index);
                    rtv = {};
                }
            }
        }

        m_swapChain.Reset();
        m_device = nullptr;
        m_directQueue = nullptr;
        m_descriptorManager = nullptr;
    }

    void DX12SwapChain::Resize(uint32_t width, uint32_t height) {
        if (width == 0 || height == 0 || (width == m_width && height == m_height)) {
            return;
        }

        m_directQueue->Flush();
        ReleaseBackBuffers();

        m_width = width;
        m_height = height;

        const UINT flags = m_tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        if (FAILED(m_swapChain->ResizeBuffers(BUFFER_COUNT, m_width, m_height, FORMAT, flags))) {
            throw std::runtime_error("Failed to resize SwapChain buffers.");
        }

        CreateRenderTargetViews();
        m_currentBackBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
    }

    void DX12SwapChain::Present(bool vsync) {
        const UINT syncInterval = vsync ? 1 : 0;
        const UINT flags = (!vsync && m_tearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0;

        if (FAILED(m_swapChain->Present(syncInterval, flags))) {
            throw std::runtime_error("SwapChain Present failed.");
        }

        m_currentBackBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
    }

    void DX12SwapChain::CreateRenderTargetViews() {
        ID3D12Device10* d3dDevice = m_device->GetD3D12Device();

        D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
        rtvDesc.Format = RTV_FORMAT;
        rtvDesc.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;

        for (uint32_t i = 0; i < BUFFER_COUNT; ++i) {
            if (FAILED(m_swapChain->GetBuffer(i, IID_PPV_ARGS(&m_backBuffers[i])))) {
                throw std::runtime_error("Failed to retrieve SwapChain back buffer.");
            }
            d3dDevice->CreateRenderTargetView(m_backBuffers[i].Get(), &rtvDesc, m_rtvHandles[i].cpuHandle);
        }
    }

    void DX12SwapChain::ReleaseBackBuffers() noexcept {
        for (auto& buffer : m_backBuffers) {
            buffer.Reset();
        }
    }

} // namespace Arcueid::RHI::DX12