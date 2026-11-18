#pragma once

#include <cstddef>
#include <string_view>

namespace Engine {

    void IndexExportedSymbols();

    void *FindFunction(std::string_view inName);

    bool HasAllocator();

    void *Allocate(size_t inSize);

    void Free(void *inMemory);

    class ScopedGlobalAllocator {
    public:
        ScopedGlobalAllocator();
        ~ScopedGlobalAllocator();
        ScopedGlobalAllocator(const ScopedGlobalAllocator &) = delete;
        ScopedGlobalAllocator &operator=(const ScopedGlobalAllocator &) = delete;

    private:
        void **mThreadSlot = nullptr;
        void *mPreviousAllocator = nullptr;
    };
}
