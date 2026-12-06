#pragma once
#include <cstdint>
#include <cstddef>

namespace Core::Memory {

    class LinearAllocator {
    private:
        size_t m_TotalSize;
        size_t m_CurrentOffset;
        uint8_t* m_StartPtr;

    public:
        LinearAllocator(size_t size, void* preallocatedMemory) :
            m_TotalSize(size),
            m_CurrentOffset(0),
            m_StartPtr(static_cast<uint8_t*>(preallocatedMemory))
        {
        }

        ~LinearAllocator() {
            m_StartPtr = nullptr;
        }

        LinearAllocator(const LinearAllocator&) = delete;
        LinearAllocator& operator=(const LinearAllocator&) = delete;

        void* Allocate(size_t size, size_t alignment = alignof(std::max_align_t)) {
            uintptr_t currentAddress = reinterpret_cast<uintptr_t>(m_StartPtr) + m_CurrentOffset;

            size_t padding = 0;
            size_t alignmentMask = alignment - 1;

            if (currentAddress & alignmentMask) {
                padding = alignment - (currentAddress & alignmentMask);
            }

            if (m_CurrentOffset + padding + size > m_TotalSize) {
                return nullptr;
            }

            uintptr_t alignedAddress = currentAddress + padding;
            m_CurrentOffset += padding + size;

            return reinterpret_cast<void*>(alignedAddress);
        }

        void Reset() {
            m_CurrentOffset = 0;
        }

        size_t GetUsedMemory() const { return m_CurrentOffset; }
        size_t GetTotalSize() const { return m_TotalSize; }
    };

} // namespace Core::Memory