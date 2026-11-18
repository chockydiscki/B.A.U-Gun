#include "engine/Engine.h"

#include "core/Log.h"
#include "engine/GameLayout.h"

#include <Windows.h>

#include <cstdint>
#include <cstring>

namespace Engine {
    struct AllocatorInfo {
        bool valid = false;
        uint32_t threadSlotOffset = 0;
        void **globalAllocator = nullptr;
    };

    template<size_t Size>
    static bool BytesMatch(const uint8_t *inCode, const uint8_t (&inExpected)[Size]) {
        return std::memcmp(inCode, inExpected, Size) == 0;
    }

    static AllocatorInfo ReadAllocatorInfo() {
        using namespace GameLayout;
        AllocatorInfo info;
        const auto code = static_cast<const uint8_t *>(FindFunction("gExportedMemAlloc"));
        if (!code)
            return info;

        const size_t callDisplacementOffset = kAllocCallOffset + sizeof(kCallIndirectRaxDisp32);
        const bool expectedShape =
            code[kAllocMovEaxOffset] == kMovEaxImm32Opcode &&
            BytesMatch(code + kAllocLoadGlobalOffset, kMovRcxRipRelative) &&
            BytesMatch(code + kAllocCallOffset, kCallIndirectRaxDisp32) &&
            *reinterpret_cast<const uint32_t *>(code + callDisplacementOffset) == kAllocatorAllocateVtableOffset;
        if (!expectedShape) {
            Log::Info("Engine: gExportedMemAlloc has unexpected code bytes; persistent allocation unavailable");
            return info;
        }

        info.threadSlotOffset = *reinterpret_cast<const uint32_t *>(code + kAllocMovEaxOffset + 1);
        const size_t displacementOffset = kAllocLoadGlobalOffset + sizeof(kMovRcxRipRelative);
        const size_t nextInstruction = displacementOffset + sizeof(int32_t);
        const int32_t displacement = *reinterpret_cast<const int32_t *>(code + displacementOffset);
        info.globalAllocator = reinterpret_cast<void **>(const_cast<uint8_t *>(code) + nextInstruction + displacement);
        info.valid = true;
        Log::Info("Engine: global allocator slot {} (now {}), TLS allocator offset 0x{:X}",
                  static_cast<void *>(info.globalAllocator), *info.globalAllocator, info.threadSlotOffset);
        return info;
    }

    static const AllocatorInfo &Allocator() {
        static const AllocatorInfo info = ReadAllocatorInfo();
        return info;
    }

    bool HasAllocator() {
        return FindFunction("gExportedMemFree") && Allocator().valid && *Allocator().globalAllocator;
    }

    void *Allocate(size_t inSize) {
        const auto &info = Allocator();
        if (!info.valid || !*info.globalAllocator)
            return nullptr;
        void *allocator = *info.globalAllocator;
        using AllocateFunction = void *(*)(void *allocator, size_t size, size_t alignment);
        const auto vtable = *static_cast<AllocateFunction **>(allocator);
        const auto allocate = vtable[GameLayout::kAllocatorAllocateVtableOffset / sizeof(void *)];
        void *memory = allocate(allocator, inSize, GameLayout::kAllocatorAlignment);
        if (memory)
            std::memset(memory, 0, inSize);
        return memory;
    }

    void Free(void *inMemory) {
        using FreeFunction = void (*)(void *);
        if (const auto free = reinterpret_cast<FreeFunction>(FindFunction("gExportedMemFree")))
            free(inMemory);
    }

    static void **ThreadAllocatorSlot() {
        const auto &info = Allocator();
        if (!info.valid)
            return nullptr;
        const auto tlsArray = reinterpret_cast<uint8_t **>(__readgsqword(GameLayout::kTlsArrayGsOffset));
        return reinterpret_cast<void **>(tlsArray[0] + info.threadSlotOffset);
    }

    ScopedGlobalAllocator::ScopedGlobalAllocator() {
        mThreadSlot = ThreadAllocatorSlot();
        if (!mThreadSlot)
            return;
        mPreviousAllocator = *mThreadSlot;
        *mThreadSlot = *Allocator().globalAllocator;
    }

    ScopedGlobalAllocator::~ScopedGlobalAllocator() {
        if (mThreadSlot)
            *mThreadSlot = mPreviousAllocator;
    }
}
