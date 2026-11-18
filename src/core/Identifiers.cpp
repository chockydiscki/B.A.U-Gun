#include "core/Identifiers.h"

#include <Windows.h>
#include <bcrypt.h>

#include <cstring>

namespace Identifiers {
    GGUUID MakeUUID(std::string_view inSeed) {
        static_assert(sizeof(GGUUID) == 16);
        UCHAR digest[32]{};
        BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char *>(inSeed.data())),
                   static_cast<ULONG>(inSeed.size()), digest, sizeof(digest));
        digest[6] = (digest[6] & 0x0F) | 0x50;
        digest[8] = (digest[8] & 0x3F) | 0x80;
        GGUUID uuid{};
        std::memcpy(&uuid, digest, sizeof(uuid));
        return uuid;
    }

    uint32_t StableHash32(std::string_view inText) {
        static constexpr uint32_t kFnvOffsetBasis = 2166136261u;
        static constexpr uint32_t kFnvPrime = 16777619u;
        uint32_t hash = kFnvOffsetBasis;
        for (const char character: inText) {
            hash ^= static_cast<uint8_t>(character);
            hash *= kFnvPrime;
        }
        return hash;
    }
}
