#include "features/WeaponSound.h"

#include "core/Identifiers.h"
#include "core/Log.h"
#include "engine/Engine.h"
#include "engine/Objects.h"
#include "engine/Reflection.h"

#include <Windows.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace WeaponSound {
    using IsInitializedFunction = bool (*)();
    using LoadBankMemoryCopyFunction = int (*)(const void *bank, uint32_t size, uint32_t &outBankId);
    constexpr int kAkSuccess = 1;

    constexpr auto kWaitForSoundEngine = std::chrono::minutes(10);

    static std::mutex gBanksMutex;
    static std::vector<std::string> gPendingBanks;
    static bool gLoaderStarted = false;

    static uint32_t WwiseId(std::string_view inName) {
        uint32_t value = 2166136261u;
        for (const char c: inName) {
            value *= 16777619u;
            value ^= static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(c)));
        }
        return value;
    }

    static void *FindWwiseFunction(const char *inExportName) {
        return reinterpret_cast<void *>(GetProcAddress(GetModuleHandleW(nullptr), inExportName));
    }

    static void LoadBankFile(const std::string &inFile, LoadBankMemoryCopyFunction inLoadBank) {
        const auto path = Log::GameDir() + L"DS2WeaponMod\\sounds\\" + std::wstring(inFile.begin(), inFile.end());
        std::ifstream stream(path, std::ios::binary);
        if (!stream) {
            Log::Info("SOUND {}: file not found in DS2WeaponMod\\sounds (reinstall the mod)", inFile);
            return;
        }
        const std::vector<char> bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
        uint32_t bankId = 0;
        const int result = inLoadBank(bytes.data(), static_cast<uint32_t>(bytes.size()), bankId);
        Log::Info("SOUND {}: LoadBankMemoryCopy({} bytes) = {} ({}), bank id {}", inFile, bytes.size(), result,
                  result == kAkSuccess ? "ok" : "FAILED", bankId);
    }

    static void LoaderThread() {
        const auto isInitialized = reinterpret_cast<IsInitializedFunction>(
            FindWwiseFunction("?IsInitialized@SoundEngine@AK@@YA_NXZ"));
        const auto loadBank = reinterpret_cast<LoadBankMemoryCopyFunction>(
            FindWwiseFunction("?LoadBankMemoryCopy@SoundEngine@AK@@YA?AW4AKRESULT@@PEBXIAEAI@Z"));
        if (!isInitialized || !loadBank) {
            Log::Info("SOUND: ERROR: Wwise exports not found (IsInitialized {}, LoadBankMemoryCopy {})",
                      reinterpret_cast<void *>(isInitialized), reinterpret_cast<void *>(loadBank));
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + kWaitForSoundEngine;
        while (!isInitialized()) {
            if (std::chrono::steady_clock::now() > deadline) {
                Log::Info("SOUND: ERROR: the sound engine did not start; custom sounds not loaded");
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        std::vector<std::string> banks;
        {
            std::lock_guard lock(gBanksMutex);
            banks.swap(gPendingBanks);
        }
        for (const auto &bank: banks)
            LoadBankFile(bank, loadBank);
    }

    static void QueueBank(const std::string &inFile) {
        std::lock_guard lock(gBanksMutex);
        gPendingBanks.push_back(inFile);
        if (!gLoaderStarted) {
            gLoaderStarted = true;
            std::thread(LoaderThread).detach();
        }
    }

    static std::set<uint32_t> ReadIds(const nlohmann::json &inConfig, const char *inName) {
        std::set<uint32_t> ids;
        for (const auto &id: inConfig.value(inName, nlohmann::json::array()))
            ids.insert(id.get<uint32_t>());
        return ids;
    }

    static Objects::RawArray *SoftLinkedObjects(void *inConstants) {
        const auto parameters = Reflection::FindField(inConstants, "Parameters");
        if (!parameters)
            return nullptr;
        const auto list = Reflection::FindField(parameters->type, "DefaultSoftLinkedObjects");
        if (!list)
            return nullptr;
        return reinterpret_cast<Objects::RawArray *>(static_cast<uint8_t *>(inConstants) + parameters->offset +
                                                     list->offset);
    }

    static int SwapEvents(void *inConstants, const std::string &inKey, const std::set<uint32_t> &inReplace,
                          uint32_t inOurEvent, const std::set<uint32_t> &inMute, uint32_t inSilence) {
        Objects::RawArray *links = SoftLinkedObjects(inConstants);
        if (!links) {
            Log::Info("  ERROR: no Parameters.DefaultSoftLinkedObjects on the program constants");
            return 0;
        }
        std::vector<void *> objects(static_cast<void **>(links->data), static_cast<void **>(links->data) + links->count);
        int swapped = 0;
        for (size_t index = 0; index < objects.size(); index++) {
            void *object = objects[index];
            if (!object || Reflection::TypeNameOf(object) != "WwiseID")
                continue;
            const auto id = Reflection::ReadField(object, "Id").get<uint32_t>();
            const bool replace = inReplace.contains(id);
            if (!replace && !inMute.contains(id)) {
                Log::Info("  event slot {}: Wwise id {} kept", index, id);
                continue;
            }
            const uint32_t newId = replace ? inOurEvent : inSilence;
            void *copy = Objects::Clone(object, Identifiers::MakeUUID(inKey + ".wwise." + std::to_string(index)), true);
            Reflection::WriteField(copy, *Reflection::FindField(copy, "Id"), newId);
            objects[index] = copy;
            swapped++;
            Log::Info("  event slot {}: Wwise id {} -> {} ({})", index, id, newId, replace ? "our sound" : "muted");
        }
        auto *buffer = static_cast<void **>(Engine::Allocate(sizeof(void *) * objects.size()));
        std::memcpy(buffer, objects.data(), sizeof(void *) * objects.size());
        links->data = buffer;
        links->capacity = links->count;
        return swapped;
    }

    static void ReplaceFireSound(void *inAmmo, const std::string &inKey, const nlohmann::json &inFire) {
        const std::string event = inFire.at("event");
        const uint32_t ourEvent = WwiseId(event);
        const uint32_t silence = WwiseId(event + "_silence");
        Log::Info("SOUND {}: fire sound -> event {} ({}), bank {}", inKey, event, ourEvent, inFire.value("bank", ""));

        void *sound = Objects::GetReference(inAmmo, "FireSound");
        void *program = sound ? Objects::GetReference(sound, "GraphProgram") : nullptr;
        void *constants = program ? Objects::GetReference(program, "ExposedDataResource") : nullptr;
        Log::Info("  vanilla: sound {} ({}) program {} constants {}", sound, sound ? Reflection::TypeNameOf(sound) : "",
                  program, constants);
        if (!constants || Reflection::TypeNameOf(sound) != "GraphSoundResource") {
            Log::Info("  ERROR: fire sound is not a graph sound with constants; left unchanged");
            return;
        }

        void *soundCopy = Objects::Clone(sound, Identifiers::MakeUUID(inKey + ".fire_sound"), true);
        void *programCopy = Objects::Clone(program, Identifiers::MakeUUID(inKey + ".fire_program"), true);
        void *constantsCopy = Objects::Clone(constants, Identifiers::MakeUUID(inKey + ".fire_constants"), true);
        if (!soundCopy || !programCopy || !constantsCopy) {
            Log::Info("  ERROR: allocation failed; left unchanged");
            return;
        }
        Objects::SetReference(programCopy, "ExposedDataResource", constantsCopy);
        Objects::SetReference(soundCopy, "GraphProgram", programCopy);

        const int swapped = SwapEvents(constantsCopy, inKey, ReadIds(inFire, "replace_events"), ourEvent,
                                       ReadIds(inFire, "mute_events"), silence);
        if (swapped == 0) {
            Log::Info("  ERROR: none of the configured events is used by this sound; left unchanged");
            return;
        }
        Objects::SetReference(inAmmo, "FireSound", soundCopy);
        Log::Info("  ammo {} FireSound -> {} (program {}, constants {}): {} event(s) swapped", inAmmo, soundCopy,
                  programCopy, constantsCopy, swapped);
    }

    void Register(void *inAmmo, const std::string &inKey, const nlohmann::json &inSound) {
        if (!inAmmo) {
            Log::Info("SOUND {}: ERROR: \"sound\" needs the weapon's own ammo (new_ammo_id); skipped", inKey);
            return;
        }
        if (!inSound.contains("fire"))
            return;
        const auto &fire = inSound.at("fire");
        ReplaceFireSound(inAmmo, inKey, fire);
        if (fire.contains("bank"))
            QueueBank(fire.at("bank"));
    }
}
