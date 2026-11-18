#include "features/WeaponLook.h"

#include "core/Identifiers.h"
#include "core/Log.h"
#include "engine/Engine.h"
#include "engine/GameLayout.h"
#include "engine/Objects.h"
#include "engine/Reflection.h"
#include "engine/Signatures.h"
#include "features/TextureFactory.h"

#include "Decima/Core/RTTIRefObject.h"

#include <Windows.h>
#include <detours.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace WeaponLook {
    struct LookedWeapon {
        std::string key;
        nlohmann::json look;
        void *sourceEntity = nullptr;
        void *entityClone = nullptr;
        bool buildFailed = false;
    };

    static std::mutex gWeaponsMutex;
    static std::unordered_map<void *, LookedWeapon> gWeaponsByParameter;

    using GetEntityResourceFunction = void *(*)(void *weaponParameter);
    using EntityResourceInitFunction = void (*)(void *entity);
    using FindObjectByUUIDFunction = void *(*)(void *unused, const GGUUID *uuid);
    using MsgInitFunction = void (*)(void *object, void *message);

    static GetEntityResourceFunction gOriginalGetEntityResource = nullptr;
    static EntityResourceInitFunction gEntityResourceInit = nullptr;
    static FindObjectByUUIDFunction gFindObjectByUUID = nullptr;

    struct CapturedObject {
        GGUUID uuid;
        void *object = nullptr;
    };

    static std::mutex gCapturedMutex;
    static std::vector<CapturedObject> gCapturedObjects;

    static void *FindCapturedObject(const GGUUID &inUUID) {
        std::lock_guard lock(gCapturedMutex);
        for (const auto &captured: gCapturedObjects)
            if (captured.uuid == inUUID)
                return captured.object;
        return nullptr;
    }

    static void *FindLoadedObject(const std::string &inUUID) {
        const auto uuid = GGUUID::Parse(inUUID);
        void *object = gFindObjectByUUID ? gFindObjectByUUID(nullptr, &uuid) : nullptr;
        return object ? object : FindCapturedObject(uuid);
    }

    void OnGroupLoaded(const Array<Ref<RTTIRefObject>> &inObjects, bool inUnloading) {
        std::lock_guard lock(gCapturedMutex);
        if (gCapturedObjects.empty())
            return;
        for (size_t index = 0; index < inObjects.size(); index++) {
            const auto object = const_cast<RTTIRefObject *>(&*inObjects[index]);
            for (auto &captured: gCapturedObjects) {
                if (!(captured.uuid == object->ObjectUUID))
                    continue;
                captured.object = inUnloading ? nullptr : object;
                Log::Info("LOOK: {} {} {}", inUnloading ? "released" : "captured", object->ObjectUUID,
                          Reflection::TypeNameOf(object));
            }
        }
    }

    static void WantCaptured(const std::string &inUUID) {
        std::lock_guard lock(gCapturedMutex);
        gCapturedObjects.push_back({GGUUID::Parse(inUUID), nullptr});
    }

    static void *FindLoadedObjectOfType(const std::string &inUUID, std::string_view inType) {
        void *object = FindLoadedObject(inUUID);
        return object && Reflection::TypeNameOf(object) == inType ? object : nullptr;
    }

    static GGUUID LookUUID(const std::string &inKey, const std::string &inPart) {
        return Identifiers::MakeUUID(inKey + ".look." + inPart);
    }

    static void BorrowReplacements(const nlohmann::json &inApvConfig, std::vector<void *> &ioReplacements) {
        for (const auto &uuid: inApvConfig.value("borrow_replacements_from", nlohmann::json::array())) {
            void *other = FindLoadedObjectOfType(uuid.get<std::string>(), "ArtPartsVariationResource");
            if (!other) {
                Log::Info("  WARN: APV {} to borrow from is not loaded, skipped", uuid.dump());
                continue;
            }
            const auto borrowed = Objects::GetReferenceArray(other, "ReplaceTextureSetResources");
            ioReplacements.insert(ioReplacements.end(), borrowed.begin(), borrowed.end());
            Log::Info("  borrowed {} texture-set replacements from APV {}", borrowed.size(), other);
        }
    }

    static std::vector<uint32_t> TargetParts(void *inReplacement) {
        const Objects::RawArray *parts = Objects::GetArray(inReplacement, "TargetModelPartNames");
        if (!parts)
            return {};
        const auto names = static_cast<const uint32_t *>(parts->data);
        return std::vector<uint32_t>(names, names + parts->count);
    }

    static void BorrowReplacementsByPart(const std::string &inKey, const nlohmann::json &inApvConfig,
                                         std::vector<void *> &ioReplacements) {
        size_t retargetIndex = 0;
        for (const auto &borrow: inApvConfig.value("borrow_parts_from", nlohmann::json::array())) {
            const auto requiredTexture = borrow.value("only_if_texture", std::string());
            if (!requiredTexture.empty() && !TextureFactory::Get(requiredTexture)) {
                Log::Info("  borrow for parts {} skipped: texture {} unavailable", borrow.at("match_parts").dump(),
                          requiredTexture);
                continue;
            }
            void *other = FindLoadedObjectOfType(borrow.at("apv").get<std::string>(), "ArtPartsVariationResource");
            if (!other) {
                Log::Info("  WARN: APV {} to borrow from is not loaded, skipped", borrow.at("apv").dump());
                continue;
            }
            const auto wantedParts = borrow.at("match_parts").get<std::vector<uint32_t>>();
            for (void *replacement: Objects::GetReferenceArray(other, "ReplaceTextureSetResources")) {
                const auto targets = TargetParts(replacement);
                const bool matches = std::ranges::any_of(targets, [&](uint32_t inPart) {
                    return std::ranges::find(wantedParts, inPart) != wantedParts.end();
                });
                if (!matches)
                    continue;
                if (borrow.contains("target_parts")) {
                    const auto newTargets = borrow.at("target_parts").get<std::vector<uint32_t>>();
                    replacement = Objects::Clone(replacement, LookUUID(inKey, "retarget." + std::to_string(retargetIndex++)), true);
                    Objects::ReplaceArray(replacement, "TargetModelPartNames", newTargets.data(),
                                          static_cast<uint32_t>(newTargets.size()));
                }
                ioReplacements.push_back(replacement);
                Log::Info("  borrowed replacement {} (TextureSet {}) for parts {} from APV {}", replacement,
                          Objects::GetReference(replacement, "TextureSet"),
                          borrow.value("target_parts", borrow.at("match_parts")).dump(), other);
            }
        }
    }

    static void AddExtraTextureSets(const std::string &inKey, const nlohmann::json &inApvConfig,
                                    std::vector<void *> &ioReplacements) {
        size_t extraIndex = 0;
        for (const auto &extra: inApvConfig.value("extra_texture_sets", nlohmann::json::array())) {
            const auto requiredTexture = extra.value("only_if_texture", std::string());
            if (!requiredTexture.empty() && !TextureFactory::Get(requiredTexture)) {
                Log::Info("  extra texture set {} skipped: texture {} unavailable", extra.at("texture_set").dump(),
                          requiredTexture);
                continue;
            }
            void *textureSet = FindLoadedObjectOfType(extra.at("texture_set").get<std::string>(), "TextureSet");
            if (ioReplacements.empty() || !textureSet) {
                Log::Info("  WARN: extra texture set {} not available (loaded={}), skipped", extra.at("texture_set").dump(),
                          textureSet != nullptr);
                continue;
            }
            void *replacement = Objects::Clone(ioReplacements.front(), LookUUID(inKey, "rts." + std::to_string(extraIndex++)), true);
            Objects::SetReference(replacement, "TextureSet", textureSet);
            const auto parts = extra.value("parts", std::vector<uint32_t>{});
            Objects::ReplaceArray(replacement, "TargetModelPartNames", parts.data(), static_cast<uint32_t>(parts.size()));
            ioReplacements.push_back(replacement);
            Log::Info("  extra texture-set replacement -> TextureSet {} on {} parts", textureSet, parts.size());
        }
    }

    static void **TextureSlotOfEntry(const Objects::RawArray &inEntries, size_t inEntrySize, uint32_t inIndex) {
        auto entry = static_cast<uint8_t *>(inEntries.data) + inIndex * inEntrySize;
        return reinterpret_cast<void **>(entry + GameLayout::kTextureSetEntryTextureOffset);
    }

    static void *CloneTextureSet(const std::string &inKey, const std::string &inFile, void *inTextureSet,
                                 const Objects::RawArray &inEntries) {
        void *clone = Objects::Clone(inTextureSet, LookUUID(inKey, "set." + inFile), true);
        Objects::ReplaceArray(clone, "Entries", inEntries.data, inEntries.count);
        return clone;
    }

    static void ReinitializeTextureSet(void *inTextureSet) {
        const auto init = Reflection::FindMessageHandler(Reflection::TypeOf(inTextureSet), "MsgInit");
        if (!init)
            return;
        uint64_t unusedMessage[4]{};
        reinterpret_cast<MsgInitFunction>(const_cast<void *>(init))(inTextureSet, unusedMessage);
    }

    static void SwapInCustomTexture(const std::string &inKey, const nlohmann::json &inTextureConfig,
                                    std::vector<void *> &ioReplacements, std::unordered_map<void *, void *> &ioSetClones) {
        const auto file = inTextureConfig.at("file").get<std::string>();
        void *ourTexture = TextureFactory::Get(file);
        if (!ourTexture) {
            Log::Info("  WARN: custom texture {} unavailable, keeping game texture", inTextureConfig.at("file").dump());
            return;
        }
        const auto replacedUUID = GGUUID::Parse(inTextureConfig.at("replace_texture_uuid").get<std::string>());

        for (void *&replacement: ioReplacements) {
            void *textureSet = Objects::GetReference(replacement, "TextureSet");
            if (!textureSet)
                continue;
            size_t entrySize = 0;
            const Objects::RawArray *entries = Objects::GetArray(textureSet, "Entries", &entrySize);
            if (!entries || entrySize < GameLayout::kTextureSetEntryMinimumSize)
                continue;
            for (uint32_t entryIndex = 0; entryIndex < entries->count; entryIndex++) {
                const auto texture = static_cast<RTTIRefObject *>(*TextureSlotOfEntry(*entries, entrySize, entryIndex));
                if (!texture || !(texture->ObjectUUID == replacedUUID))
                    continue;

                void *&setClone = ioSetClones[textureSet];
                if (!setClone)
                    setClone = CloneTextureSet(inKey, file, textureSet, *entries);
                *TextureSlotOfEntry(*Objects::GetArray(setClone, "Entries"), entrySize, entryIndex) = ourTexture;
                ReinitializeTextureSet(setClone);

                void *newReplacement = Objects::Clone(replacement, LookUUID(inKey, "rts." + file), true);
                Objects::SetReference(newReplacement, "TextureSet", setClone);
                Log::Info("  custom texture {} -> set {} entry {} (replacement {} -> {})", inTextureConfig.at("file").dump(),
                          setClone, entryIndex, replacement, newReplacement);
                replacement = newReplacement;
            }
        }
    }

    static void *BuildTextureSwapComponent(const LookedWeapon &inWeapon, const nlohmann::json &inApvConfig) {
        void *templateApv = FindLoadedObjectOfType(inApvConfig.at("template"), "ArtPartsVariationResource");
        if (!templateApv) {
            Log::Info("  ERROR: APV template {} not loaded / wrong type", inApvConfig.at("template").dump());
            return nullptr;
        }
        auto replacements = Objects::GetReferenceArray(templateApv, "ReplaceTextureSetResources");
        BorrowReplacements(inApvConfig, replacements);
        BorrowReplacementsByPart(inWeapon.key, inApvConfig, replacements);
        AddExtraTextureSets(inWeapon.key, inApvConfig, replacements);
        std::unordered_map<void *, void *> setClones;
        for (const auto &textureConfig: inWeapon.look.value("textures", nlohmann::json::array()))
            SwapInCustomTexture(inWeapon.key, textureConfig, replacements, setClones);

        void *apv = Objects::Clone(templateApv, LookUUID(inWeapon.key, "apv"), true);
        if (!apv)
            return nullptr;
        Objects::ReplaceArray(apv, "ReplaceTextureSetResources", replacements.data(), static_cast<uint32_t>(replacements.size()));
        for (const auto &[configName, fieldName]: {std::pair{"visible_parts", "VisibleModelPartNames"},
                                                    std::pair{"invisible_parts", "InvisibleModelPartNames"}}) {
            if (!inApvConfig.contains(configName))
                continue;
            const auto parts = inApvConfig.at(configName).get<std::vector<uint32_t>>();
            Objects::ReplaceArray(apv, fieldName, parts.data(), static_cast<uint32_t>(parts.size()));
            Log::Info("  {}: {} parts", fieldName, parts.size());
        }
        Log::Info("  APV component {} built from template {} with {} texture-set replacements", apv, templateApv,
                  replacements.size());
        return apv;
    }

    static uint32_t ShaderVariableHash(const nlohmann::json &inName) {
        static constexpr uint32_t kCrc32cPolynomial = 0x82F63B78u;
        static constexpr uint32_t kClearTopBit = 0x7FFFFFFFu;
        if (inName.is_number_integer())
            return inName.get<uint32_t>();
        uint32_t crc = 0;
        for (const unsigned char character: inName.get<std::string>()) {
            crc ^= character;
            for (int bit = 0; bit < 8; bit++)
                crc = (crc >> 1) ^ (kCrc32cPolynomial & (0u - (crc & 1u)));
        }
        return crc & kClearTopBit;
    }

    static bool WriteRaw(void *inObject, const char *inField, const void *inValue, size_t inSize) {
        const auto field = Reflection::FindField(inObject, inField);
        if (!field)
            return false;
        std::memcpy(static_cast<uint8_t *>(inObject) + field->offset, inValue, inSize);
        return true;
    }

    static void WriteBool(void *inObject, const char *inField, bool inValue) {
        if (const auto field = Reflection::FindField(inObject, inField))
            Reflection::WriteField(inObject, *field, inValue);
    }

    static void WriteConstantValue(void *inControl, const nlohmann::json &inControlConfig) {
        if (inControlConfig.contains("vec3")) {
            const auto components = inControlConfig.at("vec3").get<std::vector<float>>();
            const float vector[4] = {components.at(0), components.at(1), components.at(2),
                                     components.size() > 3 ? components[3] : 1.0f};
            for (const char *field: {"Vec3Value", "Vec3StartValue", "Vec3EndValue"})
                WriteRaw(inControl, field, vector, sizeof(vector));
        } else {
            const float value = inControlConfig.at("float").get<float>();
            for (const char *field: {"FloatValue", "FloatStartValue", "FloatEndValue"})
                WriteRaw(inControl, field, &value, sizeof(value));
        }
    }

    static void *BuildShaderControl(void *inTemplate, const LookedWeapon &inWeapon, size_t inIndex,
                                    const nlohmann::json &inControlConfig) {
        void *control = Objects::Clone(inTemplate, LookUUID(inWeapon.key, "control." + std::to_string(inIndex)), true);
        if (!control)
            return nullptr;
        const uint32_t variableHash = ShaderVariableHash(inControlConfig.at("var"));
        const uint32_t meshHash = inControlConfig.contains("mesh") ? ShaderVariableHash(inControlConfig.at("mesh")) : 0;
        const uint32_t noCondition = 0;
        WriteRaw(control, "VariableNameHash", &variableHash, sizeof(variableHash));
        WriteRaw(control, "MeshNameHash", &meshHash, sizeof(meshHash));
        WriteRaw(control, "ValidConditionNameHash", &noCondition, sizeof(noCondition));
        Objects::SetReference(control, "CurveResource", nullptr);

        const bool isVector = inControlConfig.contains("vec3");
        WriteBool(control, "IsVec3Value", isVector);
        WriteBool(control, "IsInitializeOnLeave", false);
        WriteBool(control, "IsUpdatePerFrame", inControlConfig.value("per_frame", true));
        WriteConstantValue(control, inControlConfig);

        Log::Info("  look control #{} var={} hash={} {} -> {}", inIndex, inControlConfig.at("var").dump(), variableHash,
                  isVector ? "vec3" : "float", isVector ? inControlConfig.at("vec3").dump() : inControlConfig.at("float").dump());
        return control;
    }

    static void *BuildShaderControlComponent(const LookedWeapon &inWeapon, void *inComponent) {
        void *component = Objects::Clone(inComponent, LookUUID(inWeapon.key, "shadercomponent"), true);
        auto initControls = Objects::GetReferenceArray(component, "InitializeControlResources");
        auto perFrameControls = Objects::GetReferenceArray(component, "ControlResources");
        void *templateControl = !initControls.empty() ? initControls.front()
                              : !perFrameControls.empty() ? perFrameControls.front() : nullptr;
        if (!templateControl) {
            Log::Info("  ERROR: shader control component has no template control to copy");
            return nullptr;
        }
        size_t controlIndex = 0;
        for (const auto &controlConfig: inWeapon.look.value("controls", nlohmann::json::array())) {
            void *control = BuildShaderControl(templateControl, inWeapon, controlIndex++, controlConfig);
            if (!control)
                continue;
            if (controlConfig.value("list", std::string("init")) == "control")
                perFrameControls.push_back(control);
            else
                initControls.push_back(control);
        }
        Objects::ReplaceArray(component, "InitializeControlResources", initControls.data(), static_cast<uint32_t>(initControls.size()));
        Objects::ReplaceArray(component, "ControlResources", perFrameControls.data(), static_cast<uint32_t>(perFrameControls.size()));
        Log::Info("  shader control component cloned: {} init + {} per-frame controls", initControls.size(),
                  perFrameControls.size());
        return component;
    }

    static bool RebuildEntityRuntimeTables(void *inEntity) {
        using namespace GameLayout;
        __try {
            std::memset(static_cast<uint8_t *>(inEntity) + kEntityRuntimeTablesBegin, 0,
                        kEntityRuntimeTablesEnd - kEntityRuntimeTablesBegin);
            gEntityResourceInit(inEntity);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static void *BuildEntityClone(const LookedWeapon &inWeapon, void *inSourceEntity) {
        Log::Info("LOOK {}: building themed entity from {} ({})", inWeapon.key, inSourceEntity,
                  Reflection::TypeNameOf(inSourceEntity));
        void *entity = Objects::Clone(inSourceEntity, LookUUID(inWeapon.key, "entity"), true);
        if (!entity)
            return nullptr;

        auto components = Objects::GetReferenceArray(entity, "EntityComponentResources");
        bool foundShaderComponent = false;
        for (void *&component: components) {
            if (!component || Reflection::TypeNameOf(component) != "DSEquipmentShaderControlComponentResource")
                continue;
            component = BuildShaderControlComponent(inWeapon, component);
            if (!component)
                return nullptr;
            foundShaderComponent = true;
        }
        const bool wantsControls = !inWeapon.look.value("controls", nlohmann::json::array()).empty();
        if (wantsControls && !foundShaderComponent) {
            Log::Info("  ERROR: source entity has no DSEquipmentShaderControlComponentResource");
            return nullptr;
        }
        if (inWeapon.look.contains("apv")) {
            void *textureSwaps = BuildTextureSwapComponent(inWeapon, inWeapon.look.at("apv"));
            if (!textureSwaps)
                return nullptr;
            components.push_back(textureSwaps);
        }
        Objects::ReplaceArray(entity, "EntityComponentResources", components.data(), static_cast<uint32_t>(components.size()));

        if (!gEntityResourceInit || !RebuildEntityRuntimeTables(entity)) {
            Log::Info("  ERROR: could not rebuild the cloned entity's runtime tables; using vanilla entity");
            return nullptr;
        }
        Log::Info("  entity runtime tables rebuilt (EntityResource init)");
        Log::Info("LOOK {}: themed entity {} ready", inWeapon.key, entity);
        return entity;
    }

    static void BuildLook(LookedWeapon &ioWeapon, void *inSourceEntity) {
        if (ioWeapon.sourceEntity && ioWeapon.sourceEntity != inSourceEntity)
            Log::Info("LOOK {}: source entity changed {} -> {} (reloaded?), rebuilding", ioWeapon.key, ioWeapon.sourceEntity,
                      inSourceEntity);
        ioWeapon.sourceEntity = inSourceEntity;
        {
            Engine::ScopedGlobalAllocator persistentAllocations;
            try {
                ioWeapon.entityClone = BuildEntityClone(ioWeapon, inSourceEntity);
            } catch (const std::exception &error) {
                Log::Info("LOOK {}: build failed: {}", ioWeapon.key, error.what());
                ioWeapon.entityClone = nullptr;
            }
        }
        ioWeapon.buildFailed = ioWeapon.entityClone == nullptr;
    }

    static void *GetEntityResourceHook(void *inWeaponParameter) {
        void *vanillaEntity = gOriginalGetEntityResource(inWeaponParameter);
        if (!vanillaEntity)
            return vanillaEntity;

        std::lock_guard lock(gWeaponsMutex);
        const auto found = gWeaponsByParameter.find(inWeaponParameter);
        if (found == gWeaponsByParameter.end())
            return vanillaEntity;

        LookedWeapon &weapon = found->second;
        const bool sameSource = weapon.sourceEntity == vanillaEntity;
        if (sameSource && weapon.entityClone)
            return weapon.entityClone;
        if (sameSource && weapon.buildFailed)
            return vanillaEntity;
        BuildLook(weapon, vanillaEntity);
        return weapon.entityClone ? weapon.entityClone : vanillaEntity;
    }

    bool Install() {
        void *getEntityResource = Signatures::Find(Signatures::kGetEntityResource);
        gEntityResourceInit = reinterpret_cast<EntityResourceInitFunction>(Signatures::Find(Signatures::kEntityResourceInit));
        if (!getEntityResource || !gEntityResourceInit) {
            Log::Info("LOOK: required function not found, looks disabled");
            return false;
        }
        gFindObjectByUUID = reinterpret_cast<FindObjectByUUIDFunction>(Signatures::Find(Signatures::kFindObjectByUUID));
        if (!gFindObjectByUUID)
            Log::Info("LOOK: FindObjectByUUID not found; texture-swap looks unavailable");

        gOriginalGetEntityResource = reinterpret_cast<GetEntityResourceFunction>(getEntityResource);
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());
        DetourAttach(reinterpret_cast<PVOID *>(&gOriginalGetEntityResource), reinterpret_cast<PVOID>(&GetEntityResourceHook));
        const auto status = DetourTransactionCommit();
        Log::Info("LOOK: GetEntityResource hook at +0x{:X}: status {}", Signatures::ModuleOffset(getEntityResource), status);
        return status == NO_ERROR;
    }

    void Register(void *inWeaponParameter, const std::string &inKey, const nlohmann::json &inLook) {
        std::lock_guard lock(gWeaponsMutex);
        gWeaponsByParameter[inWeaponParameter] = LookedWeapon{inKey, inLook};
        const auto apv = inLook.value("apv", nlohmann::json::object());
        for (const auto &extra: apv.value("extra_texture_sets", nlohmann::json::array()))
            WantCaptured(extra.at("texture_set").get<std::string>());
        Log::Info("LOOK {}: registered weapon parameter {} with {} controls", inKey, inWeaponParameter,
                  inLook.value("controls", nlohmann::json::array()).size());
    }
}
