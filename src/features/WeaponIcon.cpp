#include "features/WeaponIcon.h"

#include "core/Identifiers.h"
#include "core/Log.h"
#include "engine/Engine.h"
#include "engine/GameLayout.h"
#include "engine/Objects.h"
#include "engine/Reflection.h"
#include "engine/Signatures.h"
#include "features/TextureFactory.h"

#include <Windows.h>
#include <detours.h>

#include <cstring>
#include <mutex>
#include <vector>

namespace WeaponIcon {
    struct CustomIcon {
        std::string key;
        std::string name;
        std::string templateName;
        std::string file;
        void *uiTexture = nullptr;
        bool buildFailed = false;
    };

    static std::mutex gIconsMutex;
    static std::vector<CustomIcon> gIcons;

    using FindIconFunction = void *(*)(void *table, const char **name);
    using AssignStringFunction = void (*)(const char **string, const char *text, int length);
    static FindIconFunction gOriginalFindIcon = nullptr;
    static AssignStringFunction gAssignString = nullptr;

    static const char *MakeGameString(const std::string &inText) {
        const char *string = nullptr;
        Engine::ScopedGlobalAllocator globalHeap;
        gAssignString(&string, inText.data(), static_cast<int>(inText.size()));
        return string;
    }

    static void *BuildIcon(void *inTable, CustomIcon &ioIcon) {
        void *texture = TextureFactory::Get(ioIcon.file);
        if (!texture) {
            Log::Info("ICON {}: texture {} not loaded yet (or missing in DS2WeaponMod\\textures)", ioIcon.key, ioIcon.file);
            return nullptr;
        }
        const char *templateName = MakeGameString(ioIcon.templateName);
        void *vanilla = gOriginalFindIcon(inTable, &templateName);
        if (!vanilla || Reflection::TypeNameOf(vanilla) != "UITexture") {
            Log::Info("ICON {}: ERROR: template icon \"{}\" not found", ioIcon.key, ioIcon.templateName);
            return nullptr;
        }
        auto **textureSlot = reinterpret_cast<void **>(static_cast<uint8_t *>(vanilla) + GameLayout::kUITextureTextureOffset);
        if (Reflection::TypeNameOf(*textureSlot) != "Texture") {
            Log::Info("ICON {}: ERROR: unexpected UITexture layout (no Texture at +0x{:X})", ioIcon.key,
                      GameLayout::kUITextureTextureOffset);
            return nullptr;
        }
        void *copy = Objects::Clone(vanilla, Identifiers::MakeUUID(ioIcon.key + ".icon"), true);
        if (!copy) {
            Log::Info("ICON {}: ERROR: could not copy the template icon", ioIcon.key);
            return nullptr;
        }
        *reinterpret_cast<void **>(static_cast<uint8_t *>(copy) + GameLayout::kUITextureTextureOffset) = texture;
        Log::Info("ICON {}: \"{}\" ready: copy {} of \"{}\" {} with texture {} ({})", ioIcon.key, ioIcon.name, copy,
                  ioIcon.templateName, vanilla, texture, ioIcon.file);
        return copy;
    }

    static void *FindIconHook(void *inTable, const char **inName) {
        const char *name = inName ? *inName : nullptr;
        if (name) {
            std::lock_guard lock(gIconsMutex);
            for (auto &icon: gIcons) {
                if (std::strcmp(name, icon.name.c_str()) != 0)
                    continue;
                if (!icon.uiTexture && !icon.buildFailed) {
                    icon.uiTexture = BuildIcon(inTable, icon);
                    icon.buildFailed = !icon.uiTexture && TextureFactory::Get(icon.file) != nullptr;
                }
                if (icon.uiTexture)
                    return icon.uiTexture;
                break;
            }
        }
        return gOriginalFindIcon(inTable, inName);
    }

    void Register(void *inListItem, const std::string &inKey, const nlohmann::json &inIcon) {
        CustomIcon icon;
        icon.key = inKey;
        icon.name = inIcon.at("name").get<std::string>();
        icon.templateName = inIcon.at("template").get<std::string>();
        icon.file = inIcon.at("file").get<std::string>();
        if (!gOriginalFindIcon || !gAssignString) {
            Log::Info("ICON {}: ERROR: icon hook not installed; keeping the source weapon's icon", inKey);
            return;
        }
        const auto field = Reflection::FindField(inListItem, "UiTextureBaseName");
        if (!field) {
            Log::Info("ICON {}: ERROR: no UiTextureBaseName on the list item; keeping the source weapon's icon", inKey);
            return;
        }
        auto **nameSlot = reinterpret_cast<const char **>(static_cast<uint8_t *>(inListItem) + field->offset);
        *nameSlot = MakeGameString(icon.name);
        Log::Info("ICON {}: list item {} UiTextureBaseName -> \"{}\" (icon file {}, template \"{}\")", inKey, inListItem,
                  icon.name, icon.file, icon.templateName);
        std::lock_guard lock(gIconsMutex);
        gIcons.push_back(std::move(icon));
    }

    bool Install() {
        gOriginalFindIcon = reinterpret_cast<FindIconFunction>(Signatures::Find(Signatures::kFindUiIcon));
        gAssignString = reinterpret_cast<AssignStringFunction>(Signatures::Find(Signatures::kAssignString));
        if (!gOriginalFindIcon || !gAssignString) {
            Log::Info("ICON: ERROR: icon functions not found; weapons keep their source icons");
            return false;
        }
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalFindIcon), reinterpret_cast<PVOID>(&FindIconHook));
        const LONG status = DetourTransactionCommit();
        Log::Info("ICON: icon lookup hook status {} (0 = OK)", status);
        return status == NO_ERROR;
    }
}
