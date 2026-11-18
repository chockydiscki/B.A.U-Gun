#pragma once

#include <nlohmann/json.hpp>

#include <string>

namespace WeaponIcon {
    bool Install();

    void Register(void *inListItem, const std::string &inKey, const nlohmann::json &inIcon);
}
