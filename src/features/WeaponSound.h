#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace WeaponSound {
    void Register(void *inAmmo, const std::string &inKey, const nlohmann::json &inSound);
}
