#pragma once

#include <cstdint>

namespace Signatures {
    struct Signature {
        const char *name;
        const char *pattern;
    };

    inline constexpr Signature kStreamingManagerConstructor{
        "StreamingManager::StreamingManager",
        "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 33 ED 48 8D 05"};
    inline constexpr Signature kRegisterSymbols{
        "RTTIFactory::RegisterSymbols",
        "48 89 4C 24 08 56 48 83 EC 70 48 89 5C 24 68 48 8D 0D ? ? ? ? 48 89"};

    inline constexpr Signature kGetEntityResource{
        "DSWeaponParameter::GetEntityResource",
        "48 83 EC 28 48 8D 91 64 02 00 00 48 8B 42 08 48 0B 02 75 05 48 83 C4 28 C3"};
    inline constexpr Signature kEntityResourceInit{
        "EntityResource::Init",
        "48 89 4C 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 58 65 48 8B 04 25 58 00 00 00 "
        "48 8B F9 48 8B 08 B8 A8 18 00 00 48 89 4D 58 80 3C 08 00 75 05 E8 ? ? ? ? E8 ? ? ? ? 48 8D 4F 58"};
    inline constexpr Signature kFindObjectByUUID{
        "StreamingManager::FindObjectByUUID",
        "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 30 48 8B 3D ? ? ? ? 48 8B F2 48 8D 9F B8 05 00 00"};

    inline constexpr Signature kBaggageSendRequest{
        "DSBaggageManager::SendRequest",
        "40 56 41 56 41 57 48 83 EC 40 48 83 79 10 00"};
    inline constexpr Signature kPutWaste{
        "DSNetWastes::PutWaste",
        "40 53 55 56 41 56 41 57 48 81 EC A0 00 00 00"};
    inline constexpr Signature kUploadMission{
        "DSNetOnlineMissionManager::UploadMission",
        "48 8B C4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8D A8 E8 FE FF FF"};
    inline constexpr Signature kCargoMission{
        "DSNetOnlineMissionManager::CreateCargoMission",
        "40 55 53 56 57 41 55 41 57 48 8D AC 24 F8 FE FF FF"};

    inline constexpr Signature kFindUiIcon{
        "UIIconTable::Find",
        "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B F9 4C 8B DA 48 8B CA E8 ? ? ? ? 49 8B 0B"};

    inline constexpr Signature kAssignString{
        "String::Assign",
        "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 01 48 8B EA 49 63 F8"};

    void *Find(const Signature &inSignature);

    bool MapExportedSymbolTable();

    uintptr_t ModuleOffset(const void *inAddress);
}
