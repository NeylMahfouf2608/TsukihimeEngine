#include "DX12Buffer.h"
#include <cassert>
#include <cstring>
#include <stdexcept>
#include "DX12CommandQueue.h"

namespace Arcueid::RHI::DX12 {

    namespace {
        D3D12_HEAP_TYPE ToD3D12HeapType(BufferUsage usage) noexcept {
            switch (usage) {
            case BufferUsage::Default:  return D3D12_HEAP_TYPE_DEFAULT;
            case BufferUsage::Upload:   return D3D12_HEAP_TYPE_UPLOAD;
            case BufferUsage::Readback: return D3D12_HEAP_TYPE_READBACK;
            }
            return D3D12_HEAP_TYPE_DEFAULT;
        }
    }

    DX12Buffer::~DX12Buffer() {
        Shutdown();
    }

    void DX12Buffer::Initialize(
        ID3D12Device10* device,
        DX12DescriptorManager* descriptorManager,
        const BufferDesc& desc) {
        assert(device != nullptr);
        assert(desc.sizeInBytes > 0);
        assert(!(desc.createUAV && desc.usage != BufferUsage::Default) && "UAV buffers must use Default heap.");

        Shutdown();

        if (desc.createSRV || desc.createUAV) {
            assert(descriptorManager != nullptr);
        }

        m_desc = desc;
        m_descriptorManager = descriptorManager;

        D3D12_HEAP_PROPERTIES heapProps{};
        heapProps.Type = ToD3D12HeapType(desc.usage);
        heapProps.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
        heapProps.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
        heapProps.CreationNodeMask = 1;
        heapProps.VisibleNodeMask = 1;

        D3D12_RESOURCE_DESC1 resourceDesc{};
        resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        resourceDesc.Alignment = 0;
        resourceDesc.Width = desc.sizeInBytes;
        resourceDesc.Height = 1;
        resourceDesc.DepthOrArraySize = 1;
        resourceDesc.MipLevels = 1;
        resourceDesc.Format = DXGI_FORMAT_UNKNOWN;
        resourceDesc.SampleDesc.Count = 1;
        resourceDesc.SampleDesc.Quality = 0;
        resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        resourceDesc.Flags = desc.createUAV ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;

        if (FAILED(device->CreateCommittedResource3(
            &heapProps,
            D3D12_HEAP_FLAG_NONE,
            &resourceDesc,
            D3D12_BARRIER_LAYOUT_UNDEFINED,
            nullptr,
            nullptr,
            0,
            nullptr,
            IID_PPV_ARGS(&m_resource)))) {
            throw std::runtime_error("Failed to create D3D12 Buffer resource.");
        }

        if (desc.usage == BufferUsage::Upload) {
            D3D12_RANGE readRange{ 0, 0 };
            if (FAILED(m_resource->Map(0, &readRange, &m_mappedData))) {
                throw std::runtime_error("Failed to map D3D12 Upload Buffer.");
            }
        }
        else if (desc.usage == BufferUsage::Readback) {
            if (FAILED(m_resource->Map(0, nullptr, &m_mappedData))) {
                throw std::runtime_error("Failed to map D3D12 Readback Buffer.");
            }
        }

        if (desc.createSRV) {
            CreateSRV(device);
        }

        if (desc.createUAV) {
            CreateUAV(device);
        }
    }

