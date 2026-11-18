#include "engine/Signatures.h"

#include "core/Log.h"

#include "Util/Offsets.h"

#include <exception>

namespace Signatures {
    static constexpr const char *kExportedSymbolsLoadPattern =
        "48 8B 3D ? ? ? ? 48 63 0D ? ? ? ? 48 89 BC 24 90 00 00 00 48 8D 04 CF 48 3B F8 0F 83";
    static constexpr uint32_t kDisplacementOffsetInLoad = 3;
    static constexpr uintptr_t kTableStartAdjustment = 8;

    void *Find(const Signature &inSignature) {
        try {
            Offsets::MapSignature(inSignature.name, inSignature.pattern);
        } catch (const std::exception &error) {
            Log::Info("Signature {} not found: {}", inSignature.name, error.what());
            return nullptr;
        }
        return reinterpret_cast<void *>(Offsets::GetModule().first + Offsets::FindOffset(inSignature.name));
    }

    bool MapExportedSymbolTable() {
        try {
            const uintptr_t tableOffset =
                Offsets::OffsetFromInstruction(kExportedSymbolsLoadPattern, kDisplacementOffsetInLoad) - kTableStartAdjustment;
            Offsets::MapAddress("RTTIFactory::sExportedSymbols", tableOffset);
            Log::Info("Signature RTTIFactory::sExportedSymbols at +0x{:X}", tableOffset);
            return true;
        } catch (const std::exception &error) {
            Log::Info("Signature RTTIFactory::sExportedSymbols not found: {}", error.what());
            return false;
        }
    }

    uintptr_t ModuleOffset(const void *inAddress) {
        return reinterpret_cast<uintptr_t>(inAddress) - Offsets::GetModule().first;
    }
}
