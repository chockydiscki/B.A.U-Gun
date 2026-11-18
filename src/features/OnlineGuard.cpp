#include "features/OnlineGuard.h"

#include "core/Config.h"
#include "core/Log.h"
#include "engine/Signatures.h"

#include <Windows.h>
#include <detours.h>

#include <mutex>
#include <unordered_map>

namespace OnlineGuard {
    constexpr size_t kCargoListItem = 0x38;
    constexpr size_t kListItemNameCode = 0x44;
    constexpr size_t kRequestNameCode = 0x10;
    constexpr size_t kRequestDestination = 0x68;
    constexpr size_t kRequestCarrier = 0x69;
    constexpr size_t kMissionCargo = 0x20;
    constexpr size_t kMissionCargoCount = 0x12020;

    constexpr uint8_t kSharedSlots[] = {
        28,
        41,
        42,
        48,
        49,
    };

    static bool IsKnownPrivateSlot(uint8_t inSlot) {
        return inSlot <= 26
               || inSlot == 27
               || inSlot == 61
               || inSlot == 65 || inSlot == 67;
    }

    constexpr uint64_t kRequestRejected = ~0ull;
    constexpr uint64_t kWasteNotSent = 0;
    constexpr uint64_t kMissionNotSent = 3;

    static std::mutex gProtectedMutex;
    static std::unordered_map<uint32_t, std::string> gProtected;

    void Protect(uint32_t inNameCode, const std::string &inWhat) {
        std::lock_guard lock(gProtectedMutex);
        gProtected[inNameCode] = inWhat;
        Log::Info("ONLINE: protecting {} (NameCode {}) from being sent to other players", inWhat, inNameCode);
    }

    std::vector<std::pair<uint32_t, std::string>> ProtectedItems() {
        std::lock_guard lock(gProtectedMutex);
        return {gProtected.begin(), gProtected.end()};
    }

    static const std::string *ProtectedName(uint32_t inNameCode) {
        std::lock_guard lock(gProtectedMutex);
        const auto found = gProtected.find(inNameCode);
        return found == gProtected.end() ? nullptr : &found->second;
    }

