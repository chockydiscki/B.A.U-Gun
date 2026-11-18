#pragma once

#include "Decima/Core/GGUUID.h"

#include <cstdint>
#include <string_view>

namespace Identifiers {
    GGUUID MakeUUID(std::string_view inSeed);

    uint32_t StableHash32(std::string_view inText);
}
