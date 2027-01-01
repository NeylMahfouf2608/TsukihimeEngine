#pragma once

#include <directx/d3d12.h>
#include <wrl/client.h>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Arcueid::RHI::DX12 {

    using Microsoft::WRL::ComPtr;

    class DX12Buffer;
    class DX12CommandQueue;
    class DX12DescriptorManager;
    class DX12MipmapGenerator;
    class DX12Texture;

    class DX12UploadBatch {
    public:
        static constexpr uint64_t DEFAULT_STAGING_BUDGET = 256 * 1024 * 1024;

        DX12UploadBatch() = default;
        ~DX12UploadBatch();

        DX12UploadBatch(const DX12UploadBatch&) = delete;
        DX12UploadBatch& operator=(const DX12UploadBatch&) = delete;

        void Initialize(ID3D12Device10* device, DX12CommandQueue* queue, DX12DescriptorManager* descriptorManager,
                        uint64_t stagingBudgetBytes = DEFAULT_STAGING_BUDGET);
        void Shutdown() noexcept;

        void Begin();
        void SubmitAndWait();

        void UploadBuffer(DX12Buffer& dst, const void* data, size_t sizeInBytes, size_t dstOffset = 0);
        void UploadTexture(DX12Texture& dst, const void* pixels, uint32_t bytesPerPixel = 4);
        void GenerateMips(const DX12MipmapGenerator& mipGen, DX12Texture& texture);

        [[nodiscard]] ID3D12GraphicsCommandList7* GetCommandList() const noexcept { return m_commandList.Get(); }

    private:
        void FlushIfOverBudget(uint64_t incomingBytes);
        void ReleaseTemporaryResources() noexcept;

        ID3D12Device10* m_device{nullptr};
        DX12CommandQueue* m_queue{nullptr};
        DX12DescriptorManager* m_descriptorManager{nullptr};

        ComPtr<ID3D12CommandAllocator> m_allocator;
        ComPtr<ID3D12GraphicsCommandList7> m_commandList;

        std::vector<ComPtr<ID3D12Resource>> m_stagingBuffers;
        std::vector<uint32_t> m_tempDescriptors;

        uint64_t m_stagingBudgetBytes{DEFAULT_STAGING_BUDGET};
        uint64_t m_currentStagingBytes{0};
        bool m_isRecording{false};
        bool m_hasWork{false};
    };

} // namespace Arcueid::RHI::DX12