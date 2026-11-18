#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace Config {
    struct FieldPatch {
        std::string type;
        nlohmann::json match;
        nlohmann::json set;
    };

    struct Settings {
        bool dumpSymbols = false;
        bool logTypeHistogram = false;
        std::vector<std::string> watchTypes;
        std::vector<std::string> logSignaturesOf;
        bool logCargoTraffic = false;
        bool logNetwork = false;
        std::vector<uint32_t> guardTestNameCodes;

        std::vector<FieldPatch> patches;
        std::vector<nlohmann::json> newWeapons;
    };

    void Load();

    const Settings &Get();
}
