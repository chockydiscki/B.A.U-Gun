#pragma once

#include "Decima/Core/RTTI.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace Reflection {
    struct Field {
        const RTTI *type = nullptr;
        uint32_t offset = 0;
        const char *name = nullptr;
    };

    std::span<const RTTIBase> BaseClasses(const RTTICompound *inType);

    std::span<const RTTIAttr> SerializedFields(const RTTICompound *inType);

    const RTTI *TypeOf(const void *inObject);

    std::string NameOf(const RTTI *inType);

    std::string TypeNameOf(const void *inObject);

    bool IsA(const RTTI *inType, std::string_view inBaseName);

    std::optional<Field> FindField(const RTTI *inType, std::string_view inName);

    std::optional<Field> FindField(const void *inObject, std::string_view inName);

    nlohmann::json ReadField(const void *inObject, const Field &inField);

    nlohmann::json ReadField(const void *inObject, std::string_view inName);

    bool WriteField(void *inObject, const Field &inField, const nlohmann::json &inValue);

    size_t SizeOf(const RTTI *inType);

    const void *FindMessageHandler(const RTTI *inType, std::string_view inMessage);

    bool RunGuarded(void (*inFunction)(void *), void *inContext);
}
