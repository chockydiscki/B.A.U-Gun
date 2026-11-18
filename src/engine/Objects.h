#pragma once

#include "Decima/Core/GGUUID.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace Objects {
    struct RawArray {
        uint32_t count;
        uint32_t capacity;
        void *data;
    };

    void *GetReference(void *inObject, std::string_view inField);

    bool SetReference(void *inObject, std::string_view inField, void *inTarget);

    RawArray *GetArray(void *inObject, std::string_view inField, size_t *outElementSize = nullptr);

    std::vector<void *> GetReferenceArray(void *inObject, std::string_view inField);

    bool ReplaceArray(void *inObject, std::string_view inField, const void *inElements, uint32_t inCount);

    bool AppendReferences(void *inObject, std::string_view inField, const std::vector<void *> &inTargets);

    void *Clone(void *inSource, const GGUUID &inNewUUID, bool inStandalone = false);

    const char *CopyString(std::string_view inText);
}