    static uint32_t CargoNameCode(const void *inCargo) {
        if (!inCargo)
            return 0;
        __try {
            const auto listItem = *reinterpret_cast<const uint8_t *const *>(static_cast<const uint8_t *>(inCargo) + kCargoListItem);
            return listItem ? *reinterpret_cast<const uint32_t *>(listItem + kListItemNameCode) : 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    static bool LogTraffic() {
        return Config::Get().logCargoTraffic;
    }

    static bool IsSharedSlot(uint8_t inSlot) {
        for (const uint8_t slot: kSharedSlots)
            if (slot == inSlot)
                return true;
        return false;
    }

    using SendRequestFunction = uint64_t *(*)(void *manager, uint64_t *outRequestId, uint8_t *request);
    static SendRequestFunction gOriginalSendRequest = nullptr;

    static uint64_t *SendRequestHook(void *inManager, uint64_t *outRequestId, uint8_t *inRequest) {
        if (inRequest) {
            const uint8_t destination = inRequest[kRequestDestination];
            const auto nameCode = *reinterpret_cast<const uint32_t *>(inRequest + kRequestNameCode);
            const uint8_t carrier = inRequest[kRequestCarrier];
            if (LogTraffic())
                Log::Info("CARGO: request NameCode {} slot {} carrier {} (+0x58 {})", nameCode, destination, carrier,
                          *reinterpret_cast<const uint16_t *>(inRequest + 0x58));
            if (const std::string *name = ProtectedName(nameCode)) {
                if (IsSharedSlot(destination)) {
                    Log::Info("ONLINE: blocked {} from shared slot {} carrier {} (baggage request refused)", *name,
                              destination, carrier);
                    *outRequestId = kRequestRejected;
                    return outRequestId;
                }
                if (!IsKnownPrivateSlot(destination))
                    Log::Info("ONLINE: unknown route for {}: slot {} carrier {} (allowed, please report)", *name,
                              destination, carrier);
            }
        }
        return gOriginalSendRequest(inManager, outRequestId, inRequest);
    }

    using PutWasteFunction = uint64_t (*)(void *manager, uint32_t kind, void *cargo);
    static PutWasteFunction gOriginalPutWaste = nullptr;

    static uint64_t PutWasteHook(void *inManager, uint32_t inKind, void *inCargo) {
        if (LogTraffic())
            Log::Info("CARGO: wastes upload kind {} NameCode {}", inKind, CargoNameCode(inCargo));
        if (const std::string *name = ProtectedName(CargoNameCode(inCargo))) {
            Log::Info("ONLINE: blocked {} from the wastes upload (thrown-away cargo stays local)", *name);
            return kWasteNotSent;
        }
        return gOriginalPutWaste(inManager, inKind, inCargo);
    }

    using UploadMissionFunction = uint64_t (*)(void *manager, uint8_t *mission);
    static UploadMissionFunction gOriginalUploadMission = nullptr;

    static const std::string *ProtectedCargoInMission(const uint8_t *inMission) {
        __try {
            const int count = *reinterpret_cast<const int *>(inMission + kMissionCargoCount);
            const auto cargo = reinterpret_cast<void *const *>(inMission + kMissionCargo);
            for (int index = 0; index < count && index < 4096; index++)
                if (const std::string *name = ProtectedName(CargoNameCode(cargo[index])))
                    return name;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        return nullptr;
    }

    static void LogMission(const uint8_t *inMission) {
        __try {
            const int count = *reinterpret_cast<const int *>(inMission + kMissionCargoCount);
            const auto cargo = reinterpret_cast<void *const *>(inMission + kMissionCargo);
            Log::Info("CARGO: mission upload type {}/{} with {} cargo, first NameCode {}", inMission[8], inMission[0x10],
                      count, count > 0 ? CargoNameCode(cargo[0]) : 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    static uint64_t UploadMissionHook(void *inManager, uint8_t *inMission) {
        if (inMission && LogTraffic())
            LogMission(inMission);
        if (inMission) {
            if (const std::string *name = ProtectedCargoInMission(inMission)) {
                Log::Info("ONLINE: blocked an online mission carrying {} (mission not uploaded)", *name);
                return kMissionNotSent;
            }
        }
        return gOriginalUploadMission(inManager, inMission);
    }

    using CargoMissionFunction = void *(*)(void *manager, uint8_t type, void *cargo, uint32_t a4, char a5, char a6,
                                           int32_t a7, uint32_t a8, char a9, void *a10);
    static CargoMissionFunction gOriginalCargoMission = nullptr;

    static void *CargoMissionHook(void *inManager, uint8_t inType, void *inCargo, uint32_t a4, char a5, char a6,
                                  int32_t a7, uint32_t a8, char a9, void *a10) {
        if (LogTraffic())
            Log::Info("CARGO: cargo mission type {} NameCode {}", inType, CargoNameCode(inCargo));
        if (const std::string *name = ProtectedName(CargoNameCode(inCargo))) {
            Log::Info("ONLINE: blocked a cargo mission (type {}) for {} (mission not created)", inType, *name);
            return nullptr;
        }
        return gOriginalCargoMission(inManager, inType, inCargo, a4, a5, a6, a7, a8, a9, a10);
    }

    bool Install() {
        gOriginalSendRequest = reinterpret_cast<SendRequestFunction>(Signatures::Find(Signatures::kBaggageSendRequest));
        gOriginalPutWaste = reinterpret_cast<PutWasteFunction>(Signatures::Find(Signatures::kPutWaste));
        gOriginalUploadMission = reinterpret_cast<UploadMissionFunction>(Signatures::Find(Signatures::kUploadMission));
        gOriginalCargoMission = reinterpret_cast<CargoMissionFunction>(Signatures::Find(Signatures::kCargoMission));
        if (!gOriginalSendRequest || !gOriginalPutWaste || !gOriginalUploadMission || !gOriginalCargoMission) {
            Log::Info("ONLINE: ERROR: guard functions not found; mod items are NOT protected online (play offline)");
            return false;
        }
        const uintptr_t offsets[] = {Signatures::ModuleOffset(reinterpret_cast<void *>(gOriginalSendRequest)),
                                     Signatures::ModuleOffset(reinterpret_cast<void *>(gOriginalPutWaste)),
                                     Signatures::ModuleOffset(reinterpret_cast<void *>(gOriginalUploadMission)),
                                     Signatures::ModuleOffset(reinterpret_cast<void *>(gOriginalCargoMission))};
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalSendRequest), reinterpret_cast<PVOID>(&SendRequestHook));
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalPutWaste), reinterpret_cast<PVOID>(&PutWasteHook));
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalUploadMission), reinterpret_cast<PVOID>(&UploadMissionHook));
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalCargoMission), reinterpret_cast<PVOID>(&CargoMissionHook));
        const LONG status = DetourTransactionCommit();
        for (const uint32_t nameCode: Config::Get().guardTestNameCodes)
            Protect(nameCode, "test item " + std::to_string(nameCode));
        Log::Info("ONLINE: guard hooks (send request +0x{:X}, wastes +0x{:X}, mission +0x{:X}, cargo mission +0x{:X}): "
                  "status {} (0 = OK)", offsets[0], offsets[1], offsets[2], offsets[3], status);
        return status == NO_ERROR;
    }
}
