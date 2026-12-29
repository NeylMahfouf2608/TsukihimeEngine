#include "DX12DescriptorManager.h"
#include <bit>
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    void DX12DescriptorManager::HeapAllocator::Initialize(
        ID3D12Device* device,
        D3D12_DESCRIPTOR_HEAP_TYPE type,
        uint32_t capacity,
        bool shaderVisible) {
        assert(device != nullptr && capacity > 0);
        m_capacity = capacity;
        m_shaderVisible = shaderVisible;
        m_descriptorSize = device->GetDescriptorHandleIncrementSize(type);
        m_firstFreeWord = 0;
        m_allocatedCount = 0;
        m_deferredReleases.clear();

        const uint32_t numWords = (m_capacity + 63) / 64;
        m_freeBits.assign(numWords, ~0ULL);

        // Mask out trailing bits beyond capacity
        const uint32_t remainder = m_capacity % 64;
        if (remainder != 0) {
            m_freeBits.back() = (1ULL << remainder) - 1;
        }

        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.NumDescriptors = m_capacity;
        desc.Type = type;
        desc.Flags = m_shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        desc.NodeMask = 0;

        if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)))) {
            throw std::runtime_error("Failed to create D3D12 DescriptorHeap.");
        }

        m_startCpuHandle = heap->GetCPUDescriptorHandleForHeapStart();
        m_startGpuHandle = m_shaderVisible ? heap->GetGPUDescriptorHandleForHeapStart() : D3D12_GPU_DESCRIPTOR_HANDLE{ 0 };
    }

    void DX12DescriptorManager::HeapAllocator::Shutdown() noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        heap.Reset();
        m_freeBits.clear();
        m_deferredReleases.clear();
        m_firstFreeWord = 0;
        m_allocatedCount = 0;
        m_capacity = 0;
        m_startCpuHandle.ptr = 0;
        m_startGpuHandle.ptr = 0;
    }

    DescriptorHandle DX12DescriptorManager::HeapAllocator::Allocate() {
        std::lock_guard<std::mutex> lock(m_mutex);

        const uint32_t numWords = static_cast<uint32_t>(m_freeBits.size());
        uint32_t wordIndex = m_firstFreeWord;

        while (wordIndex < numWords && m_freeBits[wordIndex] == 0) {
            ++wordIndex;
        }

        if (wordIndex >= numWords) {
            return {};
        }

        m_firstFreeWord = wordIndex;

        uint64_t& word = m_freeBits[wordIndex];
        const uint32_t bitIndex = static_cast<uint32_t>(std::countr_zero(word));
        word &= ~(1ULL << bitIndex);
        ++m_allocatedCount;

        return GetHandle((wordIndex * 64) + bitIndex);
    }

    void DX12DescriptorManager::HeapAllocator::FreeBit(uint32_t index) noexcept {
        const uint32_t wordIndex = index / 64;
        const uint32_t bitIndex = index % 64;
        const uint64_t mask = 1ULL << bitIndex;

        assert((m_freeBits[wordIndex] & mask) == 0 && "Double-free detected in DescriptorHeap.");
        m_freeBits[wordIndex] |= mask;
        --m_allocatedCount;

        if (wordIndex < m_firstFreeWord) {
            m_firstFreeWord = wordIndex;
        }
    }

    void DX12DescriptorManager::HeapAllocator::ReleaseImmediate(uint32_t index) {
        if (index == DescriptorHandle::INVALID_INDEX || index >= m_capacity) {
            return;
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        FreeBit(index);
    }

    void DX12DescriptorManager::HeapAllocator::ReleaseDeferred(uint32_t index, uint64_t fenceValue) {
        if (index == DescriptorHandle::INVALID_INDEX || index >= m_capacity) {
            return;
        }

        std::lock_guard<std::mutex> lock(m_mutex);
        m_deferredReleases.push_back({ index, fenceValue });
    }

    void DX12DescriptorManager::HeapAllocator::ProcessDeferredReleases(uint64_t completedFenceValue) {
        std::lock_guard<std::mutex> lock(m_mutex);

        std::erase_if(m_deferredReleases, [this, completedFenceValue](const DeferredRelease& item) {
            if (item.fenceValue <= completedFenceValue) {
                FreeBit(item.index);
                return true;
            }
            return false;
            });
    }

    DescriptorHandle DX12DescriptorManager::HeapAllocator::GetHandle(uint32_t index) const noexcept {
        if (index == DescriptorHandle::INVALID_INDEX || index >= m_capacity) {
            return {};
        }

        DescriptorHandle handle;
        handle.index = index;
        handle.cpuHandle.ptr = m_startCpuHandle.ptr + (static_cast<SIZE_T>(index) * m_descriptorSize);
        if (m_shaderVisible) {
            handle.gpuHandle.ptr = m_startGpuHandle.ptr + (static_cast<SIZE_T>(index) * m_descriptorSize);
        }

        return handle;
    }

    uint32_t DX12DescriptorManager::HeapAllocator::GetAllocatedCount() const noexcept {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_allocatedCount;
    }

    DX12DescriptorManager::~DX12DescriptorManager() {
        Shutdown();
    }

    void DX12DescriptorManager::Initialize(ID3D12Device* device, const DescriptorHeapConfig& config) {
        assert(device != nullptr);
        Shutdown();

        m_device = device;
        m_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV].Initialize(
            device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, config.maxResources, true);
        m_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER].Initialize(
            device, D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, config.maxSamplers, true);
        m_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_RTV].Initialize(
            device, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, config.maxRTVs, false);
        m_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_DSV].Initialize(
            device, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, config.maxDSVs, false);
    }

    void DX12DescriptorManager::Shutdown() noexcept {
        {
            std::lock_guard<std::mutex> lock(m_samplerCacheMutex);
            m_samplerCache.clear();
        }
        for (auto& heap : m_heaps) {
            heap.Shutdown();
        }
        m_device = nullptr;
    }

    uint32_t DX12DescriptorManager::GetOrCreateSampler(const D3D12_SAMPLER_DESC& desc) {
        assert(m_device != nullptr);

        std::lock_guard<std::mutex> lock(m_samplerCacheMutex);
        if (auto it = m_samplerCache.find(desc); it != m_samplerCache.end()) {
            return it->second;
        }

        const DescriptorHandle handle = Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
        if (!handle.IsValid()) {
            throw std::runtime_error("Sampler Descriptor Heap exhausted.");
        }

        m_device->CreateSampler(&desc, handle.cpuHandle);
        m_samplerCache.emplace(desc, handle.index);
        return handle.index;
    }
    DescriptorHandle DX12DescriptorManager::Allocate(D3D12_DESCRIPTOR_HEAP_TYPE type) {
        return m_heaps[type].Allocate();
    }

    void DX12DescriptorManager::ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t index) {
        m_heaps[type].ReleaseImmediate(index);
    }

    void DX12DescriptorManager::ReleaseDeferred(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t index, uint64_t fenceValue) {
        m_heaps[type].ReleaseDeferred(index, fenceValue);
    }

    void DX12DescriptorManager::ProcessDeferredReleases(uint64_t completedFenceValue) {
        for (auto& heap : m_heaps) {
            heap.ProcessDeferredReleases(completedFenceValue);
        }
    }

    void DX12DescriptorManager::BindShaderVisibleHeaps(ID3D12GraphicsCommandList* commandList) const noexcept {
        assert(commandList != nullptr);
        ID3D12DescriptorHeap* heaps[] = {
            m_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV].heap.Get(),
            m_heaps[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER].heap.Get()
        };
        commandList->SetDescriptorHeaps(2, heaps);
    }

    DescriptorHandle DX12DescriptorManager::GetHandle(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t index) const noexcept {
        return m_heaps[type].GetHandle(index);
    }

    ID3D12DescriptorHeap* DX12DescriptorManager::GetHeap(D3D12_DESCRIPTOR_HEAP_TYPE type) const noexcept {
        return m_heaps[type].heap.Get();
    }

    uint32_t DX12DescriptorManager::GetAllocatedCount(D3D12_DESCRIPTOR_HEAP_TYPE type) const noexcept {
        return m_heaps[type].GetAllocatedCount();
    }

    uint32_t DX12DescriptorManager::GetCapacity(D3D12_DESCRIPTOR_HEAP_TYPE type) const noexcept {
        return m_heaps[type].GetCapacity();
    }
}