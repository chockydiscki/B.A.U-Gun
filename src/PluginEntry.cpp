// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/Config.h"
#include "core/Log.h"
#include "core/VersionPin.h"
#include "engine/Engine.h"
#include "engine/Signatures.h"
#include "engine/StreamListener.h"
#include "features/NetworkGuard.h"
#include "features/OnlineGuard.h"
#include "features/WeaponIcon.h"
#include "features/WeaponLook.h"

#include "Util/Offsets.h"
#include "Decima/Core/StreamingManager.h"

#include <Windows.h>
#include <detours.h>

static constexpr const char *kModVersion = "1.0.0";

using RegisterSymbolsFunction = void (*)(void *);
using StreamingManagerConstructorFunction = StreamingManager *(*)(StreamingManager *);

static RegisterSymbolsFunction gOriginalRegisterSymbols = nullptr;
static StreamingManagerConstructorFunction gOriginalStreamingManagerConstructor = nullptr;

static void RegisterSymbolsHook(void *inFactory) {
    gOriginalRegisterSymbols(inFactory);
    static bool indexed = false;
    if (!indexed) {
        indexed = true;
        Engine::IndexExportedSymbols();
    }
}

static StreamingManager *StreamingManagerConstructorHook(StreamingManager *inManager) {
    StreamingManager *result = gOriginalStreamingManagerConstructor(inManager);
    Log::Info("StreamingManager constructed @{}, IStreamingSystem @{}", static_cast<void *>(inManager),
              static_cast<void *>(inManager->mStreamingSystem));
    inManager->mStreamingSystem->AddEventListener(&StreamListener::Get());
    Log::Info("Stream listener registered");
    return result;
}

static bool FindStartupFunctions() {
    if (!Signatures::MapExportedSymbolTable())
        return false;
    gOriginalStreamingManagerConstructor = reinterpret_cast<StreamingManagerConstructorFunction>(
        Signatures::Find(Signatures::kStreamingManagerConstructor));
    gOriginalRegisterSymbols = reinterpret_cast<RegisterSymbolsFunction>(Signatures::Find(Signatures::kRegisterSymbols));
    if (!gOriginalStreamingManagerConstructor || !gOriginalRegisterSymbols) {
        Log::Info("ERROR: signature scan failed");
        return false;
    }
    Log::Info("Signatures: StreamingManager::ctor=+0x{:X} RegisterSymbols=+0x{:X}",
              Signatures::ModuleOffset(reinterpret_cast<const void *>(gOriginalStreamingManagerConstructor)),
              Signatures::ModuleOffset(reinterpret_cast<const void *>(gOriginalRegisterSymbols)));
    return true;
}

static LONG InstallStartupHooks() {
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());
    DetourAttach(reinterpret_cast<PVOID *>(&gOriginalStreamingManagerConstructor),
                 reinterpret_cast<PVOID>(&StreamingManagerConstructorHook));
    DetourAttach(reinterpret_cast<PVOID *>(&gOriginalRegisterSymbols), reinterpret_cast<PVOID>(&RegisterSymbolsHook));
    return DetourTransactionCommit();
}

static bool IsGameProcess() {
    wchar_t path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const wchar_t *fileName = wcsrchr(path, L'\\');
    return _wcsicmp(fileName ? fileName + 1 : path, L"DS2.exe") == 0;
}

static void Attach() {
    if (!IsGameProcess())
        return;
    Log::Init();
    Log::Info("DS2WeaponMod {} loading", kModVersion);

    if (!VersionPin::Check())
        return;
    Config::Load();
    if (!FindStartupFunctions())
        return;

    const LONG status = InstallStartupHooks();
    Log::Info("Hooks installed: status={} (0 = OK)", status);
    WeaponLook::Install();
    OnlineGuard::Install();
    NetworkGuard::Install();
    WeaponIcon::Install();
}

BOOL APIENTRY DllMain(HINSTANCE, DWORD inReason, LPVOID) {
    if (inReason == DLL_PROCESS_ATTACH)
        Attach();
    return TRUE;
}