    void DX12Buffer::Shutdown() noexcept {
        if (m_mappedData && m_resource) {
            m_resource->Unmap(0, nullptr);
            m_mappedData = nullptr;
        }

        if (m_descriptorManager) {
            if (m_srvHandle.IsValid()) {
                m_descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, m_srvHandle.index);
                m_srvHandle = {};
            }
            if (m_uavHandle.IsValid()) {
                m_descriptorManager->ReleaseImmediate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, m_uavHandle.index);
                m_uavHandle = {};
            }
        }

        m_resource.Reset();
        m_descriptorManager = nullptr;
        m_desc = {};
    }

    void DX12Buffer::UpdateData(const void* data, size_t sizeInBytes, size_t offsetInBytes) {
        assert(m_mappedData != nullptr && "UpdateData requires a CPU-mapped (Upload) buffer.");
        assert(data != nullptr);
        assert(offsetInBytes + sizeInBytes <= m_desc.sizeInBytes);
        assert(m_desc.usage == BufferUsage::Upload && "UpdateData requires an upload buffer.");

        std::memcpy(static_cast<uint8_t*>(m_mappedData) + offsetInBytes, data, sizeInBytes);
    }

    D3D12_GPU_VIRTUAL_ADDRESS DX12Buffer::GetGPUVirtualAddress() const noexcept {
        return m_resource ? m_resource->GetGPUVirtualAddress() : 0;
    }

    void DX12Buffer::CreateSRV(ID3D12Device10* device) {
        m_srvHandle = m_descriptorManager->Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (!m_srvHandle.IsValid()) {
            throw std::runtime_error("Failed to allocate SRV descriptor for DX12Buffer.");
        }

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Buffer.FirstElement = 0;

        if (m_desc.stride > 0) {
            srvDesc.Format = DXGI_FORMAT_UNKNOWN;
            srvDesc.Buffer.NumElements = static_cast<UINT>(m_desc.sizeInBytes / m_desc.stride);
            srvDesc.Buffer.StructureByteStride = m_desc.stride;
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
        }
        else {
            assert(m_desc.sizeInBytes % 4 == 0 && "Raw ByteAddressBuffer size must be a multiple of 4 bytes.");
            srvDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            srvDesc.Buffer.NumElements = static_cast<UINT>(m_desc.sizeInBytes / 4);
            srvDesc.Buffer.StructureByteStride = 0;
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        }

        device->CreateShaderResourceView(m_resource.Get(), &srvDesc, m_srvHandle.cpuHandle);
    }

    void DX12Buffer::CreateUAV(ID3D12Device10* device) {
        m_uavHandle = m_descriptorManager->Allocate(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (!m_uavHandle.IsValid()) {
            throw std::runtime_error("Failed to allocate UAV descriptor for DX12Buffer.");
        }

        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.CounterOffsetInBytes = 0;

        if (m_desc.stride > 0) {
            uavDesc.Format = DXGI_FORMAT_UNKNOWN;
            uavDesc.Buffer.NumElements = static_cast<UINT>(m_desc.sizeInBytes / m_desc.stride);
            uavDesc.Buffer.StructureByteStride = m_desc.stride;
            uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
        }
        else {
            assert(m_desc.sizeInBytes % 4 == 0 && "Raw ByteAddressBuffer size must be a multiple of 4 bytes.");
            uavDesc.Format = DXGI_FORMAT_R32_TYPELESS;
            uavDesc.Buffer.NumElements = static_cast<UINT>(m_desc.sizeInBytes / 4);
            uavDesc.Buffer.StructureByteStride = 0;
            uavDesc.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
        }

        device->CreateUnorderedAccessView(m_resource.Get(), nullptr, &uavDesc, m_uavHandle.cpuHandle);
    }

    void DX12Buffer::UploadToGPU(ID3D12Device10* device, DX12CommandQueue* queue, const void* data, size_t sizeInBytes) {
        assert(device != nullptr && queue != nullptr);
        assert(m_resource != nullptr && m_desc.usage == BufferUsage::Default);
        assert(data != nullptr && sizeInBytes > 0 && sizeInBytes <= m_desc.sizeInBytes);

        //Temporary staging buffer in Upload heap
        DX12Buffer stagingBuffer;
        stagingBuffer.Initialize(device, nullptr, {
            .usage = BufferUsage::Upload,
            .sizeInBytes = sizeInBytes
            });
        stagingBuffer.UpdateData(data, sizeInBytes);

         //One-shot command allocator & command list
        ComPtr<ID3D12CommandAllocator> allocator;
        if (FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)))) {
            throw std::runtime_error("Failed to create staging command allocator.");
        }

        ComPtr<ID3D12GraphicsCommandList7> cmdList;
        if (FAILED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&cmdList)))) {
            throw std::runtime_error("Failed to create staging command list.");
        }

        cmdList->CopyBufferRegion(m_resource.Get(), 0, stagingBuffer.GetResource(), 0, sizeInBytes);

        if (FAILED(cmdList->Close())) {
            throw std::runtime_error("Failed to close staging command list.");
        }

        // 3. Submit and wait until GPU copy completes before destroying stagingBuffer
        ID3D12CommandList* lists[] = { cmdList.Get() };
        queue->GetD3D12Queue()->ExecuteCommandLists(1, lists);
        queue->Flush();
    }

}