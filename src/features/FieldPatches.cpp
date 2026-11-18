#include "features/FieldPatches.h"

#include "core/Config.h"
#include "core/Log.h"
#include "engine/Reflection.h"

#include "Decima/Core/RTTIRefObject.h"

#include <set>

namespace FieldPatches {
    static bool Matches(void *inObject, const RTTI *inType, const nlohmann::json &inMatch) {
        for (const auto &[fieldName, expected]: inMatch.items()) {
            const auto field = Reflection::FindField(inType, fieldName);
            if (!field || Reflection::ReadField(inObject, *field) != expected)
                return false;
        }
        return true;
    }

    static std::string HexBytes(const void *inData, size_t inCount) {
        std::string text;
        for (size_t index = 0; index < inCount; index++)
            text += std::format("{:02X} ", static_cast<const uint8_t *>(inData)[index]);
        return text;
    }

    static void DiagnoseOnce(void *inObject, const RTTI *inType, const Config::FieldPatch &inPatch) {
        static constexpr size_t kRawValueBytes = 4;
        static constexpr size_t kRttiHeaderBytes = 0x28;
        static constexpr size_t kEnumValuesShown = 3;
        static std::set<std::string> diagnosedTypes;
        if (!diagnosedTypes.insert(inPatch.type).second)
            return;

        auto fieldNames = inPatch.match;
        fieldNames.update(inPatch.set);
        for (const auto &[fieldName, unused]: fieldNames.items()) {
            const auto field = Reflection::FindField(inType, fieldName);
            if (!field) {
                Log::Info("DIAG {}.{}: not found", inPatch.type, fieldName);
                continue;
            }
            Log::Info("DIAG {}.{}: +0x{:X} kind={} type={} value={} raw=[{}] rtti=[{}]", inPatch.type, fieldName,
                      field->offset, static_cast<int>(field->type->mKind), Reflection::NameOf(field->type),
                      Reflection::ReadField(inObject, *field).dump(),
                      HexBytes(static_cast<uint8_t *>(inObject) + field->offset, kRawValueBytes),
                      HexBytes(field->type, kRttiHeaderBytes));
            if (const auto enumType = field->type->AsEnum()) {
                std::string firstValues;
                for (size_t index = 0; index < kEnumValuesShown && index < enumType->mNumValues; index++) {
                    const auto &value = enumType->mValues[index];
                    firstValues += std::format("{}={} ", value.mName ? value.mName : "?", value.mValue);
                }
                Log::Info("DIAG   enum size={} count={} first: {}", enumType->mSize, enumType->mNumValues, firstValues);
            }
        }
    }

    static void Apply(void *inObject, const RTTI *inType, const Config::FieldPatch &inPatch) {
        const auto typeName = Reflection::NameOf(inType);
        const auto uuid = static_cast<RTTIRefObject *>(inObject)->ObjectUUID;
        for (const auto &[fieldName, value]: inPatch.set.items()) {
            const auto field = Reflection::FindField(inType, fieldName);
            if (!field) {
                Log::Info("PATCH ERROR {} {}: no field '{}'", typeName, uuid, fieldName);
                continue;
            }
            const auto before = Reflection::ReadField(inObject, *field);
            if (!Reflection::WriteField(inObject, *field, value)) {
                Log::Info("PATCH ERROR {} {}: cannot write {} to '{}'", typeName, uuid, value.dump(), fieldName);
                continue;
            }
            Log::Info("PATCH {} {} @{} match={} {}(+0x{:X}): {} -> {}", typeName, uuid, inObject, inPatch.match.dump(),
                      fieldName, field->offset, before.dump(), Reflection::ReadField(inObject, *field).dump());
        }
    }

    void OnObjectLoaded(void *inObject, const RTTI *inType) {
        const auto &patches = Config::Get().patches;
        if (patches.empty())
            return;
        const auto typeName = Reflection::NameOf(inType);
        for (const auto &patch: patches) {
            if (patch.type != typeName)
                continue;
            DiagnoseOnce(inObject, inType, patch);
            if (Matches(inObject, inType, patch.match))
                Apply(inObject, inType, patch);
        }
    }
}
