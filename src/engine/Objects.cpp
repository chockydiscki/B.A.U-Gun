#include "engine/Objects.h"

#include "core/Log.h"
#include "engine/Engine.h"
#include "engine/GameLayout.h"
#include "engine/Reflection.h"

#include "Decima/Core/RTTIRefObject.h"

#include <cstring>

namespace Objects {
    static void **ReferenceSlot(void *inObject, std::string_view inField) {
        const auto field = Reflection::FindField(inObject, inField);
        if (!field || !field->type->AsPointer())
            return nullptr;
        return reinterpret_cast<void **>(static_cast<uint8_t *>(inObject) + field->offset);
    }

    void *GetReference(void *inObject, std::string_view inField) {
        void **slot = ReferenceSlot(inObject, inField);
        return slot ? *slot : nullptr;
    }

    bool SetReference(void *inObject, std::string_view inField, void *inTarget) {
        void **slot = ReferenceSlot(inObject, inField);
        if (!slot) {
            Log::Info("SetReference: no pointer field '{}'", inField);
            return false;
        }
        *slot = inTarget;
        return true;
    }

    RawArray *GetArray(void *inObject, std::string_view inField, size_t *outElementSize) {
        const auto field = Reflection::FindField(inObject, inField);
        if (!field)
            return nullptr;
        const auto container = field->type->AsContainer();
        if (!container)
            return nullptr;
        if (outElementSize)
            *outElementSize = Reflection::SizeOf(container->mItemType);
        return reinterpret_cast<RawArray *>(static_cast<uint8_t *>(inObject) + field->offset);
    }

    std::vector<void *> GetReferenceArray(void *inObject, std::string_view inField) {
        size_t elementSize = 0;
        const RawArray *array = GetArray(inObject, inField, &elementSize);
        if (!array || elementSize != sizeof(void *))
            return {};
        const auto elements = static_cast<void **>(array->data);
        return std::vector<void *>(elements, elements + array->count);
    }

    bool ReplaceArray(void *inObject, std::string_view inField, const void *inElements, uint32_t inCount) {
        size_t elementSize = 0;
        RawArray *array = GetArray(inObject, inField, &elementSize);
        if (!array || !elementSize) {
            Log::Info("ReplaceArray: no array field '{}'", inField);
            return false;
        }
        void *buffer = Engine::Allocate(elementSize * (inCount ? inCount : 1));
        if (!buffer)
            return false;
        std::memcpy(buffer, inElements, elementSize * inCount);
        array->data = buffer;
        array->count = inCount;
        array->capacity = inCount;
        return true;
    }

    bool AppendReferences(void *inObject, std::string_view inField, const std::vector<void *> &inTargets) {
        auto references = GetReferenceArray(inObject, inField);
        if (references.empty() && !GetArray(inObject, inField))
            return false;
        references.insert(references.end(), inTargets.begin(), inTargets.end());
        return ReplaceArray(inObject, inField, references.data(), static_cast<uint32_t>(references.size()));
    }

    void *Clone(void *inSource, const GGUUID &inNewUUID, bool inStandalone) {
        const auto type = Reflection::TypeOf(inSource);
        const auto compound = type ? type->AsCompound() : nullptr;
        if (!compound || compound->mSize < sizeof(RTTIRefObject))
            return nullptr;
        void *copy = Engine::Allocate(compound->mSize);
        if (!copy)
            return nullptr;
        std::memcpy(copy, inSource, compound->mSize);

        const auto source = static_cast<RTTIRefObject *>(inSource);
        const auto clone = static_cast<RTTIRefObject *>(copy);
        clone->RefCount = (source->RefCount & ~GameLayout::kRefCountMask) | GameLayout::kPinnedRefCount;
        if (inStandalone)
            clone->mUnk0C = 0;
        clone->ObjectUUID = inNewUUID;
        return copy;
    }

    const char *CopyString(std::string_view inText) {
        const auto text = static_cast<char *>(Engine::Allocate(inText.size() + 1));
        if (text)
            std::memcpy(text, inText.data(), inText.size());
        return text;
    }
}
