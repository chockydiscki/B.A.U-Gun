#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace OnlineGuard {
    bool Install();

    void Protect(uint32_t inNameCode, const std::string &inWhat);

    std::vector<std::pair<uint32_t, std::string>> ProtectedItems();
}
