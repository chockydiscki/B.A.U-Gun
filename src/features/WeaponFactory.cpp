#include "features/WeaponFactory.h"

#include "core/Config.h"
#include "core/Identifiers.h"
#include "core/Log.h"
#include "engine/Engine.h"
#include "engine/Objects.h"
#include "engine/Reflection.h"
#include "features/OnlineGuard.h"
#include "features/WeaponIcon.h"
#include "features/WeaponLook.h"
#include "features/WeaponSound.h"

#include "Decima/Core/LocalizedTextResource.h"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace WeaponFactory {
    using Objects::GetReference;
    using Objects::GetReferenceArray;
    using Reflection::ReadField;
    using Reflection::TypeNameOf;

    static constexpr int kMaxCollectionDepth = 8;

    struct Registry {
        std::map<void *, void *> ownerOf;
        std::vector<void *> objects;

        void Walk(void *inCollection, int inDepth = 0) {
            if (!inCollection || inDepth > kMaxCollectionDepth)
                return;
            for (void *member: GetReferenceArray(inCollection, "Objects")) {
                if (!member || ownerOf.contains(member))
                    continue;
                ownerOf[member] = inCollection;
                objects.push_back(member);
                if (TypeNameOf(member) == "ObjectCollection")
                    Walk(member, inDepth + 1);
            }
        }

        void *OwnerOf(void *inObject) const {
            const auto found = ownerOf.find(inObject);
            return found == ownerOf.end() ? nullptr : found->second;
        }

        std::vector<void *> OfType(std::string_view inType) const {
            std::vector<void *> matching;
            for (void *object: objects)
                if (TypeNameOf(object) == inType)
                    matching.push_back(object);
            return matching;
        }

        void *FindByField(std::string_view inType, std::string_view inField, const nlohmann::json &inValue) const {
            for (void *object: OfType(inType))
                if (ReadField(object, inField) == inValue)
                    return object;
            return nullptr;
        }

        void *FindReferencing(std::string_view inType, std::string_view inField, void *inTarget) const {
            for (void *object: OfType(inType))
                if (GetReference(object, inField) == inTarget)
                    return object;
            return nullptr;
        }
    };

    struct WeaponChain {
        void *weapon = nullptr;
        void *listItem = nullptr;
        void *baggage = nullptr;
        void *catalogue = nullptr;
        void *trait = nullptr;
        void *ammo = nullptr;
    };

    struct WeaponRequest {
        std::string key;
        std::string sourceWeaponId;
        std::string newWeaponId;
        std::string newAmmoId;
        uint32_t listItemId = 0;
        bool dryRun = false;
        const nlohmann::json *config = nullptr;
    };

    struct NameCodes {
        uint32_t listItem;
        uint32_t baggage;
        uint32_t catalogue;
    };

    static bool SetField(void *inObject, std::string_view inName, const nlohmann::json &inValue) {
        const auto field = Reflection::FindField(inObject, inName);
        if (!field || !Reflection::WriteField(inObject, *field, inValue)) {
            Log::Info("  ERROR: cannot set {}.{} = {}", TypeNameOf(inObject), inName, inValue.dump());
            return false;
        }
        return true;
    }

    static void ApplyOverrides(void *inObject, const nlohmann::json &inRequest, const char *inSection) {
        for (const auto &[fieldName, value]: inRequest.value(inSection, nlohmann::json::object()).items()) {
            const auto before = ReadField(inObject, fieldName);
            SetField(inObject, fieldName, value);
            Log::Info("  set {}.{}: {} -> {}", TypeNameOf(inObject), fieldName, before.dump(),
                      ReadField(inObject, fieldName).dump());
        }
    }

    static const RTTI *AmmoIdType(void *inTrait) {
        const auto field = Reflection::FindField(inTrait, "SelectableAmmoIds");
        return field ? field->type->AsContainer()->mItemType : nullptr;
    }

    static nlohmann::json FirstAmmoId(void *inTrait) {
        const Objects::RawArray *ammoIds = Objects::GetArray(inTrait, "SelectableAmmoIds");
        const RTTI *ammoIdType = AmmoIdType(inTrait);
        if (!ammoIds || !ammoIds->count || !ammoIdType)
            return nullptr;
        return ReadField(ammoIds->data, Reflection::Field{ammoIdType, 0, "SelectableAmmoIds[0]"});
    }

    static WeaponChain FindSourceChain(const std::string &inWeaponId, const Registry &inEquipment, const Registry &inCatalogue) {
        WeaponChain source;
        source.weapon = inEquipment.FindByField("DSWeaponParameter", "Id", inWeaponId);
        if (!source.weapon)
            return source;
        source.listItem = GetReference(source.weapon, "ListItem");
        if (source.listItem)
            source.baggage = inCatalogue.FindReferencing("DSGameBaggageListItem", "Contents", source.listItem);
        if (source.baggage)
            source.catalogue = inCatalogue.FindReferencing("DSGameCatalogueListItem", "Baggage", source.baggage);
        const auto traits = GetReferenceArray(source.weapon, "WeaponTraits");
        source.trait = traits.empty() ? nullptr : traits.front();
        const auto ammoId = source.trait ? FirstAmmoId(source.trait) : nlohmann::json();
        if (ammoId.is_string())
            source.ammo = inEquipment.FindByField("DSAmmoParameter", "Id", ammoId);
        return source;
    }

    static bool CheckIdsAreFree(const WeaponRequest &inRequest, const NameCodes &inCodes, const Registry &inEquipment,
                                const Registry &inCatalogue) {
        if (inEquipment.FindByField("DSWeaponParameter", "Id", inRequest.newWeaponId)) {
            Log::Info("  ERROR: EDSWeaponId {} is already used by a vanilla weapon, skipping", inRequest.newWeaponId);
            return false;
        }
        if (!inRequest.newAmmoId.empty() && inEquipment.FindByField("DSAmmoParameter", "Id", inRequest.newAmmoId)) {
            Log::Info("  ERROR: EDSAmmoId {} is already used, skipping", inRequest.newAmmoId);
            return false;
        }
        std::set<uint32_t> usedListIds;
        std::set<uint32_t> usedNameCodes;
        for (const char *listType: {"DSGameWeaponListItem", "DSGameBaggageListItem", "DSGameCatalogueListItem"}) {
            for (void *item: inCatalogue.OfType(listType)) {
                if (const auto id = ReadField(item, "ID"); id.is_number())
                    usedListIds.insert(id.get<uint32_t>());
                if (const auto code = ReadField(item, "NameCode"); code.is_number())
                    usedNameCodes.insert(code.get<uint32_t>());
            }
        }
        if (usedListIds.contains(inRequest.listItemId)) {
            Log::Info("  ERROR: list item ID {} already in use, skipping", inRequest.listItemId);
            return false;
        }
        for (const uint32_t code: {inCodes.listItem, inCodes.baggage, inCodes.catalogue}) {
            if (usedNameCodes.contains(code)) {
                Log::Info("  ERROR: generated NameCode {} collides with vanilla, change 'key'", code);
                return false;
            }
        }
        Log::Info("  checks passed: list ID {} and NameCodes {}/{}/{} are unused", inRequest.listItemId, inCodes.listItem,
                  inCodes.baggage, inCodes.catalogue);
        return true;
    }

    static void *CloneText(void *inSource, const std::string &inSeed, const std::string &inText) {
        if (!inSource)
            return nullptr;
        const auto copy = static_cast<LocalizedTextResource *>(Objects::Clone(inSource, Identifiers::MakeUUID(inSeed)));
        if (!copy)
            return nullptr;
        copy->mText = Objects::CopyString(inText);
        copy->mTextLength = static_cast<uint16_t>(inText.size());
        return copy;
    }

    static bool CloneChain(const WeaponRequest &inRequest, const WeaponChain &inSource, WeaponChain &outClone,
                           void *&outName, void *&outDescription) {
        const auto uuidFor = [&](const char *inPart) { return Identifiers::MakeUUID(inRequest.key + "." + inPart); };
        const auto &config = *inRequest.config;
        outName = CloneText(GetReference(inSource.listItem, "LocalizedName"), inRequest.key + ".name", config.at("name"));
        outDescription = CloneText(GetReference(inSource.listItem, "LocalizedDescription"), inRequest.key + ".description",
                                   config.at("description"));
        outClone.listItem = Objects::Clone(inSource.listItem, uuidFor("list"));
        outClone.baggage = Objects::Clone(inSource.baggage, uuidFor("baggage"));
        outClone.catalogue = Objects::Clone(inSource.catalogue, uuidFor("catalogue"));
        outClone.weapon = Objects::Clone(inSource.weapon, uuidFor("weapon"));
        outClone.trait = Objects::Clone(inSource.trait, uuidFor("trait"));
        const bool wantsOwnAmmo = inSource.ammo && !inRequest.newAmmoId.empty();
        if (wantsOwnAmmo)
            outClone.ammo = Objects::Clone(inSource.ammo, uuidFor("ammo"));
        return outName && outDescription && outClone.listItem && outClone.baggage && outClone.catalogue &&
               outClone.weapon && outClone.trait && (!wantsOwnAmmo || outClone.ammo);
    }

    static void WireClone(const WeaponRequest &inRequest, const NameCodes &inCodes, WeaponChain &ioClone, void *inName,
                          void *inDescription) {
        const auto &config = *inRequest.config;

        SetField(ioClone.listItem, "ID", inRequest.listItemId);
        SetField(ioClone.listItem, "NameCode", inCodes.listItem);
        Objects::SetReference(ioClone.listItem, "LocalizedName", inName);
        Objects::SetReference(ioClone.listItem, "LocalizedDescription", inDescription);
        Objects::SetReference(ioClone.listItem, "LocalizedDescriptionDetail", inName);
        ApplyOverrides(ioClone.listItem, config, "list_item");

        SetField(ioClone.baggage, "NameCode", inCodes.baggage);
        Objects::SetReference(ioClone.baggage, "LocalizedName", inName);
        Objects::SetReference(ioClone.baggage, "LocalizedDescription", inDescription);
        Objects::SetReference(ioClone.baggage, "Contents", ioClone.listItem);
        ApplyOverrides(ioClone.baggage, config, "baggage");

        SetField(ioClone.catalogue, "NameCode", inCodes.catalogue);
        Objects::SetReference(ioClone.catalogue, "Baggage", ioClone.baggage);
        ApplyOverrides(ioClone.catalogue, config, "catalogue");

        if (ioClone.ammo) {
            SetField(ioClone.ammo, "Id", inRequest.newAmmoId);
            ApplyOverrides(ioClone.ammo, config, "ammo");
            uint64_t ammoIdStorage = 0;
            Reflection::WriteField(&ammoIdStorage, Reflection::Field{AmmoIdType(ioClone.trait), 0, "id"}, inRequest.newAmmoId);
            Objects::ReplaceArray(ioClone.trait, "SelectableAmmoIds", &ammoIdStorage, 1);
        }
        ApplyOverrides(ioClone.trait, config, "trait");

        SetField(ioClone.weapon, "Id", inRequest.newWeaponId);
        Objects::SetReference(ioClone.weapon, "ListItem", ioClone.listItem);
        Objects::ReplaceArray(ioClone.weapon, "WeaponTraits", &ioClone.trait, 1);
        ApplyOverrides(ioClone.weapon, config, "weapon");
    }

    static void LogCreated(const WeaponChain &inClone, void *inName, void *inDescription) {
        const auto uuidOf = [](void *inObject) { return static_cast<RTTIRefObject *>(inObject)->ObjectUUID; };
        Log::Info("  created: weapon {} {} list {} {} baggage {} {} catalogue {} {} trait {} ammo {} name {} desc {}",
                  inClone.weapon, uuidOf(inClone.weapon), inClone.listItem, uuidOf(inClone.listItem), inClone.baggage,
                  uuidOf(inClone.baggage), inClone.catalogue, uuidOf(inClone.catalogue), inClone.trait, inClone.ammo,
                  inName, inDescription);
    }

    static bool Register(void *inCollection, void *inObject, const char *inWhat) {
        if (!inCollection) {
            Log::Info("  WARN: no collection to register {} in", inWhat);
            return false;
        }
        const bool appended = Objects::AppendReferences(inCollection, "Objects", {inObject});
        Log::Info("  registered {} {} in collection {} (now {} entries): {}", inWhat, inObject, inCollection,
                  GetReferenceArray(inCollection, "Objects").size(), appended ? "ok" : "FAILED");
        return appended;
    }

    static void RegisterClone(const WeaponChain &inSource, const WeaponChain &inClone, const Registry &inEquipment,
                              const Registry &inCatalogue) {
        Register(inEquipment.OwnerOf(inSource.weapon), inClone.weapon, "DSWeaponParameter");
        if (inClone.ammo)
            Register(inEquipment.OwnerOf(inSource.ammo), inClone.ammo, "DSAmmoParameter");
        Register(inCatalogue.OwnerOf(inSource.listItem), inClone.listItem, "DSGameWeaponListItem");
        Register(inCatalogue.OwnerOf(inSource.baggage), inClone.baggage, "DSGameBaggageListItem");
        Register(inCatalogue.OwnerOf(inSource.catalogue), inClone.catalogue, "DSGameCatalogueListItem");
    }

    static WeaponRequest ReadRequest(const nlohmann::json &inConfig) {
        WeaponRequest request;
        request.key = inConfig.at("key");
        request.sourceWeaponId = inConfig.at("source_weapon");
        request.newWeaponId = inConfig.at("new_weapon_id");
        request.newAmmoId = inConfig.value("new_ammo_id", "");
        request.listItemId = inConfig.at("list_item_id");
        request.dryRun = inConfig.value("dry_run", false);
        request.config = &inConfig;
        return request;
    }

    static void Create(const nlohmann::json &inConfig, const Registry &inEquipment, const Registry &inCatalogue) {
        const WeaponRequest request = ReadRequest(inConfig);
        Log::Info("WEAPON {}: source={} new_weapon_id={} new_ammo_id={} dry_run={}", request.key, request.sourceWeaponId,
                  request.newWeaponId, request.newAmmoId, request.dryRun);

        const WeaponChain source = FindSourceChain(request.sourceWeaponId, inEquipment, inCatalogue);
        Log::Info("  source weapon={} list={} baggage={} catalogue={} trait={} ammo={}", source.weapon, source.listItem,
                  source.baggage, source.catalogue, source.trait, source.ammo);
        if (!source.weapon || !source.listItem || !source.baggage || !source.catalogue || !source.trait) {
            Log::Info("  ERROR: source chain incomplete, skipping {}", request.key);
            return;
        }

        const NameCodes codes{Identifiers::StableHash32(request.key + ".list"),
                              Identifiers::StableHash32(request.key + ".baggage"),
                              Identifiers::StableHash32(request.key + ".catalogue")};
        if (!CheckIdsAreFree(request, codes, inEquipment, inCatalogue) || request.dryRun)
            return;

        WeaponChain clone;
        void *name = nullptr;
        void *description = nullptr;
        if (!CloneChain(request, source, clone, name, description)) {
            Log::Info("  ERROR: allocation failed, aborting {}", request.key);
            return;
        }
        WireClone(request, codes, clone, name, description);
        OnlineGuard::Protect(codes.baggage, request.key + " (cargo)");
        OnlineGuard::Protect(codes.listItem, request.key + " (weapon)");
        LogCreated(clone, name, description);

        if (inConfig.contains("look"))
            WeaponLook::Register(clone.weapon, request.key, inConfig.at("look"));
        if (inConfig.contains("icon"))
            WeaponIcon::Register(clone.listItem, request.key, inConfig.at("icon"));
        if (inConfig.contains("sound"))
            WeaponSound::Register(clone.ammo, request.key, inConfig.at("sound"));

        RegisterClone(source, clone, inEquipment, inCatalogue);
        Log::Info("WEAPON {} injected", request.key);
    }

    static void *FindGameLibrary(const Array<Ref<RTTIRefObject>> &inObjects) {
        for (size_t index = 0; index < inObjects.size(); index++) {
            const auto object = const_cast<RTTIRefObject *>(&*inObjects[index]);
            if (TypeNameOf(object) == "GameLibSystemAssets")
                return object;
        }
        return nullptr;
    }

    void OnGroupLoaded(const Array<Ref<RTTIRefObject>> &inObjects) {
        const auto &weapons = Config::Get().newWeapons;
        if (weapons.empty())
            return;
        void *gameLibrary = FindGameLibrary(inObjects);
        if (!gameLibrary)
            return;

        static bool injected = false;
        if (injected) {
            Log::Info("GameLibSystemAssets loaded again @{} - NOT re-injecting (unexpected, investigate)", gameLibrary);
            return;
        }
        injected = true;

        if (!Engine::HasAllocator()) {
            Log::Info("ERROR: engine allocator not resolved, cannot create weapons");
            return;
        }

        Registry equipment;
        Registry catalogue;
        equipment.Walk(GetReference(gameLibrary, "DSEquipmentSettings"));
        catalogue.Walk(GetReference(gameLibrary, "DSCatalogueSettings"));
        Log::Info("GameLibSystemAssets @{}: equipment registry {} objects ({} weapons, {} ammo), catalogue registry {} "
                  "objects ({} catalogue, {} baggage, {} weapon list items)", gameLibrary, equipment.objects.size(),
                  equipment.OfType("DSWeaponParameter").size(), equipment.OfType("DSAmmoParameter").size(),
                  catalogue.objects.size(), catalogue.OfType("DSGameCatalogueListItem").size(),
                  catalogue.OfType("DSGameBaggageListItem").size(), catalogue.OfType("DSGameWeaponListItem").size());

        for (const auto &weaponConfig: weapons) {
            try {
                Create(weaponConfig, equipment, catalogue);
            } catch (const std::exception &error) {
                Log::Info("ERROR: config problem in new weapon: {}", error.what());
            }
        }
    }
}
