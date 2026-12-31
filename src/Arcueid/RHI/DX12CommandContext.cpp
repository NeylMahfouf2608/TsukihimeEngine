#include "DX12CommandContext.h"
#include "DX12CommandQueue.h"
#include <cassert>
#include <stdexcept>

namespace Arcueid::RHI::DX12 {

    DX12CommandContext::~DX12CommandContext() {
        Shutdown();
    }

    void DX12CommandContext::Initialize(ID3D12Device10* device, DX12CommandQueue* targetQueue,
                                        D3D12_COMMAND_LIST_TYPE type) {
        assert(device != nullptr && targetQueue != nullptr);
        m_targetQueue = targetQueue;
        m_type = type;

        for (uint32_t i = 0; i < FRAME_BUFFER_COUNT; ++i) {
            if (FAILED(device->CreateCommandAllocator(m_type, IID_PPV_ARGS(&m_allocators[i])))) {
                throw std::runtime_error("Failed to create CommandAllocator.");
            }
        }

        if (FAILED(device->CreateCommandList1(0, m_type, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&m_commandList)))) {
            throw std::runtime_error("Failed to create ID3D12GraphicsCommandList7.");
        }

        m_isRecording = false;
    }

    void DX12CommandContext::Shutdown() noexcept {
        if (m_isRecording && m_commandList) {
            m_commandList->Close();
        }

        m_commandList.Reset();
        for (auto& allocator : m_allocators) {
            allocator.Reset();
        }

        m_targetQueue = nullptr;
        m_isRecording = false;
    }

    void DX12CommandContext::Begin(uint32_t frameIndex) {
        assert(!m_isRecording);

        m_currentFrameIndex = frameIndex;
        const uint32_t bufferIndex = m_currentFrameIndex % FRAME_BUFFER_COUNT;
        ID3D12CommandAllocator* currentAllocator = m_allocators[bufferIndex].Get();

        if (FAILED(currentAllocator->Reset())) {
            throw std::runtime_error("Failed to reset CommandAllocator.");
        }

        if (FAILED(m_commandList->Reset(currentAllocator, nullptr))) {
            throw std::runtime_error("Failed to reset GraphicsCommandList.");
        }

        m_isRecording = true;
    }

    uint64_t DX12CommandContext::Execute() {
        assert(m_isRecording);

        if (FAILED(m_commandList->Close())) {
            throw std::runtime_error("Failed to close GraphicsCommandList.");
        }

        m_isRecording = false;
        return m_targetQueue->ExecuteCommandList(m_commandList.Get());
    }

} // namespace Arcueid::RHI::DX12