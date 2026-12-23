#pragma once

#include <directx/d3d12.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <mutex>
#include <vector>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    struct DescriptorHandle {
        static constexpr uint32_t INVALID_INDEX = ~0u;

        uint32_t index{ INVALID_INDEX };
        D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle{ 0 };
        D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle{ 0 };

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return index != INVALID_INDEX;
        }

        [[nodiscard]] constexpr bool IsShaderVisible() const noexcept {
            return gpuHandle.ptr != 0;
        }
    };

    struct DescriptorHeapConfig {
        uint32_t maxResources = 1'000'000;
        uint32_t maxSamplers = 2'048;
        uint32_t maxRTVs = 256;
        uint32_t maxDSVs = 128;
    };

    class DX12DescriptorManager {
    public:
        DX12DescriptorManager() = default;
        ~DX12DescriptorManager();

        DX12DescriptorManager(const DX12DescriptorManager&) = delete;
        DX12DescriptorManager& operator=(const DX12DescriptorManager&) = delete;

        void Initialize(ID3D12Device* device, const DescriptorHeapConfig& config = {});
        void Shutdown() noexcept;

        [[nodiscard]] DescriptorHandle Allocate(D3D12_DESCRIPTOR_HEAP_TYPE type);
        void ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t index);
        void ReleaseDeferred(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t index, uint64_t fenceValue);
        void ProcessDeferredReleases(uint64_t completedFenceValue);

        void BindShaderVisibleHeaps(ID3D12GraphicsCommandList* commandList) const noexcept;

        [[nodiscard]] DescriptorHandle GetHandle(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t index) const noexcept;
        [[nodiscard]] ID3D12DescriptorHeap* GetHeap(D3D12_DESCRIPTOR_HEAP_TYPE type) const noexcept;
        [[nodiscard]] uint32_t GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE type) const noexcept;
        [[nodiscard]] uint32_t GetCapacity(D3D12_DESCRIPTOR_HEAP_TYPE type) const noexcept;

        [[nodiscard]] uint32_t CreateSampler(const D3D12_SAMPLER_DESC& desc);

    private:
        struct DeferredRelease {
            uint32_t index;
            uint64_t fenceValue;
        };

        class HeapAllocator {
        public:
            void Initialize(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity, bool shaderVisible);
            void Shutdown() noexcept;

            [[nodiscard]] DescriptorHandle Allocate();
            void ReleaseImmediate(uint32_t index);
            void ReleaseDeferred(uint32_t index, uint64_t fenceValue);
            void ProcessDeferredReleases(uint64_t completedFenceValue);

            [[nodiscard]] DescriptorHandle GetHandle(uint32_t index) const noexcept;
            [[nodiscard]] uint32_t GetAllocatedCount() const noexcept;
            [[nodiscard]] uint32_t GetCapacity() const noexcept { return m_capacity; }

            ComPtr<ID3D12DescriptorHeap> heap;

        private:
            void FreeBit(uint32_t index) noexcept;

            mutable std::mutex m_mutex;
            std::vector<uint64_t> m_freeBits;
            std::vector<DeferredRelease> m_deferredReleases;

            uint32_t m_firstFreeWord{ 0 };
            uint32_t m_allocatedCount{ 0 };
            uint32_t m_descriptorSize{ 0 };
            uint32_t m_capacity{ 0 };
            bool m_shaderVisible{ false };

            D3D12_CPU_DESCRIPTOR_HANDLE m_startCpuHandle{ 0 };
            D3D12_GPU_DESCRIPTOR_HANDLE m_startGpuHandle{ 0 };
        };

        ID3D12Device* m_device{ nullptr };
        std::array<HeapAllocator, D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES> m_heaps;
    };

}