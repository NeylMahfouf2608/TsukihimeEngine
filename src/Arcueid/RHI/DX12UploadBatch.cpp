#include "DX12UploadBatch.h"
#include "DX12Buffer.h"
#include "DX12CommandQueue.h"
#include "DX12DescriptorManager.h"
#include "DX12MipGenerator.h"
#include "DX12Texture.h"
#include <cassert>
#include <cstring>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    DX12UploadBatch::~DX12UploadBatch() {
        Shutdown();
    }

    void DX12UploadBatch::Initialize(ID3D12Device10* device, DX12CommandQueue* queue,
                                     DX12DescriptorManager* descriptorManager, uint64_t stagingBudgetBytes) {
        assert(device != nullptr && queue != nullptr);
        Shutdown();

        m_device = device;
        m_queue = queue;
        m_descriptorManager = descriptorManager;
        m_stagingBudgetBytes = stagingBudgetBytes;

        if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&m_allocator)))) {
            throw std::runtime_error("Failed to create UploadBatch CommandAllocator.");
        }

        if (FAILED(m_device->CreateCommandList1(0, D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_FLAG_NONE,
                                                IID_PPV_ARGS(&m_commandList)))) {
            throw std::runtime_error("Failed to create UploadBatch CommandList.");
        }
    }

    void DX12UploadBatch::Shutdown() noexcept {
        if (m_isRecording && m_commandList) {
            m_commandList->Close();
            m_isRecording = false;
        }

        ReleaseTemporaryResources();
        m_commandList.Reset();
        m_allocator.Reset();

        m_device = nullptr;
        m_queue = nullptr;
        m_descriptorManager = nullptr;
        m_hasWork = false;
    }

    void DX12UploadBatch::Begin() {
        assert(m_device != nullptr && m_queue != nullptr);
        assert(!m_isRecording);

        if (FAILED(m_allocator->Reset())) {
            throw std::runtime_error("Failed to reset UploadBatch CommandAllocator.");
        }
        if (FAILED(m_commandList->Reset(m_allocator.Get(), nullptr))) {
            throw std::runtime_error("Failed to reset UploadBatch CommandList.");
        }

        m_isRecording = true;
        m_hasWork = false;
    }

    void DX12UploadBatch::SubmitAndWait() {
        assert(m_isRecording);

        if (FAILED(m_commandList->Close())) {
            throw std::runtime_error("Failed to close UploadBatch CommandList.");
        }
        m_isRecording = false;

        if (m_hasWork) {
            const uint64_t fence = m_queue->ExecuteCommandList(m_commandList.Get());
            m_queue->WaitForFenceValue(fence);
        }

        ReleaseTemporaryResources();
        m_hasWork = false;
    }

    void DX12UploadBatch::FlushIfOverBudget(uint64_t incomingBytes) {
        if (m_hasWork && m_stagingBudgetBytes > 0 && (m_currentStagingBytes + incomingBytes) > m_stagingBudgetBytes) {
            SubmitAndWait();
            Begin();
        }
    }

    void DX12UploadBatch::ReleaseTemporaryResources() noexcept {
        if (m_descriptorManager) {
            for (uint32_t idx : m_tempDescriptors) {
                m_descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, idx);
            }
        }
        m_tempDescriptors.clear();
        m_stagingBuffers.clear();
        m_currentStagingBytes = 0;
    }

    void DX12UploadBatch::UploadBuffer(DX12Buffer& dst, const void* data, size_t sizeInBytes, size_t dstOffset) {
        assert(m_isRecording);
        assert(dst.GetResource() != nullptr && data != nullptr && sizeInBytes > 0);
        assert(dstOffset + sizeInBytes <= dst.GetSize());

        FlushIfOverBudget(sizeInBytes);

        D3D12_HEAP_PROPERTIES uploadHeap{};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

        D3D12_RESOURCE_DESC stagingDesc{};
        stagingDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        stagingDesc.Width = sizeInBytes;
        stagingDesc.Height = 1;
        stagingDesc.DepthOrArraySize = 1;
        stagingDesc.MipLevels = 1;
        stagingDesc.SampleDesc.Count = 1;
        stagingDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ComPtr<ID3D12Resource> stagingBuffer;
        if (FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &stagingDesc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&stagingBuffer)))) {
            throw std::runtime_error("Failed to create buffer staging resource.");
        }

        void* mapped = nullptr;
        D3D12_RANGE readRange{0, 0};
        if (FAILED(stagingBuffer->Map(0, &readRange, &mapped))) {
            throw std::runtime_error("Failed to map buffer staging resource.");
        }
        std::memcpy(mapped, data, sizeInBytes);
        stagingBuffer->Unmap(0, nullptr);

        m_commandList->CopyBufferRegion(dst.GetResource(), dstOffset, stagingBuffer.Get(), 0, sizeInBytes);

        m_stagingBuffers.push_back(std::move(stagingBuffer));
        m_currentStagingBytes += sizeInBytes;
        m_hasWork = true;
    }

    void DX12UploadBatch::UploadTexture(DX12Texture& dst, const void* pixels, uint32_t bytesPerPixel) {
        assert(m_isRecording);
        assert(dst.GetResource() != nullptr && pixels != nullptr);

        const D3D12_RESOURCE_DESC dstDesc = dst.GetResource()->GetDesc();

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT numRows = 0;
        UINT64 rowSizeInBytes = 0;
        UINT64 totalBytes = 0;
        m_device->GetCopyableFootprints(&dstDesc, 0, 1, 0, &footprint, &numRows, &rowSizeInBytes, &totalBytes);

        if (footprint.Footprint.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS) {
            footprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        }

        FlushIfOverBudget(totalBytes);

        D3D12_HEAP_PROPERTIES uploadHeap{};
        uploadHeap.Type = D3D12_HEAP_TYPE_UPLOAD;

        D3D12_RESOURCE_DESC stagingDesc{};
        stagingDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        stagingDesc.Width = totalBytes;
        stagingDesc.Height = 1;
        stagingDesc.DepthOrArraySize = 1;
        stagingDesc.MipLevels = 1;
        stagingDesc.SampleDesc.Count = 1;
        stagingDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

        ComPtr<ID3D12Resource> stagingBuffer;
        if (FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &stagingDesc,
                                                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                     IID_PPV_ARGS(&stagingBuffer)))) {
            throw std::runtime_error("Failed to create texture staging resource.");
        }

        uint8_t* mapped = nullptr;
        D3D12_RANGE readRange{0, 0};
        if (FAILED(stagingBuffer->Map(0, &readRange, reinterpret_cast<void**>(&mapped)))) {
            throw std::runtime_error("Failed to map texture staging resource.");
        }

        const auto* src = static_cast<const uint8_t*>(pixels);
        const size_t srcRowPitch = static_cast<size_t>(dst.GetWidth()) * bytesPerPixel;
        for (UINT y = 0; y < numRows; ++y) {
            std::memcpy(mapped + footprint.Offset + static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                        src + static_cast<size_t>(y) * srcRowPitch, srcRowPitch);
        }
        stagingBuffer->Unmap(0, nullptr);

        D3D12_TEXTURE_BARRIER toCopyDest{};
        toCopyDest.SyncBefore = D3D12_BARRIER_SYNC_NONE;
        toCopyDest.SyncAfter = D3D12_BARRIER_SYNC_COPY;
        toCopyDest.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS;
        toCopyDest.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST;
        toCopyDest.LayoutBefore = D3D12_BARRIER_LAYOUT_COMMON;
        toCopyDest.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_DEST;
        toCopyDest.pResource = dst.GetResource();
        toCopyDest.Subresources = {0, 1, 0, 1, 0, 1};

        D3D12_BARRIER_GROUP barrierGroup{};
        barrierGroup.Type = D3D12_BARRIER_TYPE_TEXTURE;
        barrierGroup.NumBarriers = 1;
        barrierGroup.pTextureBarriers = &toCopyDest;
        m_commandList->Barrier(1, &barrierGroup);

        D3D12_TEXTURE_COPY_LOCATION dstLoc{};
        dstLoc.pResource = dst.GetResource();
        dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dstLoc.SubresourceIndex = 0;

        D3D12_TEXTURE_COPY_LOCATION srcLoc{};
        srcLoc.pResource = stagingBuffer.Get();
        srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        srcLoc.PlacedFootprint = footprint;

        m_commandList->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);

        D3D12_TEXTURE_BARRIER toShaderResource{};
        toShaderResource.SyncBefore = D3D12_BARRIER_SYNC_COPY;
        toShaderResource.SyncAfter = D3D12_BARRIER_SYNC_ALL_SHADING;
        toShaderResource.AccessBefore = D3D12_BARRIER_ACCESS_COPY_DEST;
        toShaderResource.AccessAfter = D3D12_BARRIER_ACCESS_SHADER_RESOURCE;
        toShaderResource.LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST;
        toShaderResource.LayoutAfter = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
        toShaderResource.pResource = dst.GetResource();
        toShaderResource.Subresources = {0, 1, 0, 1, 0, 1};

        barrierGroup.pTextureBarriers = &toShaderResource;
        m_commandList->Barrier(1, &barrierGroup);

        m_stagingBuffers.push_back(std::move(stagingBuffer));
        m_currentStagingBytes += totalBytes;
        m_hasWork = true;
    }

    void DX12UploadBatch::GenerateMips(const DX12MipmapGenerator& mipGen, DX12Texture& texture) {
        assert(m_isRecording);
        assert(m_descriptorManager != nullptr);

        if (texture.GetMipLevels() <= 1) {
            return;
        }

        mipGen.RecordGenerate(m_device, m_commandList.Get(), m_descriptorManager, texture, m_tempDescriptors);
        m_hasWork = true;
    }

} // namespace Arcueid::RHI::DX12