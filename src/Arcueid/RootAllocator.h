#pragma once
#include <cstddef>
#include <cassert>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cstdlib>
#endif

namespace Core::Memory {

    class RootAllocator {
    private:
        void* m_MemoryBlock;
        size_t m_TotalSize;

    public:
        // allocate giant block at start
        explicit RootAllocator(size_t size) : m_TotalSize(size), m_MemoryBlock(nullptr) {
#ifdef _WIN32
            // MEM_RESERVE | MEM_COMMIT reserve space and allocate memory
            m_MemoryBlock = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
            m_MemoryBlock = std::malloc(size);
#endif
            assert(m_MemoryBlock != nullptr && "Erreur critique : Impossible d'allouer la mémoire globale.");
        }

        ~RootAllocator() {
            if (m_MemoryBlock) {
#ifdef _WIN32
                VirtualFree(m_MemoryBlock, 0, MEM_RELEASE);
#else
                std::free(m_MemoryBlock);
#endif
                m_MemoryBlock = nullptr;
            }
        }

        RootAllocator(const RootAllocator&) = delete;
        RootAllocator& operator=(const RootAllocator&) = delete;

        void* GetStartPointer() const { return m_MemoryBlock; }
        size_t GetTotalSize() const { return m_TotalSize; }
    };

} // namespace Core::Memory