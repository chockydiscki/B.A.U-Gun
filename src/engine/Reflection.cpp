#include "engine/Reflection.h"

#include "engine/GameLayout.h"

#include "Decima/Core/RTTIObject.h"
#include "Util/Offsets.h"

#include <Windows.h>

#include <cstring>

namespace Reflection {
    template<typename Value>
    static Value ReadAt(const void *inBase, size_t inOffset) {
        Value value;
        std::memcpy(&value, static_cast<const uint8_t *>(inBase) + inOffset, sizeof(Value));
        return value;
    }

    std::span<const RTTIBase> BaseClasses(const RTTICompound *inType) {
        return {inType->mBases, ReadAt<uint8_t>(inType, GameLayout::kCompoundBaseCountOffset)};
    }

    std::span<const RTTIAttr> SerializedFields(const RTTICompound *inType) {
        return {inType->mAttrs, ReadAt<uint16_t>(inType, GameLayout::kCompoundFieldCountOffset)};
    }

    bool RunGuarded(void (*inFunction)(void *), void *inContext) {
        __try {
            inFunction(inContext);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static bool Contains(const std::pair<uintptr_t, uintptr_t> &inSection, uintptr_t inAddress) {
        return inAddress >= inSection.first && inAddress < inSection.second;
    }

    static const RTTI *DecodeTypeOf(const void *inObject) {
        using namespace GameLayout;
        static const auto codeSection = Offsets::GetCodeSection();
        static const auto readOnlySection = Offsets::GetRdataSection();
        static const auto dataSection = Offsets::GetDataSection();

        const auto vtable = *static_cast<const uintptr_t *const *>(inObject);
        if (!Contains(readOnlySection, reinterpret_cast<uintptr_t>(vtable)))
            return nullptr;
        const uintptr_t getRtti = vtable[0];
        if (!Contains(codeSection, getRtti))
            return nullptr;

        const auto code = reinterpret_cast<const uint8_t *>(getRtti);
        if (std::memcmp(code, kGetRttiLeaRax, sizeof(kGetRttiLeaRax)) != 0 || code[kGetRttiInstructionLength] != kRetOpcode)
            return nullptr;
        const uintptr_t type = getRtti + kGetRttiInstructionLength + ReadAt<int32_t>(code, kGetRttiDisplacementOffset);

        const bool insideImage = Contains(dataSection, type) || Contains(readOnlySection, type);
        const bool validKind = ReadAt<uint8_t>(reinterpret_cast<const void *>(type), kRttiKindOffset) <=
                               static_cast<uint8_t>(RTTIKind::EnumBitSet);
        if (!insideImage || !validKind)
            return nullptr;
        return reinterpret_cast<const RTTI *>(type);
    }

    const RTTI *TypeOf(const void *inObject) {
        if (!inObject)
            return nullptr;
        __try {
            return DecodeTypeOf(inObject);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }

    std::string NameOf(const RTTI *inType) {
        return inType ? inType->Name() : std::string("<null>");
    }

    std::string TypeNameOf(const void *inObject) {
        return NameOf(TypeOf(inObject));
    }

    const void *FindMessageHandler(const RTTI *inType, std::string_view inMessage) {
        const auto compound = inType ? inType->AsCompound() : nullptr;
        if (!compound)
            return nullptr;
        const auto handlerCount = ReadAt<uint8_t>(compound, GameLayout::kCompoundHandlerCountOffset);
        const auto handlers = ReadAt<const RTTIMessageHandler *>(compound, GameLayout::kCompoundHandlersOffset);
        for (uint8_t index = 0; handlers && index < handlerCount; index++)
            if (handlers[index].mMessage && NameOf(handlers[index].mMessage) == inMessage)
                return handlers[index].mHandler;
        for (const auto &base: BaseClasses(compound))
            if (const auto handler = FindMessageHandler(base.mType, inMessage))
                return handler;
        return nullptr;
    }

    bool IsA(const RTTI *inType, std::string_view inBaseName) {
        const auto compound = inType ? inType->AsCompound() : nullptr;
        if (!compound)
            return false;
        if (compound->mTypeName && inBaseName == compound->mTypeName)
            return true;
        for (const auto &base: BaseClasses(compound))
            if (IsA(base.mType, inBaseName))
                return true;
        return false;
    }

    static std::optional<Field> FindFieldIn(const RTTICompound *inType, std::string_view inName, uint32_t inBaseOffset) {
        for (const auto &attribute: SerializedFields(inType)) {
            if (attribute.mType && attribute.mName && inName == attribute.mName)
                return Field{attribute.mType, inBaseOffset + attribute.mOffset, attribute.mName};
        }
        for (const auto &base: BaseClasses(inType)) {
            if (auto found = FindFieldIn(base.mType, inName, inBaseOffset + base.mOffset))
                return found;
        }
        return std::nullopt;
    }

    std::optional<Field> FindField(const RTTI *inType, std::string_view inName) {
        const auto compound = inType ? inType->AsCompound() : nullptr;
        if (!compound)
            return std::nullopt;
        return FindFieldIn(compound, inName, 0);
    }

    std::optional<Field> FindField(const void *inObject, std::string_view inName) {
        return FindField(TypeOf(inObject), inName);
    }

    static const RTTIAtom *RootAtom(const RTTIAtom *inAtom) {
        static constexpr int kMaxDepth = 16;
        for (int depth = 0; depth < kMaxDepth && inAtom->mParentType && inAtom->mParentType != inAtom; depth++)
            inAtom = inAtom->mParentType;
        return inAtom;
    }

    enum class Primitive { Unknown, Bool, Float, Double, Signed, Unsigned };

    static Primitive ClassifyAtom(const RTTIAtom *inAtom) {
        const auto root = RootAtom(inAtom);
        const std::string_view name = root->mTypeName ? root->mTypeName : "";
        if (name == "bool") return Primitive::Bool;
        if (name == "float") return Primitive::Float;
        if (name == "double") return Primitive::Double;
        if (name.starts_with("uint") || name == "ucs4" || name == "wchar") return Primitive::Unsigned;
        if (name.starts_with("int")) return Primitive::Signed;
        return Primitive::Unknown;
    }

    static int64_t ReadSigned(const uint8_t *inData, size_t inSize) {
        switch (inSize) {
            case 1: return ReadAt<int8_t>(inData, 0);
            case 2: return ReadAt<int16_t>(inData, 0);
            case 4: return ReadAt<int32_t>(inData, 0);
            default: return ReadAt<int64_t>(inData, 0);
        }
    }

    static uint64_t ReadUnsigned(const uint8_t *inData, size_t inSize) {
        uint64_t value = 0;
        std::memcpy(&value, inData, inSize);
        return value;
    }

    nlohmann::json ReadField(const void *inObject, const Field &inField) {
        const auto data = static_cast<const uint8_t *>(inObject) + inField.offset;
        if (const auto atom = inField.type->AsAtom()) {
            switch (ClassifyAtom(atom)) {
                case Primitive::Bool: return ReadAt<bool>(data, 0);
                case Primitive::Float: return ReadAt<float>(data, 0);
                case Primitive::Double: return ReadAt<double>(data, 0);
                case Primitive::Signed: return ReadSigned(data, atom->mSize);
                case Primitive::Unsigned: return ReadUnsigned(data, atom->mSize);
                default: return nullptr;
            }
        }
        if (const auto enumType = inField.type->AsEnum()) {
            const auto raw = static_cast<uint32_t>(ReadUnsigned(data, enumType->mSize));
            for (const auto &value: enumType->Values())
                if (value.mValue == raw && value.mName)
                    return std::string(value.mName);
            return raw;
        }
        return nullptr;
    }

    nlohmann::json ReadField(const void *inObject, std::string_view inName) {
        const auto field = FindField(inObject, inName);
        return field ? ReadField(inObject, *field) : nlohmann::json();
    }

    static bool WriteAtom(uint8_t *outData, const RTTIAtom *inAtom, const nlohmann::json &inValue) {
        switch (ClassifyAtom(inAtom)) {
            case Primitive::Bool:
                if (!inValue.is_boolean()) return false;
                *reinterpret_cast<bool *>(outData) = inValue.get<bool>();
                return true;
            case Primitive::Float:
                if (!inValue.is_number()) return false;
                *reinterpret_cast<float *>(outData) = inValue.get<float>();
                return true;
            case Primitive::Double:
                if (!inValue.is_number()) return false;
                *reinterpret_cast<double *>(outData) = inValue.get<double>();
                return true;
            case Primitive::Signed:
            case Primitive::Unsigned: {
                if (!inValue.is_number_integer()) return false;
                const int64_t value = inValue.get<int64_t>();
                std::memcpy(outData, &value, inAtom->mSize);
                return true;
            }
            default:
                return false;
        }
    }

    static bool WriteEnum(uint8_t *outData, const RTTIEnum *inEnum, const nlohmann::json &inValue) {
        std::optional<uint32_t> raw;
        if (inValue.is_string()) {
            const auto wantedName = inValue.get<std::string>();
            for (const auto &value: inEnum->Values())
                if (value.mName && wantedName == value.mName) {
                    raw = value.mValue;
                    break;
                }
        } else if (inValue.is_number_integer()) {
            raw = inValue.get<uint32_t>();
        }
        if (!raw)
            return false;
        std::memcpy(outData, &*raw, inEnum->mSize);
        return true;
    }

    bool WriteField(void *inObject, const Field &inField, const nlohmann::json &inValue) {
        const auto data = static_cast<uint8_t *>(inObject) + inField.offset;
        if (const auto atom = inField.type->AsAtom())
            return WriteAtom(data, atom, inValue);
        if (const auto enumType = inField.type->AsEnum())
            return WriteEnum(data, enumType, inValue);
        return false;
    }

    size_t SizeOf(const RTTI *inType) {
        static constexpr size_t kPointerSize = sizeof(void *);
        static constexpr size_t kArrayHeaderSize = 16;
        if (!inType) return 0;
        if (const auto compound = inType->AsCompound()) return compound->mSize;
        if (const auto atom = inType->AsAtom()) return atom->mSize;
        if (const auto enumType = inType->AsEnum()) return enumType->mSize;
        if (const auto pointer = inType->AsPointer()) return pointer->mPointerType ? pointer->mPointerType->mSize : kPointerSize;
        if (const auto container = inType->AsContainer())
            return container->mContainerType ? container->mContainerType->mSize : kArrayHeaderSize;
        return 0;
    }
}
