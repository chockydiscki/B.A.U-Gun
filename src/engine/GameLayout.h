#pragma once

#include <cstddef>
#include <cstdint>

namespace GameLayout {
    inline constexpr size_t kCompoundBaseCountOffset = 0x06;
    inline constexpr size_t kCompoundHandlerCountOffset = 0x07;
    inline constexpr size_t kCompoundFieldCountOffset = 0x0A;
    inline constexpr size_t kCompoundHandlersOffset = 0x68;

    inline constexpr uint8_t kGetRttiLeaRax[] = {0x48, 0x8D, 0x05};
    inline constexpr size_t kGetRttiDisplacementOffset = 3;
    inline constexpr size_t kGetRttiInstructionLength = 7;
    inline constexpr uint8_t kRetOpcode = 0xC3;
    inline constexpr size_t kRttiKindOffset = 4;

    inline constexpr size_t kRefCountOffset = 0x08;
    inline constexpr uint32_t kRefCountMask = 0x3FFFFF;
    inline constexpr uint32_t kPinnedRefCount = 0x100000;

    inline constexpr size_t kUITextureTextureOffset = 0x30;

    inline constexpr size_t kEntityRuntimeTablesBegin = 0x58;
    inline constexpr size_t kEntityRuntimeTablesEnd = 0xB8;

    inline constexpr size_t kTextureRuntimeStateBegin = 0x20;
    inline constexpr size_t kTextureGpuResourceOffset = 0x20;

    inline constexpr size_t kTextureSetEntryTextureOffset = 0x08;
    inline constexpr size_t kTextureSetEntryMinimumSize = 0x10;

    inline constexpr size_t kAllocMovEaxOffset = 0x29;
    inline constexpr uint8_t kMovEaxImm32Opcode = 0xB8;
    inline constexpr size_t kAllocLoadGlobalOffset = 0x37;
    inline constexpr uint8_t kMovRcxRipRelative[] = {0x48, 0x8B, 0x0D};
    inline constexpr size_t kAllocCallOffset = 0x4E;
    inline constexpr uint8_t kCallIndirectRaxDisp32[] = {0xFF, 0x90};
    inline constexpr uint32_t kAllocatorAllocateVtableOffset = 0xA0;
    inline constexpr size_t kAllocatorAlignment = 16;

    inline constexpr unsigned long kTlsArrayGsOffset = 0x58;

    inline constexpr size_t kReaderReadSlot = 3;
    inline constexpr size_t kReaderSkipSlot = 4;
    inline constexpr size_t kReaderTellSlot = 6;
    inline constexpr size_t kReaderVtableSlots = 16;
}
