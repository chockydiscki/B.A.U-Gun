#include "features/TextureFactory.h"

#include "core/Config.h"
#include "core/Identifiers.h"
#include "core/Log.h"
#include "engine/Engine.h"
#include "engine/GameLayout.h"
#include "engine/Objects.h"
#include "engine/Reflection.h"
#include "engine/Signatures.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace TextureFactory {
    static std::mutex gTexturesMutex;
    static std::unordered_map<std::string, void *> gTexturesByFile;
    static bool gTexturesCreated = false;

    struct BlobReader {
        void **vtable;
        uint32_t unused08;
        uint32_t byteSwap;
        const uint8_t *data;
        size_t size;
        size_t position;
        bool overrun;
    };

    static uint64_t ReaderRead(BlobReader *self, void *outBuffer, uint64_t inSize) {
        if (self->position + inSize > self->size) {
            self->overrun = true;
            inSize = self->size - self->position;
        }
        std::memcpy(outBuffer, self->data + self->position, inSize);
        self->position += inSize;
        return inSize;
    }

    static uint64_t ReaderSkip(BlobReader *self, uint64_t inSize) {
        self->position = std::min(self->size, self->position + static_cast<size_t>(inSize));
        return inSize;
    }

    static uint64_t ReaderTell(BlobReader *self) {
        return self->position;
    }

    template<size_t Slot>
    static uint64_t ReaderUnexpected(BlobReader *self, uint64_t inFirst, uint64_t inSecond) {
        Log::Info("TEXTURE reader: unexpected call to slot {} (+0x{:X}) args {:x} {:x} at pos {}", Slot,
                  Slot * sizeof(void *), inFirst, inSecond, self->position);
        return 0;
    }

    template<size_t... Slots>
    static auto MakeReaderVtable(std::index_sequence<Slots...>) {
        using namespace GameLayout;
        std::array<void *, kReaderVtableSlots> vtable{reinterpret_cast<void *>(&ReaderUnexpected<Slots>)...};
        vtable[kReaderReadSlot] = reinterpret_cast<void *>(&ReaderRead);
        vtable[kReaderSkipSlot] = reinterpret_cast<void *>(&ReaderSkip);
        vtable[kReaderTellSlot] = reinterpret_cast<void *>(&ReaderTell);
        return vtable;
    }

    static auto gReaderVtable = MakeReaderVtable(std::make_index_sequence<GameLayout::kReaderVtableSlots>());

    struct ReadBinaryMessage {
        void *unused;
        BlobReader *reader;
    };

    using ReadBinaryFunction = void (*)(void *texture, ReadBinaryMessage *message);

    static bool RunTextureLoader(const void *inHandler, void *inTexture, BlobReader *inReader) {
        ReadBinaryMessage message{nullptr, inReader};
        __try {
            reinterpret_cast<ReadBinaryFunction>(const_cast<void *>(inHandler))(inTexture, &message);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static std::vector<std::unique_ptr<std::vector<uint8_t>>> gLoadedFiles;

    static const std::vector<uint8_t> *LoadFile(const std::string &inFile) {
        const auto path = Log::GameDir() + L"DS2WeaponMod\\textures\\" + std::wstring(inFile.begin(), inFile.end());
        std::ifstream stream(path, std::ios::binary);
        if (!stream)
            return nullptr;
        auto contents = std::make_unique<std::vector<uint8_t>>(std::istreambuf_iterator<char>(stream),
                                                              std::istreambuf_iterator<char>());
        return gLoadedFiles.emplace_back(std::move(contents)).get();
    }

    static void *CreateTexture(void *inTemplate, const std::string &inFile) {
        const auto blob = LoadFile(inFile);
        if (!blob) {
            Log::Info("TEXTURE {}: file not found in DS2WeaponMod\\textures (reinstall the mod)", inFile);
            return nullptr;
        }
        const auto type = Reflection::TypeOf(inTemplate);
        const void *loader = Reflection::FindMessageHandler(type, "MsgReadBinary");
        if (!loader) {
            Log::Info("TEXTURE {}: Texture MsgReadBinary handler not found", inFile);
            return nullptr;
        }
        void *texture = Objects::Clone(inTemplate, Identifiers::MakeUUID("ds2wm.texture." + inFile), true);
        if (!texture)
            return nullptr;
        const auto bytes = static_cast<uint8_t *>(texture);
        std::memset(bytes + GameLayout::kTextureRuntimeStateBegin, 0,
                    Reflection::SizeOf(type) - GameLayout::kTextureRuntimeStateBegin);

        BlobReader reader{gReaderVtable.data(), 0, 0, blob->data(), blob->size(), 0, false};
        Log::Info("TEXTURE {}: {} bytes, calling MsgReadBinary handler +0x{:X} on {}", inFile, blob->size(),
                  Signatures::ModuleOffset(loader), texture);
        if (!RunTextureLoader(loader, texture, &reader)) {
            Log::Info("TEXTURE {}: ERROR fault inside the engine texture loader", inFile);
            return nullptr;
        }
        void *gpuTexture = *reinterpret_cast<void **>(bytes + GameLayout::kTextureGpuResourceOffset);
        Log::Info("TEXTURE {}: consumed {}/{} bytes{}, runtime texture {}", inFile, reader.position, blob->size(),
                  reader.overrun ? " (OVERRUN)" : "", gpuTexture);
        if (!gpuTexture || reader.overrun)
            return nullptr;
        return texture;
    }

    static std::vector<std::string> ConfiguredTextureFiles() {
        std::vector<std::string> files;
        for (const auto &weapon: Config::Get().newWeapons) {
            const auto look = weapon.value("look", nlohmann::json::object());
            for (const auto &texture: look.value("textures", nlohmann::json::array()))
                files.push_back(texture.at("file").get<std::string>());
            if (weapon.contains("icon"))
                files.push_back(weapon.at("icon").at("file").get<std::string>());
        }
        return files;
    }

    static void *FindAnyTexture(const Array<Ref<RTTIRefObject>> &inObjects) {
        for (size_t index = 0; index < inObjects.size(); index++) {
            const auto object = const_cast<RTTIRefObject *>(&*inObjects[index]);
            if (Reflection::TypeNameOf(object) == "Texture")
                return object;
        }
        return nullptr;
    }

    void OnGroupLoaded(const Array<Ref<RTTIRefObject>> &inObjects) {
        std::lock_guard lock(gTexturesMutex);
        if (gTexturesCreated)
            return;
        const auto files = ConfiguredTextureFiles();
        if (files.empty()) {
            gTexturesCreated = true;
            return;
        }
        void *templateTexture = FindAnyTexture(inObjects);
        if (!templateTexture)
            return;
        gTexturesCreated = true;

        Engine::ScopedGlobalAllocator persistentAllocations;
        for (const auto &file: files)
            if (!gTexturesByFile.contains(file))
                gTexturesByFile[file] = CreateTexture(templateTexture, file);
    }

    void *Get(const std::string &inFile) {
        std::lock_guard lock(gTexturesMutex);
        const auto found = gTexturesByFile.find(inFile);
        return found == gTexturesByFile.end() ? nullptr : found->second;
    }
}
